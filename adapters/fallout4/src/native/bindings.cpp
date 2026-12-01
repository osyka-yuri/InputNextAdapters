#include "bindings.hpp"

// Include CommonLibF4 RE headers before headers that pull <Windows.h> (defines MAX_PATH).
#include <RE/B/BGSObjectInstance.h>
#include <RE/B/BSSpinLock.h>
#include <RE/B/BSTEvent.h>
#include <RE/T/TESForm.h> // IWYU pragma: keep

#include "diagnostic_logging.hpp"
#include "dispatch.hpp"
#include "observation.hpp"
#include "runtime_profile.hpp"
#include "runtime_signatures.hpp"
#include "ui_capture.hpp"

#include <Windows.h>
#ifdef ERROR
#    undef ERROR
#endif

#include "common/native/module_memory.hpp"
#include "common/native/pe_image.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>

namespace fallout4_adapter::native {
namespace {
namespace common_native = inputnext::adapters::native;
using common_native::PeAddressKind;

struct CheckedModule {
    std::byte* image{};
    std::size_t size{};
    std::array<common_native::ImageSectionRange, common_native::pe_max_sections> sections{};
    std::size_t section_count{};
    std::uintptr_t register_event_rva{};
    std::uintptr_t context_lock_rva{};
    std::uintptr_t menu_lock_rva{};
};

struct AddressRange {
    std::uintptr_t rva{};
    std::size_t size{};
    PeAddressKind kind{PeAddressKind::code};
};

static_assert(common_native::pe_detail::dos_signature == IMAGE_DOS_SIGNATURE);
static_assert(common_native::pe_detail::dos_header_size == sizeof(IMAGE_DOS_HEADER));
static_assert(common_native::pe_detail::dos_lfanew_offset == offsetof(IMAGE_DOS_HEADER, e_lfanew));
static_assert(common_native::pe_detail::nt_signature == IMAGE_NT_SIGNATURE);
static_assert(
    common_native::pe_detail::nt_file_header_offset == offsetof(IMAGE_NT_HEADERS64, FileHeader));
static_assert(common_native::pe_detail::nt_file_header_size == sizeof(IMAGE_FILE_HEADER));
static_assert(common_native::pe_detail::file_machine_amd64 == IMAGE_FILE_MACHINE_AMD64);
static_assert(
    common_native::pe_detail::file_machine_offset == offsetof(IMAGE_FILE_HEADER, Machine));
static_assert(common_native::pe_detail::file_sections_offset ==
              offsetof(IMAGE_FILE_HEADER, NumberOfSections));
static_assert(common_native::pe_detail::file_optional_size_offset ==
              offsetof(IMAGE_FILE_HEADER, SizeOfOptionalHeader));
static_assert(common_native::pe_detail::nt_optional_header_offset ==
              offsetof(IMAGE_NT_HEADERS64, OptionalHeader));
static_assert(common_native::pe_detail::optional_hdr64_magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC);
static_assert(
    common_native::pe_detail::optional_header64_min_size == sizeof(IMAGE_OPTIONAL_HEADER64));
static_assert(common_native::pe_detail::optional_section_alignment_offset ==
              offsetof(IMAGE_OPTIONAL_HEADER64, SectionAlignment));
static_assert(common_native::pe_detail::optional_size_of_image_offset ==
              offsetof(IMAGE_OPTIONAL_HEADER64, SizeOfImage));
static_assert(common_native::pe_detail::optional_size_of_headers_offset ==
              offsetof(IMAGE_OPTIONAL_HEADER64, SizeOfHeaders));
static_assert(common_native::pe_detail::section_header_size == sizeof(IMAGE_SECTION_HEADER));
static_assert(
    common_native::pe_detail::section_virtual_size_offset == offsetof(IMAGE_SECTION_HEADER, Misc));
static_assert(common_native::pe_detail::section_virtual_address_offset ==
              offsetof(IMAGE_SECTION_HEADER, VirtualAddress));
static_assert(common_native::pe_detail::section_raw_size_offset ==
              offsetof(IMAGE_SECTION_HEADER, SizeOfRawData));
static_assert(common_native::pe_detail::section_characteristics_offset ==
              offsetof(IMAGE_SECTION_HEADER, Characteristics));
static_assert(common_native::image_section_discardable == IMAGE_SCN_MEM_DISCARDABLE);
static_assert(common_native::image_section_execute == IMAGE_SCN_MEM_EXECUTE);
static_assert(common_native::image_section_read == IMAGE_SCN_MEM_READ);
static_assert(common_native::image_section_write == IMAGE_SCN_MEM_WRITE);

[[nodiscard]] constexpr bool
range_within_image(std::uintptr_t rva, std::size_t access_size, std::size_t image_size) noexcept {
    return rva <= image_size && access_size <= image_size - rva;
}

[[nodiscard]] constexpr const char* address_kind_label(PeAddressKind kind) noexcept {
    switch (kind) {
    case PeAddressKind::code:
        return "executable code";
    case PeAddressKind::data:
        return "readable data";
    case PeAddressKind::writable_data:
        return "writable data";
    }
    return "unknown";
}

bool matches(const std::byte* image,
    std::uintptr_t rva,
    std::span<const std::uint8_t> bytes,
    std::span<const common_native::ImageSectionRange> sections,
    std::size_t image_size) noexcept {
    return image_size <= UINT32_MAX && bytes.size() <= UINT32_MAX &&
           common_native::section_contains_rva(sections,
               static_cast<std::uint32_t>(image_size),
               rva,
               static_cast<std::uint32_t>(bytes.size()),
               PeAddressKind::code) &&
           common_native::accessible_module_range(image,
               reinterpret_cast<std::uintptr_t>(image) + rva,
               bytes.size(),
               common_native::MemoryAccess::readable_executable) &&
           std::memcmp(image + rva, bytes.data(), bytes.size()) == 0;
}

[[nodiscard]] bool verify_signature_list(const std::byte* image,
    std::span<const detail::SignatureCheck> checks,
    std::span<const common_native::ImageSectionRange> sections,
    std::size_t image_size) noexcept {
    return std::ranges::all_of(checks, [&](const auto& signature) noexcept {
        if (!matches(image, signature.rva, signature.bytes, sections, image_size)) {
            log_warn("Fallout 4 instruction signature is unreadable or mismatched at RVA "
                     "0x{:X}; compatibility not confirmed.",
                signature.rva);
            return false;
        }
        return true;
    });
}

[[nodiscard]] consteval bool ui_locks_aligned(const UiRuntimeLayout& layout) noexcept {
    return (layout.context_stack_lock_rva % alignof(RE::BSReadWriteLock)) == 0U &&
           (layout.menu_stack_lock_rva % alignof(RE::BSReadWriteLock)) == 0U;
}

static_assert(ui_locks_aligned(ae_ui_runtime_layout));
static_assert(ui_locks_aligned(og_ui_runtime_layout));

CheckedModule find_checked_module(GameRuntime runtime) noexcept {
    const auto* const ui_layout = ui_runtime_layout(runtime);
    const auto* const dispatch_layout = native_dispatch_profile(runtime);
    const auto register_event = register_weapon_fired_rva(runtime);
    const auto signatures = detail::required_runtime_signatures(runtime);
    if (!ui_layout || !dispatch_layout || !register_event || signatures.empty()) {
        return {};
    }

    auto* const image = reinterpret_cast<std::byte*>(GetModuleHandleW(nullptr));
    if (!image) {
        return {};
    }
    const auto image_base = reinterpret_cast<std::uintptr_t>(image);
    if (!common_native::accessible_module_range(image,
            image_base,
            common_native::pe_header_probe_size,
            common_native::MemoryAccess::readable)) {
        log_warn("Fallout 4 executable PE headers are unreadable; compatibility not confirmed.");
        return {};
    }

    CheckedModule module{};
    common_native::PeImageSummary summary{};
    const auto parse_status = common_native::parse_pe64_sections(
        std::span<const std::byte>{image, common_native::pe_header_probe_size},
        module.sections,
        summary);
    if (parse_status != common_native::PeParseStatus::ok) {
        log_warn("Fallout 4 executable PE validation failed ({}); compatibility not confirmed.",
            common_native::pe_parse_status_name(parse_status));
        return {};
    }
    module.section_count = summary.section_count;
    const auto image_size = static_cast<std::size_t>(summary.image_size);
    if (image_base > UINTPTR_MAX - image_size ||
        (image_base % alignof(RE::BSReadWriteLock)) != 0U) {
        log_warn("Fallout 4 executable image base/size validation failed; compatibility not "
                 "confirmed.");
        return {};
    }

    module.register_event_rva = *register_event;
    module.context_lock_rva = ui_layout->context_stack_lock_rva;
    module.menu_lock_rva = ui_layout->menu_stack_lock_rva;

    const std::span<const common_native::ImageSectionRange> sections{module.sections.data(),
        module.section_count};

    if (!verify_signature_list(image, signatures, sections, image_size)) {
        return {};
    }

    // Core non-signature ranges accessed by the adapter (engine locks, static UI storage, and
    // unguarded trampoline destinations). Signature-checked entry points above are already verified.
    // Optional subsystems (animation graph subscription, LED optional IDs) validate their own ranges.
    const std::array required_static_ranges{
        AddressRange{.rva = module.context_lock_rva,
            .size = sizeof(RE::BSReadWriteLock),
            .kind = PeAddressKind::writable_data},
        AddressRange{.rva = ui_layout->static_offsets.manager_slot,
            .size = sizeof(std::uintptr_t),
            .kind = PeAddressKind::writable_data},
        AddressRange{.rva = ui_layout->static_storage_rva,
            .size = ui_static_storage_size,
            .kind = PeAddressKind::writable_data},
        AddressRange{.rva = module.menu_lock_rva,
            .size = sizeof(RE::BSReadWriteLock),
            .kind = PeAddressKind::writable_data},
        AddressRange{.rva = dispatch_layout->main_call_rva - dispatch_layout->main_arguments.size(),
            .size =
                dispatch_layout->main_arguments.size() + dispatch_layout->main_original_call.size(),
            .kind = PeAddressKind::code},
        AddressRange{.rva = dispatch_layout->main_message_loop_rva,
            .size = dispatch_layout->main_original_call.size(),
            .kind = PeAddressKind::code},
        AddressRange{.rva = dispatch_layout->remap_button_rva,
            .size = native_dispatch_remap_guard.size(),
            .kind = PeAddressKind::code},
    };
    for (const auto& range : required_static_ranges) {
        if (range.size > UINT32_MAX || !range_within_image(range.rva, range.size, image_size)) {
            log_warn("Fallout 4 executable image size (0x{:X}) is insufficient for required "
                     "static range at RVA 0x{:X} (size 0x{:X}); compatibility not confirmed.",
                image_size,
                range.rva,
                range.size);
            return {};
        }
        if (!common_native::section_contains_rva(sections,
                static_cast<std::uint32_t>(image_size),
                range.rva,
                static_cast<std::uint32_t>(range.size),
                range.kind)) {
            log_warn("Fallout 4 required static range at RVA 0x{:X} (size 0x{:X}) does not "
                     "reside in a compatible {} section; compatibility not confirmed.",
                range.rva,
                range.size,
                address_kind_label(range.kind));
            return {};
        }

        const auto access = range.kind == PeAddressKind::code
                                ? common_native::MemoryAccess::readable_executable
                                : common_native::MemoryAccess::readable_writable;
        if (!common_native::accessible_module_range(image,
                image_base + range.rva,
                range.size,
                access)) {
            log_warn("Fallout 4 memory protection prevents access to required {} at RVA "
                     "0x{:X} (size 0x{:X}); compatibility not confirmed.",
                address_kind_label(range.kind),
                range.rva,
                range.size);
            return {};
        }
    }
    module.image = image;
    module.size = image_size;
    return module;
}

const CheckedModule& checked_image() noexcept {
    static const CheckedModule uninitialized{};
    const auto runtime = active_game_runtime();
    if (!runtime) {
        return uninitialized;
    }
    static const CheckedModule module = find_checked_module(*runtime);
    return module;
}

// Only the observed prefix is decoded; no undocumented collection template is declared.
struct FiredPrefix {
    const RE::BGSObjectInstance* weapon{};
    std::uintptr_t shooter{};
    const std::byte* projectiles{};
};

static_assert(sizeof(FiredPrefix) == 0x18);
static_assert(offsetof(FiredPrefix, shooter) == 8 && offsetof(FiredPrefix, projectiles) == 0x10);

// Precondition: find_checked_module() verified image base bounds, [rva, rva + sizeof(TargetType))
// inside a writable section with writable pages at initialization. Hot lookups avoid VirtualQuery.
template <class TargetType>
[[nodiscard]] TargetType* prevalidated_writable_at(const CheckedModule& module,
    std::uintptr_t rva) noexcept {
    if (!module.image || rva > module.size || sizeof(TargetType) > module.size - rva) {
        return nullptr;
    }
    auto* const target = module.image + rva;
    if ((reinterpret_cast<std::uintptr_t>(target) % alignof(TargetType)) != 0U) {
        return nullptr;
    }
    return reinterpret_cast<TargetType*>(target);
}

} // namespace

bool bindings_available() noexcept {
    return checked_image().image != nullptr;
}

std::span<const std::byte> checked_image_bytes() noexcept {
    const auto& module = checked_image();
    return {module.image, module.size};
}

std::uintptr_t checked_image_base() noexcept {
    const auto* const image = checked_image().image;
    return image ? reinterpret_cast<std::uintptr_t>(image) : 0U;
}

std::size_t checked_image_size() noexcept {
    return checked_image().size;
}

std::span<const common_native::ImageSectionRange> checked_image_sections() noexcept {
    const auto& module = checked_image();
    return {module.sections.data(), module.section_count};
}

void* checked_code_pointer(std::uintptr_t rva, std::uint32_t expected_size) noexcept {
    const auto& module = checked_image();
    if (!module.image || expected_size == 0U || module.size > UINT32_MAX ||
        !range_within_image(rva, expected_size, module.size)) {
        return nullptr;
    }
    const std::span<const common_native::ImageSectionRange> sections{module.sections.data(),
        module.section_count};
    if (!common_native::section_contains_rva(sections,
            static_cast<std::uint32_t>(module.size),
            rva,
            expected_size,
            PeAddressKind::code)) {
        return nullptr;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(module.image);
    if (base > UINTPTR_MAX - rva ||
        !inputnext::adapters::native::accessible_module_range(module.image,
            base + rva,
            expected_size,
            inputnext::adapters::native::MemoryAccess::readable_executable)) {
        return nullptr;
    }
    return module.image + rva;
}

RE::BSReadWriteLock* input_context_stack_lock() noexcept {
    const auto& module = checked_image();
    return module.image
               ? prevalidated_writable_at<RE::BSReadWriteLock>(module, module.context_lock_rva)
               : nullptr;
}

RE::BSReadWriteLock* menu_stack_lock() noexcept {
    const auto& module = checked_image();
    return module.image
               ? prevalidated_writable_at<RE::BSReadWriteLock>(module, module.menu_lock_rva)
               : nullptr;
}

bool register_weapon_fired(const RE::BSTEventSink<WeaponFiredEvent>* sink) noexcept {
    const auto& module = checked_image();
    if (!module.image || !sink) {
        return false;
    }
    using Register = void (*)(const RE::BSTEventSink<WeaponFiredEvent>*);
    reinterpret_cast<Register>(module.image + module.register_event_rva)(sink);
    return true;
}

std::optional<ShotFacts> decode_weapon_fired(const WeaponFiredEvent& event) noexcept {
    if (!bindings_available()) {
        return std::nullopt;
    }
    FiredPrefix prefix{};
    std::memcpy(&prefix, std::addressof(event), sizeof(prefix));
    if (!prefix.weapon || !prefix.weapon->object || !prefix.shooter || !prefix.projectiles) {
        return std::nullopt;
    }
    const std::byte* data{};
    std::uint32_t count{};
    std::memcpy(static_cast<void*>(&data), prefix.projectiles + 8, sizeof(data));
    std::memcpy(&count, prefix.projectiles + 0x18, sizeof(count));
    if (!data || count == 0) {
        return std::nullopt;
    }

    // Failed launches can append null entries. Inspect a bounded prefix of borrowed pointers.
    constexpr std::uint32_t maximum_inspected_projectiles = 64;
    for (std::uint32_t index = 0; index < std::min(count, maximum_inspected_projectiles); ++index) {
        std::uintptr_t projectile{};
        std::memcpy(&projectile, data + (sizeof(projectile) * index), sizeof(projectile));
        if (projectile != 0) {
            const auto identity = weapon_identity(prefix.weapon->object->GetFormID(),
                reinterpret_cast<std::uintptr_t>(prefix.weapon->instanceData.get()));
            if (identity != 0) {
                return ShotFacts{.shooter_address = prefix.shooter, .weapon_identity = identity};
            }
            break;
        }
    }
    return std::nullopt;
}
} // namespace fallout4_adapter::native
