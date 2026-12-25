#include "KillCounter.h"

namespace {
// Without regard to case: the snapshot keeps the game's spelling ("Metadata/Monsters/RogueExiles/...").
bool PathHas(const std::wstring& path, const wchar_t* needleLower) {
    const size_t nlen = [&]{ size_t n = 0; while (needleLower[n]) ++n; return n; }();
    if (nlen == 0 || path.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= path.size(); ++i) {
        size_t j = 0;
        for (; j < nlen; ++j) {
            wchar_t c = path[i + j];
            if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
            if (c != needleLower[j]) break;
        }
        if (j == nlen) return true;
    }
    return false;
}
}

void KillCounter::Update(const PluginSDK::Snapshot& snap) {
    if (snap.AreaChangeCounter != m_lastAreaCounter) {
        m_lastAreaCounter = snap.AreaChangeCounter;
        m_normal = m_magic = m_rare = m_unique = m_rogue = 0;
        m_prev.clear();
    }
    if (snap.IsTown || snap.IsHideout) return;

    ++m_update;
    for (const auto& e : snap.Entities) {
        if (e.EntityType != PluginSDK::EntityType::Monster) continue;
        if (e.EntityState == PluginSDK::EntityState::MonsterFriendly) continue;
        auto& t = m_prev[e.Id];
        t.seen = m_update;
        t.zone = e.Zone; t.rarity = e.Rarity;
        // Kept once read: a new entity's path can come a frame late, and a dying one's can be missing in
        // the last frame it is seen.
        if (!t.pathRead && !e.Path.empty()) {
            t.pathRead = true;
            t.rogue = PathHas(e.Path, L"rogueexiles");
        }
    }
    for (auto it = m_prev.begin(); it != m_prev.end(); ) {
        if (it->second.seen != m_update) {
            if (it->second.zone == PluginSDK::NearbyZone::InnerCircle ||
                it->second.zone == PluginSDK::NearbyZone::OuterCircle) {
                if (it->second.rogue) {
                    m_rogue++;
                } else {
                    switch (it->second.rarity) {
                        case 1:  m_magic++;  break;
                        case 2:  m_rare++;   break;
                        case 3:  m_unique++; break;
                        default: m_normal++; break;
                    }
                }
            }
            it = m_prev.erase(it);
        } else { ++it; }
    }
}
