#include "LootScanner.h"
#include <unordered_set>
#include <algorithm>

using Clock = std::chrono::steady_clock;

// Build a name->InvSnapshot map from the player backpack. Ported from the old
// monolith's BuildSnapshot (FarmCounter.cpp:1686-1717); the price block now goes
// through PriceProvider::LookupItem (the core price service by item identity, by
// name on an older host, + local custom prices) instead of the deleted in-plugin
// price DB + custom map.
std::unordered_map<std::string, InvSnapshot>
LootScanner::BuildSnapshot(const PluginSDK::Inventory& inv) {
    std::unordered_map<std::string, InvSnapshot> snap;
    std::unordered_set<uintptr_t> seen;
    // The host's by-item answers are kept for the area and the price revision (ItemQuoteCache).
    if (m_ctx) m_quotes.Sync(m_expectedAreaCounter, m_ctx->Prices.GetRevision());
    for (const auto& item : inv.Items) {
        if (item.Address == 0) continue;
        if (!seen.insert(item.Address).second) continue;
        std::string name;
        if (!item.UniqueName.empty())        name = item.UniqueName;
        else if (!item.BaseTypeName.empty()) name = item.BaseTypeName;
        else continue;
        int stack  = (item.StackCount > 1) ? item.StackCount : 1;
        int rarity = std::clamp(item.Rarity, 0, 3);
        auto& s = snap[name];
        s.name         = name;
        s.uniqueName   = item.UniqueName;
        s.baseTypeName = item.BaseTypeName;
        s.stackCount  += stack;
        s.rarity       = rarity;
        if (s.chaosEach == 0.0f && m_prices) {
            // By the item's identity on a 371+ host (works in every game language), else by name.
            auto p = m_prices->LookupItem(item.Address, name, &m_quotes);
            // The host price DB aliases each base type to the most expensive
            // unique on that base (e.g. "Utility Belt" -> Mageblood, "Sapphire"
            // -> Voices). Such a unique-category price is valid ONLY for an
            // actually-Unique item; a Normal/Magic/Rare base sharing the type
            // would otherwise inherit it (OwnsUniquePrice). Asked only when a
            // unique-category price actually hit, so non-unique loot
            // (currency/runes/gems) never pays for a memory read.
            if (p.found && PriceProvider::IsUniqueCategory(p.category) && !OwnsUniquePrice(item, p.pricedBy))
                p.found = false;
            if (p.found) {
                s.chaosEach = p.chaos;
                s.iconPath  = p.iconPath;  // resolved by the same lookup (render does zero price lookups); only for a kept price so a white base never shows the unique's icon
            }
        }
    }
    return snap;
}

// Whether a unique-category price belongs to this item. item.UniqueName alone never tells: the
// host fills it from the item's Words, which an identified rare carries too (its random two-word
// name), so a rare Sapphire called "Oblivion Hope" was counted at the price of Voices.
bool LootScanner::OwnsUniquePrice(const PluginSDK::InventoryItem& item, const std::string& pricedBy) const {
    const bool named = !item.UniqueName.empty();
    // Priced by its identity: the host looks a unique up by its own name and a rare by its base
    // type, so a price found under another name than the item's own is another item's. No game read.
    if (named && !pricedBy.empty())
        return PriceProvider::ToLower(pricedBy) == PriceProvider::ToLower(item.UniqueName);
    // Priced by the shown name (an older host, or an item it could not read now), or an item
    // without a name of its own: its rarity decides (the snapshot's item.Rarity is always 0).
    const int rarity = (m_ctx && item.Address) ? m_ctx->Inventory.ReadItemRarity(item.Address) : 0;
    // A named item is never Normal: 0 means the rarity could not be read, and the price was
    // found under the item's own name.
    if (named && rarity == 0) return true;
    return rarity == 3;
}

// Two-phase targeted scan: phase 1 issues the request (Scan(1)) and arms m_pending;
// phase 2 (>= 50ms later, then every 50ms) reads the result and builds the snapshot.
// A request a second, or at once after RequestNow. Phase 2 waits for a scan completed
// after the request: the host's reader can take longer than 50ms, and another plugin's
// scan can be older than the request. After 400ms any scan not read yet will do (the
// host holds plugin scans back while its own automation runs, and scans by itself).
bool LootScanner::RequestAndRead(std::unordered_map<std::string, InvSnapshot>& out) {
    auto now = Clock::now();
    constexpr int interval = 1000;
    if (!m_pending) {
        if (!m_requestNow && now - m_lastScan < std::chrono::milliseconds(interval)) return false;
        m_requestNow = false;
        if (m_ctx) {
            m_stampAtRequest = m_ctx->Inventory.ReadSnapshot(1).ScanStamp;
            m_ctx->Inventory.Scan(1);
        }
        m_lastScan = m_lastTry = now;
        m_pending  = true;
        return false;
    }
    if (now - m_lastTry < std::chrono::milliseconds(50)) return false;
    m_lastTry = now;
    const bool late = now - m_lastScan >= std::chrono::milliseconds(400);
    uint64_t stamp = 0;
    if (!ReadPublished(out, true, late ? 0 : m_stampAtRequest, &stamp)) {
        if (now - m_lastScan >= std::chrono::milliseconds(interval)) m_pending = false;
        return false;
    }
    m_pending = false;
    m_lastConsumedStamp = stamp;
    if (stamp == 0 || stamp != m_stampAtRequest) m_readFrom = m_lastScan;   // else older: the bound stays
    return true;
}

bool LootScanner::ReadCurrent(std::unordered_map<std::string, InvSnapshot>& out, uint64_t* scanStamp) {
    return ReadPublished(out, false, 0, scanStamp);
}

bool LootScanner::ReadPublished(std::unordered_map<std::string, InvSnapshot>& out, bool requireNew, uint64_t refusedStamp, uint64_t* scanStamp) {
    if (!m_ctx) return false;
    auto coherent = m_ctx->Inventory.ReadSnapshot(1);
    std::vector<PluginSDK::Inventory> legacy;
    const PluginSDK::Inventory* player = nullptr;
    if (coherent.Supported) {
        if (!coherent.Ready || coherent.ScanStamp == 0 ||
            !m_hasExpectedArea || coherent.AreaChangeCounter != m_expectedAreaCounter ||
            coherent.ScanStamp == refusedStamp ||
            (requireNew && coherent.ScanStamp == m_lastConsumedStamp)) return false;
        player = &coherent.Value;
    } else {
        // Old hosts do not expose ItemsRead/current-area/completed-scan identity.
        // Retain their nonempty compatibility, but never certify ambiguous empty
        // metadata as a baseline. No separate readiness/GetAll race on new hosts.
        legacy = m_ctx->Inventory.GetAll();
        for (const auto& inv : legacy)
            if (inv.InventoryId == 1) { player = &inv; break; }
        if (!player || player->Items.empty()) return false;
    }
    // Zero dimensions describe unloaded inventories. Grid.Valid describes panel
    // visibility and must not gate a closed backpack. The coherent host producer
    // additionally verifies actual items were read for this published area.
    if (!player || !player->Address || player->TotalBoxesX <= 0 || player->TotalBoxesY <= 0 ||
        player->TotalBoxesX > 1024 || player->TotalBoxesY > 1024 ||
        static_cast<int64_t>(player->TotalBoxesX) * player->TotalBoxesY > 65536) return false;
    out = BuildSnapshot(*player);
    if (!coherent.Supported && out.empty()) return false;
    if (scanStamp) *scanStamp = coherent.Supported ? coherent.ScanStamp : 0;
    return true;
}
