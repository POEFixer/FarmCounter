#pragma once
// The core model: follows the areas, the life of a map run (live, suspended, finished) and the session,
// and gives each run its loot, kills and gains. Everything runs on the host's render thread.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "FarmTypes.h"
#include "FarmDb.h"
#include "LootDiff.h"
#include "LootScanner.h"
#include "PriceProvider.h"
#include "ZoneNames.h"
#include "KillCounter.h"
#include "ResourceReaders.h"
#include "StashWatch.h"
#include "GroundWatch.h"
#include "XpTracker.h"
#include "MapXpTracker.h"
#include "../../../POEFixer/core/RetryGate.h"
#include <filesystem>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <chrono>

class FarmTracker {
public:
    using Clock = std::chrono::steady_clock;

    void Init(const PluginSDK::Context* ctx, PriceProvider* prices, ZoneNames* zones,
              const std::filesystem::path& dir);
    void OnEnable();
    void OnDisable();
    void OnFrame(const PluginSDK::Snapshot& snap,
                 const ResourceReaders::HbState& hb,
                 const ResourceReaders::ItState& it,
                 const ResourceReaders::GdState& gold,
                 const KillCounter* kills);

    // Called every frame: paused while the frame is not live (FrameGate.h: the Esc menu, loading, no game).
    // The clock anchors move forward by the pause, so neither the map nor the session time contains it.
    void SetPaused(bool paused);
    bool IsPaused() const { return m_Paused; }

    // XP is measured independently of the history and of "New session". Paused by the shell while the
    // frame is not live.
    void UpdateExperience(const PluginSDK::Snapshot& snap);
    void PauseExperience(bool discardBaseline = false);
    void ResetExperience();
    const XpTracker& Experience() const { return m_experience; }
    const MapXpTracker& MapExperience() const { return m_mapExperience; }

    bool InMap()          const { return m_InMap; }
    bool BaselineReady()  const { return m_BaselineReady; }
    bool SessionRunning() const { return m_SessionTimerRunning; }
    int  SessionActiveSec() const;
    int  CurrentMapSec()    const;  // this visit of the map
    int  CurrentRunSec()    const { return m_InMap ? m_AccumulatedDurationSec + CurrentMapSec() : 0; }   // ... and the visits before it
    const std::string& CurrentZone()   const { return m_CurrentZone; }
    const std::string& MapZoneName()   const { return m_MapZoneName; }
    const std::vector<LootEntry>& Loot() const { return m_LootLog; }
    std::vector<MapRun>&       Runs()       { return m_MapRuns; }
    const std::vector<MapRun>& Runs() const { return m_MapRuns; }
    // The backpack as it was last read, in a map or for WantBackpack(); nothing before HasSnapshot().
    const Backpack& LastSnapshot() const { return m_LastCurrentSnap; }
    bool HasSnapshot() const { return m_BackpackRead; }
    // Called on every frame that shows the backpack: outside a map it is read only for that.
    void WantBackpack() { m_BackpackWanted = true; }
    int  CurrentSessionId() const { return m_CurrentSessionId; }
    int  ActiveRunIndex()   const { return m_ActiveRunIdx; }   // the live or suspended run, which cannot be deleted; -1 = none
    bool DbOpen()           const { return m_db.IsOpen(); }
    const std::string& LastPersistenceError() const { return m_LastPersistenceError; }
    bool HasUnsavedChanges() const {
        return !m_HistoryLoaded || m_MetaDirty || !m_DirtyRunIds.empty() || !m_PendingDiscards.empty();
    }
    uint64_t HistoryRevision() const { return m_HistoryRevision; }
    uint64_t HistoryStructureRevision() const { return m_HistoryStructureRevision; }
    // Gold of the live or suspended run (0 without one).
    int  CurrentGoldGain()  const {
        return (m_ActiveRunIdx >= 0 && m_ActiveRunIdx < (int)m_MapRuns.size())
            ? m_MapRuns[m_ActiveRunIdx].goldGain : 0;
    }

    bool    HbHasBaseline() const { return m_HbHasBaseline; }
    int32_t HbBaseline()    const { return m_HbBaseline; }
    bool    ItHasBaseline() const { return m_ItHasBaseline; }
    int     ItBaseline()    const { return m_ItBaseline; }

    // In the database first, then in memory; false: the history is as it was (LastPersistenceError).
    bool NewSession();
    bool DeleteRunAt(int idx);
    bool DeleteArchivedSession(int sessionId);
    bool DeleteAllArchived();

private:
    void ScanInventory();
    bool TakeBaseline(const Backpack& snap);
    void ForgetBaseline();
    void ReadAway();
    void ForgetAwayReads();
    bool AreaChanged(const PluginSDK::Snapshot& snap);
    void WatchStash();   // is a stash panel open? Follows a visit and asks for the reads it needs
    void AbsorbStashMove(const Backpack& current);
    MapRun* ActiveRun();   // the live or suspended run, null without one
    bool RunSuspended();
    void ResumeRun();
    static float TotalChaos(const std::vector<LootEntry>& loot);
    void StartLiveRun();
    void UpdateLiveRun();
    void FinalizeMapRun();
    void DiscardLiveRun();
    void AccumulateKills(const KillCounter* kills);
    bool LoadHistory();
    bool Save();  // every changed run (also those not in the database yet) and the session meta
    bool PersistenceResult(bool success);
    void MarkRunDirty(const MapRun& run);
    void MarkHistoryChanged(bool structure = false);
    void PublishHistoryChanges();
    void EraseRunAt(int idx);
    static bool HasMeaningfulActivity(const MapRun& run);

    const PluginSDK::Context* m_ctx     = nullptr;
    PriceProvider*            m_prices  = nullptr;
    ZoneNames*                m_zoneNames = nullptr;
    std::filesystem::path     m_dir;
    LootScanner               m_scanner;
    FarmDb                    m_db;

    std::string       m_CurrentAreaHash;
    std::string       m_CurrentZone;
    std::string       m_OtherName;               // another name the area has now, and since when (AreaChanged)
    Clock::time_point m_OtherNameSince{};
    std::string       m_MapZoneName;
    std::string       m_MapAreaHash;
    Clock::time_point m_ZoneEnterTime{};
    Clock::time_point m_HideoutEnterTime{};
    Clock::time_point m_LastPeriodicSave{};
    Core::RetryGate m_MapModRetry;
    std::vector<LootEntry>                       m_LootLog;
    std::vector<LootEntry>                       m_CarryoverLoot;   // of the earlier visits to this map
    Backpack m_BaselineSnap;
    Backpack m_BaselineCandidate;
    Backpack m_LastCurrentSnap;          // the last read; the Custom Prices tab shows it
    bool m_BackpackRead = false;         // ... there was one
    bool m_BackpackWanted = false;       // the tab is open in this frame
    // A run left through a portal. What the backpack holds, as last known whole: first by the last read in
    // the map, then by the reads outside it.
    Backpack m_CarriedSnap;
    bool m_HasCarriedSnap = false;
    bool m_HasAwayRead    = false;       // ... by one outside it, since the map was left
    bool m_AwayListWhole  = false;       // the game has filled the list of the area outside
    bool m_ExitPending    = false;       // the first read behind the portal has not come yet
    Clock::time_point m_LeaveTime{};
    // Back in the map: the read taken right after the return, and when its list was last seen filling.
    Backpack m_EnterSnap;
    bool m_HasEnterSnap   = false;
    Clock::time_point m_ListGrewAt{};
    bool m_BaselineReady = false;
    bool m_HasBaselineCandidate = false;
    bool m_HasLastCurrentSnap = false;
    bool m_NeedBaseline  = true;
    StashWatch  m_stash;                 // tells the stash moves among the backpack changes
    GroundWatch m_ground;                // ... and this the pickups among those
    bool        m_LastStashReadAsked = false;
    Clock::time_point m_LastBackpackRead{};
    bool m_InMap         = false;
    int  m_ActiveRunIdx           = -1;
    int  m_AccumulatedDurationSec = 0;   // of the earlier visits to this map
    bool m_IsResume               = false; // the same map again: no wait before its baseline
    bool m_WasInPassThrough       = false; // in a sub-zone of the map (Abyss, HungerBoss)

    bool              m_Paused = false;
    Clock::time_point m_PauseStart{};

    // Session active time: stops after 60 s on end in a hideout. m_SessionActiveSec lacks the interval
    // that runs since m_SessionActiveStart.
    int               m_SessionActiveSec    = 0;
    Clock::time_point m_SessionActiveStart{};
    bool              m_SessionTimerRunning = false;
    int               m_CurrentSessionId    = 0;
    int               m_LastObservedSessionSec = 0;
    bool              m_HasRuntimeState = false;
    bool              m_HistoryLoaded = false;   // m_MapRuns holds the saved history: it may be written
    Clock::duration   m_LoadRetryEvery{};        // grows while the history cannot be read

    // What the database does not have yet: a failed write is tried again. Id 0 stands for every run that
    // was never inserted, so also for earlier maps.
    std::unordered_set<int64_t> m_DirtyRunIds;
    std::unordered_set<int64_t> m_PendingDiscards;
    bool m_MetaDirty = false;
    std::string m_LastPersistenceError;
    Clock::time_point m_LastSaveAttempt{};
    uint64_t m_HistoryRevision = 0;
    uint64_t m_HistoryStructureRevision = 0;
    bool m_HistoryPending = false;
    Clock::time_point m_LastHistoryPublish{};

    XpTracker         m_experience;
    MapXpTracker      m_mapExperience;
    Clock::time_point m_lastExperienceRead{};

    std::vector<MapRun> m_MapRuns;   // the history, oldest first

    // The kill counters as last seen (AccumulateKills).
    int m_KillsLastNormal = 0, m_KillsLastMagic = 0, m_KillsLastRare = 0, m_KillsLastUnique = 0, m_KillsLastRogue = 0;
    bool m_KillsRebaseline = true;   // the next sample counts for no run

    // The gold total as last read; -1 = the next reading counts for no run. A run's gain is the sum of the
    // rises in the map, so what vendors take between two visits does not lower it.
    int m_GoldLast = -1;

    // Baseline of the Hiveblood gain. It is kept while the run is suspended; what was spent meanwhile
    // (the Genesis Tree and the Temple console stand in the league hubs) lowers it on the first
    // reading back in the map, so the run keeps its gain. *AtExit: the total at the last reading in the map.
    int32_t m_HbBaseline    = 0;
    bool    m_HbHasBaseline = false;
    int32_t m_HbCachedTotal = 0;
    bool    m_HbHasCached   = false;
    int32_t m_HbAtExit      = 0;
    bool    m_HbAway        = false;     // no reading in the map yet since the run was resumed

    // The same for the Atziri beacons.
    int  m_ItBaseline    = 0;
    bool m_ItHasBaseline = false;
    int  m_ItCachedCur   = 0;
    bool m_ItHasCached   = false;
    int  m_ItAtExit      = 0;
    bool m_ItAway        = false;
};
