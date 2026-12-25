#pragma once
// Hiveblood, gold and the Atziri beacons, read about six times a second on the render thread.
//
// The first two are values of the host. The beacon counter (the "N/60" entries of the temple) is a text of
// the game's UI, found by its marker in a bounded search of the UI tree that is spread over many ticks.
// Never by a fixed path of child indices: a game patch moves the panel, and the counter dies silently.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>

class ResourceReaders {
public:
    // cached: not read this time, the last total read.
    struct HbState { bool ok = false; int32_t total = 0; bool cached = false; };
    struct ItState { bool ok = false; int cur = 0; int max = 0; };
    struct GdState { bool ok = false; int total = 0; bool cached = false; };

    // Once per frame. allowBeaconSearch: false in towns and hideouts, which are to cost no search; a
    // counter found before is still read there. areaCounter: a new area is searched at once.
    void Tick(const PluginSDK::Context* ctx, bool allowBeaconSearch, uint64_t areaCounter);
    HbState Hiveblood() const { return m_hb; }
    ItState Incursion() const { return m_it; }  // the Atziri beacons
    GdState Gold()      const { return m_gd; }

    // Accepts only the whole text "<<incursion_temple_tokens>> N/60". Public for the tests.
    static bool ParseBeaconText(const std::string& text, int& cur, int& maxv);

private:
    void ReadHiveblood(const PluginSDK::Context* ctx);
    void ReadGold(const PluginSDK::Context* ctx);
    void ReadBeacons(const PluginSDK::Context* ctx, bool allowSearch);
    void ResetSearch();
    void FoundNothing(std::chrono::steady_clock::time_point now);

    HbState m_hb;
    ItState m_it;
    GdState m_gd;

    uintptr_t m_itElement = 0;   // the counter's UI element; 0 = not found

    // The search under way, breadth first.
    std::deque<std::pair<uintptr_t, int>> m_bfsQueue;
    int  m_bfsVisited = 0;
    bool m_bfsActive  = false;

    std::chrono::steady_clock::time_point m_lastTick{};
    // No new search before this: the rest after one without a hit grows within an area.
    std::chrono::steady_clock::time_point m_nextBeaconSearch{};
    std::chrono::milliseconds m_beaconRest{};
    uint64_t m_areaCounter = 0;
    bool m_primed = false;
};
