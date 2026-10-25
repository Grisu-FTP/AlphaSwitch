# Fonts

`libctru_console_8x8.bin` is libctru's default console font (`default_font_bin`, 2,048
bytes: 256 glyphs, 8 x 8, one bit per pixel, top row first, bit 7 leftmost), extracted
from libctru 2.7.0 as installed by devkitPro. It is the text AlphaU draws when no texture
pack supplies a1.1.2's `default.png` -- the same fallback 3DAlpha uses on the 3DS, where
it reads the font out of libctru at run time. `core/gui/text` turns it into a proportional
font with a1.1.2's width rules (`gui::fontFromBitmap`).

libctru is distributed under the zlib licence:

> This software is provided 'as-is', without any express or implied warranty. In no event
> will the authors be held liable for any damages arising from the use of this software.
>
> Permission is granted to anyone to use this software for any purpose, including
> commercial applications, and to alter it and redistribute it freely, subject to the
> following restrictions:
>
> 1. The origin of this software must not be misrepresented; you must not claim that you
>    wrote the original software. If you use this software in a product, an acknowledgment
>    in the product documentation would be appreciated but is not required.
> 2. Altered source versions must be plainly marked as such, and must not be misrepresented
>    as being the original software.
> 3. This notice may not be removed or altered from any source distribution.

Copyright (C) the libctru contributors, https://github.com/devkitPro/libctru
