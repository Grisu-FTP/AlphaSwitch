# The Switch port

AlphaSwitch is AlphaU's game on a different console. `src/core`, `src/impl`, `data/`, `tests/` and
the behaviour docs came over from AlphaU **unchanged in structure**; the work is a new platform
layer, `src/platform/switch`, written against the same core interfaces `src/platform/cafe` used
(AlphaU) and `src/platform/ctr` (3DAlpha). The old layers are not copied here. Since 2026-12-06
`src/core`, `src/impl` and `tests/` are one repository shared by all three ports, the AlphaCore
submodule at `AlphaCore/`; since 2026-12-24 it holds `data/a1.1.2/` and the behaviour docs too.

## Hardware, against the Wii U

| | Wii U | Switch |
|---|---|---|
| CPU | Espresso, 3× PowerPC 750 @ 1.24 GHz, **big-endian** | 4× Cortex-A57, **little-endian** (three for the game) |
| FP | paired-single + fmadd — `-ffp-contract=off` is load-bearing | AArch64 has fmadd too — the flag stays |
| GPU | Latte, GX2, shaders compiled offline by CafeGLSL | Maxwell, OpenGL ES 3 through Mesa/nouveau, shaders compiled by the driver |
| Screens | TV + GamePad | one display: 1920×1080 docked, 1280×720 handheld, touch in the hand |
| Input | VPAD / KPAD | libnx `PadState`, one per controller (handheld + No. 1-8), and the touch screen; see *Controllers and players* |
| Audio | AX voices | `audout` with a software mixer |
| Net | nsysnet | `bsd` + `nifm` |
| Identity | NNID / account UUID | local `AccountUid` — see [switch-identity.md](switch-identity.md) |

## Module map: `platform/cafe` → `platform/switch`

| AlphaU | AlphaSwitch | Notes |
|---|---|---|
| `main.cpp`, `app.*` | same | `appletMainLoop` for ProcUI; one display; docked/handheld resize |
| `gpu.*` (GX2 surfaces, WHB shader groups) | `gpu.*` | GL textures, a render target, programs, vertex stores; quads are two triangles from a shared index buffer |
| `renderer.*` | same | the passes and the mesh building are untouched; state calls become `gfx::depth/cull/blend`, the alpha test is a `uAlphaRef` uniform |
| `shaders/*.vert,frag` (CafeGLSL) | GLSL ES 3.00 | same maths; embedded as strings by CMake |
| `gui_draw.*` | same | the lists, HUD, containers and palette are core's (`gui/gui_draw`, `hud`, `container_screen`, `creative_screen`); the batches go through `gfx::draw` |
| `menu.*`, `menu_second.cpp` | same | rows only on this console's screen; explanations and the world panorama are a Dual Screen gamepad's page |
| `menu_preview.*` | same | used for the inventory's picture of the player and, on a Dual Screen gamepad, the world panorama, the skins and the pack scene; never on the television |
| `bottom_screen.*`, `map_screen.*` | same | only on a paired Switch in Dual Screen; the map is drawn by that console |
| `capture.*` | — | Cemu scripting tool; dropped |
| `audio.*` | `audio.*` | AX voices → mixer thread + `audout` |
| `keyboard.*` | `keyboard.*` | `nn::swkbd` → libnx's modal swkbd applet |
| — | `ldn_radio.*`, `local_link.*` | local wireless (LDN); see below |
| — | `paired_pads.*`, `gamepad_mode.*`, `gui_feed.*` | Switches as gamepads; see below |
| `network.*`, `online.*` | same | `bsd`/`nifm`; account from `user.*` |
| `atomic64.cpp` | — | AArch64 has 64-bit atomics |
| `perf.*` | `perf.*` | CPU-side stage timing; no GX2 timestamps |
| `worker.*` | `worker.*` | libnx threads via the core's seam |
| — | `user.*` | account selection, per-user save data |
| — | `input.*`, `log.*`, `clock.*` | libnx wrappers |
| — | `players.*`, `menu_controllers.cpp`, `menu_profiles.cpp`, `controller_art.*`, `profile_picture.*` | the Controllers screen; see *Controllers and players* |

## The one-display arrangement

The Wii U build has three ways to use the GamePad: as a bottom screen with a map and inventory, as a
mirror of the TV ("swapped"), and as the menu's second screen. The Switch has one display, and this
build is the **mirror** arrangement: the game is always drawn, the menus are their rows, the
inventory and the Creative palette are a1.1.2's centred windows (`containerOrigin`/`creativeOrigin`),
and `-` is no longer a swap or a focus. A second screen exists only on a paired Switch (*Consoles as
gamepads*, Dual Screen).

## Switch 2 display (found on hardware, 2026-11-21)

* Docked, the console pairs the output resolution with the refresh rate asked for: 60 stays at the
  TV's 4K, 120 moves the output to 1080p 120 Hz (the dock has no 4K 120) and the window follows. So
  `gpu.cpp` `effectiveFrameLimit` holds a docked 90/120 to 60 when 4K, or native on a 4K TV, is wanted.
* The docked window must be sized `0 x 0` (the console's own size). Passing the TV's 3840x2160
  explicitly, or `nwindowSetCrop`, makes the compositor zoom the picture in 5-10 %.
* `vi2QueryDisplayModeCapability` describes the current mode, not what the display could do, so it
  cannot list resolution/refresh combinations ahead of time. 1440p is greyed out by the console.

## Per-player options

`user.cpp` picks the user (`accountGetPreselectedUser`, else the system's user selector). An
installed title (`envIsNso()`) mounts their save data at `save:/` (`fsdevMountSaveData` with the
process's own program id); the NACP sets `user_account_save_data_size`, so it has one per user. An
NRO always uses `sdmc:/alpha/users/<id>/`: under title override its program id is the host game's,
and mounting by it would open that game's save. Builds before 2026-12-11 did that, so an NRO that
lacks either file on the card copies it from the host's save, mounted read-only. `settings.ini` and `identity.key` use these paths, and the
app commits the save (`fsdevCommitDevice`) when options change, every half minute, and at exit.

## Controllers and players

`-` on the title screen and the pause menu (or the icons at their bottom left) opens **Controllers**:
the player slots, 4 docked and 2 in the hand (`kPlayersDocked`/`kPlayersHandheld` in `app.cpp`, the
only place with those numbers), over one unassigned slot per connected controller. The rules are the
core's `play/player_slots`, the layout and the cursor `gui/controller_menu`, both with host tests.

* **The menus read Player 1's controller only** (`Players::activePad`). The others play in a split
  screen, below; a place on this screen does not put anybody into a world by itself.
* With the screen open, `+` and `-` together on **any** controller make it Player 1's, changing
  places with the one that was (`PlayerSlots::takeOver`). Otherwise a pair of Joy-Cons touched by accident would be
  the only thing that moves the cursor.
* Slots go by the console's controller number, so *Change Grip/Order* counts at once. The user goes
  with the controller, matched by type and colours; two identical ones cannot be told apart.
* **Player 1 is always the user the game was started for**: options, save and login are bound to them
  by then. Another account's files are opened when it is picked and not before (`openUserFiles`:
  its own save at `save1:/`, ... in an installed title, its folder on the card in an NRO).
* The screen is an overlay (`Menu::Overlay`), not a `Screen` that is opened: `Menu::open` ends a
  lobby when it leaves its screen, and this one comes up by itself when Player 1's controller has
  been gone for a second (`App::watchPlayerOne`).
* Joy-Cons come in pairs only (`HidNpadStyleSet_NpadFullCtrl`): one on its side has no second stick.
* The four lights in a square are the real controller's (`drawPadLights`): a fixed pattern for each of
  the console's numbers, so they need not match the slot. The attached pair shows none lit,
  and is drawn as the whole console, like one that is paired as a gamepad.
* **Joy-Con 2**: libounce has no style or type for it. On a Switch 2 the attached pair is one, and a
  wireless Joy-Con is one if it has an Nmouse handle (`isJoyCon2`). Its body colour is black on all of
  them; the accent is in the Npad shared memory at `0x4400` of an entry (attribute, then button,
  outline, decoration and an unknown word for each side), which libounce does not name. The offsets are from a
  reversed SDK (`nn::hid::GetNpadJoyIconDecorationColor`) and work on the user's Switch 2 (2026-12-13); no accent there means no dot.
* Pictures: `accountProfileLoadImage` gives a JPEG, decoded by libjpeg-turbo. The system's own
  decoder (`caps:dc`) has one session, and the system holds it.
* A Joy-Con of the mouse's side moves the pointer only while it is Player 1's. If two players hold
  one of that side, both move it: the console merges them.

## Split screen

A world opens with Player 1 alone. `+` on a controller nobody plays on shows "Press + to Join" for four
seconds (`play::JoinPrompt`), and `+` again while it is there joins: into the slot it has, or the first free
one. Whoever has no user yet picks one first. The same press says so when there is no room.

* **The layout is the core's** (`play/split_screen`, host tests), between the players *on the television*,
  lowest first, and not between the slots: 1 and 3 have a half each. Of three the first has a half and the
  others a quarter. Graphics > **Split screen** says whether halves lie on top of each other or side by side.
  A player whose gamepad is in Gamepad Only is not in the list (`App::layPanes`, `PairedPads::leavesScreen`).
* **`PlayerView` is everything one player has** (game, world, HUD, windows). Player 1's is `App::one_`; a
  `Seat` has another and its own small screens (who, pause, death). `WorldView` is the ground they see: each
  has their own columns and meshes, out of `planSeat`, 8 chunks far for one extra player and 6 for more.
* **An extra player is a guest without a radio.** `HostPlay::addSeat` gives them a body, a save
  (`alpha-guests.dat`) and a stream in memory; in single player the server is `App::viewers_`. From a guest's
  console they go over its one link (`net::link::SeatJoin`, only when both ends say `kFeatureSeats`), and to a
  Java server each is a connection of their own.
* **Their last words are `Seat::leave`'s**: the pack goes out every twentieth tick only, so it is said once more
  (`NetPlay::reportInventory`). A guest's save hangs on the console user's name (`setConsoleName`), not on the
  session's, which a login changes.
* **The world stops once everybody has paused** (`App::everybodyPaused`): all players of this console have their
  `+` menu up and nobody on another one is in it. Somebody choosing a profile is not in it yet; somebody
  loading or dead has not paused. Another host's or a server's world never stops for this console.
* **The gamemode is the world's, so one for everybody.** Player 1 has World Settings, as a host too; the others
  a Gamemode row in their `+` menu (`Seat::ownWorld`). In somebody else's world or on a server nobody has either.
* `Renderer` draws one view after another (`setView`, `prepareFrame`, `drawWorld`), each **straight into its
  part of the window** (viewport and scissor). Only a render resolution below the part's goes through an
  off-screen target. No pass sets a viewport; anything that binds the window in a part has to put the part's back.
* **Every player has a mesher**: they start on core 2 and the kernel may move them to the generator's core
  while that is idle (`worker.cpp`, `kMeshSpare`).
* Ground for a player of this console is not deflated (`WorldServer::addPlayer`, `sameConsole`): it is the same
  zlib stream, stored. Anybody at the other end of a radio or the internet gets it packed as before.
* Out again: Leave in their own `+` menu, the world closing, their slot going (undocking leaves two), or 30 s
  without their controller.

### Local profiles

Who a player beside the first can be without an account on this console: `play::LocalProfiles`, edited in
Options > **Local Profiles** (`menu_profiles.cpp`) and kept by `Players`.

* The file is `profiles.ini` beside the first player's `settings.ini`, so each user has their own list.
  **Without a file there are Guest 1 to 4**, ordinary profiles; the first change writes it, and from then on
  it is all there is. An emptied list stays empty.
* A world knows a profile by its number (`userTag`), so a new name keeps the pack. A number is never used again.
* **A guest plays under the first player's identity**: `guestProfile` copies it, and `isGuest` tells the two
  apart. There is one login. In a session `SeatJoin::guest` says so to the host, whose list of players names
  the one they are a guest of (`Player::guestOf`). Somebody with an account is nobody's guest.
* A guest that a slot merely shows for want of anybody is free to be picked by somebody else
  (`PlayerSlots::taken`), because there may be fewer profiles than slots.

## Local wireless

Multiplayer's Host Game and Join ask **Local or Internet**, in 3DAlpha's words. Local is LDN, the
Switch's own ad-hoc mode, in `ldn_radio.*`, with a session's share of it in `local_link.*`: the
counterpart of 3DAlpha's UDS `local_link.*` and another `play::SessionLink`, so the lobby, `HostPlay` and `GuestPlay` are the internet's own. It
cannot reach a 3DS.

* The host makes a network of eight, LDN's most: itself, three guests and four gamepads (below). Who
  may be what is decided above the radio, and how many play is in the beacon, not LDN's node count.
  It has a beacon in its advertise data
  (`core/net/local_beacon`, 3DAlpha's layout). Frames are UDP on port 49740 to the addresses LDN
  hands out. `refresh` turns LDN's node list into session node numbers, a fresh one per arrival.
* **LDN only lets titles meet that share a LocalCommunicationId**, and it must be in the running
  title's NACP. The Switch and Switch 2 builds are two titles, so `tools/patch_nacp.py` gives both
  the Switch 1 title ID there (`mcver::kLocalCommunicationId`). An NRO runs under its host title's
  NACP: where LDN refuses our ID, the host falls back to that title's, and only a console whose own
  title lists the same ID can join; any other gets 2203-0097 (seen on hardware, both ways between a
  Switch and a Switch 2). The ID is in the authentication frame and the announcement's key, so the
  joiner cannot substitute its own. Scans filter by scene ID, so such a session is still listed.
* **Controllers beside the radio**: by default the console allows two with a local network up, and a pair
  of Joy-Cons is two (seen on hardware). `startLdn` switches LDN's wireless controller restriction off on both
  ends, which by switchbrew changes the mode Bluetooth is put in. Whether that is enough is not known yet. With
  more than two on, a failure says so.
* **Export World and Import World** ask Local or Internet too (`menu_transfer.cpp`). Local is the core's
  `play/local_transfer` over the same `LocalLink`: the exporter makes the network under a `WorldOffer` beacon, which
  Join does not list, and serves one console at a time. Import needs the radio free, so it is off while consoles are
  paired; an export shares the network with them.
* Both consoles use LDN's `NX` protocol (libnx and libounce set it), the one a Switch 1 has.
* While the radio is up the console is off its access point. The menu stops the AlphaComputer login
  before making a `LocalLink` and destroys it on the way out. The radio goes when its last user lets
  go: a session, or the paired consoles.

## Consoles as gamepads

L on the Controllers screen is **Pair Switch Consoles**: up to four other Switches, 1 or 2, become
controllers of this one. R on the other console's, from the title and in the hand (`-` three times lifts
that), is **Connect as Gamepad**. **The host plays; the gamepad watches and draws for itself.** It sends
its buttons, sticks and finger, and runs no physics and no rules. No picture is sent.

| UDP port | What | Core |
|---|---|---|
| 49741 | who is let in, input that survives lost datagrams, the screen style, which world | `net/pad_link` |
| 49742 | the screen's four channels: view, GUI, textures, world | `net/pad_screen` |

* **World**: the gamepad is a *viewer* of the server a Local guest is served by (`WorldServer::addViewer`):
  no body, no name, no save, no say. A hosted world uses its `HostPlay`; in single player `App` makes one
  with no session (`HostPlay::openLocal`), so pausing still stops the world (a gamepad is nobody in it). That one stays until the
  world closes, because items and mobs keep the ids it gave them. At the other end `play/watch_play`
  stands where the game would.
* **View** (`net/view_state`): camera, time, hand, aimed block, cracks, what lies over the eye. One small
  message a frame, newest wins. `PlayerView::describeView` fills it and `PlayerView::prepareDraw` draws from it, **on both
  consoles**. Anything new that the renderer is told each frame belongs in those two.
* **GUI** (`net/ui_stream`, `gui_feed.*`): the finished `GuiDraw` lists and the textures they use, packed
  by a worker, only when they change. A screen needs nothing special to appear on a gamepad, as long as it
  is drawn through a list. The inventory's figure is a model, so its pose is in the view.
* `paired_pads.*` is the host's end. A paired console is pad 9 to 12 (`kPadPaired`), and slots and game
  treat it as any other. New consoles come in only while the screen is open; known ones always may. The
  radio is let go of when the last one says goodbye, or 5 s after it was lost, unless a local world is
  hosted on it. While it is up everything that needs the internet is off.
* `gamepad_mode.*` and `App::Mode::Gamepad` are the other end. `+` and `-` held for two seconds leave.
* Graphics > **Gamepad render distance** is set on the console used as the gamepad: 2 to 32 chunks, 6
  unless chosen, whatever the host's own is: the host loads and generates what its viewers and guests ask
  for past it. Another distance starts the world over.
* The GUI looks as it does on the host. **The world is in the host's pack too**: the host sends its files
  (`texture/pack_share`, a zip as it is or a folder's files, at most `kMaxPackBytes`) last on the textures
  channel (`ScreenHost::setPack`), once to each gamepad, and the gamepad applies them out of memory
  (`SharedPack`, `App::followHostPack`) and lets go of the bytes. Nothing is written to its card. Until they
  have come, a pack of that name on the gamepad's card stands in, else Dev Art. The host reads the pack
  when the first gamepad starts watching or the pack changes (`App::servePack`) and lets go when none
  watches. Both consoles need the same version, or they are refused.
* Styles: **Mirror Screen**, and **Gamepad Only**, where the GUI is laid out for 1280 x 720 and the
  television is the other players', or shows a notice when there are none. With a
  menu up both show the television's layout, scaled. The style button (bottom right) and Disconnect (top
  right, `gui::padCorners`) are on the gamepad while a menu is up, never in the game; Y on the Controllers
  screen changes the style too. A new gamepad starts in Dual Screen.
* **A gamepad's own screen** (`gui/pad_panel`, `GamepadMode::buildOwnScreen`) stands while the host has the
  pairing screen open or it has no player yet. Nobody on it need be Player 1: it closes the host's pairing
  screen (`Kind::ClosePairing`) or disconnects, and shows who else is in (`net::pad::Seat`).
* **Third person**: the gamepad turns the player's body with its own camera (`play/watch_play`).
* **Dual Screen**: the television keeps the game, the gamepad has the tabs Map, Inventory and Creative
  (`bottom_screen.*`). Tabs and windows are a second GUI picture, laid out by the host at 1280 x 720 and
  sent like the first (`PairedPads::Picture`, `ScreenHost::setPicture`); the map is drawn by the gamepad from
  its own world copy (`map_screen.*`, `App::mapInput`), which the host only leaves room for (`UiKind::Map`).
  * **The map's picture is 32 pixels larger than what is seen of it, on every side** (`map/map_scroll`), and the
    arrow is a texture of its own: walking, scrolling and turning move two quads. It is drawn again when the
    view leaves it, and at most ten times a second for ground that changed.
  * **The map past the gamepad's render distance** is asked for, a chunk at a time (`map/map_fetch`, the `Map`
    channel of `net/pad_screen`), and the host answers from its loaded columns or from the card
    (`play/map_service` over `WorldStreamer::surveyColumn`, behind every read of the world's own).
  * A finger works it while the player walks. `-` gives the buttons to the page that is up and takes them
    back (on its release: with Y it is the debug menu). X does it with the inventory, B gives them back too;
    the page stays. L/R change tabs, Y is the palette in Creative. In the palette the
    right stick picks the hand slot (across) and the page (up and down), in the television's window too, and a
    tap on a hand slot picks it. A chest opens there and takes
    the buttons. With the buttons on the map: left stick scrolls, d-pad up/down zoom, left/right grid.
  * With the second screen up (`PlayerView::secondUp`) windows are measured in `windowList()`, not `list`.
  * Players 2 to 4 have the same second screen once they are in the game (`PlayerView::secondInput`,
    `buildSecond`). Before they join it is the map alone.
  * **With a menu up** it has 3DAlpha's bottom screen (`menu_second.cpp`, `PairedPads::kMenuPage`): what the
    row under the cursor does (`Menu::explainLong`), or on the world list the world as a turning table. A
    finger does nothing on that page. Questions, loading, Info and the controller screens
    (`Menu::hasSecondPage`) are the television's picture instead.
  * **The table** goes over as packed cells, not a picture: `preview/panorama_share` reads and packs nine
    tiles (about 75 KB in all), `ScreenHost::setPanorama` sends each once, and the gamepad's `MenuPreview`
    meshes and turns them with its own pack's colours (`UiKind::Panorama`).
  * **Skins and Texture Packs**, outside a world, have 3DAlpha's pictures there: a row of characters, the selected
    one walking, and a little scene in the pack under the cursor. The host's `MenuPreview` reads them only while
    a gamepad shows the page (`Menu::previewScreen`); the skin sheet or the pack's terrain goes as one more GUI
    texture of the page, with the rows' pages in `UiFrame::preview` (`UiKind::Skins`/`Packs`, pad protocol 7),
    and the gamepad walks and lays them out itself (`MenuPreview::drawRemote`).

## Not done / not verified

* The port runs on Switch and Switch 2 hardware; what is still unchecked there is listed in
  [current-work.md](current-work.md) (mostly console-to-console play).
* Audio decoding needs `switch-libvorbisidec` and `switch-libogg`; without them the build is silent.
  Profile pictures need `switch-libjpeg-turbo`; without it they are placeholders.
* The wide-line selection box depends on the driver honouring `glLineWidth`; otherwise it is 1 px.
* Local wireless (above) is confirmed between a Switch and a Switch 2, as NROs over Minecraft only.
* `make nsp` needs hacBrewPack and your own keys.
