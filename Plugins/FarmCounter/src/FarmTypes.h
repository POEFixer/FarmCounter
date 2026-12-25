#pragma once
// The plain data types the modules share. std-only.
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct LootEntry {
    std::string name;
    int         stackCount = 0;
    float       chaosEach  = 0.0f;
    std::string iconPath;        // the host's local PNG as the scan found it; saved with the run
};

struct MapRun {
    int64_t                dbId          = 0;    // sqlite rowid; 0 = not inserted yet
    std::string            mapName;
    int64_t                startedAt     = 0;    // unix seconds
    std::string            startedText;          // "YYYY-MM-DD HH:MM" local time
    int                    durationSec   = 0;    // all visits, without paused time
    float                  totalChaos    = 0.0f;
    float                  exaltedRate   = 0.0f; // chaos per exalted orb at the run's end; 0 = not known then
    std::vector<LootEntry> loot;
    bool                   archived      = false;
    int                    sessionId     = 0;
    int                    hivebloodGain = 0;
    int                    beaconGain    = 0;    // Atziri beacons
    int                    goldGain      = 0;    // gains only: what is spent is not subtracted
    int                    killsNormal   = 0;    // kills: over all areas and visits of the run
    int                    killsMagic    = 0;
    int                    killsRare     = 0;
    int                    killsUnique   = 0;
    int                    killsRogue    = 0;    // Rogue Exiles, not counted in killsUnique
    std::vector<std::string> mapMods;           // modifier lines as ctx->Game.GetAreaMods renders them

    int KillsTotal() const { return killsNormal + killsMagic + killsRare + killsUnique + killsRogue; }
    std::array<int64_t, 4> KillsByRarity() const {
        return {killsNormal, killsMagic, killsRare,
                static_cast<int64_t>(killsUnique) + killsRogue};
    }
};

struct InvSnapshot {
    std::string name;
    std::string uniqueName;
    std::string baseTypeName;
    int         stackCount = 0;
    float       chaosEach  = 0.0f;
    std::string iconPath;        // DiffLoot hands it on to LootEntry
};

// How the last reading of one of the plugin's files went (ConfigFile.h).
enum class StoredFile {
    NotRead,
    Missing,     // no file yet: nothing was saved
    Loaded,
    Recovered,   // the file is damaged, its backup was read
    Locked,      // it is there and cannot be read now: tried again
    Damaged,     // no JSON, and no backup either: a copy is kept as <file>.corrupt
};
// What the user saved is unknown: nothing may replace it unasked.
inline bool IsUnread(StoredFile file) { return file == StoredFile::Locked || file == StoredFile::Damaged; }
// A second reading in one run of the program finds the file damaged or locked: memory holds what the file
// held, and later than its backup.
inline bool KeepsMemory(StoredFile before, StoredFile read) {
    return before != StoredFile::NotRead && !IsUnread(before) && (IsUnread(read) || read == StoredFile::Recovered);
}

using Backpack = std::unordered_map<std::string, InvSnapshot>;   // one read, by item name
