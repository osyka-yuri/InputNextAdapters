#include "led_bindings.hpp"

#include "bindings.hpp"
#include "common/native/pe_image.hpp"
#include "optional_id_map.hpp"
#include "radiation_factory.hpp"
#include "runtime_profile.hpp"
#include "stealth_semantics.hpp"

#include <RE/A/Actor.h>
#include <RE/B/BSTEvent.h>
#include <RE/C/CurrentRadiationSourceCount.h>
#include <RE/P/ProcessLists.h>
#include <REL/Offset2ID.h>

// Include after CommonLibF4 headers because these headers pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "diagnostic_logging.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>

namespace fallout4_adapter::native {
namespace {

using inputnext::adapters::native::accessible_pe_rva;
using inputnext::adapters::native::ImageSectionRange;
using inputnext::adapters::native::pe_span_memory_accessible;
using inputnext::adapters::native::PeAddressKind;
using inputnext::adapters::native::PeMemoryAccess;

inline constexpr std::uint32_t optional_code_entry_width = 5U;

struct LedIdTable {
    std::uint64_t actor_is_sneaking{};
    std::uint64_t process_lists_singleton{};
    std::uint64_t request_highest_detection_level{};
    std::uint64_t radiation_event_source_slot{};
    std::uint64_t bst_global_event_singleton{};
    std::uint64_t radiation_event_source_factory{};
    std::uint64_t radiation_kill_sdm_register_sink{};
    std::uint32_t radiation_factory_size{};
};

inline constexpr LedIdTable og_led_ids{
    // Mirrors CommonLibF4 RE::ID::* for non-fatal lookup through REL::Offset2ID.
    // REL::VariantID keeps m_offs private (REL/VariantID.h) and .offset()/.address()
    // terminate via REX::FAIL on missing IDs, so optional LED fallback cannot query them directly.
    .actor_is_sneaking = 1173627U,               // RE::ID::Actor::IsSneaking[0]
    .process_lists_singleton = 1569706U,         // RE::ID::ProcessLists::Singleton[0]
    .request_highest_detection_level = 1036693U, // RE::ID::ProcessLists::RequestHighest...[0]
    .radiation_event_source_slot =
        696410U, // RE::ID::CurrentRadiationSourceCount::GetEventSource[0]
    .bst_global_event_singleton = 1424022U, // RE::ID::BSTGlobalEvent::Singleton[0]
    // Internal helpers verified in version-1-10-163-0.bin: factory 0xAAC850 and RegisterSink
    // 0x2F4C0.
    .radiation_event_source_factory = 1059021U,
    .radiation_kill_sdm_register_sink = 769277U,
    .radiation_factory_size = og_radiation_factory_expected_size,
};

inline constexpr LedIdTable ae_led_ids{
    .actor_is_sneaking = 2207655U,               // RE::ID::Actor::IsSneaking[1]
    .process_lists_singleton = 4796160U,         // RE::ID::ProcessLists::Singleton[2]
    .request_highest_detection_level = 2234111U, // RE::ID::ProcessLists::RequestHighest...[1]
    .radiation_event_source_slot =
        4803487U, // RE::ID::CurrentRadiationSourceCount::GetEventSource[2]
    .bst_global_event_singleton = 4796078U, // RE::ID::BSTGlobalEvent::Singleton[2]
    // Internal helpers verified in version-1-11-240-0.bin: factory 0x1055230 and RegisterSink
    // 0x233940.
    .radiation_event_source_factory = 2248914U,
    .radiation_kill_sdm_register_sink = 2188842U,
    .radiation_factory_size = ae_radiation_factory_expected_size,
};

[[nodiscard]] constexpr const LedIdTable& led_ids_for(GameRuntime runtime) noexcept {
    return runtime == GameRuntime::og_1_10_163 ? og_led_ids : ae_led_ids;
}

static_assert(offsetof(RE::BSTGlobalEvent, eventSourceSDMKiller) == 0x10U);

struct LedBindings {
    using IsSneaking = bool (*)(RE::Actor*);
    using HighestDetection = std::int16_t (*)(RE::ProcessLists*, RE::Actor*, std::uint32_t&);
    using RadiationEventSource = RE::BSTGlobalEvent::EventSource<RE::CurrentRadiationSourceCount>;
    using IndirectRadiationSourceFactory = void (*)(RE::BSTGlobalEvent::KillSDMEventSource* const*);
    using DirectRadiationSourceFactory = void (*)(RE::BSTGlobalEvent::KillSDMEventSource*);

    std::optional<GameRuntime> runtime;
    IsSneaking is_sneaking{};
    RE::ProcessLists* const* process_lists_singleton{};
    HighestDetection highest_detection_level{};
    RadiationEventSource* const* radiation_source_slot{};
    RE::BSTGlobalEvent* const* global_event_singleton{};
    IndirectRadiationSourceFactory indirect_radiation_source_factory{};
    DirectRadiationSourceFactory direct_radiation_source_factory{};
};

enum class LedSlot : std::uint8_t {
    is_sneaking,
    process_lists_singleton,
    highest_detection_level,
    radiation_source_slot,
    global_event_singleton,
    radiation_factory,
    radiation_register_sink,
    count,
};

inline constexpr std::size_t led_slot_count = static_cast<std::size_t>(LedSlot::count);

struct OptionalCodeCheck {
    std::uint32_t entry_width{};
    std::uint32_t inspect_bytes{};
    bool (*valid_body)(std::span<const std::byte> code) noexcept {};
};

[[nodiscard]] consteval std::array<OptionalAddressRequest, led_slot_count> make_led_requests(
    GameRuntime runtime) noexcept {
    const auto& ids = led_ids_for(runtime);
    std::array<OptionalAddressRequest, led_slot_count> requests{};
    requests[static_cast<std::size_t>(LedSlot::is_sneaking)] = {
        .id = ids.actor_is_sneaking,
        .width = optional_code_entry_width,
        .kind = PeAddressKind::code,
    };
    requests[static_cast<std::size_t>(LedSlot::process_lists_singleton)] = {
        .id = ids.process_lists_singleton,
        .width = sizeof(RE::ProcessLists*),
        .kind = PeAddressKind::data,
    };
    requests[static_cast<std::size_t>(LedSlot::highest_detection_level)] = {
        .id = ids.request_highest_detection_level,
        .width = optional_code_entry_width,
        .kind = PeAddressKind::code,
    };
    requests[static_cast<std::size_t>(LedSlot::radiation_source_slot)] = {
        .id = ids.radiation_event_source_slot,
        .width = sizeof(LedBindings::RadiationEventSource*),
        .kind = PeAddressKind::writable_data,
    };
    requests[static_cast<std::size_t>(LedSlot::global_event_singleton)] = {
        .id = ids.bst_global_event_singleton,
        .width = sizeof(RE::BSTGlobalEvent*),
        .kind = PeAddressKind::data,
    };
    requests[static_cast<std::size_t>(LedSlot::radiation_factory)] = {
        .id = ids.radiation_event_source_factory,
        .width = ids.radiation_factory_size,
        .kind = PeAddressKind::code,
    };
    requests[static_cast<std::size_t>(LedSlot::radiation_register_sink)] = {
        .id = ids.radiation_kill_sdm_register_sink,
        .width = radiation_register_sink_min_bytes,
        .kind = PeAddressKind::code,
    };
    return requests;
}

[[nodiscard]] std::optional<std::uint32_t>
resolved_rva(const OptionalAddressResult<led_slot_count>& resolved, LedSlot slot) noexcept {
    const auto index = static_cast<std::size_t>(slot);
    return resolved.available[index] ? std::optional{resolved.rvas[index]} : std::nullopt;
}

template <class Fn>
[[nodiscard]] Fn verified_optional_function(std::span<const std::byte> image_bytes,
    std::optional<std::uint32_t> rva,
    std::uint64_t id,
    OptionalCodeCheck check) noexcept {
    if (!rva) {
        return nullptr;
    }
    const auto inspect_width = check.valid_body != nullptr
                                   ? std::max(check.entry_width, check.inspect_bytes)
                                   : check.entry_width;
    if (!accessible_pe_rva(image_bytes,
            {.rva = *rva, .size = inspect_width},
            PeAddressKind::code)) {
        return nullptr;
    }
    void* const entry = checked_code_pointer(*rva, inspect_width);
    if (!entry) {
        return nullptr;
    }
    if (check.valid_body != nullptr &&
        !check.valid_body(image_bytes.subspan(*rva, inspect_width))) {
        log_warn("Fallout 4 optional function (ID {}) failed semantic body verification at RVA "
                 "0x{:X}; affected optional LED capability disabled.",
            id,
            *rva);
        return nullptr;
    }
    return reinterpret_cast<Fn>(entry);
}

template <class Value>
[[nodiscard]] const Value* verified_optional_slot(std::span<const std::byte> image_bytes,
    std::optional<std::uint32_t> rva,
    PeAddressKind kind) noexcept {
    if (!rva || !accessible_pe_rva(image_bytes,
                    {.rva = *rva, .size = static_cast<std::uint32_t>(sizeof(Value))},
                    kind)) {
        return nullptr;
    }
    return aligned_image_slot<Value>(image_bytes, *rva);
}

template <GameRuntime Runtime>
void resolve_stealth_bindings(const LedIdTable& ids,
    std::span<const std::byte> image_bytes,
    const OptionalAddressResult<led_slot_count>& resolved,
    LedBindings& output) noexcept {
    const auto is_sneaking = verified_optional_function<LedBindings::IsSneaking>(image_bytes,
        resolved_rva(resolved, LedSlot::is_sneaking),
        ids.actor_is_sneaking,
        {.entry_width = optional_code_entry_width,
            .inspect_bytes = actor_is_sneaking_inspect_bytes,
            .valid_body = &valid_is_sneaking_body});
    const auto* const process_lists = verified_optional_slot<RE::ProcessLists*>(image_bytes,
        resolved_rva(resolved, LedSlot::process_lists_singleton),
        PeAddressKind::data);
    const auto detection = verified_optional_function<LedBindings::HighestDetection>(image_bytes,
        resolved_rva(resolved, LedSlot::highest_detection_level),
        ids.request_highest_detection_level,
        {.entry_width = optional_code_entry_width,
            .inspect_bytes = detection_level_inspect_bytes,
            .valid_body = [](std::span<const std::byte> code) noexcept {
                return valid_highest_detection_body(Runtime, code);
            }});
    if (is_sneaking && process_lists && detection) {
        output.is_sneaking = is_sneaking;
        output.process_lists_singleton = process_lists;
        output.highest_detection_level = detection;
    }
}

template <GameRuntime Runtime>
void resolve_radiation_bindings(const LedIdTable& ids,
    std::span<const std::byte> image_bytes,
    std::span<const ImageSectionRange> sections,
    const OptionalAddressResult<led_slot_count>& resolved,
    const PeMemoryAccess& memory_access,
    LedBindings& output) noexcept {
    const auto slot_rva = resolved_rva(resolved, LedSlot::radiation_source_slot);
    output.radiation_source_slot =
        verified_optional_slot<LedBindings::RadiationEventSource*>(image_bytes,
            slot_rva,
            PeAddressKind::writable_data);
    if (!slot_rva || !output.radiation_source_slot) {
        return;
    }

    using FactoryFn = std::conditional_t<Runtime == GameRuntime::og_1_10_163,
        LedBindings::DirectRadiationSourceFactory,
        LedBindings::IndirectRadiationSourceFactory>;
    const auto factory_rva = resolved_rva(resolved, LedSlot::radiation_factory);
    if (!factory_rva) {
        return;
    }
    const auto factory = verified_optional_function<FactoryFn>(image_bytes,
        factory_rva,
        ids.radiation_event_source_factory,
        {.entry_width = ids.radiation_factory_size});
    if (!factory) {
        return;
    }

    const auto register_sink_rva = resolved_rva(resolved, LedSlot::radiation_register_sink);
    const bool factory_valid =
        register_sink_rva.has_value() && inspect_radiation_source_factory(image_bytes,
                                             sections,
                                             {.factory_rva = *factory_rva,
                                                 .source_slot_rva = *slot_rva,
                                                 .register_sink_rva = *register_sink_rva},
                                             Runtime,
                                             memory_access)
                                             .has_value();
    if (!factory_valid) {
        log_warn("Fallout 4 radiation source factory (ID {}) failed semantic, RegisterSink, or "
                 "memory-access validation at RVA 0x{:X}; lazy creation disabled.",
            ids.radiation_event_source_factory,
            *factory_rva);
        return;
    }

    output.global_event_singleton = verified_optional_slot<RE::BSTGlobalEvent*>(image_bytes,
        resolved_rva(resolved, LedSlot::global_event_singleton),
        PeAddressKind::data);
    if constexpr (Runtime == GameRuntime::og_1_10_163) {
        output.direct_radiation_source_factory = factory;
    } else {
        output.indirect_radiation_source_factory = factory;
    }
}

template <GameRuntime Runtime>
LedBindings resolve_led_bindings_for_runtime(const REL::Offset2ID& inverse,
    std::span<const ImageSectionRange> sections,
    const std::span<const std::byte>& image_bytes) noexcept {
    static constexpr const auto& ids = led_ids_for(Runtime);
    static constexpr auto requests = make_led_requests(Runtime);
    const PeMemoryAccess memory_access{
        .accessible = &pe_span_memory_accessible,
        .context = std::addressof(image_bytes),
    };
    const auto resolved = resolve_optional_addresses(inverse,
        sections,
        static_cast<std::uint32_t>(image_bytes.size()),
        requests,
        memory_access);

    LedBindings output{.runtime = Runtime};
    resolve_stealth_bindings<Runtime>(ids, image_bytes, resolved, output);
    resolve_radiation_bindings<Runtime>(ids,
        image_bytes,
        sections,
        resolved,
        memory_access,
        output);
    return output;
}

LedBindings resolve_led_bindings() noexcept {
    const auto runtime = active_game_runtime();
    const auto image_bytes = checked_image_bytes();
    const auto sections = checked_image_sections();
    if (!runtime || image_bytes.empty() || image_bytes.size() > UINT32_MAX || sections.empty()) {
        return {};
    }

    try {
        // Pinned commonlib-shared IDDB unconditionally selects Format::V0 for Loader::F4SE via
        // version-*.bin (IDDB::load_v0), which Offset2ID::load_v2 reads without triggering fatal
        // IDDB::offset() lookups on missing optional IDs. (IDDB::GetSingleton itself calls
        // REX::FAIL if the database file is missing, unreadable, or blacklisted.)
        REL::Offset2ID inverse;
        inverse.load_v2();
        if (inverse.size() == 0) {
            return {};
        }
        return (*runtime == GameRuntime::og_1_10_163)
                   ? resolve_led_bindings_for_runtime<GameRuntime::og_1_10_163>(inverse,
                         sections,
                         image_bytes)
                   : resolve_led_bindings_for_runtime<GameRuntime::ae_1_11_240>(inverse,
                         sections,
                         image_bytes);
    } catch (...) {
        return {};
    }
}

const LedBindings& led_bindings() noexcept {
    static const LedBindings uninitialized{};
    if (!active_game_runtime()) {
        return uninitialized;
    }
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
    if (!resolved.runtime || !resolved.radiation_source_slot) {
        return false;
    }

    try {
        auto* source = *resolved.radiation_source_slot;
        if (!source) {
            if (!resolved.global_event_singleton) {
                return false;
            }
            auto* global = *resolved.global_event_singleton;
            if (!global) {
                return false;
            }
            // NOLINTNEXTLINE(misc-const-correctness): Native factory mutates the pointee event source.
            auto* const kill_source = std::addressof(global->eventSourceSDMKiller);
            switch (*resolved.runtime) {
            case GameRuntime::og_1_10_163:
                if (!resolved.direct_radiation_source_factory) {
                    return false;
                }
                resolved.direct_radiation_source_factory(kill_source);
                break;
            case GameRuntime::ae_1_11_240:
                if (!resolved.indirect_radiation_source_factory) {
                    return false;
                }
                resolved.indirect_radiation_source_factory(&kill_source);
                break;
            }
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
