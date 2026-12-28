# Current work

Last verified: 2026-12-28. A compact handoff, not a substitute for inspecting the current diff or
`git log`. The history of each change is in the commits; this file keeps only what is still open.

## State

* Everything except console-to-console play is confirmed working on Switch and Switch 2 hardware
  (2026-12-07).
* The core is the `AlphaCore/` submodule (`Grisu-FTP/AlphaCore`, public), shared with 3DAlpha and
  AlphaU. All three point at `e4f4047`.
* CI builds every `versions/*.json` for both consoles (NSPs for the Switch only, needing the
  `SWITCH_PROD_KEYS_B64` secret) and publishes a release `R<n>` from `main`.

## The tag behind a name shows only when a name is shared (2026-12-28), not on hardware

**Uncommitted, here and in `AlphaCore/`.** AlphaComputer calls a player with no linked account `Steve#A456`. The `#A456` is now
drawn only while two people in the session share the name in front of it, and in grey (`core/net/name_tag.hpp`): over heads, in
chat and join lines, and in the host's Players list. The wire and the saves keep the whole name. The host decides for chat, so
an older host still sends every tag. A guest is not told of extra split screen players elsewhere until they are in view.

* To check: two unlinked consoles with the same name and with different ones; the grey against the ground and in chat.

## Still water is merged (2026-12-28), tried on hardware

**Uncommitted, here and in `AlphaCore/`.** Flat tops of still water with the same height and light become quads of up to
4 x 4 blocks (`MeshBuilder::setMergeStillWater`, off by default; `App::prepareWorld` and `Seat::enter` turn it on). They are
the end of the translucent range (`MeshRanges::stillWaterBytes`) and are drawn with `Renderer::stillWater_`, 2 x 2
copies of the animated tile, repeating. A section with other translucent faces as well (flowing or sloped water, ice)
is two draws instead of one.

The 3DS prototype of the same mesher (`3DAlpha/build/compare/water-merge.patch`) measured, frame/CPU/GPU in ms: over an ocean
33/16.6/24.5 to 26.4/16.2/16.6, at a coast 31/15/24 to 28/18/20. On the Switch the
user read, at 64 chunks, about 300 MB less RAM and about 2 fps more, "not really noticeable" (2026-12-28). Which
RAM line is not known: the mesh arena is one block sized by the distance, so merging lowers `Meshes: used`, not `RAM (heap)`.

* To check, docked and handheld: thin lines in the water near shores; the water's animation, and after a pack
  change; fog on water far away and from below; a split screen; frame time over an ocean and at a coast.

## Less work for the same picture (2026-12-28), not on hardware

**Uncommitted, here and in `AlphaCore/`.** Savings found by reading; none has been measured on a console.

* `WorldStreamer::refreshSlate` does not walk the grid when the scans before it found nothing to generate.
* The animated tiles go to the GPU as a few rectangles (`DirtyRects`, `Texture::flushRects`), not as one band of rows.
* The music decoder looks at its ring every 100 ms once it is well filled, not every 10; a stop wakes it at once.
* `Hud`: a moving compass needle redraws the hotbar only when a compass is in it.
* `TickWorld::setDataRaw`: the age of a sapling, cane, cactus or fire, and how wet farmland is, no longer remesh
  (`dataIsDrawn`); farmland turning wet or dry still does.
* To check: fire, water, lava and the compass still move, also in a split screen and after a pack change; music without
  gaps, turned off in Options and at the end of a track; new ground is still generated while walking;
  the needle in the hotbar, also just after picking the compass up; wheat growing.
  (`growth_mesh_test` runs a field for days: no unseen write changes the mesh, every wheat stage does.)
* Found by it and fixed: **wet farmland was drawn dry**, in every port. a1.1.2 gives its top tile 86 while the metadata is
  above 0 (`mi.a(int, int)`); `extract_blocks.py` now tables `metadataFaces` for it in `blocks.json`. To check: it is darker near water.
* `ChunkRenderer::beginFrame` keeps the last visibility walk while the camera and the field stand still
  (`SectionField::revision`). On a PC the walk is 0.5 ms at 32 chunks and 2 ms at 64. `cameraEffects` drops view bobbing
  below 1e-6, or the camera would take ten seconds to stop; now it is 1.3.
* Found by its test and fixed, older: a mesh evicted while its column was just out of range left its slot in the cell, so
  turning round at the edge could show a hole or another section's mesh (`SectionField::forgetMesh`).
* The `perf:` and `spike:` lines go to the log only while the Performance row is on (or the section timer is); the save is
  committed on the half minute only after a write (`userTouched`).
* `knownJoyCon2`: whether a pad is a Joy-Con 2 is asked when the controller changes, not for each pad every frame. To check:
  the pictures on the Controllers screen, for both kinds, after connecting, swapping and waking the console.
* **Grass under snow has its snowy sides** (tile 68, `block::snowyFaces`), in every port. It was drawn plain.
* `countResidency` adds up the columns' bytes over 16 frames, not all in every sixteenth (on a PC 2.2 ms in one frame at 64 chunks).
* A fluid that settles or wakes at the same level is no longer remeshed or relit (`TickWorld::setFluidForm`; `fluid_form_test`).
* The streamer classifies cells only after one was emptied or the centre moved, publishes round a generated column and
  not over the whole grid, and lists only the ground a step brings into reach.
* To check: lakes and lava settling, water meeting lava; walking fast into new ground, and turning back, at 32 and 64 chunks.
* To check: no missing or misplaced chunks standing still, turning, digging, with water flowing, in a split screen, at the
  edge of the render distance; ledges in a snowy world; a setting changed, the game closed from HOME, and still there.

## Online status (2026-12-28), not on hardware

**Uncommitted.** A console on an AlphaComputer account logs in from the title screen, so its friends see it (AlphaVita's feature; the core
half is AlphaCore `e4f4047`, `docs/online-play.md`, *The online status*). The login names the version of the game.
**The server has to be at protocol 11 first**: an older one refuses this build at `Hello`, for all online play.

* *Options > Profile > Online Status*: Show Status, Show only when Playing Online, Show Offline.
* *Extra Settings > Show Online Status*, off by default and per world, only there on an account with Show Status: friends
  see "singleplayer". An imported world starts with it off.
* `Menu::onRadio`: no login beside local wireless, pairing or gamepad mode. A guest of a split screen is not named in it.
* To check: the status within seconds of the start; nothing connecting on a console without an account; a world with it
  off dropping the status at once, and quitting too; all three settings; hosting, joining, Export and Import over the
  internet straight from the title screen; linking and unlinking; local play, a local copy and pairing
  while the status is up, and that it comes back once the Wi-Fi does.

## Notices on the Info screen (2026-12-26), not on hardware

The Info screen (Options, Info) now shows the notices as well as the credits: newlib, and each console's own system
library and graphics stack (`platform/port/about.cpp`, `newlib_notice.hpp`, `graphics_notice.hpp`). It is long, so left
and right turn a page. The text is wrapped once, when the screen opens.

* To check: the time it takes to open, and scrolling to the end, handheld and docked, on both consoles.

## Sneaking on a ladder, camera behind a window (2026-12-25), not on hardware

**Uncommitted, here and in `AlphaCore/`.** Sneaking stops the slide down a ladder (`PlayerBody::tick`, all three
ports once they move their core). The left stick click no longer changes the camera while a window has the buttons.

## Menus whose text ran over their buttons (2026-12-25), not on hardware

**Uncommitted, here, in `AlphaCore/` and in AlphaU** (`gui/menu_rows`: `RowGeometry::foot`, `scrollToRow`, a name without a value is clipped to its button;
a list opened on a paired line no longer hides its last row; `gui/world_menu`: `convertLayout`).
Convert World has its two buttons on one line under its text. A message or hint at the foot shortens the list above it.
On the pause menu a message goes under the heading, or to the foot where that is tight.

* To check: Convert World handheld, docked and at 150 % GUI scale, by pad and by touch; a refused login on Profile; a
  pack with a very long name.

## Export and Import World ask Local or Internet (2026-12-24), not on hardware

**Uncommitted, here and in `AlphaCore/`** (`play/local_transfer`, new; `gui/menu_rows`: a value uses the room a short
name leaves). Host tests pass and both NROs build; nobody has seen the screens yet.

* Both go through `Screen::NetMode` (`netPurpose_`). Local is a copy over LDN under a `WorldOffer` beacon; an import
  picks the offer, then its name. The Transfer screen is wrapped text and a bar, with one button at the foot.
* To check on two consoles: a copy each way, packed and folder worlds (one file after another is written on the main
  thread, so a folder world may make the screen stutter); cancelling from either end; walking off; an export with
  gamepads paired. On one console: the online screens with a long name, a code and an error, at 150 % GUI scale too.

## Sounds and particles against the jar (2026-12-24), not on hardware

**Uncommitted in `AlphaCore/`.** Checked against the a1.1.2 bytecode; host tests and both NROs build.

* Arrows, snowballs and boats throw the splash's spray, and so does another player going into water (no sound, as there).
* `random.pop` for every pickup in multiplayer, at the item. A host now sends its own pickups as Collect, not Destroy
  Entity, so guests see and hear them; a guest's pops and flies on the host too.
* A collected arrow flies to its taker (`ArrowFlight`, outside the arrow pool, so never saved or announced).
* Redstone dust and signs are placed silently. Mob voices come from the feet.
* `World.spawnParticle` makes nothing over 16 blocks from the listener (`TickWorld::nearListener`).

## Chunks missing behind a neighbour's water (2026-12-24), tested

**Uncommitted in `AlphaCore/`** (`render/visible_set`). The visibility walk kept only the first face a section was
entered through; a cave under a shore could get there before the water did, and what is seen through the water was
dropped. All entry faces count now, and a camera above the build limit starts its columns nearest first by steps.
Tests in `visible_set_test`. The user tested it and the fix works; frame time was not reported (more sections may
be drawn).

## Data, jar tools and behaviour docs moved to the core (2026-12-24)

**The core half is AlphaCore `9cd5a52`; this repository's half came with the move to it.** `data/a1.1.2/`, the six maintainer tools (`extract_blocks.py`,
`extract_ticks.java`, `genref.java`, `gen_selection.py`, `javap.py`, `nbtdiff.py`; run them from `AlphaCore/`) and 13 docs
are the core's now. The manifest's `data` entry names the folder; the generated headers are the same as before.
`configure.py` stops when that folder is missing. The three copies of each doc were merged, the newest statement kept
where they differed. `tools/configure.py` stays here: its shared part is still copied in each port.

## Previews, entities, map, world opening and the GUI moved to the core (2026-12-24)

**The core half is AlphaCore `9cd5a52`; this repository's half came with the move to it.** The maintainer tried it on
a Switch on 2026-12-24 and reported no problems; not every point below was named. Host tests pass, both NROs build.

**The core pieces** (`AlphaCore/`, new): `play/entity_meshes`; `map/map_controls`, `map_rings` and `map_model`;
`play/world_view` and `play/open_world` (opening, hosting, joining, closing); `preview/preview_reader` and `list_preview`;
`gui/gui_draw`, `sheet`, `gui_sheets`, `hud`, `container_screen` and `creative_screen`; and of the menu `play/online_lobby`
(login, session, world transfer), `gui/world_menu`, `gui/server_menu` and `gui/menu_rows`.
What stays here: textures, buffers and draw calls, `gui_draw.*`, `menu_preview.*` and `map_screen.*` as thin subclasses or
wrappers, and in the menu the controllers, profiles, pairing, local wireless, the version warning and the options.

Changed on the way:

* The vignette covers the border of the television too. The hotbar's pickup "pop" is no longer rounded to whole GUI pixels.
* A list of 99 worlds or more: a world far down no longer acts as a row of Create World.
* The measuring of a world's size stops when World Settings closes.

To check: mobs, items, carts, paintings, TNT and particles, in split screen too; the map (pan, zoom, markers) on a gamepad;
opening, creating, hosting, joining and leaving a world, and that mobs are saved with it; the HUD with a border; every
container window, the palette; the inventory's figure and a gamepad's previews.
In the menu: long lists, by pad, touch and mouse; the Controllers page opened over the world list (its rows and Back);
the Local-or-Internet question; creating, renaming, converting and deleting a
world (**a copy**); its settings from the list and from the pause menu; adding, changing and deleting a server; a join code,
hosting over the internet and locally, a host that leaves; exporting and importing a world, and cancelling both.

## Shared game logic moved to the core (2026-12-24)

**The core half is AlphaCore `9cd5a52`; this repository's half came with the move to it.** The maintainer tried it on
a Switch on 2026-12-24 and reported no problems; not every point below was named. Host tests pass, both NROs build.

**The core pieces** (`AlphaCore/`, new): `play/remote_container` (a guest's chests, furnaces and carts; five seconds by the
clock), `play/view_state` (`describeView`, `heldItemLight`), `play/session_pump`, `texture/animated_tiles`,
`texture/pack_sheets`, `world/create_world`; `tick::TickTimer` has a cap to choose, `settings::chosenOr` and `volumeGain`.

Changed on the way:

* The death screen opens at once, as `physics-a1.1.2.md` says; the score is yellow; the flames over a burning view have
  the original's 0.9 alpha.
* A host whose session cannot be opened says so in the chat (it was cleared right after).
* The light on a held item is read at the eye (`posY`) and not at the feet. **Not checked against the jar**: it rests on
  what `entity/player_body.hpp` says `posY` is.

To check: hosting that fails; dying, and that no button held at that moment respawns; burning; a held item in a dark
spot; a guest opening a chest, furnace and chest cart, one the host has broken, and a host that is gone; changing the
pack; creating a world.
Also in split screen, dying and joining.

## Six bugs in the core (2026-12-24), not on hardware

**Uncommitted in `AlphaCore/`**, so 3DAlpha and AlphaU get it when they move to that commit. Tests:
`AlphaCore/tests/far_ground_test.cpp`, and in `tick_test`, `mob_test` and `monster_test`. Fixed:

* A burnt-out redstone torch relights once its toggles are 100 ticks old, and fizzes and smokes when it burns out.
* Mobs take fall damage (`entity/landing`), chickens excepted.
* Chunks round every guest are random-ticked, furnaces and all, and both spawners try them. An overlap is ticked once.
  The mob caps stay the world's: 15 animals and 200 monsters however many players share them.
* Lowering the render distance saves the columns it lets go of and takes their entities out of the world.
* Spawners in ground generated for a guest work at once, and the camera moving no longer forgets a guest's signs and cages.

To check: the frame time of a host, the 3DS above all, with guests far apart: up to 361 more chunks a tick for each.

## Skins and pack preview on a gamepad (2026-12-23), not on hardware

**Uncommitted, here and in `AlphaCore/`** (`net/ui_stream`: `UiKind::Skins`/`Packs`, `UiPreview`; pad protocol 6 -> 7,
so both consoles need this build). Host tests pass, both NROs build. Drawn only on a paired Switch's menu page in Dual
Screen, never on the television (`switch-port.md`, *Dual Screen*). To check: Options > Skins and Texture Packs from the
title with a Dual Screen gamepad: the characters and the scene appear, follow the cursor, the Default skin and Dev Art
show, a pack's picture changes within a moment of moving to it; from the pause menu the page is the plain explanation.

## The host's pack on a gamepad (2026-12-23), not on hardware

**Uncommitted, here and in `AlphaCore/`** (`texture/pack_share`, `ScreenHost::setPack`; same protocol 7 as the
preview below). Kept in memory, not on the card (2026-12-23): it is read once, to apply, and then let go. Host tests
pass, both NROs build. To check: a gamepad without the host's pack shows the world, items and mobs in it
shortly after connecting; a folder pack as well as a zip; changing the pack on the host while a gamepad
watches; Dev Art on the host; leaving gamepad mode brings the gamepad's own pack back. And how long a large
(HD) pack takes over the radio, and whether the GUI stays quick meanwhile.

## Seven bugs found by reading (2026-12-20), not on hardware

**Uncommitted.** Both NROs build; nothing was tried on a console. AlphaU has the same code for the first three. To check:

* Pausing: the world stops when all players of this console have their `+` menu up, and goes on while one has not, while
  a guest is on another console, and always in somebody else's world or on a server.
* A skin picked in Options is on at once, alone and while hosting (the guests see it too). As a guest the others see it after
  joining again: the core takes one skin from each connection.
* Three to five chests in a row: every icon is there, also after scrolling, and the stack on the cursor.
* Host Game: "+ Create New World" is off there, and with no world at all a line says why.
* Left and right on a world, server, pack, skin or player row do nothing; on a settings row they still change it.
* Convert, done or cancelled, goes back to World Settings.
* Player 2 changes the gamemode after Player 1 had that world's settings open from the list and then changes an Option: the new
  gamemode is there after a reload.

## Guests play by the host's rules (2026-12-20), not on hardware

**Uncommitted in `AlphaCore/`**, so 3DAlpha and AlphaU get it when they move to that commit. Found by a scan and
reproduced on the PC; every player after Player 1 is a guest of `WorldServer`, split screen included. Tests:
`AlphaCore/tests/guest_rules_test.cpp`. Fixed:

* Buckets changed only the guest's copy: the water came back, poured water vanished, lava was endless. The guest now
  sends the cell (`kPlaceOnCell`, as boats do), and the host fills or pours it (`item::bucketAt`).
* A dead guest picked their own pack back up. A full pack destroyed a stack (also arrows). The host keeps a copy of each
  guest's pack (`Player::pack`) and takes only what fits; a guest throws back what did not fit after all. **Creative keeps
  taking it all**, as later versions do.
* Two at one chest duplicated items: a guest's whole snapshot replaced the chest. Only the slots their click changed
  are applied now (`net::mergeTile`), and others with it open are updated at once. Still not exact: two taking from
  the *same* slot within one trip over the link.
* A boat or cart a guest steered was left out of the save. A guest's saddle went only on their own copy of the pig.
  Monsters hunted guests in Creative. A Creative guest's breaks dropped items. A guest's copy of a cage spawned pigs
  only they could see.

To check: each of the above with Player 2 on split screen and with a linked console.

## Buttons from the pack (2026-12-20), not on hardware

**Uncommitted.** Every menu button is cut from the live `gui/gui.png` (`GuiDraw::button`, `drawMenuButton`); they were fills
with a bevel along the top and bottom only. The stand-in has a1.1.2's shape: light top and left, dark right, two dark pixels
at the bottom, a flat disabled row. To check: with a pack and with Dev Art, the title, options, a paired line, the
Controllers screen, the sign editor, changing the pack in the menu, and Dual Screen on a paired Switch.

## Picking an item up with a container window open (2026-12-20), not on hardware

**Uncommitted.** The new stack had no icon until a click moved something: the window's icon sheet was redrawn for its own
clicks only. `ContainerScreen::build` takes `Game::inventorySerial` now, as the creative page does. AlphaU has the same fix, uncommitted there.
To check: walk or be given items into an empty slot with the inventory, a chest and a furnace open, alone and as a guest.

## Throwing from a container window (2026-12-20), not on hardware

**Uncommitted.** A press on the window's own picture, between the slots, threw the stack on the cursor; only one outside
the window does now (`ContainerScreen::pointerOnWindow`; a tall chest's scroll bar counts as the window). AlphaU
has the same fix, uncommitted there. To check: by stick, mouse and touch, on the inventory, furnace and a three-chest cluster.

## World Settings in a new world (2026-12-17), not on hardware

**Uncommitted.** The pause menu's World Settings and Extra Settings edited the Create World draft until the world
was left and opened again (`Menu::setWorld` clears `creating_` now). AlphaU's `menu.cpp` has the same bug. To check:
create a world, change gamemode, difficulty and an Extra Setting from `+`; they apply at once and are there after a reload.

## Split screen and map speed (2026-12-17), not on hardware

**Uncommitted, here and in `AlphaCore/`.** How it works: `switch-port.md`, *Split screen* and *Dual Screen*. Host
tests pass and both NROs build; no frame time was measured on a console. To check:

* Parts are drawn straight into the window: 2 to 4 players, both layouts, docked and in the hand, at native and
  at a lower render resolution. Held item, flames, water and the aimed block's lines stay in their own part.
* The mesher may use core 1 and is a step below the generator: a new world still appears while it is
  generated, in the split and alone. A `worker: ... stays on core` line means the console refused.
* The map: no jerk while walking, scrolling or turning at each zoom, the arrow on the player when scrolled,
  cut off at the edge, and ground filling in at the edges before it is reached.
* Ground for extra players comes in at least as fast as before.

## The version warning (2026-12-17), not on hardware

**Uncommitted, here and in `AlphaCore/`.** A world last saved by another game version opens
`Screen::VersionWarning` first, to play or to host (`menu_version.cpp`; words, layout and pictures in
`core/gui/version_warning`, `core/gui/button_art`). Host tests pass and both NROs build. AlphaU and 3DAlpha
have no screen for it yet. There is only a1.1.2 so far, so it takes a world whose `3DAlphaSavedIn` was edited.
To check:

* Both questions, A, B, X and Y, by touch and by mouse; B goes back to the same row.
* X, switch a fix on, Back: the count goes down, and at none the X button and its line are gone.
* Y with a folder and a packed world: progress, `<name> Backup` in the list with its dot, the original opens.
  A full card says so and opens nothing.

## Local profiles (2026-12-17), not on hardware

**Uncommitted, here and in `AlphaCore/`.** Options > Local Profiles; how it works: `switch-port.md`, *Local
profiles*. Core gained `play/local_profiles`, `UserRef::isGuest`, `PlayerSlots::setGuests`, `SeatJoin::guest`
and `Player::guestOf`; `guestProfile` takes the first player's profile now. Host tests pass and both NROs build.
To check:

* Add, rename and delete, from the title and from the pause menu; all of it still there after a restart, as NRO
  and as NSP. All four guests deleted and the game restarted: none come back.
* Somebody is playing as one: Delete is off. They had the list open when it was deleted: it is put up again.
* No profile left and every account playing: `+` says so instead of showing a list.
* Guest 1 to 4 find the packs they had before this build, also after being renamed.

**AlphaComputer knows about them** (`online-play.md`, *Split screen*): protocol 8, uncommitted there too.
**Deploy the server before this build**: an older one refuses it at `Hello`. To check, hosting and joined: a guest
sits down and the profile page on the website has them under *Playing now* after a reload; they leave and it
does not.

## Split screen (2026-12-16), not on hardware

**Uncommitted, here and in `AlphaCore/`.** How it works: `switch-port.md`, *Split screen*. Host tests
pass (layouts, popup, an extra player's whole stay with their save, over a link that loses datagrams) and both
NROs build. To check:

* Opening a world spawns Player 1 only, with other controllers connected and assigned. `+`, the popup, `+`
  again; the popup goes by itself.
* 2, 3 and 4 docked, 2 in the hand, both layouts; Players 1 and 3 alone have a half each. Leaving and joining
  lay the screen out again. Docking and undocking with three in.
* A paired Switch in Gamepad Only, as Player 1 and as another: the rest have the whole television.
* **The inventory in a part**: the figure, the pointer and a held stack are in the right place, also with two
  open at once (the figure's pass used to reset the viewport). The pause and game-over menus in half a
  handheld screen.
* Second round (2026-12-16), after a first try on consoles:
  * More than two wireless controllers with a paired Switch or a Local world, on both ends. The log has
    `local: wireless controller restriction off: 0x0, N controllers on`. If it still stops at two, the limit
    is the console's, and a network of four instead of `kLdnNodes` (8) is the next thing to try.
  * Player 1 sees the others in a single-player world, with skins and names, and can hit them
    (`Game::setHost` in the middle of a game used not to reach the scene).
  * Player 2 to 4's compass has its face, in the hotbar and the windows.
  * Dual Screen as Player 2 to 4: the sticks walk and the map stays; `-` takes the buttons and gives them
    back; tabs, X, B, L/R, touch and chests as for Player 1. Their `+` menu is on both screens.
* Third round (2026-12-17), bugs found by reading; host tests for the first three, none tried on a console.
  **Uncommitted, here and in `AlphaCore/`**:
  * Pick something up and leave at once: it is there after joining again.
  * Player 1 and 2 changing places (`+` and `-`, or by hand): Player 2 plays on as who they were.
  * Guest 1 to 4 have the same save in single player and hosting, also with an online name. Guests' saves from
    a hosted world under a name unlike the console user's are not found any more; renaming the user loses them too.
  * A controller lost and another picked up for the same user, in the same slot or another: they go on where
    they stood, without loading the world again.
  * `seatPlan` counts what every extra player may still take, so a fourth may be refused in applet mode.
* Frame rate and memory with 2 to 4, on both consoles and in applet mode: `seat:` lines in the log. The
  distances (`kSeatDistance`, 8 and 6) are guesses.
* Chests, signs, dying, skins, sound from either player's side; a pack kept after leaving and after closing
  the world. Pausing as Player 1 while another plays on.
* In a Local or internet session, as host and as guest, and on a Java server.
* The Gamemode row in Player 2 to 4's `+` menu, and World Settings in a host's pause menu (five rows there:
  do they fit in the hand?). Into Spectator while somebody else has a chest open, or is in Game Over.

## The 2×2 grid keeps its items (2026-12-16), not on hardware

**Uncommitted, here and in `AlphaCore/`.** a1.1.2's bug, checked in the jar: `physics-a1.1.2.md`, *The
container screens*. Host tests pass and both NROs build. **`ContainerSession::openInventory` now takes the
inventory**: AlphaU (`cafe/container.cpp`) and 3DAlpha (`ctr/overlay.cpp`) need that argument when they move
their submodule. To check:

* Items left in the grid are there after closing the inventory, after leaving the world and loading it, and
  for a guest and Players 2 to 4 after coming back. A workbench still drops its own.
* Dying with something in it: it is gone after the respawn, and not on the ground.

## The hand slot in the palette (2026-12-16), not on hardware

**Uncommitted, here and in `AlphaCore/`** (`gui::FirmStick`). L and R are the tabs' on a gamepad's second
screen, so the right stick picks the slot there: `switch-port.md`, *Dual Screen*. To check: one push is one
slot, also when the palette is opened with the stick still held from looking; the hint beside the tabs fits;
a tap on a hand slot picks it, and A after it fills it.

## Sun, moon and stars (2026-12-16), not on hardware

`Renderer::drawCelestial`, between the two sky planes (`shaders/celestial.*`); the order and state are
`renderSky`'s, checked against the jar. AlphaU has the same pass, checked in Cemu. To check: they rise, set and hide behind
terrain, also in split screen and on a gamepad.

## Switches as gamepads (2026-12-13), being tried on hardware

**Uncommitted, here and in `AlphaCore/`.** Pairing and input work on the user's consoles. The JPEG picture
looked compressed and was late, so it is gone: the gamepad draws the world and the GUI itself, and the user
says that works well. How it works: `switch-port.md`, *Consoles as gamepads*. Host tests pass and both NROs
build.

**Dual Screen was tried on 2026-12-13, changed after it, and the user says `-`, the map and touch all work
better now** (below); L, R and Y on the Controllers screen are
new and not on hardware (`App::menuInput` never passed them on; only the touch buttons worked). Still to decide: whether the gamepad turns its own camera
ahead of the host.

**Third round, 2026-12-13, not on hardware** (`pad_link` protocol 5, so both consoles need it). To check:

* Render distance above the host's, as a gamepad, a Local guest and an online guest: the ground comes, and the
  host's frame rate holds while it generates it.
* Third person on a Mirror Screen gamepad, flying and turning: the body turns with the camera.
* The style button and Disconnect in the corners: clear of the menus' buttons, and each does what it says.
* The gamepad's own screen, while pairing and before it has a player: leave the host's pairing screen from it,
  disconnect from it, by button and by finger; up to four consoles with the right colours.
* Dual Screen with a menu up: the explanations, and the world list's table (how soon it stands, scrolling fast,
  deleting, renaming and converting a world whose table was shown, opening it at once).

To check, with a Switch 1 as host and as gamepad (both consoles need this build; the gamepad's log has a
`gamepad: ... datagrams` line every 5 s):

* Dual Screen, second round (`pad_link` protocol 4). The user reports it better as a whole; the points below were
  not gone through one by one:
  * `-` gives the page the buttons and takes them back, on the map too; `-` and Y is still the debug menu.
    The style button is gone in the game and there on the pause menu.
  * The map shows ground explored in earlier sessions, also scrolled away from the player and at 1/2, and the
    host does not stutter while it fills in.
  * Touch: one tap picks up, one puts down; a stack can be dragged and let go over a slot; a tap beside the
    window leaves nothing marked; all of it while walking. Three causes were found by reading and the first
    two by a failing test: a GUI whose texture kept changing was never shown (the compass, while walking); two
    quick taps became one; the mark came back when a finger lifted.
  * As before: scrolling, the numbers, X, B, L/R and Y; a chest; dying with a window open; changing the style
    with one open; a pause and back.
* L, R and Y on the Controllers screen.
* Mirror and Gamepad Only: sharpness, delay when turning, frame rate.
* Dig, build, chests, the inventory and its figure, signs, third person, dying: the gamepad shows the same.
* Walk and fly far, teleport: the ground follows.
* Gamepad render distance at 2, 6 and above the host's.
* Connect in the middle of a game; leave the world and open another.
* Pause in single player with a gamepad connected: the world stands still.
* A Local world with a guest and a gamepad at once. Local sessions at all: the radio under them was
  rewritten.
* R refused docked, and working after `-` three times. Sleep while walking stops the player; HOME and back
  reconnects. Wi-Fi comes back after the last one leaves.

## The Controllers screen (2026-12-13), not on hardware

**Uncommitted, here and in `AlphaCore/`.** Host tests pass, both NROs build with and without
libjpeg-turbo, and the screen was looked at as rendered on a PC. How it works: `switch-port.md`,
*Controllers and players*. Core gained `play/player_slots`, `play/player_profile`,
`gui/controller_menu` and `gui/pixel_art`.

**To check, on both consoles** (`pad N:` and `players:` lines in the log say what was seen):

* Handheld with a Pro Controller connected: the first to press is Player 1, and only they move the menu.
* `+` and `-` together on another controller, with the screen open, make it Player 1's at once.
* The four lights in a square match the ones on the controller.
* Pictures and dots: Joy-Con 1 and 2 told apart, the dots in the right colours (byte order and the
  Joy-Con 2 test are from headers).
* Dock and undock, on the title, in a world and with the screen open: it must not come up by itself.
  Slots 3 and 4 empty in the hand and fill again docked.
* Player 1's controller off: on the title, in a world, with the inventory open, and in a lobby, which
  must survive. Any button on another controller takes over.
* *Change Grip/Order* from the HOME Menu with the screen open.
* Profile pictures, and picking a second account: NRO (folder on the card) and NSP (their own save).
* The Joy-Con mouse still works for Player 1, on a Switch 2.

## A guest's save follows their account (2026-12-12)

**Uncommitted: in `AlphaCore/`, the same there in all three ports, and in AlphaComputer.** Host tests pass; not on
hardware. Guests' places and packs are now kept in `<world>/alpha-guests.dat` (they used to be lost when the world
closed), per account when the console is linked: [online-play.md](https://github.com/Grisu-FTP/AlphaCore/blob/main/docs/online-play.md), *A guest's save*.

* **Deploy AlphaComputer first.** It needs protocol 7; this build sends 8 (*Local profiles*).
* To check on two consoles: both join unlinked, link both, and the newer pack is on both; unlink, and the older
  one is back. Joining from the second while the first is in the world sends the first one out.

## Lobby: Local | Internet, and kicking (2026-12-13), not on hardware

**Uncommitted, here and in `AlphaCore/`.** Host tests pass and both NROs build.

* `Screen::NetMode` is a pair, Local left and Internet right, parted by the Multiplayer screen's rule
  stood on end; the captions wrap under their halves.
* The host lobby's Players row opens `Screen::SessionPlayers`: one row per player, Kick on each guest's.
  Core: `HostPlay::kick` over `HostSession::dismiss` (test in `guest_saves_test.cpp`). It is not a ban,
  and it is in the lobby only; the pause menu has no such list, though `kick` works in a world too.
* A guest in an internet lobby whose session ends (kicked, or the host left) now gets the
  disconnect screen with the reason, as a local one did. It used to stay on "Joining...".

## The Switch's copies of core code are gone (2026-12-12), not on hardware

AlphaU's update moved these into the core and the Switch now uses them: `play/view_matrix` (was
`view.hpp`), `gui/stack_drag`, `gui/smooth_scroll`, `gui/stick_pointer`, `gui/gui_scale`,
`gui/overlay_effects`, `gui/version_dot`, `gui::poseTowards`, `render/guest_fog`,
`play::shadowCasters`, `play/debug_overlay`, `debug::Command`/`apply`, `audio/voice_pick`,
`texture::pickSplash`/`splashScale`, `world::renameWorld`. Host tests and both NROs build.
`Menu`'s own `sanitizeWorldName` stays: the core's accepts more characters. What behaves differently:

* A stack dragged over more slots than it has items stops at one each; it used to take them all back.
* GUI scale above 100 % stops where a container window would be cut off: 150 % in the hand is 4, not 5.
* Y held while the d-pad steps drops one item in each slot, as it did for the stick.
* The entity debug row is two lines.

To check by eye: the inventory's player turning and tipping (its pose now comes in `DollPose`'s
signs), the hurt lean with view bobbing, and both windows' pointer.

## AlphaCore `8d1862f`, not run on hardware

Seven fixes checked against the jar: a rider sits `getYOffset()` = `yOffset - 0.5` into the seat
(and 0.4 along a boat's heading); `canHarvestBlock` is asked before the tool wears; every entity
that runs `moveEntity` arms plates and wooden plates see all entities; a torch toggle notifies its
own neighbours; shift-click treats a chest cart as a chest; the block is asked before a held cart;
a blast reaches boats, carts, paintings, TNT, sand, arrows and snowballs. 3DAlpha's
`ctr::anyEntityIn` and the AlphaU/3DAlpha `task-map.md` harvest note still say the old thing.

## Core behaviour fixes (2026-12-09), host tests and both NROs build, not on hardware

* Flowing water drops what it displaces (`dropBlockAsItem`), lava fizzes instead (`fluid.cpp`).
* Stew leaves a bowl (`item::foodLeaves`); milk aimed at nothing stays milk.
* `tick::EntityFilter::Solid` (`preventEntitySpawning`: living, boats, carts, sand, lit TNT) refuses
  a placement; `Game::anyEntityIn` adds the session's remote players for it. 3DAlpha's
  `ctr::anyEntityIn` and the host harness answer `Solid` as mobs only.
* Mobs and the player shove boats; mobs shove carts, and a plain empty cart faster than 0.1/tick
  boards a mob (`Minecart::mobRider`, seated by `Entities::seatCartRiders`, not saved -- the jar
  saves no riding). A player mounting evicts it, as the jar's `mountEntity` does. A vehicle another
  console steers still pushes the host's mobs. Over a link only positions travel.
* A painting refuses, and drops at its 100-tick check, when a block or vehicle is in its box.
  Its 1/32 gap off the wall is the jar's (0.5625 standoff, 1/16 canvas) and was left alone.
* A creeper blast passes the creeper as attacker: shears, knocks back, retargets monsters.
* A cart on rails is not `onGround`, so it no longer halves its speed the tick it leaves the track.
* A hit on an entity latches the attack until release: no dig behind it, no re-swing
  (`Game::attackLatched_`; ours -- a1.1.2 re-fires the click while held). No host test (no `Game`
  harness).

## Debug Menu commands (2026-12-10), not on hardware

Under the three overlay toggles: Spawn Mob (a submenu, one row per `entity::MobType`, spawned at the
feet facing the player's way), Teleport (keyboard, "10 50 1000"; whole x/z land mid-block, y is the
feet), then after a gap Set Time to Day / Night (forward only to 1000 / 13000 of the next day, because
scheduled block ticks are keyed on world time). Each resumes the game; a remote world refuses with
a message. Core: `Game::debugSpawnMob/debugTeleport/debugSetTimeOfDay`, a teleport holds the player
until the column is resident (`teleportPending_`) and then only lifts them out of ground; parsing and
time math in `core/play/debug_commands` with host tests. Menu: `Screen::DebugSpawn`,
`MenuResult::DebugCommand`, `App::runDebugCommand`. Both NROs build.

## Creative reach and tower (2026-12-10), not on hardware

Creative's crosshair reaches `entity::kCreativeBlockReach` (6, Survival 4); the entity pick keeps
3. Holding place while looking down at the top of a block in the player's own column, wholly below
the feet (`entity::isTowerPlacement`), repeats every tick instead of every 5, so a flight upwards
(0.6/tick) keeps the column under it. Host tests in `ray_trace_test.cpp`; both NROs build.

## Sign editor (2026-12-09), host tests and both NROs build, not on hardware

Placing a sign opens Legacy Console Edition's line picker: "Edit sign message:", the board cut from
the pack's `item/sign.png` page (wood fills without one), `>` `<` on the picked line, Done at the
foot. **All of it but the keyboard is core** -- `AlphaCore/src/core/gui/sign_editor.{hpp,cpp}`
(tests in `tests/sign_editor_test.cpp`): layout, touch rows, cursor (d-pad or
stick, repeating; a stick held on open is ignored until centred), the per-line keyboard request, the
15-byte UTF-8-safe write, and a draw list of text / board / fill / button items. The Switch side
(`App::updateSignEditor`, `finishSignLine`, `drawSignEditor`) reads the pad, opens swkbd, and draws
the items; Done uses `drawMenuButton`. The editor takes both sticks. 3DAlpha and AlphaU still put
up one keyboard for the whole sign and can adopt it. Sign text is still not sent over a link.

## Controls screen and the mouse (2026-12-11)

A USB mouse works on the Switch 2 (hardware, 2026-12-11, with the Joy-Con setting on). **Everything
marked (+) is newer than that run and not on hardware.** Options' Controls row opens Stick
Sensitivity, Swap sticks, Mouse Sensitivity (`mouse_sensitivity`, (+) now on both consoles) and, on the
Switch 2 only, Joy-Con Mouse ((+) renamed from Mouse Mode; key still `mouse_mode`, 0/1/2 =
Off/Left/Right).

* (+) **A USB mouse needs no setting.** The row only picks which Joy-Con's sensor points. Off leaves
  Nmouse up with the standard mouse as the merged pointer's only source.
* (+) **Switch 1**: `input.cpp` reads `hidGetMouseStates` and keeps its own pointer from the deltas,
  because the service clamps its x/y to 1280x720 but not its deltas (SDL's Switch port relies on
  that). The vertical wheel is expected in `wheel_delta_x`; either field is taken.
* `App::readMouse` reads once a frame. In the world the movement turns the view
  (`GameInput::mouseTurnX/Y`, the jar's 0.15 deg a count times the gain), the mouse's buttons
  dig/place and its wheel steps the hotbar. In a screen the mouse moves the pointer; left = A,
  right = Y / X, and backs out of menus. Menus and the sign editor take the click as a touch under
  `mouse_cursor.cpp`'s arrow.
* With a Joy-Con pointing (`mouseHand()`), in a screen R (L) centres the pointer and ZR (ZL) clicks
  once the cursor is up; both are struck off the pad there. (+) With a USB mouse alone the pad keeps
  all its buttons.
* To check: (+) a USB mouse with the row Off, and plugged in mid-game; (+) a Switch 1 (turning without
  end, wheel direction, speed against the Switch 2's -- the counts may differ in size); whether
  Nmouse's `delta_x/y` stop at the area's edge (the world re-centres near it); whether
  `hidSetMergedNmouseSourceTypes` keeps the other Joy-Con, (+) and with Off both, out.

## Local multiplayer over LDN (2026-12-11)

Host Game / Join -> Local or Internet (`Screen::NetMode`) -> a world and the lobby, or the sessions
in the room (`Screen::LocalJoin`). How it works: `switch-port.md`, "Local wireless". Core gained
`net/local_beacon` with host tests; 3DAlpha still has its own copy of that codec. An open keyboard
now tells the other consoles first (`announceAway`), and a guest whose session ends in a world gets
the disconnect screen with the reason; both apply online too. **To check, with two consoles:**

* **Works on hardware (2026-12-11): Switch 1 with Switch 2**, both NROs started over Minecraft, whose
  Switch 1 and Switch 2 titles accept each other. Over titles that do not, joining fails with
  2203-0097 (`switch-port.md`, "Local wireless").
* Not tried: Switch 1 to 1, 2 to 2, NSPs, and an Album-launched (applet mode) joiner.
* The error texts with airplane mode on, and that the console rejoins its access point afterwards.
* Leaving, the host closing the world, walking out of range, sleep.
* `local:` lines in the log carry every LDN result code.

Import / Export of a world over local wireless came on 2026-12-24 (top of this file).

## Title override and the per-user files (2026-12-11), not on hardware

An NRO started by title override used to mount the host game's save as `save:/`, so each host game
had its own `settings.ini` and `identity.key`. Now only an installed title mounts a save; every NRO
uses `sdmc:/alpha/users/<id>/` and, once, copies missing files out of the host's save (read-only;
the old files stay there). To check: the `user:` log lines over two different games show the same
folder, the options match, and AlphaComputer still accepts the login.

## Not checked on hardware: console-to-console play

Dropped items on guests are confirmed. Everything else between consoles has only host tests:

* **Joining and the lobby**: login over AlphaComputer protocol 6 (`Hello`'s port tag, `alphaswitch`
  / `alphaswitch2`), the clock fix in `ac::Client::advanceClock`, not sinking a block on join
  (`Teleport::feetY`), guest fog easing to the rings that have arrived (`completeRadius`).
* **Remote movement**: mob smoothing on guests (`PlayerBody::moveFeet`), and the
  `ServerTrack::kOnFoot` stop prediction.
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
* `3DAlphaCreatedIn` and a pack's game version are recorded but not acted on beyond the pack's
  red/green dot.
* Switch 2: there is no Switch 2 NSP.
* The diorama, skins and pack preview screens (`menu_preview.*`) are switched off, kept for a
  planned Wii U GamePad-style second-screen mode.
