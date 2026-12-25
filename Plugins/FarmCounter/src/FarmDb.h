#pragma once
// The SQLite store of the history: map runs, their loot, the session meta. lib/sqlite3.c is compiled into
// the DLL. Every change is one transaction; a failed one returns false, tells why in LastError() and
// leaves the caller's records as they were. The older map_history.txt is not imported (by request).
#include "FarmTypes.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct sqlite3;

class FarmDb {
public:
    FarmDb() = default;
    ~FarmDb() { Close(); }
    FarmDb(const FarmDb&) = delete;
    FarmDb& operator=(const FarmDb&) = delete;

    bool Open(const std::filesystem::path& pluginDir);   // <dir>/data/farmstats.db
    void Close();
    bool IsOpen() const { return m_db != nullptr; }
    const std::string& LastError() const { return m_lastError; }
    // Diagnostic for tools/farm_counter_persistence_test: PRAGMA synchronous on THIS
    // connection (a per-connection setting; 1 = NORMAL, 2 = FULL), -1 when closed or unreadable.
    int SynchronousLevel() const;

    // Every run (oldest first, with its loot) and the session meta. sessionIdMax is raised to the highest
    // session id seen, never lowered. The outputs change only after a complete read.
    bool LoadAll(std::vector<MapRun>& runs, int& sessionActiveSec, int& sessionIdMax);

    // Sets run.dbId, and startedAt / startedText where they are empty.
    bool InsertRun(MapRun& run);
    // Rewrites the run's row and replaces its loot rows.
    bool UpdateRun(const MapRun& run);
    bool DeleteRun(int64_t dbId);
    bool DeleteSession(int sessionId);                    // archived runs of one session
    bool DeleteAllArchived();
    // Every run not archived yet becomes one of session `sessionId`.
    bool ArchiveActiveRuns(int sessionId);

    bool SaveMeta(int sessionActiveSec, int currentSessionId);

    // The run (inserted when its dbId is 0, else updated; may be null) and the session meta together.
    bool SaveState(MapRun* liveRun, int sessionActiveSec, int currentSessionId);
    // "New session" in one transaction: saves the old live run, drops a run nothing happened in
    // (discardRunId, 0 = none), archives the open session's runs, resets the meta and inserts the fresh
    // live run (null = none).
    bool BeginNewSession(MapRun* oldLiveRun, int archivedSessionId, MapRun* freshRun, int64_t discardRunId = 0);

private:
    template<class Action> bool Execute(Action&& action, bool write = true);
    bool SchemaCurrent() const;    // nothing to create or migrate
    void CreateTables();
    void ValidateSchema() const;   // throws on a database this version cannot use
    void InsertRunInner(MapRun& run);
    void UpdateRunInner(const MapRun& run);
    void ReplaceLoot(int64_t runId, const std::vector<LootEntry>& loot);
    void DeleteRunInner(int64_t dbId);
    void SaveMetaInner(int sessionActiveSec, int currentSessionId);
    void ArchiveActiveRunsInner(int sessionId);

    sqlite3* m_db = nullptr;
    std::string m_lastError;
};
