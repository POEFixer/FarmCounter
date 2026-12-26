# FarmCounter

FarmCounter records map runs, signed loot changes, prices, map time, kills,
gold, Hiveblood and Atziri beacons. XP/hour and current-map XP are independent
overlay measurements.

## What counts as loot

Loot is what the backpack gains or loses during a map run. Items moved between
the backpack and an open stash, your own or the guild's, do not count in either
direction: what you take out is not added, and loot you put away stays in the
run's total. This matters in areas that have a stash of their own, such as The
Burning Monolith and the other pinnacle areas or the Simulacrum. Drops picked up
right before or after a stash visit count, and an item still held on the cursor
when the stash closes belongs to the backpack.
Hiveblood and beacons spent between two visits of a map do not lower its gain.

Towns, hideouts, the Vaal Ruins in front of Atziri's Temple and the Monastery of
the Keepers are not map runs. A visit there pauses the current run; going back
into the same map or Temple continues it.

## Atziri beacons

The counter of Atziri beacons (N / 60) goes up after a Vaal Beacon on a map. On
the Atziri tab, **Sound on beacon gain** plays a short beep each time it does;
**Volume** and **Test** appear below the box once it is ticked. The box is off when
you install the plugin. Up to version 1.1.5 it was on: whoever had the plugin
before 1.1.6 keeps the setting they had.

## Statistics

Choose a map type on the left to compare all recorded runs of that type.
Simulacrum arenas are grouped together while retaining their individual arena
names. Use session and time filters to narrow the history, and sort the run
table by profit, duration, rate or other columns. The optional recent-run chart
shows the latest completed runs; scrolling the table reaches the full selection.

Select a run for its complete loot, resources and map modifiers. Loot totals
combine the selected runs at their stored item values, including spending.
Exalted display uses each run's saved exchange rate. Divine display converts
stored chaos values using the currently available divine rate. Summary values
and individual rows follow the same conversion. Average, best and worst values
exclude the unfinished current run; totals include it.

New session archives current records and starts a fresh counting segment on
the current map. It does not require leaving that map or erase older sessions.
A reset in town/hideout starts recording on the next map. The reset uses the
latest validated inventory boundary, so existing inventory is not counted again.
XP/hour reset remains separate. Deleting history asks for confirmation right where
it was asked: on the run's line under Run details for Delete run, under the buttons in the
sidebar for a session or the whole archive. The archive holds only the runs of
sessions closed with New session: Delete all archived stays off until there are
some, and says so. The active or suspended run cannot be deleted while it is
resumable.

The overlay's repeat-arrow icon marks the count of recorded runs in that map category
across saved sessions, including the current run. Returning through hideout
resumes the same record; New session deliberately creates a new record.

## Zones

Zones controls friendly display names in the overlay and history. Current game
names are built in; custom aliases take precedence without changing map identity
or merging unrelated maps. Search for an area and click Edit, then Save or press
Enter. Reset restores the game name. All areas expands the default map/visited
list; unused entries are hidden unless requested. Unknown future area IDs can
be added manually. Existing `zone_names.json` aliases are preserved.

The catalog is generated from the game's own area data and refreshed after
game patches.

## Saved data and host compatibility

History lives in `data/farmstats.db`; settings and custom prices live under
`config/`. Keep these files when replacing the plugin DLL. While the overlay
runs, `farmstats.db-wal` and `farmstats.db-shm` sit next to `farmstats.db`; keep
the three together (or close the overlay first) when you copy the data folder.
Database write errors are shown in Statistics; a failed reset/delete keeps the
previous state.

Use the matching updated Fixer executable and FarmCounter DLL. The current host
supplies a coherent inventory snapshot with readiness, scan stamp and area
counter; this distinguishes an empty backpack from unread or stale data.
Older SDK v6 hosts remain load-compatible, but their conservative fallback
cannot validate empty inventory readings.
