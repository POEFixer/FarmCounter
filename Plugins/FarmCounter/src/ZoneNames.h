#pragma once
#include "FarmTypes.h"
#include <string>
#include <unordered_map>
#include <filesystem>
#include <cstdint>

class ZoneNames {
public:
    // A zone_names.json that cannot be read keeps its names: File() tells, areas entered meanwhile stay in
    // memory, and each of them reads it again.
    void Load(const std::filesystem::path& dir);
    StoredFile File() const { return m_file; }
    void Register(const std::filesystem::path& dir, const std::string& raw);
    const std::string& Display(const std::string& raw) const;
    const std::string& OfficialName(const std::string& raw) const;
    const std::string& Override(const std::string& raw) const;
    std::string CategoryKey(const std::string& raw) const;
    const std::string& CategoryDisplay(const std::string& key) const;
    bool SetOverride(const std::filesystem::path& dir, const std::string& raw, const std::string& display);
    bool ResetOverride(const std::filesystem::path& dir, const std::string& raw);
    uint64_t Revision() const { return m_revision; }
    const std::unordered_map<std::string, std::string>& Map() const { return m_names; }

private:
    std::unordered_map<std::string, std::string> m_names; // every area visited or added: id -> own name ("" = the game's)
    StoredFile m_file = StoredFile::NotRead;
    uint64_t m_revision = 0;
};
