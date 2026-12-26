# Licences

This program's own licence, and the third-party notices that have to travel with a binary
built from this tree.

**They travel inside it.** Every notice below is also compiled into the binary, in
[`src/platform/port/about.cpp`](../src/platform/port/about.cpp), and a player reads it on the
**Options → Info** row. This file is the same list in prose, for whoever has the repository;
it is no longer the only copy. See [Where the notice lives in a shipped binary](#where-the-notice-lives-in-a-shipped-binary--decided).

After the first section, which is the licence this tree *grants*, every entry is a notice it
*owes*. Most of those are libraries the build *links*, so their source is not in this repository but
their code ends up inside a distributed `.nro` or `.nsp`. One — fdlibm — is transcribed
into the tree, and is marked as such.

See [CONTRIBUTING.md](../CONTRIBUTING.md#licensing-discipline) for the rules this file
exists to satisfy, and [assets.md](assets.md#licensing-rules) for the separate question of
game content, which is never bundled at all.

**Transcribed from the installed package's own licence file where there is one, not from
upstream's website, and checked on 2026-09-18.** That check is not a formality: it corrected two things this
file previously had wrong, both marked below.

## AlphaSwitch's own licence

**GPL-3.0-or-later**, in [`LICENSE`](../LICENSE) at the root. This section is here because the
question "what is this file's licence" has two halves and only one of them is third-party: every
other entry below is a notice this tree *owes* someone, and this is the one it *grants*.

Two consequences worth stating rather than leaving to be inferred:

- **A release asset owes its source.** The CI publishes `.nro` and `.nsp` files to a
  release (see [build-versions.md](build-versions.md)); those are conveyed binaries, and GPLv3
  §6 is satisfied by the public repository the release is built from and tagged in. If a build is
  ever handed out from somewhere that is not this repository, it has to carry the offer itself.
- **Nothing below conflicts with it.** zlib, fdlibm and the Xiph BSD terms are permissive, and
  craftus_reloaded is MIT — all of them GPL-compatible in the direction that matters, which is
  inbound. ViaLegacy is GPLv3 and is read as documentation only; no code from it is here, so the
  compatibility question never arises.

The GPL applies to this program and not to the game it reimplements. No Mojang code or asset is
in this tree or in a binary built from it — see [assets.md](assets.md#licensing-rules) and
[CONTRIBUTING.md](../CONTRIBUTING.md#licensing-discipline), which is the rule that keeps it so.

## zlib

Used for the gzip and zlib streams in Alpha chunk files and Map Chunk packets. Source:
`$DEVKITPRO/portlibs/3ds/licenses/3ds-zlib/LICENSE`, with the copyright line from
`zlib.h` (1.3.1). The host build links the system zlib (zlib-ng on some distributions) under
the same terms.

**Corrected 2026-09-18:** the first restriction carries a sentence about acknowledgment
that this file had dropped.

> Copyright (C) 1995-2024 Jean-loup Gailly and Mark Adler
>
> This software is provided 'as-is', without any express or implied warranty. In no event
> will the authors be held liable for any damages arising from the use of this software.
>
> Permission is granted to anyone to use this software for any purpose, including
> commercial applications, and to alter it and redistribute it freely, subject to the
> following restrictions: 1. The origin of this software must not be misrepresented; you
> must not claim that you wrote the original software. If you use this software in a
> product, an acknowledgment in the product documentation would be appreciated but is not
> required. 2. Altered source versions must be plainly marked as such, and must not be
> misrepresented as being the original software. 3. This notice may not be removed or
> altered from any source distribution.

## fdlibm

**The one third-party work whose code is in this tree.**
[`src/core/util/strict_math.hpp`](https://github.com/Grisu-FTP/AlphaCore/blob/main/src/core/util/strict_math.hpp) transcribes fdlibm 5.3's
`__ieee754_log` whole, because `java.lang.StrictMath` is specified against exactly those
algorithms and world generation's seeded random stream has to agree with a 2010 JVM bit for
bit. glibc's `log` is correctly rounded; fdlibm's is not; Java specifies the one that is
not. The file's own header explains the rest.

Sun's terms are permissive but conditional on the notice surviving, which makes this the
one entry here that a source release owes as much as a binary release does.

> Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
>
> Developed at SunSoft, a Sun Microsystems, Inc. business.
>
> Permission to use, copy, modify, and distribute this software is freely granted, provided
> that this notice is preserved.

## libvorbisidec (Tremor) and libogg

Xiph.Org's fixed-point Ogg Vorbis decoder and its container library, linked on the 3DS
target to decode the `.ogg` files a player supplies in `sdmc:/3dalpha/resources/`. The host
build links the reference `libvorbisfile` instead, under the same licence. Source:
`$DEVKITPRO/portlibs/3ds/licenses/3ds-libvorbisidec/COPYING` and `.../3ds-libogg/COPYING`,
which are byte-identical to each other.

**Optional.** A build without them produces a binary with no audio rather than no binary,
so a distribution that omits them does not carry this notice — and `MC_HAVE_VORBIS` drops
it from the Info screen too, since a notice for code that is not in the binary is a claim
about that binary that is not true.

**Corrected 2026-09-18:** the installed COPYING says `2002`, not the `2002-2020` range this
file previously claimed.

**The check this file used to defer is done.** Both installed `COPYING` files are the
BSD-3 text below; neither is one of Tremor's differently-licensed branches.

> Copyright (c) 2002, Xiph.org Foundation
>
> Redistribution and use in source and binary forms, with or without modification, are
> permitted provided that the following conditions are met:
>
> - Redistributions of source code must retain the above copyright notice, this list of
>   conditions and the following disclaimer.
> - Redistributions in binary form must reproduce the above copyright notice, this list of
>   conditions and the following disclaimer in the documentation and/or other materials
>   provided with the distribution.
> - Neither the name of the Xiph.org Foundation nor the names of its contributors may be
>   used to endorse or promote products derived from this software without specific prior
>   written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS ``AS IS'' AND ANY
> EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
> MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
> THE FOUNDATION OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
> EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
> SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
> HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
> TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
> SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## libjpeg-turbo — AlphaSwitch

Decodes a Switch user's profile picture for the Controllers screen (`profile_picture.cpp`, through
the TurboJPEG API). Source: `$DEVKITPRO/portlibs/switch/licenses/switch-libjpeg-turbo/LICENSE.md`,
checked 2026-12-13. Its own summary asks a program that links it statically for two things: the
text of the Modified BSD License, and this sentence:

> This software is based in part on the work of the Independent JPEG Group.

**Optional**, as Vorbis is: without it the build draws placeholders, and `MC_HAVE_JPEG` drops the
credit and the notice from the binary.

> Copyright (C)2009-2021 D. R. Commander.  All Rights Reserved.
> Copyright (C)2015 Viktor Szathmáry.  All Rights Reserved.
>
> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions are met:
>
> - Redistributions of source code must retain the above copyright notice,
>   this list of conditions and the following disclaimer.
> - Redistributions in binary form must reproduce the above copyright notice,
>   this list of conditions and the following disclaimer in the documentation
>   and/or other materials provided with the distribution.
> - Neither the name of the libjpeg-turbo Project nor the names of its
>   contributors may be used to endorse or promote products derived from this
>   software without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS",
> AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
> IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
> ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR CONTRIBUTORS BE
> LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
> CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
> SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
> INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
> CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
> ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
> POSSIBILITY OF SUCH DAMAGE.

## libctru's console font — AlphaU, settled

AlphaU links nothing from libctru, but it **ships libctru's 8 x 8 console font as data**
(`data/fonts/libctru_console_8x8.bin`), drawn when no texture pack supplies `default.png`.
libctru is under the zlib licence; the notice in `data/fonts/README.md` was checked word
for word against the licence section of `devkitPro/libctru`'s own README on 2026-09-19,
not written from memory.

## Where the notice lives in a shipped binary — decided

**In `.rodata`, behind the Options → Info row.** `src/platform/port/about.cpp`, with the two long texts
beside it, holds every notice above and below as a `const char[]`, and `src/platform/switch/menu.cpp` shows
them after the credits. Nothing can separate them from the code they cover, and they are the same in an
`.nro` and an `.nsp`. A file in the repository would only reach the people who have the repository.

**What has to hold.** A credit that names a licence has that licence's text: a `static_assert` in `about.cpp`
checks the count for each console, and `tests/about_test.cpp` checks the rest on the host. This file and
`about.cpp` are kept in step by hand.

## newlib

The C library, linked into both consoles' builds by devkitA64. A collection of parts under their own
terms, mostly BSD, which ask for the notice to travel with a binary. The text is long, so it is only in
[`src/platform/port/newlib_notice.hpp`](../src/platform/port/newlib_notice.hpp), taken from newlib
4.6.0's own files for the objects both link maps name. GCC's libgcc and libstdc++ ask for no notice,
under the GCC Runtime Library Exception.

## The system library and the graphics stack

Each console has its own, and each build's Info screen names only what is in it (`__SWITCH2__` in
`about.cpp`).

| | Switch | Switch 2 |
| --- | --- | --- |
| System | libnx, ISC | libounce, made from libnx, ISC; mimalloc inside it, MIT |
| Graphics | Mesa 20.1.0-rc3 with nouveau, and libdrm_nouveau: MIT, a few files BSD | OunceVK 20261123.1 (Mesa 26.2.2 with NVK and Zink): MIT, a few files BSD; the Rust standard library and its crates inside it, used under MIT |

* The libounce, libnx and mimalloc texts are the ones libounce installs in `$DEVKITPRO/libounce/licenses`.
* The graphics texts are in
  [`src/platform/port/graphics_notice.hpp`](../src/platform/port/graphics_notice.hpp), taken from the
  packages' sources. Files with the same words share one block, under all the names they carry.
* Mesa's `threads_posix.c` is under the Boost licence and `compiler_builtins` partly under Apache 2.0 with
  the LLVM exception; neither asks for a notice in a compiled program.
* After an update of any of these packages, check the texts again.
