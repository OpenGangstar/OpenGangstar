# Gameloft GameSWF extensions over the pinned fork (OG-131)

The retail `libsanangeles.so` links a Gameloft fork of GameSWF. The port builds the pinned public fork
(`cmake/GameSWF.cmake`). This document covers the Gameloft additions that the original game code
depends on, and where the port now provides them.

- Algorithms: `gameswf_ext.h` (templates over a small tree adapter) and `gameswf_ext.cpp` (the fork
  adapters and the `html_reader` port). `gameswf_ext.cpp` is compiled into `gameswf_core`.
- Fork patches: `cmake/gameswf/gameloft_extensions.cmake`, applied with the existing `patch_gameswf`
  mechanism.
- Tests: `tests/gameswf_ext.cpp` (CTest `gameswf_ext`, and `gameswf_ext_assets` when
  `OPENGANGSTAR_RETAIL_ASSETS` is configured).
- Fixtures: `tests/gameswf_ext_fixtures.inc`, numbers only. The generator
  `port/build/reviews/OG-131/og131_gen.py` builds it from unicorn runs of the retail code
  (`og131_hit.py`, `og131_html.py`, on the OG-130 harness `og130_emu.py`).

## What is implemented

| Original | Port | Fork patch |
| --- | --- | --- |
| `CanHandleMouseEvent` 0x3eca0d, `sprite_can_handle_mouse_event_callback` 0x3eca69 | `gameswf_ext::canHandleMouseEvent`, global `sprite_can_handle_mouse_event_callback` | none |
| `sprite_instance::can_handle_mouse_event` 0x3d29a5 | `spriteCanHandleMouseEvent` | replaces the fork's AS-member scan |
| `sprite_instance::get_topmost_mouse_entity` 0x3d2b99 | `spriteTopmostMouseEntity` | fork body returns its result |
| `button_character_instance::get_topmost_mouse_entity` 0x3a7dd5 | fork code | drops the fork's `is_enabled()` test |
| character +0x133 mouse-event flag, set by `sprite_instance::notify_set_member` 0x3d40f9 | `isMouseEventMemberName`, `gameloft_notify_set_member` | `character::m_gameloft_mouse_flag`, set in `sprite_instance::set_member` |
| sprite +0x2a4 enabled byte (`SetEnabled` 0x3ec271, `is_enabled` 0x3d4bc1) | the fork's `sprite_instance::m_enabled` (same byte semantics); `gameloft_set_enabled_byte` / `gameloft_enabled_byte` | none |
| `character::get_world_matrix` 0x3a9cdd, `get_world_matrix_root_change` 0x3a9c9d, `update_world_matrix` 0x3a9cf9 / sprite 0x3d2d8d (+0xe0 local, +0xf8 dirty, +0xfc world) | `worldMatrix`, `updateWorldMatrix`, `setLocalMatrix` (the `UpdateCursor` write) | `get_world_matrix()` returns the cache; `set_matrix`, `concatenate_matrix` and `set_parent` set the dirty byte; the fork's product is kept as `get_world_matrix_fork()` |
| `gameswf::matrix` `set_inverse` 0x3df118, `transform` 0x3debc8, `transform_by_inverse` 0x3df49c, `concatenate` 0x3df4cc | `inverse`, `transform`, `transformByInverse`, `concatenate` (with `infinite_to_fzero`) | used by the extensions only |
| `RenderFX::FindCharacters` 0x3ed2ad / `CollectCharacters` 0x3ed1bd | `findCharacters` / `collectCharacters`, `gameloft_find_characters` | none |
| `html_reader::parse_tag` 0x3dafb9, `html_reader::parse` 0x3db1ad | `htmlParseTag`, `htmlParse` | `format_text()` uses it for html text |
| `edit_text_character::set_text_value(const tu_string&, bool)` 0x3dc339, `set_text(.., bool)` 0x3dbd4d, `format_text(bool)` 0x3dbb9d | fork members of the same names (`gameswf_ext.cpp`) | declared in `gameswf_text.h` |

### Behaviour (as executed by the original)

- **Mouse targets.** A sprite tests its visibility, then maps the point through the inverse of its
  local matrix. It then walks the display list from the top down, skipping null and invisible
  children, and asks each child for its topmost entity. The first entity that can handle mouse events
  ends the walk. Any other entity only marks a hit, and a child named exactly `hitzone` ends the walk.
  The rules after the walk:
  - With no hit, the result is the last child's answer, which is null in practice.
  - Otherwise the sprite itself wins if it can handle mouse events.
  - If it cannot, the result is the handler found, or else the last child's answer. When a lower
    child missed after a higher one hit, that answer is null.
- **can_handle_mouse_event.** A sprite needs `is_enabled()`: its own enabled byte and its parent
  chain. Then the +0x133 flag decides, and failing that `CanHandleMouseEvent`. That function returns
  the enabled byte for a sprite whose name contains `btn`, and 1 for a non-sprite `btn` character.
  Any other character returns its +0x133 flag. An edit text handles events unless it is read-only
  (`def+0x47`). A shape never handles them.
- **+0x133.** The flag is set once, and never cleared, when a sprite member is assigned. The
  member name must start with `on` and match one of the 8 `FN_NAMES` without case:
  - `onKeyPress`, `onRelease`, `onDragOver`, `onDragOut`
  - `onPress`, `onReleaseOutside`, `onRollout`, `onRollover`

  The flag is cached at assignment, where the fork scanned 9 names on every query. `onMouseMove`
  is not one of them.
- **World matrices.** The dirty ancestor closest to the root recomputes its subtree:
  `world = parent_world * local`, with each element clamped by `infinite_to_fzero`. The cached
  matrix is then returned. The fork multiplied leaf-first (`A * (B * C)`) without the clamp. That
  differs in rounding on deep chains and gives inf/NaN where the original gives 0.
- **Search index.** The walk is pre-order in display-list order. The flags work as follows:
  - Flag 1 stops at an invisible character.
  - Flag 2 stops at a sprite whose enabled byte is 0, so a disabled sprite and its whole subtree
    are skipped.
  - Flag 4 drops unnamed matches but still recurses into them.

  The name test is `strstr`. `UpdateInput` uses `("btn", 3)`.
- **html_reader.** The reader keeps a `text_attributes` stack of 16 bytes per entry: font, size in
  twips, rgba and an underline byte. The stack starts from the field font, `(int)` text height and
  colour, and an empty text pushes nothing. The tags work as follows:
  - Any closing tag pops when more than one entry is left. So `</p>` pops although `<p>` never
    pushes.
  - `<p>` appends `"\n"` from the second paragraph on.
  - `<font>` pushes after it handles three attributes:
    - `face` makes a font copy with that name.
    - `color` takes `#hex` (read right to left, alpha forced to 0xff, `"#"` alone is black) or a
      decimal number.
    - `size` takes `N%` of the parent size (after dropping the last character), `+N` or `-N`
      (N * 20 twips, added to or taken from the parent size), or `N`, which applies only when
      greater than 0.
  - `<b>` and `<i>` push a font copy with bold +0x49 or italic +0x48 set.
  - `<u>` pushes with underline set.
  - `<img src width height>` appends an image.
  - Everything else is ignored, including `<br>` and `align`.

  Tag attributes are keyed case-insensitively, so a `name="b"` attribute turns `<font>` into
  `<b>`. A key runs from the last space before `=`. Values use the nearer of `"` or `'`. An
  unterminated value ends the attribute scan.
- **set_text(text, html).** A text equal to the current one, compared without case, does nothing,
  even if html differs. Otherwise the text is stored and cut to max_length. Then `format_text(html)`
  runs: html goes through `html_reader` and plain text through `append_text`.

## Evidence

All results come from the retail Thumb code under unicorn. Only these endpoints are scripted:

- the shape point test, an inclusive rectangle that the native test applies identically
- `append_text` / `append_image`, which are recorded
- `font::font` / `font::copy_from`, where a font is its name, bold and italic
- libc and the allocator

The real vtables of `sprite_instance`, `generic_character` and `edit_text_character` drive the hit
test. The original `tu_string`, `stringi_hash`, `smart_ptr`, `ref_counted` and array code drives the
html reader.

| Check | Count |
| --- | --- |
| `get_topmost_mouse_entity` queries over 24 random trees (4..22 nodes; sprites, shapes, edit texts, `hitzone`/`btn` names, singular and overflowing matrices) | 1440 (308 hits: 196 sprites, 51 shapes, 61 edit texts) |
| `CanHandleMouseEvent` per node, sprite `can_handle_mouse_event` per sprite | 350 / 103 |
| `FindCharacters` result order, names none/`btn`/`hitzone`/`mybtn1` x flags 0..7 | 768 (614 non-empty) |
| `get_world_matrix`, bit for bit, interleaved with local-matrix writes | 1050 |
| `html_reader::parse` over 448 synthetic strings (16 per unique html field attribute set) | 1255 events, 905 font copies, 194 images |

The html cases take their initial attributes from the retail `newmenu.swf`. Its 107 html
`DefineEditText` fields share 28 unique (height, colour) pairs. `gameswf_ext_assets` re-reads the
SWF and checks that the fixture's attribute set is exactly those 28 pairs. The strings come from a
32-bit LCG that `og131_html.py` and the test both implement, so no text is stored in the fixture.

`gameswf_ext_assets` also loads `newmenu.swf` into the patched fork and checks the live menu:

- 528 characters and 52 visible `btn` characters (`FindCharacters("btn", 3)`).
- 52 of 52 button centres reach a mouse target through the original hit test.
- 528 cached world matrices agree in translation with the fork's own product.
- In 141 of 141 text fields, `set_text_value(html, true)` lays out fewer glyphs than the same markup
  with `false`.
- A case-insensitively equal text is not formatted again.

The opening smoke test (Release, fresh `--save-dir`) passes. The main menu is presented through
Vulkan and its buttons are released through the patched hit test.

## Findings on the other extensions

- **filter_engine (`run` 0x3b06e5).** `newmenu.swf` has 89 PlaceObject3 filter lists: 84 glow and 5
  drop shadow (`menu.swf`: 12). `read_filter_list` 0x3b0c28 keeps the SWF filter id. However:
  - `filter_engine::run` (called from RenderFX 0x3ed8a8) never calls `apply`. It renders each
    filtered character into the frame buffer and reads it back (`read_frame_buffer`). It then
    stores it in `filter_texture_cache` and draws it later through `display_cached`. The cached
    image is the character's own unfiltered rendering.
  - `filter_engine::apply` 0x3b022d is called only from `glyph_texture_cache::add_glyph_region`
    0x3b2f79. Its dispatch is: 0 = copy (a drop shadow is copied, not shadowed), 1 = blur, 2 = glow.
    `apply_glow` 0x3af1b9 is an empty function, and `apply_shadow` 0x3b0099 has no caller.

  For the retail SWFs, then, the original draws filtered placements without their filters, through
  a raster cache. The fork draws them as vectors without filters. The two agree except for
  resampling. A port of `run` would need frame-buffer readback in `vulkan.cpp`, which is out of
  scope, so it is not ported.
- **BufferedRenderer** (`queueBuffer` 0x3cca79, `setMaterial` 0x3ccc05, `flush` 0x3cc785).
  - `queueBuffer` appends vertices, texture coordinates and colours in submission order. It flushes
    first when the primitive type changes or the buffer would overflow. It joins triangle strips
    with two degenerate vertices.
  - `setMaterial` flushes when the material differs.

  Batching therefore never reorders draws, and the draw order is the submission order. That is the
  order the fork's render-handler calls reach `vulkan.cpp`. Nothing is needed for draw order.
- **texture_cache, glyph_texture_cache, bitmap_glyph_provider.** These are raster caches: region
  allocation in one texture, and device-font glyph images from the platform font provider. Rendering
  of the retail text in Vulkan goes through the fork's glyph shapes and the device font that
  `menu_font.cpp` installs. The caches change where glyph pixels are stored, not the layout or the
  draw order, so they are not needed for that path. They are not ported.

## edit_text layout (OG-150)

`gameswf_ext::formatText` / `appendText` / `alignLine` (gameswf_ext.h) port
`edit_text_character::format_text(bool)` 0x3dbb9d, `append_text` 0x3da40c and `align_line` 0x3d87a0.
The fork's `format_text()` is replaced by `gameloft_format_text` (a patch in
`cmake/gameswf/gameloft_extensions.cmake`), which writes the result into the fork's glyph records.
The fork's `format_plain_text` and html span code are no longer called, and `display()` no longer
reformats when the world matrix changes (the original layout does not depend on it).

What the original does:

- **format_text.** It clears the records, the pen (+0x1a0/+0x1a4), the line and break indices and
  the bounds. Plain text is one `append_text` run with the field attributes. Html text runs
  `html_reader::parse`, and each parsed run is an `append_text(run, attributes, true)`. Then the last
  line is aligned with the *relative* pen x (+0x1a0). A field that is not multiline (def +0x45) with
  more than one record moves every record with a y offset by
  `max(0, max y) * -0.5 + (-0.5 * first height + first y)`.
- **append_text.** `scale = size / 1024` (/20 for DefineFont3). The line height is
  `size * height / units_per_em`, or `size` when that is 0. The baseline is
  `size + pen y + (leading - descent) * scale`; a run whose baseline is lower than the previous
  record's moves every record on that line down to it. The run starts at `max(0, left + indent)` plus
  the pen x. Per character (UTF-8): kerning is added first; `\r` and `\n` close the record, align the
  line and start the next one at `max(0, left + indent)`, one `line height + leading * scale + field
  leading` lower; `\b` takes back the previous glyph's advance; a space and `0x11`
  (`getCharAutoLineFeed`, zero width) record a break opportunity; with html, `&nbsp;` is a space
  without a break opportunity. The glyph is `get_glyph(code, (int)(size / 20))` with its advance
  times `scale`. Past `(x_max - x_min) - right margin - 80` the line wraps, whatever the multiline
  and word-wrap flags say: the glyphs after the last break opportunity of the last record (or the
  last glyph) move to a new line that starts at the left margin without the indent, and the closed
  line is aligned without the moved advances. The cursor (+0x198/+0x19c) follows the first `m_cursor`
  glyphs, and the bounds grow to `(x, y + descent * scale)` after each glyph.
- **align_line.** Left (0) and justify (3) do nothing; right (1) shifts by
  `((x_max - x_min) - right margin) - x - 80` and centre (2) by half of it, for every record from the
  line start that has an x offset, and the cursor.
- **Coordinates.** Records are in field coordinates. The original `display` 0x3d9891 passes the
  identity matrix to `display_glyph_records`, so no rect origin is added (the fork added `x_min` and
  `y_min`).

Font metrics are endpoints. `get_units_per_em` 0x3b1ff0 and `get_height` 0x3b253c ask the platform
glyph providers: the default bitmap provider (1024 and its entity height * 20), else a FreeType face,
else 1 and 0. The port's host answers for its device fonts through
`gameloft_set_font_metrics_provider` (menu_font.cpp: 1000 and 1242, the `head` and `hhea` values of the
retail font01.ttf and font02.ttf, which FreeType reports to the original).
Kerning, descent, leading and DefineFont3 come from the fork font; glyph advances from the fork's
`get_glyph` (the device font in production).

Neither `<u>` nor `<img>` appears in any retail SWF or string table (a scan of the retail SWFs and
string files finds only `<font>`, `<p>` and, in menu.swf, two `<b>`). Underline is carried in the records but not drawn,
and `<img>` runs (`append_image` 0x3da140) are not laid out.

### Evidence

`port/build/reviews/OG-150/og150_layout.py` runs the retail `format_text(bool)` under unicorn, with
the original `append_text`, `align_line`, `html_reader::parse`, `decode_next_unicode_character`,
`reset_bounding_box`, `rect::expand_to_point`, text_style, glyph and array code. Only the four font
metric calls (a synthetic font that the test implements identically: five metric kinds, advances by
code, bold, italic and face, missing glyphs, kerning by pair), `font::font` / `copy_from`,
`log_error`, the allocator and libc are endpoints. The fields are the 107 `DefineEditText` records
with a font in the retail newmenu.swf (rect, multiline, alignment, margins, indent, leading, text
height, colour); `gameswf_ext_assets` re-reads them and checks the fixture equals them. The strings
are synthetic (a 32-bit LCG in the generator and the test): words, UTF-8 2- and 3-byte characters,
spaces, `\n`, `\r`, `\b`, `0x11`, `&nbsp;`, long words that force wraps, and for html also `<b>`,
`<i>`, `<u>`, `<p>`, `</p>`, `<br>` and `<font>` with size, relative size, percent, face and colour.

| Check | Count |
| --- | --- |
| cases (3 per field, 214 html, cursor 0 / 4 / 1000) | 321 |
| records: font copy, colour, underline, x, y, height (bit for bit), flags | 1259 (1079 with glyphs) |
| glyphs: advance (bit for bit), code, font size | 8488 |
| state per case: bounds, cursor x/y, pen x/y, line start, break record, break glyph | 11 words |

`tests/gameswf_ext.cpp` (`gameswf_ext`) runs `gameswf_ext::formatText` over the fixture with 0
mismatches. `gameswf_ext_assets` also checks, over the live fork, that the first record of every
non-aligned field starts at `max(0, left + indent)` and that `display()` keeps the records.

## Blend modes (OG-177)

The original selects a blend mode only in `sprite_instance::display` 0x3d2ed5: it calls the render
handler's `set_blend_mode(get_blend_mode())` (vt+0x30) before the display list.
`character::get_blend_mode` 0x3a9de5 returns the outermost nonzero blend byte on the parent chain.
A patch in `cmake/gameswf/gameloft_extensions.cmake` makes the fork's `sprite_instance::display` call
`gameloft_sprite_display_blend_mode` (`gameswf_ext.cpp`), which does the same walk and calls a
render handler that implements `gameloft_blend_mode_handler` (the menu raster). The GL state each
mode selects and the raster's equations are in MATERIAL_RENDERERS.md ("GameSWF blend modes"). No
retail SWF places a character with a blend mode.

Differences from the original that remain:

- The fork's `place_object_2::execute` copies the parent's blend mode into a child placed without
  one, and a PlaceObject move without a blend mode resets the character's mode to 0 (or the
  parent's). The original copies the effect only from the tag. The first difference does not change
  `get_blend_mode` (the outermost nonzero mode still wins); the second does: after such a move the
  original keeps the character's mode. No retail SWF has a blend mode, so neither is reached.
- The original `sprite_instance::display` returns before `set_blend_mode` when the world colour
  transform's alpha multiplier is 0 (0x3d2f1e..0x3d2f28). The fork displays such a sprite, so its
  `set_blend_mode` call (and its draws) happen where the original's do not.

### Font names and missing characters (OG-714)

`MenuManager::get_fontfile` 0x2e48e8, the original's font file callback, ignores the name, bold and italic: it answers
`font01.ttf`, or `font02.ttf` while MenuManager +0x198 (the Asian font word) is set. The FreeType glyph provider
0x3b3bfc draws every device-font character of the SWFs from that file. No glyph comes from Android through JNI. The
provider of menu_font.cpp ignores the name in the same way. Before OG-714 it refused every name but "Arial" and the
GROBOLDpro ones, so the About texts (SWF font 234, "Times New Roman", which carries no glyphs) were drawn as
gameswf's empty boxes.

`menu_text_test` (`menu_text_assets`) draws every distinct character of every retail string pack through the three
SWF font names in use and requires a glyph. Five Japanese characters (U+5BCC, U+7C8B, U+8C4A, U+FF06, U+FF79) are not
in font02.ttf. The original draws the font's .notdef box for them; the port draws them from Unifont (documented
deviation).

### Text that leaves its field (OG-715)

`edit_text_character::display` 0x3d9890 draws its text records without a mask. The fork masked them with the field's
rectangle, which cut the first lines of long questions: a field that is not multiline is centred vertically by Gameloft's
extension, so a text higher than its field starts above it. `patch_gameswf` (cmake/gameswf/gameloft_extensions.cmake)
removes that mask. Clip layers of the SWF itself (the About list) still clip.

`menu_text_test` lays out every retail string, in every language, in every field that takes a string from the tables
(12042 texts). 368 of them are larger than their field in the port. The same layout with the retail FreeType metrics
gives 723; 363 texts are in both sets, so those are the original's own. The other five are at the limit and come from
GDI's rounded advances: `Texts.txtCutsceneDialog` (German 0x7064, Spanish 0x5f, at most one pixel),
`Texts.txtRaceTimer` (Spanish 0x30f7, half a pixel), the achievements title 0x30a3 in French and `widgetHelp.text`
0x1072 in English (one more wrapped line). They are drawn whole. The test holds the set of overflowing fields.

## Limitations

- **Text layout endpoints.** The layout is the original's; the font metrics, glyph advances and
  glyph images are the port's device font. The face, its EM and its line height are the original's (font02.ttf
  for its FreeType face; the bitmap provider answers only for `.fnt` paths), but GDI rasterizes it and rounds each
  advance to a whole pixel, so widths and glyph pixels can differ a little. `<font face>` resolves the face through `movie_def_impl::find_font`, and bold and
  italic are passed to the device font through the fork font's flags around `get_glyph`.
- **UTF-8.** The decoder is the tu-testbed one; only valid UTF-8 was compared with the original.
- **html_reader tag buffer.** The original copies each tag into a 512-byte stack buffer, and a
  longer tag overflows it. The port keeps the whole tag.
- **Raster paths.** The glyph filter path (`glyph_texture_cache` with `filter_engine::apply`) is not
  ported. Its effect on filtered retail text was not measured.
- **Production callers (OG-150).** `menu_runtime` is the RenderFX host: input goes through
  `RetailRenderFX` over `get_topmost_mouse_entity`, `gameloft_find_characters`,
  `gameloft_set_enabled_byte` and the cached world matrices, and MenuManager's texts call
  `set_text_value(.., true)`. No AS mouse members are installed any more. There is no cursor sprite,
  so `gameloft_set_cursor_matrix` has no production caller.
- **What the oracle cannot see.** The proxy checks inside `is_enabled` and the world-matrix
  `weak_ptr` are exercised only with live parents.
