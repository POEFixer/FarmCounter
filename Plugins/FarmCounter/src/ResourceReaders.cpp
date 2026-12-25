#include "ResourceReaders.h"
#include <algorithm>
#include <cctype>

using Clock = std::chrono::steady_clock;

// The most Hiveblood the game lets one hold: more is a misread. Also in Overlay.cpp and Settings.cpp.
static constexpr int32_t kHivebloodCap = 100000;

// Only the marker identifies the beacons: ring counters show a bare "N/60", too.
static constexpr int kBeaconCap = 60;
static constexpr char kBeaconMarker[] = "<<incursion_temple_tokens>>";
static constexpr size_t kBeaconMaxTextLen = 48;

// The counter can stand behind more than 9000 nodes, when large hidden UI collections are loaded. The
// bound of a whole search is therefore high; a frame's cost is bounded by kBeaconNodesPerTick alone.
static constexpr int kBeaconBfsMaxDepth   = 12;
static constexpr int kBeaconBfsMaxNodes   = 32768;
static constexpr int kBeaconNodesPerTick  = 300;
// Most maps never show the counter, and every node is a few reads of the game on the render thread:
// after a sweep without a hit the next one waits 3, 6, 12 and then 15 s. No longer: the gain is
// measured from the first reading, so a counter found late loses what was gained before.
static constexpr std::chrono::milliseconds kBeaconRestFirst{3000}, kBeaconRestMost{15000};

void ResourceReaders::Tick(const PluginSDK::Context* ctx, bool allowBeaconSearch, uint64_t areaCounter) {
    if (!ctx) return;
    auto now = Clock::now();
    if (m_primed && (now - m_lastTick) < std::chrono::milliseconds(150)) return;
    m_lastTick = now; m_primed = true;

    if (areaCounter != m_areaCounter) {   // another area, another UI tree
        m_areaCounter = areaCounter;
        ResetSearch();
        m_nextBeaconSearch = {};
        m_beaconRest = {};
    }
    ReadHiveblood(ctx);
    ReadGold(ctx);
    ReadBeacons(ctx, allowBeaconSearch);
}

void ResourceReaders::ReadHiveblood(const PluginSDK::Context* c) {
    int32_t hb = 0;
    const bool ok = c->Game.GetHiveblood(hb) && hb > 0 && hb <= kHivebloodCap;
    if (ok)                  { m_hb.ok = true; m_hb.total = hb; m_hb.cached = false; }
    else if (m_hb.total > 0) { m_hb.ok = true; m_hb.cached = true; }
    else                     { m_hb.ok = false; }
}

void ResourceReaders::ReadGold(const PluginSDK::Context* c) {
    // The host answers 0 also when it cannot read the value, so an empty purse shows as the last total
    // seen. The same holds for Hiveblood.
    const int g = c->Game.GetGold();
    if (g > 0)               { m_gd.ok = true; m_gd.total = g; m_gd.cached = false; }
    else if (m_gd.total > 0) { m_gd.ok = true; m_gd.cached = true; }
    else                     { m_gd.ok = false; }
}

bool ResourceReaders::ParseBeaconText(const std::string& text,
                                      int& cur, int& maxv) {
    if (text.empty() || text.size() > kBeaconMaxTextLen) return false;

    // "N/M" from `pos` to the end of the text, spaces around it allowed; M has to be kBeaconCap.
    auto parseAnchored = [&](size_t pos) -> bool {
        while (pos < text.size() && text[pos] == ' ') pos++;
        if (pos >= text.size() || !std::isdigit((unsigned char)text[pos])) return false;
        long long cc = 0;
        while (pos < text.size() && std::isdigit((unsigned char)text[pos])) {
            cc = cc * 10 + (text[pos++] - '0');
            if (cc > 1000000) return false;
        }
        if (pos >= text.size() || text[pos] != '/') return false;
        pos++;
        if (pos >= text.size() || !std::isdigit((unsigned char)text[pos])) return false;
        long long mm = 0;
        while (pos < text.size() && std::isdigit((unsigned char)text[pos])) {
            mm = mm * 10 + (text[pos++] - '0');
            if (mm > 1000000) return false;
        }
        while (pos < text.size() && text[pos] == ' ') pos++;
        if (pos != text.size()) return false;
        if (mm != kBeaconCap || cc < 0 || cc > mm) return false;
        cur = (int)cc; maxv = (int)mm;
        return true;
    };

    constexpr size_t markerLength = sizeof(kBeaconMarker) - 1;
    if (text.compare(0, markerLength, kBeaconMarker) != 0) return false;
    return parseAnchored(markerLength);
}

void ResourceReaders::ResetSearch() {
    m_bfsQueue.clear();
    m_bfsVisited  = 0;
    m_bfsActive   = false;
}

void ResourceReaders::FoundNothing(Clock::time_point now) {
    ResetSearch();
    m_beaconRest = std::clamp(2 * m_beaconRest, kBeaconRestFirst, kBeaconRestMost);
    m_nextBeaconSearch = now + m_beaconRest;
}

void ResourceReaders::ReadBeacons(const PluginSDK::Context* c, bool allowSearch) {
    int cur = 0, mx = 0;

    if (m_itElement) {
        if (ParseBeaconText(c->Ui.GetText(m_itElement), cur, mx)) {
            m_it.ok = true; m_it.cur = cur; m_it.max = mx;
            return;
        }
        m_itElement = 0;  // the game built that part of its UI anew: searched again at once
        m_nextBeaconSearch = {};
        m_beaconRest = {};
    }

    if (!allowSearch) {
        m_it.ok = false;
        ResetSearch();
        return;
    }

    auto now = Clock::now();
    if (!m_bfsActive) {
        if (now < m_nextBeaconSearch) {
            m_it.ok = false;
            return;
        }
        uintptr_t root = c->Ui.GetGameUiRoot();
        if (!root) root = c->Ui.GetUiRoot();
        if (!root) { m_it.ok = false; return; }
        ResetSearch();
        m_bfsQueue.emplace_back(root, 0);
        m_bfsActive = true;
    }

    int budget = kBeaconNodesPerTick;
    while (!m_bfsQueue.empty() && m_bfsVisited < kBeaconBfsMaxNodes && budget-- > 0) {
        auto [el, depth] = m_bfsQueue.front();
        m_bfsQueue.pop_front();
        m_bfsVisited++;

        if (ParseBeaconText(c->Ui.GetText(el), cur, mx)) {
            m_itElement = el;
            m_it.ok = true; m_it.cur = cur; m_it.max = mx;
            ResetSearch();
            return;
        }

        if (depth < kBeaconBfsMaxDepth)
            for (uintptr_t child : c->Ui.GetChildren(el))
                if (child) m_bfsQueue.emplace_back(child, depth + 1);
    }

    m_it.ok = false;
    if (m_bfsQueue.empty() || m_bfsVisited >= kBeaconBfsMaxNodes) FoundNothing(now);
}
