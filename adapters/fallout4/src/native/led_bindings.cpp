#include "led_bindings.hpp"

#include "bindings.hpp"
#include "optional_id_map.hpp"

#include <RE/A/Actor.h>
#include <RE/B/BSTEvent.h>
#include <RE/C/CurrentRadiationSourceCount.h>
#include <RE/IDs.h>
#include <RE/P/ProcessLists.h>
#include <REL/Offset2ID.h>

// Include after CommonLibF4 headers because these headers pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "diagnostic_logging.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace fallout4_adapter::native {
namespace {
// Fallout4.exe 1.11.240.0, RVA 0x1055230.
// Initializes the engine-owned radiation singleton without synchronization.
// Main-thread only.
inline constexpr std::uint64_t radiation_event_source_factory_id = 2248914U;

static_assert(offsetof(RE::BSTGlobalEvent, eventSourceSDMKiller) == 0x10U);

struct LedBindings {
    using IsSneaking = bool (*)(RE::Actor*);
    using HighestDetection = std::int16_t (*)(RE::ProcessLists*, RE::Actor*, std::uint32_t&);
    using RadiationEventSource = RE::BSTGlobalEvent::EventSource<RE::CurrentRadiationSourceCount>;
    using RadiationSourceFactory = void (*)(RE::BSTGlobalEvent::KillSDMEventSource* const*);

    IsSneaking is_sneaking{};
    RE::ProcessLists* const* process_lists_singleton{};
    HighestDetection highest_detection_level{};
    RadiationEventSource* const* radiation_source_slot{};
    RE::BSTGlobalEvent* const* global_event_singleton{};
    RadiationSourceFactory radiation_source_factory{};
};

struct LedBindingDescriptor {
    OptionalAddressRequest request{};
    using Assign = void (*)(LedBindings&,
        std::span<const std::byte>,
        std::uint32_t,
        std::uint32_t) noexcept;

    Assign assign{};
};

template <auto Member>
using LedBindingType = std::remove_reference_t<decltype(std::declval<LedBindings&>().*Member)>;

template <auto Member>
void assign_led_binding(LedBindings& bindings,
    std::span<const std::byte> image_bytes,
    std::uint32_t rva,
    std::uint32_t width) noexcept {
    using Binding = LedBindingType<Member>;
    using Pointee = std::remove_pointer_t<Binding>;

    if constexpr (std::is_function_v<Pointee>) {
        bindings.*Member = reinterpret_cast<Binding>(checked_code_pointer(rva, width));
    } else {
        using SlotValue = std::remove_cv_t<Pointee>;
        if (width < sizeof(SlotValue) || rva > image_bytes.size() ||
            width > image_bytes.size() - rva) {
            return;
        }

        const auto* const slot = aligned_image_slot<SlotValue>(image_bytes, rva);
        const auto base = reinterpret_cast<std::uintptr_t>(image_bytes.data());
        if (!slot || base > UINTPTR_MAX - rva ||
            !inputnext::adapters::native::accessible_module_range(image_bytes.data(),
                base + rva,
                width,
                inputnext::adapters::native::MemoryAccess::readable)) {
            return;
        }
        bindings.*Member = slot;
    }
}

template <auto Member, OptionalAddressKind Kind>
[[nodiscard]] consteval LedBindingDescriptor make_led_binding(std::uint64_t id,
    std::uint32_t width) noexcept {
    using Binding = LedBindingType<Member>;
    using Pointee = std::remove_pointer_t<Binding>;
    static_assert(std::is_pointer_v<Binding>);
    if constexpr (std::is_function_v<Pointee>) {
        static_assert(Kind == OptionalAddressKind::code);
    } else {
        static_assert(Kind != OptionalAddressKind::code);
    }
    return LedBindingDescriptor{
        .request = {.id = id, .width = width, .kind = Kind},
        .assign = &assign_led_binding<Member>,
    };
}

template <std::size_t Count>
[[nodiscard]] consteval std::array<OptionalAddressRequest, Count> build_led_requests(
    const std::array<LedBindingDescriptor, Count>& descriptors) noexcept {
    std::array<OptionalAddressRequest, Count> requests{};
    for (std::size_t index = 0U; index < Count; ++index) {
        requests[index] = descriptors[index].request;
    }
    return requests;
}

template <std::size_t Count>
LedBindings populate_led_bindings(const OptionalAddressResult<Count>& resolved,
    const std::array<OptionalAddressRequest, Count>& requests,
    const std::array<LedBindingDescriptor, Count>& descriptors,
    std::span<const std::byte> image_bytes) noexcept {
    LedBindings output{};
    for (std::size_t index = 0U; index < Count; ++index) {
        if (resolved.available[index]) {
            descriptors[index].assign(output,
                image_bytes,
                resolved.rvas[index],
                requests[index].width);
        }
    }

    if (!output.radiation_source_factory) {
        return output;
    }

    std::optional<std::uint32_t> factory_rva;
    std::optional<std::uint32_t> slot_rva;
    for (std::size_t index = 0U; index < Count; ++index) {
        if (!resolved.available[index]) {
            continue;
        }
        if (requests[index].id == radiation_event_source_factory_id) {
            factory_rva = resolved.rvas[index];
        } else if (requests[index].id == RE::ID::CurrentRadiationSourceCount::GetEventSource.id()) {
            slot_rva = resolved.rvas[index];
        }
    }
    if (!factory_rva || !slot_rva || !output.radiation_source_slot ||
        !valid_radiation_source_factory(
            image_bytes.subspan(*factory_rva, radiation_factory_expected_size),
            {.factory_rva = *factory_rva, .source_slot_rva = *slot_rva})) {
        output.radiation_source_factory = nullptr;
        log_warn("Fallout 4 radiation source factory (ID {}) failed signature validation at RVA "
                 "0x{:X}; lazy creation disabled.",
            radiation_event_source_factory_id,
            factory_rva.value_or(0U));
    }
    return output;
}

LedBindings resolve_led_bindings() noexcept {
    const auto image_bytes = checked_image_bytes();
    const auto image_size = image_bytes.size();
    const auto sections = checked_image_sections();
    if (image_bytes.empty() || image_size > UINT32_MAX || sections.empty()) {
        return {};
    }

    static constexpr std::array descriptors{
        make_led_binding<&LedBindings::is_sneaking, OptionalAddressKind::code>(
            RE::ID::Actor::IsSneaking.id(),
            1U),
        make_led_binding<&LedBindings::process_lists_singleton, OptionalAddressKind::data>(
            RE::ID::ProcessLists::Singleton.id(),
            sizeof(RE::ProcessLists*)),
        make_led_binding<&LedBindings::highest_detection_level, OptionalAddressKind::code>(
            RE::ID::ProcessLists::RequestHighestDetectionLevelAgainstActor.id(),
            1U),
        make_led_binding<&LedBindings::radiation_source_slot, OptionalAddressKind::writable_data>(
            RE::ID::CurrentRadiationSourceCount::GetEventSource.id(),
            sizeof(LedBindings::RadiationEventSource*)),
        make_led_binding<&LedBindings::global_event_singleton, OptionalAddressKind::data>(
            RE::ID::BSTEvent::BSTGlobalEvent::Singleton.id(),
            sizeof(RE::BSTGlobalEvent*)),
        make_led_binding<&LedBindings::radiation_source_factory, OptionalAddressKind::code>(
            radiation_event_source_factory_id,
            radiation_factory_expected_size),
    };
    static constexpr auto requests = build_led_requests(descriptors);

    try {
        // These are public inverse-table APIs. The local table is freed on return.
        REL::Offset2ID inverse;
        inverse.load_v5();
        if (inverse.size() == 0) {
            inverse.load_v2();
        }
        if (inverse.size() == 0) {
            return {};
        }
        const auto resolved = resolve_optional_addresses(inverse,
            sections,
            static_cast<std::uint32_t>(image_size),
            requests);
        return populate_led_bindings(resolved, requests, descriptors, image_bytes);
    } catch (...) {
        return {};
    }
}

const LedBindings& led_bindings() noexcept {
    static const LedBindings result = resolve_led_bindings();
    return result;
}

} // namespace

std::optional<StealthFacts> read_stealth_facts(RE::Actor* actor) noexcept {
    if (!actor || !bindings_available()) {
        return std::nullopt;
    }
    const auto& resolved = led_bindings();
    if (!resolved.is_sneaking || !resolved.process_lists_singleton ||
        !resolved.highest_detection_level) {
        return std::nullopt;
    }

    auto* process_lists = *resolved.process_lists_singleton;
    if (!process_lists) {
        return std::nullopt;
    }
    if (!resolved.is_sneaking(actor)) {
        return std::nullopt;
    }
    std::uint32_t los_count{};
    const auto score = resolved.highest_detection_level(process_lists, actor, los_count);
    return StealthFacts{.sneaking = true, .detection_score = score};
}

bool register_radiation_count_sink(
    RE::BSTEventSink<RE::CurrentRadiationSourceCount>* sink) noexcept {
    if (!sink || !bindings_available()) {
        return false;
    }
    const auto& resolved = led_bindings();
    if (!resolved.radiation_source_slot) {
        return false;
    }

    try {
        auto* source = *resolved.radiation_source_slot;
        if (!source) {
            if (!resolved.global_event_singleton || !resolved.radiation_source_factory) {
                return false;
            }
            auto* global = *resolved.global_event_singleton;
            if (!global) {
                return false;
            }
            // NOLINTNEXTLINE(misc-const-correctness): Native factory mutates the pointee event source.
            auto* const kill_source = std::addressof(global->eventSourceSDMKiller);
            resolved.radiation_source_factory(&kill_source);
            source = *resolved.radiation_source_slot;
            if (!source) {
                return false;
            }
        }
        source->RegisterSink(sink);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace fallout4_adapter::native
