#pragma once

#include <fallout_gamebryo/model.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace fallout3_adapter {
namespace addresses {
inline constexpr std::uintptr_t image_base = 0x00400000U;
inline constexpr std::uintptr_t the_player = 0x0107A104U;
inline constexpr std::uintptr_t interface_manager = 0x01075B24U;
inline constexpr std::uintptr_t menu_visibility_array = 0x011793DBU;
inline constexpr std::uintptr_t vats_camera_mode = 0x0108D0A0U;
inline constexpr std::uintptr_t actor_process_manager = 0x0107C0A0U;
inline constexpr std::uintptr_t total_detection_value = 0x00790D80U;
inline constexpr std::uintptr_t xinput_connected = 0x01075B28U;
inline constexpr std::uintptr_t disable_360_controller = 0x01075CACU;
inline constexpr std::uintptr_t set_disable_360_controller = 0x00621870U;
inline constexpr std::uintptr_t update_input = 0x00BE8FD0U;
inline constexpr std::uintptr_t xinput_current_state = 0x011795A0U;
inline constexpr std::uintptr_t xinput_previous_state = 0x011795B0U;
inline constexpr std::uintptr_t using_gamepad = 0x011795C0U;
inline constexpr std::uintptr_t input_globals = 0x011795C4U;
} // namespace addresses

namespace form_type {
inline constexpr std::uint8_t armor = 0x18U;
inline constexpr std::uint8_t weapon = 0x28U;
inline constexpr std::uint8_t ammo = 0x29U;
inline constexpr std::uint8_t alchemy = 0x2FU;
inline constexpr std::uint8_t list_form = 0x55U;
} // namespace form_type

[[nodiscard]] constexpr bool is_equippable_gear(std::uint8_t type_id) noexcept {
    // Verified against Fallout3.exe 1.7.0.3 FormType table (0x00F4A92C) and Actor::EquipItem
    // switch (0x007198E0): ARMO/WEAP/AMMO are gear; BOOK/INGR/ALCH take the consumable branch.
    return type_id == form_type::armor || type_id == form_type::weapon ||
           type_id == form_type::ammo;
}

inline constexpr std::uint32_t repair_services_menu = 0x422U;

namespace actor_val {
inline constexpr std::uint32_t action_points = 12U;
inline constexpr std::uint32_t health = 16U;
inline constexpr std::uint32_t big_guns = 33U;
inline constexpr std::uint32_t energy_weapons = 34U;
inline constexpr std::uint32_t small_guns = 41U;
inline constexpr std::uint32_t rad_level = 54U;
} // namespace actor_val

namespace weapon_flag1 {
inline constexpr std::uint8_t is_automatic = 0x02U;
} // namespace weapon_flag1

namespace process_level {
inline constexpr std::uint32_t high = 0U;
inline constexpr std::uint32_t middle_high = 1U;
} // namespace process_level

namespace anim_action {
inline constexpr std::int32_t attack = 2;
inline constexpr std::int32_t attack_follow_through = 6;
inline constexpr std::int32_t reload = 9;
inline constexpr std::int32_t wait_for_special_idle = 12;
inline constexpr std::int32_t stagger = 14;
} // namespace anim_action

namespace process_vtable {
inline constexpr std::size_t get_weapon_info = 0x148U;
inline constexpr std::size_t get_ammo_info = 0x14CU;
inline constexpr std::size_t get_current_anim_action = 0x3E0U;
inline constexpr std::size_t is_ready_for_anim = 0x3F4U;
inline constexpr std::size_t is_aiming = 0x400U;
inline constexpr std::size_t get_knocked_state = 0x408U;
inline constexpr std::size_t is_weapon_out = 0x450U;
inline constexpr std::size_t get_character_controller = 0x288U;
inline constexpr std::size_t get_rads_a = 0x750U;
inline constexpr std::size_t get_rads_b = 0x758U;
inline constexpr std::size_t get_rads_c = 0x760U;
} // namespace process_vtable

namespace avo_vtable {
inline constexpr std::size_t current_actor_value = 0x0CU;
inline constexpr std::size_t permanent_actor_value = 0x20U;
} // namespace avo_vtable

namespace actor_mover_vtable {
inline constexpr std::size_t get_movement_flags = 0x20U;
} // namespace actor_mover_vtable

namespace hk_state {
inline constexpr std::uint32_t in_air = 0x02U;
} // namespace hk_state

struct FormListNode {
    struct TESForm* item;
    FormListNode* next;
};

struct TESForm {
    void* const* vtable;
    std::uint8_t type_id;
    std::array<std::uint8_t, 3> type_id_pad;
    std::uint32_t flags;
    std::uint32_t ref_id;
    FormListNode mods;
};

[[nodiscard]] constexpr std::uint32_t form_id(const TESForm* form) noexcept {
    return form != nullptr ? form->ref_id : 0U;
}

struct BGSListForm : TESForm {
    FormListNode list;
    std::uint32_t num_added_objects;
};

struct TESObjectREFR : TESForm {
    std::array<std::byte, 0x04> child_cell;
    TESForm* base_form;
    float rot_x;
    float rot_y;
    float rot_z;
    float pos_x;
    float pos_y;
    float pos_z;
    float scale;
    TESForm* parent_cell;
    std::array<std::byte, 0x14> extra_data_list;
};

struct BaseProcess {
    void* const* vtable;
    std::array<std::byte, 0x24> pad_04;
    std::uint32_t process_level;
};

struct ActorValueOwner {
    void* const* vtable;
};

struct ActorMover {
    void* const* vtable;
};

struct Actor : TESObjectREFR {
    std::array<std::byte, 0x0C> mobile_pad;
    BaseProcess* base_process;
    std::array<std::byte, 0x38> actor_pad_64;
    ActorValueOwner av_owner;
    std::array<std::byte, 0x58> actor_pad_a0;
    std::uint8_t is_in_combat;
    std::array<std::byte, 0x48> actor_pad_f9;
    std::uint8_t is_swimming;
    std::array<std::byte, 0x42> actor_pad_142;
    ActorMover* actor_mover;
};

struct PlayerCharacter : Actor {
    std::array<std::byte, 0x3FC> pad_188;
    std::uint8_t stealth_alerted;
    std::array<std::byte, 0x23> pad_585;
    std::uint8_t third_person;
    std::uint8_t unk_5a9;
    std::array<std::byte, 0x3FA> pad_5aa;
    std::uint8_t stealth_in_combat;
    std::uint8_t stealth_unseen;
    std::array<std::byte, 0x16> pad_9a6;
};

struct EntryData {
    void* extend_data_list;
    std::int32_t count_delta;
    TESForm* type;
};

struct TESObjectWEAP : TESForm {
    std::array<std::byte, 0x90> pad_18;
    TESForm* ammo_form;
    std::array<std::byte, 0x48> pad_ac;
    std::uint8_t e_weapon_type;
    std::array<std::byte, 0x0B> pad_f5;
    std::uint8_t weapon_flags_1;
    std::uint8_t hand_grip;
    std::uint8_t ammo_use;
    std::uint8_t reload_anim;
    std::array<std::byte, 0x1A> pad_104;
    std::uint8_t num_projectiles;
    std::array<std::byte, 0x3D> pad_11f;
    std::uint32_t weapon_skill;
};

struct ActorHitData {
    Actor* source;
    Actor* target;
    void* projectile;
    std::uint32_t unk_0c;
    std::int32_t hit_location;
    float health_dmg;
    float limb_dmg;
    std::array<std::byte, 0x14> unk_1c;
    TESObjectWEAP* weapon;
    float weapon_condition;
    std::array<float, 3> hit_pos;
    std::array<float, 3> hit_dir;
    void* critical_effect;
    std::uint32_t unk_54;
    std::uint32_t flags;
    float block_dt_mod;
    std::uint32_t ref_count;
};

struct CharacterContextView {
    std::array<std::byte, 0x10> header;
    std::uint32_t state;
};

struct CharacterControllerView {
    std::array<std::byte, 0x260> inherited;
    CharacterContextView character_context;
};

struct InterfaceManager {
    std::uint32_t flags;
    void* scene_graph_004;
    void* scene_graph_008;
    std::uint32_t menu_mode_flag;
    std::array<std::byte, 0x8C> pad_010;
    void* menu_root_tile;
    void* unk_0A0;
};

static_assert(sizeof(void*) == sizeof(std::uint32_t));
static_assert(offsetof(TESForm, type_id) == 0x04);
static_assert(offsetof(TESForm, ref_id) == 0x0C);
static_assert(sizeof(TESForm) == 0x18);
static_assert(offsetof(BGSListForm, list) == 0x18);
static_assert(offsetof(TESObjectREFR, base_form) == 0x1C);
static_assert(offsetof(TESObjectREFR, pos_x) == 0x2C);
static_assert(offsetof(TESObjectREFR, pos_y) == 0x30);
static_assert(offsetof(TESObjectREFR, pos_z) == 0x34);
static_assert(offsetof(TESObjectREFR, parent_cell) == 0x3C);
static_assert(sizeof(TESObjectREFR) == 0x54);
static_assert(offsetof(BaseProcess, process_level) == 0x28);
static_assert(offsetof(Actor, base_process) == 0x60);
static_assert(offsetof(Actor, av_owner) == 0x9C);
static_assert(offsetof(Actor, is_in_combat) == 0xF8);
static_assert(offsetof(Actor, is_swimming) == 0x141);
static_assert(offsetof(Actor, actor_mover) == 0x184);
static_assert(offsetof(PlayerCharacter, stealth_alerted) == 0x584);
static_assert(offsetof(PlayerCharacter, third_person) == 0x5A8);
static_assert(offsetof(PlayerCharacter, unk_5a9) == 0x5A9);
static_assert(offsetof(PlayerCharacter, stealth_in_combat) == 0x9A4);
static_assert(offsetof(PlayerCharacter, stealth_unseen) == 0x9A5);
static_assert(sizeof(PlayerCharacter) == 0x9BC);
static_assert(offsetof(EntryData, count_delta) == 0x04);
static_assert(offsetof(EntryData, type) == 0x08);
static_assert(offsetof(TESObjectWEAP, ammo_form) == 0xA8);
static_assert(offsetof(TESObjectWEAP, e_weapon_type) == 0xF4);
static_assert(offsetof(TESObjectWEAP, weapon_flags_1) == 0x100);
static_assert(offsetof(TESObjectWEAP, ammo_use) == 0x102);
static_assert(offsetof(TESObjectWEAP, num_projectiles) == 0x11E);
static_assert(offsetof(TESObjectWEAP, weapon_skill) == 0x15C);
static_assert(offsetof(ActorHitData, source) == 0x00);
static_assert(offsetof(ActorHitData, target) == 0x04);
static_assert(offsetof(ActorHitData, projectile) == 0x08);
static_assert(offsetof(ActorHitData, hit_location) == 0x10);
static_assert(offsetof(ActorHitData, health_dmg) == 0x14);
static_assert(offsetof(ActorHitData, limb_dmg) == 0x18);
static_assert(offsetof(ActorHitData, weapon) == 0x30);
static_assert(offsetof(ActorHitData, flags) == 0x58);
static_assert(offsetof(ActorHitData, block_dt_mod) == 0x5C);
static_assert(sizeof(ActorHitData) == 0x64);
static_assert(offsetof(CharacterControllerView, character_context) == 0x260);
static_assert(offsetof(CharacterControllerView, character_context.state) == 0x270);
static_assert(offsetof(InterfaceManager, menu_mode_flag) == 0x0C);
static_assert(offsetof(InterfaceManager, menu_root_tile) == 0x9C);
static_assert(offsetof(InterfaceManager, unk_0A0) == 0xA0);
static_assert(sizeof(InterfaceManager) == 0xA4);
} // namespace fallout3_adapter
