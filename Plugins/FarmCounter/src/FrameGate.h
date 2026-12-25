#pragma once
// FrameGate.h — what one frame of the host tells the counter, decided in one place.
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include <string>

enum class FrameKind {
    Detached,       // no game: its progress meanwhile is unknown
    Paused,         // the Esc menu: a real pause in solo play
    OutOfGame,      // login, character selection, loading
    Unidentified,   // in game, but the host has not read which area this is yet
    Live,
};

// The host prints the area hash as eight hex digits. Right after an area change the game can leave the
// field at 0 for some ticks, with the new area's name already there: no map has that identity.
inline bool IsAreaIdentified(const std::string& hash) {
    return hash.find_first_not_of('0') != std::string::npos;
}

inline FrameKind ClassifyFrame(const PluginSDK::Snapshot& snap) {
    if (!snap.IsAttached) return FrameKind::Detached;
    // The controller UI opens the Esc menu as a game state of its own; the mouse UI of Path of Exile 2
    // 1.0 opens it as a panel over the running game, which only IsPaused tells.
    if (snap.State == PluginSDK::GameState::Escape || snap.IsPaused) return FrameKind::Paused;
    if (snap.State != PluginSDK::GameState::InGame) return FrameKind::OutOfGame;
    return IsAreaIdentified(snap.CurrentAreaHash) ? FrameKind::Live : FrameKind::Unidentified;
}
