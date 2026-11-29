# Retail text: StringManager

`retail_text.h` / `retail_text.cpp` port the original `StringManager`
(`StringManager.cpp`, 0x34b2c5..0x34c085 in `libsanangeles.so`). Tests are in
`tests/retail_text.cpp` (CTest `retail_text`, plus `retail_text_assets` when
`OPENGANGSTAR_RETAIL_ASSETS` is configured).

## Pack and sheet files

A pack is a language. Its index is the position in `StringManager::LANGUAGES`,
which is `retailLanguagePacks`: english, french, german, spanish, italian,
japanese. A sheet is a text table. Its index is the position in `StringManager::SHEETS`,
which is `retailStringSheets`: ch6y, menu, mtf_info, global, ch2, init, ch3, ch4,
ch5, ch6m, ch7 and about. `loadPackSheet(pack, sheet)` opens
`"<sheet>.<language>"` through the file system. If the file is absent, it returns
0 and leaves the sheet unloaded. Retail ships no `mtf_info.*` files, so it has 66
loadable sheets and 10668 strings in total.

The file is a little-endian u16 count, followed by `count` strings. Each string
is a u16 length followed by that many bytes. The only decoder of these files is
`readRetailStrings` (in `retail_text.cpp`, next to `StringManager`). `StringManager`
and the asset audit are its only users.
`readRetailStrings` validates more strictly than the original. It rejects
embedded NULs, invalid UTF-8, empty tables and trailing bytes. Retail data has
none of these.

`loadPackSheet` then rewrites each string (`retailStringSheetText`):

| Source | Result |
| --- | --- |
| `\0` | `<font color="#FFFF33">` |
| `\1` | `</font>` |
| `\\` | `\` |
| `\` followed by any other byte, such as `\n` | both bytes are dropped |
| a space before `?`, `!` or `;` | `&nbsp;` |
| `\|` | byte 17 (`MenuManager::getCharAutoLineFeed`) |

The original copies each string through static 1024-byte buffers. A string
ending in a lone `\` makes the original read stale buffer bytes, and a string of
1024 or more bytes overflows the buffers. The port rejects both cases. In
retail data, the longest source string is 505 bytes and the longest result is
655 bytes.

## String ids

`getString(id)` selects sheet `(id >> 12) & 15` and entry `id & 0xfff` of the
current pack. If that sheet is not loaded yet, `getString` loads it first.
Higher id bits are ignored. `switchPack` succeeds only when sheet 0 of the pack
is loaded. `loadPack` loads only sheet 0. In some cases the original reads out
of bounds or through a null table: there is no current pack (-1), the sheet is
12 or higher (which aliases the next pack's row), the file is absent, or the
entry is at or beyond the count. In all of these cases the port returns
`nullptr`.

## Text styles

`Application` calls `loadStyles("./TextStyles.gmap")`. The file is a
big-endian `DataStream` (read through `CityDataStream`). It holds an int count,
then framed records. Each record is an int size followed by
`Structs::TextStyle::Read`:

- int `unknown0`
- string `fontName`
- int `fontSize`
- bool `unknown12`
- ints `unknown16`, `unknown20`, `unknown24`, `unknown28` and `unknown32`
- bools `unknown36` and `unknown37`

The stream then seeks to the end of the frame. Retail has 14 styles, all with
`./font01.ttf`. Field names follow the decompiled header. `unknown0` and
`unknown16` hold ARGB-shaped values, but no consumer of the style vector is
decompiled, so the port does not name them further.

## formatAmount

`retailFormatAmount(currentPack, amount, html, currency)` ports 0x34b3c5:

| Pack | Group separator | Currency sign |
| --- | --- | --- |
| 0 (english) | `,` | `$` prefix |
| 1 (french) | space or `&nbsp;`, only when the amount is above 9999 | ` $` or `&nbsp;$` suffix |
| 2 (german) | `.` | ` $` or `&nbsp;$` suffix |
| 3 (spanish) | space or `&nbsp;`, only when the amount is above 9999 | `$` prefix |
| 4 (italian) | space or `&nbsp;` | `$` suffix |
| 5 (japanese) | `.` | ` $` or `&nbsp;$` suffix |
| -1 (no pack) | none | none |

Negative amounts keep the original arithmetic: truncating division by 10
produces digit bytes below `'0'`.

## Evidence

`port/build/reviews/OG-128/og128_oracle.py` runs the retail ARM code under
unicorn. It covers the StringManager text, `StreamReader::readStringEx`,
`getCharAutoLineFeed`, and the BufferStream, DataStream, FileStream and
ResStream text. Only the file system, libc, allocator, `__aeabi_idiv` and guard
endpoints are stubbed. The run:

- loads every pack and sheet
- resolves every string id with `getString`
- runs `loadStyles` on the retail file
- runs `formatAmount` for 1428 values, each `currentPack` from -1 to 5 and all
  four flag pairs (39984 calls)
- runs the transform on 18 authored strings

The test checks FNV-1a digests, counts and byte totals from that run. It does
not embed any retail text.

## Production string path (OG-146)

Every production string lookup goes through `RetailStringManager`: `loadPack`
and `switchPack` of the selected language, then `getString(id)`. There is no
second id resolution and no fallback to english (the original has none; retail
ships every sheet the port reads in all six languages).

- `loadCityOpening` (`city_assets.cpp`) resolves the mission titles and
  completion texts, the dialogue lines, the route objectives, the tutorial
  titles and texts (global sheet) and the failure title 0x304d and prompt
  0x5001. The port's own sheet checks remain as validation: a dialogue line
  must be on sheet 4 (ch2), an objective on sheet 4 or 6 (ch3), a tutorial
  label on sheet 3 (global). The `ch2.character` table is no longer read: the
  original Dialog command shows only `getString(textId)` in slot 2, so the
  `speaker: ` prefix the port drew was its own.
- `menu_runtime.cpp` labels the menu pages with menu-sheet ids (0x1000 | index).
- `vulkan.cpp` resolves the skip button text 0x1028 and the shop title 0x1058.

So every text now carries the `loadPackSheet` transform. The dialogue (slot 2),
mission title (slot 11) and objective (slot 9) texts reach MenuManager and the
html edit_text layout (HUD.md). The remaining raster captions read the same
markup: the colour tags select yellow, `&nbsp;` is U+00A0 and byte 17 is
dropped. The old raster's own `\0`/`\1` parsing and its `\n`-to-newline rule
are deleted; the original drops `\n`, and so does `retailStringSheetText`.
