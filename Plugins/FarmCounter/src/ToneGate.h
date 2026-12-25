#pragma once
// ToneGate.h — how long the beacon chime's samples are in use. std-only.
// Windows reads them from the plugin's memory while the tone plays: until then they may be neither
// rewritten nor freed.
#include <cstdint>

class ToneGate {
public:
    bool Playing(uint64_t nowMs) const { return nowMs < m_endsAt; }
    void Started(uint64_t nowMs, int durationMs) { m_endsAt = nowMs + static_cast<uint64_t>(durationMs) + kDeviceLagMs; }
    void Stopped() { m_endsAt = 0; }

private:
    static constexpr uint64_t kDeviceLagMs = 100;   // the output starts a moment after the call
    uint64_t m_endsAt = 0;
};
