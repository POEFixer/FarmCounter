#pragma once
// What is loot between two backpack reads: pure functions, std-only.
#include "FarmTypes.h"
#include <algorithm>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

inline int CountOf(const Backpack& backpack, const std::string& name) {
    const auto it = backpack.find(name);
    return it == backpack.end() ? 0 : it->second.stackCount;
}

inline std::vector<LootEntry> DiffLoot(
    const Backpack& baseline,
    const Backpack& current,
    const std::vector<LootEntry>& carryover)
{
    std::unordered_map<std::string, LootEntry> merged;
    for (const auto& e : carryover) merged[e.name] = e;

    std::unordered_set<std::string> allNames;
    for (const auto& kv : current)  allNames.insert(kv.first);
    for (const auto& kv : baseline) allNames.insert(kv.first);

    for (const auto& name : allNames) {
        int curStack = 0, baseStack = 0;
        float chaosEach = 0.0f;
        std::string iconPath;
        auto curIt  = current.find(name);
        auto baseIt = baseline.find(name);
        if (curIt != current.end())  { curStack = curIt->second.stackCount;  chaosEach = curIt->second.chaosEach;  iconPath = curIt->second.iconPath; }
        if (baseIt != baseline.end()){ baseStack = baseIt->second.stackCount; if (chaosEach==0.0f) chaosEach = baseIt->second.chaosEach; if (iconPath.empty()) iconPath = baseIt->second.iconPath; }
        int diff = curStack - baseStack;
        auto slotIt = merged.find(name);
        // An unchanged item of an earlier visit goes on: it may have been recorded without a price or an
        // icon while the prices were loading, and gets them from these reads.
        if (diff == 0 && slotIt == merged.end()) continue;
        LootEntry& slot = (slotIt != merged.end()) ? slotIt->second : merged[name];
        slot.name = name; slot.stackCount += diff;
        if (slot.chaosEach == 0.0f) slot.chaosEach = chaosEach;
        if (slot.iconPath.empty()) slot.iconPath = iconPath;
    }

    std::vector<LootEntry> out;
    for (const auto& kv : merged) if (kv.second.stackCount != 0) out.push_back(kv.second);
    return out;
}

// Items moved between the backpack and a stash are no loot: what changed from `previous` to `current`
// shifts the baseline, so DiffLoot reports the same loot before and after the move. A baseline count
// may go below zero (loot put into the stash): the loot stays, at the price its entry keeps here.
// pickedUp(name, change) answers how many of an item came from the ground meanwhile: those stay loot. Of
// items added (change > 0) no more than that; when some left the backpack any number can have come.
template <class PickedUp>
inline void AbsorbMove(Backpack& baseline, const Backpack& previous, const Backpack& current, PickedUp pickedUp) {
    auto shift = [&](const std::string& name, const InvSnapshot& item, int count) {
        if (count == 0) return;
        count -= pickedUp(name, count);
        if (count == 0) return;
        const auto [entry, added] = baseline.try_emplace(name, item);
        InvSnapshot& base = entry->second;
        if (added) base.stackCount = 0;
        base.stackCount += count;
        if (base.chaosEach == 0.0f) base.chaosEach = item.chaosEach;
        if (base.iconPath.empty()) base.iconPath = item.iconPath;
    };
    for (const auto& [name, item] : current) shift(name, item, item.stackCount - CountOf(previous, name));
    for (const auto& [name, item] : previous)
        if (!current.contains(name)) shift(name, item, -item.stackCount);
}

// Whether two reads hold the same items in the same numbers. The game fills the backpack's list only by and
// by after an area change (10 to 15 s), so a read can show a part of it. A new map's baseline is therefore
// locked by two equal reads in a row: items listed later would count as loot.
inline bool SnapshotStable(const Backpack& a, const Backpack& b) {
    if (a.size() != b.size()) return false;
    for (const auto& kv : a) {
        auto it = b.find(kv.first);
        if (it == b.end() || it->second.stackCount != kv.second.stackCount) return false;
    }
    return true;
}

// Whether `now` shows everything that was `carried` into the area. While it does not, the game is still
// filling its list, or the missing items were put away after `carried` was read.
inline bool ShowsAll(const Backpack& now, const Backpack& carried) {
    return std::ranges::all_of(carried, [&](const auto& entry) { return CountOf(now, entry.first) >= entry.second.stackCount; });
}

// Whether `now` shows more of what was carried in than the read before it: the list was still filling.
inline bool ShowsMore(const Backpack& now, const Backpack& before, const Backpack& carried) {
    return std::ranges::any_of(carried, [&](const auto& entry) {
        return (std::min)(CountOf(now, entry.first), entry.second.stackCount) > CountOf(before, entry.first);
    });
}

// The backpack a run goes on from when its map is entered again. `away` was read outside the map, where
// nothing is loot; `entered` right after the return, before anybody can have picked anything up (null when
// no read came that soon). Whatever `now` holds beyond the result is loot of the run. An item of `away`
// that `now` is missing is neither lost nor found: the result has as many as `now`.
inline Backpack ResumeBaseline(const Backpack& away, const Backpack* entered, const Backpack& now) {
    Backpack base;
    if (entered) base = *entered;
    for (const auto& [name, item] : away) {
        const int count = CountOf(now, name);
        if (count == 0) base.erase(name);
        else if (count < item.stackCount) base[name] = now.at(name);
        else if (CountOf(base, name) < item.stackCount) base[name] = item;   // not listed yet at the entry
    }
    return base;
}

// What a run gained between its last read in the map and `after`, the first one behind the portal: only the
// items there are more of. A list the game is still filling can only show fewer.
inline std::vector<LootEntry> AddGains(const Backpack& last, const Backpack& after, const std::vector<LootEntry>& loot) {
    Backpack had, has;
    for (const auto& [name, item] : after) {
        const auto it = last.find(name);
        if (item.stackCount <= CountOf(last, name)) continue;
        has.emplace(name, item);
        if (it != last.end()) had.emplace(name, it->second);
    }
    return has.empty() ? loot : DiffLoot(had, has, loot);
}
