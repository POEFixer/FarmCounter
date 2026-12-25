#pragma once
// Which backpack changes belong to a stash visit and are no loot. std-only.
//
// Combat areas can hold a stash too (the pinnacle areas, the Simulacrum). The tracker asks the host
// every kAskEvery, and right before each backpack read, whether a stash panel is open. A visit runs from
// the first "open" answer to its last backpack read, taken once the panel is closed and everything moved
// has arrived. The backpack is also read at once when a panel is first seen open, which tells what was
// picked up before it.
#include <chrono>

// A backpack read shows the backpack at one moment, no earlier than `from` and no later than `to`.
struct ReadSpan {
    std::chrono::steady_clock::time_point from{}, to{};
};

class StashWatch {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    enum class Change {
        Loot,         // no stash was open: pickups, drops, spending
        JustOpened,   // nobody had an item out of the stash yet: what was added was picked up before
        Moved,        // moved between the backpack and the stash, but for what vanished from the ground
    };

    bool AskDue(TimePoint now) const { return now - m_asked >= kAskEvery; }

    // The host's answer. True: a visit begins, read the backpack now.
    bool Answer(bool open, TimePoint now) {
        m_asked = now;
        if (!open) {
            m_lastClosed = now;
            if (m_visit && m_closedAt == TimePoint{}) m_closedAt = now;
            return false;
        }
        m_closedAt = {};   // opened again before the visit ended: still the same visit
        if (m_visit) return false;
        m_visit = true;
        m_closedBefore = m_lastClosed;
        return true;
    }

    bool Visit() const { return m_visit; }
    // The panel is closed and everything moved has arrived: the visit wants its last read.
    bool LastReadDue(TimePoint now) const {
        return m_visit && m_closedAt != TimePoint{} && now >= m_closedAt + kArrival;
    }

    // The change between the read before and `read`.
    Change Judge(const ReadSpan& read) const {
        if (!m_visit || read.to <= m_closedBefore) return Change::Loot;
        return read.to <= m_closedBefore + kFirstMove ? Change::JustOpened : Change::Moved;
    }

    void Read(const ReadSpan& read) {
        if (LastReadDue(read.from)) m_visit = false;
    }

private:
    static constexpr auto kAskEvery  = std::chrono::milliseconds(250);
    // From the first "closed" answer: the last item reaches the backpack a moment after the panel closed.
    static constexpr auto kArrival   = std::chrono::milliseconds(300);
    // From the last "closed" answer before the visit: nobody has an item out of the stash that soon.
    static constexpr auto kFirstMove = std::chrono::milliseconds(450);

    bool      m_visit = false;
    TimePoint m_asked{};
    TimePoint m_lastClosed{};     // the last "closed" answer
    TimePoint m_closedBefore{};   // ... before the visit
    TimePoint m_closedAt{};       // the first one after the panel was open; {} = open
};
