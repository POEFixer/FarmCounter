# Changelog

## 1.1.7

- Built with the plugin SDK headers of POEFixer 438. Nothing changes in what the plugin does.

## 1.1.6

- The sound after a Vaal Beacon is off when you install the plugin. To hear it, tick "Sound on beacon gain" on the plugin's Atziri tab. If you already had the plugin, your setting stays as it is.

## 1.1.5

- Drops picked up right before you take a portal, or right after you come back to the map, are counted, and nothing is counted twice after a return.
- The map and session timers stop in the Esc menu of Path of Exile 2 1.0.
- The overlay and Statistics show the same values. Without price data they show -- instead of a wrong amount.
- Settings, custom prices, zone names and the history survive a full disk or a file another program holds. A damaged file is read from its backup.
- Saved runs keep their loot icons when the program's folder is moved.
- Less work in maps without the beacon counter and beside many monsters.

## 1.1.4

- A drop picked up right after you close a stash is counted: the counter sees that it vanished from the ground.
- An item you still hold on the cursor when the stash closes is no longer counted as loot when you put it into the backpack later.
- On a slow PC, a drop picked up just before you open a stash is counted.

## 1.1.3

- Items you move between the backpack and a stash are no longer counted, wherever the stash stands: at the entrance of The Burning Monolith and the other pinnacle areas, in the Simulacrum, in a claimed hideout map. What you take out is not added to the loot, and loot you put away stays in the run's total instead of being subtracted. This works for your own stash and the guild stash.
- The Vaal Ruins (in front of Atziri's Temple) and the Monastery of the Keepers are no longer recorded as maps. A visit there pauses the current run, and going back into the same Temple or map continues it.
- Hiveblood and Atziri beacons you spend between two visits of the same map no longer lower the gain of its run.
- Runs recorded before this version keep their values: delete such a run in Statistics if its total is wrong.

## 1.1.2

- Path of Exile 2 patch 1.0.1: two hideouts are shown by their new names (Edge of Corruption Hideout, The Fractured Church Hideout).

## 1.1.1

- The Last Bastion (the unclaimed castle) is counted as a map: its loot, kills, gold and time are recorded, and so is the item you take from its War Spoils chest. In the other Conquerors battles of the endgame the item taken from the chest was already counted, as soon as it is in your backpack.

## 1.1.0

- Rare items no longer get the price of a unique. An identified rare (for example a rare Sapphire named "Oblivion Hope") was counted at the price of the most expensive unique on its base, hundreds of divines. Such an item now has no price unless you set one in Custom Prices.
- Runs recorded before this version keep the values they were saved with: delete such a run in Statistics if its total is wrong.

## 1.0.9

- Path of Exile 2 patch 1.0.0c: the zone list follows the game, so the maps the patch enabled or renamed are shown by their names (Cabaret, Cloister, Domicile, Ghetto, Mausoleum, Mezzanine, Plaza, Septic, Wharf and others).

## 1.0.8

- Path of Exile 2 1.0: the zone list is regenerated from the 1.0 game data, so the new campaign areas, maps and endgame areas are recognised by name.

## 1.0.7

- Built with the current plugin SDK headers (desktop 396: the Well of Souls offers; desktop 395: merchant tab listings and item granted skills). Nothing changes in what the plugin does.

## 1.0.6

- Statistics: "Delete all archived" says why it is off while nothing is archived yet (the archive holds only the runs of sessions closed with "New session"): a note under the button and a tip on it. With an archive, its tip says what it deletes.
- Statistics: the question that confirms a delete appears where it was asked, on the run's line under "Run details" for "Delete run" and under the buttons in the sidebar for a session or the whole archive, instead of one line at the top of the tab that was easy to miss.
- Choosing another run drops a delete question about the previous one.

## 1.0.5

- Knows the zones added by game update 0.5.5f: its zone list follows the game's.

## 1.0.4

- Built with the current plugin SDK: a controller that is not XInput reports no port (-1) even when ready.

## 1.0.3

- Follows the program language (ten languages).
- The notes in the Settings tab wrap at the tab's edge instead of running past it, and the "Visible item rows" slider leaves room for its label in a narrow tab.
- Loot is priced in every game language: items are priced by the item itself, not by the name the game shows (POEFixer 371 and later; an older POEFixer prices by name as before). A custom price set under an item's English name also applies.
- Each backpack item is priced once per area and price update instead of on every backpack read, so a full backpack costs no frame time.
- The Custom Prices tab lists as unpriced only the items the counter could not price: an item priced in a non-English game is no longer listed there (a custom price set on its game name would have replaced its market price).
- The kill counter's monster icons appear on a fresh install as soon as POEFixer has downloaded them, and follow later icon updates without a restart.
- The trend chart's date range no longer cuts a translated "unknown date" text in the middle of a character.

## 1.0.2

- Works with the separate menu window (POEFixer 366): the host hands the plugin the right drawing context for its settings tab and for its overlay.
- The settings tab also sets its drawing context itself, so it draws in the right window with the menu in a separate window.
- Its windows (the counter and the separate Atziri beacons bar) now have the POEFixer gear menu (POEFixer 366): lock them, take them out of the game onto any screen, reset their position or close them; their places are remembered separately in and out of the game.
- New setting "Show the counter window" (Settings tab); the counter's Close turns it off. Closing the separate beacons bar turns "Show as separate window" off, so the beacons go back into the counter window. Out of the game the counter stays movable and does not hide on mouse hover.

## 1.0.1

- Rebuilt with the updated plugin SDK headers (POEFixer 365 adds optional calls for UI control names, stash objects and tabs, wider entity scans and the host automation flag). No change in what the plugin does.

## 1.0.0

- First versioned release.
- The version now shows in the plugin header of the Plugins tab instead of inside the settings.
