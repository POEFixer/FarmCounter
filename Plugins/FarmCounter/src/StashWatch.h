#pragma once
// StashWatch.h — which backpack changes are stash moves and no loot. std-only.
//
// Combat areas can hold a stash too (the pinnacle areas, the Simulacrum). The tracker asks the host
// every kAskEvery whether a stash panel is open and reads the backpack about once a second; a change
// lies somewhere between two reads. A read is wanted at once when a panel is first seen open, so
// that what was picked up before it is told apart from what is moved after it, and once more when a
// visit has settled, so that the next drop is loot again.
#include <chrono>

class StashWatch {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    enum class Change {
        Loot,          // no stash was open: pickups, drops, spending
        Moved,         // moved between the backpack and the stash
        MovedOrGain,   // the panel had only just opened: what was added was picked up before it
    };

    bool AskDue(TimePoint now) const { return now - m_asked >= kAskEvery; }

    // The host's answer. True: read the backpack now.
    bool Answer(bool open, TimePoint now) {
        m_asked = now;
        if (open) {
            const bool first = !m_open;
            if (first) {
                m_closedBefore = m_lastClosed;
                m_cleanStart = !Overlaps(m_readFrom);   // nothing of an earlier visit is still unread
            }
            m_open = m_unsettled = true;
            m_lastOpen = now;
            return first;
        }
        m_open = false;
        m_lastClosed = now;
        if (!m_unsettled || now - m_lastOpen <= kSettle) return false;
        m_unsettled = false;
        return true;
    }

    // The change between the last backpack read and the one just taken.
    Change Judge(TimePoint now) const {
        if (!Overlaps(m_readFrom)) return Change::Loot;
        return m_cleanStart && now - m_closedBefore <= kFirstMove ? Change::MovedOrGain : Change::Moved;
    }

    // A backpack read was taken; it shows nothing older than `from`.
    void Read(TimePoint from) { m_readFrom = from; }

private:
    static constexpr auto kAskEvery  = std::chrono::milliseconds(200);
    // From the last "open" answer until nothing of the visit can arrive any more: the panel closed
    // before the next answer, and the last item reaches the backpack a moment later.
    static constexpr auto kSettle    = std::chrono::milliseconds(600);
    // From the last "closed" answer: nobody has an item out of a stash that opened since.
    static constexpr auto kFirstMove = std::chrono::milliseconds(400);

    bool Overlaps(TimePoint readFrom) const {
        return m_lastOpen != TimePoint{} && readFrom <= m_lastOpen + kSettle;
    }

    bool      m_open = false;         // the last answer
    bool      m_unsettled = false;    // a visit whose closing read is still to come
    bool      m_cleanStart = false;
    TimePoint m_asked{};
    TimePoint m_lastOpen{};
    TimePoint m_lastClosed{};
    TimePoint m_closedBefore{};       // the last "closed" answer before the current visit
    TimePoint m_readFrom{};
};
