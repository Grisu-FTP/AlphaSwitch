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

AlphaComputer needs the `switch:` namespace -- see [switch-identity.md](switch-identity.md).
