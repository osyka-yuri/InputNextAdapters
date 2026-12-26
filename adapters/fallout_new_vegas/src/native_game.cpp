#include "native_game.hpp"

#include "native_combat.hpp"
#include "native_observation.hpp"
#include "nvse_sdk.hpp"

#include <fallout_gamebryo/game_menu.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <nvse/GameAPI.h>
#include <nvse/GameForms.h>
#include <nvse/GameObjects.h>
#include <nvse/GameProcess.h>
#include <nvse/GameTypes.h>
#include <nvse/GameUI.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace fallout_new_vegas {
namespace {
using fallout_gamebryo::Menu;
using fallout_gamebryo::ObservationFacts;
using fallout_gamebryo::PlayerAnimation;

// JIP-LN's IsInAir reads hkState bit 1 from this controller context.
// ShowOff 1.84's typed Havok layout places the context and state at these x86 offsets.
struct CharacterContextView {
    std::array<std::byte, 0x10> header;
    std::uint32_t state;
    std::array<std::uint32_t, 7> unknown_14;
};

struct CharacterControllerView {
    std::array<std::byte, 0x3E0> inherited;
    CharacterContextView character_context;
};

static_assert(sizeof(void*) == sizeof(std::uint32_t));
static_assert(sizeof(CharacterContextView) == 0x30);
static_assert(offsetof(CharacterControllerView, character_context) == 0x3E0);
static_assert(offsetof(CharacterControllerView, character_context.state) == 0x3F0);

constexpr std::uint32_t hk_state_in_air = 0x2;

// xNVSE declares these virtuals for the game-owned vtable. Member-function pointers keep the
// calls virtual when Clang sees the concrete SDK member type.
constexpr auto current_actor_value = &ActorValueOwner::Fn_03;
constexpr auto permanent_actor_value = &ActorValueOwner::Fn_08;

MiddleHighProcess* middle_high_process(BaseProcess& process) noexcept {
    if (process.processLevel > BaseProcess::kProcessLevel_MiddleHigh) {
        return nullptr;
    }
    return static_cast<MiddleHighProcess*>(&process);
}

void capture_actor_values(PlayerCharacter* player, ObservationFacts& facts) noexcept {
    auto& values = player->avOwner;
    facts.health_current = (values.*current_actor_value)(eActorVal_Health);
    facts.health_maximum = (values.*permanent_actor_value)(eActorVal_Health);
    facts.action_points_current = (values.*current_actor_value)(eActorVal_ActionPoints);
    facts.action_points_maximum = (values.*permanent_actor_value)(eActorVal_ActionPoints);
    facts.in_combat = player->IsInCombat();
}

void capture_radiation(PlayerCharacter* player,
    const MiddleHighProcess* middle_high,
    ObservationFacts& facts) noexcept {
    if (!middle_high) {
        return;
    }
    const auto radiation_dose = (player->avOwner.*current_actor_value)(eActorVal_RadLevel);
    const auto water_radiation = middle_high->waterRadsSec;
    const auto active_radiation = player->baseProcess->GetRadsSec();
    facts.radiation = fallout_gamebryo::radiation_fraction(radiation_dose);
    facts.radiation_sources =
        fallout_gamebryo::radiation_sources({water_radiation, active_radiation});
}

bool accepts_ammo(const TESForm& configured, const TESAmmo& selected) noexcept {
    if (selected.typeID != kFormType_TESAmmo) {
        return false;
    }
    return &configured == &selected ||
           (configured.typeID == kFormType_BGSListForm &&
               static_cast<const BGSListForm&>(configured).GetIndexOf(&selected) != eListInvalid);
}

void capture_weapon(const PlayerCharacter* player,
    const MiddleHighProcess* middle_high,
    ObservationFacts& facts) noexcept {
    facts.aiming = middle_high != nullptr && middle_high->isAiming != 0;
    const auto* weapon = player->GetEquippedWeapon();
    if (!weapon) {
        return;
    }
    facts.weapon.id = form_id(weapon);
    facts.weapon.kind = classify_weapon(weapon);
    facts.weapon.drawn = middle_high != nullptr && middle_high->isWeaponOut;
    facts.weapon.ready = player->baseProcess->IsReadyForAnim();
    facts.weapon.automatic = weapon->IsAutomatic();
    const auto* configured_ammo = weapon->ammo.ammo;
    if (fallout_gamebryo::is_firearm(facts.weapon.kind) && configured_ammo &&
        weapon->ammoUse != 0U) {
        // xNVSE exposes the active clip count and ammo form on the player's process.
        if (const auto* ammo = player->baseProcess->GetAmmoInfo();
            ammo && ammo->ammo && accepts_ammo(*configured_ammo, *ammo->ammo)) {
            facts.weapon.loaded_ammo = ammo->count;
        }
    }
}

void capture_movement(const PlayerCharacter* player,
    MiddleHighProcess* process,
    ObservationFacts& facts) noexcept {
    if (!process) {
        return;
    }
    const auto* controller = process->GetCharacterController();
    if (!controller) {
        return;
    }
    const auto* view = reinterpret_cast<const CharacterControllerView*>(controller);
    facts.movement = fallout_gamebryo::Movement{.cell = form_id(player->parentCell),
        .height = player->posZ,
        .x = player->posX,
        .y = player->posY,
        .airborne = (view->character_context.state & hk_state_in_air) != 0U};
}

PlayerAnimation classify_animation(std::int32_t action) noexcept {
    if (action >= HighProcess::kAnimAction_Attack &&
        action <= HighProcess::kAnimAction_Attack_Follow_Through) {
        return PlayerAnimation::melee_attack;
    }
    switch (action) {
    case HighProcess::kAnimAction_Wait_For_Special_Idle:
        return PlayerAnimation::special_idle;
    case HighProcess::kAnimAction_Attack_Throw_Release:
        return PlayerAnimation::throw_release;
    default:
        return PlayerAnimation::other;
    }
}

namespace menu_type = fallout_gamebryo::menu_type;
static_assert(kMenuType_Inventory == menu_type::inventory);
static_assert(kMenuType_Loading == menu_type::loading);
static_assert(kMenuType_Container == menu_type::container);
static_assert(kMenuType_Start == menu_type::start);
static_assert(kMenuType_LockPick == menu_type::lockpick);
static_assert(kMenuType_Repair == menu_type::repair);
static_assert(kMenuType_Hacking == menu_type::hacking);
static_assert(kMenuType_VATS == menu_type::vats);
static_assert(kMenuType_Computers == menu_type::computers);

[[nodiscard]] bool is_menu_mode() noexcept {
    const auto* interface = InterfaceManager::GetSingleton();
    return interface != nullptr && interface->activeMenu != nullptr;
}
} // namespace

PlayerCharacter* current_player() noexcept {
    return g_thePlayer ? *g_thePlayer : nullptr;
}

std::uint32_t form_id(const TESForm* form) noexcept {
    return form != nullptr ? form->refID : 0;
}

GameSample sample_game(ObservationFacts facts) noexcept {
    auto* const player = current_player();
    const auto player_id = form_id(player);
    if (!player || !player->baseProcess || player_id == 0U) {
        return {.observation = make_observation(facts)};
    }
    facts.player = player_id;
    static_assert(
        VATSCameraData::kVATSMode_TargetSelect == fallout_gamebryo::vats_mode::target_select);
    static_assert(VATSCameraData::kVATSMode_LimbSelectOrZoom ==
                  fallout_gamebryo::vats_mode::limb_select_or_zoom);
    static_assert(VATSCameraData::kVATSMode_Playback == fallout_gamebryo::vats_mode::playback);
    const auto* vats = VATSCameraData::GetSingleton();
    // xNVSE exposes this singleton at a fixed address in the supported executable.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const auto vats_mode = vats ? vats->mode : VATSCameraData::kVATSMode_None;
    const auto context = fallout_gamebryo::observe_mode(vats_mode,
        {.id = kMenuType_Recipe, .menu = Menu::crafting},
        InterfaceManager::IsMenuVisible,
        is_menu_mode);

    capture_actor_values(player, facts);
    auto* const middle_high = middle_high_process(*player->baseProcess);
    capture_radiation(player, middle_high, facts);
    const auto action = player->baseProcess->GetCurrentAnimAction();
    const auto animation = classify_animation(action);
    std::optional<ReactionState> reaction;
    if (middle_high) {
        reaction =
            ReactionState{.knocked_state = middle_high->knockedState, .animation_action = action};
        facts.reaction = read_player_reaction(*reaction);
    }
    static_assert(HighProcess::kAnimAction_Reload == 9);
    facts.reloading = is_reload_action(action);
    capture_weapon(player, middle_high, facts);
    std::uint32_t movement_flags{};
    if (player->actorMover) {
        movement_flags = player->actorMover->Unk_08();
        capture_movement(player, middle_high, facts);
    }

    return fallout_gamebryo::make_game_sample(facts, context, animation, reaction, movement_flags);
}
} // namespace fallout_new_vegas
