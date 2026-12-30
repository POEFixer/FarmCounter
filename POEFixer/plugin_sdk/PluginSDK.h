// PluginSDK.h: the C++ wrapper for writing POEFixer plugins (SDK v6).
//
// Writing a plugin:
//   1. Subclass PluginSDK::Plugin, implement GetName() plus the hooks you need
//      (OnEnable / DrawUI / DrawSettings / SaveSettings).
//   2. Export a factory + deleter from your DLL:
//        extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin()                       { return new MyPlugin(); }
//        extern "C" PLUGIN_API void               DestroyPlugin(PluginSDK::Plugin* p)  { delete p; }
//      (PluginSDK_AttachHost is emitted for you when PLUGIN_EXPORTS is defined.)
//   3. Describe the plugin ONCE, in one .cpp, after including imgui.h and this header, at global
//      scope, string literals only, one argument per line (the publish tool reads it):
//        POEFIXER_PLUGIN_INFO(
//            "MyPlugin",                        // id = folder name = DLL name, [A-Za-z0-9_]
//            "My Plugin",                       // display name (UTF-8)
//            "1.0.0",                           // X.Y.Z: X 1-3 digits, Y and Z one digit
//            "Your Name",                       // author (UTF-8)
//            "One short sentence: what a player gets from it.")   // <= 200 bytes
//      The host checks the export this emits BEFORE CreatePlugin; a DLL without it is refused.
//   4. Build as an x64 DLL with PLUGIN_EXPORTS defined; drop it in Plugins/<Name>/.
//   See also PluginUi.h (a consistent settings look), PluginI18n.h (texts in the program's language)
//   and PluginInfoWindow.h (a small window with the host's gear menu).
//
// Inside the plugin, reach the host through ctx(): ctx()->Game.GetSnapshot(),
// ctx()->Entities.Enumerate(...), etc. Returned values are copies with their std::string fields
// already filled, safe to keep (the one exception: Inventory.GetName). To draw, set ImGui's context
// from ctx()->ImGuiContext at every entry point that draws: DrawUI and DrawSettings may run in two
// different contexts (see PluginSDK_BindImGui below).
#pragma once

#include "PluginAbi.h"
#include "PluginI18n.h"   // I18n::Tr / TrF / TrId: the plugin's texts follow the program language

#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <filesystem>
#include <Windows.h>

// dllexport while building the plugin (define PLUGIN_EXPORTS), dllimport elsewhere.
#ifdef PLUGIN_EXPORTS
    #define PLUGIN_API __declspec(dllexport)
#else
    #define PLUGIN_API __declspec(dllimport)
#endif

// The info block (POEFIXER_PLUGIN_INFO); see PluginInfoAbi in PluginAbi.h.
namespace PluginSDK::detail {

constexpr bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

// "X.Y.Z": X is 1-3 digits without a leading zero (0 itself is fine), Y and Z
// exactly one digit each; nothing before, after or between (no spaces, no
// suffix). The host's PluginVersion::Parse applies the same rule
// (tools/plugin_version_test checks both against one table).
constexpr bool IsValidPluginVersion(const char* s) {
    if (!s) return false;
    int i = 0;
    int majorDigits = 0;
    while (IsAsciiDigit(s[i])) { ++i; ++majorDigits; }
    if (majorDigits < 1 || majorDigits > 3) return false;
    if (majorDigits > 1 && s[0] == '0') return false;
    if (s[i] != '.' || !IsAsciiDigit(s[i + 1]) || s[i + 2] != '.') return false;
    if (!IsAsciiDigit(s[i + 3]) || s[i + 4] != '\0') return false;
    return true;
}

// id = folder name = DLL base name: 1-64 characters of [A-Za-z0-9_].
constexpr bool IsValidPluginId(const char* s) {
    if (!s || !s[0]) return false;
    int n = 0;
    for (; s[n]; ++n) {
        const char c = s[n];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || IsAsciiDigit(c) || c == '_';
        if (!ok || n >= 64) return false;
    }
    return true;
}

constexpr unsigned StringBytes(const char* s) {
    unsigned n = 0;
    while (s && s[n]) ++n;
    return n;
}

// Resolves IMGUI_VERSION_NUM inside POEFIXER_PLUGIN_INFO when imgui.h was NOT
// included before the macro, so the macro fails with a readable static_assert
// instead of an unknown identifier. Declared only while the ImGui macro is
// still undefined (otherwise the line itself would be macro-expanded).
namespace imgui_probe {
#ifndef IMGUI_VERSION_NUM
inline constexpr int IMGUI_VERSION_NUM = 0;
#endif
}

} // namespace PluginSDK::detail

// The plugin's info block, emitted by POEFIXER_PLUGIN_INFO. Declared here so
// plugin code can read its own info (PluginSDK_GetInfo()->version).
extern "C" PLUGIN_API const PluginInfoAbi* PluginSDK_GetInfo();

// Exactly once per plugin (step 3 at the top of this file).
#define POEFIXER_PLUGIN_INFO(PLUGIN_ID, PLUGIN_NAME, PLUGIN_VERSION, PLUGIN_AUTHOR, PLUGIN_DESCRIPTION)    \
    static_assert(::PluginSDK::detail::IsValidPluginId("" PLUGIN_ID),                                     \
        "POEFIXER_PLUGIN_INFO: the id must be 1-64 characters of A-Z, a-z, 0-9 and _ "                   \
        "(it equals the plugin folder and DLL name)");                                                    \
    static_assert(::PluginSDK::detail::StringBytes("" PLUGIN_NAME) > 0,                                   \
        "POEFIXER_PLUGIN_INFO: the display name must not be empty");                                      \
    static_assert(::PluginSDK::detail::IsValidPluginVersion("" PLUGIN_VERSION),                           \
        "POEFIXER_PLUGIN_INFO: the version must be X.Y.Z (X 1-3 digits, Y and Z exactly one digit)");     \
    static_assert(::PluginSDK::detail::StringBytes("" PLUGIN_DESCRIPTION) <= 200,                         \
        "POEFIXER_PLUGIN_INFO: the description must be at most 200 bytes");                               \
    extern "C" PLUGIN_API const PluginInfoAbi* PluginSDK_GetInfo() {                                      \
        using namespace ::PluginSDK::detail::imgui_probe;                                                 \
        static_assert(IMGUI_VERSION_NUM > 0,                                                              \
            "POEFIXER_PLUGIN_INFO: include imgui.h before this macro (it records IMGUI_VERSION_NUM)");    \
        static const PluginInfoAbi info = {                                                               \
            static_cast<uint32_t>(sizeof(PluginInfoAbi)),                                                 \
            static_cast<uint32_t>(PLUGIN_INFO_ABI_VERSION),                                               \
            static_cast<int32_t>(PLUGIN_SDK_VERSION),                                                     \
            static_cast<int32_t>(IMGUI_VERSION_NUM),                                                      \
            "" PLUGIN_ID, "" PLUGIN_NAME, "" PLUGIN_VERSION, "" PLUGIN_AUTHOR, "" PLUGIN_DESCRIPTION };   \
        return &info;                                                                                     \
    }                                                                                                     \
    /* The host binds this plugin's ImGui before DrawUI / DrawSettings, which may run */                  \
    /* in two contexts (Separate menu window): ctx()->ImGuiContext and this DLL's own */                  \
    /* current context both follow (declaration and rules next to PluginSDK_AttachHost). */               \
    extern "C" PLUGIN_API void PluginSDK_BindImGui(::PluginSDK::Plugin* plugin, void* imguiContext) {    \
        ::PluginSDK::I18n::Detail::OnBind();                                                              \
        ::PluginSDK_SetImGuiContextField(plugin, imguiContext);                                           \
        if (imguiContext) ImGui::SetCurrentContext(static_cast<ImGuiContext*>(imguiContext));             \
    }                                                                                                     \
    /* ImGui 1.93 fills its word-wrap character tables only when a font atlas is */                       \
    /* built; the plugin's own ImGui copy draws with the host's atlas and never  */                       \
    /* builds one, so every wrapped text would break mid-word. Fill them once at */                       \
    /* DLL load (a pure static-table fill, no ImGui context needed). Same        */                       \
    /* signature as imgui_internal.h, so a plugin need not include it.           */                       \
    void ImTextInitClassifiers();                                                                         \
    namespace {                                                                                           \
    struct PoeFixerPluginTextClassifiers {                                                                \
        PoeFixerPluginTextClassifiers() { ::ImTextInitClassifiers(); }                                    \
    };                                                                                                    \
    const PoeFixerPluginTextClassifiers g_poefixerPluginTextClassifiers;                                  \
    }

namespace PluginSDK {

// Strongly-typed mirrors of the Psdk* ABI enums in PluginAbi.h.
enum class EntityType : int32_t {
    Unidentified      = PSDK_ENTITY_TYPE_UNIDENTIFIED,
    Chest             = PSDK_ENTITY_TYPE_CHEST,
    NPC               = PSDK_ENTITY_TYPE_NPC,
    Player            = PSDK_ENTITY_TYPE_PLAYER,
    Shrine            = PSDK_ENTITY_TYPE_SHRINE,
    Monster           = PSDK_ENTITY_TYPE_MONSTER,
    DeliriumBomb      = PSDK_ENTITY_TYPE_DELIRIUM_BOMB,
    DeliriumSpawner   = PSDK_ENTITY_TYPE_DELIRIUM_SPAWNER,
    OtherImportant    = PSDK_ENTITY_TYPE_OTHER_IMPORTANT,
    Item              = PSDK_ENTITY_TYPE_ITEM,
    Renderable        = PSDK_ENTITY_TYPE_RENDERABLE,
    AreaTransition    = PSDK_ENTITY_TYPE_AREA_TRANSITION,
    ExpeditionMarker  = PSDK_ENTITY_TYPE_EXPEDITION_MARKER,
    ExpeditionRemnant = PSDK_ENTITY_TYPE_EXPEDITION_REMNANT,
    AzmeriWisp        = PSDK_ENTITY_TYPE_AZMERI_WISP,
};

enum class EntitySubtype : int32_t {
    Unidentified        = PSDK_ENTITY_SUBTYPE_UNIDENTIFIED,
    None                = PSDK_ENTITY_SUBTYPE_NONE,
    PlayerSelf          = PSDK_ENTITY_SUBTYPE_PLAYER_SELF,
    PlayerOther         = PSDK_ENTITY_SUBTYPE_PLAYER_OTHER,
    ChestMagic          = PSDK_ENTITY_SUBTYPE_CHEST_MAGIC,
    ChestRare           = PSDK_ENTITY_SUBTYPE_CHEST_RARE,
    ExpeditionChest     = PSDK_ENTITY_SUBTYPE_EXPEDITION_CHEST,
    BreachChest         = PSDK_ENTITY_SUBTYPE_BREACH_CHEST,
    Strongbox           = PSDK_ENTITY_SUBTYPE_STRONGBOX,
    JewellerStrongbox   = PSDK_ENTITY_SUBTYPE_JEWELLER_STRONGBOX,
    ResearcherStrongbox = PSDK_ENTITY_SUBTYPE_RESEARCHER_STRONGBOX,
    LargeStrongbox      = PSDK_ENTITY_SUBTYPE_LARGE_STRONGBOX,
    OmenChest           = PSDK_ENTITY_SUBTYPE_OMEN_CHEST,
    SpecialNPC          = PSDK_ENTITY_SUBTYPE_SPECIAL_NPC,
    POIMonster          = PSDK_ENTITY_SUBTYPE_POI_MONSTER,
    PinnacleBoss        = PSDK_ENTITY_SUBTYPE_PINNACLE_BOSS,
    WorldItem           = PSDK_ENTITY_SUBTYPE_WORLD_ITEM,
    InventoryItem       = PSDK_ENTITY_SUBTYPE_INVENTORY_ITEM,
};

enum class EntityState : int32_t {
    None               = PSDK_ENTITY_STATE_NONE,
    Useless            = PSDK_ENTITY_STATE_USELESS,
    PlayerLeader       = PSDK_ENTITY_STATE_PLAYER_LEADER,
    MonsterFriendly    = PSDK_ENTITY_STATE_MONSTER_FRIENDLY,
    PinnacleBossHidden = PSDK_ENTITY_STATE_PINNACLE_BOSS_HIDDEN,
};

enum class NearbyZone : int32_t {
    None        = PSDK_NEARBY_NONE,
    InnerCircle = PSDK_NEARBY_INNER_CIRCLE,
    OuterCircle = PSDK_NEARBY_OUTER_CIRCLE,
    Far         = PSDK_NEARBY_FAR,
};

enum class GameState : int32_t {
    AreaLoading       = PSDK_GAME_STATE_AREA_LOADING,
    ChangePassword    = PSDK_GAME_STATE_CHANGE_PASSWORD,
    Credits           = PSDK_GAME_STATE_CREDITS,
    Escape            = PSDK_GAME_STATE_ESCAPE,
    InGame            = PSDK_GAME_STATE_IN_GAME,
    PreGame           = PSDK_GAME_STATE_PRE_GAME,
    Login             = PSDK_GAME_STATE_LOGIN,
    Waiting           = PSDK_GAME_STATE_WAITING,
    CreateCharacter   = PSDK_GAME_STATE_CREATE_CHARACTER,
    SelectCharacter   = PSDK_GAME_STATE_SELECT_CHARACTER,
    DeleteCharacter   = PSDK_GAME_STATE_DELETE_CHARACTER,
    Loading           = PSDK_GAME_STATE_LOADING,
    NotLoaded         = PSDK_GAME_STATE_NOT_LOADED,
    Unknown           = PSDK_GAME_STATE_UNKNOWN,
};

enum class EventKind : int32_t {
    AreaChange   = PSDK_EVENT_AREA_CHANGE,
    Frame        = PSDK_EVENT_FRAME,
    GameAttached = PSDK_EVENT_GAME_ATTACHED,
    GameDetached = PSDK_EVENT_GAME_DETACHED,
};

enum class ModKind : int32_t {
    Implicit  = PSDK_MOD_KIND_IMPLICIT,
    Explicit  = PSDK_MOD_KIND_EXPLICIT,
    Enchant   = PSDK_MOD_KIND_ENCHANT,
    Hellscape = PSDK_MOD_KIND_HELLSCAPE,
    Crucible  = PSDK_MOD_KIND_CRUCIBLE,
};

enum class StatSource : int32_t {
    Items = PSDK_STAT_SOURCE_ITEMS,
    Buffs = PSDK_STAT_SOURCE_BUFFS,
};

// Host services — instances live on Context; reach them via ctx() in a Plugin.
class GameService;
class EntitiesService;
class ComponentsService;
class InventoryService;
class UiService;
class RenderService;
class TerrainService;
class MemoryService;
class LogService;
class EventsService;
class OverlayService;
class FlasksService;
class PricesService;
class RuneshapeService;
class AtlasService;
class SekhemaService;
class Plugin;
struct Context;

namespace detail {
// One text through the host's query-then-fill getters: call(buffer, units) answers the text's size
// with its NUL and fills the buffer only when all of it fits (PluginAbi.h). A text of up to 255
// units, nearly every one, takes a single call. A text read live from the game may change between
// two calls, so only the last answer counts: one that still does not fit after three more calls
// reads as empty, never cut or padded.
template <typename Char, typename Call>
std::basic_string<Char> ReadHostText(Call&& call) {
    constexpr size_t kStackUnits = 256;
    Char stack[kStackUnits];   // not zeroed: only what the host wrote is read
    size_t size = call(stack, kStackUnits);
    if (size <= 1) return {};
    if (size <= kStackUnits) return std::basic_string<Char>(stack, size - 1);
    std::basic_string<Char> text;
    for (int round = 0; round < 3; ++round) {
        text.resize(size);
        const size_t again = call(text.data(), size);
        if (again <= 1) return {};
        if (again <= size) {
            text.resize(again - 1);
            return text;
        }
        size = again;
    }
    return {};
}
} // namespace detail

// Copy a host-owned string/wstring (by address) into an owned value.
inline std::string FetchString(uintptr_t addr, const HostAbi* abi) {
    if (!addr || !abi || !abi->memory.read_string) return {};
    return detail::ReadHostText<char>([&](char* buf, size_t size) { return abi->memory.read_string(addr, buf, size); });
}

inline std::wstring FetchWString(uintptr_t addr, const HostAbi* abi) {
    if (!addr || !abi || !abi->memory.read_wstring) return {};
    return detail::ReadHostText<wchar_t>([&](wchar_t* buf, size_t size) { return abi->memory.read_wstring(addr, buf, size); });
}

// Like FetchWString but narrows to std::string. Intended for ASCII-only internal
// identifiers (dat Ids/paths such as "ShockedGround" or "ground_fire_burn_white");
// any non-ASCII code unit becomes '?'. Use FetchWString when full Unicode matters.
inline std::string FetchWStringNarrow(uintptr_t addr, const HostAbi* abi) {
    std::wstring w = FetchWString(addr, abi);
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    return s;
}

// Owned views of the ABI PODs. Each ::FromAbi() copies the host struct and resolves its string
// addresses, so an instance is safe to store. Field meanings: the matching *Abi struct in PluginAbi.h.

struct Vital {
    int   Current = 0;
    int   Total = 0;
    int   ReservedFlat = 0;
    int   ReservedPercent = 0;
    float Regeneration = 0.f;
    bool  Valid = false;

    static Vital FromAbi(const VitalAbi& a) {
        Vital v;
        v.Current         = a.current;
        v.Total           = a.total;
        v.ReservedFlat    = a.reserved_flat;
        v.ReservedPercent = a.reserved_percent;
        v.Regeneration    = a.regeneration;
        v.Valid           = a.valid != 0;
        return v;
    }
};

struct Life {
    Vital     Health;
    Vital     Mana;
    Vital     EnergyShield;
    uintptr_t Address = 0;
    uintptr_t OwnerAddress = 0;
    bool      Valid = false;

    static Life FromAbi(const LifeAbi& a) {
        Life l;
        l.Health       = Vital::FromAbi(a.health);
        l.Mana         = Vital::FromAbi(a.mana);
        l.EnergyShield = Vital::FromAbi(a.energy_shield);
        l.Address      = a.address;
        l.OwnerAddress = a.owner_address;
        l.Valid        = a.valid != 0;
        return l;
    }
};

struct Render {
    float     WorldX = 0, WorldY = 0, WorldZ = 0;
    float     ModelBoundsX = 0, ModelBoundsY = 0, ModelBoundsZ = 0;
    float     TerrainHeight = 0;
    uintptr_t Address = 0;
    uintptr_t OwnerAddress = 0;
    bool      Valid = false;

    static Render FromAbi(const RenderAbi& a) {
        Render r;
        r.WorldX        = a.world_x;
        r.WorldY        = a.world_y;
        r.WorldZ        = a.world_z;
        r.ModelBoundsX  = a.model_bounds_x;
        r.ModelBoundsY  = a.model_bounds_y;
        r.ModelBoundsZ  = a.model_bounds_z;
        r.TerrainHeight = a.terrain_height;
        r.Address       = a.address;
        r.OwnerAddress  = a.owner_address;
        r.Valid         = a.valid != 0;
        return r;
    }
};

struct Positioned {
    int       Reaction = 0;
    bool      IsFriendly = false;
    uintptr_t Address = 0;
    uintptr_t OwnerAddress = 0;
    bool      Valid = false;

    static Positioned FromAbi(const PositionedAbi& a) {
        Positioned p;
        p.Reaction     = a.reaction;
        p.IsFriendly   = a.is_friendly != 0;
        p.Address      = a.address;
        p.OwnerAddress = a.owner_address;
        p.Valid        = a.valid != 0;
        return p;
    }
};

struct Targetable {
    bool IsTargetable = false;
    bool IsHighlightable = false;
    bool IsTargetedByPlayer = false;
    bool HiddenFromPlayer = false;
    bool MeetsQuestState = false;
    bool MeetsItemRequirements = false;
    bool Valid = false;

    static Targetable FromAbi(const TargetableAbi& a) {
        Targetable t;
        t.IsTargetable          = a.is_targetable != 0;
        t.IsHighlightable       = a.is_highlightable != 0;
        t.IsTargetedByPlayer    = a.is_targeted_by_player != 0;
        t.HiddenFromPlayer      = a.hidden_from_player != 0;
        t.MeetsQuestState       = a.meets_quest_state != 0;
        t.MeetsItemRequirements = a.meets_item_requirements != 0;
        t.Valid                 = a.valid != 0;
        return t;
    }
};

struct Chest {
    bool IsOpened = false;
    bool IsLabelVisible = false;
    bool Valid = false;

    static Chest FromAbi(const ChestAbi& a) {
        Chest c;
        c.IsOpened       = a.is_opened != 0;
        c.IsLabelVisible = a.is_label_visible != 0;
        c.Valid          = a.valid != 0;
        return c;
    }
};

struct Shrine {
    bool IsUsed = false;
    bool Valid = false;

    static Shrine FromAbi(const ShrineAbi& a) {
        Shrine s;
        s.IsUsed = a.is_used != 0;
        s.Valid  = a.valid != 0;
        return s;
    }
};

struct Stack {
    int  CurrentSize = 0;
    int  MaxSize = 0;
    bool Valid = false;

    static Stack FromAbi(const StackAbi& a) {
        Stack s;
        s.CurrentSize = a.current_size;
        s.MaxSize     = a.max_size;
        s.Valid       = a.valid != 0;
        return s;
    }
};

struct Charges {
    int  Current = 0;
    int  PerUseCharges = 0;
    bool Valid = false;

    static Charges FromAbi(const ChargesAbi& a) {
        Charges c;
        c.Current       = a.current;
        c.PerUseCharges = a.per_use_charges;
        c.Valid         = a.valid != 0;
        return c;
    }
};

struct Player {
    std::string Name;          // character name, UTF-8 (host 347+)
    uint32_t    Xp = 0;
    uint8_t     Level = 0;
    bool        Valid = false;

    static Player FromAbi(const PlayerAbi& a, const HostAbi* abi) {
        Player p;
        p.Xp    = a.xp;
        p.Level = a.level;
        p.Valid = a.valid != 0;
        p.Name  = FetchString(a.name_addr, abi);
        return p;
    }
};

struct Animated {
    std::string Path;
    uint32_t    Id = 0;
    bool        Valid = false;

    static Animated FromAbi(const AnimatedAbi& a, const HostAbi* abi) {
        Animated an;
        an.Id    = a.id;
        an.Valid = a.valid != 0;
        an.Path  = FetchString(a.path_addr, abi);
        return an;
    }
};

struct Transitionable {
    int16_t CurrentState = 0;
    bool    Valid = false;

    static Transitionable FromAbi(const TransitionableAbi& a) {
        Transitionable t;
        t.CurrentState = a.current_state;
        t.Valid        = a.valid != 0;
        return t;
    }
};

struct TriggerableBlockage {
    bool IsClosed = false;
    bool IsBlocked = false;
    bool Valid = false;

    static TriggerableBlockage FromAbi(const TriggerableBlockageAbi& a) {
        TriggerableBlockage t;
        t.IsClosed  = a.is_closed != 0;
        t.IsBlocked = a.is_blocked != 0;
        t.Valid     = a.valid != 0;
        return t;
    }
};

struct MinimapIcon {
    uintptr_t DatRowAddress = 0;   // GAME address; its first 8 bytes point to the icon's UTF-16 path (Memory.ReadWString)
    bool      Valid = false;

    static MinimapIcon FromAbi(const MinimapIconAbi& a) {
        MinimapIcon m;
        m.DatRowAddress = a.dat_row_addr;
        m.Valid         = a.valid != 0;
        return m;
    }
};

struct StateMachine {
    int       StatesCount = 0;
    uintptr_t StatesPtr = 0;
    bool      Valid = false;

    static StateMachine FromAbi(const StateMachineAbi& a) {
        StateMachine s;
        s.StatesCount = a.states_count;
        s.StatesPtr   = a.states_ptr;
        s.Valid       = a.valid != 0;
        return s;
    }
};

struct Base {
    std::string BaseTypeName;   // localized display name, UTF-8 (host 347+)
    uint8_t     Width = 0;
    uint8_t     Height = 0;
    bool        Valid = false;

    static Base FromAbi(const BaseAbi& a, const HostAbi* abi) {
        Base b;
        b.Width        = a.width;
        b.Height       = a.height;
        b.Valid        = a.valid != 0;
        b.BaseTypeName = FetchString(a.base_type_name_addr, abi);
        return b;
    }
};

struct Mods {
    bool IsIdentified = false;
    bool IsCorrupted = false;
    bool IsSplit = false;
    bool IsMirrored = false;
    bool IsRelic = false;
    bool IsSynthesised = false;
    int  Rarity = 0;
    int  ItemLevel = 0;
    int  RequiredLevel = 0;
    int  CraftedModCount = 0;
    bool Valid = false;

    static Mods FromAbi(const ModsAbi& a) {
        Mods m;
        m.IsIdentified    = a.is_identified != 0;
        m.IsCorrupted     = a.is_corrupted != 0;
        m.IsSplit         = a.is_split != 0;
        m.IsMirrored      = a.is_mirrored != 0;
        m.IsRelic         = a.is_relic != 0;
        m.IsSynthesised   = a.is_synthesised != 0;
        m.Rarity          = a.rarity;
        m.ItemLevel       = a.item_level;
        m.RequiredLevel   = a.required_level;
        m.CraftedModCount = a.crafted_mod_count;
        m.Valid           = a.valid != 0;
        return m;
    }
};

struct Stats {
    int  CurrentWeaponIndex = 0;   // 0-based: see ActiveWeaponSet
    bool IsShapeshifted = false;
    bool Valid = false;

    static Stats FromAbi(const StatsAbi& a) {
        Stats s;
        s.CurrentWeaponIndex = a.current_weapon_index;
        s.IsShapeshifted     = a.is_shapeshifted != 0;
        s.Valid              = a.valid != 0;
        return s;
    }

    // The weapon set in use, as the game numbers them: 1, 2 or 3; 0 = not known. Set 1 is worn in the inventories 3
    // and 4, set 2 in 15 and 16. The game also changes the set by itself, for a skill bound to the other one.
    int ActiveWeaponSet() const {
        return Valid && CurrentWeaponIndex >= 0 && CurrentWeaponIndex <= 2 ? CurrentWeaponIndex + 1 : 0;
    }
};

// Animation state only; a unit's current action is ComponentsService::ReadActorAction.
struct Actor {
    std::string AnimationName;
    int         AnimationId = 0;
    bool        Valid = false;

    static Actor FromAbi(const ActorAbi& a, const HostAbi* abi) {
        Actor ac;
        ac.AnimationId   = a.animation_id;
        ac.Valid         = a.valid != 0;
        ac.AnimationName = FetchString(a.animation_name_addr, abi);
        return ac;
    }
};

// A unit's current action: the game's raw Flags bitmask (IsUsingAbility() tests
// bit 0x800, its place since PoE2 1.0; 0x400 is another flag there) plus the
// target grid cell. From ComponentsService::ReadActorAction.
struct ActorAction {
    int  Flags = 0;
    int  DestX = 0;
    int  DestY = 0;
    bool Valid = false;

    bool IsUsingAbility() const { return (Flags & 0x800) != 0; }

    static ActorAction FromAbi(const ActorActionAbi& a) {
        ActorAction r;
        r.Flags = a.flags;
        r.DestX = a.dest_x;
        r.DestY = a.dest_y;
        r.Valid = a.valid != 0;
        return r;
    }
};

// One waypoint (grid cell) of a movement route from ComponentsService::ReadPathfinding.
struct PathNode { int X = 0; int Y = 0; };

struct Npc {
    uintptr_t EntityOwnerAddress = 0;
    bool      Valid = false;

    static Npc FromAbi(const NpcAbi& a) {
        Npc n;
        n.EntityOwnerAddress = a.entity_owner_addr;
        n.Valid              = a.valid != 0;
        return n;
    }
};

struct DiesAfterTime {
    uintptr_t EntityOwnerAddress = 0;
    bool      Valid = false;

    static DiesAfterTime FromAbi(const DiesAfterTimeAbi& a) {
        DiesAfterTime d;
        d.EntityOwnerAddress = a.entity_owner_addr;
        d.Valid              = a.valid != 0;
        return d;
    }
};

struct Buff {
    std::string Name;
    float       TotalTime = 0;
    float       TimeLeft = 0;
    int16_t     Charges = 0;
    int16_t     FlaskSlot = 0;
    int16_t     Effectiveness = 0;
    uint32_t    SourceEntityId = 0;

    static Buff FromAbi(const BuffAbi& a, const HostAbi* abi) {
        Buff b;
        b.TotalTime      = a.total_time;
        b.TimeLeft       = a.time_left;
        b.Charges        = a.charges;
        b.FlaskSlot      = a.flask_slot;
        b.Effectiveness  = a.effectiveness;
        b.SourceEntityId = a.source_entity_id;
        b.Name           = FetchString(a.name_addr, abi);
        return b;
    }
};

struct Buffs {
    bool Valid = false;

    static Buffs FromAbi(const BuffsAbi& a) {
        Buffs b;
        b.Valid = a.valid != 0;
        return b;
    }
};

struct ActiveSkill {
    std::string Name;
    int  CurrentSize = 0;
    int  TotalUses = 0;
    int  UseStage = 0;
    int  CastType = 0;
    int  TotalCooldownMs = 0;
    bool CanBeUsed = false;

    int  MaxUses = 0;
    int  TotalActiveCooldowns = 0;
    uint32_t  EquipmentInfoPacked = 0;
    uintptr_t GrantedEffectsPerLevelAddr = 0;
    uintptr_t ActiveSkillsDatAddr = 0;
    uintptr_t GrantedEffectStatSetsPerLevelAddr = 0;
    uintptr_t SkillDetailsAddr = 0;

    // Place on the visible main skill bar (0-based); -1 when the skill is not socketed on that bar
    // directly. At most one skill answers each slot: the one whose icon is drawn there.
    int  SkillSlotIndex = -1;
    bool IsOnSkillBar   = false;

    struct EquipmentInfo {
        uint32_t  GemNameHash = 0;
        int       InventorySlot = 0;
        int       LinkIndex = 0;
        int       SocketIndex = 0;
        int       UnknownFlag = 0;
        bool      CanBeOnPlayerItem = false;
    } Equipment;

    static ActiveSkill FromAbi(const ActiveSkillAbi& a, const HostAbi* abi) {
        ActiveSkill s;
        s.CurrentSize     = a.current_size;
        s.TotalUses       = a.total_uses;
        s.UseStage        = a.use_stage;
        s.CastType        = a.cast_type;
        s.TotalCooldownMs = a.total_cooldown_ms;
        s.CanBeUsed       = a.can_be_used != 0;
        s.Name            = FetchString(a.name_addr, abi);

        s.MaxUses                          = a.max_uses;
        s.TotalActiveCooldowns             = a.total_active_cooldowns;
        s.EquipmentInfoPacked              = a.equipment_info_packed;
        s.GrantedEffectsPerLevelAddr       = a.granted_effects_per_level_addr;
        s.ActiveSkillsDatAddr              = a.active_skills_dat_addr;
        s.GrantedEffectStatSetsPerLevelAddr = a.granted_effect_stat_sets_per_level_addr;
        s.SkillDetailsAddr                 = a.skill_details_addr;
        s.SkillSlotIndex                   = a.skill_slot_index;
        s.IsOnSkillBar                     = a.is_on_skill_bar != 0;

        uint32_t packed = a.equipment_info_packed;
        s.Equipment.GemNameHash   = packed >> 0x10;
        uint32_t low = packed & 0x0000FFFF;
        s.Equipment.InventorySlot = static_cast<int>((low & 0x7F) + 1);
        low >>= 7;
        s.Equipment.LinkIndex     = static_cast<int>(low & 0x07);
        low >>= 3;
        s.Equipment.SocketIndex   = static_cast<int>(low & 0x07);
        low >>= 3;
        s.Equipment.UnknownFlag   = static_cast<int>(low & 0x03);
        low >>= 2;
        s.Equipment.CanBeOnPlayerItem = low > 0;

        return s;
    }
};

struct Mod {
    std::string Name;          // the first stat key (an ASCII id, not display text)
    std::string StatKey;
    std::string AffixName;     // localized affix name ("of the Ox"), UTF-8 (host 347+)
    std::string Id;            // Mods.dat Id: match on it, many mods share a stat key
    uint32_t    Hash32 = 0;    // Mods.dat HASH32 catalog key
    int   GenerationType = 0;
    float Value0 = 0.f;
    float Value1 = 0.f;
    ModKind Kind = ModKind::Implicit;
    // Every rolled value (at most 8) and the stat keys, StatKeys[i] that of Values[i], from
    // InventoryService::ReadItemMods on a host that has them (HasAllModValues, desktop 438+); empty otherwise. StatKeys
    // can be shorter than Values: the host finds the keys of a mod's first four stats only.
    std::vector<int32_t>     Values;
    std::vector<std::string> StatKeys;

    static Mod FromAbi(const ModAbi& a, ModKind kind, const HostAbi* abi) {
        Mod m;
        m.GenerationType = a.generation_type;
        m.Value0         = a.value0;
        m.Value1         = a.value1;
        m.Kind           = kind;
        m.Name           = FetchString(a.name_addr, abi);
        m.StatKey        = FetchString(a.stat_key_addr, abi);
        m.AffixName      = FetchString(a.affix_name_addr, abi);
        m.Id             = FetchString(a.id_addr, abi);
        m.Hash32         = a.hash32;
        return m;
    }

    // The same mod with all its values. The fields an older host gives read as they do there: a mod without a stat
    // key has its Id as Name and StatKey.
    static Mod FromAbi(const ItemModExAbi& a) {
        Mod m;
        const auto text = [](const char* s) { return s ? std::string(s) : std::string(); };
        const auto count = [](int32_t n) { return static_cast<size_t>(n < 0 ? 0 : (n > 8 ? 8 : n)); };
        static_assert(sizeof(a.values) / sizeof(a.values[0]) == 8 && sizeof(a.stat_keys) / sizeof(a.stat_keys[0]) == 8);
        m.GenerationType = a.generation_type;
        m.Hash32         = a.hash32;
        m.Kind           = static_cast<ModKind>(a.kind);
        m.Id             = text(a.id);
        m.AffixName      = text(a.affix_name);
        m.Values.assign(a.values, a.values + count(a.value_count));
        for (size_t i = 0; i < count(a.stat_key_count); ++i) m.StatKeys.push_back(text(a.stat_keys[i]));
        if (m.Values.size() > 0) m.Value0 = static_cast<float>(m.Values[0]);
        if (m.Values.size() > 1) m.Value1 = static_cast<float>(m.Values[1]);
        m.Name    = m.StatKeys.empty() ? m.Id : m.StatKeys.front();
        m.StatKey = m.Name;
        return m;
    }
};

struct ItemMods {
    int Rarity = 0;
    int ItemLevel = 0;
    int RequiredLevel = 0;
    int CraftedModCount = 0;
    bool IsIdentified = false;
    bool IsCorrupted = false;
    // The next four: always false on an older host (ComponentsService::ReadMods has them there).
    bool IsSplit = false;
    bool IsMirrored = false;
    bool IsRelic = false;
    bool IsSynthesised = false;
    std::vector<Mod> ImplicitMods;
    std::vector<Mod> ExplicitMods;
    std::vector<Mod> EnchantMods;
    std::vector<Mod> HellscapeMods;
    std::vector<Mod> CrucibleMods;
    bool Valid = false;

    void Add(Mod mod) {   // to the list of its Kind
        switch (mod.Kind) {
            case ModKind::Implicit:  ImplicitMods.push_back(std::move(mod));  break;
            case ModKind::Explicit:  ExplicitMods.push_back(std::move(mod));  break;
            case ModKind::Enchant:   EnchantMods.push_back(std::move(mod));   break;
            case ModKind::Hellscape: HellscapeMods.push_back(std::move(mod)); break;
            case ModKind::Crucible:  CrucibleMods.push_back(std::move(mod));  break;
            default: break;
        }
    }
};

// One monster modifier (ComponentsService::EnumerateMonsterMods). Match on Id (most stable),
// Metadata, or a hash. Metadata is empty for a mod that is no monster mod.
struct MonsterMod {
    std::string Id;        // Mods.dat Id, e.g. "MonsterAbyssLightlessFaction1"
    std::string Name;      // Mods.dat Name (display), e.g. "Abyssal"; localized UTF-8 (host 347+)
    std::string Metadata;  // Mods.dat MonsterMetadata, e.g. "Metadata/.../LightlessWells"
    uint16_t    Hash16 = 0;          // e.g. 0x63D1
    uint32_t    Hash32 = 0;          // e.g. 0xBFDA2A36
    int         GenerationType = 0;  // 1=Prefix 2=Suffix 3=Implicit

    static MonsterMod FromAbi(const MonsterModAbi& a, const HostAbi* abi) {
        MonsterMod m;
        m.Id             = FetchString(a.id_addr, abi);
        m.Name           = FetchString(a.display_name_addr, abi);
        m.Metadata       = FetchString(a.metadata_addr, abi);
        m.Hash16         = a.hash16;
        m.Hash32         = a.hash32;
        m.GenerationType = a.generation_type;
        return m;
    }
};

// A ground effect read from a VisibleServerGroundEffect entity (ComponentsService::ReadGroundEffect).
// Match on TypeId, which tells apart the many effects that share one path and survives patches. The
// position is the entity's own.
struct GroundEffect {
    bool        Valid = false;
    std::string TypeId;        // groundeffecttypes.Id — the stable key, e.g. "ShockedGround"
    float       Radius = 0.f;  // world units (e.g. 190.0); 0 = unset by this variant
    std::string EndEffect;     // end behaviour: "fadeout" / "close" / "end"
    std::string BuffVisual1;   // buffvisuals.Id, e.g. "ground_fire_burn_white" (empty if unset)
    std::string BuffVisual2;   // buffdefinitions.Name, e.g. "ground_tar_gold" (empty if unset)
    std::string AoFile;        // first .ao/.aoc visual path (empty if none)
    uintptr_t   GroundEffectsRowAddr = 0;     // raw groundeffects.datc64 row ptr (session-stable)
    uintptr_t   GroundEffectTypesRowAddr = 0; // raw groundeffecttypes.datc64 row ptr

    static GroundEffect FromAbi(const GroundEffectAbi& a, const HostAbi* abi) {
        GroundEffect g;
        g.Valid                    = a.valid != 0;
        g.Radius                   = a.radius;
        g.TypeId                   = FetchWStringNarrow(a.type_id_addr, abi);
        g.EndEffect                = FetchWStringNarrow(a.end_effect_addr, abi);
        g.BuffVisual1              = FetchWStringNarrow(a.buff_visual1_addr, abi);
        g.BuffVisual2              = FetchWStringNarrow(a.buff_visual2_addr, abi);
        g.AoFile                   = FetchWStringNarrow(a.ao_file_addr, abi);
        g.GroundEffectsRowAddr     = a.ground_effects_row;
        g.GroundEffectTypesRowAddr = a.ground_effect_types_row;
        return g;
    }
};

struct UiElement {
    uintptr_t ParentAddress = 0;
    int       ChildCount = 0;
    float     RelativeX = 0, RelativeY = 0;
    float     PositionModX = 0, PositionModY = 0;
    float     UnscaledWidth = 0, UnscaledHeight = 0;
    float     LocalScaleMultiplier = 1.f;
    uint32_t  Flags = 0;
    uint16_t  ElementType = 0;
    uint8_t   ScaleIndex = 0;
    bool      IsVisible = false;
    bool      HasPositionModifier = false;
    uintptr_t StringIdAddress = 0;   // GAME address of the text's std::wstring (Memory.ReadStdWString); or call GetText
    bool      Valid = false;

    static UiElement FromAbi(const UiElementAbi& a) {
        UiElement u;
        u.ParentAddress         = a.parent_addr;
        u.ChildCount            = a.child_count;
        u.RelativeX             = a.relative_x;
        u.RelativeY             = a.relative_y;
        u.PositionModX          = a.position_mod_x;
        u.PositionModY          = a.position_mod_y;
        u.UnscaledWidth         = a.unscaled_width;
        u.UnscaledHeight        = a.unscaled_height;
        u.LocalScaleMultiplier  = a.local_scale_multiplier;
        u.Flags                 = a.flags;
        u.ElementType           = a.element_type;
        u.ScaleIndex            = a.scale_index;
        u.IsVisible             = a.is_visible != 0;
        u.HasPositionModifier   = a.has_position_modifier != 0;
        u.StringIdAddress       = a.string_id_addr;
        u.Valid                 = a.valid != 0;
        return u;
    }
};

struct MapTransform {
    float CenterX = 0, CenterY = 0;
    float ScaleX = 0, ScaleY = 0;
    float PlayerGridX = 0, PlayerGridY = 0;
    bool  IsVisible = false;

    static MapTransform FromAbi(const MapTransformAbi& a) {
        MapTransform m;
        m.CenterX     = a.center_x;
        m.CenterY     = a.center_y;
        m.ScaleX      = a.scale_x;
        m.ScaleY      = a.scale_y;
        m.PlayerGridX = a.player_grid_x;
        m.PlayerGridY = a.player_grid_y;
        m.IsVisible   = a.is_visible != 0;
        return m;
    }
};

struct MapData {
    float CenterX = 0, CenterY = 0;
    float SizeX = 0, SizeY = 0;
    float ShiftX = 0, ShiftY = 0;
    float DefaultShiftX = 0, DefaultShiftY = 0;
    float Zoom = 0;
    float Scale = 0;
    bool  IsVisible = false;

    static MapData FromAbi(const MapDataAbi& a) {
        MapData m;
        m.CenterX       = a.center_x;
        m.CenterY       = a.center_y;
        m.SizeX         = a.size_x;
        m.SizeY         = a.size_y;
        m.ShiftX        = a.shift_x;
        m.ShiftY        = a.shift_y;
        m.DefaultShiftX = a.default_shift_x;
        m.DefaultShiftY = a.default_shift_y;
        m.Zoom          = a.zoom;
        m.Scale         = a.scale;
        m.IsVisible     = a.is_visible != 0;
        return m;
    }
};

struct Vitals {
    int  CurrentHP = 0, MaxHP = 0, HPPercent = 0;
    int  CurrentES = 0, MaxES = 0, ESPercent = 0;
    int  CurrentMP = 0, MaxMP = 0, MPPercent = 0;
    bool IsTownOrHideout = false;
    bool IsPaused = false;
    bool IsValid = false;

    static Vitals FromAbi(const VitalsAbi& a) {
        Vitals v;
        v.CurrentHP       = a.current_hp;
        v.MaxHP           = a.max_hp;
        v.HPPercent       = a.hp_percent;
        v.CurrentES       = a.current_es;
        v.MaxES           = a.max_es;
        v.ESPercent       = a.es_percent;
        v.CurrentMP       = a.current_mp;
        v.MaxMP           = a.max_mp;
        v.MPPercent       = a.mp_percent;
        v.IsTownOrHideout = a.is_town_or_hideout != 0;
        v.IsPaused        = a.is_paused != 0;
        v.IsValid         = a.is_valid != 0;
        return v;
    }
};

struct TgtLocation {
    std::string Path;
    int   TileX = 0;
    int   TileY = 0;
    float X = 0;
    float Y = 0;

    static TgtLocation FromAbi(const TgtLocationAbi& a, const HostAbi* abi) {
        TgtLocation t;
        t.TileX = a.tile_x;
        t.TileY = a.tile_y;
        t.X     = a.x;
        t.Y     = a.y;
        t.Path  = FetchString(a.path_addr, abi);
        return t;
    }
};

// One generated room of the current area (TerrainService::GetAreaRooms), as the host Radar matches its
// room targets against. Grid units are those of the walkable grid and of entity grid positions.
struct AreaRoom {
    std::string Name;            // room resource path, UTF-8, e.g.
                                 // "Metadata/Terrain/Gallows/Act1/1_11/Rooms/Ritual_02.arm"
    int   MinTileX = 0;          // tile bounds as the game stores them; one tile
    int   MinTileY = 0;          // spans 23 grid cells, so the room covers grid
    int   MaxTileX = 0;          // MinTile * 23 .. MaxTile * 23 on each axis
    int   MaxTileY = 0;
    float GridX = 0;             // room centre in grid cells: the Radar's room-target
    float GridY = 0;             // point before it snaps to a walkable cell
                                 // (the centre itself may be unwalkable)
    uint32_t GraphIndex = 0;     // which area graph / which room in it
    uint32_t RoomIndex = 0;

    // The Radar's RoomPattern rule: the WHOLE name must match, ASCII case is
    // ignored, '*' matches any run of characters (also none); there is no other
    // wildcard. An empty (or NULL) pattern matches nothing. No allocation.
    bool Matches(const char* pattern) const {
        return pattern && *pattern && MatchPattern(Name.c_str(), pattern);
    }
    bool Matches(const std::string& pattern) const { return Matches(pattern.c_str()); }

    static bool MatchPattern(const char* name, const char* pattern) {
        if (!name || !pattern) return false;
        auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; };
        const char* s = name;
        const char* p = pattern;
        const char* starS = nullptr;   // name position the last '*' resumes from
        const char* starP = nullptr;   // pattern position after the last '*'
        while (*s) {
            if (*p == '*') {
                while (*p == '*') ++p;
                if (!*p) return true;
                starP = p;
                starS = s;
            } else if (lower(*s) == lower(*p)) {
                ++s;
                ++p;
            } else if (starP) {
                s = ++starS;
                p = starP;
            } else {
                return false;
            }
        }
        while (*p == '*') ++p;
        return *p == '\0';
    }

    static AreaRoom FromAbi(const AreaRoomAbi& a) {
        AreaRoom r;
        r.Name       = a.name ? a.name : "";
        r.MinTileX   = a.min_tile_x;
        r.MinTileY   = a.min_tile_y;
        r.MaxTileX   = a.max_tile_x;
        r.MaxTileY   = a.max_tile_y;
        r.GridX      = a.grid_x;
        r.GridY      = a.grid_y;
        r.GraphIndex = a.graph_index;
        r.RoomIndex  = a.room_index;
        return r;
    }
};

// TerrainService::GetAreaRooms result.
struct AreaRooms {
    bool     Supported = false;  // false: the host predates this call (Rooms empty)
    bool     Ready = false;      // Rooms is the current area's list (may be empty);
                                 // false while not in game, loading, or while the
                                 // host is still reading the area's rooms
    uint64_t Revision = 0;       // nonzero names this published list and is never
                                 // reused for another one while the host runs;
                                 // 0 whenever Ready is false
    std::vector<AreaRoom> Rooms;
};

// How UiService::FindElements compares an element (PSDK_UI_MATCH_*).
enum class UiMatchKind : int32_t {
    ControlName       = PSDK_UI_MATCH_CONTROL_NAME,         // control name == text
    ControlNamePrefix = PSDK_UI_MATCH_CONTROL_NAME_PREFIX,  // control name starts with text
    StringId          = PSDK_UI_MATCH_STRING_ID,            // localized display text == text
};

// What the game's tooltip belongs to (UiService::ReadGameTooltip, PSDK_TOOLTIP_*).
enum class TooltipKind : int32_t {
    Other   = PSDK_TOOLTIP_OTHER,     // a skill's support socket, a buff, a button: Element only
    Item    = PSDK_TOOLTIP_ITEM,      // ItemEntity
    Passive = PSDK_TOOLTIP_PASSIVE,   // PassiveId, PassiveName
};

// OverlayService::SetEntityScanFlags bits (PSDK_SCAN_*), OR-combined.
namespace EntityScan {
inline constexpr uint32_t IncludeSleeping = PSDK_SCAN_INCLUDE_SLEEPING;  // + sleeping map, decoration ids
inline constexpr uint32_t StashObjects    = PSDK_SCAN_STASH_OBJECTS;     // keep GameService::EnumerateStashObjects' list
}

// Which stash (PSDK_STASH_DOMAIN_*).
enum class StashDomain : int32_t {
    Own   = PSDK_STASH_DOMAIN_OWN,     // the player's own stash
    Guild = PSDK_STASH_DOMAIN_GUILD,   // the guild stash
};

// One stash object of the current area (GameService::EnumerateStashObjects).
struct StashObject {
    uint32_t    EntityId = 0;
    StashDomain Domain = StashDomain::Own;
    int         Rank = 0;            // 2 = the domain's unskinned object (Stash / GuildStash),
                                     // 1 = another stash of the domain (a skin, an affinity or pet stash)
    float       WorldX = 0, WorldY = 0, WorldZ = 0;
    float       GridX = 0, GridY = 0;
    uintptr_t   EntityAddress = 0;   // game entity base, 0 when unknown
    std::string Path;                // metadata path

    static StashObject FromAbi(const StashObjectAbi& a) {
        StashObject o;
        o.EntityId      = a.entity_id;
        o.Domain        = static_cast<StashDomain>(a.domain);
        o.Rank          = a.rank;
        o.WorldX        = a.world_x;
        o.WorldY        = a.world_y;
        o.WorldZ        = a.world_z;
        o.GridX         = a.grid_x;
        o.GridY         = a.grid_y;
        o.EntityAddress = a.entity_address;
        o.Path          = a.path ? a.path : "";
        return o;
    }
};

// One tab of an open stash panel, or the control that opens its tab list
// (GameService::EnumerateStashTabs).
struct StashTab {
    int         Index = -1;          // position in the tab list (0-based); -1 for the toggle
    int         IsActive = -1;       // 1 the selected tab, 0 not, -1 the host cannot tell
    bool        OnScreen = false;    // X/Y/W/H is a visible, clickable rect
    float       X = 0, Y = 0, W = 0, H = 0;   // client pixels (filled whenever known)
    std::string Name;                // the user's tab name, UTF-8

    float CenterX() const { return X + W * 0.5f; }
    float CenterY() const { return Y + H * 0.5f; }

    static StashTab FromAbi(const StashTabAbi& a) {
        StashTab t;
        t.Index    = a.index;
        t.IsActive = a.is_active;
        t.OnScreen = a.on_screen != 0;
        t.X = a.x; t.Y = a.y; t.W = a.w; t.H = a.h;
        t.Name     = a.name ? a.name : "";
        return t;
    }
};

// GameService::EnumerateStashTabs result.
struct StashTabList {
    bool Supported = false;   // false: the host predates EnumerateStashTabs (Status -2)
    int  Status = -2;         // >= 0: the panel is open, Status tabs listed;
                              // -1: that panel is not open (or not in game);
                              // -2: this host does not support the domain
    std::vector<StashTab> Tabs;
    StashTab Toggle;          // the control that opens a collapsed tab list;
                              // OnScreen == false when the host cannot name it
    bool IsOpen() const { return Status >= 0; }
};

// One item of a listing or snapshot. Rarity, ItemLevel, RequiredLevel, IsIdentified, IsCorrupted and
// CraftedModCount are ALWAYS 0 / false here, which keeps a scan cheap: read them per item with
// InventoryService::ReadItemRarity / ReadItemMods(Address).
struct InventoryItem {
    uintptr_t Address = 0;
    int       SlotX = 0;
    int       SlotY = 0;
    int       Width = 0;
    int       Height = 0;
    int       StackCount = 0;
    int       Rarity = 0;
    int       ItemLevel = 0;
    int       RequiredLevel = 0;
    bool      IsIdentified = false;
    bool      IsCorrupted = false;
    bool      IsCurrency = false;
    int       CraftedModCount = 0;
    std::string Path;          // Metadata/Items/... (ASCII id)
    // Localized display names in the game client's language, UTF-8 (host 347+). An unidentified
    // unique is named from its art, in English (the price database's name). UniqueName also holds an
    // identified rare's random name: a name there is no sign of a unique.
    std::string BaseTypeName;
    std::string UniqueName;

    float     ScreenX = 0.0f;
    float     ScreenY = 0.0f;
    float     ScreenW = 0.0f;
    float     ScreenH = 0.0f;
    bool      ScreenValid = false;

    static InventoryItem FromAbi(const InventoryItemAbi& a, const HostAbi* abi) {
        InventoryItem i;
        i.Address          = a.address;
        i.SlotX            = a.slot_x;
        i.SlotY            = a.slot_y;
        i.Width            = a.width;
        i.Height           = a.height;
        i.StackCount       = a.stack_count;
        i.Rarity           = a.rarity;
        i.ItemLevel        = a.item_level;
        i.RequiredLevel    = a.required_level;
        i.IsIdentified     = a.is_identified != 0;
        i.IsCorrupted      = a.is_corrupted != 0;
        i.IsCurrency       = a.is_currency != 0;
        i.CraftedModCount  = a.crafted_mod_count;
        i.Path             = FetchString(a.path_addr, abi);
        i.BaseTypeName     = FetchString(a.base_type_name_addr, abi);
        i.UniqueName       = FetchString(a.unique_name_addr, abi);
        i.ScreenX          = a.screen_x;
        i.ScreenY          = a.screen_y;
        i.ScreenW          = a.screen_w;
        i.ScreenH          = a.screen_h;
        i.ScreenValid      = a.screen_valid != 0;
        return i;
    }
};

struct Flask {
    uintptr_t   EntityAddress = 0;
    int32_t     SlotIndex = -1;
    int32_t     ChargesCurrent = 0;
    int32_t     PerUseBase = 0;
    int32_t     PerUseEffective = 0;
    bool        Usable = false;
    bool        Active = false;
    bool        IsLife = false;
    bool        IsMana = false;
    int32_t     SlotX = 0;
    int32_t     SlotY = 0;
    int32_t     ModCount = 0;
    std::string Name;
    std::string BaseType;
    std::string Path;
    bool        Valid = false;

    static Flask FromAbi(const FlaskAbi& a, const HostAbi* abi) {
        Flask f;
        f.EntityAddress    = a.entity_address;
        f.SlotIndex        = a.slot_index;
        f.ChargesCurrent   = a.charges_current;
        f.PerUseBase       = a.per_use_base;
        f.PerUseEffective  = a.per_use_effective;
        f.Usable           = a.usable != 0;
        f.Active           = a.active != 0;
        f.IsLife           = a.is_life != 0;
        f.IsMana           = a.is_mana != 0;
        f.SlotX            = a.slot_x;
        f.SlotY            = a.slot_y;
        f.ModCount         = a.mod_count;
        f.Valid            = a.valid != 0;
        f.Name             = FetchString(a.name_addr, abi);
        f.BaseType         = FetchString(a.base_type_addr, abi);
        f.Path             = FetchString(a.path_addr, abi);
        return f;
    }
};

struct Charm {
    uintptr_t   EntityAddress = 0;
    int32_t     SlotIndex = -1;
    int32_t     ChargesCurrent = 0;
    int32_t     PerUseBase = 0;
    bool        Active = false;
    int32_t     SlotX = 0;
    int32_t     SlotY = 0;
    int32_t     ModCount = 0;
    std::string Name;
    std::string BaseType;
    std::string Path;
    bool        Valid = false;

    static Charm FromAbi(const CharmAbi& a, const HostAbi* abi) {
        Charm c;
        c.EntityAddress    = a.entity_address;
        c.SlotIndex        = a.slot_index;
        c.ChargesCurrent   = a.charges_current;
        c.PerUseBase       = a.per_use_base;
        c.Active           = a.active != 0;
        c.SlotX            = a.slot_x;
        c.SlotY            = a.slot_y;
        c.ModCount         = a.mod_count;
        c.Valid            = a.valid != 0;
        c.Name             = FetchString(a.name_addr, abi);
        c.BaseType         = FetchString(a.base_type_addr, abi);
        c.Path             = FetchString(a.path_addr, abi);
        return c;
    }
};

struct InventoryGrid {
    float GridScreenX = 0;
    float GridScreenY = 0;
    float CellSize = 0;
    bool  Valid = false;
};

struct Inventory {
    int       InventoryId = 0;
    int       TotalBoxesX = 0;
    int       TotalBoxesY = 0;
    int       ServerRequestCounter = 0;   // the game's change counter of the inventory; 0 on hosts up to desktop 425
    uintptr_t Address = 0;
    InventoryGrid Grid;
    std::vector<InventoryItem> Items;

    static Inventory FromAbi(const InventoryAbi& a) {
        Inventory i;
        i.InventoryId          = a.inventory_id;
        i.TotalBoxesX          = a.total_boxes_x;
        i.TotalBoxesY          = a.total_boxes_y;
        i.ServerRequestCounter = a.server_request_counter;
        i.Address              = a.address;
        i.Grid.GridScreenX     = a.grid_screen_x;
        i.Grid.GridScreenY     = a.grid_screen_y;
        i.Grid.CellSize        = a.cell_size;
        i.Grid.Valid           = a.grid_valid != 0;
        return i;
    }
};

// Supported == false: a host older than this call. Ready == false: no usable scan yet; an empty Items
// vector means an empty inventory only with Ready. ScanStamp names the scan, not this call.
struct InventorySnapshot {
    bool Supported = false;
    bool Ready = false;
    uint64_t ScanStamp = 0;
    uint64_t AreaChangeCounter = 0; // the Snapshot::AreaChangeCounter of the area it was read in
    Inventory Value;
};

// The open Guild Stash tab (PSDK_INVENTORY_ID_GUILD_STASH): in GetAll() / Get() only while the Guild
// Stash panel is open. Separate guild storage from the player's own stash tabs with these before
// depositing or withdrawing.
inline bool IsGuildStashInventoryId(int inventoryId) {
    return inventoryId == PSDK_INVENTORY_ID_GUILD_STASH;
}
inline bool IsGuildStashInventory(const Inventory& inv) {
    return IsGuildStashInventoryId(inv.InventoryId);
}

// The player's own merchant-shop tabs (PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + k, see
// PluginAbi.h): reachable by id only, never in GetAll(); every tab is named "MerchantTab".
// Never treat one as a stash: a Ctrl+click takes a listed item out of the shop.
inline bool IsMerchantTabInventoryId(int inventoryId) {
    return inventoryId >= PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST &&
           inventoryId < PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST + PSDK_INVENTORY_ID_MERCHANT_TAB_COUNT;
}

// The character's own equipment, by the inventory ids of the current game: body armour 2, weapon set 1 in 3 and 4,
// helmet 5, amulet 6, rings 7 and 8, gloves 9, boots 10, belt 11, flasks and charms 12, weapon set 2 in 15 and 16, the
// jewels in the passive tree 24. Scan(-1) never reads their items unless they are asked for by id
// (InventoryService::ScanEquipment).
inline constexpr int kEquipmentInventoryIds[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 24 };
inline constexpr bool IsEquipmentInventoryId(int inventoryId) {
    for (const int id : kEquipmentInventoryIds)
        if (id == inventoryId) return true;
    return false;
}

// Per-entity component addresses (0 = absent). Pass a non-zero member to the
// matching ComponentsService::Read* call; HasX() are convenience checks.
struct ComponentAddresses {
    uintptr_t Render = 0, Positioned = 0, Life = 0, Targetable = 0;
    uintptr_t Chest = 0, Shrine = 0, Player = 0, Npc = 0;
    uintptr_t Buffs = 0;
    uintptr_t WorldItem = 0, AreaTransition = 0, MinimapIcon = 0;
    uintptr_t Stats = 0, Actor = 0, Animated = 0, Base = 0;
    uintptr_t Charges = 0, Mods = 0, Stack = 0, Transitionable = 0;
    uintptr_t StateMachine = 0, DiesAfterTime = 0;
    uintptr_t TriggerableBlockage = 0, OMP = 0;

    static ComponentAddresses FromAbi(const ComponentAddressesAbi& a) {
        ComponentAddresses c;
        c.Render               = a.render;
        c.Positioned           = a.positioned;
        c.Life                 = a.life;
        c.Targetable           = a.targetable;
        c.Chest                = a.chest;
        c.Shrine               = a.shrine;
        c.Player               = a.player;
        c.Npc                  = a.npc;
        c.Buffs                = a.buffs;
        c.WorldItem            = a.world_item;
        c.AreaTransition       = a.area_transition;
        c.MinimapIcon          = a.minimap_icon;
        c.Stats                = a.stats;
        c.Actor                = a.actor;
        c.Animated             = a.animated;
        c.Base                 = a.base;
        c.Charges              = a.charges;
        c.Mods                 = a.mods;
        c.Stack                = a.stack;
        c.Transitionable       = a.transitionable;
        c.StateMachine         = a.state_machine;
        c.DiesAfterTime        = a.dies_after_time;
        c.TriggerableBlockage  = a.triggerable_blockage;
        c.OMP                  = a.omp;
        return c;
    }

    bool HasRender() const              { return Render != 0; }
    bool HasPositioned() const          { return Positioned != 0; }
    bool HasLife() const                { return Life != 0; }
    bool HasTargetable() const          { return Targetable != 0; }
    bool HasChest() const               { return Chest != 0; }
    bool HasShrine() const              { return Shrine != 0; }
    bool HasPlayer() const              { return Player != 0; }
    bool HasNpc() const                 { return Npc != 0; }
    bool HasBuffs() const               { return Buffs != 0; }
    bool HasWorldItem() const           { return WorldItem != 0; }
    bool HasAreaTransition() const      { return AreaTransition != 0; }
    bool HasMinimapIcon() const         { return MinimapIcon != 0; }
    bool HasStats() const               { return Stats != 0; }
    bool HasActor() const               { return Actor != 0; }
    bool HasAnimated() const            { return Animated != 0; }
    bool HasBase() const                { return Base != 0; }
    bool HasCharges() const             { return Charges != 0; }
    bool HasMods() const                { return Mods != 0; }
    bool HasStack() const               { return Stack != 0; }
    bool HasTransitionable() const      { return Transitionable != 0; }
    bool HasStateMachine() const        { return StateMachine != 0; }
    bool HasDiesAfterTime() const       { return DiesAfterTime != 0; }
    bool HasTriggerableBlockage() const { return TriggerableBlockage != 0; }
    bool HasOMP() const                 { return OMP != 0; }
};

using EntityComponents = ComponentAddresses;

// One entity. Address identifies it (pass to ReadPathfinding etc.); Components
// holds its component addresses; grid vs world coords are both provided.
struct Entity {
    uint32_t  Id = 0;
    uintptr_t Address = 0;
    uintptr_t EntityDetailsAddress = 0;
    uintptr_t RenderComponentAddress = 0;
    bool      IsValid = false;
    PluginSDK::EntityType    EntityType    = PluginSDK::EntityType::Unidentified;
    PluginSDK::EntitySubtype EntitySubtype = PluginSDK::EntitySubtype::Unidentified;
    PluginSDK::EntityState   EntityState   = PluginSDK::EntityState::None;
    int       Rarity = 0;
    int       Reaction = 0;
    float     GridPositionX = 0, GridPositionY = 0;
    float     TerrainHeight = 0;
    float     WorldX = 0, WorldY = 0, WorldZ = 0;
    float     ModelBoundsZ = 0;
    std::wstring Path;
    std::wstring PlayerName;
    std::string  TgtPath;   // unused: always empty
    int       CurrentHP = 0, MaxHP = 0;
    int       CurrentES = 0, MaxES = 0;
    bool      IsSleeping = false;
    bool      IsChestOpened = false;
    PluginSDK::NearbyZone Zone = PluginSDK::NearbyZone::None;
    ComponentAddresses Components;

    static Entity FromAbi(const EntityInfoAbi& e,
                          const ComponentAddressesAbi& c,
                          const HostAbi* abi) {
        Entity x;
        x.Id                       = e.id;
        x.Address                  = e.address;
        x.EntityDetailsAddress     = e.entity_details_address;
        x.RenderComponentAddress   = e.render_component_address;
        x.EntityType               = static_cast<PluginSDK::EntityType>(e.entity_type);
        x.EntitySubtype            = static_cast<PluginSDK::EntitySubtype>(e.entity_subtype);
        x.EntityState              = static_cast<PluginSDK::EntityState>(e.entity_state);
        x.Rarity                   = e.rarity;
        x.Reaction                 = e.reaction;
        x.Zone                     = static_cast<PluginSDK::NearbyZone>(e.zone);
        x.GridPositionX            = e.grid_x;
        x.GridPositionY            = e.grid_y;
        x.TerrainHeight            = e.terrain_height;
        x.WorldX                   = e.world_x;
        x.WorldY                   = e.world_y;
        x.WorldZ                   = e.world_z;
        x.ModelBoundsZ             = e.model_bounds_z;
        x.CurrentHP                = e.hp_current;
        x.MaxHP                    = e.hp_max;
        x.CurrentES                = e.es_current;
        x.MaxES                    = e.es_max;
        x.IsValid                  = e.is_valid != 0;
        x.IsSleeping               = e.is_sleeping != 0;
        x.IsChestOpened            = e.is_chest_opened != 0;
        x.Path                     = FetchWString(e.path_addr, abi);
        x.PlayerName               = FetchWString(e.player_name_addr, abi);
        x.TgtPath                  = FetchString(e.tgt_path_addr, abi);
        x.Components               = ComponentAddresses::FromAbi(c);
        return x;
    }
};

// One frame of world state from GameService::GetSnapshot(), the entity list included. Inventories and
// buffs come from their services.
struct Snapshot {
    GameState   State = GameState::NotLoaded;
    std::string CurrentAreaName;
    std::string CurrentAreaHash;
    int         CurrentAreaLevel = 0;
    bool        IsTown = false;
    bool        IsHideout = false;
    bool        IsPaused = false;
    bool        IsSkillTreeVisible = false;
    float       WorldToGridConvertor = 0;
    Entity              Player;
    std::vector<Entity> Entities;
    MapData     LargeMap;
    MapData     MiniMap;
    PluginSDK::Vitals Vitals;
    int         ScreenWidth = 0, ScreenHeight = 0;
    DWORD       ProcessId = 0;
    HWND        GameWindow = nullptr;
    bool        GameWindowForeground = true;
    bool        IsAttached = false;
    bool        IsWindowValid = false;
    uint64_t    LastUpdateTime = 0;
    uint64_t    AreaChangeCounter = 0;
    float       WorldToScreenMatrix[16] = {};

    static Snapshot FromAbi(const SnapshotAbi& a, const HostAbi* abi,
                            std::optional<EntityType> entityType = std::nullopt);
};

inline Snapshot Snapshot::FromAbi(const SnapshotAbi& a, const HostAbi* abi,
                                  std::optional<EntityType> entityType) {
    Snapshot s;
    s.State                = static_cast<GameState>(a.game_state);
    s.CurrentAreaLevel     = a.current_area_level;
    s.IsTown               = a.is_town != 0;
    s.IsHideout            = a.is_hideout != 0;
    s.IsPaused             = a.is_paused != 0;
    s.IsSkillTreeVisible   = a.is_skill_tree_visible != 0;
    s.IsAttached           = a.is_attached != 0;
    s.IsWindowValid        = a.is_window_valid != 0;
    s.GameWindowForeground = a.game_window_foreground != 0;
    s.ScreenWidth          = a.screen_width;
    s.ScreenHeight         = a.screen_height;
    s.WorldToGridConvertor = a.world_to_grid_convertor;
    s.LastUpdateTime       = a.last_update_time;
    s.AreaChangeCounter    = a.area_change_counter;
    s.ProcessId            = a.process_id;
    s.GameWindow           = a.game_window;
    s.LargeMap             = MapData::FromAbi(a.large_map);
    s.MiniMap              = MapData::FromAbi(a.mini_map);
    s.Vitals               = PluginSDK::Vitals::FromAbi(a.vitals);
    s.Player               = Entity::FromAbi(a.player, a.player_components, abi);
    s.CurrentAreaName      = FetchString(a.area_name_addr, abi);
    s.CurrentAreaHash      = FetchString(a.area_hash_addr, abi);
    for (int i = 0; i < 16; ++i) {
        s.WorldToScreenMatrix[i] = a.world_to_screen_matrix[i];
    }
    if (abi && abi->entities.enumerate) {
        struct Ctx {
            std::vector<Entity>* out;
            const HostAbi*    host;
            std::optional<EntityType> entityType;
        };
        Ctx ctx{ &s.Entities, abi, entityType };
        abi->entities.enumerate(
            [](const EntityInfoAbi* ei, const ComponentAddressesAbi* ca, void* ud) -> int32_t {
                auto* c = static_cast<Ctx*>(ud);
                // Filter the POD before materializing strings: a dense loot pile
                // can contain thousands of entities a monster-only consumer never uses.
                if (c->entityType && ei->entity_type != static_cast<int32_t>(*c->entityType))
                    return 1;
                c->out->push_back(Entity::FromAbi(*ei, *ca, c->host));
                return 1;
            },
            &ctx);
    }
    return s;
}

// One passive the character has (GameService::ReadCharacterBuild).
struct CharacterPassive {
    int  Id = 0;               // PassiveSkills.dat graph id: Path of Building's node id
    int  WeaponSet = 0;        // 0: both sets; 1-3: taken with the points of that weapon set
    int  ChoiceId = 0;         // the option picked on it (an attribute, an ascendancy choice, a quest reward), a
                               // graph id too; 0 = none
    bool IsJewelSocket = false;
    bool IsGranted = false;    // given by an item (an anoint, a jewel), not taken with a point

    // Reads a field only when the host's struct holds it whole (its size_bytes).
    static CharacterPassive FromAbi(const CharacterPassiveAbi& a) {
        CharacterPassive p;
        const size_t hostBytes = a.size_bytes;
        if (hostBytes >= offsetof(CharacterPassiveAbi, id) + sizeof(a.id)) p.Id = a.id;
        if (hostBytes >= offsetof(CharacterPassiveAbi, weapon_set) + sizeof(a.weapon_set)) p.WeaponSet = a.weapon_set;
        if (hostBytes >= offsetof(CharacterPassiveAbi, choice_id) + sizeof(a.choice_id)) p.ChoiceId = a.choice_id;
        if (hostBytes >= offsetof(CharacterPassiveAbi, flags) + sizeof(a.flags)) {
            p.IsJewelSocket = (a.flags & PSDK_PASSIVE_JEWEL_SOCKET) != 0;
            p.IsGranted     = (a.flags & PSDK_PASSIVE_GRANTED) != 0;
        }
        return p;
    }
};

// The character's class, ascendancy, level and passives. Supported == false on a host older than this call.
// Status: n >= 0 passives (0: a character without any); -1 no character in game, or unreadable at this
// moment (also the value on an older host); -2 the host cannot read game memory now: ask again later.
struct CharacterBuild {
    bool Supported = false;
    int  Status = -1;
    int  ClassId = -1;         // Characters.dat IntegerId: 0 Marauder, 1 Witch, 2 Ranger, 3 Duelist, 4 Shadow,
                               // 5 Templar, 6 Warrior, 7 Sorceress, 8 Huntress, 9 Mercenary, 10 Monk, 11 Druid
    int  AscendancyId = 0;     // the ascendancy's number within the class (Ascendancy.dat ClassNo), 0 = none;
                               // Witch: 3 = Lich, 6 = Abyssal Lich
    int  Level = 0;
    std::vector<CharacterPassive> Passives;   // by Id
};

struct ScreenSize {
    float Width = 0;
    float Height = 0;
};

// World/engine state and the per-frame snapshot. Reached as ctx()->Game.
//
// Here and in every service: a call on the HostAbi tail goes through m_host, never m_abi (the service
// structs are frozen). The tail from get_prices_revision on is optional, so such a call reads its
// pointer only when the host's size_bytes covers it, and a Has...() / Supported says so to the plugin.
class GameService {
    const GameServiceAbi* m_abi = nullptr;
    const HostAbi*     m_host = nullptr;
public:
    void Init(const GameServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    // With entityType, Entities holds only that type (filtered before any string is copied); everything
    // else is filled either way.
    Snapshot GetSnapshot(std::optional<EntityType> entityType = std::nullopt) const {
        SnapshotAbi raw{};
        if (m_abi && m_abi->get_snapshot) m_abi->get_snapshot(&raw);
        return Snapshot::FromAbi(raw, m_host, entityType);
    }

    // Moves on every area load: re-arm per-area work with it. Cheap enough for every frame, as it skips
    // the entity list of GetSnapshot().
    uint64_t GetAreaChangeCounter() const {
        SnapshotAbi raw{};
        if (m_abi && m_abi->get_snapshot) m_abi->get_snapshot(&raw);
        return raw.area_change_counter;
    }

    // Town or hideout, to gate map overlays; false when not in game. As cheap as GetAreaChangeCounter().
    bool IsTownOrHideout() const {
        SnapshotAbi raw{};
        if (m_abi && m_abi->get_snapshot) m_abi->get_snapshot(&raw);
        return raw.vitals.is_town_or_hideout != 0;
    }

    GameState GetState() const {
        return static_cast<GameState>(
            (m_abi && m_abi->get_state) ? m_abi->get_state() : PSDK_GAME_STATE_NOT_LOADED);
    }

    bool IsAttached()    const { return m_abi && m_abi->is_attached     && m_abi->is_attached()     != 0; }
    bool IsInGame()      const { return m_abi && m_abi->is_in_game      && m_abi->is_in_game()      != 0; }
    bool IsForeground()  const { return m_abi && m_abi->is_foreground   && m_abi->is_foreground()   != 0; }
    bool IsMenuVisible() const { return m_abi && m_abi->is_menu_visible && m_abi->is_menu_visible() != 0; }
    bool IsOverlayMode() const { return m_abi && m_abi->is_overlay_mode && m_abi->is_overlay_mode() != 0; }
    DWORD GetProcessId() const { return (m_abi && m_abi->get_process_id) ? m_abi->get_process_id() : 0; }
    HWND  GetGameWindow() const {
        return (m_abi && m_abi->get_game_window) ? m_abi->get_game_window() : nullptr;
    }

    ScreenSize GetScreenSize() const {
        ScreenSize s;
        if (m_abi && m_abi->get_screen_size) m_abi->get_screen_size(&s.Width, &s.Height);
        return s;
    }

    // Character gold (the inventory gold amount). 0 when not in game.
    int GetGold() const {
        return (m_host && m_host->get_gold) ? m_host->get_gold() : 0;
    }

    // The host's Radar -> RuneShape "Show weights on map" switch; true when the host cannot tell.
    bool RuneshapeWeightsShown() const {
        return !m_host || !m_host->get_runeshape_weights_shown ||
               m_host->get_runeshape_weights_shown() != 0;
    }

    // Raw WorldArea id of the current zone ("Sanctum_1", "Sanctum_2_Foyer_1"). It carries the
    // Trial-of-the-Sekhemas floor number also when room content is hidden on the map. Empty when not in
    // game.
    std::string GetAreaId() const {
        if (!m_host || !m_host->get_area_id) return std::string();
        char buf[128];
        int n = m_host->get_area_id(buf, static_cast<int>(sizeof(buf)));
        return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : std::string();
    }

    // Genesis-tree (Hiveblood) resource counter. False (out untouched) when it is not available.
    bool GetHiveblood(int32_t& out) const {
        return m_host && m_host->get_hiveblood && m_host->get_hiveblood(&out) != 0;
    }

    // One rendered area/map modifier line. Match on statId, the Stats.dat Id ("map_item_drop_rarity_+%"),
    // which stays the same from patch to patch; it is empty on a host without enumerate_area_mods_ex.
    // statRowIndex is the runtime stat key (Stats.dat row index + 1, as in EnumerateSkillStats) and moves
    // when a patch inserts rows.
    struct AreaMod { uint32_t statRowIndex = 0; int32_t value = 0; std::string text; std::string statId; };

    // Area/map modifiers: the lines of the in-game area panel ("27% increased Rarity of Items found in
    // this Area"), in panel order. Empty outside a map.
    std::vector<AreaMod> GetAreaMods() const {
        std::vector<AreaMod> out;
        if (!m_host) return out;
        if (m_host->size_bytes >= offsetof(HostAbi, enumerate_area_mods_ex) +
                sizeof(m_host->enumerate_area_mods_ex) && m_host->enumerate_area_mods_ex) {
            m_host->enumerate_area_mods_ex(
                [](const AreaModAbi* m, void* ud) -> int32_t {
                    if (!m) return 1;
                    static_cast<std::vector<AreaMod>*>(ud)->push_back({ m->stat_row_index, m->value,
                        m->text ? std::string(m->text) : std::string(),
                        m->stat_id ? std::string(m->stat_id) : std::string() });
                    return 1;
                }, &out);
            return out;
        }
        if (!m_host->enumerate_area_mods) return out;
        m_host->enumerate_area_mods(
            [](uint32_t rid, int32_t val, const char* text, void* ud) -> int32_t {
                auto* v = static_cast<std::vector<AreaMod>*>(ud);
                v->push_back({ rid, val, text ? std::string(text) : std::string(), std::string() });
                return 1;
            }, &out);
        return out;
    }

    // Desktop 365+: stash objects, stash tabs, host automation.

    bool HasStashObjects() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, enumerate_stash_objects) +
                   sizeof(m_host->enumerate_stash_objects) && m_host->enumerate_stash_objects;
    }

    // The current area's stash objects (own and guild), rank 2 first. Needs
    // ctx()->Overlay.SetEntityScanFlags(EntityScan::StashObjects) (by this or
    // another plugin): std::nullopt while nobody requests it, before the host
    // built the list (the first host tick after the request, loading, not in
    // game) and on a host older than this call. An empty vector is a real
    // answer: no stash object in this area.
    std::optional<std::vector<StashObject>> EnumerateStashObjects() const {
        if (!HasStashObjects()) return std::nullopt;
        std::vector<StashObject> objects;
        const int32_t n = m_host->enumerate_stash_objects(
            [](const StashObjectAbi* o, void* ud) -> int32_t {
                if (o) static_cast<std::vector<StashObject>*>(ud)->push_back(StashObject::FromAbi(*o));
                return 1;
            }, &objects);
        if (n < 0) return std::nullopt;
        return objects;
    }

    bool HasStashTabs() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, enumerate_stash_tabs) +
                   sizeof(m_host->enumerate_stash_tabs) && m_host->enumerate_stash_tabs;
    }

    // The tabs of the OPEN stash panel of `domain`, in tab-list order (see
    // StashTabList). A tab whose list entry is hidden takes the rect of its
    // visible button-strip twin when there is one; click CenterX/CenterY of a tab
    // with OnScreen. Toggle.OnScreen says the host can open a collapsed list.
    StashTabList EnumerateStashTabs(StashDomain domain) const {
        StashTabList result;
        if (!HasStashTabs()) return result;
        result.Supported = true;
        StashTabAbi toggle{};
        result.Status = m_host->enumerate_stash_tabs(static_cast<int32_t>(domain),
            [](const StashTabAbi* t, void* ud) -> int32_t {
                if (t) static_cast<std::vector<StashTab>*>(ud)->push_back(StashTab::FromAbi(*t));
                return 1;
            }, &result.Tabs, &toggle);
        result.Toggle = StashTab::FromAbi(toggle);
        if (result.Status < 0) result.Tabs.clear();
        return result;
    }

    bool HasHostAutomationFlag() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_host_automation_active) +
                   sizeof(m_host->get_host_automation_active) && m_host->get_host_automation_active;
    }

    // True while host automation drives the game's input (crafting, which also
    // suppresses plugin inventory scans; memory-mode trade and Manual Buy; the
    // auto-stash trip; trade recovery; the lobby auto-login; the Currency Exchange in
    // Memory mode, only during each click or key of an order): a plugin that drives
    // input should hold still, and during a run of the exchange (Exchange.GetStatus())
    // for as long as it can: every input of yours makes the run wait ten seconds.
    // False on a host older than this call.
    bool IsHostAutomationActive() const {
        return HasHostAutomationFlag() && m_host->get_host_automation_active() != 0;
    }

    // Desktop 438+: the character's class and passives, read from the game on each call.

    bool HasCharacterBuild() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, enumerate_character_passives) +
                   sizeof(m_host->enumerate_character_passives) && m_host->enumerate_character_passives;
    }

    // The passives the character has now, whether the tree is open or not (see CharacterBuild). Ask about twice
    // a second, not every frame. Two things are not in the list: the class's start, and the expansion passives
    // the game allocates by itself.
    CharacterBuild ReadCharacterBuild() const {
        CharacterBuild result;
        if (!HasCharacterBuild()) return result;
        result.Supported = true;
        CharacterBuildAbi build{};
        build.size_bytes = static_cast<uint32_t>(sizeof(build));
        result.Status = m_host->enumerate_character_passives(&build,
            [](const CharacterPassiveAbi* p, void* ud) -> int32_t {
                if (p) static_cast<std::vector<CharacterPassive>*>(ud)->push_back(CharacterPassive::FromAbi(*p));
                return 1;
            }, &result.Passives);
        if (result.Status < 0) {
            result.Passives.clear();
            return result;
        }
        result.ClassId      = build.class_id;
        result.AscendancyId = build.ascendancy_id;
        result.Level        = build.level;
        return result;
    }
};

// Enumerate / look up entities. Watch() only marks an id until the game detaches: IsWatched() then says
// whether that entity has been seen in the area. GetWatchedComponents() answers for every entity of the
// current list, watched or not. Reached as ctx()->Entities.
class EntitiesService {
    const EntitiesServiceAbi* m_abi = nullptr;
    const HostAbi*         m_host = nullptr;
public:
    void Init(const EntitiesServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    void Enumerate(std::function<bool(const Entity&)> cb) const {
        if (!m_abi || !m_abi->enumerate) return;
        struct Ctx {
            std::function<bool(const Entity&)>* cb;
            const HostAbi*                   host;
        };
        Ctx ctx{ &cb, m_host };
        m_abi->enumerate(
            [](const EntityInfoAbi* e, const ComponentAddressesAbi* c, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                return (*p->cb)(Entity::FromAbi(*e, *c, p->host)) ? 1 : 0;
            },
            &ctx);
    }

    Entity GetPlayer() const {
        if (!m_abi || !m_abi->get_player) return {};
        EntityInfoAbi e{};
        ComponentAddressesAbi c{};
        m_abi->get_player(&e, &c);
        return Entity::FromAbi(e, c, m_host);
    }

    std::optional<Entity> FindById(uint32_t id) const {
        if (!m_abi || !m_abi->find_by_id) return std::nullopt;
        EntityInfoAbi e{};
        ComponentAddressesAbi c{};
        if (!m_abi->find_by_id(id, &e, &c)) return std::nullopt;
        return Entity::FromAbi(e, c, m_host);
    }

    void Watch(uint32_t id)   const { if (m_abi && m_abi->watch)   m_abi->watch(id); }
    void Unwatch(uint32_t id) const { if (m_abi && m_abi->unwatch) m_abi->unwatch(id); }

    bool IsWatched(uint32_t id) const {
        return m_abi && m_abi->is_watched && m_abi->is_watched(id) != 0;
    }

    std::optional<ComponentAddresses> GetWatchedComponents(uint32_t id) const {
        if (!m_abi || !m_abi->get_watched_components) return std::nullopt;
        ComponentAddressesAbi raw{};
        if (!m_abi->get_watched_components(id, &raw)) return std::nullopt;
        return ComponentAddresses::FromAbi(raw);
    }

    std::optional<Entity> GetWorldItemInner(uintptr_t containerAddr) const {
        if (!m_host || !m_host->get_world_item_inner || containerAddr == 0)
            return std::nullopt;
        EntityInfoAbi e{};
        ComponentAddressesAbi c{};
        if (!m_host->get_world_item_inner(containerAddr, &e, &c))
            return std::nullopt;
        return Entity::FromAbi(e, c, m_host);
    }
};

// Read a single component from its address, or walk the list-valued ones
// (buffs / active skills / stats / mods). Reached as ctx()->Components.
class ComponentsService {
    const ComponentsServiceAbi* m_abi = nullptr;
    const HostAbi*           m_host = nullptr;
public:
    void Init(const ComponentsServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    Life ReadLife(uintptr_t addr) const {
        LifeAbi a{};
        if (m_abi && m_abi->read_life && m_abi->read_life(addr, &a))
            return Life::FromAbi(a);
        return {};
    }
    Render ReadRender(uintptr_t addr) const {
        RenderAbi a{};
        if (m_abi && m_abi->read_render && m_abi->read_render(addr, &a))
            return Render::FromAbi(a);
        return {};
    }
    Positioned ReadPositioned(uintptr_t addr) const {
        PositionedAbi a{};
        if (m_abi && m_abi->read_positioned && m_abi->read_positioned(addr, &a))
            return Positioned::FromAbi(a);
        return {};
    }
    Targetable ReadTargetable(uintptr_t addr) const {
        TargetableAbi a{};
        if (m_abi && m_abi->read_targetable && m_abi->read_targetable(addr, &a))
            return Targetable::FromAbi(a);
        return {};
    }
    Chest ReadChest(uintptr_t addr) const {
        ChestAbi a{};
        if (m_abi && m_abi->read_chest && m_abi->read_chest(addr, &a))
            return Chest::FromAbi(a);
        return {};
    }
    Shrine ReadShrine(uintptr_t addr) const {
        ShrineAbi a{};
        if (m_abi && m_abi->read_shrine && m_abi->read_shrine(addr, &a))
            return Shrine::FromAbi(a);
        return {};
    }
    Stack ReadStack(uintptr_t addr) const {
        StackAbi a{};
        if (m_abi && m_abi->read_stack && m_abi->read_stack(addr, &a))
            return Stack::FromAbi(a);
        return {};
    }
    Charges ReadCharges(uintptr_t addr) const {
        ChargesAbi a{};
        if (m_abi && m_abi->read_charges && m_abi->read_charges(addr, &a))
            return Charges::FromAbi(a);
        return {};
    }
    Player ReadPlayer(uintptr_t addr) const {
        PlayerAbi a{};
        if (m_abi && m_abi->read_player && m_abi->read_player(addr, &a))
            return Player::FromAbi(a, m_host);
        return {};
    }
    Animated ReadAnimated(uintptr_t addr) const {
        AnimatedAbi a{};
        if (m_abi && m_abi->read_animated && m_abi->read_animated(addr, &a))
            return Animated::FromAbi(a, m_host);
        return {};
    }
    Transitionable ReadTransitionable(uintptr_t addr) const {
        TransitionableAbi a{};
        if (m_abi && m_abi->read_transitionable && m_abi->read_transitionable(addr, &a))
            return Transitionable::FromAbi(a);
        return {};
    }
    TriggerableBlockage ReadTriggerableBlockage(uintptr_t addr) const {
        TriggerableBlockageAbi a{};
        if (m_abi && m_abi->read_triggerable_blockage
            && m_abi->read_triggerable_blockage(addr, &a))
            return TriggerableBlockage::FromAbi(a);
        return {};
    }
    MinimapIcon ReadMinimapIcon(uintptr_t addr) const {
        MinimapIconAbi a{};
        if (m_abi && m_abi->read_minimap_icon && m_abi->read_minimap_icon(addr, &a))
            return MinimapIcon::FromAbi(a);
        return {};
    }
    StateMachine ReadStateMachine(uintptr_t addr) const {
        StateMachineAbi a{};
        if (m_abi && m_abi->read_state_machine && m_abi->read_state_machine(addr, &a))
            return StateMachine::FromAbi(a);
        return {};
    }
    Base ReadBase(uintptr_t addr) const {
        BaseAbi a{};
        if (m_abi && m_abi->read_base && m_abi->read_base(addr, &a))
            return Base::FromAbi(a, m_host);
        return {};
    }
    Mods ReadMods(uintptr_t addr) const {
        ModsAbi a{};
        if (m_abi && m_abi->read_mods && m_abi->read_mods(addr, &a))
            return Mods::FromAbi(a);
        return {};
    }
    Stats ReadStats(uintptr_t addr) const {
        StatsAbi a{};
        if (m_abi && m_abi->read_stats && m_abi->read_stats(addr, &a))
            return Stats::FromAbi(a);
        return {};
    }
    Buffs ReadBuffs(uintptr_t addr) const {
        BuffsAbi a{};
        if (m_abi && m_abi->read_buffs && m_abi->read_buffs(addr, &a))
            return Buffs::FromAbi(a);
        return {};
    }
    Actor ReadActor(uintptr_t addr) const {
        ActorAbi a{};
        if (m_abi && m_abi->read_actor && m_abi->read_actor(addr, &a))
            return Actor::FromAbi(a, m_host);
        return {};
    }

    // Movement route as grid waypoints. Pass the ENTITY address (Entity::Address), not a component
    // address; empty when the unit is not moving or not in the current entity list.
    std::vector<PathNode> ReadPathfinding(uintptr_t entityAddr) const {
        std::vector<PathNode> out;
        if (!m_host || !m_host->read_pathfinding || entityAddr == 0) return out;
        PathfindingAbi a{};
        if (!m_host->read_pathfinding(entityAddr, &a) || a.valid == 0) return out;
        int count = a.node_count;
        if (count < 0) count = 0;
        if (count > 64) count = 64;
        out.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
            out.push_back(PathNode{ a.nodes[i].x, a.nodes[i].y });
        return out;
    }

    // Current action (flags + target cell). Pass the Actor component address
    // (Entity::Components.Actor).
    ActorAction ReadActorAction(uintptr_t actorAddr) const {
        if (m_host && m_host->read_actor_action && actorAddr != 0) {
            ActorActionAbi a{};
            if (m_host->read_actor_action(actorAddr, &a))
                return ActorAction::FromAbi(a);
        }
        return {};
    }
    Npc ReadNpc(uintptr_t addr) const {
        NpcAbi a{};
        if (m_abi && m_abi->read_npc && m_abi->read_npc(addr, &a))
            return Npc::FromAbi(a);
        return {};
    }
    DiesAfterTime ReadDiesAfterTime(uintptr_t addr) const {
        DiesAfterTimeAbi a{};
        if (m_abi && m_abi->read_dies_after_time && m_abi->read_dies_after_time(addr, &a))
            return DiesAfterTime::FromAbi(a);
        return {};
    }

    std::vector<Buff> EnumerateBuffs(uintptr_t buffsAddr) const {
        std::vector<Buff> out;
        if (!m_abi || !m_abi->enumerate_buffs) return out;
        struct Ctx { std::vector<Buff>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_buffs(buffsAddr,
            [](const BuffAbi* b, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(Buff::FromAbi(*b, p->host));
                return 1;
            },
            &c);
        return out;
    }

    // EnumerateBuffs with effects of the same name merged into ONE Buff whose Charges is the count of
    // the in-game icon. Chayula breach charges, for example, are N instances of Charges 1: EnumerateBuffs
    // returns N rows, this one row of N. A buff with one instance reads the same either way.
    std::vector<Buff> EnumerateAggregatedBuffs(uintptr_t buffsAddr) const {
        std::vector<Buff> out;
        if (!m_host || !m_host->enumerate_buffs_aggregated) return out;
        struct Ctx { std::vector<Buff>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_host->enumerate_buffs_aggregated(buffsAddr,
            [](const BuffAbi* b, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(Buff::FromAbi(*b, p->host));
                return 1;
            },
            &c);
        return out;
    }

    std::vector<ActiveSkill> EnumerateActiveSkills(uintptr_t actorAddr) const {
        std::vector<ActiveSkill> out;
        if (!m_abi || !m_abi->enumerate_active_skills) return out;
        struct Ctx { std::vector<ActiveSkill>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_active_skills(actorAddr,
            [](const ActiveSkillAbi* s, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(ActiveSkill::FromAbi(*s, p->host));
                return 1;
            },
            &c);
        return out;
    }

    // One evaluated skill stat (EnumerateSkillStats). StatId is the game's runtime stat key, the
    // Stats.dat ROW INDEX + 1, ascending within a set; it moves with the game's Stats table, so match it
    // by Stats.dat Id. Values are raw int32, many x100 fixed-point. Useful ids on PoE2 1.0: 690 =
    // attacks/s*100, 691 = DPS*100, 694 = casts/s*100, 1964/1965 = average damage per hit/use*100, 693 =
    // base cast time ms, 2062 = "shows average damage instead of DPS" flag.
    struct SkillStatEntry {
        int SetIndex = 0;   // groups pairs into the skill's stat sets (emission order)
        int StatId   = 0;
        int Value    = 0;
    };

    // The evaluated stat sets of ONE active skill of any actor, minions included. Pass
    // ActiveSkill::SkillDetailsAddr of an EnumerateActiveSkills result of the SAME frame (it goes stale
    // across frames and areas; a stale one returns empty). The game computes the DPS family only where it
    // shows it (the skill selected on the character sheet, minion combat stats): absence means "not
    // evaluated", not zero.
    std::vector<SkillStatEntry> EnumerateSkillStats(uintptr_t skillDetailsAddr) const {
        std::vector<SkillStatEntry> out;
        if (!m_host || !m_host->enumerate_skill_stats) return out;
        m_host->enumerate_skill_stats(skillDetailsAddr,
            [](int32_t set, int32_t id, int32_t value, void* ud) -> int32_t {
                static_cast<std::vector<SkillStatEntry>*>(ud)->push_back({ set, id, value });
                return 1;
            },
            &out);
        return out;
    }

    struct StatEntry {
        int        Key = 0;
        int        Value = 0;
        StatSource Source = StatSource::Items;
    };
    std::vector<StatEntry> EnumerateStats(uintptr_t statsAddr) const {
        std::vector<StatEntry> out;
        if (!m_abi || !m_abi->enumerate_stats) return out;
        struct Ctx { std::vector<StatEntry>* out; };
        Ctx c{ &out };
        m_abi->enumerate_stats(statsAddr,
            [](int32_t key, int32_t value, PsdkStatSource src, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                StatEntry e;
                e.Key    = key;
                e.Value  = value;
                e.Source = static_cast<StatSource>(src);
                p->out->push_back(e);
                return 1;
            },
            &c);
        return out;
    }

    std::vector<Mod> EnumerateItemMods(uintptr_t modsAddr) const {
        std::vector<Mod> out;
        if (!m_abi || !m_abi->enumerate_item_mods) return out;
        struct Ctx { std::vector<Mod>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_item_mods(modsAddr,
            [](const ModAbi* m, PsdkModKind kind, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(Mod::FromAbi(*m, static_cast<ModKind>(kind), p->host));
                return 1;
            },
            &c);
        return out;
    }

    // A monster's mods from its ObjectMagicProperties component (Entity::Components.OMP), readable the
    // moment it spawns, before any buff they cause. Empty without that component or without mods.
    std::vector<MonsterMod> EnumerateMonsterMods(uintptr_t ompAddr) const {
        std::vector<MonsterMod> out;
        if (!m_host || !m_host->enumerate_monster_mods || ompAddr == 0) return out;
        struct Ctx { std::vector<MonsterMod>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_host->enumerate_monster_mods(ompAddr,
            [](const MonsterModAbi* m, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(MonsterMod::FromAbi(*m, p->host));
                return 1;
            },
            &c);
        return out;
    }

    float GetHealthPercent(uintptr_t lifeAddr) const {
        Life l = ReadLife(lifeAddr);
        return (l.Valid && l.Health.Total > 0)
            ? 100.f * (float)l.Health.Current / (float)l.Health.Total : 0.f;
    }
    float GetEsPercent(uintptr_t lifeAddr) const {
        Life l = ReadLife(lifeAddr);
        return (l.Valid && l.EnergyShield.Total > 0)
            ? 100.f * (float)l.EnergyShield.Current / (float)l.EnergyShield.Total : 0.f;
    }
    float GetManaPercent(uintptr_t lifeAddr) const {
        Life l = ReadLife(lifeAddr);
        return (l.Valid && l.Mana.Total > 0)
            ? 100.f * (float)l.Mana.Current / (float)l.Mana.Total : 0.f;
    }
    bool IsAlive(uintptr_t lifeAddr) const {
        Life l = ReadLife(lifeAddr);
        return l.Valid && l.Health.Current > 0;
    }
    bool GetWorldPosition(uintptr_t renderAddr, float& x, float& y, float& z) const {
        Render r = ReadRender(renderAddr);
        if (!r.Valid) return false;
        x = r.WorldX;
        y = r.WorldY;
        z = r.WorldZ;
        return true;
    }
    int GetItemRarity(uintptr_t modsAddr) const {
        Mods m = ReadMods(modsAddr);
        return m.Valid ? m.Rarity : 0;
    }
    bool IsItemIdentified(uintptr_t modsAddr) const {
        Mods m = ReadMods(modsAddr);
        return m.Valid && m.IsIdentified;
    }
    int GetStackCount(uintptr_t stackAddr) const {
        Stack s = ReadStack(stackAddr);
        return s.Valid ? s.CurrentSize : 0;
    }
    std::string GetPlayerName(uintptr_t playerAddr) const {
        return ReadPlayer(playerAddr).Name;
    }
    bool IsChestOpened(uintptr_t chestAddr) const {
        Chest c = ReadChest(chestAddr);
        return c.Valid && c.IsOpened;
    }

    // Pass the ENTITY address (Entity::Address) of a VisibleServerGroundEffect, NOT a component address:
    // the component is not in ComponentAddresses. Invalid when the entity has none. TypeId is e.g.
    // "ShockedGround" / "IgnitedGround" / "CausticCloud" / "ChilledGround".
    GroundEffect ReadGroundEffect(uintptr_t entityAddr) const {
        if (m_host && m_host->read_ground_effect && entityAddr != 0) {
            GroundEffectAbi a{};
            if (m_host->read_ground_effect(entityAddr, &a))
                return GroundEffect::FromAbi(a, m_host);
        }
        return {};
    }
};

// Base defensive values of an item, not the computed tooltip total.
struct ItemBaseStats {
    bool Valid = false;
    int Armour = 0, Evasion = 0, EnergyShield = 0, Ward = 0;
};

// One item's shop listing (InventoryService::ReadItemListing): its note, the price in it and its
// lock state. Supported == false on a host older than this call. Status: 1 read; -1 unreadable
// (no item at the address, a value the host does not trust, a note that kept growing while it
// was asked for again; also the value on an older host);
// -2 the host cannot read game memory now: ask again later. The other fields are filled only
// with Status 1.
struct ItemListing {
    bool        Supported = false;
    int         Status = -1;
    bool        HasNote = false;        // the item carries a note
    bool        HasPrice = false;       // the note holds a price: Amount and Currency are set
    bool        Locked = false;         // the game shows the padlock; the game decides whether
                                        // repricing or removing is allowed
    bool        EditGrace = false;      // the short grace after a price change, before the lock
    bool        Secured = false;        // the game marks the listing as secured by a buyer (the
                                        // item tooltip's line)
    bool        CannotRemove = false;   // the game marks the listing as one the seller cannot take
                                        // out now
    int64_t     LockUntilUnix = 0;      // when the lock ends, unix seconds; 0 = none. An estimate:
                                        // the server lifts the lock, sometimes earlier; Locked with
                                        // an end in the past means that update has not arrived yet
    double      Amount = 0.0;           // the price (> 0, not always whole), with HasPrice
    int         PriceKind = PSDK_LISTING_PRICE_NONE;   // the note's leading word (PSDK_LISTING_PRICE_*)
    std::string Currency;               // the currency code as the note wrote it, e.g. "divine"
    std::string Note;                   // the whole note, UTF-8
};

// One skill an item grants (InventoryService::ReadItemGrantedSkills).
struct GrantedSkill {
    uintptr_t   GemEntity = 0;   // the gem's entity; changes whenever the game re-sends the item
    int         Index = 0;       // position in the item's list (0-based)
    int         Level = -1;      // the gem's level (1-40); -1 when unreadable
    std::string Path;            // the gem's metadata path; compare case-insensitively
    std::string Name;            // the gem's name in the game's language (usually the skill's), UTF-8

    static GrantedSkill FromAbi(const GrantedSkillAbi& a) {
        GrantedSkill s;
        s.GemEntity = a.gem_entity;
        s.Index     = a.index;
        s.Level     = a.level;
        s.Path      = a.path ? a.path : "";
        s.Name      = a.name ? a.name : "";
        return s;
    }
};

// The skills an item grants. Supported == false on a host older than this call. Status: n >= 0
// skills (Skills holds them, in the item's order; 0 = the item grants none); -1 unreadable (also
// the value on an older host); -2 the host cannot read game memory now: ask again later.
struct GrantedSkillList {
    bool Supported = false;
    int  Status = -1;
    std::vector<GrantedSkill> Skills;
};

// One offer of the Well of Souls window (InventoryService::ReadUnveilOptions). Key an offer by
// Index (and Hash32), never by an address.
struct UnveilOption {
    int         Index = -1;          // the game's option number, 0-based, in display order
    bool        Selected = false;    // the offer the player clicked (Confirm not pressed yet)
    int         GenerationType = 0;  // 1 prefix, 2 suffix or 3 (Mods.dat GenerationType 3); a mod
                                     // of any other type makes the whole call -1
    int         Level = 0;           // Mods.dat Level of the row
    uint32_t    Hash32 = 0;          // Mods.dat HASH32
    int         Tier = 0;            // 1 = best for the slot item's class (the number the game's
                                     // advanced tooltip shows); 0 = no tier known
    int         TierCount = 0;       // tiers of this mod for that class; 0 when Tier is 0
    std::vector<int32_t> Values;     // the rolled raw stat values in the mod's stat order (as
                                     // ReadItemMods gives an item's mods)
    uintptr_t   ItemEntity = 0;      // the item in the slot (the inventory named "Unveiling1");
                                     // 0 when unreadable
    std::string Id;                  // Mods.dat Id
    std::string AffixName;           // the affix name in the game's language, UTF-8

    // Reads a field only when the host's struct holds it whole (its size_bytes): the fields past
    // an older host's struct keep their defaults.
    static UnveilOption FromAbi(const UnveilOptionAbi& a) {
        UnveilOption o;
        const size_t hostBytes = a.size_bytes;
        if (hostBytes >= offsetof(UnveilOptionAbi, index) + sizeof(a.index)) o.Index = a.index;
        if (hostBytes >= offsetof(UnveilOptionAbi, selected) + sizeof(a.selected)) o.Selected = a.selected != 0;
        if (hostBytes >= offsetof(UnveilOptionAbi, generation_type) + sizeof(a.generation_type))
            o.GenerationType = a.generation_type;
        if (hostBytes >= offsetof(UnveilOptionAbi, level) + sizeof(a.level)) o.Level = a.level;
        if (hostBytes >= offsetof(UnveilOptionAbi, hash32) + sizeof(a.hash32)) o.Hash32 = a.hash32;
        if (hostBytes >= offsetof(UnveilOptionAbi, tier) + sizeof(a.tier)) o.Tier = a.tier;
        if (hostBytes >= offsetof(UnveilOptionAbi, tier_count) + sizeof(a.tier_count)) o.TierCount = a.tier_count;
        if (hostBytes >= offsetof(UnveilOptionAbi, value_count) + sizeof(a.value_count) &&
            hostBytes >= offsetof(UnveilOptionAbi, values) + sizeof(a.values)) {
            constexpr int32_t kMaxValues = static_cast<int32_t>(sizeof(UnveilOptionAbi::values) / sizeof(int32_t));
            const int32_t n = a.value_count < 0 ? 0 : (a.value_count > kMaxValues ? kMaxValues : a.value_count);
            o.Values.assign(a.values, a.values + n);
        }
        if (hostBytes >= offsetof(UnveilOptionAbi, item_entity) + sizeof(a.item_entity)) o.ItemEntity = a.item_entity;
        if (hostBytes >= offsetof(UnveilOptionAbi, id) + sizeof(a.id) && a.id) o.Id = a.id;
        if (hostBytes >= offsetof(UnveilOptionAbi, affix_name) + sizeof(a.affix_name) && a.affix_name)
            o.AffixName = a.affix_name;
        return o;
    }
};

// The offers the Well of Souls window shows. Supported == false on a host older than this call.
// Status: n >= 0 offers (Options holds them, in the game's option order; 0 = none on screen: the
// window closed, or not revealed yet); -1 unreadable (also the value on an older host); -2 the
// host cannot read game memory now: ask again later.
struct UnveilOptionList {
    bool Supported = false;
    int  Status = -1;
    std::vector<UnveilOption> Options;
};

// What stands in one socket of an item (InventoryService::ReadItemDetails): a rune, a soul core or a jewel; in a skill
// gem's socket a support gem or another skill gem.
struct SocketedItem {
    int         Socket = 0;   // 0-based; empty sockets are left out
    uintptr_t   Entity = 0;   // its own entity: ReadItemDetails and ReadItemMods take it
    std::string Path;         // its metadata path; compare case-insensitively
    std::string Name;         // its base type in the game's language, UTF-8

    static SocketedItem FromAbi(const SocketedItemAbi& a) {
        SocketedItem s;
        s.Socket = a.socket;
        s.Entity = a.entity;
        s.Path   = a.path ? a.path : "";
        s.Name   = a.name ? a.name : "";
        return s;
    }
};

// An item's quality, sockets and gem level. Supported == false on a host older than this call. Status: 1 read whole;
// -1 unreadable (no item at the address, or the game is updating it; also the value on an older host); -2 the host
// cannot read game memory now: ask again later. The other fields are filled only with Status 1.
struct ItemDetails {
    bool Supported = false;
    int  Status = -1;
    bool HasQuality = false;   // the item states a quality of its own (0 % included). Amulets, rings and belts do not:
                               // theirs is not known, which is not 0 %
    int  Quality = -1;         // percent; -1 without HasQuality
    bool HasSockets = false;   // the item can have sockets (SocketCount may be 0)
    int  SocketCount = 0;      // empty sockets included
    int  GemLevel = 0;         // a gem's own level (1-40), without what gear and passives add; 0 = no gem; -1 = a gem
                               // whose level is not known
    std::vector<SocketedItem> Socketed;   // the filled sockets, in socket order
};

// A gem and what stands in its sockets.
struct GemInfo {
    uintptr_t   Entity = 0;        // changes whenever the game re-sends the gem
    std::string Path;              // metadata path; compare case-insensitively
    std::string Name;              // in the game's language, UTF-8
    int         Level = -1;        // the gem's own level (1-40), without what gear and passives add; -1 = not known
    int         Quality = -1;      // percent; -1 = not known
    int         SocketCount = 0;   // empty sockets included
    int         Socket = -1;       // the socket it stands in; -1 for a gem that is not in another one
    std::vector<GemInfo> Sockets;  // its supports; or a skill gem, with supports of its own
};

// One of the character's skill gems (InventoryService::ReadSkillGems).
struct SkillGem : GemInfo {
    bool Ascendancy = false;   // a skill of the ascendancy, not a gem the player put in
    int  Slot = 0;             // its place among those, 0-based
};

// Supported == false on a host older than this call. Status: n >= 0 gems (Gems holds them, the ascendancy's last);
// -1 unreadable now, or no character in the game (also the value on an older host); -2 the host cannot read game memory
// now. Never a part of the gems: with a negative Status the list is empty, ask again later.
struct SkillGemList {
    bool Supported = false;
    int  Status = -1;
    std::vector<SkillGem> Gems;
};

// Inventories, their items, and item-detail lookups. Reached as ctx()->Inventory.
class InventoryService {
    const InventoryServiceAbi* m_abi = nullptr;
    const HostAbi*          m_host = nullptr;
public:
    void Init(const InventoryServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    void Scan(int inventoryId) const {
        if (m_abi && m_abi->scan) m_abi->scan(inventoryId);
    }

    // THE way to refresh the merchant-shop tabs: call it every 250-1000 ms while you read them.
    // Scan(PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST) tells the host a plugin wants the merchant tabs,
    // then Scan(-1) reads every loaded tab. A Scan(id) of one merchant id reads only that tab, and
    // the other tabs drop out within 5 s; on hosts before desktop 426 two scans in the same frame
    // replace each other (those keep one pending scan request).
    void ScanMerchantTabs() const {
        Scan(PSDK_INVENTORY_ID_MERCHANT_TAB_FIRST);
        Scan(-1);
    }

    // Asks for the items of everything the character wears (kEquipmentInventoryIds): each id, then a full scan, which
    // reads them all in one pass. A frame or two later take each one with ReadSnapshot. Every call costs the host a
    // walk of the game's UI: once a second at most, and better only when something changed. A host before desktop 426
    // keeps one pending request and reads no gear for this call: there Scan one id and read it before the next.
    void ScanEquipment() const {
        for (const int id : kEquipmentInventoryIds) Scan(id);
        Scan(-1);
    }

    InventorySnapshot ReadSnapshot(int inventoryId) const {
        InventorySnapshot result;
        if (!m_host || m_host->size_bytes < offsetof(HostAbi, read_inventory_snapshot) +
                sizeof(m_host->read_inventory_snapshot) || !m_host->read_inventory_snapshot)
            return result;
        result.Supported = true;
        InventoryAbi raw{};
        uint64_t stamp = 0;
        uint64_t area = 0;
        struct Ctx { std::vector<InventoryItem> items; const HostAbi* host; } callback{{}, m_host};
        const int32_t ready = m_host->read_inventory_snapshot(inventoryId, &raw, &stamp, &area,
            [](const InventoryItemAbi* item, void* userdata) -> int32_t {
                auto* state = static_cast<Ctx*>(userdata);
                if (!item) return 0;
                // Copy the strings now: they are valid during this callback only.
                state->items.push_back(InventoryItem::FromAbi(*item, state->host));
                return 1;
            }, &callback);
        if (ready == 1 && stamp != 0 && raw.inventory_id == inventoryId) {
            result.Ready = true;
            result.ScanStamp = stamp;
            result.AreaChangeCounter = area;
            result.Value = Inventory::FromAbi(raw);
            result.Value.Items = std::move(callback.items);
        }
        return result;
    }

    Inventory Get(int inventoryId) const {
        InventoryAbi raw{};
        if (m_abi && m_abi->get && m_abi->get(inventoryId, &raw)) {
            Inventory inv = Inventory::FromAbi(raw);
            inv.Items = GetItems(inventoryId);
            return inv;
        }
        return {};
    }

    std::vector<InventoryItem> GetItems(int inventoryId) const {
        std::vector<InventoryItem> out;
        if (!m_abi || !m_abi->enumerate_items) return out;
        struct Ctx { std::vector<InventoryItem>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_items(inventoryId,
            [](const InventoryItemAbi* it, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(InventoryItem::FromAbi(*it, p->host));
                return 1;
            },
            &c);
        return out;
    }

    std::vector<Inventory> GetAll() const {
        std::vector<Inventory> out;
        if (!m_abi || !m_abi->enumerate) return out;
        struct Ctx { std::vector<Inventory>* out; const InventoryService* self; };
        Ctx c{ &out, this };
        m_abi->enumerate(
            [](const InventoryAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                Inventory inv = Inventory::FromAbi(*a);
                inv.Items = p->self->GetItems(a->inventory_id);
                p->out->push_back(std::move(inv));
                return 1;
            },
            &c);
        return out;
    }

    // The pointer is valid until this thread's next GetName call: use it at once or copy it into a
    // std::string.
    const char* GetName(int inventoryId) const {
        return (m_abi && m_abi->get_name) ? m_abi->get_name(inventoryId) : "";
    }

    int ReadItemRarity(uintptr_t entityAddr) const {
        return (m_abi && m_abi->read_item_rarity) ? m_abi->read_item_rarity(entityAddr) : 0;
    }
    int ReadItemStackCount(uintptr_t entityAddr) const {
        return (m_abi && m_abi->read_item_stack_count)
            ? m_abi->read_item_stack_count(entityAddr) : 0;
    }

    // Localized base type / unique name as UTF-8 (host 347+), like InventoryItem.
    std::string ReadItemBaseTypeName(uintptr_t entityAddr) const {
        if (!m_abi || !m_abi->read_item_base_type_name) return {};
        return detail::ReadHostText<char>([&](char* buf, size_t size) {
            return m_abi->read_item_base_type_name(entityAddr, buf, size);
        });
    }

    std::string ReadItemUniqueName(uintptr_t entityAddr) const {
        if (!m_abi || !m_abi->read_item_unique_name) return {};
        return detail::ReadHostText<char>([&](char* buf, size_t size) {
            return m_abi->read_item_unique_name(entityAddr, buf, size);
        });
    }

    std::string ReadItemPath(uintptr_t entityAddr) const {
        if (!m_abi || !m_abi->read_item_path) return {};
        return detail::ReadHostText<char>([&](char* buf, size_t size) {
            return m_abi->read_item_path(entityAddr, buf, size);
        });
    }

    // Whether ReadItemMods fills Mod::Values and Mod::StatKeys (desktop 438+).
    bool HasAllModValues() const {
        return m_host &&
               m_host->size_bytes >= offsetof(HostAbi, enumerate_item_mods_ex) +
                   sizeof(m_host->enumerate_item_mods_ex) &&
               m_host->enumerate_item_mods_ex;
    }

    ItemMods ReadItemMods(uintptr_t entityAddr) const {
        ItemMods im{};
        if (!m_abi || !m_abi->read_item_mods_summary) return im;
        ItemModsSummaryAbi s{};
        if (!m_abi->read_item_mods_summary(entityAddr, &s)) return im;
        im.Rarity          = s.rarity;
        im.ItemLevel       = s.item_level;
        im.RequiredLevel   = s.required_level;
        im.CraftedModCount = s.crafted_mod_count;
        im.IsIdentified    = s.is_identified  != 0;
        im.IsCorrupted     = s.is_corrupted   != 0;
        im.IsSplit         = s.is_split       != 0;
        im.IsMirrored      = s.is_mirrored    != 0;
        im.IsRelic         = s.is_relic       != 0;
        im.IsSynthesised   = s.is_synthesised != 0;
        im.Valid           = s.valid != 0;

        if (HasAllModValues()) {
            m_host->enumerate_item_mods_ex(entityAddr,
                [](const ItemModExAbi* mod, void* ud) -> int32_t {
                    // Every host with this call fills the struct at least up to stat_keys. Copy the strings now: they
                    // are valid during this callback only.
                    constexpr size_t kFilled = offsetof(ItemModExAbi, stat_keys) + sizeof(ItemModExAbi::stat_keys);
                    if (mod && mod->size_bytes >= kFilled) static_cast<ItemMods*>(ud)->Add(Mod::FromAbi(*mod));
                    return 1;
                }, &im);
        } else if (m_abi->enumerate_item_mods_by_entity) {
            struct Ctx { ItemMods* out; const HostAbi* host; };
            Ctx c{ &im, m_host };
            m_abi->enumerate_item_mods_by_entity(entityAddr,
                [](const ModAbi* mod, PsdkModKind kind, void* ud) -> int32_t {
                    auto* p = static_cast<Ctx*>(ud);
                    p->out->Add(Mod::FromAbi(*mod, static_cast<ModKind>(kind), p->host));
                    return 1;
                },
                &c);
        }
        return im;
    }

    // In-game-style English text for a stat key + value(s) (the host's .csd stat descriptions). Empty
    // when there is none, also while the host is still loading them.
    std::string FormatStat(const std::string& statKey, float v0, float v1 = 0.0f) const {
        if (!m_host || !m_host->format_stat_description) return {};
        char buf[2048];   // as FormatStatLocalized: the host cuts a longer text
        int32_t n = m_host->format_stat_description(statKey.c_str(), v0, v1, buf,
                                                    static_cast<int32_t>(sizeof(buf)));
        return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : std::string();
    }

    // FormatStat in a named GAME language, UTF-8: the words the game client shows in that language.
    // `language`: "English", "French", "German", "Portuguese", "Russian", "Thai", "Traditional Chinese",
    // "Simplified Chinese", "Spanish", "Korean", "Japanese" (any case) or a short code ("ko", "ru",
    // "zh-CN", "zh-TW", "pt-BR", ...); nullptr / "" is English. Empty with *pending = true while the host
    // is still loading the text (parsed in the background on first use): ask again on a later frame and
    // do not cache that result. Empty with *pending = false: no text (an unknown language or stat, a
    // failed .csd load, a host older than desktop 347 for anything but English). A stat without a
    // translation keeps its English text.
    std::string FormatStatLocalized(const std::string& statKey, float v0, float v1,
                                    const char* language, bool* pending = nullptr) const {
        if (pending) *pending = false;
        if (!m_host || m_host->size_bytes < offsetof(HostAbi, format_stat_description_lang) +
                sizeof(m_host->format_stat_description_lang) ||
                !m_host->format_stat_description_lang) {
            // Older host: the English spellings the new host accepts still get FormatStat.
            auto isEnglish = [](const char* l) {
                if (!l || !*l) return true;
                std::string k;
                for (; *l; ++l) {
                    char c = *l;
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
                    k.push_back(c == '_' ? '-' : c);
                }
                const size_t b = k.find_first_not_of(" \t\r\n");
                if (b == std::string::npos) return false;
                k = k.substr(b, k.find_last_not_of(" \t\r\n") - b + 1);
                return k == "english" || k == "en" || k == "en-us" || k == "en-gb";
            };
            return isEnglish(language) ? FormatStat(statKey, v0, v1) : std::string();
        }
        char buf[2048];
        int32_t n = m_host->format_stat_description_lang(statKey.c_str(), v0, v1, language, buf,
                                                         static_cast<int32_t>(sizeof(buf)));
        if (n < 0 && pending) *pending = true;
        return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : std::string();
    }

    ItemBaseStats ReadItemBaseStats(uintptr_t entityAddr) const {
        ItemBaseStats r;
        if (!m_host || !m_host->read_item_base_stats) return r;
        int32_t v[4] = { 0, 0, 0, 0 };
        if (m_host->read_item_base_stats(entityAddr, v)) {
            r.Valid = true;
            r.Armour = v[0]; r.Evasion = v[1]; r.EnergyShield = v[2]; r.Ward = v[3];
        }
        return r;
    }

    // Aggregated stats (StatsFromMods) as {statId, value} pairs: a waystone's item rarity, pack size, etc.
    std::vector<std::pair<int, int>> ReadItemAggregatedStats(uintptr_t entityAddr) const {
        std::vector<std::pair<int, int>> out;
        if (!m_host || !m_host->read_item_aggregated_stats) return out;
        // Room for far more than an item holds (some dozens), so one call reads any item whole. The
        // answer is the list's own count: a larger one is no item's list but what an older host makes
        // of an address that is no item any more (up to millions of pairs). Never follow it.
        constexpr int32_t kMaxPairs = 1024;
        int32_t pairs[2 * kMaxPairs];   // not zeroed: only what the host wrote is read
        const int32_t count = m_host->read_item_aggregated_stats(entityAddr, pairs, kMaxPairs);
        if (count <= 0 || count > kMaxPairs) return out;
        out.reserve(static_cast<size_t>(count));
        for (int32_t i = 0; i < count; ++i)
            out.emplace_back(pairs[2 * i], pairs[2 * i + 1]);
        return out;
    }

    // Desktop 395+: an item's shop listing and the skills it grants, read from the game on each call.
    // `item` is an item's Address from a scan of the last second: the game replaces a listed item's
    // entity whenever its listing changes, so never keep an Address and key a listing by inventory id +
    // SlotX/SlotY + Path.

    bool HasItemListing() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, read_item_listing) + sizeof(m_host->read_item_listing) &&
               m_host->read_item_listing;
    }

    // The item's listing (see ItemListing): its note, the price in it and its lock state.
    ItemListing ReadItemListing(uintptr_t item) const {
        ItemListing result;
        if (!HasItemListing()) return result;
        result.Supported = true;
        ItemListingAbi abi{};
        abi.size_bytes = static_cast<uint32_t>(sizeof(ItemListingAbi));
        char buf[1024];
        buf[0] = '\0';
        result.Status = m_host->read_item_listing(item, &abi, buf, static_cast<int32_t>(sizeof(buf)));
        if (result.Status != 1) return result;
        std::string note;
        if (abi.note_bytes >= static_cast<int32_t>(sizeof(buf))) {
            // The note did not fit: ask again, each time with its latest reported size (the
            // listing may change in between), at most kNoteAsks times, and take every field from
            // the last answer. A note that still does not fit is never handed on cut: -1.
            constexpr int kNoteAsks = 3;
            std::vector<char> big;
            for (int ask = 0; ask < kNoteAsks; ++ask) {
                big.assign(static_cast<size_t>(abi.note_bytes) + 1, '\0');
                abi = ItemListingAbi{};
                abi.size_bytes = static_cast<uint32_t>(sizeof(ItemListingAbi));
                result.Status = m_host->read_item_listing(item, &abi, big.data(), static_cast<int32_t>(big.size()));
                if (result.Status != 1) return result;
                if (abi.note_bytes < static_cast<int32_t>(big.size())) break;
            }
            if (abi.note_bytes >= static_cast<int32_t>(big.size())) {
                result.Status = -1;   // still growing after the last ask
                return result;
            }
            note = TextBeforeNul(big.data(), big.size());
        } else {
            note = TextBeforeNul(buf, sizeof(buf));
        }
        abi.currency[sizeof(abi.currency) - 1] = '\0';
        result.HasNote       = (abi.flags & PSDK_LISTING_HAS_NOTE) != 0;
        result.HasPrice      = (abi.flags & PSDK_LISTING_HAS_PRICE) != 0;
        result.Locked        = (abi.flags & PSDK_LISTING_LOCKED) != 0;
        result.EditGrace     = (abi.flags & PSDK_LISTING_EDIT_GRACE) != 0;
        result.Secured       = (abi.flags & PSDK_LISTING_SECURED) != 0;
        result.CannotRemove  = (abi.flags & PSDK_LISTING_CANNOT_REMOVE) != 0;
        result.LockUntilUnix = abi.lock_until_unix;
        result.Amount        = abi.amount;
        result.PriceKind     = abi.price_kind;
        result.Currency      = abi.currency;
        result.Note          = std::move(note);
        return result;
    }

    bool HasGrantedSkills() const {
        return m_host &&
               m_host->size_bytes >= offsetof(HostAbi, enumerate_item_granted_skills) +
                   sizeof(m_host->enumerate_item_granted_skills) &&
               m_host->enumerate_item_granted_skills;
    }

    // The skills the item grants (see GrantedSkillList): the skill an amulet rolled, the one a
    // staff or a sceptre grants, with each gem's level and name.
    GrantedSkillList ReadItemGrantedSkills(uintptr_t item) const {
        GrantedSkillList result;
        if (!HasGrantedSkills()) return result;
        result.Supported = true;
        result.Status = m_host->enumerate_item_granted_skills(item,
            [](const GrantedSkillAbi* s, void* ud) -> int32_t {
                // Copy the strings now: they are valid during this callback only.
                if (s) static_cast<std::vector<GrantedSkill>*>(ud)->push_back(GrantedSkill::FromAbi(*s));
                return 1;
            }, &result.Skills);
        if (result.Status < 0) result.Skills.clear();
        return result;
    }

    // Desktop 396+: the offers of the Well of Souls window, read from the game on each call. They are
    // there only while the window shows them (after Reveal; during the reveal animation they appear one
    // by one): poll a few times a second at most while the window is open. The slot item: any offer's
    // ItemEntity, or the inventory named "Unveiling1".

    bool HasUnveilOptions() const {
        return m_host &&
               m_host->size_bytes >= offsetof(HostAbi, enumerate_unveil_options) +
                   sizeof(m_host->enumerate_unveil_options) &&
               m_host->enumerate_unveil_options;
    }

    // The offers on screen (see UnveilOptionList), each with its Mods.dat row, rolled values and
    // its tier for the slot item's class.
    UnveilOptionList ReadUnveilOptions() const {
        UnveilOptionList result;
        if (!HasUnveilOptions()) return result;
        result.Supported = true;
        result.Status = m_host->enumerate_unveil_options(
            [](const UnveilOptionAbi* o, void* ud) -> int32_t {
                // Copy the strings now: they are valid during this callback only.
                if (o) static_cast<std::vector<UnveilOption>*>(ud)->push_back(UnveilOption::FromAbi(*o));
                return 1;
            }, &result.Options);
        if (result.Status < 0) result.Options.clear();
        return result;
    }

    // Desktop 438+: quality, sockets and skill gems, read from the game on each call.

    bool HasItemDetails() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, read_item_details) + sizeof(m_host->read_item_details) &&
               m_host->read_item_details;
    }

    // The item's quality, its sockets with what stands in them, and a gem's level (see ItemDetails). `item` as in
    // ReadItemListing: an Address read in the last second.
    ItemDetails ReadItemDetails(uintptr_t item) const {
        ItemDetails result;
        if (!HasItemDetails()) return result;
        result.Supported = true;
        ItemDetailsAbi abi{};
        abi.size_bytes = static_cast<uint32_t>(sizeof(ItemDetailsAbi));
        std::vector<SocketedItem> socketed;
        const int32_t status = m_host->read_item_details(item, &abi,
            [](const SocketedItemAbi* s, void* ud) -> int32_t {
                // Copy the strings now: they are valid during this callback only.
                if (s) static_cast<std::vector<SocketedItem>*>(ud)->push_back(SocketedItem::FromAbi(*s));
                return 1;
            }, &socketed);
        // The host answers 1 for a walk that a fault cut short too: fewer items than it counted are no whole answer.
        const bool whole = status == 1 && socketed.size() == static_cast<size_t>(abi.socketed_count);
        result.Status = whole ? 1 : (status == -2 ? -2 : -1);
        if (!whole) return result;
        result.HasQuality  = (abi.flags & PSDK_ITEM_HAS_QUALITY) != 0;
        result.Quality     = result.HasQuality ? abi.quality : -1;
        result.HasSockets  = (abi.flags & PSDK_ITEM_HAS_SOCKETS) != 0;
        result.SocketCount = abi.socket_count;
        result.GemLevel    = abi.gem_level;
        result.Socketed    = std::move(socketed);
        return result;
    }

    bool HasSkillGems() const {
        return HasItemDetails() &&
               m_host->size_bytes >= offsetof(HostAbi, enumerate_skill_gems) + sizeof(m_host->enumerate_skill_gems) &&
               m_host->enumerate_skill_gems;
    }

    // The character's skill gems with their supports (see SkillGemList); not the skills that gear grants
    // (ReadItemGrantedSkills). It reads every gem and every support: once a second at most, better from a thread of your
    // own, and never keep an Entity.
    SkillGemList ReadSkillGems() const {
        SkillGemList result;
        if (!HasSkillGems()) return result;
        result.Supported = true;
        std::vector<SkillGem> gems;
        result.Status = m_host->enumerate_skill_gems(
            [](const SkillGemAbi* g, void* ud) -> int32_t {
                if (!g) return 1;
                SkillGem gem;
                gem.Entity      = g->gem_entity;
                gem.Path        = g->path ? g->path : "";
                gem.Name        = g->name ? g->name : "";
                gem.Level       = g->level;
                gem.Quality     = g->quality;
                gem.SocketCount = g->socket_count;
                gem.Ascendancy  = g->place == PSDK_GEM_PLACE_ASCENDANCY;
                gem.Slot        = g->slot;
                static_cast<std::vector<SkillGem>*>(ud)->push_back(std::move(gem));
                return 1;
            }, &gems);
        if (result.Status < 0) return result;
        for (SkillGem& gem : gems) {
            if (gem.SocketCount == 0) continue;
            // Depth 2: the supports, and those of a skill gem that stands among them.
            const int status = ReadGemSockets(gem, ReadItemDetails(gem.Entity), 2);
            if (status == 1) continue;
            result.Status = status;   // the gem changed since it was listed
            return result;
        }
        result.Gems = std::move(gems);
        return result;
    }

private:
    // `details`: what was just read of `gem`. Fills gem.Sockets, `depth` levels of them; 1, or the Status of the read that
    // failed.
    int ReadGemSockets(GemInfo& gem, const ItemDetails& details, int depth) const {
        if (details.Status != 1) return details.Status;
        gem.SocketCount = details.SocketCount;
        if (depth == 0) return 1;
        for (const SocketedItem& socketed : details.Socketed) {
            const ItemDetails read = ReadItemDetails(socketed.Entity);
            GemInfo inner;
            inner.Entity  = socketed.Entity;
            inner.Path    = socketed.Path;
            inner.Name    = socketed.Name;
            inner.Level   = read.GemLevel == 0 ? -1 : read.GemLevel;
            inner.Quality = read.Quality;
            inner.Socket  = socketed.Socket;
            const int status = ReadGemSockets(inner, read, depth - 1);
            if (status != 1) return status;
            gem.Sockets.push_back(std::move(inner));
        }
        return 1;
    }

    // The NUL-terminated text in buf (at most size - 1 bytes when no NUL is found).
    static std::string TextBeforeNul(const char* buf, size_t size) {
        size_t n = 0;
        while (n + 1 < size && buf[n] != '\0') ++n;
        return std::string(buf, n);
    }
};

// Walk the game's UI tree (children, paths, visibility, screen rects).
// Reached as ctx()->Ui.
class UiService {
    const UiServiceAbi* m_abi = nullptr;
    const HostAbi*   m_host = nullptr;
public:
    void Init(const UiServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    UiElement Read(uintptr_t addr) const {
        UiElementAbi a{};
        if (m_abi && m_abi->read && m_abi->read(addr, &a))
            return UiElement::FromAbi(a);
        return {};
    }

    std::vector<uintptr_t> GetChildren(uintptr_t addr) const {
        std::vector<uintptr_t> out;
        if (!m_abi || !m_abi->enumerate_children) return out;
        struct Ctx { std::vector<uintptr_t>* out; };
        Ctx c{ &out };
        m_abi->enumerate_children(addr,
            [](uintptr_t child, int32_t , void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(child);
                return 1;
            },
            &c);
        return out;
    }

    uintptr_t GetChildAt(uintptr_t addr, int index) const {
        return (m_abi && m_abi->get_child_at) ? m_abi->get_child_at(addr, index) : 0;
    }

    uintptr_t FollowPath(uintptr_t root, const int* indices, int count) const {
        if (!m_abi || !m_abi->follow_path) return 0;
        return m_abi->follow_path(root,
                                  reinterpret_cast<const int32_t*>(indices),
                                  count);
    }

    bool IsVisible(uintptr_t addr) const {
        return m_abi && m_abi->is_visible && m_abi->is_visible(addr) != 0;
    }

    std::string GetStringId(uintptr_t addr) const {
        if (!m_abi || !m_abi->get_string_id) return {};
        return detail::ReadHostText<char>([&](char* buf, size_t size) { return m_abi->get_string_id(addr, buf, size); });
    }

    std::string GetText(uintptr_t addr) const {
        if (!m_abi || !m_abi->get_text) return {};
        return detail::ReadHostText<char>([&](char* buf, size_t size) { return m_abi->get_text(addr, buf, size); });
    }

    bool ComputeScreenRect(uintptr_t addr, float& x, float& y, float& w, float& h) const {
        if (!m_abi || !m_abi->compute_screen_rect) return false;
        return m_abi->compute_screen_rect(addr, &x, &y, &w, &h) != 0;
    }

    struct ScreenRect { float x = 0, y = 0, w = 0, h = 0; bool ok = false; };

    // ComputeScreenRect for many elements in one call: one ScreenRect per address, in the same order.
    std::vector<ScreenRect> ComputeScreenRects(const std::vector<uintptr_t>& addrs) const {
        std::vector<ScreenRect> out(addrs.size());
        if (!m_host || !m_host->compute_screen_rects || addrs.empty()) return out;
        std::vector<PsdkScreenRectAbi> tmp(addrs.size());
        m_host->compute_screen_rects(addrs.data(), static_cast<int32_t>(addrs.size()), tmp.data());
        for (size_t i = 0; i < addrs.size(); ++i)
            out[i] = { tmp[i].x, tmp[i].y, tmp[i].w, tmp[i].h, tmp[i].ok != 0 };
        return out;
    }

    uintptr_t GetGameUiRoot() const {
        return (m_abi && m_abi->get_game_ui_root) ? m_abi->get_game_ui_root() : 0;
    }
    uintptr_t GetUiRoot() const {
        return (m_abi && m_abi->get_ui_root) ? m_abi->get_ui_root() : 0;
    }
    int GetCullValue() const {
        return (m_abi && m_abi->get_cull_value) ? m_abi->get_cull_value() : 0;
    }

    uintptr_t FindPanelByStringId(uintptr_t parent, const char* stringId) const {
        return (m_abi && m_abi->find_panel_by_string_id)
            ? m_abi->find_panel_by_string_id(parent, stringId) : 0;
    }

    // Desktop 365+: control names and UI search.
    using MatchKind = UiMatchKind;

    bool HasControlNames() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, ui_get_control_name) +
                   sizeof(m_host->ui_get_control_name) && m_host->ui_get_control_name;
    }

    // The element's locale-independent control name ("death_screen",
    // "respawn_button"), the same in every client language; "" when it has none,
    // the address is unreadable or the host predates this call. GetStringId /
    // GetText return the LOCALIZED display text instead.
    std::string GetControlName(uintptr_t addr) const {
        if (!HasControlNames() || addr == 0) return {};
        // This getter answers the length without the NUL (0 = none).
        return detail::ReadHostText<char>([&](char* buf, size_t size) {
            const size_t length = m_host->ui_get_control_name(addr, buf, size);
            return length == 0 ? size_t(0) : length + 1;
        });
    }

    bool HasFindElements() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, ui_find_elements) +
                   sizeof(m_host->ui_find_elements) && m_host->ui_find_elements;
    }

    // Breadth-first search below `root` (0 = GetGameUiRoot()), root included, for
    // elements matching `text` by `match`: shallowest first, at most maxResults.
    // visibleOnly: the element and every ancestor up to root must be visible.
    // maxDepth is clamped to 32 and the host reads at most 4000 elements per
    // call. Empty on no match, an empty text or a host older than this call.
    // e.g. FindElements(0, "death_screen", UiMatchKind::ControlName, 12, true, 1).
    std::vector<uintptr_t> FindElements(uintptr_t root, const std::string& text,
                                        UiMatchKind match = UiMatchKind::ControlName,
                                        int maxDepth = 12, bool visibleOnly = true,
                                        int maxResults = 16) const {
        std::vector<uintptr_t> out;
        if (!HasFindElements() || text.empty() || maxResults <= 0 || maxDepth < 0) return out;
        if (maxResults > 4000) maxResults = 4000;   // the host's node budget
        out.resize(static_cast<size_t>(maxResults));
        const int32_t found = m_host->ui_find_elements(root, text.c_str(), static_cast<int32_t>(match),
                                                       maxDepth, visibleOnly ? 1 : 0, out.data(), maxResults);
        out.resize(found > 0 ? static_cast<size_t>(found < maxResults ? found : maxResults) : 0u);
        return out;
    }

    // Desktop 438+: the tooltip the game shows now.

    // Supported == false on a host older than this call. Status: 1 a tooltip is up (Shown); 0 none is; -1
    // unreadable (also the value on an older host); -2 the host cannot read game memory now.
    struct GameTooltip {
        bool        Supported = false;
        int         Status = -1;
        bool        Shown = false;
        TooltipKind Kind = TooltipKind::Other;
        uintptr_t   Element = 0;          // the UI element under the mouse, or with the controller's focus on it
        uintptr_t   TooltipElement = 0;   // the tooltip's own element; 0 when not known
        uintptr_t   ItemEntity = 0;       // Item: read it now (ReadItemMods, ...), never keep it
        int         PassiveId = -1;       // Passive: PassiveSkills.dat graph id (Path of Building's node id)
        std::string PassiveName;          // Passive: PassiveSkills.dat Id ("strength12"; "Atlas..." on the atlas tree)
        ScreenRect  Rect;                 // the tooltip's box; ok false when not known
        ScreenRect  ElementRect;          // the box of Element
        bool        ControllerUi = false;
    };

    bool HasGameTooltip() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_game_tooltip) +
                   sizeof(m_host->get_game_tooltip) && m_host->get_game_tooltip;
    }

    // The tooltip the game shows for the mouse or for the controller's focus, read from the game on each call:
    // cheap enough for once per frame. In the first frames of a hover Rect can still be the box of the hover
    // before, and on an element's first hover ever it is not known: check Rect.ok, take it anew in every frame
    // and never keep it. What the tooltip belongs to is right at once.
    GameTooltip ReadGameTooltip() const {
        GameTooltip result;
        if (!HasGameTooltip()) return result;
        result.Supported = true;
        GameTooltipAbi abi{};
        abi.size_bytes = static_cast<uint32_t>(sizeof(abi));
        result.Status = m_host->get_game_tooltip(&abi);
        if (result.Status != 1) return result;
        result.Shown          = true;
        result.Kind           = abi.kind == PSDK_TOOLTIP_ITEM ? TooltipKind::Item
                              : abi.kind == PSDK_TOOLTIP_PASSIVE ? TooltipKind::Passive : TooltipKind::Other;
        result.Element        = abi.owner_element;
        result.TooltipElement = abi.tooltip_element;
        result.ItemEntity     = abi.item_entity;
        result.PassiveId      = abi.passive_id;
        abi.passive_name[sizeof(abi.passive_name) - 1] = '\0';
        result.PassiveName    = abi.passive_name;
        result.Rect           = { abi.x, abi.y, abi.w, abi.h, (abi.flags & PSDK_TOOLTIP_HAS_RECT) != 0 };
        result.ElementRect    = { abi.owner_x, abi.owner_y, abi.owner_w, abi.owner_h,
                                  (abi.flags & PSDK_TOOLTIP_HAS_OWNER_RECT) != 0 };
        result.ControllerUi   = (abi.flags & PSDK_TOOLTIP_CONTROLLER_UI) != 0;
        return result;
    }
};

// Project world/grid coordinates to screen and to the large/mini map.
// Reached as ctx()->Render.
class RenderService {
    const RenderServiceAbi* m_abi = nullptr;
public:
    void Init(const RenderServiceAbi* abi, const HostAbi*) {
        m_abi = abi;
    }

    bool WorldToScreen(float wx, float wy, float wz, float& sx, float& sy) const {
        return m_abi && m_abi->world_to_screen
            && m_abi->world_to_screen(wx, wy, wz, &sx, &sy) != 0;
    }
    bool GridToLargeMap(float gx, float gy, float worldZ, float& sx, float& sy) const {
        return m_abi && m_abi->grid_to_large_map
            && m_abi->grid_to_large_map(gx, gy, worldZ, &sx, &sy) != 0;
    }
    bool GridToMiniMap(float gx, float gy, float worldZ, float& sx, float& sy) const {
        return m_abi && m_abi->grid_to_mini_map
            && m_abi->grid_to_mini_map(gx, gy, worldZ, &sx, &sy) != 0;
    }

    MapTransform GetLargeMapTransform() const {
        MapTransformAbi raw{};
        if (m_abi && m_abi->get_large_map_transform)
            m_abi->get_large_map_transform(&raw);
        return MapTransform::FromAbi(raw);
    }
    MapTransform GetMiniMapTransform() const {
        MapTransformAbi raw{};
        if (m_abi && m_abi->get_mini_map_transform)
            m_abi->get_mini_map_transform(&raw);
        return MapTransform::FromAbi(raw);
    }
};

// RAII view over a walkable-grid snapshot; releases the host buffer on destruct.
class WalkableGridHandle {
    WalkableGridHandleAbi m_h{};
public:
    WalkableGridHandle() = default;
    explicit WalkableGridHandle(const WalkableGridHandleAbi& h) : m_h(h) {}
    WalkableGridHandle(const WalkableGridHandle&) = delete;
    WalkableGridHandle& operator=(const WalkableGridHandle&) = delete;
    WalkableGridHandle(WalkableGridHandle&& o) noexcept : m_h(o.m_h) { o.m_h = {}; }
    WalkableGridHandle& operator=(WalkableGridHandle&& o) noexcept {
        if (this != &o) {
            Reset();
            m_h = o.m_h;
            o.m_h = {};
        }
        return *this;
    }
    ~WalkableGridHandle() { Reset(); }

    void Reset() {
        if (m_h.release && m_h.opaque) m_h.release(m_h.opaque);
        m_h = {};
    }
    const uint8_t* Data() const { return m_h.data; }
    int Width()  const { return m_h.width; }
    int Height() const { return m_h.height; }
    bool Valid() const { return m_h.data != nullptr; }

    size_t SizeBytes() const {
        if (m_h.width <= 0 || m_h.height <= 0) return 0;
        return (static_cast<size_t>(m_h.width)
              * static_cast<size_t>(m_h.height)) / 2;
    }
};

// RAII view over a height-grid snapshot; releases the host buffer on destruct.
class HeightGridHandle {
    HeightGridHandleAbi m_h{};
public:
    HeightGridHandle() = default;
    explicit HeightGridHandle(const HeightGridHandleAbi& h) : m_h(h) {}
    HeightGridHandle(const HeightGridHandle&) = delete;
    HeightGridHandle& operator=(const HeightGridHandle&) = delete;
    HeightGridHandle(HeightGridHandle&& o) noexcept : m_h(o.m_h) { o.m_h = {}; }
    HeightGridHandle& operator=(HeightGridHandle&& o) noexcept {
        if (this != &o) {
            Reset();
            m_h = o.m_h;
            o.m_h = {};
        }
        return *this;
    }
    ~HeightGridHandle() { Reset(); }

    void Reset() {
        if (m_h.release && m_h.opaque) m_h.release(m_h.opaque);
        m_h = {};
    }
    const float* Data() const { return m_h.data; }
    int Width()  const { return m_h.width; }
    int Height() const { return m_h.height; }
    bool Valid() const { return m_h.data != nullptr; }

    size_t ElementCount() const {
        if (m_h.width <= 0 || m_h.height <= 0) return 0;
        return static_cast<size_t>(m_h.width)
             * static_cast<size_t>(m_h.height);
    }
    size_t SizeBytes() const { return ElementCount() * sizeof(float); }
};

// Walkability, terrain height, tile locations and rooms. Reached as ctx()->Terrain.
class TerrainService {
    const TerrainServiceAbi* m_abi = nullptr;
    const HostAbi*        m_host = nullptr;
public:
    void Init(const TerrainServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    WalkableGridHandle GetWalkableGrid() const {
        WalkableGridHandleAbi raw{};
        if (m_abi && m_abi->get_walkable_grid) m_abi->get_walkable_grid(&raw);
        return WalkableGridHandle{ raw };
    }
    HeightGridHandle GetHeightGrid() const {
        HeightGridHandleAbi raw{};
        if (m_abi && m_abi->get_height_grid) m_abi->get_height_grid(&raw);
        return HeightGridHandle{ raw };
    }

    // One cell of the walkable grid. Hosts without GetAreaRooms (AreaRooms::Supported == false) read
    // the wrong byte here: decode GetWalkableGrid() on those.
    bool IsWalkable(int gridX, int gridY) const {
        return m_abi && m_abi->is_walkable && m_abi->is_walkable(gridX, gridY) != 0;
    }
    float GetTerrainHeight(int gridX, int gridY) const {
        return (m_abi && m_abi->get_terrain_height)
            ? m_abi->get_terrain_height(gridX, gridY) : 0.f;
    }
    float GetWorldToGridConvertor() const {
        return (m_abi && m_abi->get_world_to_grid_convertor)
            ? m_abi->get_world_to_grid_convertor() : 0.f;
    }

    void EnumerateTgtLocations(std::function<bool(const TgtLocation&)> cb) const {
        if (!m_abi || !m_abi->enumerate_tgt_locations) return;
        struct Ctx {
            std::function<bool(const TgtLocation&)>* cb;
            const HostAbi*                        host;
        };
        Ctx c{ &cb, m_host };
        m_abi->enumerate_tgt_locations(
            [](const TgtLocationAbi* loc, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                return (*p->cb)(TgtLocation::FromAbi(*loc, p->host)) ? 1 : 0;
            },
            &c);
    }

    // The current area's generated rooms (see AreaRoom). Ready == false means they are not known yet: do
    // not keep using an older list, ask again later. To copy only when the list changes, keep the last
    // result and refresh it when GetAreaRoomsRevision() != its Revision.
    AreaRooms GetAreaRooms() const {
        AreaRooms result;
        if (!m_host || m_host->size_bytes < offsetof(HostAbi, enumerate_area_rooms) +
                sizeof(m_host->enumerate_area_rooms) || !m_host->enumerate_area_rooms)
            return result;
        result.Supported = true;
        const int32_t ready = m_host->enumerate_area_rooms(
            [](const AreaRoomAbi* room, void* ud) -> int32_t {
                if (room) static_cast<std::vector<AreaRoom>*>(ud)->push_back(AreaRoom::FromAbi(*room));
                return 1;
            },
            &result.Rooms, &result.Revision);
        result.Ready = ready != 0;
        if (!result.Ready) {
            result.Rooms.clear();
            result.Revision = 0;
        }
        return result;
    }

    // GetAreaRooms().Revision without copying the rooms (no allocation), 0 while the list is not ready.
    // `ready` (optional) receives GetAreaRooms().Ready.
    uint64_t GetAreaRoomsRevision(bool* ready = nullptr) const {
        if (ready) *ready = false;
        if (!m_host || m_host->size_bytes < offsetof(HostAbi, enumerate_area_rooms) +
                sizeof(m_host->enumerate_area_rooms) || !m_host->enumerate_area_rooms)
            return 0;
        uint64_t revision = 0;
        const int32_t isReady = m_host->enumerate_area_rooms(nullptr, nullptr, &revision);
        if (ready) *ready = isReady != 0;
        return isReady != 0 ? revision : 0;
    }
};

// Raw reads from the game process (bytes / strings / std::vector / patterns).
// Reached as ctx()->Memory.
class MemoryService {
    const MemoryServiceAbi* m_abi = nullptr;
    const HostAbi*       m_host = nullptr;
public:
    void Init(const MemoryServiceAbi* abi, const HostAbi* host) {
        m_abi = abi;
        m_host = host;
    }

    bool Read(uintptr_t addr, void* buf, size_t size) const {
        return m_abi && m_abi->read && m_abi->read(addr, buf, size) != 0;
    }

    std::string  ReadString(uintptr_t addr)  const { return FetchString(addr, m_host); }
    std::wstring ReadWString(uintptr_t addr) const { return FetchWString(addr, m_host); }

    std::wstring ReadStdWString(uintptr_t containerAddr) const {
        if (!m_abi || !m_abi->read_std_wstring) return {};
        return detail::ReadHostText<wchar_t>([&](wchar_t* buf, size_t size) {
            return m_abi->read_std_wstring(containerAddr, buf, size);
        });
    }

    // The elements of a std::vector as raw bytes, at most maxElements: a result of exactly maxElements *
    // elementSize bytes may be cut, so ask again with a larger maxElements.
    std::vector<uint8_t> ReadStdVector(uintptr_t containerAddr, int elementSize,
                                       int maxElements = 1024) const {
        if (!m_abi || !m_abi->read_std_vector || elementSize <= 0 || maxElements <= 0) return {};
        std::vector<uint8_t> buf(static_cast<size_t>(maxElements) * elementSize);
        int32_t count = maxElements;
        if (!m_abi->read_std_vector(containerAddr, elementSize, buf.data(), &count))
            return {};
        if (count < 0) count = 0;
        buf.resize(static_cast<size_t>(count) * elementSize);
        return buf;
    }

    uintptr_t GetBaseAddress() const {
        return (m_abi && m_abi->get_base_address) ? m_abi->get_base_address() : 0;
    }
    uintptr_t GetModuleSize() const {
        return (m_abi && m_abi->get_module_size) ? m_abi->get_module_size() : 0;
    }
    uintptr_t GetPatternAddress(const char* patternName) const {
        return (m_abi && m_abi->get_pattern_address)
            ? m_abi->get_pattern_address(patternName) : 0;
    }
};

// Write to the host log. Reached as ctx()->Log.
class LogService {
    const LogServiceAbi* m_abi = nullptr;
public:
    void Init(const LogServiceAbi* abi, const HostAbi*) {
        m_abi = abi;
    }

    void Log(const char* level, const char* message) const {
        if (m_abi && m_abi->log) m_abi->log(level, message ? message : "");
    }
    void Debug(const char* message) const { Log("Debug",   message); }
    void Info (const char* message) const { Log("Info",    message); }
    void Warn (const char* message) const { Log("Warning", message); }
    void Error(const char* message) const { Log("Error",   message); }
};

// Host events: Frame runs on the render thread, the others on the host's game-reader thread. Keep the
// Token of a subscription and pass it to Unsubscribe, normally in OnDisable: destroying a Token does
// nothing. What is left is released only when the plugin is unloaded, and hosts up to desktop 425 call
// it also while the plugin is off. Reached as ctx()->Events.
class EventsService {
    const EventsServiceAbi* m_abi = nullptr;

    // One subscription's callback; the host keeps the raw pointer as its userdata. A call takes a
    // reference of its own first, so the callback may unsubscribe itself (or be unsubscribed while
    // it still runs on another thread) and lives until it returns.
    struct Holder : std::enable_shared_from_this<Holder> {
        explicit Holder(std::function<void()> cb) : callback(std::move(cb)) {}
        std::function<void()> callback;
    };
    // Worker-thread callbacks may subscribe or unsubscribe too. Never held across a host call:
    // unsubscribe waits for running callbacks, which may want it.
    std::mutex m_mutex;
    std::map<uint64_t, std::shared_ptr<Holder>> m_holders;
public:
    struct Token {
        uint64_t Value = 0;
        bool Valid() const { return Value != 0; }
    };

    void Init(const EventsServiceAbi* abi, const HostAbi* ) {
        m_abi = abi;
    }

    EventsService() = default;
    EventsService(const EventsService&) = delete;
    EventsService& operator=(const EventsService&) = delete;
    EventsService(EventsService&&) = delete;
    EventsService& operator=(EventsService&&) = delete;

    ~EventsService() {
        std::map<uint64_t, std::shared_ptr<Holder>> holders;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            holders.swap(m_holders);
        }
        if (m_abi && m_abi->unsubscribe)
            for (const auto& kv : holders) m_abi->unsubscribe(kv.first);
    }

    Token Subscribe(EventKind kind, std::function<void()> cb) {
        if (!m_abi || !m_abi->subscribe) return {};
        auto holder = std::make_shared<Holder>(std::move(cb));
        const uint64_t tok = m_abi->subscribe(
            static_cast<PsdkEventKind>(kind),
            [](void* ud) {
                const std::shared_ptr<Holder> running = static_cast<Holder*>(ud)->shared_from_this();
                running->callback();
            },
            holder.get());
        if (!tok) return {};
        std::lock_guard<std::mutex> lock(m_mutex);
        m_holders.emplace(tok, std::move(holder));
        return Token{ tok };
    }

    Token OnAreaChange  (std::function<void()> cb) { return Subscribe(EventKind::AreaChange,   std::move(cb)); }
    Token OnFrame       (std::function<void()> cb) { return Subscribe(EventKind::Frame,        std::move(cb)); }
    Token OnGameAttached(std::function<void()> cb) { return Subscribe(EventKind::GameAttached, std::move(cb)); }
    Token OnGameDetached(std::function<void()> cb) { return Subscribe(EventKind::GameDetached, std::move(cb)); }

    // Any thread, also from inside the callback itself.
    void Unsubscribe(Token tok) {
        if (!tok.Valid() || !m_abi || !m_abi->unsubscribe) return;
        std::shared_ptr<Holder> holder;   // released only after the host dropped the subscription
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            const auto it = m_holders.find(tok.Value);
            if (it == m_holders.end()) return;
            holder = std::move(it->second);
            m_holders.erase(it);
        }
        m_abi->unsubscribe(tok.Value);
    }
};

// Per-plugin overlay requests, dropped when the plugin is disabled or unloaded. Reached as
// ctx()->Overlay.
class OverlayService {
    const OverlayServiceAbi* m_abi = nullptr;
    const HostAbi*           m_host = nullptr;
    void*                    m_plugin_token = nullptr;
public:
    void Init(const OverlayServiceAbi* abi, const HostAbi* host, void* token) {
        m_abi          = abi;
        m_host         = host;
        m_plugin_token = token;
    }

    // Also list the entities in the Useless state (an opened chest). The game's sleeping-entity map is
    // SetEntityScanFlags.
    void SetIncludeSleepingEntities(bool enable) const {
        if (m_abi && m_abi->set_include_sleeping_entities) {
            m_abi->set_include_sleeping_entities(m_plugin_token, enable ? 1 : 0);
        }
    }

    void SetWantsOverlayInput(bool enable) const {
        if (m_abi && m_abi->set_wants_overlay_input) {
            m_abi->set_wants_overlay_input(m_plugin_token, enable ? 1 : 0);
        }
    }

    bool HasEntityScanFlags() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, set_entity_scan_flags) +
                   sizeof(m_host->set_entity_scan_flags) && m_host->set_entity_scan_flags;
    }

    // Desktop 365+, no-op on an older host. This plugin's wider entity scan (EntityScan::* bits; 0 drops
    // it). Clear it when you no longer need it: the sleeping scan costs the host a fuller entity walk.
    //   IncludeSleeping: the entity list also carries the sleeping map (Entity::IsSleeping) and
    //     decoration ids; Useless entities still need SetIncludeSleepingEntities.
    //   StashObjects: GameService::EnumerateStashObjects answers (implies IncludeSleeping).
    void SetEntityScanFlags(uint32_t flags) const {
        if (HasEntityScanFlags()) m_host->set_entity_scan_flags(m_plugin_token, flags);
    }

    // Desktop 366+: informational windows with the host's gear menu. Use PluginSDK::InfoWindow
    // (PluginInfoWindow.h), which falls back to a plain ImGui window on an older host.
    bool HasInfoWindows() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, info_window_end) +
                   sizeof(m_host->info_window_end) && m_host->info_window_begin && m_host->info_window_end;
    }
    int32_t BeginInfoWindow(const InfoWindowDescAbi& desc, uint8_t* ioOpen, InfoWindowFrameAbi* out) const {
        return HasInfoWindows() ? m_host->info_window_begin(m_plugin_token, &desc, ioOpen, out) : 0;
    }
    void EndInfoWindow() const {
        if (HasInfoWindows()) m_host->info_window_end(m_plugin_token);
    }
};

// Controller buttons for GamepadService::Pulse (PSDK_GAMEPAD_*).
enum class GamepadButton : int32_t {
    A = PSDK_GAMEPAD_A, B = PSDK_GAMEPAD_B, X = PSDK_GAMEPAD_X, Y = PSDK_GAMEPAD_Y,
    Start = PSDK_GAMEPAD_START, Back = PSDK_GAMEPAD_BACK,
    DPadUp = PSDK_GAMEPAD_DPAD_UP, DPadDown = PSDK_GAMEPAD_DPAD_DOWN,
    DPadLeft = PSDK_GAMEPAD_DPAD_LEFT, DPadRight = PSDK_GAMEPAD_DPAD_RIGHT,
    LB = PSDK_GAMEPAD_LB, RB = PSDK_GAMEPAD_RB,
    LS = PSDK_GAMEPAD_LS, RS = PSDK_GAMEPAD_RS,     // stick clicks
    LT = PSDK_GAMEPAD_LT, RT = PSDK_GAMEPAD_RT,     // triggers, fully pressed
};

// What GamepadService::Pulse did (PSDK_GAMEPAD_PULSE_*, plus Unsupported).
enum class GamepadPulseResult : int32_t {
    Admitted       = PSDK_GAMEPAD_PULSE_ADMITTED,         // on its way to the game
    Refused        = PSDK_GAMEPAD_PULSE_REFUSED,          // not now: nothing pressed, retry later
    BadArgument    = PSDK_GAMEPAD_PULSE_BAD_ARGUMENT,
    NotRequested   = PSDK_GAMEPAD_PULSE_NOT_REQUESTED,    // call RequestOutput(true) first
    HostAutomation = PSDK_GAMEPAD_PULSE_HOST_AUTOMATION,  // host automation drives input: nothing stays pressed
    NotEnabled     = PSDK_GAMEPAD_PULSE_NOT_ENABLED,      // the plugin is not enabled
    Unsupported    = -100,                                // a host older than desktop 366
};

// The host's controller output (PSDK_GAMEPAD_STATUS_*, plus Unsupported).
enum class GamepadOutputStatus : int32_t {
    Unsupported           = -1,                                        // a host older than desktop 366
    Idle                  = PSDK_GAMEPAD_STATUS_IDLE,                  // nobody asks for output
    WaitingForGame        = PSDK_GAMEPAD_STATUS_WAITING_FOR_GAME,
    NoController          = PSDK_GAMEPAD_STATUS_NO_CONTROLLER,
    KeyboardMode          = PSDK_GAMEPAD_STATUS_KEYBOARD_MODE,          // the game is in mouse / keyboard mode
    Ready                 = PSDK_GAMEPAD_STATUS_READY,                  // a press can reach the game now
    NotInFront            = PSDK_GAMEPAD_STATUS_NOT_IN_FRONT,           // another window (POEFixer's menu too) is in front
    UnsupportedBuild      = PSDK_GAMEPAD_STATUS_UNSUPPORTED_BUILD,
    Busy                  = PSDK_GAMEPAD_STATUS_BUSY,
    Error                 = PSDK_GAMEPAD_STATUS_ERROR,
    UnsupportedController = PSDK_GAMEPAD_STATUS_UNSUPPORTED_CONTROLLER,
    ForeignHook           = PSDK_GAMEPAD_STATUS_FOREIGN_HOOK,
    IncompatibleBridge    = PSDK_GAMEPAD_STATUS_INCOMPATIBLE_BRIDGE,
};

struct GamepadState {
    GamepadOutputStatus Status = GamepadOutputStatus::Unsupported;
    int  Port = -1;            // XInput index (0-3); -1 for native controllers or unavailable output. Use Ready().
    int  ControllerUi = -1;    // 1 the game shows its controller UI, 0 mouse / keyboard UI, -1 not in game or not known yet
    bool Requested = false;    // this plugin holds RequestOutput(true)
    bool Ready() const { return Status == GamepadOutputStatus::Ready; }
};

// Press buttons on the controller the GAME has selected (desktop 366+), added to
// what the player presses on it, as the host's AutoPot and Hotkeys do. Reached as
// ctx()->Gamepad. A press reaches the game only while the game is in controller mode
// and its own window is in front (GetState().Ready(); Game.IsForeground() also counts
// POEFixer's windows, this does not), and never while host automation drives the
// game's input. RequestOutput(true) while your feature is on, not around each press
// (the host attaches to the game's controller only while someone asks; dropped on
// disable / unload), then Pulse from a worker thread: Pulse and Cancel can block for
// up to a few hundred milliseconds. A press releases itself; the same button can be
// pressed again from hold + about 100 ms after it was admitted (a repeat cycle of at
// least 200 ms). A held button hides other presses of the same button meanwhile.
class GamepadService {
    const HostAbi* m_host = nullptr;
    void*          m_plugin_token = nullptr;
public:
    void Init(const HostAbi* host, void* token) {
        m_host         = host;
        m_plugin_token = token;
    }

    // The host has controller output for plugins (all four calls).
    bool IsSupported() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, gamepad_get_status) +
                   sizeof(m_host->gamepad_get_status) && m_host->gamepad_request_output &&
               m_host->gamepad_pulse && m_host->gamepad_cancel && m_host->gamepad_get_status;
    }

    // Ask for (true) or withdraw (false, also releases what this plugin holds) controller
    // output. The first request takes one of 16 output slots, kept until the plugin is
    // disabled. False on an older host, when the plugin is not enabled, or when no slot
    // is free (retry later).
    bool RequestOutput(bool enable) const {
        return IsSupported() && m_host->gamepad_request_output(m_plugin_token, enable ? 1 : 0) != 0;
    }

    // Press `button` for holdMs (100-9950 ms), with the left trigger held for the same
    // time when holdLeftTrigger. Admitted = admitted, not proof the game read it.
    GamepadPulseResult Pulse(GamepadButton button, int holdMs = 100, bool holdLeftTrigger = false) const {
        if (!IsSupported()) return GamepadPulseResult::Unsupported;
        return static_cast<GamepadPulseResult>(m_host->gamepad_pulse(m_plugin_token,
            static_cast<int32_t>(button), holdMs, holdLeftTrigger ? PSDK_GAMEPAD_WITH_LT : 0u));
    }

    // Release every button this plugin's pulses still hold (never anyone else's).
    void Cancel() const {
        if (IsSupported()) m_host->gamepad_cancel(m_plugin_token);
    }

    // Status Unsupported on an older host.
    GamepadState GetState() const {
        GamepadState state;
        if (!IsSupported()) return state;
        GamepadStatusAbi abi{};
        abi.size_bytes = sizeof(abi);
        if (!m_host->gamepad_get_status(m_plugin_token, &abi)) return state;
        state.Status       = static_cast<GamepadOutputStatus>(abi.status);
        state.Port         = abi.port;
        state.ControllerUi = abi.controller_ui;
        state.Requested    = abi.requested != 0;
        return state;
    }
};

// What the exchange functions answer (PSDK_EXCHANGE_*, plus Unsupported). Everything but Ok changed nothing.
enum class ExchangeResult : int32_t {
    Ok            = PSDK_EXCHANGE_OK,
    BadArgument   = PSDK_EXCHANGE_BAD_ARGUMENT,
    NotEnabled    = PSDK_EXCHANGE_NOT_ENABLED,
    NoPermission  = PSDK_EXCHANGE_NO_PERMISSION,    // the user's switch in your plugin's tab is off
    NoTrade       = PSDK_EXCHANGE_NO_TRADE,         // his key has no trade
    NoPacketTrade = PSDK_EXCHANGE_NO_PACKET_TRADE,
    NoServer      = PSDK_EXCHANGE_NO_SERVER,
    SwitchedOff   = PSDK_EXCHANGE_SWITCHED_OFF,
    NotReady      = PSDK_EXCHANGE_NOT_READY,
    HeldByUser    = PSDK_EXCHANGE_HELD_BY_USER,     // he pressed Stop: wait for him, do not ask in a loop
    NoSession     = PSDK_EXCHANGE_NO_SESSION,
    SafetyStop    = PSDK_EXCHANGE_SAFETY_STOP,
    GoldStop      = PSDK_EXCHANGE_GOLD_STOP,
    Lobby         = PSDK_EXCHANGE_LOBBY,
    TooSoon       = PSDK_EXCHANGE_TOO_SOON,
    NoRule        = PSDK_EXCHANGE_NO_RULE,
    RuleNotFound  = PSDK_EXCHANGE_RULE_NOT_FOUND,
    RuleCount     = PSDK_EXCHANGE_RULE_COUNT,
    RuleKind      = PSDK_EXCHANGE_RULE_KIND,
    RuleItem      = PSDK_EXCHANGE_RULE_ITEM,
    RuleAmount    = PSDK_EXCHANGE_RULE_AMOUNT,
    RuleTotal     = PSDK_EXCHANGE_RULE_TOTAL,
    RulePrice     = PSDK_EXCHANGE_RULE_PRICE,
    PairHeld      = PSDK_EXCHANGE_PAIR_HELD,        // the game's refusals, or an order he ended (closed, or collected before the program saw how it ended): wait for tomorrow or for him
    Failed        = PSDK_EXCHANGE_FAILED,
    Unsupported   = -100,                           // a host older than desktop 430
};

// An English sentence for your log or a tooltip.
inline const char* Describe(ExchangeResult result) {
    switch (result) {
        case ExchangeResult::Ok:            return "Done.";
        case ExchangeResult::BadArgument:   return "The plugin asked for something the program does not know.";
        case ExchangeResult::NotEnabled:    return "The plugin is turned off.";
        case ExchangeResult::NoPermission:  return "The plugin may not trade. Allow it in its tab under Plugins.";
        case ExchangeResult::NoTrade:       return "The key has no trade.";
        case ExchangeResult::NoPacketTrade: return "The scan method is Packages and the key has no packet trade.";
        case ExchangeResult::NoServer:      return "The licence cannot be confirmed right now. If this lasts, the plugin is turned off and its rules end.";
        case ExchangeResult::SwitchedOff:   return "The Currency Exchange is switched off for now.";
        case ExchangeResult::NotReady:      return "The Currency Exchange is not ready: its settings are not read yet or cannot be read.";
        case ExchangeResult::HeldByUser:    return "You pressed Stop on the Currency Exchange page. Start the exchange there yourself, or allow the plugin again in its tab.";
        case ExchangeResult::NoSession:     return "No account is signed in for Packages mode.";
        case ExchangeResult::SafetyStop:    return "A trade safety stop stands.";
        case ExchangeResult::GoldStop:      return "The gold is below the trade minimum.";
        case ExchangeResult::Lobby:         return "The game is in the lobby.";
        case ExchangeResult::TooSoon:       return "It is too soon after the last run, or after a refused order of these two items. Try again in a few minutes.";
        case ExchangeResult::NoRule:        return "The plugin has no rule that is switched on.";
        case ExchangeResult::RuleNotFound:  return "The plugin has no such rule.";
        case ExchangeResult::RuleCount:     return "There is no room for another rule.";
        case ExchangeResult::RuleKind:      return "A plugin's rule buys or sells, and keeps doing the one it began with.";
        case ExchangeResult::RuleItem:      return "The exchange does not list this item, or the rule trades another one.";
        case ExchangeResult::RuleAmount:    return "An order takes 1 to 999999 units.";
        case ExchangeResult::RuleTotal:     return "A rule needs a total of 1 to 999999999 units.";
        case ExchangeResult::RulePrice:     return "The price is out of range, or no order of this size can say it.";
        case ExchangeResult::PairHeld:      return "The game refused orders of these two items, or one was closed or collected by you or by another program. A refusal ends tomorrow; both end when you start the exchange yourself or allow the plugin again.";
        case ExchangeResult::Failed:        return "The program could not do it.";
        case ExchangeResult::Unsupported:   return "This needs POE2Fixer 430 or newer.";
    }
    return "";
}

// English words for PSDK_EXCHANGE_RULE_* and PSDK_EXCHANGE_WHY_*, "" for a number of a newer host.
inline const char* ExchangeStateText(int32_t state) {
    switch (state) {
        case PSDK_EXCHANGE_RULE_OFF:             return "switched off";
        case PSDK_EXCHANGE_RULE_IDLE:            return "no run works on it";
        case PSDK_EXCHANGE_RULE_WORKING:         return "about to place an order";
        case PSDK_EXCHANGE_RULE_LISTED:          return "its order is open";
        case PSDK_EXCHANGE_RULE_COLLECTING:      return "all traded, the last order waits to be collected";
        case PSDK_EXCHANGE_RULE_WAITING:         return "waiting";
        case PSDK_EXCHANGE_RULE_PAUSED:          return "refused by the game, paused until tomorrow";
        case PSDK_EXCHANGE_RULE_CLOSED_BY_HAND:  return "its order was closed or collected by hand";
        case PSDK_EXCHANGE_RULE_ELSEWHERE:       return "its order is open on another account or in another league";
        case PSDK_EXCHANGE_RULE_DONE:            return "done";
        case PSDK_EXCHANGE_RULE_REMOVED:         return "removed";
        case PSDK_EXCHANGE_RULE_REMOVED_BY_USER: return "removed by the user";
        case PSDK_EXCHANGE_RULE_NO_ROOM:         return "ended: the user's own rules needed its place";
        case PSDK_EXCHANGE_RULE_WITHDRAWN:       return "ended: the permission was taken back";
        case PSDK_EXCHANGE_RULE_PLUGIN_OFF:      return "ended: the plugin was turned off";
    }
    return "";
}
inline const char* ExchangeReasonText(int32_t reason) {
    switch (reason) {
        case PSDK_EXCHANGE_WHY_NOT_READY:      return "the session or the game is not ready";
        case PSDK_EXCHANGE_WHY_PURCHASE:       return "a purchase goes first";
        case PSDK_EXCHANGE_WHY_NOTHING_DUE:    return "nothing to do now";
        case PSDK_EXCHANGE_WHY_NO_SLOTS:       return "every order slot is taken";
        case PSDK_EXCHANGE_WHY_GOLD_RESERVE:   return "the gold is at the reserve";
        case PSDK_EXCHANGE_WHY_GOLD_DAILY:     return "the day's gold limit is reached";
        case PSDK_EXCHANGE_WHY_UNITS:          return "its daily limit or its total leaves no room for another order";
        case PSDK_EXCHANGE_WHY_NO_FEE:         return "the game gave no fee";
        case PSDK_EXCHANGE_WHY_NO_MARKET:      return "nobody offers this pair";
        case PSDK_EXCHANGE_WHY_CROSS_GUARD:    return "the price is too far from the market";
        case PSDK_EXCHANGE_WHY_PROTECTED:      return "what it pays with is in a protected cell";
        case PSDK_EXCHANGE_WHY_RATIO:          return "no order can say this price for this amount";
        case PSDK_EXCHANGE_WHY_NO_ROOM:        return "no free cell in the backpack";
        case PSDK_EXCHANGE_WHY_STASH_FULL:     return "the stash is full";
        case PSDK_EXCHANGE_WHY_NEXT_TRY:       return "the last try failed, the next one comes";
        case PSDK_EXCHANGE_WHY_PAUSED:         return "paused until tomorrow";
        case PSDK_EXCHANGE_WHY_NO_NPC:         return "no exchange NPC in the hideout";
        case PSDK_EXCHANGE_WHY_NOT_IN_HIDEOUT: return "the character is not in the hideout";
        case PSDK_EXCHANGE_WHY_BUSY:           return "a step is under way";
        case PSDK_EXCHANGE_WHY_FEE_OVERFLOW:   return "the fee is more than the game can take";
        case PSDK_EXCHANGE_WHY_UNPROVEN_ORDER: return "an open order may be its own";
        case PSDK_EXCHANGE_WHY_CLOSED_BY_HAND: return "its order was closed or collected by hand";
        case PSDK_EXCHANGE_WHY_FILL_UNKNOWN:   return "nobody saw what its order traded";
        case PSDK_EXCHANGE_WHY_FLIP_AMOUNT:    return "the sale would ask too much for so few units";
        case PSDK_EXCHANGE_WHY_NOT_COLLECTED:  return "what it sells is still in an order";
        case PSDK_EXCHANGE_WHY_WINDOW_ENDING:  return "its schedule ends in minutes";
    }
    return "";
}

enum class ExchangeKind : int32_t { Sell = PSDK_EXCHANGE_SELL, Buy = PSDK_EXCHANGE_BUY, Flip = PSDK_EXCHANGE_FLIP };

// A rule of your own. Prices are ForItem per 1 Item, percents are of the market's best competing price; six decimal
// places count.
struct ExchangeRuleRequest {
    ExchangeKind Kind = ExchangeKind::Buy;   // Buy or Sell
    uint32_t Item = 0;                       // ExchangeService::FindItem
    uint32_t ForItem = 0;                    // what it is paid with, or sold for
    uint32_t Amount = 1;                     // units of Item in one order
    uint64_t Total = 0;                      // REQUIRED: units in all, then the rule is done
    bool     AtMarket = true;                // Percent and the bounds, else Price
    double   Price = 0.0;
    double   Percent = 0.0;                  // +2.0: 2% above the market
    double   MinPrice = 0.0;                 // 0 = no bound. Set MaxPrice for a Buy and MinPrice for a Sell: the
    double   MaxPrice = 0.0;                 //   market can move while nobody looks
    bool     Enabled = true;
};

struct ExchangeRule {
    uint32_t Id = 0;
    bool     Own = false;                    // yours; otherwise a rule of the user's
    ExchangeKind Kind = ExchangeKind::Buy;
    bool     Enabled = false;
    int32_t  State = PSDK_EXCHANGE_RULE_IDLE;     // PSDK_EXCHANGE_RULE_*
    int32_t  Reason = PSDK_EXCHANGE_WHY_NONE;     // PSDK_EXCHANGE_WHY_*
    int32_t  GameCode = 0;
    uint32_t Item = 0, ForItem = 0;
    std::string ItemName, ForItemName;       // English, as Prices.LookupPrice takes them
    std::string Name;                        // the user's name for a rule of his
    uint32_t Amount = 0;
    bool     AtMarket = false;
    double   Price = 0.0, Percent = 0.0, MinPrice = 0.0, MaxPrice = 0.0;
    uint64_t Total = 0;                      // 0: a rule of the user's
    uint64_t Counted = 0;                    // traded, or asked by its open order: Total - Counted is left
    uint64_t Traded = 0;
    uint64_t UnitsToday = 0;
    uint32_t LimitPerDay = 0;
    bool Ended() const { return State >= PSDK_EXCHANGE_RULE_DONE; }

    static ExchangeRule FromAbi(const ExchangeRuleAbi& a) {
        ExchangeRule r;
        r.Id = a.rule_id;
        r.Own = a.owner == PSDK_EXCHANGE_OWNER_OWN;
        r.Kind = static_cast<ExchangeKind>(a.kind);
        r.Enabled = a.enabled != 0;
        r.State = a.state;
        r.Reason = a.reason;
        r.GameCode = a.game_code;
        r.Item = a.item;
        r.ForItem = a.for_item;
        if (a.item_name) r.ItemName = a.item_name;
        if (a.for_item_name) r.ForItemName = a.for_item_name;
        if (a.name) r.Name = a.name;
        r.Amount = a.amount;
        r.AtMarket = a.price_mode == PSDK_EXCHANGE_PRICE_MARKET;
        r.Price = static_cast<double>(a.price_micro) / 1e6;
        r.Percent = static_cast<double>(a.percent_micro) / 1e6;
        r.MinPrice = static_cast<double>(a.min_micro) / 1e6;
        r.MaxPrice = static_cast<double>(a.max_micro) / 1e6;
        r.Total = a.total;
        r.Counted = a.counted;
        r.Traded = a.traded;
        r.UnitsToday = a.units_today;
        r.LimitPerDay = a.limit_per_day;
        return r;
    }
};

struct ExchangeOrder {
    uint32_t Id = 0;                         // for this session; PlacedAt and the items name an order for good
    uint64_t PlacedAt = 0;                   // unix seconds
    uint32_t Selling = 0, Buying = 0;
    std::string SellingName, BuyingName;     // English
    uint32_t SellingTotal = 0, SellingLeft = 0;
    uint32_t BuyingTotal = 0, BuyingReceived = 0;
    uint32_t RatioBuying = 0, RatioSelling = 0;     // the order's price
    uint32_t MarketBuying = 0, MarketSelling = 0;   // the market's with it; 0 : 0 for none
    uint64_t Gold = 0;
    int32_t  State = PSDK_EXCHANGE_ORDER_OPEN;      // PSDK_EXCHANGE_ORDER_*
    int32_t  Owner = PSDK_EXCHANGE_OWNER_BY_HAND;   // PSDK_EXCHANGE_OWNER_*
    uint32_t RuleId = 0;
    bool     InLeague = true;

    static ExchangeOrder FromAbi(const ExchangeOrderAbi& a) {
        ExchangeOrder o;
        o.Id = a.order_id;
        o.PlacedAt = a.placed_at;
        o.Selling = a.selling;
        o.Buying = a.buying;
        if (a.selling_name) o.SellingName = a.selling_name;
        if (a.buying_name) o.BuyingName = a.buying_name;
        o.SellingTotal = a.selling_total;
        o.SellingLeft = a.selling_left;
        o.BuyingTotal = a.buying_total;
        o.BuyingReceived = a.buying_received;
        o.RatioBuying = a.ratio_buying;
        o.RatioSelling = a.ratio_selling;
        o.MarketBuying = a.market_buying;
        o.MarketSelling = a.market_selling;
        o.Gold = a.gold;
        o.State = a.state;
        o.Owner = a.owner;
        o.RuleId = a.rule_id;
        o.InLeague = a.in_league != 0;
        return o;
    }
};

struct ExchangeStatus {
    ExchangeResult Available = ExchangeResult::Unsupported;   // Ok, or why nothing can be read
    ExchangeResult CanStart  = ExchangeResult::Unsupported;   // what Start() would answer now
    bool Permission = false;      // the user allows your plugin to trade; only he can change it
    bool HeldByUser = false;
    bool OwnRun = false;          // you asked for a run and it still stands
    int  OwnRules = 0, MaxOwnRules = 0;
    int32_t RunState  = PSDK_EXCHANGE_RUN_STOPPED;   // PSDK_EXCHANGE_RUN_*
    int32_t StartedBy = PSDK_EXCHANGE_BY_NOBODY;     // PSDK_EXCHANGE_BY_*
    int32_t LastStop  = PSDK_EXCHANGE_STOP_NONE;     // PSDK_EXCHANGE_STOP_*
    int32_t Reason    = PSDK_EXCHANGE_WHY_NONE;      // PSDK_EXCHANGE_WHY_*
    bool PackagesMode = false;
    bool OrdersKnown = false;
    int  Slots = 0, SlotsFree = -1;
    uint64_t GoldToday = 0;
    int64_t  Gold = -1;
    uint64_t Revision = 0;        // moves with everything the calls answer: compare it instead of the lists
    std::string Plugins;          // the plugins that asked for the run
    std::string StateText;        // the program's own words, in its language
    std::string LastStopText;
    bool Running() const { return RunState != PSDK_EXCHANGE_RUN_STOPPED; }
};

// Answer: Ok, or why the list is empty.
struct ExchangeOrderList {
    ExchangeResult Result = ExchangeResult::Unsupported;
    uint64_t Revision = 0;
    std::vector<ExchangeOrder> Orders;
};
struct ExchangeRuleList {
    ExchangeResult Result = ExchangeResult::Unsupported;
    uint64_t Revision = 0;
    std::vector<ExchangeRule> Rules;   // the user's, then yours
};

// The program's Currency Exchange (desktop 430+), reached as ctx()->Exchange, from any thread. Reading needs a key with
// trade. Trading also needs the user's permission for your plugin, a switch in its tab that is off until he sets it and
// that shows once your plugin asked GetStatus(): show GetStatus().Permission in your settings and tell him where it is.
// Never ask in a loop: Start answers why not, and GetStatus().CanStart says when it would work. Your rules live until
// their total is traded or your plugin is turned off, which the program also does by itself while it cannot confirm the
// licence (a longer loss of the connection). After OnEnable add only the rest: GetRule still answers for your last
// rules, and Total - Counted is what is left. A restart of the program forgets them, so save what must outlive it. The
// user's own options (gold reserve and daily limit, the guard against a price far from the market, protected cells while
// trade runs, stash tabs, slots) hold for them too, and only he answers a refusal of the game or his own Close early.
class ExchangeService {
    const HostAbi* m_host = nullptr;
    void*          m_plugin_token = nullptr;

    // A decimal as the host counts it, or a value no field takes.
    static int64_t Micro(double value) {
        return value >= -1e12 && value <= 1e12 ? static_cast<int64_t>(value < 0 ? value * 1e6 - 0.5 : value * 1e6 + 0.5) : INT64_MIN;
    }
    static ExchangeRuleRequestAbi ToAbi(const ExchangeRuleRequest& rule) {
        ExchangeRuleRequestAbi a{};
        a.size_bytes = sizeof(a);
        a.kind = static_cast<int32_t>(rule.Kind);
        a.item = rule.Item;
        a.for_item = rule.ForItem;
        a.amount = rule.Amount;
        a.enabled = rule.Enabled ? 1 : 0;
        a.total = rule.Total;
        a.price_mode = rule.AtMarket ? PSDK_EXCHANGE_PRICE_MARKET : PSDK_EXCHANGE_PRICE_EXACT;
        a.price_micro = Micro(rule.Price);
        a.percent_micro = Micro(rule.Percent);
        a.min_micro = Micro(rule.MinPrice);
        a.max_micro = Micro(rule.MaxPrice);
        return a;
    }
    template <size_t N>
    static std::string Text(char (&buf)[N]) {
        buf[N - 1] = '\0';
        return buf;
    }

public:
    void Init(const HostAbi* host, void* token) {
        m_host         = host;
        m_plugin_token = token;
    }

    // The host has the exchange for plugins (all ten calls).
    bool IsSupported() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, stop_exchange) + sizeof(m_host->stop_exchange) &&
               m_host->get_exchange_status && m_host->enumerate_exchange_orders && m_host->enumerate_exchange_rules &&
               m_host->get_exchange_rule && m_host->find_exchange_item && m_host->add_exchange_rule &&
               m_host->update_exchange_rule && m_host->remove_exchange_rule && m_host->start_exchange && m_host->stop_exchange;
    }

    ExchangeStatus GetStatus() const {
        ExchangeStatus s;
        if (!IsSupported()) return s;
        ExchangeStatusAbi a{};
        a.size_bytes = sizeof(a);
        s.Available = static_cast<ExchangeResult>(m_host->get_exchange_status(m_plugin_token, &a));
        s.CanStart = static_cast<ExchangeResult>(a.can_start != 0 ? a.can_start : PSDK_EXCHANGE_FAILED);
        s.Permission = a.permission != 0;
        s.HeldByUser = a.held_by_user != 0;
        s.OwnRun = a.own_run != 0;
        s.OwnRules = a.own_rules;
        s.MaxOwnRules = a.max_own_rules;
        if (s.Available != ExchangeResult::Ok) return s;
        s.RunState = a.run_state;
        s.StartedBy = a.started_by;
        s.LastStop = a.last_stop;
        s.Reason = a.reason;
        s.PackagesMode = a.packages_mode != 0;
        s.OrdersKnown = a.orders_known != 0;
        s.Slots = a.slots;
        s.SlotsFree = a.slots_free;
        s.GoldToday = a.gold_today;
        s.Gold = a.gold;
        s.Revision = a.revision;
        s.Plugins = Text(a.plugins);
        s.StateText = Text(a.state_text);
        s.LastStopText = Text(a.last_stop_text);
        return s;
    }

    // The account's orders as the game listed them last, by hand and of other rules too.
    ExchangeOrderList GetOrders() const {
        ExchangeOrderList list;
        if (!IsSupported()) return list;
        const int32_t rc = m_host->enumerate_exchange_orders(m_plugin_token,
            [](const ExchangeOrderAbi* o, void* ud) -> int32_t {
                if (o) static_cast<std::vector<ExchangeOrder>*>(ud)->push_back(ExchangeOrder::FromAbi(*o));
                return 1;
            }, &list.Orders, &list.Revision);
        list.Result = rc < 0 ? static_cast<ExchangeResult>(rc) : ExchangeResult::Ok;
        return list;
    }

    // The user's rules and yours, with what each one does now. Never another plugin's.
    ExchangeRuleList GetRules() const {
        ExchangeRuleList list;
        if (!IsSupported()) return list;
        const int32_t rc = m_host->enumerate_exchange_rules(m_plugin_token,
            [](const ExchangeRuleAbi* r, void* ud) -> int32_t {
                if (r) static_cast<std::vector<ExchangeRule>*>(ud)->push_back(ExchangeRule::FromAbi(*r));
                return 1;
            }, &list.Rules, &list.Revision);
        list.Result = rc < 0 ? static_cast<ExchangeResult>(rc) : ExchangeResult::Ok;
        return list;
    }

    // One of your rules, also after it ended (your last 16): State says how, Traded how far it came.
    ExchangeResult GetRule(uint32_t ruleId, ExchangeRule& out) const {
        if (!IsSupported()) return ExchangeResult::Unsupported;
        ExchangeRuleAbi a{};
        a.size_bytes = sizeof(a);
        const auto result = static_cast<ExchangeResult>(m_host->get_exchange_rule(m_plugin_token, ruleId, &a));
        if (result == ExchangeResult::Ok) out = ExchangeRule::FromAbi(a);
        return result;
    }

    // The item's number by its metadata path (the best way: the path of an item you read) or by its name, English or as
    // the game shows it. 0 when the exchange does not list it.
    uint32_t FindItem(const std::string& pathOrName) const {
        uint32_t hash = 0;
        return IsSupported() && m_host->find_exchange_item(pathOrName.c_str(), &hash) == PSDK_EXCHANGE_OK ? hash : 0;
    }

    // Adds a rule of your own; its id into *ruleId on Ok. It works in every run of the user's, and in yours.
    ExchangeResult AddRule(const ExchangeRuleRequest& rule, uint32_t* ruleId = nullptr) const {
        if (ruleId) *ruleId = 0;
        if (!IsSupported()) return ExchangeResult::Unsupported;
        const ExchangeRuleRequestAbi a = ToAbi(rule);
        uint32_t id = 0;
        const auto result = static_cast<ExchangeResult>(m_host->add_exchange_rule(m_plugin_token, &a, &id));
        if (ruleId) *ruleId = id;
        return result;
    }
    // Price, amount, total and the switch: another item or the other direction is another rule.
    ExchangeResult UpdateRule(uint32_t ruleId, const ExchangeRuleRequest& rule) const {
        if (!IsSupported()) return ExchangeResult::Unsupported;
        const ExchangeRuleRequestAbi a = ToAbi(rule);
        return static_cast<ExchangeResult>(m_host->update_exchange_rule(m_plugin_token, ruleId, &a));
    }
    ExchangeResult RemoveRule(uint32_t ruleId) const {
        return IsSupported() ? static_cast<ExchangeResult>(m_host->remove_exchange_rule(m_plugin_token, ruleId)) : ExchangeResult::Unsupported;
    }

    // Asks for a run. Ok when one is on or about to begin, or the reason why not. It never signs an account in.
    ExchangeResult Start() const {
        return IsSupported() ? static_cast<ExchangeResult>(m_host->start_exchange(m_plugin_token)) : ExchangeResult::Unsupported;
    }
    // You want no run any more. The user's own run goes on, with your rules in it: remove or switch them off to stop them.
    ExchangeResult Stop() const {
        return IsSupported() ? static_cast<ExchangeResult>(m_host->stop_exchange(m_plugin_token)) : ExchangeResult::Unsupported;
    }
};

// The game client's language as the host knows it (LanguageService::GameLanguage).
struct GameLanguageInfo {
    std::string gameCode = "en";       // Languages.dat code: "en", "fr", "de", "pt-BR", "ru", "th",
                                       // "zh-TW", "zh-CN", "es", "ko-KR", "ja-JP"
    std::string csdName  = "English";  // .csd block name: the `language` of Inventory.FormatStatLocalized
    uint64_t    revision = 0;          // moves only when the game language changes
    bool        known    = false;      // false on an older host (English assumed)
};

// Languages (desktop 371+), reached as ctx()->Lang: the program's UI language (your own
// texts follow it), the game client's language (game text you match or show follows it), the
// host's shared kit texts, revisions of the game data the host installs, and the game's own
// UI strings. Every call works on an older host too: English, 0 or "".
class LanguageService {
    const HostAbi* m_host = nullptr;

    bool HasUiLanguage() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_ui_language) + sizeof(m_host->get_ui_language) &&
               m_host->get_ui_language;
    }
    bool HasGameLanguage() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_game_language) + sizeof(m_host->get_game_language) &&
               m_host->get_game_language;
    }
    bool HasHostText() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_host_text) + sizeof(m_host->get_host_text) &&
               m_host->get_host_text;
    }
    bool HasGameDataRevision() const {
        return m_host &&
               m_host->size_bytes >= offsetof(HostAbi, get_game_data_revision) + sizeof(m_host->get_game_data_revision) &&
               m_host->get_game_data_revision;
    }
    bool HasGameString() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_game_string) + sizeof(m_host->get_game_string) &&
               m_host->get_game_string;
    }

public:
    void Init(const HostAbi* host) { m_host = host; }

    // The host answers languages, kit texts and game-data revisions (desktop 371+).
    bool IsSupported() const {
        return HasUiLanguage() && HasGameLanguage() && HasHostText() && HasGameDataRevision();
    }

    // The program's UI language, a program code ("en", "pt_BR", "ru", "th", "de", "fr", "es",
    // "ja", "ko", "zh_TW"); "en" on an older host. *revision (when given) moves every time the
    // host loads a language: reload your texts when it moves. 0 on an older host.
    std::string UiLanguage(uint64_t* revision = nullptr) const {
        if (revision) *revision = 0;
        if (!HasUiLanguage()) return "en";
        char code[32] = {};
        uint64_t rev = 0;
        const int32_t n = m_host->get_ui_language(code, static_cast<int32_t>(sizeof(code)), &rev);
        if (revision) *revision = rev;
        return (n > 0 && n < static_cast<int32_t>(sizeof(code))) ? std::string(code, static_cast<size_t>(n))
                                                                  : std::string("en");
    }

    // The game client's language (Settings -> General "Game language", else detected); English
    // with known == false on an older host.
    GameLanguageInfo GameLanguage() const {
        GameLanguageInfo info;
        if (!HasGameLanguage()) return info;
        char code[32] = {};
        char csd[64] = {};
        uint64_t rev = 0;
        if (m_host->get_game_language(code, static_cast<int32_t>(sizeof(code)), csd,
                                      static_cast<int32_t>(sizeof(csd)), &rev) != 1)
            return info;
        code[sizeof(code) - 1] = '\0';
        csd[sizeof(csd) - 1] = '\0';
        if (!code[0] || !csd[0]) return info;
        info.gameCode = code;
        info.csdName  = csd;
        info.revision = rev;
        info.known    = true;
        return info;
    }

    // The host's own text for a "plugin_kit_*" key in the UI language (PluginUi.h's shared
    // labels); "" for any other key, an unknown key, or on an older host.
    std::string HostText(const char* key) const {
        if (!key || !HasHostText()) return {};
        char buf[1024] = {};
        const int32_t n = m_host->get_host_text(key, buf, static_cast<int32_t>(sizeof(buf)));
        return (n > 0 && n < static_cast<int32_t>(sizeof(buf))) ? std::string(buf, static_cast<size_t>(n))
                                                                 : std::string();
    }

    // The generation of a game-data group the host installs (PSDK_GAMEDATA_GROUP_*): reload what
    // you derived from it when it moves. 0 = no data yet, an unknown group, or an older host.
    uint64_t GameDataRevision(int32_t group) const {
        return HasGameDataRevision() ? m_host->get_game_data_revision(group) : 0;
    }

    // The game's own UI text (ClientStrings) for `id` in the language of gameCode (a
    // Languages.dat code or alt code; nullptr or "" = the current game language), as the game
    // shows it; "" when unknown or on an older host.
    std::string GameString(const char* id, const char* gameCode = nullptr) const {
        if (!id || !HasGameString()) return {};
        char buf[4096];
        buf[0] = '\0';
        const int32_t n = m_host->get_game_string(id, gameCode, buf, static_cast<int32_t>(sizeof(buf)));
        return (n > 0 && n < static_cast<int32_t>(sizeof(buf))) ? std::string(buf, static_cast<size_t>(n))
                                                                : std::string();
    }
};

// The utility belt: life/mana flasks and charms in slot order (empty =>
// Valid==false). Reached as ctx()->Flasks.
class FlasksService {
    const FlasksServiceAbi* m_abi = nullptr;
    const HostAbi*          m_host = nullptr;
public:
    void Init(const FlasksServiceAbi* abi, const HostAbi* host) {
        m_abi  = abi;
        m_host = host;
    }

    std::optional<Flask> GetFlask(int32_t slot) const {
        if (!m_abi || !m_abi->get_flask) return std::nullopt;
        FlaskAbi a{};
        if (!m_abi->get_flask(slot, &a)) return std::nullopt;
        return Flask::FromAbi(a, m_host);
    }

    std::optional<Charm> GetCharm(int32_t slot) const {
        if (!m_abi || !m_abi->get_charm) return std::nullopt;
        CharmAbi a{};
        if (!m_abi->get_charm(slot, &a)) return std::nullopt;
        return Charm::FromAbi(a, m_host);
    }

    std::vector<Flask> AllFlasks() const {
        std::vector<Flask> out;
        if (!m_abi || !m_abi->enumerate_flasks) return out;
        struct Ctx { std::vector<Flask>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_flasks(
            [](const FlaskAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(Flask::FromAbi(*a, p->host));
                return 1;
            },
            &c);
        return out;
    }

    std::vector<Charm> AllCharms() const {
        std::vector<Charm> out;
        if (!m_abi || !m_abi->enumerate_charms) return out;
        struct Ctx { std::vector<Charm>* out; const HostAbi* host; };
        Ctx c{ &out, m_host };
        m_abi->enumerate_charms(
            [](const CharmAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                p->out->push_back(Charm::FromAbi(*a, p->host));
                return 1;
            },
            &c);
        return out;
    }

    int32_t FlaskSlotCount() const {
        return (m_abi && m_abi->flask_slot_count) ? m_abi->flask_slot_count() : 0;
    }
    int32_t CharmSlotCount() const {
        return (m_abi && m_abi->charm_slot_count) ? m_abi->charm_slot_count() : 0;
    }
};

// Item prices from the host PriceService. Reached as ctx()->Prices.
struct PriceResult { bool found=false; float chaos=0, divine=0, exalt=0; std::string category; std::string iconPath; };
struct PriceRates  { float divineInChaos=0, exaltedInChaos=0; };
struct PriceStatus { bool loaded=false; int totalItems=0;
                     float divineInChaos=0, exaltedInChaos=0;
                     int catsOk=0, catsPending=0, catsFailed=0; };

// Where the prices come from. Unknown: an older host, or a source this header does not know.
enum class PriceSource : int32_t {
    Unknown   = PSDK_PRICE_SOURCE_UNKNOWN,
    PoeNinja  = PSDK_PRICE_SOURCE_POE_NINJA,
    Poe2Scout = PSDK_PRICE_SOURCE_POE2SCOUT,
};
// The source's own name, the same in every language; "" for Unknown.
inline const char* PriceSourceName(PriceSource source) {
    return source == PriceSource::PoeNinja ? "poe.ninja" : source == PriceSource::Poe2Scout ? "poe2scout" : "";
}
struct PriceOrigin { PriceSource source=PriceSource::Unknown; std::string league; };

class PricesService {
    const PricesServiceAbi* m_abi = nullptr;
    const HostAbi*          m_host = nullptr;

    // The host's cached icon file of a priced name, an absolute UTF-8 path; "" when it has none. A path
    // Windows opens (under MAX_PATH UTF-16 units) takes up to three bytes per unit.
    std::string IconPath(const char* name) const {
        if (!m_host || !m_host->lookup_price_icon) return {};
        char path[MAX_PATH * 3 + 1];
        path[0] = '\0';
        return m_host->lookup_price_icon(name, path, static_cast<int32_t>(sizeof(path))) ? std::string(path) : std::string();
    }

public:
    void Init(const PricesServiceAbi* abi, const HostAbi* host) { m_abi = abi; m_host = host; }

    PriceResult LookupPrice(const std::string& name) const {
        PriceResult r;
        if (!m_abi || !m_abi->lookup_price) return r;
        PriceResultAbi a{};
        if (m_abi->lookup_price(name.c_str(), &a)) {
            r.found = a.found != 0; r.chaos = a.chaos; r.divine = a.divine; r.exalt = a.exalt;
            r.category = a.category;
            r.iconPath = IconPath(name.c_str());
        }
        return r;
    }
    PriceRates GetRates() const {
        PriceRates r;
        if (m_abi && m_abi->get_rates) m_abi->get_rates(&r.divineInChaos, &r.exaltedInChaos);
        return r;
    }
    // The host prices items by identity (desktop 371+).
    bool CanLookupByItem() const {
        return m_host &&
               m_host->size_bytes >= offsetof(HostAbi, lookup_price_by_item) + sizeof(m_host->lookup_price_by_item) &&
               m_host->lookup_price_by_item;
    }

    // The price of an item by its identity (rarity, unique name, base item path), never by the
    // localized name the game shows: works in every game language. `item` is an item entity
    // address (an inventory item, or the entity of a WorldItem on the ground). *englishName
    // (when given) gets the English name the price was looked up by ("" when the item could not
    // be read, or on an older host: use LookupPrice by name there).
    PriceResult LookupPriceByItem(uintptr_t item, std::string* englishName = nullptr) const {
        PriceResult r;
        if (englishName) englishName->clear();
        if (!CanLookupByItem()) return r;
        PriceResultAbi a{};
        char name[256] = {};
        const int32_t rc = m_host->lookup_price_by_item(item, &a, name, static_cast<int32_t>(sizeof(name)));
        if (rc < 0) return r;
        name[sizeof(name) - 1] = '\0';
        if (englishName) *englishName = name;
        if (rc == 1 && a.found) {
            a.category[sizeof(a.category) - 1] = '\0';
            r.found = true; r.chaos = a.chaos; r.divine = a.divine; r.exalt = a.exalt;
            r.category = a.category;
            if (name[0]) r.iconPath = IconPath(name);
        }
        return r;
    }

    // The host tells the league and the source of its prices (desktop 429+).
    bool HasOrigin() const {
        return m_host && m_host->size_bytes >= offsetof(HostAbi, get_prices_origin) + sizeof(m_host->get_prices_origin) &&
               m_host->get_prices_origin;
    }

    // The league and the source of the loaded prices; while nothing is loaded, the selected ones. The
    // source can differ from the selected one: when that site does not answer, the other one's prices are
    // loaded. league is the exact name the source gives it ("HC Conquerors of Wraeclast"), "" while none
    // is known. Unknown and "" on an older host. Ask again when GetRevision() changes, not on every frame.
    PriceOrigin GetOrigin() const {
        PriceOrigin origin;
        if (!HasOrigin()) return origin;
        char league[256] = {};
        const int32_t source = m_host->get_prices_origin(league, static_cast<int32_t>(sizeof(league)));
        league[sizeof(league) - 1] = '\0';
        origin.league = league;
        if (source == PSDK_PRICE_SOURCE_POE_NINJA || source == PSDK_PRICE_SOURCE_POE2SCOUT)
            origin.source = static_cast<PriceSource>(source);
        return origin;
    }

    uint64_t GetRevision() const {
        if (!m_host || m_host->size_bytes < offsetof(HostAbi, get_prices_revision) + sizeof(m_host->get_prices_revision))
            return 0;
        return m_host->get_prices_revision ? m_host->get_prices_revision() : 0;
    }
    PriceStatus GetStatus() const {
        PriceStatus s;
        if (m_abi && m_abi->get_status) {
            PriceStatusAbi a{};
            m_abi->get_status(&a);
            s.loaded = a.loaded != 0; s.totalItems = a.total_items;
            s.divineInChaos = a.divine_in_chaos; s.exaltedInChaos = a.exalted_in_chaos;
            s.catsOk = a.cats_ok; s.catsPending = a.cats_pending; s.catsFailed = a.cats_failed;
        }
        return s;
    }
};

// One Runeshape device resolved by the host RuneshapeResolver.
struct Runeshape {
    uint64_t    entityId    = 0;
    uint32_t    color       = 0;
    bool        isUnique    = false;
    int         holeCount   = 0;
    std::string anchorName;
    int         rewardCount = 0;
    int         bestIndex   = -1;
    std::vector<int> propagatingSlots;  // slot(s) whose rune propagates
    // Best recipe-combination weight at this station (the user's per-rune weights, Radar -> RuneShape
    // tab; 0 when none are configured).
    int         comboWeight = 0;
    // Expedition2Runes row index of the anchor rune (-1 = anchor-less unique station) and its slot
    // (0-based).
    int         anchorRuneIdx = -1;
    int         anchorPos     = 0;
    // Collected or broken/unavailable: the host hides it on the radar, overlays should gray it out.
    bool        completed     = false;
    // Per-slot rune indices of the best-priced recipe (of the best weight when none has a price); -1 =
    // empty slot. Empty vector = unknown: show just the anchor rune in its slot.
    std::vector<int> bestRunes;
};

// One reward slot for a Runeshape device.
struct RuneshapeReward {
    std::string name;
    int         count      = 0;
    float       unitChaos  = 0.f;
    float       totalChaos = 0.f;
    bool        priced     = false;
    std::string propagatingRunes;            // rune(s) at the propagating slot(s): "Power" / "Cold, Time"; "" if none
    int         propagatingCount   = 0;
    bool        propagatingHasRare = false;  // any propagating rune is rare ("purple")
    int         comboWeight        = 0;      // sum of the user's per-rune weights over this recipe's slots
    int         recipeSize         = 0;      // rune slots in this recipe
};

// Runeshape devices and their rewards. Reached as ctx()->Runeshape.
class RuneshapeService {
    const RuneshapeServiceAbi* m_abi  = nullptr;
public:
    void Init(const RuneshapeServiceAbi* abi, const HostAbi*) {
        m_abi = abi;
    }

    std::vector<Runeshape> Runeshapes() const {
        std::vector<Runeshape> out;
        if (!m_abi || !m_abi->enumerate_runeshapes) return out;
        struct Ctx { std::vector<Runeshape>* out; };
        Ctx c{ &out };
        m_abi->enumerate_runeshapes(
            [](const RuneshapeAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                Runeshape r;
                r.entityId   = a->entity_id;
                r.color      = a->color;
                r.isUnique   = a->is_unique != 0;
                r.holeCount  = a->hole_count;
                r.anchorName = a->anchor_name;  // NUL-terminated char buffer
                r.rewardCount = a->reward_count;
                r.bestIndex  = a->best_index;
                for (int i = 0; i < a->propagating_slot_count && i < 4; ++i)
                    r.propagatingSlots.push_back(a->propagating_slots[i]);
                r.comboWeight   = a->combo_weight;
                r.anchorRuneIdx = a->anchor_rune_idx;
                r.anchorPos     = a->anchor_pos;
                r.completed     = a->completed != 0;
                for (int i = 0; i < a->best_rune_count && i < 12; ++i)
                    r.bestRunes.push_back(a->best_runes[i]);
                p->out->push_back(std::move(r));
                return 1;
            },
            &c);
        return out;
    }

    std::vector<RuneshapeReward> Rewards(uint64_t entityId) const {
        std::vector<RuneshapeReward> out;
        if (!m_abi || !m_abi->enumerate_rewards) return out;
        struct Ctx { std::vector<RuneshapeReward>* out; };
        Ctx c{ &out };
        m_abi->enumerate_rewards(entityId,
            [](const RuneshapeRewardAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                RuneshapeReward r;
                r.name       = a->name;  // NUL-terminated char buffer
                r.count      = a->count;
                r.unitChaos  = a->unit_chaos;
                r.totalChaos = a->total_chaos;
                r.priced     = a->priced != 0;
                r.propagatingRunes   = a->propagating_runes;  // NUL-terminated
                r.propagatingCount   = a->propagating_count;
                r.propagatingHasRare = a->propagating_has_rare != 0;
                r.comboWeight        = a->combo_weight;
                r.recipeSize         = a->recipe_size;
                p->out->push_back(std::move(r));
                return 1;
            },
            &c);
        return out;
    }
};

// Live endgame-atlas panel data. PsdkAtlasNodeDetail says what each detail bit costs per node: ask only
// for the bits a hot path needs.

// One atlas node (owned view of AtlasNodeAbi). Grid coords are stable per map; the node ADDRESSES change
// every frame.
struct AtlasNode {
    int         gridX = 0;
    int         gridY = 0;
    uintptr_t   uiAddress    = 0;   // node UI widget (Ui.ComputeScreenRect target)
    uintptr_t   extraAddress = 0;   // per-node data record
    uint32_t    marker   = 0;       // Record detail: Rite line-map type up to PoE2 0.5; 0 on every node since 1.0
    uint32_t    flags    = 0;       // Record detail: raw type / icon byte, no progress flags (use mapState)
    int         biome    = 0;       // UiState detail: EndGameMapBiomes _rid
    int         mapState = 0;       // UiState detail: & 3 = 0 closed, 1 open, 2 failed (entered, not completed), 3 completed
    std::string name;               // Name detail: display name ("" unresolved)
};

// One per-anchor adjacency entry (the Rite "conn table"). Slot order is preserved: the reward function's
// neighbour rank derives from it.
struct AtlasConnection {
    int x = 0, y = 0;                             // anchor map grid
    std::vector<std::pair<int, int>> neighbors;   // linked grids (up to 5)
};

struct AtlasGridPoint { int x = 0, y = 0; };
// One RAW weight row; keys repeat across rows: sum them.
struct AtlasWeight    { int key = 0; int value = 0; };

// Reached as ctx()->Atlas.
class AtlasService {
    const AtlasServiceAbi* m_abi  = nullptr;
public:
    void Init(const AtlasServiceAbi* abi, const HostAbi*) {
        m_abi = abi;
    }

    // Atlas panel address; 0 = panel absent (not in game / UI not built).
    uintptr_t GetPanel() const {
        return (m_abi && m_abi->get_panel) ? m_abi->get_panel() : 0;
    }

    // All atlas nodes. detail = PSDK_ATLAS_NODE_* bits; the default skips the expensive names: resolve
    // those lazily with GetNodeName().
    std::vector<AtlasNode> Nodes(
            int detail = PSDK_ATLAS_NODE_RECORD | PSDK_ATLAS_NODE_UISTATE) const {
        std::vector<AtlasNode> out;
        if (!m_abi || !m_abi->enumerate_nodes) return out;
        struct Ctx { std::vector<AtlasNode>* out; };
        Ctx c{ &out };
        m_abi->enumerate_nodes(static_cast<int32_t>(detail),
            [](const AtlasNodeAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                AtlasNode n;
                n.gridX        = a->grid_x;
                n.gridY        = a->grid_y;
                n.uiAddress    = a->ui_addr;
                n.extraAddress = a->extra_addr;
                n.marker       = a->marker;
                n.flags        = a->flags;
                n.biome        = a->biome;
                n.mapState     = a->map_state;
                n.name         = a->name;  // NUL-terminated char buffer
                p->out->push_back(std::move(n));
                return 1;
            },
            &c);
        return out;
    }

    // The per-anchor adjacency table of the loaded atlas region (it grows and shrinks with the view).
    std::vector<AtlasConnection> Connections() const {
        std::vector<AtlasConnection> out;
        if (!m_abi || !m_abi->enumerate_connections) return out;
        struct Ctx { std::vector<AtlasConnection>* out; };
        Ctx c{ &out };
        m_abi->enumerate_connections(
            [](const AtlasConnAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                AtlasConnection e;
                e.x = a->key_x;
                e.y = a->key_y;
                int n = a->neighbor_count;
                if (n > 5) n = 5;
                e.neighbors.reserve(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i)
                    e.neighbors.emplace_back(a->neighbor_x[i], a->neighbor_y[i]);
                p->out->push_back(std::move(e));
                return 1;
            },
            &c);
        return out;
    }

    // which = 1 -> B: the picked anchors, in pick order. which = 0 -> A: with a Rite line active
    // (GetLineSeed() != 0) the line's maps the game offers, else the valid targets of an item's
    // "Select N maps" view.
    std::vector<AtlasGridPoint> Selection(int which) const {
        std::vector<AtlasGridPoint> out;
        if (!m_abi || !m_abi->get_selection) return out;
        struct Ctx { std::vector<AtlasGridPoint>* out; };
        Ctx c{ &out };
        m_abi->get_selection(static_cast<int32_t>(which),
            [](const AtlasGridAbi* g, void* ud) -> int32_t {
                static_cast<Ctx*>(ud)->out->push_back(AtlasGridPoint{ g->x, g->y });
                return 1;
            },
            &c);
        return out;
    }

    // Rite reward-selection seed; 0 = no Rite line / panel absent.
    uint32_t GetLineSeed() const {
        uint32_t seed = 0;
        if (m_abi && m_abi->get_line_seed) m_abi->get_line_seed(&seed);
        return seed;
    }

    // Raw eligibility-weight rows; the keys are runtime stat keys and move with the game build.
    std::vector<AtlasWeight> Weights() const {
        std::vector<AtlasWeight> out;
        if (!m_abi || !m_abi->enumerate_weights) return out;
        struct Ctx { std::vector<AtlasWeight>* out; };
        Ctx c{ &out };
        m_abi->enumerate_weights(
            [](const AtlasWeightAbi* w, void* ud) -> int32_t {
                static_cast<Ctx*>(ud)->out->push_back(AtlasWeight{ w->key, w->value });
                return 1;
            },
            &c);
        return out;
    }

    // Display name for a node's uiAddress ("" when unresolved).
    std::string GetNodeName(uintptr_t uiAddress) const {
        if (!m_abi || !m_abi->get_node_name) return {};
        char buf[128] = {};
        int32_t n = m_abi->get_node_name(uiAddress, buf,
                                         static_cast<int32_t>(sizeof(buf)));
        return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : std::string();
    }
};

// The Trial of the Sekhemas floor map plus the StateMachine flags trial objects need. The graph calls
// take the trial panel's UI address: GetPanel() answers the host's, or find it yourself with ProbeFloor.

// Floor header: the per-run state plus the per-layer room counts of the static graph.
struct SekhemaFloor {
    bool      valid = false;
    uintptr_t floorData  = 0;        // resolved FloorData base (change signal)
    int       layerCount = 0;
    std::vector<int>     roomCounts; // rooms per layer
    std::vector<uint8_t> choices;    // per-layer chosen room index; 0xFF = none
    uint8_t   counter = 0;           // (counter & 7) = choices made
};

// One room of the static floor graph (immutable for a whole floor).
struct SekhemaRoom {
    int layer = 0;
    int index = 0;                   // room index within its layer
    std::vector<int> connections;    // room indices in the NEXT layer
};

// One resolved content FK pair. Dispatch on tablePath and use only the string that table has
// (SanctumRooms -> rowId, SanctumPersistentEffects -> rowName): the other may hold noise.
struct SekhemaContentFk {
    uintptr_t   rowAddress   = 0;    // DAT row object (identity/change signal)
    uintptr_t   tableAddress = 0;    // DAT table object
    std::string tablePath;           // in-memory .dat table path
    std::string rowId;               // row Id (e.g. "Caverns_Arena_03")
    std::string rowName;             // localized display name
};

// One content entry: which (layer, room) it decorates + its FK pairs. The target is delivered as read:
// check it against the graph before joining.
struct SekhemaContentEntry {
    int layer = 0;
    int roomIndex = 0;
    std::vector<SekhemaContentFk> fks;   // up to 3
};

// Reached as ctx()->Sekhema.
class SekhemaService {
    const SekhemaServiceAbi* m_abi  = nullptr;
public:
    void Init(const SekhemaServiceAbi* abi, const HostAbi*) {
        m_abi = abi;
    }

    // The trial panel the host finds while a floor is loaded; 0 = none / controller UI / not in game.
    uintptr_t GetPanel() const {
        return (m_abi && m_abi->get_panel) ? m_abi->get_panel() : 0;
    }

    // Cheap probe for your own search of the UI tree: the layer count when uiAddress carries a trial
    // floor, else 0.
    int ProbeFloor(uintptr_t uiAddress) const {
        return (m_abi && m_abi->probe_floor)
            ? static_cast<int>(m_abi->probe_floor(uiAddress)) : 0;
    }

    // Floor header; {valid=false} when no FloorData resolves from the panel.
    SekhemaFloor GetFloor(uintptr_t panelAddress) const {
        SekhemaFloor out;
        if (!m_abi || !m_abi->get_floor) return out;
        SekhemaFloorAbi abi{};
        if (!m_abi->get_floor(panelAddress, &abi) || !abi.valid) return out;
        out.valid      = true;
        out.floorData  = abi.floor_data;
        out.layerCount = abi.layer_count;
        int n = abi.layer_count;
        if (n < 0) n = 0;
        if (n > 64) n = 64;
        out.roomCounts.reserve(static_cast<size_t>(n));
        out.choices.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            out.roomCounts.push_back(abi.room_counts[i]);
            out.choices.push_back(abi.choices[i]);
        }
        out.counter = abi.counter;
        return out;
    }

    // Every room of the static floor graph, in (layer, index) order.
    std::vector<SekhemaRoom> Rooms(uintptr_t panelAddress) const {
        std::vector<SekhemaRoom> out;
        if (!m_abi || !m_abi->enumerate_rooms) return out;
        struct Ctx { std::vector<SekhemaRoom>* out; };
        Ctx c{ &out };
        m_abi->enumerate_rooms(panelAddress,
            [](const SekhemaRoomAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                SekhemaRoom r;
                r.layer = a->layer;
                r.index = a->index;
                int n = a->connection_count;
                if (n > 16) n = 16;
                r.connections.reserve(static_cast<size_t>(n > 0 ? n : 0));
                for (int i = 0; i < n; ++i)
                    r.connections.push_back(a->connections[i]);
                p->out->push_back(std::move(r));
                return 1;
            },
            &c);
        return out;
    }

    // Every content entry, FK rows resolved to id/name strings.
    std::vector<SekhemaContentEntry> Content(uintptr_t panelAddress) const {
        std::vector<SekhemaContentEntry> out;
        if (!m_abi || !m_abi->enumerate_content) return out;
        struct Ctx { std::vector<SekhemaContentEntry>* out; };
        Ctx c{ &out };
        m_abi->enumerate_content(panelAddress,
            [](const SekhemaContentAbi* a, void* ud) -> int32_t {
                auto* p = static_cast<Ctx*>(ud);
                SekhemaContentEntry e;
                e.layer = a->layer;
                e.roomIndex = a->room_index;
                int n = a->fk_count;
                if (n > 3) n = 3;
                e.fks.reserve(static_cast<size_t>(n > 0 ? n : 0));
                for (int i = 0; i < n; ++i) {
                    SekhemaContentFk fk;
                    fk.rowAddress   = a->fks[i].row_addr;
                    fk.tableAddress = a->fks[i].table_addr;
                    fk.tablePath    = a->fks[i].table_path;  // NUL-terminated
                    fk.rowId        = a->fks[i].row_id;
                    fk.rowName      = a->fks[i].row_name;
                    e.fks.push_back(std::move(fk));
                }
                p->out->push_back(std::move(e));
                return 1;
            },
            &c);
        return out;
    }

    // StateMachine used/collected/closed flag: 1 = used, 0 = active,
    // -1 = unreadable (null component / host not attached).
    int GetRoomUsedFlag(uintptr_t stateMachineAddress) const {
        if (!m_abi || !m_abi->get_room_used_flag) return -1;
        int32_t used = 0;
        if (!m_abi->get_room_used_flag(stateMachineAddress, &used)) return -1;
        return used ? 1 : 0;
    }

    // One shared-state VALUE by its place among the define_shared_state entries (door open/activate
    // states). False when out of range or unreadable.
    bool GetStateMachineValue(uintptr_t stateMachineAddress, int index,
                              uint64_t& outValue) const {
        outValue = 0;
        if (!m_abi || !m_abi->get_state_machine_value) return false;
        return m_abi->get_state_machine_value(stateMachineAddress,
                                              static_cast<int32_t>(index),
                                              &outValue) != 0;
    }

    // The element's localized text, the same field as Ui.GetText but cut at 255 bytes: prefer GetText.
    std::string GetUiStringId(uintptr_t uiAddress) const {
        if (!m_abi || !m_abi->get_ui_string_id) return {};
        char buf[256] = {};
        int32_t n = m_abi->get_ui_string_id(uiAddress, buf,
                                            static_cast<int32_t>(sizeof(buf)));
        return (n > 0) ? std::string(buf, static_cast<size_t>(n)) : std::string();
    }
};

// Bundles the host services plus the ImGui/D3D handles. Accessed via Plugin::ctx().
struct Context {
    GameService       Game;
    EntitiesService   Entities;
    ComponentsService Components;
    InventoryService  Inventory;
    UiService         Ui;
    RenderService     Render;
    TerrainService    Terrain;
    MemoryService     Memory;
    LogService        Log;
    EventsService     Events;
    OverlayService    Overlay;
    FlasksService     Flasks;
    PricesService     Prices;
    RuneshapeService  Runeshape;
    AtlasService      Atlas;
    SekhemaService    Sekhema;
    GamepadService    Gamepad;      // desktop 366+: Gamepad.IsSupported()
    LanguageService   Lang;         // desktop 371+: Lang.IsSupported(); English on an older host
    ExchangeService   Exchange;     // desktop 430+: Exchange.IsSupported()
    void* ImGuiContext = nullptr;
    void* D3DDevice    = nullptr;
};

}

// Wires the host ABI into a plugin instance; emitted in your DLL when PLUGIN_EXPORTS is defined. The
// host calls it, never you.
extern "C" PLUGIN_API void PluginSDK_AttachHost(
    PluginSDK::Plugin* p, const HostAbi* abi, const char* directory);

// The host binds your ImGui context before every DrawUI and DrawSettings call (desktop 366+): with
// Settings -> "Separate menu window" the two run in DIFFERENT ImGui contexts, DrawUI in the in-game
// overlay's, DrawSettings in the menu window's. Emitted by POEFIXER_PLUGIN_INFO (it needs imgui.h): it
// sets ctx()->ImGuiContext and makes that context current in your own ImGui copy. Never call it
// yourself; keep binding ctx()->ImGuiContext at your own entry points too.
extern "C" PLUGIN_API void PluginSDK_BindImGui(PluginSDK::Plugin* p, void* imguiContext);
// Writes ctx()->ImGuiContext for PluginSDK_BindImGui (the field is private to Plugin).
inline void PluginSDK_SetImGuiContextField(PluginSDK::Plugin* p, void* imguiContext);

namespace PluginSDK {

// Base class for every plugin. The host owns the instance (created by your CreatePlugin): never delete
// it yourself.
class Plugin {
public:
    virtual ~Plugin() = default;

    // Required: a unique, stable plugin name.
    virtual const char* GetName() const = 0;

    // Enabled (arg = the game is already attached). Acquire resources / load config.
    virtual void OnEnable(bool ) {}

    // Disabled or unloaded. Release resources and persist state.
    virtual void OnDisable() {}

    // Draw your controls inside the host's plugin-settings window.
    virtual void DrawSettings() {}

    // Draw every frame (overlay + windows). Set ImGui's context from
    // ctx()->ImGuiContext first; gate work on ctx()->Game.IsInGame() as needed.
    virtual void DrawUI() {}

    // Persist configuration. Called about once a minute while the plugin is on, before OnDisable, and at
    // shutdown.
    virtual void SaveSettings() {}

    // Return true if DrawUI renders an in-game overlay (vs. windows only).
    virtual bool WantsOverlay() const { return false; }

    // The SDK version this plugin was compiled against. The host does not call it: it reads
    // PluginInfoAbi::sdk_version (POEFIXER_PLUGIN_INFO) before CreatePlugin.
    int GetSDKVersion() const { return PLUGIN_SDK_VERSION; }

protected:

    const Context* ctx() const { return &m_ctx; }

    // This plugin's folder as UTF-8. Prefer DirectoryPath() for a Unicode-safe
    // path when loading/saving files next to the DLL.
    const char* Directory() const { return m_directory.c_str(); }

    std::filesystem::path DirectoryPath() const {
        if (m_directory.empty()) return {};
        int needed = ::MultiByteToWideChar(
            CP_UTF8, 0, m_directory.c_str(),
            static_cast<int>(m_directory.size()), nullptr, 0);
        if (needed <= 0) return {};
        std::wstring wide(static_cast<size_t>(needed), L'\0');
        ::MultiByteToWideChar(
            CP_UTF8, 0, m_directory.c_str(),
            static_cast<int>(m_directory.size()),
            wide.data(), needed);
        return std::filesystem::path(wide);
    }

    // False when the host is too old for this SDK: every service is inert then.
    bool HostCompatible() const { return m_host_compatible; }

private:
    friend void ::PluginSDK_AttachHost(Plugin*, const HostAbi*, const char*);
    friend void ::PluginSDK_SetImGuiContextField(Plugin*, void*);

    Context     m_ctx{};

    std::string m_directory;
    bool        m_host_compatible = false;
};

}

inline void PluginSDK_AttachHost(PluginSDK::Plugin* p,
                                 const HostAbi*  abi,
                                 const char*        directory) {
    if (!p) return;
    p->m_directory = directory ? directory : "";
    p->m_host_compatible =
        (abi != nullptr
         && abi->version == PLUGIN_SDK_VERSION
         // Everything before get_prices_revision is required, the tail from it on is optional.
         && abi->size_bytes >= offsetof(HostAbi, get_prices_revision));
    if (!p->m_host_compatible) return;

    p->m_ctx.Game      .Init(&abi->game,       abi);
    p->m_ctx.Entities  .Init(&abi->entities,   abi);
    p->m_ctx.Components.Init(&abi->components, abi);
    p->m_ctx.Inventory .Init(&abi->inventory,  abi);
    p->m_ctx.Ui        .Init(&abi->ui,         abi);
    p->m_ctx.Render    .Init(&abi->render,     abi);
    p->m_ctx.Terrain   .Init(&abi->terrain,    abi);
    p->m_ctx.Memory    .Init(&abi->memory,     abi);
    p->m_ctx.Log       .Init(&abi->log,        abi);
    p->m_ctx.Events    .Init(&abi->events,     abi);
    p->m_ctx.Overlay   .Init(&abi->overlay,    abi, p);
    p->m_ctx.Flasks    .Init(&abi->flasks,     abi);
    p->m_ctx.Prices    .Init(&abi->prices,     abi);
    p->m_ctx.Runeshape .Init(&abi->runeshape,  abi);
    p->m_ctx.Atlas     .Init(&abi->atlas,      abi);
    p->m_ctx.Sekhema   .Init(&abi->sekhema,    abi);
    p->m_ctx.Gamepad   .Init(abi, p);
    p->m_ctx.Lang      .Init(abi);
    p->m_ctx.Exchange  .Init(abi, p);
    p->m_ctx.ImGuiContext = abi->imgui_context;
    p->m_ctx.D3DDevice    = abi->d3d_device;
    // The plugin's lang/ folder and the host's UI language (PluginI18n.h): English until the
    // host tells its language (the next bind or Tr call), and on an older host.
    ::PluginSDK::I18n::Detail::Attach(abi, directory);
}

inline void PluginSDK_SetImGuiContextField(PluginSDK::Plugin* p, void* imguiContext) {
    if (p) p->m_ctx.ImGuiContext = imguiContext;
}
