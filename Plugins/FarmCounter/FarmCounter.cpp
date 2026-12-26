// The plugin's shell: owns the modules of src/, wires them together and dispatches the SDK's hooks.
#include "../../POEFixer/plugin_sdk/PluginSDK.h"
#include "src/lang_en.generated.h"   // the embedded English: once per DLL, after PluginSDK.h
#include <imgui.h>

#include "src/FarmTypes.h"
#include "src/FrameGate.h"
#include "src/ToneGate.h"
#include "src/PriceProvider.h"
#include "src/IconTextures.h"
#include "src/ResourceReaders.h"
#include "src/KillCounter.h"
#include "src/ZoneNames.h"
#include "src/Persistence.h"
#include "src/FarmTracker.h"
#include "src/ui/Overlay.h"
#include "src/ui/Settings.h"
#include "src/ui/StatisticsView.h"
#include "src/ui/ZonesView.h"
#include "src/StatisticsModel.h"

#include <d3d11.h>
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <filesystem>
#include <vector>
#include <cmath>
#include <cstring>

// The beacon chime: a sine-wave WAV generated in memory and played through PlaySound.
class TonePlayer {
public:
    // freq = Hz, durationMs = milliseconds, volume = 0.0-1.0. PlaySound has one voice per process, and
    // the host plays the trade notification with it: the chime gives way to a sound already playing.
    void Play(int freq, int durationMs, float volume) {
        const uint64_t now = ::GetTickCount64();
        if (m_gate.Playing(now)) return;
        const int sampleRate = 44100;
        const int numSamples = sampleRate * durationMs / 1000;

        struct WavHeader {
            char     riff[4]      = {'R','I','F','F'};
            uint32_t chunkSize;
            char     wave[4]      = {'W','A','V','E'};
            char     fmt[4]       = {'f','m','t',' '};
            uint32_t fmtSize      = 16;
            uint16_t audioFormat  = 1;   // PCM
            uint16_t numChannels  = 1;
            uint32_t sampleRateF;
            uint32_t byteRate;
            uint16_t blockAlign   = 2;
            uint16_t bitsPerSample= 16;
            char     data[4]      = {'d','a','t','a'};
            uint32_t dataSize;
        };

        const uint32_t dataSize = (uint32_t)(numSamples * 2);
        m_samples.resize(sizeof(WavHeader) + dataSize);

        WavHeader hdr;
        hdr.chunkSize    = 36 + dataSize;
        hdr.sampleRateF  = sampleRate;
        hdr.byteRate     = sampleRate * 2;
        hdr.dataSize     = dataSize;
        std::memcpy(m_samples.data(), &hdr, sizeof(WavHeader));

        int16_t* samples = reinterpret_cast<int16_t*>(m_samples.data() + sizeof(WavHeader));
        float amp = std::clamp(volume, 0.f, 1.f) * 32767.f;
        const int fadeLen = (std::max)(1, numSamples / 10);
        for (int i = 0; i < numSamples; i++) {
            // The last tenth fades out: a tone cut off clicks.
            float env = (i > numSamples - fadeLen)
                ? (float)(numSamples - i) / (float)fadeLen
                : 1.f;
            samples[i] = (int16_t)(amp * env * std::sin(2.f * 3.14159265f * freq * i / sampleRate));
        }

        // SND_ASYNC: Windows goes on reading m_samples after this call returns (ToneGate).
        if (PlaySoundA(reinterpret_cast<LPCSTR>(m_samples.data()), nullptr,
                       SND_MEMORY | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP))
            m_gate.Started(now, durationMs);
    }

    // Before the plugin can be unloaded. A sound that is not ours is left alone.
    void Stop() {
        if (m_gate.Playing(::GetTickCount64())) PlaySoundW(nullptr, nullptr, 0);
        m_gate.Stopped();
    }

private:
    std::vector<uint8_t> m_samples;
    ToneGate m_gate;
};

class FarmCounterPlugin : public PluginSDK::Plugin {
public:
    const char* GetName() const override { return "FarmCounter"; }

    // The overlay is wanted for what is drawn (RenderOverlay): the counter, or the beacons' own window.
    // Runs are recorded without it, too: the host calls DrawUI either way.
    bool WantsOverlay() const override {
        return m_settings.showWindow || (m_settings.itShow && m_settings.itSeparate);
    }

    void OnEnable(bool /*isGameAttached*/) override {
        m_dir = DirectoryPath();                       // the plugin's root: the modules append their subpaths
        ReadSettings();
        ReadPrices();
        ReadZones();
        if (ctx()->ImGuiContext)
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        m_prices.SetContext(ctx());
        m_icons.SetDevice(static_cast<ID3D11Device*>(ctx()->D3DDevice));
        m_icons.LoadCurrencyIcons();
        PumpIcons();                // radar monster icons for the kill counter
        m_tracker.Init(ctx(), &m_prices, &m_zones, m_dir);
        m_tracker.OnEnable();                               // loads the history from the folder Init was given
        ctx()->Log.Info((std::string("FarmCounter ") + PluginSDK_GetInfo()->version + " enabled").c_str());
    }

    void OnDisable() override {
        if (m_settingsDirty) SaveSettings();
        if (m_prices.CustomUnsaved()) ReadPrices();
        m_tone.Stop();
        m_tracker.OnDisable();
        m_icons.Release();
        ctx()->Log.Info("FarmCounter disabled");
    }

    void DrawUI() override {
        if (ctx()->ImGuiContext)
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        PumpIcons();   // the host may install (new) radar icons at any time: follow its revision
        RetryLockedFiles();

        // Only the kill counter needs entities: asking for monsters alone saves copying the strings of
        // every item on the ground each frame.
        auto snap = ctx()->Game.GetSnapshot(PluginSDK::EntityType::Monster);
        const FrameKind kind = ClassifyFrame(snap);
        if (kind != FrameKind::Live) {
            // None of these is active farming time: the clock anchors stay frozen until a live
            // frame, and nothing is drawn (the Esc menu covers the game, too).
            m_tracker.SetPaused(true);
            m_tracker.PauseExperience(kind == FrameKind::Detached);
            return;
        }
        m_tracker.SetPaused(false);

        m_kills.Update(snap);
        m_resources.Tick(ctx(), !snap.IsTown && !snap.IsHideout, snap.AreaChangeCounter);
        m_tracker.OnFrame(snap, m_resources.Hiveblood(), m_resources.Incursion(),
                          m_resources.Gold(), &m_kills);
        m_tracker.UpdateExperience(snap);

        // Lifetime counts change with history structure, not with every draw.
        if (m_countRevision != m_tracker.HistoryStructureRevision()) {
            m_lifetimeCounts = FarmStatistics::CountCategories(m_tracker.Runs(),
                [this](const std::string& raw) { return m_zones.CategoryKey(raw); });
            m_countRevision = m_tracker.HistoryStructureRevision();
        }
        if (m_countMapName != m_tracker.MapZoneName()) {
            m_countMapName = m_tracker.MapZoneName();
            m_countCategory = m_zones.CategoryKey(m_countMapName);
        }
        const auto count = m_lifetimeCounts.find(m_countCategory);

        // The chime when the Atziri beacons grow.
        const ResourceReaders::ItState it = m_resources.Incursion();
        if (m_lastTokens >= 0 && it.ok && it.cur > m_lastTokens && m_settings.itSound)
            m_tone.Play(880, 120, m_settings.itVolume);
        m_lastTokens = it.ok ? it.cur : -1;

        const PriceProvider::Rates rates = m_prices.CurrentRates();
        OverlayDeps od{
            &m_tracker, rates, SessionTotal(rates), &m_icons, &m_kills, &m_resources, &m_zones,
            &m_settings, m_settingsOpen, &m_settingsOpen,
            count != m_lifetimeCounts.end() ? count->second : 0, &m_countCategory,
            &ctx()->Overlay
        };
        const bool hadWindow = m_settings.showWindow;
        const bool hadSeparate = m_settings.itSeparate;
        RenderOverlay(od);
        // A window's gear menu (Close) turned its show setting off: save it as any setting.
        if ((hadWindow && !m_settings.showWindow) || (hadSeparate && !m_settings.itSeparate)) {
            m_settingsDirty = true;
            SaveSettings();
        }
    }

    void DrawSettings() override {
        // A separate menu window draws the settings in its own ImGui context.
        if (ctx()->ImGuiContext)
            ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
        m_settingsOpen = true;                          // RenderOverlay resets it (OverlayDeps)
        SettingsDeps sd{
            &m_tracker, &m_prices, &m_settings, &m_settingsDirty, &m_zones, &m_kills, &m_resources, &m_icons, m_dir,
            [this](float vol) { m_tone.Play(880, 200, vol); }, &m_statisticsView, &m_zonesView
        };
        RenderSettings(sd);
        // Saved once a change is complete: a slider changes its value on every frame of a drag.
        if (m_settingsDirty && !ImGui::IsAnyItemActive() && ::GetTickCount64() >= m_saveSettingsAt) SaveSettings();
    }

    // Also the host's call every minute, before a disable and at exit: an unchanged file is not touched.
    void SaveSettings() override {
        // Settings that could not be read are not replaced by the defaults, only by the user's own change.
        if (IsUnread(m_settingsFile) && !m_settingsDirty) return;
        if (::SaveSettings(m_dir, m_settings)) {
            m_settingsDirty = false;
            m_settingsFile = StoredFile::Loaded;
        } else {
            m_saveSettingsAt = ::GetTickCount64() + kRetryFileMs;   // a full disk is not tried every frame
        }
    }

private:
    void ReadSettings() {
        OverlaySettings stored = m_settings;
        const StoredFile before = m_settingsFile;
        const StoredFile read = ::LoadSettings(m_dir, stored);
        if (KeepsMemory(before, read)) return;
        // Unread at the start: the defaults, with the beacon sound LoadSettings chose for an earlier user.
        if (!IsUnread(read) || before == StoredFile::NotRead) m_settings = stored;
        m_settingsFile = read;
        Report("config/settings.json", before, read);
    }
    void ReadPrices() {
        const StoredFile before = m_prices.CustomFile();
        ::LoadCustomPrices(m_dir, m_prices);
        Report("config/custom_prices.json", before, m_prices.CustomFile());
    }
    void ReadZones() {
        const StoredFile before = m_zones.File();
        m_zones.Load(m_dir);
        Report("zone_names.json", before, m_zones.File());
    }
    // A file another program held at the start (a backup, a synchronisation) is read once it is free, and
    // a custom price that could not be saved is saved then.
    void RetryLockedFiles() {
        const bool settings = m_settingsFile == StoredFile::Locked;
        const bool prices = m_prices.CustomFile() == StoredFile::Locked || m_prices.CustomUnsaved();
        const bool zones = m_zones.File() == StoredFile::Locked;
        if (!(settings || prices || zones) || ::GetTickCount64() < m_retryFilesAt) return;
        m_retryFilesAt = ::GetTickCount64() + kRetryFileMs;
        // Settings changed meanwhile are the user's latest word; what the file held stays as its backup.
        if (settings) { if (m_settingsDirty) SaveSettings(); else ReadSettings(); }
        if (prices) ReadPrices();
        if (zones) ReadZones();
    }
    void Report(const char* file, StoredFile before, StoredFile read) const {
        if (read == before) return;
        const char* what = read == StoredFile::Recovered ? "is damaged; its backup is used"
            : read == StoredFile::Damaged ? "is damaged and has no usable backup; a copy is kept as .corrupt"
            : read == StoredFile::Locked ? "is in use by another program; it is read as soon as it is free" : nullptr;
        if (what) ctx()->Log.Warn((std::string("[FarmCounter] ") + file + " " + what).c_str());
    }

    // The open session's runs and value: its history changes at most once a second, not with every draw.
    const FarmStatistics::SessionTotal& SessionTotal(const PriceProvider::Rates& rates) {
        const FarmStatistics::Currency currency{m_settings.overlayCurrency, rates.exalted, rates.divine};
        if (m_sessionRevision != m_tracker.HistoryRevision() || currency.kind != m_sessionCurrency.kind ||
            currency.exalted != m_sessionCurrency.exalted || currency.divine != m_sessionCurrency.divine) {
            m_sessionTotal = FarmStatistics::OpenSession(m_tracker.Runs(), currency);
            m_sessionCurrency = currency;
            m_sessionRevision = m_tracker.HistoryRevision();
        }
        return m_sessionTotal;
    }

    // The radar icon atlas follows the host's game data (desktop 371+; revision 0 on an older
    // host, which keeps the one load plus the retry while the file is absent).
    void PumpIcons() {
        m_icons.PumpRadarAtlas(ctx()->Lang.GameDataRevision(PSDK_GAMEDATA_GROUP_RADAR_ICONS), ::GetTickCount64());
    }

    std::filesystem::path m_dir;
    OverlaySettings       m_settings;
    PriceProvider         m_prices;
    IconTextures          m_icons;
    ResourceReaders       m_resources;
    KillCounter           m_kills;
    ZoneNames             m_zones;
    FarmTracker           m_tracker;
    StatisticsView        m_statisticsView;
    ZonesView             m_zonesView;
    std::unordered_map<std::string, size_t> m_lifetimeCounts;
    uint64_t              m_countRevision = UINT64_MAX;
    std::string           m_countMapName, m_countCategory;
    FarmStatistics::SessionTotal m_sessionTotal;
    FarmStatistics::Currency     m_sessionCurrency;
    uint64_t              m_sessionRevision = UINT64_MAX;
    TonePlayer            m_tone;
    static constexpr uint64_t kRetryFileMs = 5000;
    StoredFile            m_settingsFile = StoredFile::NotRead;
    uint64_t              m_retryFilesAt = 0;     // the next look at a file another program holds
    uint64_t              m_saveSettingsAt = 0;   // no save before this after a failed one
    bool                  m_settingsDirty = false;
    bool                  m_settingsOpen = false;
    int                   m_lastTokens   = -1;   // the beacon count of the frame before; -1 = not read
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() {
    return new FarmCounterPlugin();
}

extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) {
    delete p;
}

// Plugin info: the host checks it before CreatePlugin; the publish tool reads it.
POEFIXER_PLUGIN_INFO(
    "FarmCounter",
    "Farm Counter",
    "1.1.6",
    "POEFixer",
    "Records your map runs: loot value, map time, kills, gold and XP per hour, with run history and statistics per map type.")
