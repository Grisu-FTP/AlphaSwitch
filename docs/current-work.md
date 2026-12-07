# Current work

Last verified: 2026-12-07. A compact handoff, not a substitute for inspecting the current diff or
`git log`. The history of each change is in the commits; this file keeps only what is still open.

## State

* Everything except console-to-console play is confirmed working on Switch and Switch 2 hardware
  (2026-12-07).
* The core is the `AlphaCore/` submodule (`Grisu-FTP/AlphaCore`, public), shared with 3DAlpha and
  AlphaU; all three point at `f675350`. AlphaCore's `main` has `3950380` (furnace flame after a
  reload, remote walkers overshooting their stops), which no port's pointer includes yet.
* CI builds every `versions/*.json` for both consoles (NSPs for the Switch only, needing the
  `SWITCH_PROD_KEYS_B64` secret) and publishes a release `R<n>` from `main`.

## Not checked on hardware: console-to-console play

Dropped items on guests are confirmed. Everything else between consoles has only host tests:

* **Joining and the lobby**: login over AlphaComputer protocol 6 (`Hello`'s port tag, `alphaswitch`
  / `alphaswitch2`), the clock fix in `ac::Client::advanceClock`, not sinking a block on join
  (`Teleport::feetY`), guest fog easing to the rings that have arrived (`completeRadius`).
* **Remote movement**: mob smoothing on guests (`PlayerBody::moveFeet`), and once the pointer
  includes `3950380`, the `ServerTrack::kOnFoot` stop prediction.
* **Guests as players in the host's world**: plates, cacti, footsteps, mobs hunting and striking
  guests, spawners, shoving in both directions, held items, jukeboxes.
* **Vehicles and objects**: boats, carts (chest and furnace carts too), falling blocks and lit TNT
  (fuse in the yaw byte), riding and handing the wheel over, blasts hurting guests, arrows and
  snowballs crossing the link.
* **Chunk entities while hosting**: a column moving between grid and served area re-announces its
  entities to guests under new ids.
* Improved slabs as a guest: protocol 2 carries no click height, so a guest's side click always
  places a bottom slab (by design, not a bug).

AlphaComputer reads protocols 5 and 6; as of 2026-12-05 its migration 7 (hours per console and
port) was not deployed on ac.grisu-ftp.de.

## Not done

* Snowballs do not hit the player or other players.
* The jar's rain-splash particles and the clouds' fast (flat) path are not ported; in third person
  the clouds follow the camera, not the player.
* The inventory figure's light directions are the raw vectors; the jar turns them 135 degrees.
* Raising `WorldServer::kViewDistance` (6) needs a ring-by-ring owed list in `rebuildView` first,
  and both ends must ship the same constant.
* `3DAlphaCreatedIn`/`SavedIn` and a pack's game version are recorded but not shown or acted on
  beyond the red/green version dots.
* Switch 2: Nmouse is not started (see `libounce/include/switch2/services/`); there is no Switch 2 NSP.
* The diorama, skins and pack preview screens (`menu_preview.*`) are switched off, kept for a
  planned Wii U GamePad-style second-screen mode.
