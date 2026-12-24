#pragma once
// GroundWatch.h — what is picked up from the ground during a stash visit.
//
// While a stash is open, or was a moment ago, an item new in the backpack came out of the stash or from
// the ground. A drop near the player that is gone at the next look was picked up. Looked at only during
// a visit, so ordinary farming pays nothing for it.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class GroundWatch {
public:
    using Clock = std::chrono::steady_clock;

    void Look(const PluginSDK::Context& ctx) {
        const auto snap = ctx.Game.GetSnapshot(PluginSDK::EntityType::Item);
        if (!snap.IsAttached || snap.State != PluginSDK::GameState::InGame) return;
        const auto now = Clock::now();
        const auto nameless = [&](uint32_t id) {
            const auto it = m_nameless.find(id);
            return it != m_nameless.end() && now < it->second;
        };
        std::unordered_set<uint32_t> present;
        std::vector<std::pair<float, const PluginSDK::Entity*>> unknown;
        for (const auto& entity : snap.Entities) {
            if (entity.EntitySubtype != PluginSDK::EntitySubtype::WorldItem || entity.Address == 0) continue;
            present.insert(entity.Id);
            if (m_drops.contains(entity.Id) || nameless(entity.Id)) continue;
            const float x = entity.GridPositionX - snap.Player.GridPositionX;
            const float y = entity.GridPositionY - snap.Player.GridPositionY;
            if (x * x + y * y <= kReach * kReach) unknown.emplace_back(x * x + y * y, &entity);
        }
        for (auto it = m_drops.begin(); it != m_drops.end();) {
            if (present.contains(it->first)) { ++it; continue; }
            m_picked.push_back({it->second.name, it->second.count, now});
            it = m_drops.erase(it);
        }
        // A name costs a few reads of the game: the nearest first, some at each look.
        std::sort(unknown.begin(), unknown.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (unknown.size() > kNamesPerLook) unknown.resize(kNamesPerLook);
        for (const auto& [distance, entity] : unknown) {
            // Named as LootScanner names the backpack's items.
            std::string name = ctx.Inventory.ReadItemUniqueName(entity->Address);
            if (name.empty()) name = ctx.Inventory.ReadItemBaseTypeName(entity->Address);
            if (name.empty()) {   // still loading, or it has none: it must not keep the others waiting
                m_nameless[entity->Id] = now + std::chrono::milliseconds(1000);
                continue;
            }
            m_drops[entity->Id] = {std::move(name), (std::max)(1, ctx.Inventory.ReadItemStackCount(entity->Address))};
        }
    }

    // How many items called `name`, up to `limit`, were picked up since the backpack read at `since`.
    // Each pickup answers once.
    int Take(const std::string& name, int limit, Clock::time_point since) {
        int taken = 0;
        for (auto& pickup : m_picked) {
            if (pickup.name != name || pickup.at + kOnItsWay < since) continue;
            const int part = (std::min)(limit - taken, pickup.count);
            pickup.count -= part;
            taken += part;
        }
        return taken;
    }

    void Clear() { m_drops.clear(); m_nameless.clear(); m_picked.clear(); }

private:
    static constexpr float  kReach = 80.0f;          // grid units: what can be picked up within moments
    static constexpr size_t kNamesPerLook = 8;
    // A drop can vanish a moment before the item shows in the backpack, with a read between the two.
    static constexpr auto   kOnItsWay = std::chrono::milliseconds(300);

    struct Drop { std::string name; int count = 0; };
    struct Pickup { std::string name; int count = 0; Clock::time_point at{}; };
    std::unordered_map<uint32_t, Drop> m_drops;   // by entity id
    std::unordered_map<uint32_t, Clock::time_point> m_nameless;   // ... asked again at that time
    std::vector<Pickup> m_picked;
};
