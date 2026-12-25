#pragma once
// The plugin's settings tabs, the Statistics and Zones views among them. Everything they draw and change
// belongs to the shell; the history is changed only through FarmTracker.
#include "../FarmTracker.h"
#include "../PriceProvider.h"
#include "../ZoneNames.h"
#include "../KillCounter.h"
#include "../ResourceReaders.h"
#include "../IconTextures.h"
#include "../Persistence.h"
#include <filesystem>
#include <functional>

class StatisticsView;
class ZonesView;

struct SettingsDeps {
    FarmTracker*          tracker   = nullptr;
    PriceProvider*        prices    = nullptr;
    OverlaySettings*      settings  = nullptr;
    bool*                 settingsDirty = nullptr;   // set by every change; the shell saves when it is complete
    ZoneNames*            zones     = nullptr;
    KillCounter*          kills       = nullptr;
    ResourceReaders*      resources   = nullptr;
    IconTextures*         icons       = nullptr;
    std::filesystem::path dir;               // the plugin's root
    std::function<void(float)> onTestSound;  // (volume 0..1)
    StatisticsView* statisticsView = nullptr;
    ZonesView* zonesView = nullptr;

    void SettingsChanged() const { if (settingsDirty) *settingsDirty = true; }
};

void RenderSettings(const SettingsDeps& d);
