// The credits and the notices themselves. See about.hpp for why they live in
// the binary, and docs/licences.md for the same list in prose.
//
// **Most notices are transcribed from the licence file the installed
// package actually ships**, not from memory and not from the upstream website:
//
//   $DEVKITPRO/portlibs/3ds/licenses/3ds-zlib/LICENSE
//   $DEVKITPRO/portlibs/3ds/licenses/3ds-libvorbisidec/COPYING
//   $DEVKITPRO/portlibs/3ds/licenses/3ds-libogg/COPYING
//   $DEVKITPRO/portlibs/switch/licenses/switch-libjpeg-turbo/LICENSE.md
//
// That is not pedantry. Checked on 2026-09-18, two of them differed from what
// docs/licences.md had recorded -- zlib's first restriction carries a sentence
// about acknowledgment that had been dropped, and both Xiph files say 2002
// rather than the 2002-2020 range the doc claimed. A notice that is nearly the
// text is not the text.
//
// newlib, Mesa and libdrm_nouveau install no licence file, so theirs come from
// their own sources: see newlib_notice.hpp and graphics_notice.hpp.
//
// **Nothing here is wrapped by hand.** The bottom screen's font comes off
// whichever texture pack is loaded, so its character widths are not known until
// a pack is, and a line broken to fit the built-in font would break badly under
// a pack whose glyphs are wider. Every newline below is therefore structural --
// a paragraph, or a clause in a list -- and the wrapping is left to
// `texture::wrapText`, which measures the font that is actually on screen.

#include "platform/port/about.hpp"

#include "platform/port/graphics_notice.hpp"
#include "platform/port/newlib_notice.hpp"

namespace mc::about {

namespace {

// Ordered as the Info screen reads them: the entries a distribution cannot drop
// first, then the ones named because it is right to and not because we are
// asked. `notices()` must stay in step with the licensed half of this.
constexpr Credit kCredits[] = {
    {"Jean-loup Gailly and Mark Adler",
     "zlib, the compression every chunk file and every Map Chunk packet is written with",
     "zlib licence"},
    {"Sun Microsystems",
     "fdlibm, the logarithm world generation draws its seeded numbers through",
     "fdlibm notice"},
#if MC_HAVE_VORBIS
    {"the Xiph.Org Foundation",
     "libvorbisidec and libogg, which decode the music and sounds you supply",
     "BSD 3-clause"},
#endif
#if MC_HAVE_JPEG
    // The first sentence is the one the IJG licence asks a program to say.
    {"the Independent JPEG Group and the libjpeg-turbo Project",
     "this software is based in part on the work of the Independent JPEG Group. libjpeg-turbo "
     "decodes the Switch users' pictures",
     "IJG and BSD 3-clause"},
#endif
    // Shipped as data (data/fonts), so this one is a notice and not only a
    // courtesy: the text was checked against upstream's own README.
    {"the libctru contributors",
     "the console font drawn when no texture pack supplies a1.1.2's own", "zlib licence"},
    {"the newlib contributors",
     "newlib, the C library underneath all of it. This product includes software developed by the "
     "University of California, Berkeley and its contributors",
     "BSD and other notices"},
    // The two consoles have a system library and a graphics stack each. The host
    // build has neither and is given to nobody: it carries the Switch's, so that
    // the tests cover them.
#ifdef __SWITCH2__
    {"the libounce and libnx contributors",
     "libounce, the library every Switch 2 homebrew runs on, made from libnx", "ISC licence"},
    {"Microsoft Corporation and Daan Leijen", "mimalloc, the memory allocator inside libounce",
     "MIT licence"},
    {"the OunceVK, Mesa and Rust projects",
     "OunceVK, which is Mesa's NVK and Zink drivers on the Switch 2 and draws this port's pictures "
     "through OpenGL ES, and the Rust standard library inside it",
     "MIT and BSD licences"},
#else
    {"the libnx contributors", "libnx, the library every Switch homebrew runs on",
     "ISC licence"},
    {"the Mesa and nouveau projects",
     "Mesa, its nouveau driver and libdrm_nouveau, which draw this port's pictures through OpenGL "
     "ES",
     "MIT and BSD licences"},
#endif

    {"devkitPro",
     "devkitA64 -- the toolchain this is built with", nullptr},
    {"the AlphaU contributors",
     "AlphaU, the Wii U port this one is derived from -- the platform layer is its", nullptr},
    {"the 3DAlpha contributors",
     "3DAlpha, the Nintendo 3DS port this one is derived from -- the game logic here is its",
     nullptr},
    {"RSDuck",
     "craftus_reloaded, the 3DS Minecraft clone whose rendering and threading this one learned "
     "from, by way of 3DAlpha",
     nullptr},
    {"RaphiMC and ViaVersion",
     "ViaLegacy, which documents the 2010 protocol. Read as documentation; none of its code is "
     "here",
     nullptr},
    {"OrnitheMC",
     "the mappings that make the original jar readable, so every number here could be checked "
     "against it",
     nullptr},
    {"Tommaso Checchi",
     "the visibility-graph algorithm that decides which chunks are worth drawing", nullptr},
};

// Reproduced in full rather than summarised, because each of these says so
// itself. The Xiph blocks keep the original's ``AS IS'' quoting: it is what the
// file says, and a notice is quoted, not tidied.
constexpr const char* kNotices[] = {
    "zlib\n"
    "Copyright (C) 1995-2024 Jean-loup Gailly and Mark Adler\n"
    "\n"
    "This software is provided 'as-is', without any express or implied warranty. In no event "
    "will the authors be held liable for any damages arising from the use of this software.\n"
    "\n"
    "Permission is granted to anyone to use this software for any purpose, including commercial "
    "applications, and to alter it and redistribute it freely, subject to the following "
    "restrictions:\n"
    "\n"
    "1. The origin of this software must not be misrepresented; you must not claim that you "
    "wrote the original software. If you use this software in a product, an acknowledgment in "
    "the product documentation would be appreciated but is not required.\n"
    "2. Altered source versions must be plainly marked as such, and must not be misrepresented "
    "as being the original software.\n"
    "3. This notice may not be removed or altered from any source distribution.",

    // The font in data/fonts, extracted from libctru. Same licence as zlib's
    // above, different holder, so it is quoted rather than referred to.
    "libctru (console font)\n"
    "Copyright (C) the libctru contributors\n"
    "\n"
    "This software is provided 'as-is', without any express or implied warranty. In no event "
    "will the authors be held liable for any damages arising from the use of this software.\n"
    "\n"
    "Permission is granted to anyone to use this software for any purpose, including commercial "
    "applications, and to alter it and redistribute it freely, subject to the following "
    "restrictions:\n"
    "\n"
    "1. The origin of this software must not be misrepresented; you must not claim that you "
    "wrote the original software. If you use this software in a product, an acknowledgment in "
    "the product documentation would be appreciated but is not required.\n"
    "2. Altered source versions must be plainly marked as such, and must not be misrepresented "
    "as being the original software.\n"
    "3. This notice may not be removed or altered from any source distribution.",

    kNewlibNotice,

    // libnx's LICENSE.md and libounce's, which libounce installs side by side in
    // `$DEVKITPRO/libounce/licenses`. The two ask in the same words.
#ifdef __SWITCH2__
    "libounce and libnx\n"
    "Copyright (c) 2026 libounce contributors\n"
#else
    "libnx\n"
#endif
    "Copyright 2017-2018 libnx Authors\n"
    "\n"
    "Permission to use, copy, modify, and/or distribute this software for any purpose with or "
    "without fee is hereby granted, provided that the above copyright notice and this "
    "permission notice appear in all copies.\n"
    "\n"
    "THE SOFTWARE IS PROVIDED \"AS IS\" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO "
    "THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO "
    "EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL "
    "DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN "
    "AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN "
    "CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.",

#ifdef __SWITCH2__
    // `$DEVKITPRO/libounce/licenses/mimalloc-MIT.txt`.
    "mimalloc\n"
    "Copyright (c) 2018-2025 Microsoft Corporation, Daan Leijen\n"
    "\n"
    "Permission is hereby granted, free of charge, to any person obtaining a copy of this "
    "software and associated documentation files (the \"Software\"), to deal in the Software "
    "without restriction, including without limitation the rights to use, copy, modify, "
    "merge, publish, distribute, sublicense, and/or sell copies of the Software, and to "
    "permit persons to whom the Software is furnished to do so, subject to the following "
    "conditions:\n"
    "\n"
    "The above copyright notice and this permission notice shall be included in all copies "
    "or substantial portions of the Software.\n"
    "\n"
    "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, "
    "INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A "
    "PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT "
    "HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF "
    "CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR "
    "THE USE OR OTHER DEALINGS IN THE SOFTWARE.",
#endif

    kGraphicsNotice,

    "fdlibm\n"
    "Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.\n"
    "\n"
    "Developed at SunSoft, a Sun Microsystems, Inc. business.\n"
    "\n"
    "Permission to use, copy, modify, and distribute this software is freely granted, provided "
    "that this notice is preserved.",

#if MC_HAVE_VORBIS
    "libvorbisidec (Tremor) and libogg\n"
    "Copyright (c) 2002, Xiph.org Foundation\n"
    "\n"
    "Redistribution and use in source and binary forms, with or without modification, are "
    "permitted provided that the following conditions are met:\n"
    "\n"
    "- Redistributions of source code must retain the above copyright notice, this list of "
    "conditions and the following disclaimer.\n"
    "\n"
    "- Redistributions in binary form must reproduce the above copyright notice, this list of "
    "conditions and the following disclaimer in the documentation and/or other materials "
    "provided with the distribution.\n"
    "\n"
    "- Neither the name of the Xiph.org Foundation nor the names of its contributors may be used "
    "to endorse or promote products derived from this software without specific prior written "
    "permission.\n"
    "\n"
    "THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS ``AS IS'' AND ANY "
    "EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF "
    "MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE "
    "FOUNDATION OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, "
    "EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF "
    "SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) "
    "HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR "
    "TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS "
    "SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.",
#endif

#if MC_HAVE_JPEG
    // The Modified BSD text covers the TurboJPEG API, and the IJG licence asks
    // for its sentence: section 2 of the LICENSE.md's own summary.
    "libjpeg-turbo\n"
    "This software is based in part on the work of the Independent JPEG Group.\n"
    "\n"
    "Copyright (C)2009-2021 D. R. Commander.  All Rights Reserved.\n"
    "Copyright (C)2015 Viktor Szathm\xC3\xA1ry.  All Rights Reserved.\n"
    "\n"
    "Redistribution and use in source and binary forms, with or without modification, are "
    "permitted provided that the following conditions are met:\n"
    "\n"
    "- Redistributions of source code must retain the above copyright notice, this list of "
    "conditions and the following disclaimer.\n"
    "- Redistributions in binary form must reproduce the above copyright notice, this list of "
    "conditions and the following disclaimer in the documentation and/or other materials "
    "provided with the distribution.\n"
    "- Neither the name of the libjpeg-turbo Project nor the names of its contributors may be "
    "used to endorse or promote products derived from this software without specific prior "
    "written permission.\n"
    "\n"
    "THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS \"AS IS\", AND ANY "
    "EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF "
    "MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL "
    "THE COPYRIGHT HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, "
    "SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT "
    "OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) "
    "HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR "
    "TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS "
    "SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.",
#endif
};

// tests/about_test.cpp checks this too, but only on the host, which sees neither
// console's own half of the lists.
constexpr usize licensedCredits()
{
    usize count = 0;
    for (const Credit& credit : kCredits) {
        count += credit.licence != nullptr ? 1 : 0;
    }
    return count;
}
static_assert(licensedCredits() == sizeof(kNotices) / sizeof(kNotices[0]),
              "every credit that names a licence has its notice, and no other");

}  // namespace

Span<const Credit> credits()
{
    return Span<const Credit>(kCredits, sizeof(kCredits) / sizeof(kCredits[0]));
}

Span<const char* const> notices()
{
    return Span<const char* const>(kNotices, sizeof(kNotices) / sizeof(kNotices[0]));
}

}  // namespace mc::about
