// PluginAbi.h: the POEFixer plugin ABI (pure C, v6), the binary contract between the host and the
// plugin DLLs. C++ plugins use the wrapper in PluginSDK.h; this file serves the wrapper and
// non-C++ bindings.
//
// Rules (read before editing):
//   * POD only: no C++ type crosses this boundary.
//   * The layout is frozen. New functions are APPENDED at the very END of HostAbi, a table the host
//     owns and the plugin only reads; never inside a service struct it embeds by value.
//     HostAbi::size_bytes says how much of the table a host has: check that it covers a tail
//     member before reading its pointer.
//   * NEVER grow a struct the host fills into a plugin's buffer (a `T* out`, or a struct inside
//     SnapshotAbi): the host writes its own sizeof and overruns older plugins. New data goes
//     through a new tail function with its own struct.
//   * A struct a visitor gets by const pointer survives growth at its end only in one direction: a
//     plugin built against the longer struct reads past the end of an older host's. Give a new one a
//     size_bytes (UnveilOptionAbi) or keep it frozen.
//   * A uintptr_t address field is an address in the GAME process, read through MemoryService,
//     unless its struct calls it a host-owned string: pass that to read_string (read_wstring for
//     UTF-16). A string handed to a visitor is valid for that visitor call; a string of a struct
//     the host fills into a plugin's buffer until this thread's next call of the same function
//     (older hosts guarantee less: read it at once, on the same thread).

#ifndef POEFIXER_PLUGIN_ABI_H
#define POEFIXER_PLUGIN_ABI_H

#include <stdint.h>
#include <stddef.h>
#include <wchar.h>
#include <Windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef PLUGIN_SDK_VERSION
#undef PLUGIN_SDK_VERSION
#endif
// Bump only on a breaking (non-append) change; the host refuses a plugin whose
// version differs.
#define PLUGIN_SDK_VERSION 6

// Host-made inventory id (NOT a game inventory id): the open Guild Stash tab, named "GuildStash1".
// Tell guild storage from the player's own stash by this id or by the "GuildStash" prefix. The game
// holds only the selected guild tab in memory, so one id covers the whole guild stash: switching
// tabs republishes it with the new tab's grid and items, closing the panel removes it.
#define PSDK_INVENTORY_ID_GUILD_STASH 10002

// The other host-made inventory ids, each with its InventoryServiceAbi::get_name.
//   PSDK_INVENTORY_ID_RITUAL_SHOP: the open Ritual shop ("Favours" window), "RitualShop".
//   PSDK_INVENTORY_ID_NPC_SHOP: the open tab of an NPC shop (the "Buy or Sell" window),
//     "NpcShop". By id only (get / enumerate_items / read_inventory_snapshot / scan):
//     enumerate never lists it, as a Ctrl+click on a vendor's stock buys it.
//   PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + k, k < PSDK_INVENTORY_ID_MERCHANT_TAB_COUNT: the
//     player's own merchant-shop tabs (the hideout merchant's "Manage Shop" window), every one
//     named "MerchantTab"; k is not the tab's number on screen. Only in the player's own
//     hideout, only tabs the player has shown in that window since entering it, and only
//     while a plugin keeps scanning them (a tab whose last reading is more than 5 s old reads
//     as absent). By id only: enumerate never lists them, as a Ctrl+click takes a listed item
//     out of the shop.
//   10004, "ItemContainer" (no constant): the open item window of a chest, by id only, as a
//     Ctrl+click there takes the item.
#define PSDK_INVENTORY_ID_RITUAL_SHOP        10001
#define PSDK_INVENTORY_ID_NPC_SHOP           10003
#define PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST 10100
#define PSDK_INVENTORY_ID_MERCHANT_TAB_COUNT 64

// Coarse entity classification (EntityInfoAbi::entity_type).
typedef enum {
    PSDK_ENTITY_TYPE_UNIDENTIFIED      = 0,
    PSDK_ENTITY_TYPE_CHEST             = 1,
    PSDK_ENTITY_TYPE_NPC               = 2,
    PSDK_ENTITY_TYPE_PLAYER            = 3,
    PSDK_ENTITY_TYPE_SHRINE            = 4,
    PSDK_ENTITY_TYPE_MONSTER           = 5,
    PSDK_ENTITY_TYPE_DELIRIUM_BOMB     = 6,
    PSDK_ENTITY_TYPE_DELIRIUM_SPAWNER  = 7,
    PSDK_ENTITY_TYPE_OTHER_IMPORTANT   = 8,
    PSDK_ENTITY_TYPE_ITEM              = 9,
    PSDK_ENTITY_TYPE_RENDERABLE        = 10,
    PSDK_ENTITY_TYPE_AREA_TRANSITION   = 11,
    PSDK_ENTITY_TYPE_EXPEDITION_MARKER = 12,
    PSDK_ENTITY_TYPE_EXPEDITION_REMNANT = 13,
    PSDK_ENTITY_TYPE_AZMERI_WISP       = 14,   /* Azmeri wisp deposit (Flotsam / Wildwood) */
} PsdkEntityType;

// Finer entity classification (EntityInfoAbi::entity_subtype).
typedef enum {
    PSDK_ENTITY_SUBTYPE_UNIDENTIFIED         = 0,
    PSDK_ENTITY_SUBTYPE_NONE                 = 1,
    PSDK_ENTITY_SUBTYPE_PLAYER_SELF          = 2,
    PSDK_ENTITY_SUBTYPE_PLAYER_OTHER         = 3,
    PSDK_ENTITY_SUBTYPE_CHEST_MAGIC          = 4,
    PSDK_ENTITY_SUBTYPE_CHEST_RARE           = 5,
    PSDK_ENTITY_SUBTYPE_EXPEDITION_CHEST     = 6,
    PSDK_ENTITY_SUBTYPE_BREACH_CHEST         = 7,
    PSDK_ENTITY_SUBTYPE_STRONGBOX            = 8,
    PSDK_ENTITY_SUBTYPE_JEWELLER_STRONGBOX   = 9,
    PSDK_ENTITY_SUBTYPE_RESEARCHER_STRONGBOX = 10,
    PSDK_ENTITY_SUBTYPE_LARGE_STRONGBOX      = 11,
    PSDK_ENTITY_SUBTYPE_OMEN_CHEST           = 12,
    PSDK_ENTITY_SUBTYPE_SPECIAL_NPC          = 13,
    PSDK_ENTITY_SUBTYPE_POI_MONSTER          = 14,
    PSDK_ENTITY_SUBTYPE_PINNACLE_BOSS        = 15,
    PSDK_ENTITY_SUBTYPE_WORLD_ITEM           = 16,
    PSDK_ENTITY_SUBTYPE_INVENTORY_ITEM       = 17,
} PsdkEntitySubtype;

// Special-case entity flags (EntityInfoAbi::entity_state).
typedef enum {
    PSDK_ENTITY_STATE_NONE                 = 0,
    PSDK_ENTITY_STATE_USELESS              = 1,
    PSDK_ENTITY_STATE_PLAYER_LEADER        = 2,
    PSDK_ENTITY_STATE_MONSTER_FRIENDLY     = 3,
    PSDK_ENTITY_STATE_PINNACLE_BOSS_HIDDEN = 4,
} PsdkEntityState;

// Distance band from the player (EntityInfoAbi::zone).
typedef enum {
    PSDK_NEARBY_NONE         = 0,
    PSDK_NEARBY_INNER_CIRCLE = 1,
    PSDK_NEARBY_OUTER_CIRCLE = 2,
    PSDK_NEARBY_FAR          = 3,
} PsdkNearbyZone;

// Engine state (SnapshotAbi::game_state). In-game data is valid only in IN_GAME.
typedef enum {
    PSDK_GAME_STATE_AREA_LOADING        = 0,
    PSDK_GAME_STATE_CHANGE_PASSWORD     = 1,
    PSDK_GAME_STATE_CREDITS             = 2,
    PSDK_GAME_STATE_ESCAPE              = 3,
    PSDK_GAME_STATE_IN_GAME             = 4,
    PSDK_GAME_STATE_PRE_GAME            = 5,
    PSDK_GAME_STATE_LOGIN               = 6,
    PSDK_GAME_STATE_WAITING             = 7,
    PSDK_GAME_STATE_CREATE_CHARACTER    = 8,
    PSDK_GAME_STATE_SELECT_CHARACTER    = 9,
    PSDK_GAME_STATE_DELETE_CHARACTER    = 10,
    PSDK_GAME_STATE_LOADING             = 11,
    PSDK_GAME_STATE_NOT_LOADED          = 12,
    // The host's own GameStateTypes numbers these two the other way round (unknown 12, not loaded
    // 13); Bridge_Game.cpp maps them, so NOT_LOADED stays 12 for plugins already built.
    PSDK_GAME_STATE_UNKNOWN             = 13,
} PsdkGameState;

// Event kinds for EventsService::subscribe.
typedef enum {
    PSDK_EVENT_AREA_CHANGE   = 0,
    PSDK_EVENT_FRAME         = 1,
    PSDK_EVENT_GAME_ATTACHED = 2,
    PSDK_EVENT_GAME_DETACHED = 3,
} PsdkEventKind;

// Mod list a ModAbi came from (passed to PsdkModVisitorFn).
typedef enum {
    PSDK_MOD_KIND_IMPLICIT  = 0,
    PSDK_MOD_KIND_EXPLICIT  = 1,
    PSDK_MOD_KIND_ENCHANT   = 2,
    PSDK_MOD_KIND_HELLSCAPE = 3,
    PSDK_MOD_KIND_CRUCIBLE  = 4,
} PsdkModKind;

// Origin of an enumerated stat (passed to PsdkStatVisitorFn).
typedef enum {
    PSDK_STAT_SOURCE_ITEMS = 0,
    PSDK_STAT_SOURCE_BUFFS = 1,
} PsdkStatSource;

// Component PODs, each filled by the matching ComponentsServiceAbi::read_* from a component address
// (see ComponentAddressesAbi). valid == 0: the read failed or the entity lacks that component.

// A single resource pool (life/mana/ES).
typedef struct {
    int32_t valid;
    int32_t current;
    int32_t total;
    int32_t reserved_flat;
    int32_t reserved_percent;
    float   regeneration;
} VitalAbi;

typedef struct {
    int32_t valid;
    int32_t _pad;
    VitalAbi health;
    VitalAbi mana;
    VitalAbi energy_shield;
    uintptr_t address;
    uintptr_t owner_address;
} LifeAbi;

// World position + model bounds. terrain_height is rounded to 4 decimals; owner_address is always 0.
typedef struct {
    int32_t valid;
    float   world_x, world_y, world_z;
    float   model_bounds_x, model_bounds_y, model_bounds_z;
    float   terrain_height;
    uintptr_t address;
    uintptr_t owner_address;
} RenderAbi;

// reaction: raw faction byte; is_friendly: the player's side (the low seven bits
// read 1), as the host itself decides it.
typedef struct {
    int32_t valid;
    int32_t reaction;
    int32_t is_friendly;
    uintptr_t address;
    uintptr_t owner_address;
} PositionedAbi;

typedef struct {
    int32_t valid;
    int32_t is_targetable;
    int32_t is_highlightable;
    int32_t is_targeted_by_player;
    int32_t hidden_from_player;
    int32_t meets_quest_state;
    int32_t meets_item_requirements;
} TargetableAbi;

typedef struct {
    int32_t valid;
    int32_t is_opened;
    int32_t is_label_visible;
} ChestAbi;

typedef struct {
    int32_t valid;
    int32_t is_used;
} ShrineAbi;

// max_size is the item type's normal stack size, 0 when it could not be read.
typedef struct {
    int32_t valid;
    int32_t current_size;
    int32_t max_size;
} StackAbi;

typedef struct {
    int32_t valid;
    int32_t current;
    int32_t per_use_charges;
} ChargesAbi;

// name_addr is a host-owned UTF-8 string (read_string): the character name.
typedef struct {
    int32_t  valid;
    uint32_t xp;
    uint8_t  level;
    uint8_t  _pad0[3];
    uint32_t _pad1;
    uintptr_t name_addr;
} PlayerAbi;

// path_addr is a host-owned string (read_string).
typedef struct {
    int32_t  valid;
    uint32_t id;
    uintptr_t path_addr;
} AnimatedAbi;

typedef struct {
    int32_t valid;
    int16_t current_state;
    int16_t _pad;
} TransitionableAbi;

typedef struct {
    int32_t valid;
    int32_t is_closed;
    int32_t is_blocked;
} TriggerableBlockageAbi;

// dat_row_addr: GAME address of the icon's MinimapIcons.dat row. The row starts with a pointer to
// the icon's UTF-16 path: read that pointer (MemoryServiceAbi::read), then read_wstring on it.
typedef struct {
    int32_t valid;
    int32_t _pad;
    uintptr_t dat_row_addr;
} MinimapIconAbi;

typedef struct {
    int32_t valid;
    int32_t states_count;
    uintptr_t states_ptr;
} StateMachineAbi;

// width/height: the item's grid footprint. base_type_name_addr is a host-owned UTF-8 string, the
// localized display name (non-ASCII characters are '?' on hosts before desktop 347).
typedef struct {
    int32_t valid;
    uint8_t width;
    uint8_t height;
    uint8_t _pad[2];
    uintptr_t base_type_name_addr;
} BaseAbi;

// rarity: 0 normal, 1 magic, 2 rare, 3 unique. The mods themselves: enumerate_item_mods.
typedef struct {
    int32_t valid;
    int32_t is_identified;
    int32_t is_corrupted;
    int32_t is_split;
    int32_t is_mirrored;
    int32_t is_relic;
    int32_t is_synthesised;
    int32_t rarity;
    int32_t item_level;
    int32_t required_level;
    int32_t crafted_mod_count;
} ModsAbi;

// Per-entity item-mod summary (InventoryService::read_item_mods_summary), the same flags as
// ModsAbi; older hosts always answer 0 for split, mirrored, relic and synthesised. Mirrored is
// proven on the live client; the other three are given as the game stores them.
typedef struct {
    int32_t rarity;
    int32_t item_level;
    int32_t required_level;
    int32_t crafted_mod_count;
    int32_t is_identified;
    int32_t is_corrupted;
    int32_t is_split;
    int32_t is_mirrored;
    int32_t is_relic;
    int32_t is_synthesised;
    int32_t valid;
} ItemModsSummaryAbi;

// Stat values are walked via enumerate_stats.
typedef struct {
    int32_t valid;
    int32_t current_weapon_index;   // 0-based: 0 = weapon set 1
    int32_t is_shapeshifted;
} StatsAbi;

// Animation only; the current action is read_actor_action (ActorActionAbi). animation_name_addr is
// a host-owned string.
typedef struct {
    int32_t valid;
    int32_t animation_id;
    uintptr_t animation_name_addr;
} ActorAbi;

// A unit's movement route: grid waypoints, node_count valid entries.
// Filled by HostAbi::read_pathfinding from an ENTITY address.
typedef struct {
    int32_t valid;
    int32_t node_count;
    struct { int32_t x, y; } nodes[64];
} PathfindingAbi;

// A unit's current action: the game's raw flags bitmask (bit 0x800 = using an
// ability since PoE2 1.0, 0x400 before; 0x80 = moving) + target grid cell.
// Filled by HostAbi::read_actor_action from an Actor address.
typedef struct {
    int32_t valid;
    int32_t flags;
    int32_t dest_x;
    int32_t dest_y;
} ActorActionAbi;

// A ground effect (the "GroundEffect" component on a
// Metadata/Effects/Spells/ground_effects/VisibleServerGroundEffect entity).
// Filled by HostAbi::read_ground_effect from an ENTITY address — the host
// resolves the component and its groundeffects.datc64 row. Lets a plugin tell
// apart the many same-pathed ground effects (Shocked/Ignited/Caustic/...).
// The *_addr fields are host-owned UTF-16 strings (game addresses until desktop
// 425): resolve with MemoryService::read_wstring (FetchWString), before this
// thread's next read_ground_effect; 0 means that column is unset for this
// variant. The two *_row fields are raw dat-row pointers (valid for the
// session) for advanced cross-referencing.
typedef struct {
    int32_t   valid;
    float     radius;                  // world units (e.g. 190.0); 0 = unset by this variant
    uintptr_t type_id_addr;            // groundeffecttypes.Id — the stable key, e.g. "ShockedGround"
    uintptr_t end_effect_addr;         // end behaviour: "fadeout" / "close" / "end"
    uintptr_t buff_visual1_addr;       // buffvisuals.Id, e.g. "ground_fire_burn_white" (0 if unset)
    uintptr_t buff_visual2_addr;       // buffdefinitions.Name, e.g. "ground_tar_gold" (0 if unset)
    uintptr_t ao_file_addr;            // first .ao/.aoc visual path (0 if none)
    uintptr_t ground_effects_row;      // raw groundeffects.datc64 row pointer
    uintptr_t ground_effect_types_row; // raw groundeffecttypes.datc64 row pointer
} GroundEffectAbi;

// One monster modifier from an ObjectMagicProperties component (HostAbi::enumerate_monster_mods),
// readable the moment the monster spawns, before any buff it causes. The three *_addr fields are
// host-owned strings; metadata_addr is empty for a mod that is no monster mod.
typedef struct {
    uintptr_t id_addr;            // Mods.dat Id, e.g. "MonsterAbyssLightlessFaction1"
    uintptr_t display_name_addr;  // Mods.dat Name (display), e.g. "Abyssal"; localized UTF-8
    uintptr_t metadata_addr;      // Mods.dat MonsterMetadata, e.g. "Metadata/.../LightlessWells"
    uint32_t  hash32;             // Mods.dat HASH32, e.g. 0xBFDA2A36
    uint16_t  hash16;             // Mods.dat HASH16, e.g. 0x63D1
    int16_t   generation_type;    // 1=Prefix 2=Suffix 3=Implicit
} MonsterModAbi;

typedef int32_t (*PsdkMonsterModVisitorFn)(const MonsterModAbi* mod, void* userdata);

typedef struct {
    int32_t valid;
    int32_t _pad;
    uintptr_t entity_owner_addr;
} NpcAbi;

typedef struct {
    int32_t valid;
    int32_t _pad;
    uintptr_t entity_owner_addr;
} DiesAfterTimeAbi;

// Presence marker; walk the actual buffs via enumerate_buffs.
typedef struct {
    int32_t valid;
} BuffsAbi;

// One active/usable skill (enumerate_active_skills). name_addr is host-owned; the four *_addr
// fields after equipment_info_packed are game addresses. current_size is always 0.
typedef struct {
    int32_t  current_size;
    int32_t  total_uses;
    int32_t  use_stage;
    int32_t  cast_type;
    int32_t  total_cooldown_ms;
    int32_t  can_be_used;
    uintptr_t name_addr;
    int32_t  max_uses;
    int32_t  total_active_cooldowns;
    uint32_t equipment_info_packed;
    int32_t  _pad;
    uintptr_t granted_effects_per_level_addr;
    uintptr_t active_skills_dat_addr;
    uintptr_t granted_effect_stat_sets_per_level_addr;
    uintptr_t skill_details_addr;
    // Place on the visible main skill bar, 0-based; -1 for a skill that is not socketed on that bar
    // directly (a command / linked sub-skill, a support, an ascendancy or a movement skill).
    // is_on_skill_bar = (skill_slot_index != -1), and at most one skill answers each slot: the icon
    // drawn there. The host decodes it from equipment_info_packed (components/SkillBarDecode.h).
    int32_t  skill_slot_index;
    int32_t  is_on_skill_bar;
} ActiveSkillAbi;

// One active buff/debuff (enumerate_buffs). name_addr is host-owned.
typedef struct {
    float    total_time;
    float    time_left;
    int16_t  charges;
    int16_t  flask_slot;
    int16_t  effectiveness;
    int16_t  _pad;
    uint32_t source_entity_id;
    uint32_t _pad1;
    uintptr_t name_addr;
} BuffAbi;

// Per-entity component addresses; 0 = the entity does not have that component.
// Pass a non-zero field to the matching ComponentsServiceAbi::read_* call.
// FROZEN: embedded by value in SnapshotAbi and filled into plugin buffers.
typedef struct {
    uintptr_t render, positioned, life, targetable;
    uintptr_t chest, shrine, player, npc;
    uintptr_t buffs;
    uintptr_t world_item, area_transition, minimap_icon;
    uintptr_t stats, actor, animated, base;
    uintptr_t charges, mods, stack, transitionable;
    uintptr_t state_machine, dies_after_time;
    uintptr_t triggerable_blockage, omp;
} ComponentAddressesAbi;

// One entity. grid_x/y are grid cells, world_* world units. path_addr and player_name_addr are
// host-owned UTF-16 strings (read_wstring); tgt_path_addr is unused and reads empty. address is the
// entity's base: what the calls that take an ENTITY address want.
typedef struct {
    uint32_t  id;
    int32_t   _pad0;
    uintptr_t address;
    uintptr_t entity_details_address;
    uintptr_t render_component_address;
    int32_t   entity_type;
    int32_t   entity_subtype;
    int32_t   entity_state;
    int32_t   rarity;
    int32_t   reaction;
    int32_t   zone;
    float     grid_x, grid_y;
    float     terrain_height;
    float     world_x, world_y, world_z;
    float     model_bounds_z;
    int32_t   hp_current, hp_max;
    int32_t   es_current, es_max;
    int32_t   is_valid;
    int32_t   is_sleeping;
    int32_t   is_chest_opened;
    uintptr_t path_addr;
    uintptr_t player_name_addr;
    uintptr_t tgt_path_addr;
} EntityInfoAbi;

// Large/minimap transform for placing world points on the map.
typedef struct {
    float center_x, center_y;
    float size_x, size_y;
    float shift_x, shift_y;
    float default_shift_x, default_shift_y;
    float zoom;
    float scale;
    int32_t is_visible;
} MapDataAbi;

typedef struct {
    int32_t  current_hp, max_hp, hp_percent;
    int32_t  current_es, max_es, es_percent;
    int32_t  current_mp, max_mp, mp_percent;
    int32_t  is_town_or_hideout;
    int32_t  is_paused;
    int32_t  is_valid;
} VitalsAbi;

// One-shot world snapshot (GameServiceAbi::get_snapshot). Entities, inventories and buffs come from
// their own services. world_to_screen_matrix is row-major; area_name_addr and area_hash_addr are
// host-owned strings (read_string). FROZEN: filled into a plugin buffer.
typedef struct {
    int32_t game_state;
    int32_t current_area_level;
    int32_t is_town;
    int32_t is_hideout;
    int32_t is_paused;
    int32_t is_skill_tree_visible;
    int32_t is_attached;
    int32_t is_window_valid;
    int32_t game_window_foreground;
    int32_t screen_width;
    int32_t screen_height;
    float   world_to_grid_convertor;
    uint64_t last_update_time;
    uint64_t area_change_counter;
    DWORD   process_id;
    uint32_t _pad_dword;
    HWND    game_window;
    uintptr_t area_name_addr;
    uintptr_t area_hash_addr;
    EntityInfoAbi player;
    ComponentAddressesAbi player_components;
    MapDataAbi large_map;
    MapDataAbi mini_map;
    VitalsAbi  vitals;
    float world_to_screen_matrix[16];
} SnapshotAbi;

// One inventory item (enumerate_items, read_inventory_snapshot). slot_x/y are grid cells. screen_*
// is the item's on-screen rect where the host knows one (tabs whose cells are no uniform grid, shop
// and chest windows); with screen_valid == 0 it is grid_screen + slot * cell_size of its InventoryAbi.
// rarity, item_level, required_level, is_identified, is_corrupted and crafted_mod_count are ALWAYS 0
// here, which keeps a scan cheap: read them per item with read_item_rarity / read_item_mods_summary.
// base_type_name_addr / unique_name_addr are host-owned UTF-8 strings in the game client's language
// (non-ASCII characters are '?' on hosts before desktop 347). An identified rare's random name is
// in unique_name too: a name there is no sign of a unique. path_addr is the ASCII metadata path.
typedef struct {
    uintptr_t address;
    int32_t   slot_x;
    int32_t   slot_y;
    int32_t   width;
    int32_t   height;
    int32_t   stack_count;
    int32_t   rarity;
    int32_t   item_level;
    int32_t   required_level;
    int32_t   is_identified;
    int32_t   is_corrupted;
    int32_t   is_currency;
    int32_t   crafted_mod_count;
    uintptr_t path_addr;
    uintptr_t base_type_name_addr;
    uintptr_t unique_name_addr;
    float     screen_x;
    float     screen_y;
    float     screen_w;
    float     screen_h;
    int32_t   screen_valid;
} InventoryItemAbi;

// A belt flask slot (FlasksServiceAbi). valid == 0 for an empty slot. name_addr / base_type_addr
// are host-owned UTF-8 strings in the game client's language, path_addr is the ASCII metadata path.
typedef struct {
    int32_t   valid;
    uintptr_t entity_address;
    int32_t   slot_index;
    int32_t   charges_current;
    int32_t   per_use_base;
    int32_t   per_use_effective;
    int32_t   usable;
    int32_t   active;
    int32_t   is_life;
    int32_t   is_mana;
    int32_t   slot_x;
    int32_t   slot_y;
    int32_t   mod_count;
    uintptr_t name_addr;
    uintptr_t base_type_addr;
    uintptr_t path_addr;
} FlaskAbi;

// A belt charm slot (FlasksServiceAbi). valid == 0 for an empty slot. Strings as in FlaskAbi.
typedef struct {
    int32_t   valid;
    uintptr_t entity_address;
    int32_t   slot_index;
    int32_t   charges_current;
    int32_t   per_use_base;
    int32_t   active;
    int32_t   slot_x;
    int32_t   slot_y;
    int32_t   mod_count;
    uintptr_t name_addr;
    uintptr_t base_type_addr;
    uintptr_t path_addr;
} CharmAbi;

// Inventory metadata (InventoryServiceAbi::get); its items come from enumerate_items.
// server_request_counter is the game's change counter of the inventory; 0 on hosts up to desktop 425.
typedef struct {
    int32_t   inventory_id;
    int32_t   total_boxes_x;
    int32_t   total_boxes_y;
    int32_t   server_request_counter;
    uintptr_t address;
    float     grid_screen_x, grid_screen_y;
    float     cell_size;
    int32_t   grid_valid;
} InventoryAbi;

// One mod (enumerate_item_mods). generation_type: 1=prefix 2=suffix 3=implicit. The *_addr fields
// are host-owned strings: name and stat_key are the same text, the mod's first stat key (ASCII, not
// display text); affix_name is the localized affix name in UTF-8.
typedef struct {
    int32_t generation_type;
    float   value0;
    float   value1;
    uintptr_t name_addr;
    uintptr_t stat_key_addr;
    uintptr_t affix_name_addr;
    // Identity: many mods share a stat key, so tell mods apart by these two (Mods.dat).
    uintptr_t id_addr;   // Mods.dat Id, e.g. "JewelRadiusCooldownSpeed"; "" if unset
    uint32_t  hash32;    // Mods.dat HASH32
} ModAbi;

// One UI element (UiServiceAbi::read). string_id_addr is the GAME address of the element's
// std::wstring with its localized text: read it with read_std_wstring, or call get_text.
typedef struct {
    uintptr_t parent_addr;
    int32_t   child_count;
    float     relative_x, relative_y;
    float     position_mod_x, position_mod_y;
    float     unscaled_width, unscaled_height;
    float     local_scale_multiplier;
    uint32_t  flags;
    uint16_t  element_type;
    uint8_t   scale_index;
    int32_t   is_visible;
    int32_t   has_position_modifier;
    uintptr_t string_id_addr;
    int32_t   valid;
} UiElementAbi;

// Precomputed map transform (scale_x/y are cos/sin*scale) for grid->screen.
typedef struct {
    float center_x, center_y;
    float scale_x, scale_y;
    float player_grid_x, player_grid_y;
    int32_t is_visible;
} MapTransformAbi;

// A loaded terrain tile location (enumerate_tgt_locations). path_addr is a host-owned string.
typedef struct {
    int32_t tile_x;
    int32_t tile_y;
    float   x;
    float   y;
    uintptr_t path_addr;
} TgtLocationAbi;

// Owning view over a walkable-grid snapshot. The buffer is 4-bit packed, two cells per byte: row gy
// starts at gy * (width / 2), an even gx is the low nibble and an odd gx the high one, non-zero =
// walkable; `width` counts cells, `height` rows. The buffer lives until release(opaque) (the C++
// wrapper calls it); a new area has a new buffer, so take a new handle then.
typedef struct {
    const uint8_t* data;
    int32_t width;
    int32_t height;
    void* opaque;
    void (*release)(void*);
} WalkableGridHandleAbi;

// Owning view over a height-grid snapshot, one float per cell, row-major. Released the same way.
typedef struct {
    const float* data;
    int32_t width;
    int32_t height;
    void* opaque;
    void (*release)(void*);
} HeightGridHandleAbi;

// Visitor callbacks. Return non-zero to continue iterating, 0 to stop early. Every pointer and
// string passed in is valid ONLY for the duration of the call: copy it to keep it.
typedef int32_t (*PsdkEntityVisitorFn)(const EntityInfoAbi* e,
                                         const ComponentAddressesAbi* comps,
                                         void* userdata);
typedef int32_t (*PsdkInventoryVisitorFn)(const InventoryAbi* inv, void* userdata);
typedef int32_t (*PsdkInventoryItemVisitorFn)(const InventoryItemAbi* item, void* userdata);
typedef int32_t (*PsdkModVisitorFn)(const ModAbi* mod, PsdkModKind mod_kind, void* userdata);

// One rendered area/map modifier line, UTF-8 (HostAbi::enumerate_area_mods).
typedef int32_t (*PsdkAreaModVisitorFn)(uint32_t stat_row_index, int32_t value,
                                        const char* text, void* userdata);

// One area/map modifier line with its stat identity (HostAbi::enumerate_area_mods_ex).
// Frozen: new per-mod data comes through a new HostAbi tail function.
typedef struct {
    uint32_t    stat_row_index;  // runtime stat key = Stats.dat row index + 1 (the
                                 // numbering enumerate_skill_stats uses); moves when
                                 // a patch inserts Stats.dat rows
    int32_t     value;           // raw final stat value
    const char* text;            // rendered panel line, UTF-8
    const char* stat_id;         // Stats.dat Id ("map_item_drop_rarity_+%"), ASCII,
                                 // never NULL ("" if unknown); the string stays the
                                 // same across patches. Text and Id come from the
                                 // same row of the host's map-mod table
} AreaModAbi;
typedef int32_t (*PsdkAreaModExVisitorFn)(const AreaModAbi* mod, void* userdata);

// One generated room of the current area (HostAbi::enumerate_area_rooms): the AreaGraph rooms the
// host Radar matches its room targets (room_targets.json RoomPattern) against.
// Frozen: new per-room data comes through a new HostAbi tail function.
typedef struct {
    const char* name;            // room resource path, UTF-8, e.g.
                                 // "Metadata/Terrain/Gallows/Act1/1_11/Rooms/Ritual_02.arm"
    int32_t     min_tile_x;      // tile bounds as the game stores them; one tile
    int32_t     min_tile_y;      // spans 23 grid cells, so the room covers grid
    int32_t     max_tile_x;      // min_tile * 23 .. max_tile * 23 on each axis
    int32_t     max_tile_y;      // (the rectangle the Radar's room picker draws)
    float       grid_x;          // room centre in grid cells, (min + max) / 2 * 23:
    float       grid_y;          // the Radar's room-target point before it snaps
                                 // to a walkable cell; may itself be unwalkable
    uint32_t    graph_index;     // which area graph / which room in it; with the
    uint32_t    room_index;      // name and bounds this identifies the room
} AreaRoomAbi;
typedef int32_t (*PsdkAreaRoomVisitorFn)(const AreaRoomAbi* room, void* userdata);

// ui_find_elements match kinds (HostAbi::ui_find_elements).
#define PSDK_UI_MATCH_CONTROL_NAME        0   // control name == text
#define PSDK_UI_MATCH_CONTROL_NAME_PREFIX 1   // control name starts with text
#define PSDK_UI_MATCH_STRING_ID           2   // localized StringId == text

// set_entity_scan_flags bits (HostAbi::set_entity_scan_flags), OR-combined.
#define PSDK_SCAN_INCLUDE_SLEEPING 0x1u   // also read the sleeping map and the decoration ids
#define PSDK_SCAN_STASH_OBJECTS    0x2u   // keep the stash-object list (implies INCLUDE_SLEEPING)

// Stash domains (StashObjectAbi::domain, enumerate_stash_tabs).
#define PSDK_STASH_DOMAIN_OWN   0   // the player's own stash (Metadata/MiscellaneousObjects/Stash...)
#define PSDK_STASH_DOMAIN_GUILD 1   // the guild stash (.../GuildStash...)

// Controller buttons (HostAbi::gamepad_pulse): the host's own controller codes,
// the same numbers AutoPot and Hotkeys store. The Guide button cannot be sent.
#define PSDK_GAMEPAD_A          0x1000
#define PSDK_GAMEPAD_B          0x1001
#define PSDK_GAMEPAD_X          0x1002
#define PSDK_GAMEPAD_Y          0x1003
#define PSDK_GAMEPAD_START      0x1004
#define PSDK_GAMEPAD_BACK       0x1005
#define PSDK_GAMEPAD_DPAD_UP    0x1006
#define PSDK_GAMEPAD_DPAD_DOWN  0x1007
#define PSDK_GAMEPAD_DPAD_LEFT  0x1008
#define PSDK_GAMEPAD_DPAD_RIGHT 0x1009
#define PSDK_GAMEPAD_LB         0x100A
#define PSDK_GAMEPAD_RB         0x100B
#define PSDK_GAMEPAD_LS         0x100C   // left stick click
#define PSDK_GAMEPAD_RS         0x100D   // right stick click
#define PSDK_GAMEPAD_LT         0x100E   // left trigger, fully pressed
#define PSDK_GAMEPAD_RT         0x100F   // right trigger, fully pressed

// gamepad_pulse flags. Unknown bits refuse the pulse (BAD_ARGUMENT).
#define PSDK_GAMEPAD_WITH_LT    0x1u     // hold the left trigger for the same time (LT + button)

// gamepad_pulse results.
#define PSDK_GAMEPAD_PULSE_ADMITTED         1   // the press is on its way to the game
#define PSDK_GAMEPAD_PULSE_REFUSED          0   // not now: nothing pressed, retry later. With status
                                                // READY: the button's repeat gap, or readiness is being
                                                // refreshed; else the status says why
#define PSDK_GAMEPAD_PULSE_BAD_ARGUMENT    -1   // unknown button (or Guide) or unknown flag bits
#define PSDK_GAMEPAD_PULSE_NOT_REQUESTED   -2   // this plugin holds no gamepad_request_output
#define PSDK_GAMEPAD_PULSE_HOST_AUTOMATION -3   // host automation drives the game's input
                                                // (get_host_automation_active): nothing stays pressed
#define PSDK_GAMEPAD_PULSE_NOT_ENABLED     -4   // the token is not an enabled plugin

// Controller output status (GamepadStatusAbi::status).
#define PSDK_GAMEPAD_STATUS_IDLE                   0   // no producer asks for controller output
#define PSDK_GAMEPAD_STATUS_WAITING_FOR_GAME       1   // not attached, not in game, or no game data
#define PSDK_GAMEPAD_STATUS_NO_CONTROLLER          2   // the game has no controller selected
#define PSDK_GAMEPAD_STATUS_KEYBOARD_MODE          3   // the game is in mouse / keyboard mode
#define PSDK_GAMEPAD_STATUS_READY                  4   // pulses reach the game's controller now
#define PSDK_GAMEPAD_STATUS_UNSUPPORTED_BUILD      5   // this game build is not verified for it
#define PSDK_GAMEPAD_STATUS_BUSY                   6   // temporarily busy, resumes by itself: the host is still
                                                       // checking the game or finishing a change, or another
                                                       // POEFixer owns the game's output
#define PSDK_GAMEPAD_STATUS_ERROR                  7   // controller output failed (it recovers)
#define PSDK_GAMEPAD_STATUS_UNSUPPORTED_CONTROLLER 8   // only hosts before desktop 374: the selected controller
                                                       // was not XInput
#define PSDK_GAMEPAD_STATUS_FOREIGN_HOOK           9   // another tool modifies controller input
#define PSDK_GAMEPAD_STATUS_INCOMPATIBLE_BRIDGE   10   // an old controller bridge: restart the game
#define PSDK_GAMEPAD_STATUS_NOT_IN_FRONT          11   // ready, but another window is in front (POEFixer's
                                                       // own menu window too): presses are refused

// Installed game-data groups (HostAbi::get_game_data_revision, desktop 371).
#define PSDK_GAMEDATA_GROUP_RADAR_ICONS 1   // the radar icon atlas (Resources/radar/icons.png)
#define PSDK_GAMEDATA_GROUP_DAT_SCHEMA  2   // the .dat schema (Resources/dat-schema/schema.min.json)

// An item's listing state (ItemListingAbi::flags), OR-combined.
#define PSDK_LISTING_HAS_NOTE      0x01u   // the item carries a note (an empty note counts as none)
#define PSDK_LISTING_HAS_PRICE     0x02u   // the note holds a price: amount and currency are set
#define PSDK_LISTING_LOCKED        0x04u   // the game shows the padlock; lock_until_unix estimates its end
#define PSDK_LISTING_EDIT_GRACE    0x08u   // the short grace after a price change, before the lock begins
#define PSDK_LISTING_SECURED       0x10u   // the game marks the listing as secured by a buyer
                                           // (the item tooltip's line)
#define PSDK_LISTING_CANNOT_REMOVE 0x20u   // the game marks the listing as one the seller cannot
                                           // take out now

// The note's leading word (ItemListingAbi::price_kind), compared case-insensitively.
#define PSDK_LISTING_PRICE_NONE  0   // no note, or a note that starts with another word
#define PSDK_LISTING_PRICE_BO    1   // "~b/o"   buyout
#define PSDK_LISTING_PRICE_PRICE 2   // "~price"
#define PSDK_LISTING_PRICE_ABO   3   // "~a/b/o"
#define PSDK_LISTING_PRICE_EABO  4   // "=a/b/o"
#define PSDK_LISTING_PRICE_SKIP  5   // "~skip"  never priced: HAS_PRICE is never set with it

// One stash object of the current area (HostAbi::enumerate_stash_objects), from the host's
// stash-object list: every entity whose path names a stash of either domain, those the entity list
// drops (invalid flag) included. Frozen: new data comes through a new HostAbi tail function.
typedef struct StashObjectAbi {
    uint32_t    entity_id;
    int32_t     domain;          // PSDK_STASH_DOMAIN_OWN / _GUILD
    int32_t     rank;            // 2 = the domain's unskinned object (Stash / GuildStash),
                                 // 1 = another stash of the domain (a skin, an affinity or
                                 // a pet stash); objects arrive rank 2 first
    float       world_x, world_y, world_z;
    float       grid_x, grid_y;  // world / world-to-grid ratio
    uintptr_t   entity_address;  // game entity base (0 when unknown)
    const char* path;            // ASCII metadata path, e.g.
                                 // "Metadata/MiscellaneousObjects/StashSkins/FairgravesGuildStash"
} StashObjectAbi;
typedef int32_t (*PsdkStashObjectVisitorFn)(const StashObjectAbi* obj, void* userdata);

// One skill an item grants (HostAbi::enumerate_item_granted_skills): a skill gem the item carries,
// such as the skill an amulet rolled or the one a staff or a sceptre grants.
// Frozen: new per-skill data comes through a new HostAbi tail function.
typedef struct GrantedSkillAbi {
    uintptr_t   gem_entity;      // the gem's entity; changes whenever the game re-sends the item
    int32_t     index;           // position in the item's list (0-based)
    int32_t     level;           // the gem's level (1-40); -1 when unreadable
    const char* path;            // ASCII metadata path of the gem; compare case-insensitively
    const char* name;            // the gem's name in the game's language (usually the skill's
                                 // name), UTF-8
} GrantedSkillAbi;               // 32 bytes
typedef int32_t (*PsdkGrantedSkillVisitorFn)(const GrantedSkillAbi* skill, void* userdata);

// One offer of the Well of Souls window (HostAbi::enumerate_unveil_options): a modifier the game
// offers, after Reveal, for the item in the well's slot. Unlike the frozen visitor structs above,
// this one may grow at its end: the host sets size_bytes to the sizeof of its own UnveilOptionAbi,
// and a reader trusts a field only when the field lies wholly within size_bytes.
typedef struct UnveilOptionAbi {
    uint32_t    size_bytes;        // sizeof(UnveilOptionAbi) as the host was built
    int32_t     index;             // the game's option number, 0-based, in display order
    int32_t     selected;          // 1 = the offer the player clicked (Confirm not pressed yet)
    int32_t     generation_type;   // 1 prefix, 2 suffix or 3 (Mods.dat GenerationType 3); a mod of
                                   // any other type makes the whole call -1
    int32_t     level;             // Mods.dat Level of the row
    uint32_t    hash32;            // Mods.dat HASH32
    int32_t     tier;              // 1 = best for the slot item's class (the number the game's
                                   // advanced tooltip shows); 0 = no tier known
    int32_t     tier_count;        // tiers of this mod for that class; 0 when tier is 0
    int32_t     value_count;       // entries used in values (0-8)
    int32_t     values[8];         // the rolled raw stat values in the mod's stat order (as
                                   // InventoryService::ReadItemMods gives an item's mods)
    uintptr_t   item_entity;       // the item in the slot (the inventory named "Unveiling1");
                                   // 0 when unreadable
    const char* id;                // Mods.dat Id, ASCII
    const char* affix_name;        // the affix name in the game's language, UTF-8
} UnveilOptionAbi;                 // 96 bytes
typedef int32_t (*PsdkUnveilOptionVisitorFn)(const UnveilOptionAbi* option, void* userdata);

// One mod of an item with all its values (HostAbi::enumerate_item_mods_ex). Like UnveilOptionAbi it may grow at its
// end: the host sets size_bytes to its own sizeof, and a reader trusts a field only when it lies wholly within it.
typedef struct ItemModExAbi {
    uint32_t    size_bytes;        // sizeof(ItemModExAbi) as the host was built
    int32_t     kind;              // PsdkModKind; crucible mods come as HELLSCAPE, as in enumerate_item_mods_by_entity
    int32_t     index;             // position in that kind's list, 0-based
    int32_t     generation_type;   // 1 prefix, 2 suffix, 3 implicit (Mods.dat GenerationType)
    uint32_t    hash32;            // Mods.dat HASH32
    int32_t     value_count;       // entries used in values (0-8); 0 = the mod has no value, or its values were
                                   // not readable
    int32_t     values[8];         // the rolled raw values in the mod's stat order
    int32_t     stat_key_count;    // entries used in stat_keys; 0 = a mod without a stat key. It can be less than
                                   // value_count: the host finds the keys of a mod's first four stats only
    int32_t     reserved;          // 0
    const char* id;                // Mods.dat Id, ASCII
    const char* affix_name;        // the affix name in the game's language, UTF-8
    const char* stat_keys[8];      // stat_keys[i] is the stat key of values[i], ASCII; NULL past stat_key_count
} ItemModExAbi;                    // 144 bytes
typedef int32_t (*PsdkItemModExVisitorFn)(const ItemModExAbi* mod, void* userdata);

// ItemDetailsAbi::flags, OR-combined.
#define PSDK_ITEM_HAS_QUALITY 0x1u   // the item states a quality of its own (0 % included)
#define PSDK_ITEM_HAS_SOCKETS 0x2u   // the item can have sockets (socket_count may be 0)

// An item's quality, sockets and gem level (HostAbi::read_item_details). Standalone struct owned by the plugin: the host
// fills only what size_bytes covers (at least through flags), writes the number of bytes it filled back into size_bytes
// and leaves the rest untouched; fields are only ever appended.
typedef struct ItemDetailsAbi {
    uint32_t size_bytes;       // sizeof(ItemDetailsAbi) as the plugin was built
    uint32_t flags;            // PSDK_ITEM_*
    int32_t  quality;          // percent, 0-255; -1 without PSDK_ITEM_HAS_QUALITY: not known, which is not 0 %. Amulets,
                               // rings and belts state none, whatever their tooltip shows
    int32_t  socket_count;     // 0-6, empty sockets included
    int32_t  socketed_count;   // sockets with something in them; one visitor call each
    int32_t  gem_level;        // a gem's own level (1-40), without what gear and passives add; 0 = the item is no gem;
                               // -1 = a gem whose level the host does not trust
} ItemDetailsAbi;              // 24 bytes

// What stands in one socket of an item: a rune, a soul core or a jewel, or in a skill gem's socket a support gem or
// another skill gem. May grow at its end behind size_bytes, as UnveilOptionAbi.
typedef struct SocketedItemAbi {
    uint32_t    size_bytes;    // sizeof(SocketedItemAbi) as the host was built
    int32_t     socket;        // 0-based; an empty socket is not visited, so numbers can be missing
    uintptr_t   entity;        // the socketed item's own entity: read_item_details and ReadItemMods take it
    const char* path;          // its metadata path, ASCII; compare case-insensitively
    const char* name;          // its base type in the game's language, UTF-8
} SocketedItemAbi;             // 32 bytes
typedef int32_t (*PsdkSocketedItemVisitorFn)(const SocketedItemAbi* item, void* userdata);

// SkillGemAbi::place.
#define PSDK_GEM_PLACE_SKILLS     0   // the skill gems the player put in
#define PSDK_GEM_PLACE_ASCENDANCY 1   // the skills of the ascendancy

// One skill gem the character has (HostAbi::enumerate_skill_gems). May grow at its end behind size_bytes, as
// UnveilOptionAbi.
typedef struct SkillGemAbi {
    uint32_t    size_bytes;    // sizeof(SkillGemAbi) as the host was built
    int32_t     place;         // PSDK_GEM_PLACE_*
    int32_t     slot;          // its place there, 0-based; an empty slot is not visited
    int32_t     level;         // as ItemDetailsAbi::gem_level (-1 or 1-40)
    int32_t     quality;       // percent; -1 = not known
    int32_t     socket_count;  // sockets for supports, empty ones included
    uintptr_t   gem_entity;    // read_item_details names what stands in the sockets
    const char* path;          // metadata path, ASCII; compare case-insensitively
    const char* name;          // the gem's base type in the game's language, UTF-8, as the game stores it: a Spectre
                               // is "Spectre: {0}"
} SkillGemAbi;                 // 48 bytes
typedef int32_t (*PsdkSkillGemVisitorFn)(const SkillGemAbi* gem, void* userdata);

// CharacterPassiveAbi::flags, OR-combined.
#define PSDK_PASSIVE_JEWEL_SOCKET 0x1u   // an allocated jewel socket
#define PSDK_PASSIVE_GRANTED      0x2u   // given by an item (an anoint, a jewel), not taken with a point

// One passive the character has (HostAbi::enumerate_character_passives). Like UnveilOptionAbi it may grow at its end:
// the host sets size_bytes to its own sizeof, and a reader trusts a field only when it lies wholly within size_bytes.
typedef struct CharacterPassiveAbi {
    uint32_t size_bytes;           // sizeof(CharacterPassiveAbi) as the host was built
    int32_t  id;                   // PassiveSkills.dat graph id: Path of Building's node id
    int32_t  weapon_set;           // 0: both sets; 1-3: taken with the points of that weapon set
    int32_t  choice_id;            // the option picked on it (an attribute, an ascendancy choice, a quest
                                   //   reward), a graph id too; 0 = none
    uint32_t flags;                // PSDK_PASSIVE_*
    uint32_t reserved;             // 0
} CharacterPassiveAbi;             // 24 bytes
typedef int32_t (*PsdkCharacterPassiveVisitorFn)(const CharacterPassiveAbi* passive, void* userdata);

// One tab of an open stash panel (HostAbi::enumerate_stash_tabs), or the control that opens the tab
// list (its list_toggle out parameter, whose name is a static "").
// Frozen: the toggle form is filled into a plugin-owned buffer.
typedef struct StashTabAbi {
    int32_t     index;           // position in the tab list (0-based); -1 for the toggle
    int32_t     is_active;       // 1 the selected tab, 0 not, -1 the host cannot tell
    int32_t     on_screen;       // 1 when x/y/w/h is a visible, clickable on-screen rect
    float       x, y, w, h;      // client pixels, like UiService::compute_screen_rect;
                                 // filled whenever the host could compute it (also
                                 // with on_screen 0), else all 0
    const char* name;            // UTF-8 user tab name
} StashTabAbi;
typedef int32_t (*PsdkStashTabVisitorFn)(const StashTabAbi* tab, void* userdata);
typedef int32_t (*PsdkBuffVisitorFn)(const BuffAbi* buff, void* userdata);
typedef int32_t (*PsdkActiveSkillVisitorFn)(const ActiveSkillAbi* s, void* userdata);
typedef int32_t (*PsdkStatVisitorFn)(int32_t key, int32_t value, PsdkStatSource source_kind, void* userdata);
// One stat of a skill (enumerate_skill_stats). set_index groups the pairs into the stat sets the
// skill was evaluated with (0-based, in emission order); stat_id is the game's runtime stat key, the
// Stats.dat ROW INDEX + 1, ascending within one set.
typedef int32_t (*PsdkSkillStatVisitorFn)(int32_t set_index, int32_t stat_id, int32_t value, void* userdata);
typedef int32_t (*PsdkTgtVisitorFn)(const TgtLocationAbi* loc, void* userdata);
typedef int32_t (*PsdkFlaskVisitorFn)(const FlaskAbi* item, void* userdata);
typedef int32_t (*PsdkCharmVisitorFn)(const CharmAbi* item, void* userdata);
typedef int32_t (*PsdkUiChildVisitorFn)(uintptr_t child_addr, int32_t index, void* userdata);
typedef void    (*PsdkEventCallbackFn)(void* userdata);

// Service vtables, embedded in HostAbi below. The host guards every call: a bad address answers 0 or
// valid == 0, it never crashes.

// Top-level game/world state and the per-frame snapshot.
typedef struct {
    void  (*get_snapshot)(SnapshotAbi* out);
    int32_t (*get_state)(void);
    int32_t (*is_attached)(void);
    int32_t (*is_in_game)(void);
    int32_t (*is_foreground)(void);
    int32_t (*is_menu_visible)(void);
    int32_t (*is_overlay_mode)(void);
    DWORD (*get_process_id)(void);
    HWND  (*get_game_window)(void);
    void  (*get_screen_size)(float* out_w, float* out_h);
} GameServiceAbi;

// Enumerate / look up entities. watch() only marks an id until the game detaches: is_watched() then
// answers whether that entity has been seen in the area. get_watched_components() answers for every
// entity of the current list, watched or not.
typedef struct {
    void    (*enumerate)(PsdkEntityVisitorFn cb, void* userdata);
    int32_t (*find_by_id)(uint32_t id, EntityInfoAbi* out_e,
                            ComponentAddressesAbi* out_c);
    void    (*get_player)(EntityInfoAbi* out_e, ComponentAddressesAbi* out_c);
    void    (*watch)(uint32_t id);
    void    (*unwatch)(uint32_t id);
    int32_t (*is_watched)(uint32_t id);
    int32_t (*get_watched_components)(uint32_t id,
                                        ComponentAddressesAbi* out);
} EntitiesServiceAbi;

// Read a component from its address (from ComponentAddressesAbi), or walk the
// list-valued components (buffs/skills/stats/mods) via the enumerate_* calls.
typedef struct {
    int32_t (*read_life)(uintptr_t addr, LifeAbi* out);
    int32_t (*read_render)(uintptr_t addr, RenderAbi* out);
    int32_t (*read_positioned)(uintptr_t addr, PositionedAbi* out);
    int32_t (*read_targetable)(uintptr_t addr, TargetableAbi* out);
    int32_t (*read_chest)(uintptr_t addr, ChestAbi* out);
    int32_t (*read_shrine)(uintptr_t addr, ShrineAbi* out);
    int32_t (*read_stack)(uintptr_t addr, StackAbi* out);
    int32_t (*read_charges)(uintptr_t addr, ChargesAbi* out);
    int32_t (*read_player)(uintptr_t addr, PlayerAbi* out);
    int32_t (*read_animated)(uintptr_t addr, AnimatedAbi* out);
    int32_t (*read_transitionable)(uintptr_t addr, TransitionableAbi* out);
    int32_t (*read_triggerable_blockage)(uintptr_t addr, TriggerableBlockageAbi* out);
    int32_t (*read_minimap_icon)(uintptr_t addr, MinimapIconAbi* out);
    int32_t (*read_state_machine)(uintptr_t addr, StateMachineAbi* out);
    int32_t (*read_base)(uintptr_t addr, BaseAbi* out);
    int32_t (*read_mods)(uintptr_t addr, ModsAbi* out);
    int32_t (*read_stats)(uintptr_t addr, StatsAbi* out);
    int32_t (*read_buffs)(uintptr_t addr, BuffsAbi* out);
    int32_t (*read_actor)(uintptr_t addr, ActorAbi* out);
    int32_t (*read_npc)(uintptr_t addr, NpcAbi* out);
    int32_t (*read_dies_after_time)(uintptr_t addr, DiesAfterTimeAbi* out);

    void (*enumerate_buffs)(uintptr_t buffs_addr, PsdkBuffVisitorFn cb, void* ud);
    void (*enumerate_active_skills)(uintptr_t actor_addr,
                                       PsdkActiveSkillVisitorFn cb, void* ud);
    void (*enumerate_stats)(uintptr_t stats_addr, PsdkStatVisitorFn cb, void* ud);
    void (*enumerate_item_mods)(uintptr_t mods_addr, PsdkModVisitorFn cb, void* ud);
} ComponentsServiceAbi;

// Inventories and item details. scan(id) asks for an asynchronous refresh (-1 = every inventory):
// read the result a few frames later. Requests are ignored while the host's crafting automation runs.
// get_name's pointer is valid until this thread's next get_name call. The read_item_* string getters
// use the query-then-fill convention: the answer is the text's size with its NUL, so 1 is an empty
// text (or one that could not be read), and 0 means there was nothing to read it from (no item, no
// game). buf is written only when the whole text fits; too small, or NULL, it is left untouched. Each
// call reads the text anew, so it may change between two calls: go by the last answer.
typedef struct {
    void    (*scan)(int32_t inventory_id);
    int32_t (*get)(int32_t inventory_id, InventoryAbi* out);
    void    (*enumerate)(PsdkInventoryVisitorFn cb, void* ud);
    void    (*enumerate_items)(int32_t inventory_id,
                                  PsdkInventoryItemVisitorFn cb, void* ud);
    const char* (*get_name)(int32_t inventory_id);
    int32_t (*read_item_rarity)(uintptr_t entity_addr);
    int32_t (*read_item_stack_count)(uintptr_t entity_addr);
    size_t  (*read_item_base_type_name)(uintptr_t entity_addr,
                                          char* buf, size_t bufsize);
    size_t  (*read_item_unique_name)(uintptr_t entity_addr,
                                       char* buf, size_t bufsize);
    size_t  (*read_item_path)(uintptr_t entity_addr,
                                char* buf, size_t bufsize);
    int32_t (*read_item_mods_summary)(uintptr_t entity_addr,
                                        ItemModsSummaryAbi* out);
    void    (*enumerate_item_mods_by_entity)(uintptr_t entity_addr,
                                               PsdkModVisitorFn cb, void* ud);
} InventoryServiceAbi;

// One UI element's screen rect; ok==0 means the element could not be projected.
typedef struct { float x, y, w, h; int32_t ok; } PsdkScreenRectAbi;

// Walk the game's UI tree. follow_path indexes child by child from a root. get_string_id and
// get_text are the same call: the element's localized display text as UTF-8, by the string rules of
// InventoryServiceAbi; the locale-independent control name is HostAbi::ui_get_control_name.
typedef struct {
    int32_t (*read)(uintptr_t addr, UiElementAbi* out);
    void    (*enumerate_children)(uintptr_t addr, PsdkUiChildVisitorFn cb,
                                     void* ud);
    uintptr_t (*get_child_at)(uintptr_t addr, int32_t index);
    uintptr_t (*follow_path)(uintptr_t root, const int32_t* indices,
                                int32_t count);
    int32_t (*is_visible)(uintptr_t addr);
    size_t  (*get_string_id)(uintptr_t addr, char* buf, size_t bufsize);
    size_t  (*get_text)(uintptr_t addr, char* buf, size_t bufsize);
    int32_t (*compute_screen_rect)(uintptr_t addr, float* x, float* y,
                                       float* w, float* h);
    uintptr_t (*get_game_ui_root)(void);
    uintptr_t (*get_ui_root)(void);
    int32_t (*get_cull_value)(void);
    // The direct child of `parent` whose localized text equals string_id (UTF-8; hosts before
    // desktop 347 never match a non-ASCII one), 0 when there is none.
    uintptr_t (*find_panel_by_string_id)(uintptr_t parent, const char* string_id);
} UiServiceAbi;

// Project coordinates to screen. world_to_screen returns 0 for a point off the screen or behind the
// camera. The map calls return 0 while that map is not shown; they do not clip to its picture.
typedef struct {
    int32_t (*world_to_screen)(float wx, float wy, float wz,
                                  float* sx, float* sy);
    int32_t (*grid_to_large_map)(float gx, float gy, float world_z,
                                    float* sx, float* sy);
    int32_t (*grid_to_mini_map)(float gx, float gy, float world_z,
                                   float* sx, float* sy);
    void    (*get_large_map_transform)(MapTransformAbi* out);
    void    (*get_mini_map_transform)(MapTransformAbi* out);
} RenderServiceAbi;

// Terrain queries.
typedef struct {
    void  (*get_walkable_grid)(WalkableGridHandleAbi* out);
    void  (*get_height_grid)(HeightGridHandleAbi* out);
    // One cell of the packed walkable grid (1 = walkable). Hosts without enumerate_area_rooms read
    // the wrong byte: decode get_walkable_grid on those.
    int32_t (*is_walkable)(int32_t gx, int32_t gy);
    float (*get_terrain_height)(int32_t gx, int32_t gy);
    float (*get_world_to_grid_convertor)(void);
    void  (*enumerate_tgt_locations)(PsdkTgtVisitorFn cb, void* ud);
} TerrainServiceAbi;

// Raw game-memory reads. The string getters follow the string rules of InventoryServiceAbi, their
// sizes counted in characters. read_std_vector: *in_out_count is the buffer's capacity in elements on
// entry and the number of elements COPIED on return, never more than the capacity: when the two are
// equal the vector may hold more, so ask again with a larger buffer.
typedef struct {
    int32_t (*read)(uintptr_t addr, void* buf, size_t size);
    size_t  (*read_string)(uintptr_t addr, char* buf, size_t bufsize);
    size_t  (*read_wstring)(uintptr_t addr, wchar_t* buf, size_t bufsize);
    size_t  (*read_std_wstring)(uintptr_t container_addr,
                                  wchar_t* buf, size_t bufsize);
    int32_t (*read_std_vector)(uintptr_t container_addr, int32_t element_size,
                                   void* out_buf, int32_t* in_out_count);
    uintptr_t (*get_base_address)(void);
    uintptr_t (*get_module_size)(void);
    uintptr_t (*get_pattern_address)(const char* pattern_name);
} MemoryServiceAbi;

// level is "debug" / "info" / "warning" (or "warn") / "error" in any case; anything else logs as info.
typedef struct {
    void (*log)(const char* level, const char* message);
} LogServiceAbi;

// Host events. subscribe answers a token (0 = refused); pass it to unsubscribe, normally when the
// plugin is disabled. A subscription left behind lives until the plugin is unloaded, and hosts up to
// desktop 425 call it also while the plugin is off. FRAME runs on the render thread, the other kinds on
// the host's game-reader thread. unsubscribe waits (at most 2 s) for a call running on another thread.
typedef struct {
    uint64_t (*subscribe)(PsdkEventKind event_kind, PsdkEventCallbackFn cb,
                              void* userdata);
    void     (*unsubscribe)(uint64_t token);
} EventsServiceAbi;

// Per-plugin overlay requests. plugin_token is the Plugin* the host created; the requests are dropped
// when the plugin is disabled or unloaded. set_include_sleeping_entities adds the entities in the
// Useless state (an opened chest) to the entity list; the game's sleeping-entity map is
// HostAbi::set_entity_scan_flags.
typedef struct {
    void (*set_include_sleeping_entities)(void* plugin_token, int32_t enable);
    void (*set_wants_overlay_input)(void* plugin_token, int32_t enable);
} OverlayServiceAbi;

// The utility belt: life / mana flasks and charms. Empty slots come back with valid == 0. Take the
// number of slots from the *_slot_count calls (2 flasks, 3 charms; 0 before the first snapshot).
typedef struct {
    int32_t (*get_flask)(int32_t slot, FlaskAbi* out);
    int32_t (*get_charm)(int32_t slot, CharmAbi* out);
    void (*enumerate_flasks)(PsdkFlaskVisitorFn cb, void* userdata);
    void (*enumerate_charms)(PsdkCharmVisitorFn cb, void* userdata);
    int32_t (*flask_slot_count)(void);
    int32_t (*charm_slot_count)(void);
} FlasksServiceAbi;

// Item prices from the host's price database. lookup_price returns 1 when the name has a price;
// chaos / divine / exalt are the same price in three currencies.
#define PSDK_PRICE_SOURCE_UNKNOWN   0   // HostAbi::get_prices_origin
#define PSDK_PRICE_SOURCE_POE_NINJA 1
#define PSDK_PRICE_SOURCE_POE2SCOUT 2
typedef struct { int32_t found; float chaos; float divine; float exalt; char category[32]; } PriceResultAbi;
typedef struct { int32_t loaded; int32_t total_items; float divine_in_chaos;
                 float exalted_in_chaos; int32_t cats_ok, cats_pending, cats_failed; } PriceStatusAbi;
typedef struct {
    int32_t (*lookup_price)(const char* name, PriceResultAbi* out);
    void    (*get_rates)(float* divine_in_chaos, float* exalted_in_chaos);
    void    (*get_status)(PriceStatusAbi* out);
} PricesServiceAbi;

// Runeshape devices (Expedition2Encounter) as the host resolved them. A device has one reward per
// recipe: enumerate_rewards visits the rewards of the device whose entity_id is given, sorted by total
// price, highest first. Both structs are passed by const pointer.
typedef struct {
    char    name[48];
    int32_t count;
    float   unit_chaos;
    float   total_chaos;
    int32_t priced;
    char    propagating_runes[64];  // rune(s) at this recipe's propagating slot(s); "" if none
    int32_t propagating_count;      // number of propagating runes for this reward
    int32_t propagating_has_rare;   // 1 if any propagating rune is rare (idx 23-32)
    int32_t combo_weight;           // sum of the user's per-rune weights over this recipe's slots
    int32_t recipe_size;            // number of rune slots in this recipe
} RuneshapeRewardAbi;

typedef struct {
    uint64_t entity_id;
    uint32_t color;
    int32_t  is_unique;
    int32_t  hole_count;
    char     anchor_name[32];
    int32_t  reward_count;
    int32_t  best_index;             // the reward to show first; -1 = none has a price
    int32_t  propagating_slots[4];   // raw propagating slot indices; unused entries = -1
    int32_t  propagating_slot_count; // number of valid entries in propagating_slots (0..4)
    int32_t  combo_weight;           // best recipe-combination weight at this station
    int32_t  anchor_rune_idx;        // Expedition2Runes row of the anchor rune; -1 = anchor-less unique
    int32_t  anchor_pos;             // anchor slot position (0-based, < hole_count)
    int32_t  completed;              // 1 = collected or broken/unavailable (host hides it on the radar)
    int32_t  best_rune_count;        // valid entries in best_runes (0 = unknown, show anchor only)
    int32_t  best_runes[12];         // per-slot rune idx of the best-priced recipe (the one with the
                                     // best weight when none has a price); -1 = empty slot
} RuneshapeAbi;

typedef int32_t (*PsdkRuneshapeVisitorFn)(const RuneshapeAbi*, void*);
typedef int32_t (*PsdkRuneshapeRewardVisitorFn)(const RuneshapeRewardAbi*, void*);

typedef struct {
    void (*enumerate_runeshapes)(PsdkRuneshapeVisitorFn cb, void* ud);
    void (*enumerate_rewards)(uint64_t entity_id, PsdkRuneshapeRewardVisitorFn cb, void* ud);
} RuneshapeServiceAbi;

// Atlas service: live endgame-atlas panel data, read by the host through the same offsets as its own
// Atlas overlay. Every call finds the panel anew (mouse UI, else controller UI) and yields nothing
// when there is none.

// Per-node detail mask of enumerate_nodes. BASIC costs ONE bulk read for the whole node vector;
// RECORD and UISTATE add one small read per node, NAME several reads per node: ask only for what the
// call site needs.
typedef enum {
    PSDK_ATLAS_NODE_BASIC   = 0,        // grid + ui_addr + extra_addr only
    PSDK_ATLAS_NODE_RECORD  = 1 << 0,   // + marker / flags (ExtraPtr record)
    PSDK_ATLAS_NODE_UISTATE = 1 << 1,   // + biome / map_state (node UI element)
    PSDK_ATLAS_NODE_NAME    = 1 << 2,   // + name (WorldAreas row walk, expensive)
    PSDK_ATLAS_NODE_ALL     = 0x7,
} PsdkAtlasNodeDetail;

typedef struct {
    int32_t   grid_x;           // AtlasNodes grid coords: stable per map, while the node
    int32_t   grid_y;           //   ADDRESSES change every frame
    uintptr_t ui_addr;          // node UI widget (screen-rect target); may be 0
    uintptr_t extra_addr;       // per-node data record (marker/flags home); may be 0
    uint32_t  marker;           // RECORD: Rite line-map type up to PoE2 0.5 (0 = no line map or not
                                //   loaded, 0x47B = line map without a foretold reward, else a
                                //   reward map); since 1.0 it reads 0 on every node: never rely on it
    uint32_t  flags;            // RECORD: raw type / icon byte, no progress flags: that is map_state
    int32_t   biome;            // UISTATE: EndGameMapBiomes _rid (9 = Breach Stronghold)
    int32_t   map_state;        // UISTATE: low 2 bits are the state, 0 closed, 1 open, 2 failed
                                //   (entered, not completed), 3 completed; mask off the rest
    char      name[64];         // NAME: UTF-8 display name; "" when unresolved
} AtlasNodeAbi;

// One per-anchor adjacency entry (the Rite "conn table"). Slot ORDER is preserved and matters: the
// reward function's neighbour rank derives from it.
typedef struct {
    int32_t key_x, key_y;       // anchor map grid
    int32_t neighbor_count;     // valid entries below (0..5); unused slots dropped
    int32_t neighbor_x[5];
    int32_t neighbor_y[5];
} AtlasConnAbi;

typedef struct { int32_t x, y; } AtlasGridAbi;                 // one selection-vector grid
typedef struct { int32_t key; int32_t value; } AtlasWeightAbi; // one RAW weight row (keys repeat: sum them)

typedef int32_t (*PsdkAtlasNodeVisitorFn)(const AtlasNodeAbi*, void*);
typedef int32_t (*PsdkAtlasConnVisitorFn)(const AtlasConnAbi*, void*);
typedef int32_t (*PsdkAtlasGridVisitorFn)(const AtlasGridAbi*, void*);
typedef int32_t (*PsdkAtlasWeightVisitorFn)(const AtlasWeightAbi*, void*);

typedef struct {
    // FROZEN, like every service struct embedded in HostAbi.
    // Atlas panel address (0 = no panel / not in game), stable while the panel object lives: also the
    // signal that the panel changed.
    uintptr_t (*get_panel)(void);
    // Visit every atlas node. detail = PsdkAtlasNodeDetail bit mask.
    void (*enumerate_nodes)(int32_t detail, PsdkAtlasNodeVisitorFn cb, void* ud);
    // Visit the per-anchor adjacency table (Rite line connectivity). It covers the loaded atlas
    // region, so it grows and shrinks with the view.
    void (*enumerate_connections)(PsdkAtlasConnVisitorFn cb, void* ud);
    // Visit a selection vector: which = 0 -> A, which = 1 -> B (picked anchors, in pick order). With a
    // Rite line active (get_line_seed != 0) A holds the line's maps the game offers; without one, the
    // valid targets of an item's "Select N maps" view; A is empty while no such view is open.
    void (*get_selection)(int32_t which, PsdkAtlasGridVisitorFn cb, void* ud);
    // Rite reward-selection seed (non-zero only while a Rite line is active on
    // the open atlas). Returns 1 + writes *out when the panel resolved, else 0.
    int32_t (*get_line_seed)(uint32_t* out);
    // Visit the raw eligibility-weight rows. A key is a runtime stat key (Stats.dat row + 1), so the
    // keys move with every patch that inserts rows.
    void (*enumerate_weights)(PsdkAtlasWeightVisitorFn cb, void* ud);
    // One node's display name (ui_addr = AtlasNodeAbi::ui_addr) into a UTF-8 buffer, the cheap
    // alternative to PSDK_ATLAS_NODE_NAME. Returns the length written (excl. NUL), 0 when unresolved.
    int32_t (*get_node_name)(uintptr_t ui_addr, char* out, int32_t out_size);
} AtlasServiceAbi;

// Sekhema service: the Trial of the Sekhemas floor map (room graph / choices / content rows) plus the
// StateMachine flags trial objects need. The graph calls take the trial panel's UI address: get_panel
// answers the host's, or a plugin finds it itself with probe_floor. Bounds: 1-64 layers, at most 64
// rooms a layer, 16 connections a room, 512 content entries.

// Floor header: the per-run state plus the per-layer room counts of the static graph.
typedef struct {
    int32_t   valid;            // 1 = FloorData resolved (layer_count in [1, 64])
    int32_t   layer_count;
    uintptr_t floor_data;       // resolved FloorData base (change/diagnostic signal)
    int32_t   room_counts[64];  // rooms per layer
    uint8_t   choices[64];      // per-layer chosen room index; 0xFF = none
    uint8_t   counter;          // raw counter byte; (counter & 7) = choices made
    uint8_t   _pad[7];
} SekhemaFloorAbi;

// One room of the static floor graph (immutable for a whole floor).
typedef struct {
    int32_t layer;              // 0-based layer index
    int32_t index;              // room index within its layer
    int32_t connection_count;   // valid entries below (0..16)
    uint8_t connections[16];    // room indices in the NEXT layer
} SekhemaRoomAbi;

// One resolved content FK pair. Both strings are always read; dispatch on table_path and use only the
// one that table has (SanctumRooms -> row_id, SanctumPersistentEffects -> row_name): the other may
// hold noise. All strings are UTF-8, cut to fit.
typedef struct {
    uintptr_t row_addr;         // DAT row object (identity/change signal)
    uintptr_t table_addr;       // DAT table object
    char      table_path[128];  // in-memory .dat table path ("" unreadable)
    char      row_id[96];       // the row's Id string (e.g. "Caverns_Arena_03")
    char      row_name[160];    // the row's display name (localized)
} SekhemaContentFkAbi;

// One content entry: which (layer, room) it decorates + its FK pairs. The target is delivered as read
// and may name a hidden or absent room: check it against the graph before joining.
typedef struct {
    int32_t layer;
    int32_t room_index;
    int32_t fk_count;           // valid entries in fks (0..3), compacted
    int32_t _pad;
    SekhemaContentFkAbi fks[3];
} SekhemaContentAbi;

typedef int32_t (*PsdkSekhemaRoomVisitorFn)(const SekhemaRoomAbi*, void*);
typedef int32_t (*PsdkSekhemaContentVisitorFn)(const SekhemaContentAbi*, void*);

typedef struct {
    // FROZEN, like every service struct embedded in HostAbi.
    // The trial panel the host finds while a floor is loaded; 0 = none / controller UI / not in game.
    uintptr_t (*get_panel)(void);
    // Cheap probe (a few reads) for a plugin's own search of the UI tree: the layer count when
    // ui_addr carries a trial floor, else 0.
    int32_t (*probe_floor)(uintptr_t ui_addr);
    // Floor header (SekhemaFloorAbi). Returns 1 when a floor resolves from panel_addr or its UI
    // parent, else 0 with *out zeroed.
    int32_t (*get_floor)(uintptr_t panel_addr, SekhemaFloorAbi* out);
    // Visit every room of the static floor graph in (layer, index) order.
    void (*enumerate_rooms)(uintptr_t panel_addr, PsdkSekhemaRoomVisitorFn cb, void* ud);
    // Visit every content entry (FK rows resolved to id/name strings).
    void (*enumerate_content)(uintptr_t panel_addr, PsdkSekhemaContentVisitorFn cb, void* ud);
    // StateMachine used/collected/closed flag (crystals, levers, portals, chest-likes). Returns 1 +
    // writes *out_used (0 active / 1 used); 0 when it cannot be read.
    int32_t (*get_room_used_flag)(uintptr_t state_machine_addr, int32_t* out_used);
    // One shared-state VALUE of a StateMachine, by its place among the define_shared_state entries
    // (door open/activate states). Returns 1 + writes *out_value; 0 when index is out of range or the
    // component holds no or more than 64 values.
    int32_t (*get_state_machine_value)(uintptr_t state_machine_addr, int32_t index,
                                       uint64_t* out_value);
    // UiServiceAbi::get_text under another buffer rule: the same localized text, cut to out_size.
    // Returns the length written (excl. NUL), 0 when empty or unreadable.
    int32_t (*get_ui_string_id)(uintptr_t ui_addr, char* out, int32_t out_size);
} SekhemaServiceAbi;

// An informational window drawn through the host (HostAbi::info_window_begin,
// desktop 366+): a counter, a list, a timer. The host gives it a gear menu (Lock
// window; Game overlay mode, off = the window leaves the game and can be placed
// anywhere on the screens; Reset position; Close when io_open is given) and
// remembers its place per mode in its own store, keyed by the plugin's info id and
// window_id, so the plugin stores no position for it. Standalone struct: the host
// reads only what size_bytes covers; fields are only ever appended.
typedef struct InfoWindowDescAbi {
    uint32_t    size_bytes;        // sizeof(InfoWindowDescAbi) as the plugin was built
    const char* window_id;         // stable per plugin: 1-48 characters of [A-Za-z0-9_.-]
    const char* title;             // UTF-8 title bar text; NULL or "" = none (flags decide
                                   // whether there is a title bar: ImGuiWindowFlags_NoTitleBar)
    int32_t     imgui_flags;       // ImGuiWindowFlags of the in-game window (click-through etc.)
    float       default_x;         // in-game default position (overlay pixels)
    float       default_y;
    float       default_w;         // resizable windows: default size; 0 = ImGui's
    float       default_h;
    float       legacy_x;          // a position the plugin saved itself before it used this call:
    float       legacy_y;          //   seeds the host's store once; both exactly -1 = none
    int32_t     legacy_collapsed;  // -1 none, 0 / 1
} InfoWindowDescAbi;

// What info_window_begin started (filled up to the plugin's size_bytes).
typedef struct InfoWindowFrameAbi {
    uint32_t size_bytes;           // sizeof(InfoWindowFrameAbi) as the plugin was built
    int32_t  visible;              // 1: draw the contents (0 while collapsed)
    int32_t  detached;             // 1: drawn outside the game (Game overlay mode off)
    int32_t  interactive;          // 1: the window takes the mouse this frame
} InfoWindowFrameAbi;

// Controller output as one plugin sees it (HostAbi::gamepad_get_status, desktop
// 366+). Standalone struct: the host fills only what size_bytes covers; fields are
// only ever appended.
typedef struct GamepadStatusAbi {
    uint32_t size_bytes;           // sizeof(GamepadStatusAbi) as the plugin was built
    int32_t  status;               // PSDK_GAMEPAD_STATUS_*: the host's controller output
    int32_t  port;                 // XInput user index (0-3) while READY / NOT_IN_FRONT;
                                   //   -1 for native controllers or unavailable output. Use status for readiness.
    int32_t  controller_ui;        // 1: the game shows its controller UI, 0: its mouse /
                                   //   keyboard UI (the open game menu included), -1: unknown
                                   //   (not in game, or the game is just switching its UI)
    int32_t  requested;            // 1: this plugin holds a gamepad_request_output
} GamepadStatusAbi;

// One item's shop listing: its note, the price in it and the lock state. Standalone struct owned by the
// plugin: the host fills only what size_bytes covers (at least through flags), writes the number of
// bytes it filled back into size_bytes and leaves the rest untouched; fields are only ever appended.
typedef struct ItemListingAbi {
    uint32_t size_bytes;           // sizeof(ItemListingAbi) as the plugin was built
    uint32_t flags;                // PSDK_LISTING_*
    int64_t  lock_until_unix;      // when the lock ends, unix seconds; 0 = none. An estimate:
                                   //   the server lifts the lock, sometimes earlier
    double   amount;               // the price (> 0, not always whole); valid with HAS_PRICE
    int32_t  price_kind;           // PSDK_LISTING_PRICE_*: the note's leading word
    int32_t  note_bytes;           // full UTF-8 length of the note, without the NUL
    char     currency[32];         // the currency code as the note wrote it, ASCII, e.g.
                                   //   "divine"; "" without HAS_PRICE
} ItemListingAbi;                  // 64 bytes

// What the game's tooltip belongs to (GameTooltipAbi::kind).
#define PSDK_TOOLTIP_OTHER   0     // something else (a skill's support socket, a buff, a button): owner_element only
#define PSDK_TOOLTIP_ITEM    1     // an item: item_entity
#define PSDK_TOOLTIP_PASSIVE 2     // a passive of the character's or of the atlas tree: passive_id, passive_name

// GameTooltipAbi::flags, OR-combined.
#define PSDK_TOOLTIP_HAS_RECT       0x1u   // x, y, w, h hold the tooltip's box
#define PSDK_TOOLTIP_HAS_OWNER_RECT 0x2u   // owner_x .. owner_h hold the box of the element it belongs to
#define PSDK_TOOLTIP_CONTROLLER_UI  0x4u   // the game shows its controller UI

// The tooltip the game shows now (HostAbi::get_game_tooltip). Standalone struct owned by the plugin, filled as
// ItemListingAbi is (at least through kind). Fields are only ever appended.
typedef struct GameTooltipAbi {
    uint32_t  size_bytes;          // sizeof(GameTooltipAbi) as the plugin was built
    uint32_t  flags;               // PSDK_TOOLTIP_HAS_RECT, _HAS_OWNER_RECT, _CONTROLLER_UI
    int32_t   kind;                // PSDK_TOOLTIP_OTHER, _ITEM, _PASSIVE
    int32_t   passive_id;          // PassiveSkills.dat graph id (Path of Building's node id); -1 unless PASSIVE
    uintptr_t owner_element;       // the UI element under the mouse, or with the controller's focus on it
    uintptr_t tooltip_element;     // the tooltip's own UI element; 0 when not known
    uintptr_t item_entity;         // the item's entity; 0 unless ITEM. Read it now, never keep it: the game may
                                   //   replace the item while its tooltip stays up
    float     x, y, w, h;          // client pixels, as compute_screen_rect
    float     owner_x, owner_y, owner_w, owner_h;
    char      passive_name[64];    // PassiveSkills.dat Id, ASCII ("strength12"; "Atlas..." on the atlas tree);
                                   //   "" unless PASSIVE
} GameTooltipAbi;                  // 136 bytes

// The character whose passives enumerate_character_passives lists. Standalone struct owned by the plugin, filled as
// ItemListingAbi is (at least through class_id). Fields are only ever appended.
typedef struct CharacterBuildAbi {
    uint32_t size_bytes;           // sizeof(CharacterBuildAbi) as the plugin was built
    int32_t  class_id;             // Characters.dat IntegerId: 0 Marauder, 1 Witch, 2 Ranger, 3 Duelist, 4 Shadow,
                                   //   5 Templar, 6 Warrior, 7 Sorceress, 8 Huntress, 9 Mercenary, 10 Monk, 11 Druid;
                                   //   a class added later answers its own number
    int32_t  ascendancy_id;        // Ascendancy.dat ClassNo, the ascendancy's number within the class: 0 none;
                                   //   Sorceress 3 = Disciple of Varashta; Witch 3 = Lich, 6 = Abyssal Lich (both
                                   //   have the Lich's passives, so only this number tells them apart)
    int32_t  level;
    int32_t  passive_count;        // the entries of the whole list
    int32_t  reserved;             // 0
} CharacterBuildAbi;               // 24 bytes

// The Currency Exchange (the program's Trade -> Currency Exchange), desktop 430+. An item is the HASH32 of its base
// type, which no game patch moves (find_exchange_item); names are English and fit lookup_price. Prices are for_item per
// 1 item. Decimals travel as MICRO: a whole count of millionths, 2.45 is 2450000.
//
// Every answer of the exchange functions. An enumerate_* call returns a count >= 0 or one of the negative ones.
#define PSDK_EXCHANGE_OK                 1
#define PSDK_EXCHANGE_BAD_ARGUMENT      -1   // NULL, a size_bytes too small, a number or a field this host does not know
#define PSDK_EXCHANGE_NOT_ENABLED       -2   // plugin_token is not a plugin that is on
#define PSDK_EXCHANGE_NO_PERMISSION     -3   // the user has not allowed this plugin to trade (its tab in the program)
#define PSDK_EXCHANGE_NO_TRADE          -4   // the user's key has no trade: nothing can be read either
#define PSDK_EXCHANGE_NO_PACKET_TRADE   -5   // the scan method is Packages and the key has no packet trade
#define PSDK_EXCHANGE_NO_SERVER         -6   // the licence is not confirmed right now; if this lasts, the program turns plugins off
#define PSDK_EXCHANGE_SWITCHED_OFF      -7   // the exchange is switched off for everyone for now
#define PSDK_EXCHANGE_NOT_READY         -8   // its settings are not read yet, or cannot be read
#define PSDK_EXCHANGE_HELD_BY_USER      -9   // the user pressed Stop: until he presses Start or allows the plugin again
#define PSDK_EXCHANGE_NO_SESSION       -10   // Packages with no account signed in; a plugin never signs one in
#define PSDK_EXCHANGE_SAFETY_STOP      -11   // a trade safety stop stands
#define PSDK_EXCHANGE_GOLD_STOP        -12   // the gold fell below the user's trade minimum
#define PSDK_EXCHANGE_LOBBY            -13   // Memory: the game is back in the lobby
#define PSDK_EXCHANGE_TOO_SOON         -14   // after the last run a plugin started (5 s, in Memory mode a minute or more), after a
                                             //   refused order or a click that failed for it (5 minutes for a new rule that would
                                             //   place the same, and for a start with no other rule), or too many new rules
#define PSDK_EXCHANGE_NO_RULE          -15   // no rule of this plugin is switched on
#define PSDK_EXCHANGE_RULE_NOT_FOUND   -20   // no rule of this plugin has that id
#define PSDK_EXCHANGE_RULE_COUNT       -21   // no room: 8 rules a plugin, 16 for all plugins, 30 with the user's own
#define PSDK_EXCHANGE_RULE_KIND        -22   // not BUY or SELL, or another one than the rule has
#define PSDK_EXCHANGE_RULE_ITEM        -23   // the exchange does not list it, both sides are the same, or it changed
#define PSDK_EXCHANGE_RULE_AMOUNT      -24   // 1 to 999999
#define PSDK_EXCHANGE_RULE_TOTAL       -25   // 1 to 999999999: a plugin's rule always has an end
#define PSDK_EXCHANGE_RULE_PRICE       -26   // out of range, or no order can say it for this amount
#define PSDK_EXCHANGE_PAIR_HELD        -27   // what stopped this plugin's last rule for the same order still stands ("buy A for B"
                                             //   and "sell B for A" are the same): the game's refusals until tomorrow, an order the
                                             //   user closed until he presses Start or allows the plugin again (which ends both); or
                                             //   refusals on 16 pairs today. A start answers it when no rule can trade. From desktop
                                             //   431 an order that is gone from the game, or first seen collected, before the program
                                             //   saw how it ended counts as closed by him: he or another program took it. One that was
                                             //   seen filled does not, whoever collects it. His stops outlive a restart of the program
#define PSDK_EXCHANGE_FAILED           -30   // a fault in the program; nothing was changed

#define PSDK_EXCHANGE_SELL 0   // of a rule
#define PSDK_EXCHANGE_BUY  1
#define PSDK_EXCHANGE_FLIP 2   // the user's rules only: buy, then sell what was bought

#define PSDK_EXCHANGE_PRICE_EXACT  0   // price_micro
#define PSDK_EXCHANGE_PRICE_MARKET 1   // the best competing price, moved by percent_micro (5000000 = +5%)

#define PSDK_EXCHANGE_RUN_STOPPED 0
#define PSDK_EXCHANGE_RUN_ON      1
#define PSDK_EXCHANGE_RUN_WAITS   2   // the user's run, stopped until the licence is confirmed again. Plugins are off
                                      //   meanwhile, so one sees this for a moment at the most

#define PSDK_EXCHANGE_BY_NOBODY 0   // who started the run
#define PSDK_EXCHANGE_BY_USER   1
#define PSDK_EXCHANGE_BY_TRADE  2   // it runs together with trade
#define PSDK_EXCHANGE_BY_PLUGIN 3

#define PSDK_EXCHANGE_STOP_NONE            0   // no run ended since the program started, or one is on
#define PSDK_EXCHANGE_STOP_USER            1
#define PSDK_EXCHANGE_STOP_TRADE_ENDED     2
#define PSDK_EXCHANGE_STOP_SAFETY_STOP     3
#define PSDK_EXCHANGE_STOP_GOLD_STOP       4
#define PSDK_EXCHANGE_STOP_LICENCE         5
#define PSDK_EXCHANGE_STOP_MODE_CHANGED    6
#define PSDK_EXCHANGE_STOP_LOBBY           7
#define PSDK_EXCHANGE_STOP_RULES_OFF       8   // trade's run: the user's last rule was switched off
#define PSDK_EXCHANGE_STOP_CONNECTION_LOST 9
#define PSDK_EXCHANGE_STOP_FAILED         10
#define PSDK_EXCHANGE_STOP_PLUGIN_ENDED   11   // the plugin stopped it, or none of its rules is left

// Where a rule stands. From DONE on it has ended: get_exchange_rule still tells of a plugin's last 16.
#define PSDK_EXCHANGE_RULE_OFF             0   // switched off
#define PSDK_EXCHANGE_RULE_IDLE            1   // no run works on it
#define PSDK_EXCHANGE_RULE_WORKING         2   // it is about to place an order
#define PSDK_EXCHANGE_RULE_LISTED          3   // its order is open in the game
#define PSDK_EXCHANGE_RULE_COLLECTING      4   // everything is traded; the last order waits to be collected
#define PSDK_EXCHANGE_RULE_WAITING         5   // reason says for what
#define PSDK_EXCHANGE_RULE_PAUSED          6   // the game refused it (three times, or once for want of the currency), or other
                                               //   rules of the plugin for the same order before it had one of its own: until
                                               //   tomorrow, or until the user presses Start
#define PSDK_EXCHANGE_RULE_CLOSED_BY_HAND  7   // the user closed its order or that of another rule of the plugin for the same pair,
                                               //   or (from desktop 431) it was collected before the program saw how it ended: until
                                               //   he presses Start. No change of the plugin's ends PAUSED or this
#define PSDK_EXCHANGE_RULE_ELSEWHERE       8   // its last order is open on another account or in another league
#define PSDK_EXCHANGE_RULE_DONE           20   // the total was traded
#define PSDK_EXCHANGE_RULE_REMOVED        21   // remove_exchange_rule
#define PSDK_EXCHANGE_RULE_REMOVED_BY_USER 22
#define PSDK_EXCHANGE_RULE_NO_ROOM        23   // the user's own rules needed its place
#define PSDK_EXCHANGE_RULE_WITHDRAWN      24   // the user took the permission back
#define PSDK_EXCHANGE_RULE_PLUGIN_OFF     25   // the plugin was turned off, by the user or by the program

// Why a rule or the whole run waits.
#define PSDK_EXCHANGE_WHY_NONE              0
#define PSDK_EXCHANGE_WHY_NOT_READY         1   // the session or the game is not ready
#define PSDK_EXCHANGE_WHY_PURCHASE          2   // a purchase goes first
#define PSDK_EXCHANGE_WHY_NOTHING_DUE       3
#define PSDK_EXCHANGE_WHY_NO_SLOTS          4   // every order slot is taken, the user's reserve counted
#define PSDK_EXCHANGE_WHY_GOLD_RESERVE      5
#define PSDK_EXCHANGE_WHY_GOLD_DAILY        6
#define PSDK_EXCHANGE_WHY_UNITS             7   // the day's limit; a plugin's rule: no order fits the few units left
#define PSDK_EXCHANGE_WHY_NO_FEE            8
#define PSDK_EXCHANGE_WHY_NO_MARKET         9   // nobody offers the pair; a plugin's exact price waits for a market too
#define PSDK_EXCHANGE_WHY_CROSS_GUARD      10   // worse than the market by more than the user allows
#define PSDK_EXCHANGE_WHY_PROTECTED        11   // what it pays with lies in a protected cell while trade runs
#define PSDK_EXCHANGE_WHY_RATIO            12   // no order can say the price for this amount
#define PSDK_EXCHANGE_WHY_NO_ROOM          13   // no free cell to collect into
#define PSDK_EXCHANGE_WHY_STASH_FULL       14
#define PSDK_EXCHANGE_WHY_NEXT_TRY         15   // the last try failed (game_code): it is tried again
#define PSDK_EXCHANGE_WHY_PAUSED           16
#define PSDK_EXCHANGE_WHY_NO_NPC           17   // no exchange NPC in the hideout
#define PSDK_EXCHANGE_WHY_NOT_IN_HIDEOUT   18
#define PSDK_EXCHANGE_WHY_BUSY             19   // a step is under way
#define PSDK_EXCHANGE_WHY_FEE_OVERFLOW     20
#define PSDK_EXCHANGE_WHY_UNPROVEN_ORDER   21   // an open order may be this rule's own
#define PSDK_EXCHANGE_WHY_CLOSED_BY_HAND   22
#define PSDK_EXCHANGE_WHY_FILL_UNKNOWN     23
#define PSDK_EXCHANGE_WHY_FLIP_AMOUNT      24
#define PSDK_EXCHANGE_WHY_NOT_COLLECTED    25
#define PSDK_EXCHANGE_WHY_WINDOW_ENDING    26

#define PSDK_EXCHANGE_ORDER_OPEN      0
#define PSDK_EXCHANGE_ORDER_FILLED    1
#define PSDK_EXCHANGE_ORDER_CLOSED    3
#define PSDK_EXCHANGE_ORDER_COLLECTED 4   // partly: something of it is left

#define PSDK_EXCHANGE_OWNER_BY_HAND      0   // placed in the game
#define PSDK_EXCHANGE_OWNER_USER         1   // a rule of the user's
#define PSDK_EXCHANGE_OWNER_OWN          2   // a rule of this plugin
#define PSDK_EXCHANGE_OWNER_OTHER_PLUGIN 3
#define PSDK_EXCHANGE_OWNER_REMOVED_RULE 4   // its rule is gone, whoever's it was

// The exchange as this plugin sees it (HostAbi::get_exchange_status). Standalone struct owned by the plugin: the host
// fills only what size_bytes covers (at least through can_start), writes the number of bytes it filled back into
// size_bytes and leaves the rest untouched; fields are only ever appended.
typedef struct ExchangeStatusAbi {
    uint32_t size_bytes;           // sizeof(ExchangeStatusAbi) as the plugin was built
    int32_t  available;            // PSDK_EXCHANGE_OK, or why nothing can be read: every field from run_state on is 0 then
    int32_t  can_start;            // what start_exchange would answer now
    int32_t  permission;           // 1: the user allows this plugin to trade. Read only: no call sets it
    int32_t  held_by_user;         // 1: his Stop holds against plugins
    int32_t  own_run;              // 1: this plugin asked for a run and still wants it
    int32_t  own_rules;            // rules of this plugin now
    int32_t  max_own_rules;
    int32_t  run_state;            // PSDK_EXCHANGE_RUN_*
    int32_t  started_by;           // PSDK_EXCHANGE_BY_*
    int32_t  last_stop;            // PSDK_EXCHANGE_STOP_*
    int32_t  reason;               // PSDK_EXCHANGE_WHY_*: what the run waits for
    int32_t  packages_mode;        // 1: the scan method is Packages, 0: Memory
    int32_t  orders_known;         // 1: the game's order list was read in this session
    int32_t  slots;                // order slots of the account; 0 while unknown
    int32_t  slots_free;           // of them, less the orders and the user's reserve; -1 while unknown
    uint64_t gold_today;           // gold the exchange spent today
    int64_t  gold;                 // the character's; -1 while unknown
    uint64_t revision;             // moves when anything the exchange functions answer changes, within a quarter of a second
    char     plugins[128];         // the plugins that asked for the run, by name, UTF-8
    char     state_text[256];      // what the exchange does now, in the program's language, as its page says it
    char     last_stop_text[256];  // why the last run ended, in the program's language; "" when that was asked for. Both
                                   //   are "" for a moment after the plugin's first call
} ExchangeStatusAbi;               // 728 bytes

// One order of the exchange (HostAbi::enumerate_exchange_orders). The host sets size_bytes to its own sizeof; read a
// field only when it lies wholly within it. Strings live until the visitor returns.
typedef struct ExchangeOrderAbi {
    uint32_t    size_bytes;
    uint32_t    order_id;          // the game's, for this session only: placed_at and the items name an order for good
    uint64_t    placed_at;         // unix seconds, the game server's clock
    uint32_t    selling;           // HASH32
    uint32_t    buying;
    const char* selling_name;      // English; "" when the item table does not know it
    const char* buying_name;
    uint32_t    selling_total;     // what it was placed with
    uint32_t    selling_left;      // of it, neither sold nor collected
    uint32_t    buying_total;      // what it asks for all of it
    uint32_t    buying_received;   // received and not collected yet
    uint32_t    ratio_buying;      // the order's price: ratio_buying for ratio_selling
    uint32_t    ratio_selling;
    uint32_t    market_buying;     // the market's when the game last sent the order; 0 : 0 for none
    uint32_t    market_selling;
    uint64_t    gold;              // the fee it cost; 0 when the game did not say
    int32_t     state;             // PSDK_EXCHANGE_ORDER_*
    int32_t     owner;             // PSDK_EXCHANGE_OWNER_*
    uint32_t    rule_id;           // the rule that placed it; 0 for an order by hand
    int32_t     in_league;         // 0: it rests in another league and only waits here
} ExchangeOrderAbi;                // 96 bytes
typedef int32_t (*PsdkExchangeOrderVisitorFn)(const ExchangeOrderAbi* order, void* userdata);

// One rule of the exchange (HostAbi::enumerate_exchange_rules, get_exchange_rule), the user's or this plugin's.
// size_bytes as in ExchangeOrderAbi for the visitor and as in ExchangeStatusAbi for get_exchange_rule.
typedef struct ExchangeRuleAbi {
    uint32_t    size_bytes;
    uint32_t    rule_id;
    int32_t     owner;             // PSDK_EXCHANGE_OWNER_USER or _OWN
    int32_t     kind;              // PSDK_EXCHANGE_SELL, BUY or FLIP
    int32_t     enabled;
    int32_t     state;             // PSDK_EXCHANGE_RULE_*
    int32_t     reason;            // PSDK_EXCHANGE_WHY_*, with WAITING, PAUSED and CLOSED_BY_HAND
    int32_t     game_code;         // with NEXT_TRY: the game's error (605 and up) or the program's own (below 600)
    uint32_t    item;              // HASH32
    uint32_t    for_item;
    const char* item_name;         // English; valid while the program runs
    const char* for_item_name;
    const char* name;              // the user's name for a rule of his, until the visitor returns; "" for a plugin's
    uint32_t    amount;            // units of item in one order
    int32_t     price_mode;        // PSDK_EXCHANGE_PRICE_*
    int64_t     price_micro;       // EXACT: for_item per 1 item
    int64_t     percent_micro;     // MARKET
    int64_t     min_micro;         // MARKET: never below / above; 0 = no bound
    int64_t     max_micro;
    uint64_t    total;             // units it may trade in all; 0 for a rule of the user's
    uint64_t    counted;           // of them: traded, or asked by its open order
    uint64_t    traded;
    uint64_t    units_today;       // traded or asked today
    uint32_t    limit_per_day;     // the user's rules; 0 = none
    uint32_t    reserved;          // 0
} ExchangeRuleAbi;                 // 144 bytes
typedef int32_t (*PsdkExchangeRuleVisitorFn)(const ExchangeRuleAbi* rule, void* userdata);

// What add_exchange_rule and update_exchange_rule take. The host reads only what size_bytes covers (at least through
// max_micro); a later field it does not find is 0. A host older than the plugin's headers answers BAD_ARGUMENT when a
// field it does not know is not 0: a limit it cannot keep is never dropped in silence.
typedef struct ExchangeRuleRequestAbi {
    uint32_t size_bytes;           // sizeof(ExchangeRuleRequestAbi) as the plugin was built
    int32_t  kind;                 // PSDK_EXCHANGE_BUY or _SELL
    uint32_t item;                 // HASH32 (find_exchange_item)
    uint32_t for_item;             // what it is paid with, or sold for
    uint32_t amount;               // units of item in one order, 1 to 999999
    int32_t  enabled;              // 0: it waits, switched off
    uint64_t total;                // REQUIRED: units of item in all, 1 to 999999999; then the rule is done and gone
    int32_t  price_mode;           // PSDK_EXCHANGE_PRICE_*
    int32_t  reserved;             // 0
    int64_t  price_micro;          // EXACT: for_item per 1 item, above 0
    int64_t  percent_micro;        // MARKET: -99.999999% to +1000%
    int64_t  min_micro;            // MARKET: bounds of the price it may reach; 0 = none. A plugin should always set
    int64_t  max_micro;            //   the one that protects the user: max for a BUY, min for a SELL
} ExchangeRuleRequestAbi;          // 72 bytes

// The root table handed to every plugin. version must equal PLUGIN_SDK_VERSION. Everything below
// d3d_device is an APPEND-ONLY tail: add new host functions at its end, never in the middle.
typedef struct HostAbi {
    uint32_t              version;
    uint32_t              size_bytes;
    GameServiceAbi        game;
    EntitiesServiceAbi    entities;
    ComponentsServiceAbi  components;
    InventoryServiceAbi   inventory;
    UiServiceAbi          ui;
    RenderServiceAbi      render;
    TerrainServiceAbi     terrain;
    MemoryServiceAbi      memory;
    LogServiceAbi         log;
    EventsServiceAbi      events;
    void*                 imgui_context;   // ImGuiContext* — set before drawing
    void*                 d3d_device;      // ID3D11Device* — for texture upload

    // Resolve a WorldItem container into its inner item entity (fills both buffers); 0 when it cannot,
    // also for an address that is an item itself.
    int32_t (*get_world_item_inner)(uintptr_t container_addr,
                                    EntityInfoAbi* out_e,
                                    ComponentAddressesAbi* out_c);

    OverlayServiceAbi overlay;
    FlasksServiceAbi flasks;

    // Movement route by ENTITY address.
    int32_t (*read_pathfinding)(uintptr_t entity_addr, PathfindingAbi* out);

    // Current action (flags + target cell) from an Actor component address.
    int32_t (*read_actor_action)(uintptr_t actor_addr, ActorActionAbi* out);

    // Enumerate a monster's mods from its ObjectMagicProperties component (ComponentAddressesAbi::omp).
    void (*enumerate_monster_mods)(uintptr_t omp_addr,
                                   PsdkMonsterModVisitorFn cb, void* ud);

    // compute_screen_rect for `count` elements in one call, cheaper than one by one: the position of a
    // shared ancestor is worked out once.
    int32_t (*compute_screen_rects)(const uintptr_t* addrs, int32_t count,
                                    PsdkScreenRectAbi* out);

    // enumerate_buffs AGGREGATED by name: effects with the same name (each Chayula breach charge is
    // an instance of its own) collapse into ONE entry whose `charges` is the first instance's plus 1
    // per further instance, the count of the in-game icon. A buff with one instance reads the same
    // either way.
    void (*enumerate_buffs_aggregated)(uintptr_t buffs_addr,
                                       PsdkBuffVisitorFn cb, void* ud);

    // Item prices.
    PricesServiceAbi prices;

    // Runeshape devices (Expedition2Encounter) with per-device rewards.
    RuneshapeServiceAbi runeshape;

    // The host-cached icon file of a priced item name (absolute UTF-8 path). Returns 1 + writes the
    // path; 0 when no icon is cached or the path does not fit (older hosts answer 1 with it cut):
    // MAX_PATH * 3 + 1 bytes hold any path. Not a PriceResultAbi field: that struct is filled into
    // plugin buffers.
    int32_t (*lookup_price_icon)(const char* name, char* out_path, int32_t out_path_size);

    // Character gold (the inventory's gold display), 0 when not in game / unavailable.
    int32_t (*get_gold)(void);

    // A stat key + value(s) as in-game-style English text, from the host's .csd stat descriptions.
    // Writes NUL-terminated UTF-8 into `out`, cut on a character boundary to out_size; returns the
    // length written (excl. NUL), 0 when unavailable (also while the .csd set is loading).
    int32_t (*format_stat_description)(const char* stat_key, float v0, float v1,
                                       char* out, int32_t out_size);

    // An item's base defensive values into out4 = {armour, evasion, energy_shield, ward}. Returns 1
    // when the item has an Armour component, else 0: use out4 only with 1.
    int32_t (*read_item_base_stats)(uintptr_t entity_addr, int32_t* out4);

    // An item's aggregated stats as flat {id, value} pairs into out_pairs (capacity 2 * max_pairs
    // ints). Returns the TOTAL pair count, which may exceed max_pairs (only that many are written). An
    // item holds some dozens; for an address that is no item any more an older host may count
    // millions: take more than 1024 for no list.
    int32_t (*read_item_aggregated_stats)(uintptr_t entity_addr, int32_t* out_pairs,
                                          int32_t max_pairs);

    // Read a ground effect from an ENTITY address (its component is not in ComponentAddressesAbi).
    int32_t (*read_ground_effect)(uintptr_t entity_addr, GroundEffectAbi* out);

    // The host's Radar -> RuneShape "Show weights on map" switch (0/1): overlays that draw rune
    // weights follow it.
    int32_t (*get_runeshape_weights_shown)(void);

    // Raw WorldArea id of the current zone ("Sanctum_1", "Sanctum_2_Foyer_1"). Unlike the localized
    // name and the hash it carries the Trial-of-the-Sekhemas FLOOR number, also when room content is
    // hidden on the map (relic "The Burden of Leadership"). Writes NUL-terminated UTF-8 cut to
    // out_size; returns the length written (excl. NUL), 0 when unavailable.
    int32_t (*get_area_id)(char* out, int32_t out_size);

    // Genesis-tree (Hiveblood) resource counter. Returns 1 + writes *out, 0 when unavailable.
    int32_t (*get_hiveblood)(int32_t* out);

    AtlasServiceAbi atlas;

    SekhemaServiceAbi sekhema;

    // The stat sets the game evaluated for one skill of ANY actor, minions included.
    // skill_details_addr is the ActiveSkillAbi::skill_details_addr of a skill enumerated THIS frame
    // (the address goes stale across frames and areas; a stale one yields no visits). Set 0 is the
    // skill's CURRENT-CONTEXT set, the source of the skills panel's DPS line; the following sets are
    // the per-part ones (summon / command skills keep their minion stats there). Values are raw int32,
    // many x100 fixed-point; stat_id moves with the game's Stats table, so match it by Stats.dat Id
    // (on PoE2 1.0: 690 attacks/s x100, 691 DPS x100, 694 casts/s x100, 1964/1965 average damage x100,
    // 693 base cast time ms, 2062 shows-average-instead-of-DPS flag). The DPS family exists only where
    // the game computed it for display: absence means "not evaluated", not zero.
    void (*enumerate_skill_stats)(uintptr_t skill_details_addr,
                                  PsdkSkillStatVisitorFn cb, void* userdata);

    // Area/map modifiers: the lines of the in-game area panel, in panel order, rendered from the
    // host's map-mod table (Game Data group "mapmods", published after a patch). One line per call.
    // Empty outside a map, and while no table is loaded. stat_row_index and value as in AreaModAbi.
    void (*enumerate_area_mods)(PsdkAreaModVisitorFn cb, void* userdata);

    // From here on every member is OPTIONAL: PluginSDK_AttachHost accepts a host whose table ends right
    // before this one, so check size_bytes before reading any pointer below.

    // Price database revision. Moves on every publication, source change and custom-price edit, even
    // when the currency rates stay the same. 0 = unavailable.
    uint64_t (*get_prices_revision)(void);

    // One coherent inventory reading, a genuinely empty inventory included. Metadata, items, scan_stamp
    // and area_counter come from one host publication. Returns 1 only for an actual item scan of the
    // current area; 0 for absent/unread/stale/incomplete data. scan_stamp is an opaque per-inventory
    // token: the same value means the same scan, not a fresh read. All out pointers and cb are
    // required. Returning 0 from cb cancels the result.
    int32_t (*read_inventory_snapshot)(int32_t inventory_id, InventoryAbi* out,
                                      uint64_t* scan_stamp, uint64_t* area_counter,
                                      PsdkInventoryItemVisitorFn cb, void* userdata);

    // format_stat_description in a named GAME language: the words the game client shows in that
    // language (the `lang "<language>"` blocks of the host's stat_descriptions.csd). Desktop 347+.
    // `language` is a .csd language name - "English", "French", "German", "Portuguese", "Russian",
    // "Thai", "Traditional Chinese", "Simplified Chinese", "Spanish", "Korean", "Japanese" (any ASCII
    // case) - or a short code ("ko", "ru", "zh-CN", "zh-TW", "pt-BR", ...); NULL or "" means English.
    // Same buffer contract. Returns -1 (out = "") while the text is still loading - the .csd set, or
    // that language, which its first request parses in the background (well under a second): ask again
    // on a later frame and do not cache the miss. Returns 0 for no text: an unknown language or stat,
    // or a .csd set that failed to load. A stat without a translation keeps its English text, and a
    // host that cannot build the language's table at all answers every stat in English.
    int32_t (*format_stat_description_lang)(const char* stat_key, float v0, float v1,
                                            const char* language,
                                            char* out, int32_t out_size);

    // Generated rooms of the current area: one AreaRoomAbi per named room, in graph/room order, from
    // one host publication. Returns 1 when the list is ready - every room was visited, or cb returned
    // 0 to stop - and 0 when it is not (not in game, loading, still being read after an area change,
    // or unreadable on this area); a ready list may be empty. cb may be NULL to ask readiness and the
    // revision alone. *revision (may be NULL) is always written: nonzero names one published list and
    // is never reused for another while the host runs, 0 whenever the call returns 0, so a plugin can
    // keep its copy until the value changes. A faulting cb ends the walk and the call returns 0.
    int32_t (*enumerate_area_rooms)(PsdkAreaRoomVisitorFn cb, void* userdata,
                                    uint64_t* revision);

    // enumerate_area_mods with each line's Stats.dat Id string (AreaModAbi): the same lines in the
    // same order, the Id from the table row that rendered the line.
    void (*enumerate_area_mods_ex)(PsdkAreaModExVisitorFn cb, void* userdata);

    // Locale-independent control name of a UI element (the engine's internal name, e.g.
    // "death_screen", "respawn_button", "NPCBuyWindow"), as UTF-8 (desktop 365+). Unlike get_text (the
    // LOCALIZED display text) it reads the same in every client language; a button usually has a
    // control name and no text, its child label the text and no control name. Another string rule than
    // the older getters: returns the full length in bytes WITHOUT the NUL, 0 when unreadable or empty,
    // and writes at most buf_size - 1 bytes (cut on a UTF-8 character boundary) plus a NUL.
    size_t (*ui_get_control_name)(uintptr_t element, char* buf, size_t buf_size);

    // Breadth-first search below `root` (0 = get_game_ui_root), root included at depth 0, for the
    // elements whose PSDK_UI_MATCH_* match_kind holds against `text` (UTF-8, non-empty). Desktop 365+.
    // visible_only != 0: the element AND every ancestor up to and including root must be visible.
    // Bounded by max_depth (clamped to 32) and a budget of 4000 elements. Writes up to out_cap
    // addresses into out, shallowest first, and returns how many matched within the budget, which may
    // exceed out_cap; -1 on bad arguments (text NULL or empty, an unknown match_kind, max_depth < 0,
    // out_cap < 0, out NULL with out_cap > 0). out may be NULL with out_cap 0 to count.
    int32_t (*ui_find_elements)(uintptr_t root, const char* text, int32_t match_kind,
                                int32_t max_depth, int32_t visible_only,
                                uintptr_t* out, int32_t out_cap);

    // Wider entity scan for THIS plugin (plugin_token as in OverlayServiceAbi), dropped when the plugin
    // is disabled or unloaded. Desktop 365+. flags = PSDK_SCAN_* bits, unknown bits ignored, 0 drops
    // the request; the host scans what any plugin asks for.
    //   PSDK_SCAN_INCLUDE_SLEEPING: the entity list also carries the game's sleeping-entity map
    //     (is_sleeping = 1) and the awake map's decoration ids (>= 0x40000000). Costs a fuller entity
    //     walk while any plugin holds it. Entities in the Useless state still need
    //     OverlayServiceAbi::set_include_sleeping_entities.
    //   PSDK_SCAN_STASH_OBJECTS: the host keeps the stash-object list for enumerate_stash_objects
    //     (implies PSDK_SCAN_INCLUDE_SLEEPING).
    void (*set_entity_scan_flags)(void* plugin_token, uint32_t flags);

    // The current area's stash objects (StashObjectAbi), rank 2 objects first, from one host
    // publication. Desktop 365+. Returns the number visited (cb may be NULL to count only); -1 while no
    // plugin requests PSDK_SCAN_STASH_OBJECTS or the list is not built yet (the first host tick after
    // the request, not in game, loading). Objects without a known position are left out. A faulting cb
    // ends the walk; the visits before it are counted.
    int32_t (*enumerate_stash_objects)(PsdkStashObjectVisitorFn cb, void* userdata);

    // Tabs of the OPEN stash panel of `domain` (PSDK_STASH_DOMAIN_*), in tab-list order. Desktop 365+.
    // Returns the number visited (cb may be NULL to count only); -1 when that panel is not open (or not
    // in game); -2 for an unknown domain. A tab whose list entry is hidden (a collapsed tab list) takes
    // the rect of its visible button-strip twin when there is one; tabs nobody can see report on_screen
    // 0. list_toggle (may be NULL) is always written: the control that opens a collapsed tab list,
    // on_screen 1 only when the host can name it (index -1, is_active -1, name ""). A faulting cb ends
    // the walk; the visits before it are counted.
    int32_t (*enumerate_stash_tabs)(int32_t domain, PsdkStashTabVisitorFn cb, void* userdata,
                                    StashTabAbi* list_toggle);

    // 1 while host automation drives the game's input, else 0 (desktop 365+): the crafting automation
    // (it also suppresses plugin inventory scans meanwhile), memory-mode trade and Manual Buy, the
    // auto-stash trip / dump / refill, trade recovery, the lobby auto-login and the Currency Exchange's clicks in
    // Memory mode (1 only during each input of an order, not between two of them; ExchangeStatusAbi says whether a run
    // is on). A plugin that drives input should hold still while it is 1.
    int32_t (*get_host_automation_active)(void);

    // An informational window (InfoWindowDescAbi), from DrawUI only, render thread. Desktop 366+.
    // Returns 1 when a window began: draw its contents when out->visible, then call info_window_end
    // with the same token (also when not visible). Returns 0 when nothing began (*io_open == 0, an
    // invalid desc, outside DrawUI, or the window is out of game and that layer is not up this frame):
    // draw nothing, no end. While a window is begun the plugin is bound to the context it draws in (out
    // of game: another ImGui context, through PluginSDK_BindImGui), so draw with plain ImGui calls and
    // never keep that context; info_window_end binds the plugin back. Push window-level style before
    // begin and pop it after end, never in between. io_open may be NULL (no Close item); the host writes
    // 0 to it at end when the user closed the window. out may be NULL.
    int32_t (*info_window_begin)(void* plugin_token, const InfoWindowDescAbi* desc, uint8_t* io_open,
                                 InfoWindowFrameAbi* out);
    void (*info_window_end)(void* plugin_token);

    // Controller output for THIS plugin (plugin_token as in OverlayServiceAbi),
    // desktop 366+. The host presses buttons on the controller the GAME has selected
    // (XInput, or the game's own native pad since 374), added to what the player presses on it, as AutoPot and Hotkeys do;
    // no virtual controller is installed. A press reaches the game only while the
    // game is in controller mode and its own window is in front, and never while host
    // automation drives the game's input (a press held when it begins ends then). A
    // held button merges with the same button pressed by the player, AutoPot, Hotkeys
    // or another plugin: while it is held their presses of it make no new press.
    // Any thread; pulse and cancel can block their caller for up to a few hundred
    // milliseconds while the host hands the press to the game, so call them from a
    // worker thread, not DrawUI.
    //
    // gamepad_request_output: enable != 0 asks the host to attach controller output
    // (it attaches to the game only while some producer asks), 0 withdraws and releases
    // the buttons this plugin still holds. Ask while the feature that presses is on, not
    // around each press (the host attaches and detaches the game's controller each
    // time); the request is dropped when the plugin is disabled or unloaded. The first
    // request gives the plugin one of 16 output slots, its own until it is disabled or
    // unloaded (a withdrawal keeps it). Returns 1 when stored, 0 when plugin_token is not
    // an enabled plugin or no slot is free (retry later).
    int32_t (*gamepad_request_output)(void* plugin_token, int32_t enable);
    // gamepad_pulse: press `button` (PSDK_GAMEPAD_A .. PSDK_GAMEPAD_RT) for hold_ms,
    // clamped to 100-9950 ms; flags PSDK_GAMEPAD_WITH_LT holds the left trigger with
    // it. The press releases itself: nothing to undo. The same button can be pressed
    // again from hold + about 100 ms after it was admitted (a repeat cycle of at least
    // 200 ms); earlier the pulse answers REFUSED with status READY. These gaps are this
    // plugin's own. Returns PSDK_GAMEPAD_PULSE_*. ADMITTED means admitted, not that the
    // game has read it; REFUSED pressed nothing and is safe to retry.
    int32_t (*gamepad_pulse)(void* plugin_token, int32_t button, int32_t hold_ms, uint32_t flags);
    // gamepad_cancel: release every button this plugin's pulses still hold (never
    // another plugin's or the host's presses).
    void (*gamepad_cancel)(void* plugin_token);
    // gamepad_get_status: fills out (GamepadStatusAbi, up to its size_bytes; set
    // out->size_bytes first). Returns 1, or 0 when out is NULL or too small.
    int32_t (*gamepad_get_status)(void* plugin_token, GamepadStatusAbi* out);

    // Languages, the host's plugin-kit texts, game-data revisions, prices by item identity and game UI
    // strings (desktop 371+, down to get_game_string). Any thread. Strings are UTF-8. Every out buffer
    // that has room for one byte comes back NUL-terminated, a text that does not fit cut on a character
    // boundary; where a call answers 0 for a buffer that is too small, never use what the buffer holds.
    //
    // get_ui_language: the program's UI language, a program code ("en", "pt_BR", "ru", "th",
    // "de", "fr", "es", "ja", "ko", "zh_TW"), into code, and into *revision (may be NULL) a
    // number that moves every time the host loads a language: reload your texts when it
    // moves. Returns the code's byte count, or 0 when code is NULL or too small (the
    // revision is still written).
    int32_t (*get_ui_language)(char* code, int32_t code_size, uint64_t* revision);
    // get_game_language: the game client's language (Settings -> General "Game language",
    // else detected from the game): its Languages.dat code ("en", "fr", "de", "pt-BR", "ru",
    // "th", "zh-TW", "zh-CN", "es", "ko-KR", "ja-JP") into code, its .csd block name
    // ("English", "Russian", "Simplified Chinese", ...; the language argument of
    // format_stat_description_lang) into csd_name, and into *revision (may be NULL) a number
    // that moves only when that language changes. Returns 1, or 0 when a buffer is NULL or
    // too small (the revision is still written).
    int32_t (*get_game_language)(char* code, int32_t code_size, char* csd_name, int32_t csd_size,
                                 uint64_t* revision);
    // get_host_text: the host's own text, in the UI language (English where that language has
    // none), for a key that starts with "plugin_kit_" (the shared labels of PluginUi.h).
    // Returns the byte count; 0 for any other key, an unknown key, or out NULL or too small.
    int32_t (*get_host_text)(const char* key, char* out, int32_t out_size);
    // get_game_data_revision: the generation of an installed game-data group
    // (PSDK_GAMEDATA_GROUP_*). It moves whenever the host installs new content for the
    // group: reload what you derived from it. 0 = no data this session, or an unknown group.
    uint64_t (*get_game_data_revision)(int32_t group);
    // lookup_price_by_item: the price of an item by its identity (rarity, unique name, base
    // item path), not by the localized name the game shows. item_entity is an item entity
    // address (an inventory item, or the entity of a WorldItem on the ground). Fills out
    // (zeroed first; may be NULL) and the English name the price was looked up by into
    // english_name. Returns 1 priced; 0 the item is known but has no price (english_name
    // filled); -1 the item could not be read (english_name "").
    int32_t (*lookup_price_by_item)(uintptr_t item_entity, PriceResultAbi* out, char* english_name,
                                    int32_t english_size);
    // get_game_string: the game's own UI text (ClientStrings) for client_string_id ("OK",
    // "ItemPopupCorrupted", ...) in the language of game_code (a Languages.dat code or alt
    // code; NULL or "" = the current game language), as the game shows it. Returns the byte
    // count (a text cut to fit when out is small), 0 when the id or language is unknown.
    int32_t (*get_game_string)(const char* client_string_id, const char* game_code, char* out,
                               int32_t out_size);

    // One item's shop listing and the skills an item grants (desktop 395+), read from the game on each
    // call. item_entity is an item entity address: an inventory item's address from a scan of the last
    // second (the game replaces a listed item's entity whenever its listing changes, so never keep
    // one), or a WorldItem on the ground. Any thread.
    //
    // read_item_listing: the item's listing into out (ItemListingAbi; set out->size_bytes
    // first: the host fills at most that many bytes, writes the number it filled back into
    // size_bytes and leaves the bytes after them untouched) and its note into note (UTF-8,
    // NUL-terminated, cut on a character boundary to fit note_size; NULL or 0 asks for
    // out->note_bytes only). Returns 1 read (an item without a note too, without
    // PSDK_LISTING_HAS_NOTE); 0 out is NULL or its size_bytes does not cover flags; -1
    // unreadable (no item at the address, a value the host does not trust, a buffer it cannot
    // write); -2 the host cannot read game memory now (no game, or no game data for this game
    // build yet): ask again later. Use out and note only when the call returns 1.
    int32_t (*read_item_listing)(uintptr_t item_entity, ItemListingAbi* out, char* note, int32_t note_size);
    // enumerate_item_granted_skills: the skills the item grants (GrantedSkillAbi), in the
    // item's order. Returns the number visited (cb may be NULL to count; cb returns 0 to stop);
    // 0 when the item grants none; -1 unreadable; -2 as read_item_listing. A faulting cb ends
    // the walk; the visits before it are counted.
    int32_t (*enumerate_item_granted_skills)(uintptr_t item_entity, PsdkGrantedSkillVisitorFn cb,
                                             void* userdata);

    // The offers the Well of Souls window shows after Reveal (UnveilOptionAbi; read a field only when
    // size_bytes holds it), in the game's option order (desktop 396+), read from the game on each call.
    // Any thread. Returns the number visited (cb may be NULL to count; cb returns 0 to stop); 0 when no
    // offers are on screen (the window closed, or not revealed yet); -1 unreadable (a value the host
    // does not trust); -2 as read_item_listing. A faulting cb ends the walk; the visits before it are
    // counted.
    int32_t (*enumerate_unveil_options)(PsdkUnveilOptionVisitorFn cb, void* userdata);

    // Which prices lookup_price answers from (desktop 429+): returns their source (PSDK_PRICE_SOURCE_*) and
    // writes their league into league (may be NULL): the exact name the source gives it, UTF-8, such as
    // "HC Conquerors of Wraeclast", at most 128 bytes and the NUL; "" while no league is known or when it
    // does not fit. The source can differ from the one selected in the program: when that site does not
    // answer, the other one's prices are loaded. While nothing is loaded (PriceStatusAbi::loaded) both are
    // the selected ones. Any change moves get_prices_revision. Any thread.
    int32_t (*get_prices_origin)(char* league, int32_t league_size);

    // The program's Currency Exchange (desktop 430+, down to stop_exchange). Any thread; the answers come from the
    // program's last look at the exchange, at most a quarter of a second old, and what a call changes is done by the
    // program's next one. plugin_token as in OverlayServiceAbi. PSDK_EXCHANGE_* in every answer.
    //
    // READING needs a key with trade (NO_TRADE otherwise) and nothing else. TRADING needs the user's permission for this
    // plugin, a switch in the plugin's tab that is off until he sets it (ExchangeStatusAbi::permission; NO_PERMISSION)
    // and shows there once the plugin called one of these functions with its token.
    // His options hold for every rule and no call changes one: the gold reserve and the daily gold limit, the guard
    // against a price far from the market, stash tabs, reserved slots; and protected cells while trade runs. In a run
    // alone the game may take the payment from a protected cell, as with his own rules.
    //
    // get_exchange_status: fills out (set out->size_bytes first). Returns out->available, or BAD_ARGUMENT.
    int32_t (*get_exchange_status)(void* plugin_token, ExchangeStatusAbi* out);
    // enumerate_exchange_orders: the account's orders as the game listed them last, those of other rules and by hand
    // too. enumerate_exchange_rules: the user's rules, then this plugin's own; never another plugin's. *revision (may be
    // NULL) is ExchangeStatusAbi::revision of this answer. cb may be NULL to count; cb returns 0 to stop; a faulting cb
    // ends the walk and the visits before it are counted.
    int32_t (*enumerate_exchange_orders)(void* plugin_token, PsdkExchangeOrderVisitorFn cb, void* userdata, uint64_t* revision);
    int32_t (*enumerate_exchange_rules)(void* plugin_token, PsdkExchangeRuleVisitorFn cb, void* userdata, uint64_t* revision);
    // get_exchange_rule: one rule of this plugin by its id (set out->size_bytes first), also after it ended: state says
    // how, and total less counted is what it left undone. RULE_NOT_FOUND once 16 later ones ended, and after a restart
    // of the program; a plugin turned off and on is still answered.
    int32_t (*get_exchange_rule)(void* plugin_token, uint32_t rule_id, ExchangeRuleAbi* out);
    // find_exchange_item: the HASH32 of an item the exchange lists, by its metadata path (an item's own:
    // "Metadata/Items/Currency/CurrencyRerollRare") or by its name, in English or as another game language shows it.
    // OK, RULE_ITEM when the exchange lists none, BAD_ARGUMENT. Any plugin may ask, with any key.
    int32_t (*find_exchange_item)(const char* path_or_name, uint32_t* hash);
    // add_exchange_rule: a rule of this plugin's own; its id into rule_id. It acts in every run of the user's or of
    // trade's, and in a run this plugin starts. It lives in memory: it ends when its total is traded, when the plugin
    // removes it, is turned off, faults or is unloaded, when the user removes it or takes the permission back, and with
    // the program. The program turns plugins off by itself while it cannot confirm the licence, a longer loss of the
    // connection included. An order the rule left open then stays in the game as the order of a removed rule: nothing
    // closes it, and a later run of the exchange collects it. When the user closes such an order, or it is collected before
    // the program saw how it ended, no rule of the plugin places it again either (PAIR_HELD), also after a restart of the
    // program (desktop 431+).
    // Its price needs a market: while nobody else offers the pair, the rule waits (WHY_NO_MARKET), an exact price too.
    int32_t (*add_exchange_rule)(void* plugin_token, const ExchangeRuleRequestAbi* request, uint32_t* rule_id);
    // update_exchange_rule: price, amount, total and the switch of a rule of this plugin; its kind and items stay
    // (RULE_KIND, RULE_ITEM). Changes reach a run every two seconds at the most; the switch turned off, a lower total or
    // amount and a tighter price at once, or within a second when the plugin does it all the time (so does
    // remove_exchange_rule). No change ends a pause or a close by hand.
    int32_t (*update_exchange_rule)(void* plugin_token, uint32_t rule_id, const ExchangeRuleRequestAbi* request);
    int32_t (*remove_exchange_rule)(void* plugin_token, uint32_t rule_id);
    // start_exchange: asks for a run. OK when one is on (this plugin's rules act in it, and the wish outlives trade's) or
    // begins within a quarter of a second, or the reason why none can: every check of the program's own Start button,
    // and in Packages mode an account that is signed in already. A run of a plugin's works on the rules of the plugins
    // that asked, not on the user's. It ends with stop_exchange, with the last switched-on rule (as soon as what was
    // collected is in the stash), with the user's Stop (HELD_BY_USER from then on) or for the reason in last_stop, and
    // then the plugin may ask again.
    int32_t (*start_exchange)(void* plugin_token);
    // stop_exchange: this plugin wants no run any more. A run of the user's or of trade's goes on, with its rules in it.
    int32_t (*stop_exchange)(void* plugin_token);

    // Every mod of an item with all its values and stat keys (ItemModExAbi; desktop 438+), read from the game:
    // implicit, explicit, enchant, then hellscape. item_entity as in read_item_listing. Any thread. Returns the number
    // visited (cb may be NULL to count; cb returns 0 to stop); 0 when the item has no mods; -1 unreadable; -2 as
    // read_item_listing. 0 or fewer mods than the item has can also mean that its lists were not readable at that
    // moment: read again. A faulting cb ends the walk; the visits before it are counted. The first call right after
    // read_item_mods_summary of the same item on the same thread answers from that reading.
    int32_t (*enumerate_item_mods_ex)(uintptr_t item_entity, PsdkItemModExVisitorFn cb, void* userdata);

    // read_item_details: quality, sockets and gem level of an item (desktop 438+), read from the game on each call, then
    // one cb call per filled socket, in socket order (cb may be NULL; it returns 0 to stop). item_entity as in
    // read_item_listing. Any thread. Returns 1 when out holds the item, never a part of it; 0 when out is NULL or its
    // size_bytes does not cover flags; -1 unreadable (no item at the address, the game is updating it, or a value the
    // host does not trust); -2 as read_item_listing. Use out only when it returns 1. A stopping or a faulting cb leaves
    // the answer 1 with fewer calls than socketed_count.
    int32_t (*read_item_details)(uintptr_t item_entity, ItemDetailsAbi* out, PsdkSocketedItemVisitorFn cb, void* userdata);
    // enumerate_skill_gems: the character's own skill gems (desktop 438+), those of its ascendancy after them; not the
    // skills that gear grants (enumerate_item_granted_skills) and not the default attacks. Read from the game on each
    // call, some hundreds of small reads: ask about once a second, not every frame, and never keep an entity (the game
    // replaces a gem's whenever the gem changes). Any thread. Returns the number visited (cb may be NULL to count; cb
    // returns 0 to stop); 0 no gems; -1 no character in the game, or unreadable, never a partial list; -2 as
    // read_item_listing. A faulting cb ends the walk; the visits before it are counted.
    int32_t (*enumerate_skill_gems)(PsdkSkillGemVisitorFn cb, void* userdata);
    // get_game_tooltip: the tooltip the game shows now, for the mouse or for the controller's focus (GameTooltipAbi, set
    // out->size_bytes first; desktop 438+), read from the game on each call. Any thread; cheap enough for once per
    // frame. Returns 1 with out filled; 0 no tooltip is up (not in game, too); -1 out is NULL or its size_bytes does not
    // cover kind, a value the host does not trust, a buffer it cannot write; -2 as read_item_listing. Here 0 is the
    // ordinary "nothing hovered". out is untouched unless the call returns 1.
    // The owner, the kind and the item or passive are right at once. The box is not: in the first frames of a hover it can
    // still be the tooltip's place from the hover before, and on an element's first hover ever there is none
    // (no PSDK_TOOLTIP_HAS_RECT). Take it anew in every frame and never keep it.
    // With a controller a whole row of the Skills window answers PSDK_TOOLTIP_OTHER although its gem's tooltip is up.
    int32_t (*get_game_tooltip)(GameTooltipAbi* out);

    // enumerate_character_passives: the passives the character has now, whether the tree is open or not (desktop 438+),
    // by id, read from the game on each call: ask about twice a second, not every frame. Any thread. build (may be NULL;
    // set build->size_bytes first) is filled before the first visit. Not in the list: the class's start, and the
    // expansion passives the game allocates by itself. Returns the number visited (cb may be NULL to count; cb returns 0
    // to stop); 0 a character without passives; -1 no character in game, a value the host does not trust (never a
    // partial list), or a build whose size_bytes does not cover class_id or that it cannot write; -2 as
    // read_item_listing. build is untouched when the answer is negative. A faulting cb ends the walk; the visits before
    // it are counted.
    int32_t (*enumerate_character_passives)(CharacterBuildAbi* build, PsdkCharacterPassiveVisitorFn cb, void* userdata);
} HostAbi;

#ifdef __cplusplus
// enumerate_skill_stats has the same offset in every published plugin, and every service struct
// embedded by value stands before it: a function added inside one of them would move it.
static_assert(offsetof(HostAbi, enumerate_skill_stats) == 1072,
              "a service struct embedded in HostAbi is frozen: add new functions at the end of HostAbi");
#endif

/* Plugin info export: every plugin DLL exports
 *
 *     const PluginInfoAbi* PluginSDK_GetInfo(void);
 *
 * C++ plugins never write it by hand: POEFIXER_PLUGIN_INFO(...) in PluginSDK.h emits it. The host
 * calls it BEFORE CreatePlugin and refuses to load a DLL that does not export it, whose block is
 * malformed, whose sdk_version differs from PLUGIN_SDK_VERSION, whose imgui_version_num differs from
 * the host's (plugins compile their own copy of ImGui and draw into the host's context: another
 * version corrupts it), or whose version / id string is invalid.
 *
 * The block and its strings are static data of the plugin and must stay valid while the DLL is loaded.
 * Append-only: a later PLUGIN_INFO_ABI_VERSION adds fields at the END, and the host reads a field only
 * when size_bytes covers it.
 */
#define PLUGIN_INFO_ABI_VERSION 1

typedef struct PluginInfoAbi {
    uint32_t    size_bytes;         /* sizeof(PluginInfoAbi) as the plugin was built */
    uint32_t    info_version;       /* PLUGIN_INFO_ABI_VERSION */
    int32_t     sdk_version;        /* PLUGIN_SDK_VERSION */
    int32_t     imgui_version_num;  /* IMGUI_VERSION_NUM the plugin compiled against */
    const char* id;                 /* = folder name = DLL base name, ASCII [A-Za-z0-9_] */
    const char* name;               /* display name, UTF-8 ("Farm Counter") */
    const char* version;            /* "X.Y.Z": X 1-3 digits, Y and Z exactly one digit 0-9 */
    const char* author;             /* UTF-8 */
    const char* description;        /* one short sentence, UTF-8, <= 200 bytes */
} PluginInfoAbi;

/* Export name: PluginSDK_GetInfo */
typedef const PluginInfoAbi* (*PluginGetInfoFunc)(void);

#ifdef __cplusplus
}
#endif

#endif
