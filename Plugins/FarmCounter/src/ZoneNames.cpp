#include "ZoneNames.h"
#include "ZoneCatalog.h"
#include "ConfigFile.h"
#include <string>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
const std::unordered_map<std::string, std::string>& OfficialNames() {
    // Built once and never changed: Display hands out references into it.
    static const auto names = [] {
        std::unordered_map<std::string, std::string> result;
        result.reserve(ZoneCatalog::Entries().size());
        for (const auto& row : ZoneCatalog::Entries()) result.emplace(row.id, row.name);
        return result;
    }();
    return names;
}

bool SaveNames(const fs::path& dir, const std::unordered_map<std::string, std::string>& names) {
    if (dir.empty()) return false;
    json document = json::object();
    for (const auto& [raw, display] : names) document[raw] = display;
    return ConfigFile::Write(dir / "zone_names.json", document);
}
} // namespace

void ZoneNames::Load(const fs::path& dir) {
    if (dir.empty()) return;
    json j;
    const StoredFile read = ConfigFile::Read(dir / "zone_names.json", j,
        [](const json& document) { return document.is_object(); });
    if (KeepsMemory(m_file, read)) return;
    if (!IsUnread(read)) {
        std::unordered_map<std::string, std::string> names;
        if (j.is_object())
            for (auto it = j.begin(); it != j.end(); ++it)
                if (it.value().is_string() && !it.key().empty())
                    names[it.key()] = it.value().get<std::string>();
        // The areas entered while the file could not be read join the ones it holds.
        const size_t stored = names.size();
        if (IsUnread(m_file)) names.insert(m_names.begin(), m_names.end());
        m_names.swap(names);
        if (m_names.size() != stored) SaveNames(dir, m_names);
    }
    m_file = read;
    ++m_revision;
}

void ZoneNames::Register(const fs::path& dir, const std::string& raw) {
    if (raw.empty()) return;
    if (IsUnread(m_file)) Load(dir);
    if (!m_names.emplace(raw, "").second) return;
    ++m_revision;
    if (!IsUnread(m_file)) SaveNames(dir, m_names);
}

const std::string& ZoneNames::Display(const std::string& raw) const {
    auto it = m_names.find(raw);
    if (it != m_names.end() && !it->second.empty()) return it->second;
    return OfficialName(raw);
}

const std::string& ZoneNames::OfficialName(const std::string& raw) const {
    const auto& names = OfficialNames();
    const auto found = names.find(raw);
    return found == names.end() ? raw : found->second;
}

const std::string& ZoneNames::Override(const std::string& raw) const {
    static const std::string empty;
    const auto found = m_names.find(raw);
    return found == m_names.end() ? empty : found->second;
}

std::string ZoneNames::CategoryKey(const std::string& raw) const {
    const auto* entry = ZoneCatalog::Lookup(raw);
    return entry ? entry->category : raw;
}

const std::string& ZoneNames::CategoryDisplay(const std::string& key) const {
    static const std::string simulacrum = "Simulacrum";
    return key == simulacrum ? simulacrum : Display(key);
}

bool ZoneNames::SetOverride(const fs::path& dir, const std::string& raw, const std::string& display) {
    if (raw.empty()) return false;
    if (IsUnread(m_file)) Load(dir);
    if (m_file == StoredFile::Locked) return false;   // its names would be lost
    auto updated = m_names;
    updated[raw] = display;
    if (!SaveNames(dir, updated)) return false;
    m_file = StoredFile::Loaded;
    m_names.swap(updated);
    ++m_revision;
    return true;
}

bool ZoneNames::ResetOverride(const fs::path& dir, const std::string& raw) {
    // The area stays in the list, with the game's name again.
    return SetOverride(dir, raw, "");
}
