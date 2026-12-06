# AlphaSwitch

Minecraft Java Alpha 1.1.2 for the **Nintendo Switch**.

Part of "Alpha" series of Ports, a "faithful" a1.1.2 remake for the Nintendo Switch

**This project uses AI**

## Assets

AlphaSwitch ships **no Mojang content**. Textures and sounds are supplied by the Player, both optional


Import Assets:


**Textures**

Put a Compatible Texture Pack into SD:/Alpha/Packs/ or put a Jar into there to Extract its Textures and Create a TexturePack out of that

Then To Apply go into `Options -> Texture Pack`

**Sounds**





## Features

`1:1 Exact World Gen. Same Seed Produced the same World as The real Game `\
`Version Exact Gameplay`\
`Optional Fixes and Options (Bedrock-Style Bridging, Modern Fence placement, Fix Bedrock Generation Holes) `\
`Good Performance`\
`Vanilla TexturePack, Skin and World Compatible`\
`Multiplayer (Crossplay between other Ports like the 3Ds and Wii u AND with vanilla servers on the same version)`\
`World Transfer Feature`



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
