#include "LootScanner.h"
#include "LootDiff.h"
#include <unordered_set>
#include <algorithm>

using Clock = std::chrono::steady_clock;

static constexpr int kBackpackId = 1;    // "MainInventory1"
static constexpr int kHandId     = 13;   // "Cursor1": the item held on the cursor

Backpack LootScanner::BuildSnapshot(const PluginSDK::Inventory& inv) {
    Backpack snap;
    std::unordered_set<uintptr_t> seen;
    if (m_ctx) m_quotes.Sync(m_expectedAreaCounter, m_ctx->Prices.GetRevision());
    for (const auto& item : inv.Items) {
        if (item.Address == 0) continue;
        if (!seen.insert(item.Address).second) continue;
        std::string name;
        if (!item.UniqueName.empty())        name = item.UniqueName;
        else if (!item.BaseTypeName.empty()) name = item.BaseTypeName;
        else continue;
        int stack  = (item.StackCount > 1) ? item.StackCount : 1;
        auto& s = snap[name];
        s.name         = name;
        s.uniqueName   = item.UniqueName;
        s.baseTypeName = item.BaseTypeName;
        s.stackCount  += stack;
        if (s.chaosEach == 0.0f && m_prices) {
            auto p = m_prices->LookupItem(item.Address, name, &m_quotes);
            // Asked only about a price of a unique category: OwnsUniquePrice can cost a read of the game,
            // which currency, runes and gems never need.
            if (p.found && PriceProvider::IsUniqueCategory(p.category) && !OwnsUniquePrice(item, p.pricedBy))
                p.found = false;
            if (p.found) {
                s.chaosEach = p.chaos;
                s.iconPath  = p.iconPath;  // only with a kept price: a white base must not show the unique's icon
            }
        }
    }
    return snap;
}

// Whether a unique-category price belongs to this item. item.UniqueName alone never tells: the
// host fills it from the item's Words, which an identified rare has too (its random two-word name),
// and a rare Sapphire called "Oblivion Hope" must not get the price of a unique jewel.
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

// A read asks the host for a targeted scan and looks every 30 ms for its result. One read a second, or at
// once after RequestNow.
//   - It waits for a scan completed after its own request (another plugin's can be older) and asks again
//     when none came: the host keeps one waiting request, and another plugin's full scan takes its place.
//     A full scan does not tell what the cursor holds, nor the backpack while no panel shows it.
//   - How long it waits before asking again (m_patience) follows the host's own pace: on a slow one every
//     needless request is another long scan.
//   - After a second any backpack scan not read yet will do: the host refuses plugin scans while its own
//     automation runs, and scans by itself then.
//   - A cursor that does not answer for three seconds is taken to hold what it held before.
bool LootScanner::RequestAndRead(Backpack& out) {
    const auto now = Clock::now();
    if (m_step == Step::Idle) {
        if (!ReadDue()) return false;
        m_requestNow = false;
        m_lastScan = now;
        Request(m_watchHand && !m_handKnown ? Step::HandBefore : Step::Backpack, now);
        return false;
    }
    if (now - m_lastLook < std::chrono::milliseconds(30)) return false;
    m_lastLook = now;
    const bool backpack = m_step == Step::Backpack;
    const bool overdue = now - m_requestedAt >= std::chrono::milliseconds(backpack ? 1000 : 3000);
    Backpack snap;
    uint64_t stamp = 0;
    bool read = ReadPublished(backpack ? kBackpackId : kHandId, snap, backpack, &stamp);
    // The scan published already is older than the request. One under way when the request was made is
    // published after it, and still older.
    const bool older = read && stamp != 0 && (stamp == m_stampAtRequest ||
        SpanOf(stamp, m_requestedAt, now).to + std::chrono::milliseconds(1) <= m_requestedAt);
    if (older && !(backpack && overdue)) read = false;
    if (!read) {
        if (backpack || !overdue) {
            if (now - m_askedAt >= m_patience) Ask(now);
            return false;
        }
        snap = m_hand;
    }
    if (backpack) {
        m_lastConsumedStamp = stamp;
        m_read = SpanOf(stamp, older ? m_read.from : m_requestedAt, now);
        if (!older) m_patience = std::clamp<Clock::duration>(2 * (now - m_read.from), kPatience, std::chrono::milliseconds(1000));
        m_backpack = std::move(snap);
        if (m_watchHand) { Request(Step::HandAfter, now); return false; }
    } else {
        const bool settled = m_step == Step::HandAfter && SnapshotStable(snap, m_hand);
        m_hand = std::move(snap);
        m_handKnown = true;
        if (!settled) { Request(Step::Backpack, now); return false; }
    }
    m_step = Step::Idle;
    out = std::move(m_backpack);
    for (const auto& [name, item] : m_hand) {
        const auto [entry, added] = out.try_emplace(name, item);
        if (!added) entry->second.stackCount += item.stackCount;
    }
    return true;
}

void LootScanner::Request(Step step, Clock::time_point now) {
    m_step = step;
    m_requestedAt = m_lastLook = now;
    m_stampAtRequest = m_ctx ? m_ctx->Inventory.ReadSnapshot(step == Step::Backpack ? kBackpackId : kHandId).ScanStamp : 0;
    Ask(now);
}

void LootScanner::Ask(Clock::time_point now) {
    m_askedAt = now;
    if (m_ctx) m_ctx->Inventory.Scan(m_step == Step::Backpack ? kBackpackId : kHandId);
}

void LootScanner::WatchHand(bool on) {
    on = on && m_ctx && m_ctx->Inventory.ReadSnapshot(kHandId).Supported;
    if (on == m_watchHand) return;
    m_watchHand = on;
    m_handKnown = false;
    m_hand.clear();
    if (m_step != Step::Idle) RequestNow();
}

// The host stamps a scan with its start on the steady clock, in milliseconds. The SDK promises only that
// equal stamps mean one scan, so a stamp that is no recent time is not taken for one.
ReadSpan LootScanner::SpanOf(uint64_t stamp, Clock::time_point from, Clock::time_point now) const {
    const Clock::time_point at{std::chrono::milliseconds(stamp)};
    if (stamp != 0 && at <= now && now - at < std::chrono::seconds(10)) return {at, at};
    return {from, now};
}

bool LootScanner::ReadCurrent(Backpack& out, uint64_t* scanStamp) {
    return ReadPublished(kBackpackId, out, false, scanStamp);
}

bool LootScanner::ReadPublished(int id, Backpack& out, bool requireNew, uint64_t* scanStamp) {
    if (!m_ctx) return false;
    auto coherent = m_ctx->Inventory.ReadSnapshot(id);
    std::vector<PluginSDK::Inventory> legacy;
    const PluginSDK::Inventory* player = nullptr;
    if (coherent.Supported) {
        if (!coherent.Ready || coherent.ScanStamp == 0 ||
            !m_hasExpectedArea || coherent.AreaChangeCounter != m_expectedAreaCounter ||
            (requireNew && coherent.ScanStamp == m_lastConsumedStamp)) return false;
        player = &coherent.Value;
    } else {
        // An older host tells neither the area nor the scan, nor whether the items were read at all: a
        // backpack with items is accepted, an empty one never.
        legacy = m_ctx->Inventory.GetAll();
        for (const auto& inv : legacy)
            if (inv.InventoryId == id) { player = &inv; break; }
        if (!player || player->Items.empty()) return false;
    }
    // No dimensions: the inventory is not loaded. Grid.Valid is not asked: it tells whether the panel is
    // visible, and a closed backpack counts, too.
    if (!player || !player->Address || player->TotalBoxesX <= 0 || player->TotalBoxesY <= 0 ||
        player->TotalBoxesX > 1024 || player->TotalBoxesY > 1024 ||
        static_cast<int64_t>(player->TotalBoxesX) * player->TotalBoxesY > 65536) return false;
    out = BuildSnapshot(*player);
    if (!coherent.Supported && out.empty()) return false;
    if (scanStamp) *scanStamp = coherent.Supported ? coherent.ScanStamp : 0;
    return true;
}
