#pragma once
// ZoneClassify.h — pure zone-name classification. std-only.
#include <string>
#include "ZoneCatalog.h"

struct ZoneKind { bool isHideout = false, isMap = false, isPassThrough = false; };

inline ZoneKind ClassifyZone(const std::string& n) {
    ZoneKind k;
    // League hubs the game flags as atlas maps although nothing is farmed there: Alva's Vaal Ruins in
    // front of the Temple and the Breach monastery (Monastery of the Keepers), one room each with
    // characters and a stash. Like a town they suspend the run, so a trip there and back resumes it.
    if (n == "IncursionHubEndgame" || n == "ChayulaLeague") return k;
    auto has = [&](const char* s){ return n.find(s) != std::string::npos; };
    if (const auto* entry = ZoneCatalog::Lookup(n)) {
        k.isHideout = entry->isHideout;
        if (k.isHideout || entry->isTown) return k;
        // These areas continue the parent's loot/XP visit. The independently
        // entered pinnacle and the Abyss hub/intro are deliberately excluded.
        k.isPassThrough = n == "Delirium_HungerBoss" || n == "Abyss_Depths1" ||
            n == "Abyss_Depths2" || n == "Abyss_Depths3" || n == "Abyss_Boss1" || n == "Abyss_Boss2";
        if (k.isPassThrough) return k;
        // Existing FarmCounter intent: temples and expedition subareas remain
        // farm visits even where the game's atlas-map flag is false. So is The Last
        // Bastion, the unclaimed castle of the Conquerors: a level 80 battle with the
        // reward chest of the other castles.
        k.isMap = entry->isMapArea || n == "IncursionTemple" || n == "IncursionTemplePresent" ||
            n == "Conquerors_Castle_Unclaimed" || n.starts_with("ExpeditionSubArea_");
        return k;
    }
    // MapHideout*_Claimable are combat areas (WorldAreas IsHideout = 0).
    k.isHideout     = has("Hideout") && !has("_Claimable");
    if (k.isHideout) return k;
    k.isPassThrough = has("Abyss") || has("abyss") || has("Delirium_HungerBoss");
    k.isMap = !k.isHideout && (
        has("Map") || has("ExpeditionLogBook_") || has("ExpeditionSubArea_") ||
        has("Delirium_") || has("RitualLeagueBoss") || has("ChayulaLeague") ||
        has("IncursionTemple"));
    return k;
}
