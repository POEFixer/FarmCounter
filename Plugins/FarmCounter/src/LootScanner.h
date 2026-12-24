#pragma once
// LootScanner.h — targeted inventory Scan(1) request/read + snapshot build.
//
// THE FIX: we request ctx()->Inventory.Scan(1) (targeted, player main inventory
// id 1) rather than Scan(-1). Post host "update 251" a full -1 scan is skipped by
// the host when no inventory panel is visible (visibility gate), so loot stopped
// accruing with the backpack closed. A targeted id-1 scan ("id >= 0 always read")
// bypasses the gate and is also cheaper (one inventory vs. ~15).
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "FarmTypes.h"
#include "PriceProvider.h"
#include "StashWatch.h"
#include <unordered_map>
#include <string>
#include <chrono>

class LootScanner {
public:
    void SetContext(const PluginSDK::Context* ctx, PriceProvider* prices) { m_ctx = ctx; m_prices = prices; }
    void SetAreaCounter(uint64_t counter) { m_expectedAreaCounter = counter; m_hasExpectedArea = true; }
    // Drop any in-flight read phase (call on zone change / new session). The
    // throttle timestamp is intentionally NOT reset: a stale m_lastScan only ever
    // lets the next request fire sooner, and the baseline-settle gate (1500ms) and
    // resume path both live in FarmTracker, so timing is unaffected.
    void ResetTiming(uint64_t baselineStamp = 0) {
        m_step = Step::Idle;
        m_handKnown = false;
        if (baselineStamp != 0) m_lastConsumedStamp = baselineStamp;
    }
    // Read the latest published, usable backpack without requesting a refresh.
    // This is the observable inventory boundary for an in-map session reset.
    // A peek does not consume the token: a failed session transaction must not
    // hide that scan from the old session. Adopt it through ResetTiming on commit.
    bool ReadCurrent(std::unordered_map<std::string, InvSnapshot>& out, uint64_t* scanStamp = nullptr);
    // A supporting host must provide a distinct completed-scan token. Retained
    // data from a suppressed/coalesced scan request cannot count as a second read.
    bool RequestAndRead(std::unordered_map<std::string, InvSnapshot>& out);
    // The next RequestAndRead asks for a fresh backpack without waiting for its turn.
    void RequestNow() { m_step = Step::Idle; m_requestNow = true; }
    // When the backpack was as the last RequestAndRead shows it.
    const ReadSpan& LastRead() const { return m_read; }
    // Count the item held on the cursor with the backpack, from the next read on. It is read before and
    // after the backpack and has to be the same both times, so an item on its way between them is never
    // missed or counted twice.
    void WatchHand(bool on);
    bool WatchesHand() const { return m_watchHand; }
    bool HandHeld() const { return !m_hand.empty(); }

private:
    std::unordered_map<std::string, InvSnapshot> BuildSnapshot(const PluginSDK::Inventory& inv);
    bool OwnsUniquePrice(const PluginSDK::InventoryItem& item, const std::string& pricedBy) const;
    enum class Step { Idle, HandBefore, Backpack, HandAfter };
    void Request(Step step, std::chrono::steady_clock::time_point now);
    void Ask(std::chrono::steady_clock::time_point now);
    bool ReadPublished(int id, std::unordered_map<std::string, InvSnapshot>& out, bool requireNew, uint64_t* scanStamp);
    ReadSpan SpanOf(uint64_t stamp, std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point now) const;
    const PluginSDK::Context* m_ctx = nullptr;
    PriceProvider* m_prices = nullptr;
    ItemQuoteCache m_quotes;   // the host's by-item price answers for this area and price revision
    std::chrono::steady_clock::time_point m_lastScan{};     // the start of the last read
    std::chrono::steady_clock::time_point m_requestedAt{};  // ... of its current step
    std::chrono::steady_clock::time_point m_askedAt{};      // ... and its last try
    std::chrono::steady_clock::time_point m_lastLook{};
    static constexpr std::chrono::steady_clock::duration kPatience = std::chrono::milliseconds(130);
    std::chrono::steady_clock::duration m_patience = kPatience;   // how long to wait before asking again
    ReadSpan m_read;
    Step m_step = Step::Idle;
    bool m_requestNow = false;
    bool m_watchHand = false;
    bool m_handKnown = false;
    std::unordered_map<std::string, InvSnapshot> m_backpack;   // read, waiting for the hand's second look
    std::unordered_map<std::string, InvSnapshot> m_hand;
    uint64_t m_stampAtRequest = 0;   // what was already published when the step's request was made
    uint64_t m_lastConsumedStamp = 0;
    uint64_t m_expectedAreaCounter = 0;
    bool m_hasExpectedArea = false;
};
