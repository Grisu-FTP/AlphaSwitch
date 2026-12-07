# Current work

Last verified: 2026-12-06. A compact handoff, not a substitute for inspecting the current diff.

## Furnace flame and remote walkers' stops (2026-12-06), host-tested, both NROs build, not run on hardware, uncommitted in `AlphaCore/`

* **Furnace flame drawn as a tall corrupt strip.** `currentItemBurnTime` is not saved, and the load left it at 0,
  so the screen scaled against 200: after a reload, coal drew a 96 px flame and a lava bucket (20,000 ticks)
  a 1,200 px one cut from outside the sheet. The jar's readFromNBT asks the fuel slot again, but a lava
  bucket leaves that slot empty, so the jar overflows too. Now `tick::furnaceLoaded` (called by
  `chunk_nbt` decode) takes the fuel slot's time as the jar does, raised to at least the burn left, and
  `furnaceBurnScaled` clamps to its scale (guests of a host without the fix).
* **Remote players and mobs rocked back and forth when they stopped.** `ServerTrack` guessed a full-pace
  walk through every silence, so each stop overshot and was pulled back; jitter made it 1-2 swings.
  Walkers now `place` with `ServerTrack::kOnFoot` (a1.1.2's ground friction, 0.546): each guessed tick
  keeps that share of the last, which is what letting go of the stick does. Vehicles, falling blocks and TNT keep
  1. A sample also spans at least as many ticks as it holds packets, so a burst is not read as a sprint.
  Cost: a walker draws under half a tick behind the newest packet instead of on it. On a replay with 0-2
  ticks of jitter, total backward motion after a stop dropped from 0.71 to 0.01 blocks.

## The core is the AlphaCore submodule (2026-12-06)

* `src/core`, `src/impl` and `tests/` moved to `Grisu-FTP/AlphaCore`, checked out at `AlphaCore/`. It is
  public. It starts with one import commit, holding the tree that all three ports had at the time
  (3DAlpha a49a0f1, AlphaU e039848, AlphaSwitch 1ed7a15). The core's earlier history stays in the ports.
* `CMakeLists.txt` reads the core from `CORE_DIR` and fails at configure time if `AlphaCore/` is empty.
  `configure.py`'s slot dirs are relative to AlphaCore. `gen_index.py` and `gen_selection.py` read from
  `AlphaCore/`.
* CI checks out the submodule with `submodules: true`; no secret is needed. **3DAlpha and AlphaU still
  carry their own copies**; they have not been switched to the submodule.

## AlphaComputer protocol 6: the port in `Hello` (2026-12-05), host-tested with the server's vectors, both NROs build, not run on hardware

* **One namespace, several ports.** `Hello` now ends with a port tag (`ClientMsg::port`, `Login::port`,
  `kProtocol = 6`); `platform/switch/network.cpp` `portTag()` sends `alphaswitch`, or `alphaswitch2` under
  `__SWITCH2__`. Both stay `switch:`; each build runs on one console only, so they never share a machine or a key.
  The host harness sends `other`.
* **`other` on both axes**: `kPortOther` (also what an empty port is sent as) and `otherDeviceIdentity` ->
  `other:u-<32 hex>` for a console with no namespace. Tags live in `core/net/ac_identity.hpp`; the server folds any
  tag it does not know, or one from the wrong console, into `other` (AlphaComputer `src/identity/port.rs`).
* AlphaComputer (working tree, uncommitted, beside its earlier uncommitted rebind/linger work) reads protocols 5 and 6,
  stores `identity.last_port` and hours per console and port (`identity_port_playtime`, migration 7, which replaced
  migration 6's per-port-only `port_playtime`). The site names a `switch:` console that last used `alphaswitch2` a
  Switch 2, and a profile's console opens to its hours per port. Migration 6 is live on ac.grisu-ftp.de (2026-12-05);
  7 is not deployed yet. `tests/ac_wire_vectors.hpp` regenerated from it.
* **Goes back to 3DAlpha/AlphaU** (`ac_wire`, `ac_client`, `ac_identity`, plus a `Login::port` of `kPort3DAlpha` /
  `kPortAlphaU`); until then they keep logging in at protocol 5, which the server still reads.

## Chunk `Entities` lists are read and written (2026-12-05), host-tested, both NROs build, not run on hardware

* **Entities live in their chunk again, as in a1.1.2.** `ChunkColumn::entities` holds the `Entities` list as one raw
  record per compound (`impl/storage/alpha_chunkfiles/chunk_nbt.cpp`; always written, before `TileEntities`, the jar's
  order). `core/entity/chunk_entities` is the codec, read from the jar's bytecode (Entity, EntityLiving and each
  subclass's NBT methods, EntityList, the chunk loader): exactly the jar's tags, nothing extra;
  what a1.1.2 does not save (arrow ground time, creeper fuse, egg clock, jockey link, cart damage) comes back as a
  fresh entity's.
* **The streamer moves entities with their column** (`WorldStreamer::claimEntities/storeEntities/releaseEntities/
  stageEntities`): claimed into the pools when a column is adopted (grid or served; at `bindEntities` for columns that
  arrived first), written back before it is saved, released from the pools when it is dropped (`World.unloadChunk`'s
  order). A column whose entities changed is marked `tickDirty` so the drop/autosave writes it; unchanged records are
  not rewritten. Autosave and close stage every held column in one frame, then `snapshotEntities` puts **only
  entities standing in no held column** into level.dat's `3DAlphaEntities` (`PersistentEntities::capture` filter).
  Never on a guest (`remote_`).
* **Kept verbatim**: records with an id there is no pool for (`Giant`, `Mob`, `Monster`), a tag of the wrong type, an
  unknown `Motive`, a non-finite position, a slime size other than 1/2/4. **Not kept**: a tag inside a *claimed*
  entity that a1.1.2 does not write (its own files have none).
* **Old saves migrate by themselves**: `3DAlphaEntities` is still read; those entities move into their chunks as the
  columns are saved and leave level.dat. A world first made in the real client and played on an older build gets its
  original chunk entities back alongside the ones the port spawned (they were preserved, never read).
* Checked on a copy of the real a1.1.2 `World1`: 410 records in 112 of 1,119 chunks, all claimed, and all 410
  re-encode tag-for-tag identical. That world holds **279 `FallingSand`** entities, which now fall when their columns
  load (as they would in the jar). Tests: `tests/chunk_entities_test.cpp`, `tests/chunk_nbt_test.cpp`; host
  suite 2238/2238.
* Unverified on hardware: drop/autosave cost with many entity columns (every column holding a moving mob is rewritten
  each autosave, as in the jar), and multiplayer hosting (a column moving between grid and served area re-announces
  its entities to guests under new ids).

## Cloud layer follows the render distance (2026-12-05), host-tested, both NROs build, not run on hardware

* **The jar's grid was lopsided and fixed**: slabs -2..3 reach 192 blocks to -x/-z and 384 to +x/+z at any
  distance, and past fog end a cloud is drawn fog-coloured against a sky that is not, so the layer's edge showed as
  clouds appearing from nothing (and on the + side wherever the far plane cut it).
* Now `render::cloudGridRadius(meshDistance * 16)` slabs each way, square about the eye (`Renderer::buildCloudGrid`,
  from `init` and `setMeshDistance`; the buffer grows, never per frame), and `cloud.frag` fades alpha out by horizontal
  distance over 0.75..1.375 of the current fog end (`render::cloudFade`, `uCloudFade`) -- inside the far plane
  (`(mesh+1)*16*sqrt 2`) and the grid. 8 chunks: 2 slabs, 1.7k vertices; 64 chunks: 15 slabs, 69k vertices.
* Unverified on hardware: how the fade looks, and the 64-chunk grid's GPU cost on Switch 2.

## Entity draw distance and the mob budget (2026-12-05), host-tested, both NROs build, not run on hardware

* **The mob budget is the platform's.** `kMobBudget` in `platform/switch/renderer.cpp` (128, 512 under `__SWITCH2__`);
  core's `kMobDrawBudget = 128` is only the host reference. Shell, eye, fire and shadow buffers are sized from it
  (`mobShellMaxVertices`, `mobEyeMaxVertices`, `entityFireMaxVertices`, `shadowMaxVertices`).
* **Shells/eyes fixed**: they settled their own cutoff against one-box-a-mob buffers while charging whole models, so past
  ~10 loaded mobs only the nearest dozen got spider eyes / slime jelly. `buildMobs(..., &admitted)` now hands its
  `DrawCutoff` to `buildMobShells`/`buildMobEyes`, which rewind and admit the same animals.
* **Fire and shadows are nearest-first across pools** (`DrawRingTally` + `DrawCutoff::settle` in draw_budget.hpp);
  both used to fill in pool order, and shadows were capped at 256 quads.
* **a1.1.2's draw distance** (`kh.a(D)`: avg box edge x 64 from the player's interpolated eye to the entity's current
  pos; snowball x4; tile entities 64): `EntityView::setEye`/`inRange`, applied by every entity builder. Zombie 64,
  spider 79, chicken 21, item 16, arrow 32, boat 77. In third person it is measured from the body, not the boom camera.
* **Entity encoding** (`core/render/entity_units.hpp`): `DetailVertex` positions are 1/1024 to 16 blocks (identical to
  before), 1/256 to 48, 1/64 to 176; reach 164. `detail.vert` decodes it when `uOrigin.w == 0`
  (`kEntityUnitScale`); w > 0 is still linear, so terrain/overlays/menus are untouched. Signs and name tags moved
  to it too (no more 1/512 or a second entity pass). Shadows stay linear (16-block range).
* **Goes back to 3DAlpha/AlphaU only with a shader change**: core's entity builders now emit this encoding past 16
  blocks, so a port syncing them must decode `w == 0` in its detail shader (PICA/CafeGLSL) and draw entities with it.
* Unverified on hardware: GPU/CPU cost of 128/512 mobs at up to 79 blocks, and the 1/256 / 1/64 steps' look up close.

## Round 4 (2026-11-24), checked against the jar, not run on hardware

* **View bob** returns at once in third person (`iq.f` tests `fr.x`, the F5 flag): `Game::camera` skips it when `thirdPerson()`.
* **Inventory figure** (`lo`): head yaw is `atan(dx/40)*20` degrees on top of the body's (so it turns twice as far), and the whole figure tips
  `atan(dy/40)*20` about the feet's X axis (`PlayerPose::tilt` -> `setView` pitch and the CPU shading). Light directions are still the raw
  `i.b` vectors; the jar positions them under a 135-degree turn, which the CPU shading does not reproduce -- unverified.
* **"Now playing"** is drawn without the text shadow (`kd.b`).
* **Snowball sprite** (`ei`) tips by `-playerViewX` about X before the yaw turn: `buildSnowballs` takes `viewPitchDegrees`, `Renderer::setScene` a trailing pitch.

## Round 4 (2026-11-24), checked against the jar, not run on hardware

* **View bob** returns at once in third person (`iq.f` tests `fr.x`, the F5 flag): `Game::camera` skips it when `thirdPerson()`.
* **Inventory figure** (`lo`): head yaw is `atan(dx/40)*20` degrees on top of the body's (so it turns twice as far), and the whole figure tips
  `atan(dy/40)*20` about the feet's X axis (`PlayerPose::tilt` -> `setView` pitch and the CPU shading). Light directions are still the raw
  `i.b` vectors; the jar positions them under a 135-degree turn, which the CPU shading does not reproduce -- unverified.
* **"Now playing"** is drawn without the text shadow (`kd.b`).
* **Snowball sprite** (`ei`) tips by `-playerViewX` about X before the yaw turn: `buildSnowballs` takes `viewPitchDegrees`, `Renderer::setScene` a trailing pitch.

## Round 3 (2026-11-23), none of it run on hardware

* **Vignette** (`lu.a(F,II)`): Graphics toggle (default on), `misc/vignette.png` from the pack (no stand-in), level `1 - eyeBrightness` eased 0.01/frame, blend ZERO/ONE_MINUS_SRC_COLOR, drawn first.
* **Pathfinder has no node cap** (the jar's map is unbounded): buffers grow to a high-water mark; `growths()` replaces `exhausted()`.
* **Arrow rotation** now follows `kg.e_`: prev = current at tick start, current = prev + 0.2 * (heading - prev). The old order made falling arrows' tilt and stuck arrows saw-tooth.
* **Break overlay** uses `glPolygonOffset(-3,-3)` (`gfx::polygonOffset`) with `expand = 0`; core's default still lifts 0.002 for ports with no offset.
* `~WorldStreamer` stops its worker (a failed CHECK that skipped `close()` used to hang the suite). The load radius is 10 for simulated worlds, so four streamer tests were updated.

## Jar-parity round 2 (2026-11-22)

Host suite passes (2193 incl. new tests); the NRO built before the simulation-radius change, and **none of this has run on hardware**.

* **FOV** (`iq.d(F)`): `Camera::fovDegrees` from `Game::camera` -- 70, 60 with the eye in water, divided by `(1 - 500/(deathTime+partial+500))*2+1`
  while dead. `Renderer::fovDegrees_` replaces `config_.fovDegrees` everywhere (world, seam sizing, held item, overlays).
* **Inside-a-block overlay** (`jh.a(F,int)`): `core/render/inside_block_overlay`, drawn between the flames and the water.
  Opaque (blending is off in the jar at that point), colour 0.1, the **side-2 tile of the block at (posX, posY, posZ)**. The jar's UVs
  are kept as-is: it forgets to multiply `tile % 16` by 16, so it samples a 16-pixel window of the atlas's top-left corner, not the tile.
* **"Now playing: C418 - <track>"** (`lu.b`): 60 ticks, hue `f/50` at S 0.7 / B 0.6, alpha `f*256/20`, at (w/2, h-48), y -4.
  `Game` owns the text; the record sink's ctx is now `Game` (it is installed even with no sound engine).
* **Pickup pop** (`ev.b`/`eu`): `ItemStack::animationsToGo` = 5 on both `addStack` paths, `Inventory::tickAnimations` once per player tick;
  the hotbar icon is scaled `(1/f, (f+1)/2)` about (x+8, y+12), `f = 1 + (anim - partial)/5`, rounded to whole GUI pixels.
* **Stereo panning**: see `docs/audio-a1.1.2.md`.
* **Simulation radius**: a simulated world now holds `max(meshDistance+1, 10)` rings (`WorldStreamer::loadRadiusFor`) so the 19x19 tick area
  is real at any render distance (it generates what is missing, as the jar does). Columns past the view are held and ticked but not meshed
  (`publishIfReady` gates on `renderer.inRange`). A guest's mirror is unchanged. `planMemory` sizes columns/cache for `max(meshDistance, 9)`;
  the memory budget still narrows `admitRadius()` under pressure, which shrinks the simulated area with it. **Costs more generation and
  heap at low render distances -- measure on hardware.**

## Jar-parity fixes (2026-11-22)

Checked against the a1.1.2_01 client jar and fixed (host suite passes, new tests in `tick_test.cpp`):

* **Saplings grow.** `BlockSapling.updateTick` (`dt`): at metadata 15 the cell is cleared (`setBlock`), `WorldGenTrees` runs,
  or `WorldGenBigTree` on `nextInt(10) == 0`, with the tick's Random at the sapling's cell, and the sapling is put back if
  the generator declines. `PopulationView` has a live mode (`resetLive`) so the same generators write into the `TickWorld`
  (`impl/worldgen/alpha_nobiome/sapling_tree.*`, reached as `mcver::growTreeInWorld`). A tree that reaches an unloaded
  chunk used to be cut off; now a sapling whose tree would reach ground that is not resident **asks for it** and waits:
  `growSapling` peeks the big-tree draw, and if `chunksExist` fails it calls `TickWorld::demandColumns` -> `TickAccess::demand`
  -> `WorldStreamer::demandArea`, a served area (radius 1, ~10 s, refreshed while waiting) that the worker generates
  and `tickColumn` answers from. `TickWorld::growthWaits_` polls every 10 ticks (max ~1 min). The jar generates the
  chunk synchronously; this is the asynchronous equivalent. No demand hook (tests) = grow with what is loaded.
* **Breaking a powered lever/button/plate updates the circuit** (`blockRemoved`): lever and button with bit 8 notify
  their own cell and the cell they hang from; a plate with metadata > 0 notifies its own cell and the one below.
* **Cave sound** minimum distance is `> 2` blocks (the jar tests the *squared* distance against 4.0). Doc fixed.
* **Falling snow** (`EntityRenderer.renderSnow`, `iq.h(F)V`, called when `world.snowCovered`): `core/render/snow_mesh`
  builds two crossed quads per cell in a 21x21 square (fancy graphics' radius 10, the jar default) from
  `max(eyeY-10, precipitationHeight)` to `max(eyeY+10, ...)`, UVs scrolled by `ticks`/per-cell `Random` seeded from the cell,
  colour = `lightBrightness` at y=128, alpha `(1-(d/10)^2)*0.7`. `Renderer::drawSnow` (after clouds, `shaders/snow.*`, repeat
  sampler, no fog, depth writes on as the jar leaves them). **Needs `snow.png` from the pack/imported jar** (`texture::buildSnowSheet`,
  resampled to 64x256); none without it. Differences: the jar picks cells from the entity's *current* position and places
  them from the interpolated one, this uses the interpolated one for both; UVs are wrapped by whole repeats to fit 16 bits.
  Host-tested mesh only -- **the renderer/shader/app wiring is Switch-only code that was not compiled here.** The jar's rain-splash
  particles (`iq.c`, class `nf`, gated by `Minecraft.J`) are not ported.

## Graphics screen, view bobbing, entity shadows, clouds (2026-11-22)

Options -> "Graphics..." (`Screen::Graphics`) now holds render distance, docked/handheld 3D resolution and FPS, GUI scale
and screen border (they reuse the old `kOpt*` row ids), plus three new toggles `view_bobbing`, `entity_shadows`,
`clouds` (all default ON, `GameSettings`).

* **View bobbing:** a1.1.2's `setupViewBobbing` (`iq.f(F)V`), `bobCameraEffect` in `view.hpp`. Checked against the jar
  2026-11-22 and fixed: the walk phase is `d + (d - prevD) * partial` (it was negated) and the pitch term is
  `cos(w*PI + 0.2)` (was `- 0.2`). **The held item is now drawn under the same bob and hurt lean** (`b(F,I)` does both;
  `Renderer::handEffect_`) -- before, the world swayed and the hand did not.
* **Entity shadows: `Render.renderShadow` (`ak.c` / `ak.a(ly,...)`), ported from the bytecode** (`core/render/shadow_mesh`).
  A per-block pass: every cell within `shadowSize` of the entity with an opaque block under it and light > 3 gets a
  quad on that block's top (+1/64), clipped to the shadow square, alpha
  `(opacity - (centreY - top)/2) * 0.5 * brightness` with `opacity = (1 - distSq/256) * shadowOpaque`, in the vertex's
  red byte (`shaders/shadow.frag`). Sizes: pig/sheep/cow 0.7, chicken 0.3, slime 0.25, spider 1.0, zombie/skeleton/
  creeper 0.5, dropped items 0.15 @ 0.75 opaque, falling blocks/TNT/boats/carts 0.5. `shadow.png` is read from the pack
  (a hard 64x64 disc in the jar); a stand-in disc otherwise. **Players:** a visitor (`nt`, `h_()`=0, posY = feet) shadows the floor under their feet; this
  console's own body (eye + 0.9 centre, as the jar's local player) casts none on flat ground, only under a low ceiling. The earlier version (one soft generated quad per mob) was not 1:1.
* **Clouds: `RenderGlobal.renderClouds`, the fancy path (`e.c(F)V` in a1.1.2_01), ported from the jar's bytecode.**
  A square grid of 8-texel slabs (`render::buildCloudGrid`, rebuilt only when the render distance changes) cut out by **`clouds.png`'s alpha**,
  placed each frame by uniforms (`render::cloudFrame`: scroll `(ticks+partial)*0.03`, height `108-eyeY+0.33`), drawn
  twice (colour-off depth pass, then colour), colour `world::cloudColour` (`cn.d`) x face shade at alpha 0.8, fog on,
  culling off, after the translucent pass (`shaders/cloud.*`, `Renderer::drawClouds`). The tick counter is
  `RenderGlobal.x` (`advanceCloudTicks`, reset when the world closes). **There are no clouds without a `clouds.png`**
  in the pack / imported jar (`texture::buildCloudSheet`; Dev Art has none) -- the jar's art is never shipped.
  Not ported: the fast (flat) path -- this port has no fancy/fast option; the anaglyph colour mix; and in third
  person the clouds are anchored to the camera, not the player as the jar's are.

Host suite passes; new tests in `cloud_mesh_test.cpp`, `shadow_mesh_test.cpp`, `settings_file_test.cpp`. **The Switch targets were not built
here (no devkitA64 on this machine) and none of it has run on hardware.**

## GUI scale row (2026-11-22)

`gui_scale` (50-150 %, step 25, default 100) above "Screen border". Percent of a1.1.2's ScaledResolution, rounded to whole
device pixels (`GuiDraw::scaleFor`) so text stays sharp; HUD icons re-rasterise on change. `Menu::update` now takes the
GUI list's scale/size/origin (it used to recompute the unbordered size, so touch ignored border). Menus scroll to fit.
Host suite passes, NRO builds; **not run on hardware.**

## Snowballs, snow layers, ice (2026-11-20)

Three bugs, all read from the jar (`fd` snow layer, `he` ice, `bp`/`ao` snowball item/entity):

* **Snow layer + shovel drops a snowball.** `Block.harvestBlock` (`a_`) is overridden by the layer and bypasses the
  drop table (`quantityDropped` is 0): 3 offset draws, one snowball, no quantity/chance roll. `tick::harvestBlockDrop`
  (`tick/drop`), called from `item::harvestBlock`/`harvestBlockFor`. Melting and falling still drop nothing.
* **Ice leaves flowing water.** `BlockIce.onBlockRemoval` (`blockRemoved`, `tick/behaviour`): flowing water when the
  block below is solid or liquid. It runs on every removal, so a *melt* now ends as flowing water too (the jar's
  order); `ice_melts_into_water_under_a_light_source` changed to expect it.
* **Snowballs can be thrown.** `entity::SnowballSystem` (`core/entity/snowball`): the arrow's launch and physics,
  dies on the first block or entity, 0 damage with knockback, 8 `SnowballPoof`. `ItemDef::spawns == Snowball`
  (`items.json` + `genref.java` edited by hand to match; **not regenerated from a jar**), `item::useItem` branch,
  `spendOnUse` = 1, drawn as an item sprite in the dropped-item pass (`render::buildSnowballs`).
  **Multiplayer:** a host announces each snowball as Vehicle Spawn type 61 (`kObjectSnowball`, a1.1.2's own number),
  teleports it, destroys it (`WorldServer::syncSnowballs`); guests draw it as a remote `Snowball`
  (`RemoteEntities::bindSnowballs`). A guest's throw is sent as a use-item and thrown by the host
  (`HostPlay::useItem`); the guest spends its own stack. **Saved** in the `snowballs` list of the
  `3DAlphaEntities` level.dat compound (position, motion, ticks in air; no version bump; a guest's remote copies are
  not written). **Not done:** the player and other players are not targets.
  Host suite 2164/2164 (NRO built before the save change, not rebuilt since); **not run on hardware.**

## Switch 2 build target (2026-11-19)

`make TARGET=switch2` builds the same tree with libounce (`AlphaSwitch2-<ver>.nro`, own title ID from
`versions/<id>.json` `switch2`); `make` is unchanged. CI builds every `versions/*.json` for both
consoles (`AlphaSwitchR<n><ver>` and `AlphaSwitch2R<n><ver>` artifacts and release assets; NSPs for the Switch
only, the Switch 2 is NRO only). The
Switch 2 branches (`__SWITCH2__`): `debug_stats.cpp` (six cores; no GPU load counter in libounce, so GPU reads n/a), `memory.cpp` (heap via libounce's mimalloc queries), `worker.cpp` (one core per role, 0-5), and a field of another original class (window sizes via
`nwindowSetModeDimensions`: 1920x1080 handheld, docked 0x0 = the TV's output size, so 4K at 4K; frame rate via
`nwindowSetFrameRates`, no `eglSwapInterval`). Setup: `toolchain-setup.md`.
**Docked and handheld have their own "3D resolution" and "FPS limit" rows** (`tv_render_height` / `handheld_render_height`,
`tv_fps_limit` / `handheld_fps_limit`; an old `fps_limit` fills both; FPS rows Switch 2 only). Docked adds a "4K (60fps only)"
height. **Found on a Switch 2 (2026-11-21):** docked, the console pairs resolution with the refresh rate it is asked for -- 60 stays
at the TV's 4K, 120 moves the output to 1080p 120 Hz (the dock has no 4K 120) and the window follows. So `gpu.cpp`
`effectiveFrameLimit` holds a docked 90/120 to 60 when 4K, or native on a 4K TV, is wanted. The docked window must be sized
`0 x 0` (the console's own size): passing the TV's 3840x2160 explicitly, or `nwindowSetCrop`, makes the compositor zoom the
picture in 5-10 %. The VI2 capability words (`vi2QueryDisplayModeCapability`) describe the current mode, not what the display
could do, so they cannot list resolution/refresh combinations ahead of time.
**Both build locally; the Switch 2 CI job (installs libounce from the `[ounce]`
repo) has not run on GitHub yet.** Verified on a Switch 2 dock: 4K 60 fits the screen, and 1080p 120 follows from a 120 request. Not
re-run since the row split: the four rows, "native + 120 stays 4K" and the dock/undock frame-rate switch. 1440p could not be tried (the console greys it out). Not started: Nmouse (see
`libounce/include/switch2/services/`).

## Debug menu (2026-11-18)

`-` + `Y` in a world opens `Menu::Screen::Debug` (a pause over the game): Show Coordinates, Show Entity Count,
Show Performance Metrics. Rows stack one per line under the version string (`App::buildDebugRows`); all off at
boot, never saved. `debug_stats.*` starts one idle-tick thread per core, the nvgpu load node and the RAM query
only while the performance row is on screen, and stops them in menus. **Builds; not run on hardware.**
`IdleTickCount` on core 3 and `/dev/nvhost-ctrl-gpu` may be refused for an application: those rows read n/a.

## Performance mod ideas (2026-11-10)

Ideas from Sodium, Entity Culling, More Culling and Fast Noise that do not change gameplay.

* **Terrain noise** (`impl/worldgen/.../noise`, `chunk_provider`): a lattice sample reads only one limit
  field unless its blend is inside 0..1, and 85 % are outside, so `populateWhere` fills only what will be read.
  One transcription behind both fills. Byte-identical over 1,225 columns and 5 seeds including the Far Lands;
  `generateTerrain` 31 % and whole generation 17 % faster on the host (not measured on a console).
* **Snow** (`core/mesh/mesher`): the top of a block under a snow layer is not emitted. 9.2 % fewer cube quads in
  a snow-covered world, nothing elsewhere. A pack whose snow tile has holes keeps the face
  (`texture::snowLayerHasHoles` -> `WorldStreamer::setSnowHidesFloor`, which re-meshes only if the answer changes).
* **Entities** (`core/render/entity_view.hpp`): each pass asks the frustum before its draw budget, as a1.1.2
  does (`e.class`, a method of another original class), so mobs behind the camera no longer take the room of mobs in front. A generous
  sphere, so nothing pops at the screen edge. Remote players, name tags and entity fire are not culled.
* **Cube range** (`MeshRanges::cutoutCubeBytes`): solid faces first, then glass, leaves, spawner and ice. Only
  10 % of drawn cube quads need the alpha test. They now go through `shaders/world_solid.frag`, which has no
  `discard`, so the driver keeps early depth for them (`Renderer::drawRanges`).
  `texture::solidCubeTilesHaveHoles` falls back to one program for a pack with holes in a tile meant to be solid.
* Host suite and the aarch64 build pass. **Not run on an emulator or on hardware.** Same change in AlphaU and 3DAlpha.


## First Switch port (2026-10-25)

AlphaU copied (core, impl, data, tests, behaviour docs) and `src/platform/cafe` ported to
`src/platform/switch` -- see [switch-port.md](switch-port.md). Builds an NRO and an ExeFS; the host
suite is the AlphaU suite plus `switch_device_identity_is_u_and_thirty_two_hex`.

**Never run on a console.** First things to check on hardware, in this order:

1. The log (`sdmc:/alpha/log.txt`): does `gpu: <renderer> / <version>` print? If EGL
   will not give an ES 3 context, a field of another original class's `init` is where to look.
2. The title screen draws and the d-pad/touch move the cursor.
3. A world opens and the terrain is the right way up (the blit flips `v`; the GUI does not).
4. Audio: `audio: audout at 48000 Hz` and the click on a button.
5. Per-user save: `user: <name> (...), save data mounted` when installed as a title.

## Container pointer (2026-10-28)

In a container window (inventory, workbench, furnace, chest) the **left stick drives an LCE-style
crosshair** (`ContainerScreen::driveStick`/`drawPointer`) and no longer walks the player. The
crosshair is hidden until the stick moves it and put away again by touch or the d-pad (then the
d-pad slot is highlighted as before). A light tilt (under 20%) snaps slot to slot like a d-pad (flick = one step,
held = repeat); a firm tilt moves it freely. A held stack hangs from the pointer. A tap on the HUD
hotbar selects that slot (`App::hotbarTouch`). Creative palette unchanged. Builds; confirmed
working on hardware -- feel constants are `kPointer*`/`kSnap*` in `container.cpp`.

## F5 views (2026-10-28)

**Left stick click** cycles first person -> third person from behind -> from the front
(`Game::viewCamera`, 4-block boom clipped by `rayTrace`). The local body is a `net::RemotePlayer`
stand-in (`Game::selfBody_`) drawn by `render::buildSelfPlayer`. Copied from the jar (`RenderPlayer`, `ModelBiped`, `EntityLiving`):
`RemotePlayer::turnBody` is `renderYawOffset` (head free to 75 deg, body follows the walk), the model is
0.9375 scale, limb phase is `limbSwing - limbAmount * (1 - partial)` (this also fixed 20 Hz leg stepping
on visitors), the right arm lifts when holding, the held item is posed on the arm
(`buildHeldItemInHand`: block / `isFull3D` tool / flat icon), worn armour is drawn off the armour sheet.
`PlayerPasses` splits a body into entity, armour and held-item buffers. Visitors show held items but
not armour (the wire does not carry it). Builds, host tests pass; third person confirmed working on hardware.

## GitHub builds (2026-11-09)

`.github/workflows/build.yml` follows 3DAlpha's: host tests, then an NRO and an NSP for every `versions/*.json`,
artifacts `AlphaSwitchR<n><version>`, and a release `R<n>` from `main`. No QR codes: the Switch has no camera to
scan one. The NSP needs the `SWITCH_PROD_KEYS_B64` secret (set on the repo, two keys only); without it a run is
NRO-only and warns.
Each manifest now has `packaging.titleId`, which reaches the NACP, NPDM and NSP (`configure.py` refuses a bad or
duplicate one; see build-versions.md). Also fixed: `nacptool --titleid=0x...` cut the last two digits off the IDs in
the NRO's NACP. The workflow's steps were rehearsed in `devkitpro/devkita64` and Ubuntu 24.04, including a throwaway
second version. The first GitHub run failed in the host tests: the runner starved a worker past `settle`'s 900-frame
limit (`an_autosave_spreads_...`, line 657), so the test job now sets `MC_TEST_SLOW=20`. Reproduce it by pinning the
tests to 2 cores beside 4 busy loops. **The build and release jobs have still not run on GitHub**, so the artifact
upload and the release publish are untested.

## The first guest's nametag vanished against the sky (2026-11-09)

Not a Switch rendering difference: nametags are drawn identically on both consoles, but each screen shows
the *other* player's colour. `net::playerColour` gave the first guest light blue (110, 200, 255), almost the
sky's 0x88BBFF, so the host saw a tag the colour of the sky while the guest saw the host's white. That entry
is now magenta (255, 90, 230). **AlphaU and 3DAlpha still have the old entry**; the table has to match across
consoles for names and map arrows to agree.

## Docking and undocking left the window part-filled (2026-11-09)

`gfx::pollSize` changed the game's size but never the buffers: Mesa allocates them in
`eglCreateWindowSurface`, and libnx refuses `nwindowSetDimensions` while they are registered (the result
was ignored). Launched docked and then undocked, a 1280 x 720 picture sat in a corner of 1920 x 1080 buffers.
Now the surface is released, destroyed and recreated at the new size; the context stays, so GL objects
survive. If the new size cannot be allocated it stays at the old one and logs it. Builds; **not tried on a console.**

## Dropped items on guests, sinking a block on join and in vehicles (2026-11-01)

* **Guests never saw dropped items** (any host; pickups still worked, the host hands those over). The item
  pool was never bound to the guest's `RemoteEntities` -- 3DAlpha's `net->entities().bind(droppedItems)`
  was lost in the port -- so every Pickup Spawn found `items_ == nullptr` and was dropped. Present since the
  first build; also behind the earlier "dropped items don't really sync". `Entities::setSession(players,
  guest)` now binds the drops on a guest only (a host's own items must not be replaced by copies).
* **Joining sank the guest a block.** The host sends `feet + 1.62, feet`; the guest worked the feet back as
  `eye - 1.62f` (1.6200000047683716), a few billionths *under* the floor, and a sweep never clips a box it
  already overlaps. `net::Teleport::feetY` is now the packet's third number as sent (with a fallback if it
  is not plausibly the feet).
* **Taking over a vehicle on land sank it a block**, same mechanism: positions cross floored to 1/32 and a
  resting boat (y = floor + 0.3) or cart arrives up to 1/32 low. `core/entity/wire_settle.hpp`
  (`wireSettleLift`): `driveHere` and `takeBack` set `settle`, and the first local tick lifts the box by at
  most the rounding. Covers the guest taking the wheel and the host taking it back.
* Tests +4 (one verified to fail without the lift). AlphaU 2103/2103, AlphaSwitch 2104/2104.
  **Not tried on consoles.**


## Mob smoothing, held items, shoving and jukeboxes between consoles (2026-11-01)

Reports from a Switch-host / Wii U-guest session:

* **Mobs looked unsmoothed on guests.** `MobSystem::interpolateToServer` stepped the body with
  `PlayerBody::setFeet`, which also snaps the previous position, so every frame between two ticks drew the
  same spot (20 steps a second). New `PlayerBody::moveFeet` is a1.1.2's `setPosition` (no snap); the remote
  walk and a mob riding a mob use it. Present since the first build; visible once the Switch host's clock fix
  made updates arrive every tick.
* **Held items:** a guest reported its hand only ahead of a dig/place (a method of another original class), and the host only ahead of a
  blow. Now `NetPlay::tick` sends a Block Item Switch whenever the slot changes, and
  `WorldServer::setHostHeld` (from `Game::finishPlayerTick`) announces the host's; a later joiner's Named
  Entity Spawn carries it.
* **Guests could not shove mobs.** On the host each mob is now pushed by the guests it overlaps (only the
  mob moves); on the guest, a remote mob pushes the local body (the client half of `applyEntityCollision`,
  in `MobSystem::tick`'s remote branch).
* **Jukeboxes:** the disc is the jukebox's metadata, which already crossed as a block change; only the
  clicking console played music. `tick::jukeboxChangedByServer`, called from
  `WorldStreamer::applyServerBlock`, plays the disc a host's block change put in. Stopping already worked:
  the write runs `writeBlock`'s removal hook, which ejects.
* "Dropped blocks don't show on the Wii U guest": found later, see the section above (the guest's item pool was
  never bound).
* Tests +7. AlphaU 2100/2100, AlphaSwitch 2101/2101. **Not tried on consoles.**


## Guests are players in the host's world; riding no longer skips the link (2026-11-01)

Reports: a guest entering a boat or cart stayed where they clicked on the host's screen and the vehicle did
not move there; a plate a guest stood on did nothing on the host; cacti did not hurt guests. Asked for a
general fix rather than one per symptom. Three root causes:

* **Riding skipped the end of the player tick.** `tickVehicle` returned with `continue`, past pickup, the
  incoming hit/blast and the link's own tick (`NetPlay::tick`: the move report, the driven vehicle's
  report, and `RemoteEntities::tick`, which walks every other entity). A riding guest sent nothing and saw
  everything freeze; a riding host stopped walking its guests. All of that is now `Game::finishPlayerTick`,
  which walking and riding both call.
* **The host's world had one player.** a1.1.2's world keeps a player list that mobs, plates, carts and
  spawners all walk. Now `Game::refreshGuests` takes `WorldServer::arrowTargets` (one list of guest boxes)
  once a frame and hands it to:
  - `Game::anyEntityIn`, so plates feel guests (all three filters, like the host), and
    `Game::touchGuestBlocks`, which runs `entityCollidedWithBlocks` for each guest box every tick (a plate
    only checks when something moves into it) and pays out their footsteps (`core/entity/remote_walk.hpp`:
    farmland tramples, redstone ore lights; crouching, riding and teleports excluded).
  - **Mobs:** `MobSurroundings::guests`; `MobSystem::nearestFor` gives each mob a copy whose `player` is
    the nearest (getClosestPlayerToEntity), so hunting, watching, despawn and creeper fuses all count
    guests. A blow on a guest goes to `guestStruck` (victim, mob id) -> `WorldServer::mobStruck` -> a Use
    Entity from the mob's id; the guest prices it in `RemoteEntities::hitFrom` (attack strength as
    `Monster`, a slime's size as `Other`). Blasts and shoves stay on the host's own body (`home`).
  - **Carts and boats:** `EntityBoxes::guests`. AlphaU, and so this port, never bound `EntityBoxes` at all (3DAlpha does), so
    carts and boats were not solid to anyone even in single player; `Entities::bindBoxes` binds it.
  - **Spawners:** `SpawnContext::guests` for the cage's 16-block wake-up and the 24-block "not next to a
    player" rule. Natural spawning still picks chunks round the host only: the host only ticks its own area.
* **A guest's health was untouchable.** `vitals_.invulnerable = remote()` was for Java servers (no health
  packet). A guest of a host that sends the marker (`vehiclesShared`) now takes its own cactus, fall,
  drowning, fire and lava damage, as every console owns its own health; death and respawn already cross.
  A Creative guest is spared mob blows (the host cannot know the mode).
* `RemoteEntities::hitFrom` replaced `NetPlay`'s inline attacker lookup (player, arrow, now mob).
* Also: `streamer_map_work_test`'s column-work test asserted a race (the worker marks a finished batch ready
  itself) and, failing under qemu, hung the suite because the fixture left the streamer open; fixed both.
* Tests +13. AlphaU 2095/2095, AlphaSwitch 2096/2096. **Not tried on consoles.**


## Chest and furnace carts, TNT fuse, blasts and arrows across the link (2026-11-01)

The four limits left by the section below, fixed. Still **no new packet ids** (see there for why):

* **TNT fuse:** lit TNT has no heading, so the host puts its fuse in the yaw byte of the teleport sent right
  after the spawn and of every move (`syncFallers`). The guest sets it via `PrimedTntSystem::setRemoteFuse`,
  so a chain-lit block swells on time.
* **Blasts hurt guests**, from TNT and creepers:
  - A creeper's `detonate` records its entity id; `MobSystem::takeExploded` and `WorldServer::syncBlasts`
    send Entity Status 6 (`kStatusExploded`, ignored by older consoles), before the Block Changes.
  - TNT's Destroy Entity already meant the blast.
  - Either way `RemoteEntities::blastAt` casts `Explosion` over the guest's own blocks, plays sound and particles
    (`Explosion::puff`), and runs `effectOn` against the guest's own box (from `setLocalFeet`).
  - The result queues an `IncomingBlast`, which `Game` spends like `IncomingHit`: invulnerable lifted, the
    creeper as `Monster` (difficulty-scaled), TNT as `World`, the impulse added to motion. Creative is not
    hurt.
* **Furnace carts:**
  - A guest's right click with coal is the same "let me in" Use Entity. For a furnace cart, `rideRequest`
    runs `MinecartSystem::interact` on the host with the guest's held item (fuel, and a push away from
    them); the guest spends the coal.
  - The chimney goes out as Entity Status 4/5 (the mob flag pair), driven by `MinecartSystem::burning`. A
    remote furnace cart smokes on the same one-in-four ticks.
* **Chest carts** use the chest's TileOpen/TileSync/TileClose with **y = `kCartTileY` (-1) and x = the
  cart's entity id** (`readCart`/`writeCart` in `tile_sync`, `WorldServer::openCart`, the watch/accept/sync
  paths). An older host answers TileClose.
  - Guest: `Game` parks the cart; `App::openMinecartChest` asks and `pumpPendingTile` opens
    `openCartScreen` when the slots arrive.
  - Clicks go back via `NetPlay::sendCartEdits`; closing sends TileClose.
* **Arrows are 3DAlpha's design and bytes**, so they cross with a 3DS too:
  - `core/entity/arrow.{hpp,cpp}` and `tests/arrow_test.cpp` were copied from 3DAlpha (a superset). They add
    remote arrows, `RemoteTarget` guests, and **picking up your own stuck arrow** (`EntityArrow`'s field), which this port
    lacked even in single player and now has (`Game`'s pickup sweep).
  - A guest's bow sends its pose, then `makeUseItem` (Place at -1,255,-1 face 255). The host fires as the
    guest (`HostPlay::useItem`) and announces arrows as Vehicle Spawn 60 (`syncArrows`).
  - A host arrow hitting a guest is a Use Entity from the arrow's id (`arrowStruck`); the guest takes
    `kArrowDamage` as `Arrow`. A guest takes back its own stuck arrows (`collectArrowsFor`).
  - Only towards a host that shares vehicles; otherwise the guest fires locally, as before.
* Tests: +20 (5 ported from 3DAlpha's world/net arrow tests, 4 of its arrow-pool tests), the creeper test now
  checks `takeExploded`. AlphaU 2082/2082, AlphaSwitch 2083/2083. **Not tried on consoles.** Same core as AlphaU; platform edits mirrored in `switch/`.

## Boats, carts, falling blocks and lit TNT between consoles (2026-10-31)

Asked for after the entity-sync fix below: guests drew no boats or carts (`0x17` was counted, never spawned) and
no falling sand or lit TNT. **No new packet ids**, so older AlphaU/AlphaSwitch builds and 3DS guests keep working
(an unknown id ends their connection; see "3DS guests" below):

* **Vehicle Spawn (`0x17`)** carries all four: 1 boat and 10/11/12 cart (a1.1.2's own `gy` types), plus ours at
  the numbers later protocols use -- 50 lit TNT, 70 falling sand, 71 falling gravel. An older console counts
  those as unhandled. Moves are Entity Teleports at the usual 50 ms; a struck vehicle sends Entity Status 2 (the
  hull rocks everywhere); Destroy Entity ends each, and for TNT it *is* the blast.
* **Guest side** (`RemoteEntities`): spawned into the ordinary pools with `entityId` and `remote` set.
  `core/entity/server_track.hpp` walks each remote one to the host's word over 3 ticks, which is `EntityMinecart`'s method's own
  multiplayer branch; the boat borrows it (`EntityBoat` has none in a1.1.2). Remote ones run no physics, write no
  blocks, never land or explode. TNT's fuse: see the section above. On its
  Destroy the guest plays `random.explode` and `Explosion`'s particles over its own blocks via the new
  `Explosion::puff` (no writes; the crater comes as Block Changes). `syncFallers` runs before
  `sendBlockChanges` for that reason. Guests are now hurt by blasts (section above).
* **Host side** (`WorldServer::syncVehicles`/`syncFallers`, `ServerWorld::boats/minecarts/fallingBlocks/
  primedTnt`): announced like the mobs and re-announced to everybody on each join.
* **Riding: whoever sits in it steers it.** Use Entity's right click (which every build already parses and
  ignores) carries it. Guest -> host `(self, vehicle, false)` asks; the host checks it is free and within 8
  blocks (`rideRequest`), marks it `remote` with `riderId`, and tells everyone `(rider, vehicle, false)` (out
  is `kNoVehicle` = -1; outs sent before ins). The rider's console takes the wheel (`driveHere`) and its own
  physics runs it. `RemoteEntities::driveReport` sends an Entity Teleport each tick it moved, `(self, -1)` on
  the sneak dismount, or Destroy Entity if it broke there. The host's copy then breaks *with drops*
  (`breakById`), because a guest's world has no drop sink. A guest-steered vehicle is announced from its
  `track` (the latest report) so third consoles keep the rider in the seat. The host riding its own boat is
  told the same way. A guest who leaves hands it back (`releaseVehiclesOf`, plus a self-heal in
  `syncVehicles`).
* **Guest clicks** (`Game`): a hit on a host vehicle goes to the host (`HostPlay::attackEntity` now finds boats
  and carts); against a Java server it does nothing. A right click asks to ride (not while already riding).
  Chest/furnace carts on a guest: see the section above. **Placing:** the
  local click still decides and spends; `Entities::handOverPlacedVehicles` then removes the local copy. A
  cart's Place already reached the host; a boat sends `Place(item, cell, 255)` (`net::kPlaceOnCell`), and
  `HostPlay::placeBoat` puts one there. With a Java server the a1.1.2 behaviour stays (local boat, twin cart).
  `Entities::setGuest` stops a guest priming TNT or dropping sand of its own, and makes a guest's own arrow
  leave host vehicles alone. **Both only once the host has said it shares vehicles:** at login every guest
  gets `(host, kNoVehicle, false)` ("the host is in nothing"), and `RemoteEntities::sharesVehicles` turns on
  at the first such word. An older or 3DS host never says it, so a guest there keeps its own boats, as before.
* Tests: 14 new (`net_entities_test`, `world_server_test`), including one end-to-end through encoded packets.
  AlphaU 2067/2067, AlphaSwitch 2068/2068. **Not tried on consoles.** Same core in both repos; platform edits
  mirrored in `switch/` and AlphaU's `cafe/`.

## Entity sync between consoles (2026-10-31)

A Switch host moved its guests' mobs and items once a second: `host_play.cpp` passed `nowMillis()` (whole seconds)
to `WorldServer::pump`, which paces moves at 50 ms. Now `serverMillis()` (`monotonicNanos` ms). Guest items stepped
because `ItemEntitySystem::placeById` overwrote `prev` and the motion; now position only (`ItemEntity::moveTo`), as
a1.1.2's `Entity` does. Same item fix in AlphaU. Falling sand is never an entity on an a1.1.2 client (its Vehicle Spawn
knows carts and boats only); ours sends it now -- see the section above. Not tried on consoles.

## Joining failed with "Lost the connection to the server." (2026-10-31)

The joining console's login saw two clocks: the menu pumped it on `nowMillis()` (wall clock) and the lobby
(`GuestPlay::pumpLobby`) serviced the link on `monotonicNanos` ms. An answer read across a switch was moved forward
twice and the login failed on the spot. Fixed in core (`ac::Client::advanceClock`, first thing in `pump`, `onDatagram`,
`notePlaying`; test `a_datagram_stamped_before_the_clock_jump_is_not_moved_twice`) and here by pumping the menu on
`monotonicNanos() / 1000000`. Same fix in AlphaU. Host suite 2054/2054; **not yet tried on consoles.** The session
list still filters by `switch`, so Wii U sessions are joined by code only.

AlphaComputer needs the `switch:` namespace -- see [switch-identity.md](switch-identity.md).

## Guest fog follows the ground that has arrived (2026-11-20)

A guest used to fog at its render-distance setting although the host sends only `WorldServer::kViewDistance` (6)
chunks, nearest first, one column per frame. `WorldStreamer::completeRadius(limit)` (core; test
`a_multiplayer_world_reports_the_largest_complete_ring_of_columns`) is the largest ring with every column present;
`App::frame` eases the fog end to it (one ring less, since meshes need the ring beyond; the full
`min(meshDistance, serverViewRadius)` once that is complete) and hands it to `Renderer::setFogChunks`. 0 means the
setting, which is every non-remote world. The sky colour still follows the setting. Not tried on consoles. Not done:
raising `kViewDistance` -- `rebuildView` builds the whole owed list with a linear `holds` search per entry, so it
wants a ring-by-ring owed list first; the guest assumes the same constant, so both ends need the same build.

## Improved slabs, an Extra Setting (2026-11-20)

`WorldSettings::improvedSlabPlacement` (`improved_slab_placement=` in the world's settings file, row "Improved slabs"
next to "Improved fences"). On: `item::useSlabImproved` picks the half from the struck face / aimed height, a top slab
is metadata bit 8 (`block::kSlabTopBit`, read by `collisionBoxes` and `selectionBox`), and the other half of a single
slab completes it to a double slab in the same cell; a1.1.2's look-down merge (`slabPlaced`) is off while it is on.
A guest's click has no height in protocol 2, so its side clicks always give a bottom slab. A top slab keeps its shape
if the setting is switched off. Host tests cover it; **the NRO build and the menu row are not tried** (no devkitPro here).

## Bedrock-Style Bridging, an Extra Setting (2026-11-20)

`WorldSettings::bedrockBridging` (`bedrock_bridging=`, row "Bedrock-Style Bridging" after "Improved slabs"; carried
on `TickWorld::bedrockBridging`). On, with the crosshair on nothing and a block in hand, `Game::update` asks
`entity::bridgeTarget` for the air cell at the feet's layer that the look ray crosses (looking down, within reach) and
clicks it against its nearest solid neighbour (`Game::bridgeAim_`, kept apart from `aim_` so digging
never sees it; `Game::outlineAim()` draws the selection box on that neighbour so the player sees where it lands). A guest sends that neighbour click like any other, so the host needs no change; a guest's own setting
comes from its local default (off). Host test: `bedrock_bridging_targets_the_air_cell_beside_the_block_underfoot`.
**The NRO build and the menu row are not tried** (no devkitPro here).

## World Version Records (2026-11-20)

`LevelData::createdIn` / `savedIn` -> level.dat strings `3DAlphaCreatedIn` / `3DAlphaSavedIn` (Minecraft version, e.g.
`a1.1.2`, not the port's rNN). New worlds (both storages' `create`) get `mcver::kId` for both; every `saveLevel` sets
`savedIn`; a world with no creation tag is stamped `???` on its first save; `packWorld` rewrites level.dat once so a real
world records `???` for both. Absent tags decode as empty, so the codec still round-trips real level.dat byte for byte.
Host tests pass (full suite); the NRO build is not tried. Packing/unpacking a world is no longer byte-identical for
level.dat (convert_test excludes it). Tags are not shown in any menu yet.

## Pack Version Record (2026-11-20)

`importJar` reads the Minecraft version from the jar's `Minecraft.class` (`core/texture/jar_version.*`), drops `_NN`
hotfixes, and writes it as `3dalpha_version.txt` in the extracted pack; `PackEntry::gameVersion` carries it and
`compareGameVersions` orders versions. Verified against real a1.0.17_04..b1.2 jars. **Nothing in the game acts on the
comparison yet** (no menu warning for a newer/older pack); a real a1.1.2 jar and a1.1.2_01 have identical PNGs (CRC-compared), so
stripping `_01` is confirmed.

## Version Dots on World and Pack Rows (2026-11-20)

A world or pack row gets an 8x8 pixel dot at the right end of its button: **red = saved/extracted by an older Minecraft
version than this build, green = newer**; same version or no record = no dot. `Menu::Row::versionMark`,
`drawVersionDot` and `versionMarkFor` in `platform/switch/menu.cpp`; the value text moves left of the dot. Worlds use
`WorldEntry::savedIn` (`3DAlphaSavedIn`), packs `PackEntry::gameVersion`. Packed worlds answer from the manifest header's
formerly reserved word (`ManifestSummary::savedVersion`, `encodeGameVersion`), so the list still never inflates level.dat
and the manifest format did not change. Version logic is `core/util/game_version.*`. Host tests pass; **menu.cpp only
syntax-checked on the host, never run on a console**.

## One core for both ports (2026-12-06)

`src/core`, `src/impl` and `tests/` are now **byte-identical with 3DAlpha's**, apart from
`tests/about_test.cpp`. They are ready to become one Git submodule; the submodule itself is not
created. Host suite 2,282/2,282 (sanitized); Switch and Switch 2 builds pass. **Not run on
hardware.**

**Per-port values moved out of core** into `src/platform/port/`, globbed into `3dalpha_core` as
`PORT_SOURCES`:

- `port.cpp`: `settings::kSettingsPath` (`sdmc:/alpha/settings.ini`) and `net::ac::kGameTag`
  (`switch`).
- `about.*`, moved from `core/util/` with `git mv` (the rename is staged).

**AlphaU joined the same day** (2026-12-06): `src/core`, `src/impl` and `tests/` are now
byte-identical in **all three** repos, `tests/about_test.cpp` included (it checks the
`github.com/Grisu-FTP/` prefix, not one repository). Two changes came with it, made for the Wii U
and identical in every repo:

- **The card paths are the port's too**: `audio::kResourcesDir`, `texture::kPacksDir`/`kSkinsDir`,
  `net::kServerListPath` and `net::ac::kIdentityKeyPath`/`Prefix` are `extern` in core and defined
  in each `port.cpp` (`sdmc:/alpha/...` here, unchanged; `fs:/vol/external01/alpha/...` on the Wii
  U, whose card is not `sdmc:`).
- **No `thread_local` in core**: the leaf-decay pass counter is `TickWorld::leafPassCounter()`.
  wut's `elf2rpl` cannot relocate TLS, so a `thread_local` anywhere in core fails the Wii U build at
  its last step.

**Settings core leaves to the port; the Switch keeps the defaults:**

- Isometric icon cubes (`gui::setIconCubeHalfWidth`; the 3DS widens them for its 24-pixel
  icons).
- No pathfinder ceiling (`PathFinder::setNodeLimit`; the 3DS sets 1,024).
- The renderer's own mob budget.

**From 3DAlpha, now in this core:**

- Movement prediction for remote players and mobs (`core/entity/server_track`).
- The random-tick table.
- The old world settings move.
- Faster noise and ore generation.
- Background effect preloading (`core/audio/sample_stage`).
- The shared "Now playing" helper (`core/gui/record_message`), which `game.cpp` and `hud.cpp`
  now use in place of their own copy.

**Platform changes here:**

- **Effects decode in the background.** `App::init` decodes `random.click`, the only sound a
  menu plays, then `startPreload(&preloadEffects, WorkerRole::Io)`. Every other effect key (block
  and mob sounds included) decodes on the I/O worker while the menu is up, and
  `sound_->update()` commits it a frame at a time.
  - The I/O role, not the audio one: on Switch 1 the mixer runs at the audio role's priority on
    the same core and must not wait behind a decoder.
  - Both loading screens wait for any tail (`soundsLoading()`), so no effect is silent in a
    world.
  - With no worker it decodes inline, as before.
- Record message: `Game::recordMessage()` returns a `gui::RecordMessage`, and
  `HudState::record` points at it.

**3DAlpha took from here:**

- `e501094`'s entity units, which replace its `entity_range.hpp`. Its PICA detail shader
  decodes them behind a bool uniform.
- The stairs' resistance in `blocks.json` and `extract_blocks.py`. 3DAlpha had divided the
  model's setter value by three a second time.
- The superset storage, streamer, chunk cache, HUD and diagnostics code.

**Still different outside `src/platform`:** the packaging in `tools/`, `data/fonts`, and the
docs. The generated game headers are identical.

