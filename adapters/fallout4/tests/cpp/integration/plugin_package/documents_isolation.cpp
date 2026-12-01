#include "documents_isolation.hpp"

#include "probe_assert.hpp"

#include <Windows.h>

#include <KnownFolders.h>
#include <Objbase.h>
#include <ShlObj.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace fallout4_adapter::package_probe {
namespace {

[[nodiscard]] std::wstring& isolated_documents_root() noexcept {
    static std::wstring root_path;
    return root_path;
}

[[nodiscard]] constexpr char ascii_lower(char value) noexcept {
    return (value >= 'A' && value <= 'Z') ? static_cast<char>(value - 'A' + 'a') : value;
}

[[nodiscard]] bool image_cstr_equals(std::span<const std::byte> image,
    std::size_t offset,
    std::string_view expected,
    bool case_insensitive) noexcept {
    if (offset >= image.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < expected.size(); ++index) {
        if (offset + index >= image.size()) {
            return false;
        }
        const auto byte_char = static_cast<char>(image[offset + index]);
        if (byte_char == '\0') {
            return false;
        }
        const char lhs = case_insensitive ? ascii_lower(byte_char) : byte_char;
        const char rhs = case_insensitive ? ascii_lower(expected[index]) : expected[index];
        if (lhs != rhs) {
            return false;
        }
    }
    const std::size_t terminator_offset = offset + expected.size();
    return terminator_offset < image.size() && static_cast<char>(image[terminator_offset]) == '\0';
}

HRESULT WINAPI probe_sh_get_known_folder_path(REFKNOWNFOLDERID rfid,
    DWORD /*flags*/,
    HANDLE /*token*/,
    PWSTR* out_path) noexcept {
    if (out_path == nullptr) {
        return E_INVALIDARG;
    }
    *out_path = nullptr;
    if (IsEqualGUID(rfid, FOLDERID_Documents) == FALSE) {
        return E_FAIL;
    }
    const auto& root = isolated_documents_root();
    if (root.empty()) {
        return E_UNEXPECTED;
    }
    const std::size_t bytes = (root.size() + 1U) * sizeof(wchar_t);
    auto* const allocated = static_cast<wchar_t*>(CoTaskMemAlloc(bytes));
    if (allocated == nullptr) {
        return E_OUTOFMEMORY;
    }
    std::memcpy(allocated, root.c_str(), bytes);
    *out_path = allocated;
    return S_OK;
}

static_assert(std::is_convertible_v<decltype(&probe_sh_get_known_folder_path),
    decltype(&SHGetKnownFolderPath)>);

struct PeImportDescriptor {
    std::uint32_t original_first_thunk{};
    std::uint32_t time_date_stamp{};
    std::uint32_t forwarder_chain{};
    std::uint32_t name{};
    std::uint32_t first_thunk{};
};

static_assert(sizeof(PeImportDescriptor) == sizeof(IMAGE_IMPORT_DESCRIPTOR));
static_assert(sizeof(std::uint64_t) == sizeof(IMAGE_THUNK_DATA64));

[[nodiscard]] bool try_patch_import_descriptor(std::byte* raw_base,
    std::span<const std::byte> image,
    const PeImportDescriptor& descriptor) {
    if (!image_cstr_equals(image, descriptor.name, "SHELL32.dll", true)) {
        return false;
    }
    const std::size_t lookup_rva = descriptor.original_first_thunk != 0U
                                       ? descriptor.original_first_thunk
                                       : descriptor.first_thunk;
    const std::size_t iat_rva = descriptor.first_thunk;
    if (lookup_rva >= image.size() || iat_rva >= image.size()) {
        return false;
    }

    for (std::size_t slot_offset = 0U;
        lookup_rva + slot_offset + sizeof(std::uint64_t) <= image.size() &&
        iat_rva + slot_offset + sizeof(std::uint64_t) <= image.size();
        slot_offset += sizeof(std::uint64_t)) {
        std::uint64_t lookup_value{};
        std::memcpy(&lookup_value, image.data() + lookup_rva + slot_offset, sizeof(lookup_value));
        if (lookup_value == 0ULL) {
            break;
        }
        if ((lookup_value & IMAGE_ORDINAL_FLAG64) != 0ULL) {
            continue;
        }
        const auto hint_name_rva = static_cast<std::size_t>(lookup_value);
        if (hint_name_rva > image.size() - sizeof(WORD) || !image_cstr_equals(image,
                                                               hint_name_rva + sizeof(WORD),
                                                               "SHGetKnownFolderPath",
                                                               false)) {
            continue;
        }

        auto* const iat_entry = raw_base + iat_rva + slot_offset;
        DWORD old_protect{};
        probe_require(
            VirtualProtect(iat_entry, sizeof(std::uint64_t), PAGE_READWRITE, &old_protect) != FALSE,
            "VirtualProtect failed while isolating SHGetKnownFolderPath IAT slot");
        const auto hook_address = reinterpret_cast<std::uint64_t>(&probe_sh_get_known_folder_path);
        std::memcpy(iat_entry, &hook_address, sizeof(hook_address));
        DWORD restore_ignored{};
        probe_require(
            VirtualProtect(iat_entry, sizeof(std::uint64_t), old_protect, &restore_ignored) !=
                FALSE,
            "VirtualProtect failed while restoring SHGetKnownFolderPath IAT slot protection");
        return true;
    }
    return false;
}

[[nodiscard]] std::wstring widen_ascii(std::string_view text) {
    std::wstring wide;
    wide.reserve(text.size());
    for (const char character : text) {
        wide.push_back(static_cast<wchar_t>(static_cast<unsigned char>(character)));
    }
    return wide;
}

[[nodiscard]] std::string create_unique_probe_suffix() {
    GUID guid{};
    probe_require(SUCCEEDED(CoCreateGuid(&guid)),
        "CoCreateGuid failed for isolated probe directory");
    std::array<std::byte, sizeof(GUID)> raw{};
    std::memcpy(raw.data(), &guid, raw.size());
    constexpr std::string_view hex{"0123456789abcdef"};
    std::string suffix = std::to_string(GetCurrentProcessId()) + '_';
    for (const std::byte byte_val : raw) {
        const auto value = std::to_integer<unsigned int>(byte_val);
        suffix.push_back(hex[(value >> 4U) & 0x0FU]);
        suffix.push_back(hex[value & 0x0FU]);
    }
    return suffix;
}

} // namespace

ScopedIsolatedF4seDocuments::ScopedIsolatedF4seDocuments(std::string_view plugin_name) {
    const auto temp_base = std::filesystem::temp_directory_path();
    bool created = false;
    for (std::uint32_t attempt = 0U; attempt < 8U; ++attempt) {
        const auto candidate =
            temp_base / ("inputnext_fo4_pkg_probe_" + create_unique_probe_suffix());
        std::error_code ec;
        if (std::filesystem::create_directory(candidate, ec)) {
            root_dir_ = candidate;
            created = true;
            break;
        }
        probe_require(!ec, "Failed creating unique temporary F4SE probe directory");
    }
    probe_require(created, "Unable to allocate a unique temporary F4SE probe directory");
    log_path_ =
        root_dir_ / L"My Games" / L"Fallout4" / L"F4SE" / (widen_ascii(plugin_name) + L".log");
    isolated_documents_root() = root_dir_.wstring();
}

ScopedIsolatedF4seDocuments::~ScopedIsolatedF4seDocuments() noexcept {
    try {
        if (!cleaned_up_) {
            isolated_documents_root().clear();
            std::error_code ec;
            static_cast<void>(std::filesystem::remove_all(root_dir_, ec));
            if (ec) {
                static_cast<void>(
                    std::fputs("Warning: failed removing temporary F4SE probe log directory\n",
                        stderr));
            }
            cleaned_up_ = true;
        }
    } catch (...) {
        static_cast<void>(
            std::fputs("Warning: failed removing temporary F4SE probe log directory\n", stderr));
    }
}

void ScopedIsolatedF4seDocuments::clear_log() const {
    std::error_code ec;
    static_cast<void>(std::filesystem::remove(log_path_, ec));
    probe_require(!ec, "Failed removing temporary F4SE probe log");
}

void ScopedIsolatedF4seDocuments::cleanup() {
    if (cleaned_up_) {
        return;
    }
    isolated_documents_root().clear();
    std::error_code ec;
    static_cast<void>(std::filesystem::remove_all(root_dir_, ec));
    probe_require(!ec, "Failed removing temporary F4SE probe directory");
    cleaned_up_ = true;
}

std::string ScopedIsolatedF4seDocuments::read_log() const {
    std::ifstream stream{log_path_, std::ios::binary};
    probe_require(stream.is_open(), "Unable to open file for inspection");
    stream.seekg(0, std::ios::end);
    const std::streamoff size = stream.tellg();
    probe_require(size >= 0, "Unable to query file size");
    stream.seekg(0, std::ios::beg);
    std::string data(static_cast<std::size_t>(size), '\0');
    if (size > 0) {
        stream.read(data.data(), size);
        probe_require(stream.good(), "Failed reading file contents");
    }
    return data;
}

void patch_plugin_documents_import(void* module_handle) {
    if (module_handle == nullptr) {
        throw std::runtime_error{"Null plugin module handle during IAT isolation"};
    }
    auto* const raw_base = static_cast<std::byte*>(module_handle);

    IMAGE_DOS_HEADER dos_header{};
    std::memcpy(&dos_header, raw_base, sizeof(dos_header));
    probe_require(dos_header.e_magic == IMAGE_DOS_SIGNATURE && dos_header.e_lfanew >= 0 &&
                      dos_header.e_lfanew <= 0x10000,
        "Invalid plugin DOS header during IAT isolation");

    const auto nt_offset = static_cast<std::size_t>(dos_header.e_lfanew);
    IMAGE_NT_HEADERS64 nt_headers{};
    std::memcpy(&nt_headers, raw_base + nt_offset, sizeof(nt_headers));
    probe_require(nt_headers.Signature == IMAGE_NT_SIGNATURE &&
                      nt_headers.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC,
        "Invalid plugin PE64 header during IAT isolation");

    const std::size_t image_size = nt_headers.OptionalHeader.SizeOfImage;
    const std::span<const std::byte> image{raw_base, image_size};
    const auto& import_dir = nt_headers.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    probe_require(import_dir.VirtualAddress != 0U &&
                      import_dir.Size >= sizeof(PeImportDescriptor) &&
                      import_dir.VirtualAddress <= image_size &&
                      import_dir.Size <= image_size - import_dir.VirtualAddress,
        "Plugin import directory is absent or out of bounds");

    for (std::size_t desc_offset = import_dir.VirtualAddress;
        desc_offset + sizeof(PeImportDescriptor) <=
        static_cast<std::size_t>(import_dir.VirtualAddress) + import_dir.Size;
        desc_offset += sizeof(PeImportDescriptor)) {
        PeImportDescriptor descriptor{};
        std::memcpy(&descriptor, raw_base + desc_offset, sizeof(descriptor));
        if (descriptor.first_thunk == 0U && descriptor.name == 0U) {
            break;
        }
        if (try_patch_import_descriptor(raw_base, image, descriptor)) {
            return;
        }
    }

    throw std::runtime_error{"Plugin IAT did not expose SHELL32.dll!SHGetKnownFolderPath"};
}

} // namespace fallout4_adapter::package_probe
