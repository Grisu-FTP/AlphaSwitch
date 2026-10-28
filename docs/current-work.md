# Current work

Last verified: 2026-10-25. A compact handoff, not a substitute for inspecting the current diff.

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
hotbar selects that slot (`App::hotbarTouch`). Creative palette unchanged. Builds; unverified on
hardware -- feel constants are `kPointer*`/`kSnap*` in `container.cpp`.

## F5 views (2026-10-28)

**Left stick click** cycles first person -> third person from behind -> from the front
(`Game::viewCamera`, 4-block boom clipped by `rayTrace`). The local body is a `net::RemotePlayer`
stand-in (`Game::selfBody_`) drawn by `render::buildSelfPlayer`. Copied from the jar (`RenderPlayer`, `ModelBiped`, `EntityLiving`):
`RemotePlayer::turnBody` is `renderYawOffset` (head free to 75 deg, body follows the walk), the model is
0.9375 scale, limb phase is `limbSwing - limbAmount * (1 - partial)` (this also fixed 20 Hz leg stepping
on visitors), the right arm lifts when holding, the held item is posed on the arm
(`buildHeldItemInHand`: block / `isFull3D` tool / flat icon), worn armour is drawn off the armour sheet.
`PlayerPasses` splits a body into entity, armour and held-item buffers. Visitors show held items but
not armour (the wire does not carry it). Builds, host tests pass; unverified on hardware.

AlphaComputer needs the `switch:` namespace -- see [switch-identity.md](switch-identity.md).
