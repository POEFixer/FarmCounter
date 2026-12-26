#pragma once
// The overlay settings and the custom prices on disk: JSON files under <dir>/config/ (ConfigFile.h). While
// one of them does not exist yet, the .txt file of the older format is read. The history is FarmDb's.
// This header is std-only.
#include "FarmTypes.h"
#include <filesystem>

class PriceProvider;

struct OverlaySettings {
    bool  showItems         = true;
    int   visibleItemRows   = 10;
    bool  showUnpriced      = false;
    bool  showProfitPerHour = true;
    bool  showXpPerHour     = true;
    bool  goldShow          = true;
    int   overlayCurrency   = 0;     // 0 exalted, 1 divine, 2 chaos
    float windowAlpha       = 0.9f;
    bool  showWindow        = true;  // the counter window (its gear menu's Close turns it off)
    // Window positions from before POEFixer 366 (-1 = never placed). Nothing changes them any more: they
    // seed the host's window store once (InfoWindowOptions::legacyPos).
    float windowPosX        = -1.0f;
    float windowPosY        = -1.0f;
    bool  itShow            = true;  // it*: the Atziri beacons
    bool  itSound           = false; // on for an earlier user without a stored value (LoadSettings)
    float itVolume          = 0.5f;
    bool  itSeparate        = false; // in their own window (its Close turns this off)
    float itOverlayX        = -1.0f; // as windowPosX
    float itOverlayY        = -1.0f;
    bool  hbShow            = true;  // hb*: Hiveblood
    bool  kcShow            = true;  // kc*: the kills line; this one switches it as a whole
    bool  kcShowNormal      = true;
    bool  kcShowMagic       = true;
    bool  kcShowRare        = true;
    bool  kcShowUnique      = true;
    bool  kcShowRogue       = true;
    bool  hbWarnNearCap     = true;  // flashes from hbWarnThreshold on
    int   hbWarnThreshold   = 95000; // 50000..100000
    bool  hbShowMapGains    = true;
};

// config/settings.json. `out` keeps its values when the file cannot be read, except itSound: the sound was
// on by default before 1.1.6, so whoever has a settings file without a readable value for it keeps it on.
// Saving returns false when nothing could be written.
StoredFile LoadSettings(const std::filesystem::path& dir, OverlaySettings& out);
bool SaveSettings(const std::filesystem::path& dir, const OverlaySettings& s);

// config/custom_prices.json. pp.CustomFile() tells how the reading went. While the file is locked nothing
// is saved: its prices would be lost. A change that could not be written stays in memory
// (pp.CustomUnsaved()); the next Load writes it, joined with the prices of a file that was locked and can
// be read by then. The shell repeats that Load until it works.
void LoadCustomPrices(const std::filesystem::path& dir, PriceProvider& pp);
bool SaveCustomPrices(const std::filesystem::path& dir, PriceProvider& pp);
