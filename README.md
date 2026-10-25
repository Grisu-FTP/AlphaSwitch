# AlphaSwitch

Minecraft Java Alpha 1.1.2 for the **Nintendo Switch**.

A port of [AlphaU](../AlphaU) (the Wii U port) and, through it, of
[3DAlpha](../3DAlpha), the "faithful" a1.1.2 remake for the Nintendo 3DS: the same world
generation (seed-exact), physics, save format and server protocol. `src/core`, `src/impl`,
`data/` and the host test suite are AlphaU's, unchanged; the new part is `src/platform/switch`,
which talks to libnx and OpenGL ES instead of GX2. See [docs/switch-port.md](docs/switch-port.md).

**This project heavily uses AI**, like its parents, with the same large host test suite behind it.

## One screen

The Wii U build has a television and a GamePad. The Switch has one display, so this build is
the Wii U build's arrangement where *both screens show the game*: the menus are just their rows,
and the inventory and the Creative palette are a1.1.2's own centred windows over the world. The
map, the bottom screen's tabs and the menu previews belong to the second screen and are not here.
Docked or in the hand, the touch screen drives the menus and the inventory.

## Assets

AlphaSwitch ships **no Mojang content**. Textures and sounds are the only things a player may
supply, both optional, exactly as in 3DAlpha — see [docs/assets.md](docs/assets.md). They live in
`sdmc:/alpha/`.

## Each player has their own options

The options (`settings.ini`) and the online identity key are saved **per Switch user**: in that
user's own save data when installed as a title, and under `alpha/users/<id>/` when
run from the Homebrew Menu. Two people sharing a console keep their own render distance,
controls and online identity. Worlds, packs and skins are shared.

## Online

AlphaComputer identifies a console by an identity string plus an ed25519 key staked on first
contact, as on the 3DS and Wii U. A Switch title cannot read the friend code, so the identity is
`switch:u-<32 hex>` derived from the user's account — see
[docs/switch-identity.md](docs/switch-identity.md), which is the contract the server implements.

## Building

```sh
sudo dkp-pacman -S --needed switch-dev switch-mesa switch-zlib   # libnx, devkitA64, EGL/GLES
make            # build/a1.1.2/AlphaSwitch-a1.1.2.nro    (Homebrew Menu)
make nsp        # build/a1.1.2/nsp-out/<title id>.nsp    (installable; needs hacBrewPack + your keys)
make run        # send the NRO to a console over nxlink
make test       # host test suite
```

Details in [docs/toolchain-setup.md](docs/toolchain-setup.md).

## Acknowledgements

Everything AlphaU and 3DAlpha acknowledge (see [docs/licences.md](docs/licences.md)), plus the
**devkitPro and libnx contributors**, and the **Mesa** project's nouveau driver for the Switch.

## Licence

GNU General Public License, version 3 or later — see [LICENSE](LICENSE).
