#include "common/native/pe_image.hpp"
#include "native/optional_id_map.hpp"
#include "native/radiation_factory.hpp"

#include <REL/Offset2ID.h>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error{message};
    }
}

[[nodiscard]] std::filesystem::path current_executable_directory() {
    std::vector<wchar_t> buffer(512U);
    while (buffer.size() <= 32768U) {
        SetLastError(ERROR_SUCCESS);
        const DWORD length =
            GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        require(length != 0U, "Unable to query probe executable path");
        if (static_cast<std::size_t>(length) < buffer.size()) {
            return std::filesystem::path{
                std::wstring{buffer.data(), static_cast<std::size_t>(length)}}
                .parent_path();
        }
        buffer.resize(std::min<std::size_t>(buffer.size() * 2U, 32768U));
    }
    throw std::runtime_error{"Probe executable path exceeded buffer limit"};
}

struct V0Record {
    std::uint64_t id{};
    std::uint64_t offset{};
};

void write_v0_database(const std::filesystem::path& path) {
    // Sorted by ID in genuine Address Library V0 layout: uint64_t count, followed by {id, offset}.
    constexpr std::array<V0Record, 9U> records{
        V0Record{.id = 25528U, .offset = 0x12340U},
        V0Record{.id = 696410U, .offset = 0x5A66008U},
        V0Record{.id = 769277U, .offset = 0x2F4C0U},
        V0Record{.id = 1036693U, .offset = 0xF0F190U},
        V0Record{.id = 1059021U, .offset = 0xAAC850U},
        V0Record{.id = 1173627U, .offset = 0x243E0U},
        V0Record{.id = 1424022U, .offset = 0x58CEC18U},
        V0Record{.id = 1569706U, .offset = 0x58CEE98U},
        V0Record{.id = 1999999U, .offset = 0xABCDEFU},
    };
    const std::uint64_t count = records.size();
    std::ofstream stream{path, std::ios::binary};
    require(stream.is_open(), "Unable to create temporary Address Library V0 database");
    stream.write(reinterpret_cast<const char*>(&count), sizeof(count));
    stream.write(reinterpret_cast<const char*>(records.data()),
        static_cast<std::streamsize>(records.size() * sizeof(V0Record)));
    stream.flush();
    require(stream.good(), "Failed writing temporary Address Library V0 database");
}

} // namespace

extern "C" int wmain() try {
    using namespace fallout4_adapter::native;
    using inputnext::adapters::native::image_section_execute;
    using inputnext::adapters::native::image_section_read;
    using inputnext::adapters::native::image_section_write;
    using inputnext::adapters::native::ImageSectionRange;
    using inputnext::adapters::native::PeAddressKind;
    using inputnext::adapters::native::PeMemoryAccess;
    using inputnext::adapters::native::PeRvaExtent;

    const auto plugin_dir = current_executable_directory();
    const auto bin_path = plugin_dir / L"version-1-10-163-0.bin";
    write_v0_database(bin_path);

    // Exercise the real CommonLib IDDB::load_v0() -> Offset2ID::load_v2() path for FO4 V0.
    REL::Offset2ID inverse;
    inverse.load_v5();
    require(inverse.size() == 0U, "V5 loader must stay empty for a Format::V0 database");
    inverse.load_v2();
    require(inverse.size() == 9U, "Offset2ID::load_v2() failed to load Format::V0 records");
    require(inverse.get_id(0xAAC850U) == 1059021U && inverse.get_id(0x5A66008U) == 696410U &&
                inverse.get_id(0x2F4C0U) == 769277U && inverse.get_id(0x243E0U) == 1173627U,
        "REL::Offset2ID inverse lookup returned mismatched V0 IDs");

    constexpr std::array<ImageSectionRange, 3U> og_sections{
        ImageSectionRange{.rva = 0x1000U,
            .size = 0x2D00000U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x5800000U,
            .size = 0x400000U,
            .characteristics = image_section_read | image_section_write},
        ImageSectionRange{.rva = 0x2E00000U,
            .size = 0x800000U,
            .characteristics = image_section_read},
    };
    constexpr std::array<OptionalAddressRequest, 8U> og_requests{
        OptionalAddressRequest{.id = 1173627U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 1569706U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 1036693U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 696410U, .width = 8U, .kind = PeAddressKind::writable_data},
        OptionalAddressRequest{.id = 1424022U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 1059021U,
            .width = og_radiation_factory_expected_size,
            .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 769277U,
            .width = radiation_register_sink_min_bytes,
            .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 9999999U, .width = 8U, .kind = PeAddressKind::data},
    };
    constexpr PeMemoryAccess synthetic_memory{
        .accessible =
            [](const void*, PeRvaExtent extent, PeAddressKind) noexcept {
                return extent.size != 0U && extent.rva <= 0x6700000U &&
                       extent.size <= 0x6700000U - extent.rva;
            },
        .context = nullptr,
    };
    const auto resolved =
        resolve_optional_addresses(inverse, og_sections, 0x6700000U, og_requests, synthetic_memory);
    for (std::size_t index = 0U; index < 7U; ++index) {
        require(resolved.available[index], "Real V0 Offset2ID failed to resolve OG LED ID");
    }
    require(resolved.rvas[3U] == 0x5A66008U && resolved.rvas[5U] == 0xAAC850U &&
                resolved.rvas[6U] == 0x2F4C0U && !resolved.available[7U],
        "Real V0 Offset2ID resolved unexpected RVA or missing ID state");
    return 0;
} catch (const std::exception& error) {
    static_cast<void>(std::fputs(error.what(), stderr));
    static_cast<void>(std::fputc('\n', stderr));
    return 1;
} catch (...) {
    static_cast<void>(std::fputs("Unexpected V0 Offset2ID probe failure\n", stderr));
    return 1;
}
