#include "FarmTracker.h"
#include "FrameGate.h"
#include "ZoneClassify.h"
#include "LootDiff.h"
#include "Persistence.h"
#include <cstdio>
#include <ctime>
#include <algorithm>
#include <iterator>
#include <limits>

using Clock = std::chrono::steady_clock;

void FarmTracker::Init(const PluginSDK::Context* ctx, PriceProvider* prices,
                       ZoneNames* zones, const std::filesystem::path& dir) {
    m_ctx       = ctx;
    m_prices    = prices;
    m_zoneNames = zones;
    m_dir       = dir;
    m_scanner.SetContext(ctx, prices);
}

void FarmTracker::OnEnable() {
    // An enable can come without a disable before it (a crash, an older host's watchdog): the state of the
    // last completed frame is saved first, with the session time seen then, never the gap since. While
    // that cannot be written, the history in memory stays the one in use.
    bool canReload = true;
    if (m_HasRuntimeState) {
        m_SessionActiveSec = m_LastObservedSessionSec;
        m_SessionTimerRunning = false;
        m_MetaDirty = true;
        canReload = Save();
    }
    if (canReload) LoadHistory();
    m_HasRuntimeState = true;
    m_LastObservedSessionSec = m_SessionActiveSec;
    // The host enables the same plugin object again. A map the player is in starts a new run with the next
    // frame: a kept m_ActiveRunIdx could point into the reloaded history, and kept gold and kill counts
    // would give the next run everything gained while disabled.
    m_CurrentAreaHash.clear();
    m_MapAreaHash.clear();
    m_MapZoneName.clear();
    m_InMap         = false;
    m_ActiveRunIdx  = -1;
    m_AccumulatedDurationSec = 0;
    m_IsResume         = false;
    m_WasInPassThrough = false;
    m_MapModRetry.Reset(Clock::now());
    m_LootLog.clear();
    m_CarryoverLoot.clear();
    m_LastCurrentSnap.clear();
    m_BackpackRead = false;
    m_BackpackWanted = false;
    ForgetBaseline();
    ForgetAwayReads();
    m_GoldLast        = -1;
    m_KillsRebaseline = true;
    m_Paused = false;
    m_experience.Clear();
    m_mapExperience.Clear();
    m_lastExperienceRead = {};
    auto now = Clock::now();
    m_ZoneEnterTime       = now;
    m_HideoutEnterTime    = now;
    m_SessionActiveStart  = now;
    m_SessionTimerRunning = true;
}

// Reads the saved history. When it could not be read before (another program held the database at the
// start), it goes in front of the runs recorded since then; nothing is written until this succeeds, or the
// first save would replace the session number and time the database holds. Afterwards memory and database
// hold the same, and a second reading (re-enable, after a save) replaces the one by the other.
bool FarmTracker::LoadHistory() {
    std::vector<MapRun> stored;
    int activeSec = 0;
    if ((!m_db.IsOpen() && !m_db.Open(m_dir)) || !m_db.LoadAll(stored, activeSec, m_CurrentSessionId)) {
        m_LoadRetryEvery = std::clamp<Clock::duration>(2 * m_LoadRetryEvery, std::chrono::seconds(1), std::chrono::seconds(15));
        return PersistenceResult(false);
    }
    // A run nothing happened in counts for nothing (HasMeaningfulActivity): a program closed or killed
    // right after a map was entered leaves one.
    std::erase_if(stored, [&](const MapRun& run) {
        if (run.archived || HasMeaningfulActivity(run)) return false;
        if (m_db.DeleteRun(run.dbId)) return true;
        m_PendingDiscards.insert(run.dbId);
        return false;
    });
    if (m_HistoryLoaded) {
        m_ActiveRunIdx = -1;
        m_SessionActiveSec = activeSec;
    } else {
        if (m_ActiveRunIdx >= 0) m_ActiveRunIdx += (int)stored.size();
        stored.insert(stored.end(), std::make_move_iterator(m_MapRuns.begin()), std::make_move_iterator(m_MapRuns.end()));
        m_SessionActiveSec += activeSec;
        m_LastObservedSessionSec += activeSec;
    }
    m_MapRuns.swap(stored);
    m_HistoryLoaded = true;
    m_LoadRetryEvery = {};
    MarkHistoryChanged(true);
    return PersistenceResult(true);
}

void FarmTracker::OnDisable() {
    // The last frame updated its run and its session time. Neither is computed again here: this call can
    // come long after a watchdog or a crash stopped the frames.
    PauseExperience();
    m_SessionActiveSec = m_LastObservedSessionSec;
    m_SessionTimerRunning = false;
    m_Paused = false;
    m_MetaDirty = true;
    if (const MapRun* run = ActiveRun(); run && !HasMeaningfulActivity(*run)) DiscardLiveRun();
    Save();
    m_db.Close();
}

void FarmTracker::SetPaused(bool paused) {
    if (paused == m_Paused) return;
    auto now = Clock::now();
    if (paused) {
        m_Paused     = true;
        m_PauseStart = now;
        return;
    }
    // The anchors whose elapsed time must not contain the pause. A new one belongs here, too.
    const auto d = now - m_PauseStart;
    m_ZoneEnterTime      += d;
    m_LeaveTime          += d;
    m_ListGrewAt         += d;
    m_OtherNameSince     += d;
    m_HideoutEnterTime   += d;
    m_SessionActiveStart += d;
    m_LastPeriodicSave   += d;
    m_MapModRetry.Shift(d);
    m_Paused = false;
}

int FarmTracker::CurrentMapSec() const {
    if (!m_InMap) return 0;
    const auto end = m_Paused ? m_PauseStart : Clock::now();
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>(end - m_ZoneEnterTime).count();
    return (int)(sec < 0 ? 0 : sec);
}

void FarmTracker::UpdateExperience(const PluginSDK::Snapshot& snap) {
    if (ClassifyFrame(snap) != FrameKind::Live) { PauseExperience(!snap.IsAttached); return; }
    const auto now = Clock::now();
    const bool running = m_SessionTimerRunning && !m_Paused;
    // As OnFrame took it: the name in the snapshot can be another area's for a moment (AreaChanged).
    const auto kind = ClassifyZone(snap.CurrentAreaHash == m_CurrentAreaHash ? m_CurrentZone : snap.CurrentAreaName);
    const bool areaChanged = m_mapExperience.ObserveArea(snap.CurrentAreaHash, kind.isMap, kind.isPassThrough);
    // The clock runs with every frame, the game is read four times a second (also while the XP line is
    // hidden).
    m_experience.Tick(running, now);
    if (!m_ctx || (!areaChanged && now - m_lastExperienceRead < std::chrono::milliseconds(250))) return;
    m_lastExperienceRead = now;
    const auto player = m_ctx->Components.ReadPlayer(snap.Player.Components.Player);
    if (player.Valid) {
        m_experience.Sample(player.Name, player.Xp, player.Level, running, now);
        m_mapExperience.Sample(player.Name, player.Xp, player.Level);
    }
}

void FarmTracker::PauseExperience(bool discardBaseline) {
    m_experience.Tick(false, Clock::now());
    m_lastExperienceRead = {};
    // A game the program is not attached to goes on: XP gained there must not count for the time before.
    if (discardBaseline) { m_experience.Clear(); m_mapExperience.Clear(); }
}

void FarmTracker::ResetExperience() {
    m_experience.Reset();
    m_lastExperienceRead = {};
}

// A new hash is a new area at once. The name is less sure: in a frame in which the host cannot read it, it
// publishes one it kept from a loading screen, which can be any area's. So another name under the same hash
// counts only when it stays: an area entered under a wrong name is looked at again when it has its own, and
// a stray frame changes nothing.
bool FarmTracker::AreaChanged(const PluginSDK::Snapshot& snap) {
    constexpr auto kNameStays = std::chrono::milliseconds(500);
    if (snap.CurrentAreaHash != m_CurrentAreaHash) return true;
    if (snap.CurrentAreaName.empty() || snap.CurrentAreaName == m_CurrentZone) { m_OtherName.clear(); return false; }
    const auto now = Clock::now();
    if (snap.CurrentAreaName != m_OtherName) {
        m_OtherName = snap.CurrentAreaName;
        m_OtherNameSince = now;
    }
    return now - m_OtherNameSince >= kNameStays;
}

void FarmTracker::OnFrame(const PluginSDK::Snapshot& snap,
                          const ResourceReaders::HbState& hb,
                          const ResourceReaders::ItState& it,
                          const ResourceReaders::GdState& gold,
                          const KillCounter* kills) {
    if (!m_ctx || ClassifyFrame(snap) != FrameKind::Live) return;
    // The host can publish a newer area between this snapshot and a backpack read: the scanner refuses a
    // backpack of another area.
    m_scanner.SetAreaCounter(snap.AreaChangeCounter);

    if (AreaChanged(snap)) {
        m_CurrentAreaHash = snap.CurrentAreaHash;
        m_CurrentZone     = snap.CurrentAreaName;
        m_OtherName.clear();
        if (m_zoneNames) m_zoneNames->Register(m_dir, m_CurrentZone);

        if (m_ctx) {
            char dbg[256];
            std::snprintf(dbg, sizeof(dbg), "[FarmCounter] Zone: \"%s\" hash=%s",
                          m_CurrentZone.c_str(), m_CurrentAreaHash.c_str());
            m_ctx->Log.Info(dbg);
        }

        ZoneKind k = ClassifyZone(m_CurrentZone);

        // Pass-through first: an area can be both by its name (ClassifyZone).
        if (k.isPassThrough) {
            // A sub-zone of the map (Abyss, HungerBoss): the run goes on, its loot and baseline stay. A
            // portal opened down there leads back into it from the hideout, so a suspended run resumes here.
            if (RunSuspended()) ResumeRun();
            m_WasInPassThrough = true;
        } else if (k.isMap && m_CurrentAreaHash == m_MapAreaHash) {
            // The same map instance: back from a sub-zone the run went on in (loot and baseline stay), or
            // from the hideout.
            if (!m_InMap) ResumeRun();
            m_WasInPassThrough = false;
            if (m_MapZoneName != m_CurrentZone) {   // its name came after its hash
                m_MapZoneName = m_CurrentZone;
                if (MapRun* run = ActiveRun()) {
                    run->mapName = m_MapZoneName;
                    MarkRunDirty(*run);
                    MarkHistoryChanged(true);
                }
            }
        } else if (k.isMap) {
            // A new map instance ends the run before it.
            if (const MapRun* prev = ActiveRun()) {
                if (HasMeaningfulActivity(*prev)) FinalizeMapRun();
                else DiscardLiveRun();
            }
            m_MapZoneName            = m_CurrentZone;
            m_MapAreaHash            = m_CurrentAreaHash;
            m_ZoneEnterTime          = Clock::now();
            m_AccumulatedDurationSec = 0;
            m_IsResume               = false;
            m_WasInPassThrough       = false;
            m_LootLog.clear();
            m_CarryoverLoot.clear();
            m_LastCurrentSnap.clear();
            m_BackpackRead           = false;
            ForgetBaseline();
            ForgetAwayReads();
            m_InMap                  = true;
            m_HbHasBaseline          = false;
            m_HbBaseline             = 0;
            m_HbAway                 = false;
            m_ItHasBaseline          = false;
            m_ItBaseline             = 0;
            m_ItAway                 = false;
            m_MapModRetry.Reset(Clock::now());
            StartLiveRun();
        } else {
            // A map left for a hideout, a town or another area: its run is suspended, and an entry into
            // the same instance (the same hash) resumes it.
            if (m_InMap) {
                const MapRun* run = ActiveRun();
                if (!m_BaselineReady && (!run || !HasMeaningfulActivity(*run))) {
                    DiscardLiveRun();
                    m_LootLog.clear();
                    m_MapAreaHash.clear();
                } else {
                    // UpdateLiveRun before the visit is added to the accumulator: it writes accumulator
                    // plus visit, and in the other order the visit would count twice.
                    UpdateLiveRun();
                    m_AccumulatedDurationSec += CurrentMapSec();
                    m_CarryoverLoot          = m_LootLog;
                    // The totals the map is left with: what is spent before the return is no loss. A counter
                    // not read since the last return (the visit was too short) keeps the earlier one.
                    if (!m_HbAway) m_HbAtExit = m_HbCachedTotal;
                    if (!m_ItAway) m_ItAtExit = m_ItCachedCur;
                    m_HbAway = m_ItAway = true;
                    // What was picked up right before the portal is in no read yet: the first read
                    // behind it tells (ReadAway). Beside an open stash, or with an item on the cursor,
                    // the last read is no clear boundary.
                    const bool known = m_BaselineReady && m_HasLastCurrentSnap;
                    m_ExitPending = known && !m_stash.Visit() && !m_scanner.HandHeld();
                    if (known) { m_CarriedSnap = m_LastCurrentSnap; m_HasCarriedSnap = true; }
                    m_HasAwayRead = false;
                    m_LeaveTime = Clock::now();
                    Save();
                }
            }
            m_InMap            = false;   // m_ActiveRunIdx stays, for the return
            ForgetBaseline();
            if (RunSuspended()) m_scanner.RequestNow();
            m_WasInPassThrough = false;
            if (k.isHideout) m_HideoutEnterTime = Clock::now();
        }
    }

    // Hiveblood and beacons, after the zone change: the first reading in a new map is its baseline.
    // What was spent while the run was suspended: down to the lower of the last total seen there and the
    // first one back in the map, so a gain before that first reading still counts.
    const auto spentAway = [](int atExit, int lastSeen, int now) {
        return (std::max)(0, atExit - (std::min)(lastSeen, now));
    };
    if (hb.ok) {
        const int32_t lastSeen = m_HbCachedTotal;
        m_HbCachedTotal = hb.total;
        m_HbHasCached   = true;
        if (m_InMap && !hb.cached && hb.total > 0) {
            if (!m_HbHasBaseline) {
                m_HbBaseline    = hb.total;
                m_HbHasBaseline = true;
            } else if (m_HbAway) {
                m_HbBaseline -= spentAway(m_HbAtExit, lastSeen, hb.total);
            }
            m_HbAway = false;
        }
    }
    if (it.ok) {
        const int lastSeen = m_ItCachedCur;
        m_ItCachedCur = it.cur;
        m_ItHasCached = true;
        if (m_InMap) {
            if (!m_ItHasBaseline) {
                m_ItBaseline    = it.cur;
                m_ItHasBaseline = true;
            } else if (m_ItAway) {
                m_ItBaseline -= spentAway(m_ItAtExit, lastSeen, it.cur);
            }
            m_ItAway = false;
        }
    }

    if (gold.ok && !gold.cached) {
        if (m_GoldLast >= 0) {
            const int delta = gold.total - m_GoldLast;
            if (delta > 0 && m_InMap &&
                m_ActiveRunIdx >= 0 && m_ActiveRunIdx < (int)m_MapRuns.size()) {
                m_MapRuns[m_ActiveRunIdx].goldGain += delta;
                MarkRunDirty(m_MapRuns[m_ActiveRunIdx]);
            }
        }
        m_GoldLast = gold.total;
    }

    AccumulateKills(kills);

    // Map modifiers, once per run. The host can publish them some time after the map was entered, so they
    // are asked for during the visit's first two minutes, at the pace of m_MapModRetry. Not in a sub-zone:
    // the run is to have the map's own.
    const auto mapModNow = Clock::now();
    if (m_InMap && !m_WasInPassThrough && m_ctx
        && m_ActiveRunIdx >= 0 && m_ActiveRunIdx < (int)m_MapRuns.size()
        && m_MapRuns[m_ActiveRunIdx].mapMods.empty()
        && CurrentMapSec() < 120
        && m_MapModRetry.ShouldAttempt(mapModNow)) {
        auto mods = m_ctx->Game.GetAreaMods();
        m_MapModRetry.RecordAttempt(Clock::now(), !mods.empty());
        if (!mods.empty()) {
            auto& dst = m_MapRuns[m_ActiveRunIdx].mapMods;
            dst.clear(); dst.reserve(mods.size());
            for (const auto& m : mods) dst.push_back(m.text);
            MarkRunDirty(m_MapRuns[m_ActiveRunIdx]);
        }
    }

    if (m_InMap) ScanInventory();
    else ReadAway();
    m_BackpackWanted = false;
    UpdateLiveRun();

    // Every 15 s; after a failure every second, or slower while the history cannot be read.
    {
        auto now = Clock::now();
        const auto retryEvery = (std::max)(m_LoadRetryEvery, Clock::duration(std::chrono::seconds(1)));
        if (HasUnsavedChanges() && (now - m_LastPeriodicSave >= std::chrono::seconds(15) ||
            (!m_LastPersistenceError.empty() && now - m_LastSaveAttempt >= retryEvery))) {
            m_LastPeriodicSave = now;
            Save();
        }
    }

    bool inHideout = ClassifyZone(m_CurrentZone).isHideout;
    if (inHideout) {
        auto hideoutSec = std::chrono::duration_cast<std::chrono::seconds>(
            Clock::now() - m_HideoutEnterTime).count();
        if (hideoutSec >= 60 && m_SessionTimerRunning) {
            m_SessionActiveSec += (int)std::chrono::duration_cast<std::chrono::seconds>(
                Clock::now() - m_SessionActiveStart).count();
            m_SessionTimerRunning = false;
        }
    } else if (!m_SessionTimerRunning) {
        m_SessionActiveStart  = Clock::now();
        m_SessionTimerRunning = true;
    }
    const int activeSec = SessionActiveSec();
    if (activeSec != m_LastObservedSessionSec) m_MetaDirty = true;
    m_LastObservedSessionSec = activeSec;
    PublishHistoryChanges();
}

void FarmTracker::AccumulateKills(const KillCounter* kills) {
    if (!kills) return;
    if (m_KillsRebaseline) {
        // The counters can hold kills from before the plugin was enabled.
        m_KillsLastNormal = kills->Normal();
        m_KillsLastMagic  = kills->Magic();
        m_KillsLastRare   = kills->Rare();
        m_KillsLastUnique = kills->Unique();
        m_KillsLastRogue  = kills->Rogue();
        m_KillsRebaseline = false;
        return;
    }
    // The KillCounter starts at 0 in every area, so a value below the last one is all new. The run's own
    // count goes on over its sub-zones and visits.
    auto delta = [](int cur, int& last) {
        int d = (cur >= last) ? (cur - last) : cur;
        last = cur;
        return d;
    };
    const int dn = delta(kills->Normal(), m_KillsLastNormal);
    const int dm = delta(kills->Magic(),  m_KillsLastMagic);
    const int dr = delta(kills->Rare(),   m_KillsLastRare);
    const int du = delta(kills->Unique(), m_KillsLastUnique);
    const int dg = delta(kills->Rogue(),  m_KillsLastRogue);
    if (!m_InMap) return;   // seen, but no run's
    if (m_ActiveRunIdx < 0 || m_ActiveRunIdx >= (int)m_MapRuns.size()) return;
    MapRun& r = m_MapRuns[m_ActiveRunIdx];
    r.killsNormal += dn;
    r.killsMagic  += dm;
    r.killsRare   += dr;
    r.killsUnique += du;
    r.killsRogue  += dg;
    if (dn || dm || dr || du || dg) MarkRunDirty(r);
}

// The question walks the game's panels (about 800 small reads), so StashWatch paces it. It is also asked
// right before every read: on a slow host that read keeps the reader busy, and a stash opened meanwhile
// gets its own read only after it. The later the last "closed" answer, the later that read may come.
void FarmTracker::WatchStash() {
    if (!m_ctx->Game.HasStashTabs()) return;   // a host before desktop 365 cannot tell
    if (m_stash.AskDue(Clock::now()) || m_scanner.ReadDue()) {
        const bool open = m_ctx->Game.EnumerateStashTabs(PluginSDK::StashDomain::Own).IsOpen() ||
            m_ctx->Game.EnumerateStashTabs(PluginSDK::StashDomain::Guild).IsOpen();
        if (m_stash.Answer(open, Clock::now())) {
            m_HasAwayRead = false;   // it knows nothing of what is moved now: a return not settled yet waits for equal reads
            m_scanner.RequestNow();
        }
        if (m_stash.Visit()) m_ground.Look(*m_ctx);
    }
    const bool lastRead = m_stash.LastReadDue(Clock::now());
    if (lastRead && !m_LastStashReadAsked) {
        m_scanner.WatchHand(true);
        m_scanner.RequestNow();
    }
    m_LastStashReadAsked = lastRead;
}

// Leaves the part of the change since the last read that was moved through a stash out of the loot.
void FarmTracker::AbsorbStashMove(const Backpack& current) {
    if (!m_HasLastCurrentSnap || SnapshotStable(current, m_LastCurrentSnap)) return;
    const auto change = m_stash.Judge(m_scanner.LastRead());
    if (change == StashWatch::Change::Loot) return;
    m_ground.Look(*m_ctx);   // a drop picked up since the last look
    AbsorbMove(m_BaselineSnap, m_LastCurrentSnap, current, [&](const std::string& name, int count) {
        const bool added = count > 0;
        const int picked = m_ground.Take(name, added ? count : (std::numeric_limits<int>::max)(), m_LastBackpackRead);
        return added && change == StashWatch::Change::JustOpened ? count : picked;
    });
}

void FarmTracker::ScanInventory() {
    WatchStash();
    Backpack snap;
    if (!m_scanner.RequestAndRead(snap)) return;

    // In a new map the reads of the first 1.5 s are no baseline: the list is only beginning to fill.
    if (m_NeedBaseline && !m_IsResume) {
        auto sinceEnter = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - m_ZoneEnterTime).count();
        if (sinceEnter < 1500) return;
    }

    if (!m_NeedBaseline) AbsorbStashMove(snap);
    m_stash.Read(m_scanner.LastRead());
    m_LastBackpackRead = m_scanner.LastRead().from;
    if (!m_stash.Visit()) m_ground.Clear();
    // During a visit the item on the cursor counts with the backpack (the first read of a visit goes
    // without: it is urgent, and nobody holds one yet). One still held at its end is counted on, so
    // putting it down later is no pickup.
    m_scanner.WatchHand(m_stash.Visit() || m_scanner.HandHeld());
    m_LastCurrentSnap = snap;
    m_HasLastCurrentSnap = m_BackpackRead = true;
    if (m_NeedBaseline && !TakeBaseline(snap)) return;
    m_LootLog = DiffLoot(m_BaselineSnap, snap, m_CarryoverLoot);
}

// Locks the baseline of the map just entered, or keeps this read for the next one to be compared with.
// True when m_BaselineSnap tells what is loot, which it can before it is locked.
bool FarmTracker::TakeBaseline(const Backpack& snap) {
    // Nobody has picked anything up this soon after the area was entered.
    constexpr auto kUntouched = std::chrono::milliseconds(400);
    // Items still missing when three more reads showed no further one are not in the backpack any more.
    constexpr auto kListFilled = std::chrono::milliseconds(2500);
    const Backpack* before = m_HasBaselineCandidate ? &m_BaselineCandidate : nullptr;
    const bool resumed = m_IsResume && m_HasAwayRead;
    if (resumed) {
        // Back in the map of a suspended run: what the backpack held outside tells what is loot at once.
        if (!before && m_scanner.LastRead().to <= m_ZoneEnterTime + kUntouched) {
            m_EnterSnap = snap;
            m_HasEnterSnap = true;
        }
        if (!before || ShowsMore(snap, *before, m_CarriedSnap)) m_ListGrewAt = Clock::now();
        m_BaselineSnap  = ResumeBaseline(m_CarriedSnap, m_HasEnterSnap ? &m_EnterSnap : nullptr, snap);
        m_BaselineReady = ShowsAll(snap, m_CarriedSnap) || Clock::now() - m_ListGrewAt >= kListFilled;
    } else if (before && SnapshotStable(snap, *before)) {
        m_BaselineSnap  = snap;
        m_BaselineReady = true;
        m_CarryoverLoot = m_LootLog;   // with what a return counted before a stash was opened
    }
    m_HasBaselineCandidate = !m_BaselineReady;
    if (!m_BaselineReady) { m_BaselineCandidate = snap; return resumed; }
    m_BaselineCandidate.clear();
    m_NeedBaseline = false;
    m_IsResume     = false;
    ForgetAwayReads();
    return true;
}

// Every read so far belongs to another area or run: the next baseline starts from nothing. An area change
// is taken to close the stash and to put the cursor's item away (assumed, not seen live).
void FarmTracker::ForgetBaseline() {
    m_BaselineSnap.clear();
    m_BaselineCandidate.clear();
    m_HasBaselineCandidate = false;
    m_HasEnterSnap = false;
    m_AwayListWhole = false;
    m_HasLastCurrentSnap = false;
    m_BaselineReady = false;
    m_NeedBaseline  = true;
    m_stash = {};
    m_ground.Clear();
    m_LastStashReadAsked = false;
    m_LastBackpackRead = {};
    m_scanner.WatchHand(false);
    m_scanner.ResetTiming();
}

void FarmTracker::ForgetAwayReads() {
    m_CarriedSnap.clear();
    m_ExitPending = m_HasCarriedSnap = m_HasAwayRead = false;
}

// The backpack outside a map: once a second while a run waits for the return into its map, or while the
// Custom Prices tab shows it. Nothing read here is loot, but for what the first read behind the portal shows
// beyond the last one in the map; nobody has an item out of the hideout's stash within that second.
void FarmTracker::ReadAway() {
    constexpr auto kExitRead = std::chrono::milliseconds(1000);
    const bool suspended = RunSuspended();
    if (!suspended && !m_BackpackWanted) return;
    Backpack snap;
    if (!m_scanner.RequestAndRead(snap)) return;
    if (suspended) {
        if (m_ExitPending && m_scanner.LastRead().to <= m_LeaveTime + kExitRead) {
            m_CarryoverLoot = m_LootLog = AddGains(m_CarriedSnap, snap, m_CarryoverLoot);
            MapRun& run = *ActiveRun();
            run.loot = m_CarryoverLoot;
            run.totalChaos = TotalChaos(run.loot);
            MarkRunDirty(run);
        }
        m_ExitPending = false;
        // The list of this area fills like a map's. It is whole once it shows everything carried into the
        // area, or the same twice in a row; until then it does not tell what is carried back.
        m_AwayListWhole = m_AwayListWhole || (m_HasCarriedSnap && ShowsAll(snap, m_CarriedSnap)) ||
            (m_HasBaselineCandidate && SnapshotStable(snap, m_BaselineCandidate));
        if (m_AwayListWhole) {
            m_CarriedSnap = snap;
            m_HasCarriedSnap = m_HasAwayRead = true;
        } else {
            m_BaselineCandidate = snap;
            m_HasBaselineCandidate = true;
        }
    }
    m_LastCurrentSnap = std::move(snap);
    m_BackpackRead = true;
}

MapRun* FarmTracker::ActiveRun() {
    return m_ActiveRunIdx >= 0 && m_ActiveRunIdx < (int)m_MapRuns.size() ? &m_MapRuns[m_ActiveRunIdx] : nullptr;
}

// A run left through a portal: it goes on when its map, or a sub-zone of it, is entered again.
bool FarmTracker::RunSuspended() {
    return !m_InMap && !m_MapAreaHash.empty() && ActiveRun();
}

// The suspended run goes on: m_AccumulatedDurationSec holds the time of its earlier visits.
void FarmTracker::ResumeRun() {
    m_InMap    = true;
    m_LootLog  = m_CarryoverLoot;   // at once: the overlay shows the run's profit before the first read
    m_IsResume = true;
    m_ZoneEnterTime = Clock::now();
    m_MapModRetry.Reset(m_ZoneEnterTime);
    ForgetBaseline();
    m_scanner.RequestNow();
}

float FarmTracker::TotalChaos(const std::vector<LootEntry>& loot) {
    float total = 0.f;
    for (const auto& item : loot) total += item.chaosEach * (float)item.stackCount;
    return total;
}

void FarmTracker::StartLiveRun() {
    MapRun run;
    run.mapName   = m_MapZoneName;
    run.archived  = false;
    run.startedAt = std::time(nullptr);   // a database held by another program may take it only later
    m_MapRuns.push_back(std::move(run));
    m_ActiveRunIdx = (int)m_MapRuns.size() - 1;
    MarkHistoryChanged(true);
    MarkRunDirty(m_MapRuns.back());
    Save();
}

void FarmTracker::UpdateLiveRun() {
    MapRun* active = ActiveRun();
    if (!active || !m_InMap) return;
    MapRun& r = *active;
    const float totalChaos = TotalChaos(m_LootLog);
    // While the host has no rate the run keeps the last one it had.
    const float rateNow = m_prices ? m_prices->CurrentRates().exalted : 0.f;
    const float exRate = rateNow > 0.f ? rateNow : r.exaltedRate;
    const int duration = CurrentRunSec();
    const int hiveblood = m_HbHasCached && m_HbHasBaseline && !m_HbAway && m_HbCachedTotal >= m_HbBaseline
        ? m_HbCachedTotal - m_HbBaseline : r.hivebloodGain;
    const int beacons = m_ItHasCached && m_ItHasBaseline && !m_ItAway && m_ItCachedCur >= m_ItBaseline
        ? m_ItCachedCur - m_ItBaseline : r.beaconGain;
    const bool sameLoot = r.loot.size() == m_LootLog.size() &&
        std::equal(r.loot.begin(), r.loot.end(), m_LootLog.begin(), [](const LootEntry& a, const LootEntry& b) {
            return a.name == b.name && a.stackCount == b.stackCount && a.chaosEach == b.chaosEach &&
                a.iconPath == b.iconPath;
        });
    const bool changed = r.durationSec != duration || r.totalChaos != totalChaos || r.exaltedRate != exRate ||
        r.hivebloodGain != hiveblood || r.beaconGain != beacons || !sameLoot;
    r.durationSec = duration;
    r.totalChaos  = totalChaos;
    r.exaltedRate = exRate;
    r.loot        = m_LootLog;
    r.hivebloodGain = hiveblood;
    r.beaconGain = beacons;
    if (changed) MarkRunDirty(r);
}

void FarmTracker::FinalizeMapRun() {
    if (m_MapZoneName.empty()) return;
    UpdateLiveRun();
    if (const MapRun* run = ActiveRun()) {
        if (HasMeaningfulActivity(*run)) Save();
        else DiscardLiveRun();
    }
    m_ActiveRunIdx           = -1;
    m_AccumulatedDurationSec = 0;
    m_CarryoverLoot.clear();
}

void FarmTracker::DiscardLiveRun() {
    if (const MapRun* run = ActiveRun()) {
        const auto id = run->dbId;
        if (id == 0 || PersistenceResult(m_db.DeleteRun(id))) EraseRunAt(m_ActiveRunIdx);
        else m_PendingDiscards.insert(id);
    }
    m_ActiveRunIdx           = -1;
    m_AccumulatedDurationSec = 0;
    m_CarryoverLoot.clear();
}

int FarmTracker::SessionActiveSec() const {
    int s = m_SessionActiveSec;
    if (m_SessionTimerRunning) {
        const auto end = m_Paused ? m_PauseStart : Clock::now();
        const auto sec = std::chrono::duration_cast<std::chrono::seconds>(
            end - m_SessionActiveStart).count();
        if (sec > 0) s += (int)sec;
    }
    return s;
}

bool FarmTracker::NewSession() {
    // Archiving marks rows in the database, so every run has to be there first, earlier maps with a failed
    // write included. When that fails, the session goes on unchanged.
    UpdateLiveRun();
    if (!Save()) return false;
    if (m_CurrentSessionId == (std::numeric_limits<int>::max)()) {
        // A key: StatisticsView draws the error through Tr.
        m_LastPersistenceError = PluginSDK::I18n::Key("stats_error_session_limit");
        return false;
    }
    const bool restartMap = m_InMap && !m_MapZoneName.empty();
    Backpack resetSnapshot;
    uint64_t resetStamp = 0;
    bool ready = restartMap && m_BaselineReady && m_HasLastCurrentSnap;
    if (ready && (m_stash.Visit() || m_scanner.HandHeld())) {
        // Beside an open stash, or with an item on the cursor, a published backpack does not tell what is
        // loot: the last read is the boundary, and the new run judges what came after it.
        resetSnapshot = m_LastCurrentSnap;
    } else if (ready) {
        ready = m_scanner.ReadCurrent(resetSnapshot, &resetStamp);
    }
    // Everything that can fail is allocated before the commit: after it the new history is only swapped in.
    // A reset in a sub-zone starts a new run of the map it belongs to.
    auto nextRuns = m_MapRuns;
    nextRuns.reserve(nextRuns.size() + (restartMap ? 1 : 0));
    auto resetDisplaySnapshot = resetSnapshot;
    MapRun fresh;
    if (restartMap) fresh.mapName = m_MapZoneName;
    MapRun* old = m_ActiveRunIdx >= 0 && m_ActiveRunIdx < (int)nextRuns.size()
        ? &nextRuns[m_ActiveRunIdx] : nullptr;
    if (old && ready) {
        // The host can have finished a scan between the last diff and the click. What it shows belongs to
        // the old run, and the same reading is the new run's baseline.
        old->loot = DiffLoot(m_BaselineSnap, resetSnapshot, m_CarryoverLoot);
        old->totalChaos = TotalChaos(old->loot);
    }
    // The same map instance has the same modifiers: the host is asked once.
    if (old) fresh.mapMods = old->mapMods;
    const bool askMapMods = fresh.mapMods.empty();
    // A run nothing happened in is no record, here as on every other way out of a map.
    const int64_t emptyRun = old && !HasMeaningfulActivity(*old) ? old->dbId : 0;
    if (emptyRun != 0) {
        nextRuns.erase(nextRuns.begin() + m_ActiveRunIdx);
        old = nullptr;
    }
    const int nextSession = m_CurrentSessionId + 1;
    if (!PersistenceResult(m_db.BeginNewSession(old, nextSession, restartMap ? &fresh : nullptr, emptyRun))) return false;
    for (auto& run : nextRuns)
        if (!run.archived) { run.archived = true; run.sessionId = nextSession; }
    if (restartMap) nextRuns.push_back(std::move(fresh));
    m_MapRuns.swap(nextRuns);
    m_CurrentSessionId = nextSession;
    m_ActiveRunIdx = restartMap ? (int)m_MapRuns.size() - 1 : -1;
    m_LootLog.clear();
    m_CarryoverLoot.clear();
    ForgetAwayReads();
    m_BaselineSnap = std::move(resetSnapshot);
    m_BaselineCandidate.clear();
    m_HasBaselineCandidate = false;
    if (ready) m_LastCurrentSnap = std::move(resetDisplaySnapshot);
    m_HasLastCurrentSnap = ready;
    m_BaselineReady = ready;
    m_NeedBaseline = !ready;
    m_scanner.ResetTiming(resetStamp);
    if (!restartMap) {
        m_MapZoneName.clear();
        m_MapAreaHash.clear();
        m_WasInPassThrough = false;
    }
    m_InMap = restartMap;
    m_IsResume = restartMap && !ready; // the same area: no wait before the baseline
    m_AccumulatedDurationSec = 0;
    m_HbHasBaseline = restartMap && m_HbHasCached;
    m_HbBaseline = m_HbHasBaseline ? m_HbCachedTotal : 0;
    m_ItHasBaseline = restartMap && m_ItHasCached;
    m_ItBaseline = m_ItHasBaseline ? m_ItCachedCur : 0;
    m_HbAway = m_ItAway = false;
    // The last seen gold and kill counts stay: they are the boundary between the two runs.
    // During a pause the anchors start at its beginning: the resume adds the whole pause, which would push
    // anchors set to the present into the future.
    auto now = m_Paused ? m_PauseStart : Clock::now();
    if (askMapMods) m_MapModRetry.Reset(now);
    m_ZoneEnterTime       = now;
    m_HideoutEnterTime    = now;
    m_SessionActiveSec    = 0;
    m_SessionActiveStart  = now;
    m_SessionTimerRunning = true;
    m_LastObservedSessionSec = 0;
    m_DirtyRunIds.clear();
    m_MetaDirty = false;
    MarkHistoryChanged(true);
    return true;
}

// Without the saved history nothing is deleted: what a session number or a place in the list means is not
// known yet. LastPersistenceError() says why the history is missing.
bool FarmTracker::DeleteRunAt(int idx) {
    if (!m_HistoryLoaded) return false;
    if (idx < 0 || idx >= (int)m_MapRuns.size()) return false;
    if (idx == m_ActiveRunIdx) return false;
    if (!PersistenceResult(m_db.DeleteRun(m_MapRuns[idx].dbId))) return false;
    EraseRunAt(idx);
    return true;
}

bool FarmTracker::DeleteArchivedSession(int sessionId) {
    if (!m_HistoryLoaded) return false;
    if (!PersistenceResult(m_db.DeleteSession(sessionId))) return false;
    for (int i = (int)m_MapRuns.size() - 1; i >= 0; i--) {
        if (m_MapRuns[i].archived && m_MapRuns[i].sessionId == sessionId) {
            EraseRunAt(i);
        }
    }
    return true;
}

bool FarmTracker::DeleteAllArchived() {
    if (!m_HistoryLoaded) return false;
    if (!PersistenceResult(m_db.DeleteAllArchived())) return false;
    for (int i = (int)m_MapRuns.size() - 1; i >= 0; i--) {
        if (m_MapRuns[i].archived) {
            EraseRunAt(i);
        }
    }
    return true;
}

bool FarmTracker::HasMeaningfulActivity(const MapRun& run) {
    return !run.loot.empty() || run.durationSec >= 10 || run.goldGain > 0 ||
        run.hivebloodGain > 0 || run.beaconGain > 0 || run.KillsTotal() > 0;
}

void FarmTracker::EraseRunAt(int idx) {
    const auto id = m_MapRuns[idx].dbId;
    m_DirtyRunIds.erase(id);
    m_PendingDiscards.erase(id);
    m_MapRuns.erase(m_MapRuns.begin() + idx);
    if (idx == m_ActiveRunIdx) m_ActiveRunIdx = -1;
    else if (idx < m_ActiveRunIdx) --m_ActiveRunIdx;
    // Other runs without an id can still wait for their insert: their common mark stays.
    for (const auto& run : m_MapRuns) if (run.dbId == 0) m_DirtyRunIds.insert(0);
    MarkHistoryChanged(true);
}

bool FarmTracker::PersistenceResult(bool success) {
    if (!success) {
        m_LastPersistenceError = m_db.LastError();
        if (m_LastPersistenceError.empty()) m_LastPersistenceError = PluginSDK::I18n::Key("stats_error_not_saved");
    } else if (!HasUnsavedChanges()) m_LastPersistenceError.clear();
    return success;
}

void FarmTracker::MarkRunDirty(const MapRun& run) {
    m_DirtyRunIds.insert(run.dbId);
    MarkHistoryChanged();
}

void FarmTracker::MarkHistoryChanged(bool structure) {
    if (structure) {
        ++m_HistoryStructureRevision;
        ++m_HistoryRevision;
        m_LastHistoryPublish = Clock::now();
        m_HistoryPending = false;
    } else {
        m_HistoryPending = true;
        PublishHistoryChanges();
    }
}

void FarmTracker::PublishHistoryChanges() {
    const auto now = Clock::now();
    if (m_HistoryPending && now - m_LastHistoryPublish >= std::chrono::seconds(1)) {
        ++m_HistoryRevision;
        m_LastHistoryPublish = now;
        m_HistoryPending = false;
    }
}

bool FarmTracker::Save() {
    m_LastSaveAttempt = Clock::now();
    if (!m_HistoryLoaded && !LoadHistory()) return false;
    if (!m_db.IsOpen() && !PersistenceResult(m_db.Open(m_dir))) return false;
    // A discarded run leaves the memory only once the database deleted it, or it would come back with the
    // next start.
    while (!m_PendingDiscards.empty()) {
        const auto id = *m_PendingDiscards.begin();
        if (!PersistenceResult(m_db.DeleteRun(id))) return false;
        m_PendingDiscards.erase(id);
        for (int i = (int)m_MapRuns.size() - 1; i >= 0; --i)
            if (m_MapRuns[i].dbId == id) EraseRunAt(i);
    }
    const int seconds = SessionActiveSec();
    bool metaSaved = false;   // every run SaveState also writes the session meta
    for (auto& run : m_MapRuns) {
        if (run.dbId != 0 && m_DirtyRunIds.find(run.dbId) == m_DirtyRunIds.end()) continue;
        const auto oldId = run.dbId;
        if (!m_db.SaveState(&run, seconds, m_CurrentSessionId)) {
            m_DirtyRunIds.insert(run.dbId);
            return PersistenceResult(false);
        }
        metaSaved = true;
        m_DirtyRunIds.erase(oldId);
        if (oldId == 0) MarkHistoryChanged(true);
    }
    if (!metaSaved && !PersistenceResult(m_db.SaveState(nullptr, seconds, m_CurrentSessionId))) return false;
    m_DirtyRunIds.clear();
    m_MetaDirty = false;
    m_LastPersistenceError.clear();
    return true;
}
