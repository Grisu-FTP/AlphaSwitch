# AlphaSwitch

Minecraft Java Alpha 1.1.2 for the **Nintendo Switch**.

Part of "Alpha" series of Ports, a "faithful" a1.1.2 remake for the Nintendo Switch

**This project uses AI**

## Assets

AlphaSwitch ships **no Mojang content**. Textures and sounds are supplied by the Player, both optional


Import Assets:


**Textures**

Put a Compatible Texture Pack into `SD:/Alpha/Packs/` or put a Jar into there to Extract its Textures and Create a TexturePack out of that

Then To Apply go into `Options -> Texture Pack`

**Sounds**

Run the Minecraft Version you want to get the Sounds from once on a Linux, Windows or Mac PC with your real game license once to let the Minecraft launcher download the Assets (Sounds are not stored in the Jar)

Then Download & Run [AlphaExtractor](https://github.com/Grisu-FTP/AlphaExtractor) to extract and Sort those Assets\
It will Try to automatically detect the location of the Launcher Asset Files, but if you use a special launcher you might have to tell it where to look manually

Then Put the Folder created into `SD:/Alpha/Resources/`\
Each version above 1.6 will have difference Assets and thus Every version gets its own Folder (Pre 1.6 Versions share 1 Folder)\
example for Alpha 1.1.2 `SD:/Alpha/Resources/p1.6Re/`

## Features

`1:1 Exact World Gen. Same Seed Produced the same World as The real Game `\
`Version Exact Gameplay`\
`Optional Fixes and Options (Bedrock-Style Bridging, Modern Fence placement, Fix Bedrock Generation Holes) `\
`Good Performance`\
`Vanilla TexturePack, Skin and World Compatible`\
`Multiplayer (Crossplay between other Ports like the 3Ds and Wii u AND with vanilla servers on the same version)`\
`World Transfer Feature`

## Building

**SWITCH 1**

```sh
sudo dkp-pacman -S --needed switch-dev switch-mesa switch-zlib   # libnx, devkitA64, EGL/GLES
make            # build/a1.1.2/AlphaSwitch-a1.1.2.nro    (Homebrew Menu)
make nsp        # build/a1.1.2/nsp-out/<title id>.nsp    (installable; needs hacBrewPack + your keys)
```

**SWITCH 2**

```sh
#Setting up the Repo
sudo dkp-pacman-key --lsign-key DFEAE7FA965D1E6C0D41D4D75DB9FDBFA4A4DE29                                                                                                                                                                                  
                 
# add to /opt/devkitpro/pacman/etc/pacman.conf:                                                                                                                                                                                                                            
# [ounce]                                                                                                                                                                                                                                                                
# Server = https://pkg.ouncebrew.org                                                                                                                                                                                                            
                           
make TARGET=switch2        # build/switch2-a1.1.2/AlphaSwitch2-a1.1.2.nro                                                                                                                                                                                                  
make TARGET=switch2 nsp    # build/switch2-a1.1.2/nsp-out/<title id>.nsp (has its own title ID)
```

**CHANGE VERSION**

```sh
make VERSION=a1.2.6        # another game version; can be combined with TARGET=switch2 
```

## Local Multiplayer

Multiple Switches can Play Locally without an Internet Connection\
The Switch OS has some Restrictions with that so only games compatible with eachother work

What i mean by that is, that if you use Title Override to start Homebrew Launcher, then the game will inherit that Titles TitleID\
On the Switch games have to declare what TitleIDs local multiplayer can be played with, that also carries over

So you have to make sure to play either the same game or 2 games that can play locally together anyway, for example "Minecraft for Nintendo Switch" and "Minecraft" (The Switch 1 and 2 Version of the current bedrock edition) can play together, thus 2 Switches playing through them also can

If you install the NSP then that install will have its own TID and thus can only play with other NSP installs

Switch 1 Players can bypass this limit by trying this optional [Sysmodule "LDN-ID"](https://github.com/Grisu-FTP/LDN-ID)

## Acknowledgements

Everything AlphaU and 3DAlpha acknowledge (see [docs/licences.md](docs/licences.md)), plus the
**devkitPro and libnx contributors**, and the **Mesa** project's nouveau driver for the Switch.

## Licence

GNU General Public License, version 3 or later — see [LICENSE](LICENSE).
