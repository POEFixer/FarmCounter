#pragma once
// The counter on the game's screen: header (map, timer, profit), session line, kills, XP, resources and
// loot list, plus the beacons' own window. It only draws; what comes from the saved history is handed in by
// the shell from its caches, so drawing never walks it.
//
// Both windows are the host's information windows (PluginInfoWindow.h): the host keeps their places and
// draws their gear menu, whose Close clears settings->showWindow / itSeparate (the shell saves that).
#include "../FarmTracker.h"
#include "../PriceProvider.h"
#include "../IconTextures.h"
#include "../KillCounter.h"
#include "../ResourceReaders.h"
#include "../ZoneNames.h"
#include "../Persistence.h"
#include "../StatisticsModel.h"

// Everything belongs to the shell. May be null: zones (the areas' ids are shown then), outSettingsConsumed
// and currentMapCategory.
struct OverlayDeps {
    FarmTracker*      tracker   = nullptr;
    PriceProvider::Rates         rates;      // for settings->overlayCurrency; 0 = not known: shown as "--"
    FarmStatistics::SessionTotal session;    // the open session, as Statistics counts it
    IconTextures*     icons     = nullptr;
    KillCounter*      kills     = nullptr;
    ResourceReaders*  resources = nullptr;
    ZoneNames*        zones     = nullptr;
    OverlaySettings*  settings  = nullptr;

    // While the settings tab is drawn the counter in the game can be moved and takes the mouse; otherwise
    // clicks go through it to the game. Out of the game the host decides.
    bool  settingsOpenThisFrame = false;
    bool* outSettingsConsumed   = nullptr;   // the shell's flag, reset here: DrawSettings sets it with every frame
    size_t currentMapLifetimeRuns = 0;       // all recorded runs of currentMapCategory
    const std::string* currentMapCategory = nullptr;
    const PluginSDK::OverlayService* overlay = nullptr;   // ctx()->Overlay: the windows' host
};

void RenderOverlay(const OverlayDeps& d);
