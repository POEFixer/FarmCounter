#pragma once
// Reads the backpack through the host's scans, with prices. The scan names the inventory it wants: a full
// scan, Scan(-1), reads no items of an inventory whose panel is not visible, so with it nothing would be
// counted while the backpack is closed. It also costs more.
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
    // Drops a read under way (another area, a new session). baselineStamp: the scan ReadCurrent showed and
    // the caller took over; it is not read again.
    void ResetTiming(uint64_t baselineStamp = 0) {
        m_step = Step::Idle;
        m_handKnown = false;
        if (baselineStamp != 0) m_lastConsumedStamp = baselineStamp;
    }
    // The newest published backpack, without asking for a new one: the boundary between two sessions in one
    // map. The scan is not used up, so the old session still gets it when the change of sessions fails.
    bool ReadCurrent(Backpack& out, uint64_t* scanStamp = nullptr);
    // Called every frame; true when a read is complete. The same scan never counts as two reads.
    bool RequestAndRead(Backpack& out);
    // The next RequestAndRead starts a read.
    bool ReadDue() const {
        return m_step == Step::Idle &&
            (m_requestNow || std::chrono::steady_clock::now() - m_lastScan >= kReadEvery);
    }
    // Starts a read with the next RequestAndRead, without waiting for its turn.
    void RequestNow() { m_step = Step::Idle; m_requestNow = true; }
    // When the backpack was as the last RequestAndRead shows it.
    const ReadSpan& LastRead() const { return m_read; }
    // Count the item held on the cursor with the backpack, from the next read on. It is read before and
    // after the backpack and has to be the same both times, so an item on its way between them is never
    // missed or counted twice.
    void WatchHand(bool on);
    bool HandHeld() const { return !m_hand.empty(); }

private:
    Backpack BuildSnapshot(const PluginSDK::Inventory& inv);
    bool OwnsUniquePrice(const PluginSDK::InventoryItem& item, const std::string& pricedBy) const;
    enum class Step { Idle, HandBefore, Backpack, HandAfter };
    void Request(Step step, std::chrono::steady_clock::time_point now);
    void Ask(std::chrono::steady_clock::time_point now);
    bool ReadPublished(int id, Backpack& out, bool requireNew, uint64_t* scanStamp);
    ReadSpan SpanOf(uint64_t stamp, std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point now) const;
    const PluginSDK::Context* m_ctx = nullptr;
    PriceProvider* m_prices = nullptr;
    ItemQuoteCache m_quotes;
    std::chrono::steady_clock::time_point m_lastScan{};     // the start of the last read
    std::chrono::steady_clock::time_point m_requestedAt{};  // ... of its current step
    std::chrono::steady_clock::time_point m_askedAt{};      // ... and its last try
    std::chrono::steady_clock::time_point m_lastLook{};
    static constexpr std::chrono::steady_clock::duration kReadEvery = std::chrono::milliseconds(1000);
    static constexpr std::chrono::steady_clock::duration kPatience = std::chrono::milliseconds(130);
    std::chrono::steady_clock::duration m_patience = kPatience;   // how long to wait before asking again
    ReadSpan m_read;
    Step m_step = Step::Idle;
    bool m_requestNow = false;
    bool m_watchHand = false;
    bool m_handKnown = false;
    Backpack m_backpack;   // read, waiting for the hand's second look
    Backpack m_hand;
    uint64_t m_stampAtRequest = 0;   // what was already published when the step's request was made
    uint64_t m_lastConsumedStamp = 0;
    uint64_t m_expectedAreaCounter = 0;
    bool m_hasExpectedArea = false;
};
