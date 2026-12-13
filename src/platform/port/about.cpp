// The credits and the notices themselves. See about.hpp for why they live in
// the binary, and docs/licences.md for the same list in prose.
//
// **Every notice below is transcribed from the licence file the installed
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
// **Nothing here is wrapped by hand.** The bottom screen's font comes off
// whichever texture pack is loaded, so its character widths are not known until
// a pack is, and a line broken to fit the built-in font would break badly under
// a pack whose glyphs are wider. Every newline below is therefore structural --
// a paragraph, or a clause in a list -- and the wrapping is left to
// `texture::wrapText`, which measures the font that is actually on screen.

#include "platform/port/about.hpp"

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
    {"the libnx contributors", "libnx, the library every Switch homebrew runs on",
     "ISC licence"},

    // **A courtesy credit and not a notice, deliberately.** libctru and citro3d
    // are linked into this binary and their licence very probably does ask for
    // one -- but no licence file ships in the devkitPro install
    // (`$DEVKITPRO/licenses` covers the tools, not the libraries), so there is
    // nothing here to transcribe. Inventing the text would be worse than owing
    // it: a notice that misquotes the licence it satisfies satisfies nothing.
    // Tracked as an open item in docs/licences.md, to be settled from upstream
    // before a release.
    {"devkitPro",
     "devkitA64 -- the toolchain this is built with", nullptr},
    // Courtesy only: Mesa is MIT-licensed and the notice belongs here, but no
    // copy of its licence ships in the devkitPro install to transcribe from, and
    // a notice that misquotes its licence satisfies nothing. Open in
    // docs/licences.md, as the devkitPro libraries were for the 3DS.
    {"the Mesa project",
     "Mesa and its nouveau driver, which draw this port's pictures through OpenGL ES",
     nullptr},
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

    // libnx, copied word for word from the COPYING that ships in devkitPro's
    // switch-tools package (`$DEVKITPRO/licenses/switch-tools/COPYING`), which is
    // the libnx authors' own licence text.
    "libnx\n"
    "Copyright 2017 libnx Authors\n"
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
