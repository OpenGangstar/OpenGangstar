# Missing referenced retail textures

The supplied HD game-data ZIP and APK lack 111 distinct image names referenced by
170 BRES image records. This document classifies each one against the original
loader. Retail assets are not copied into the repository. Evidence comes from the
pinned `libsanangeles.so` (SHA-256
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`) and the retail
data. Addresses are Thumb function or instruction addresses.

## Result

All 111 are **genuinely absent**. None exists in the ZIP or APK under another
case, extension or directory. The APK's 62 entries are code, signatures, XML/text,
Android UI PNGs, three menu sprite sheets with their PNG atlases, and six Ogg
files. None of them is a BRES texture. The original loader
has no rule that could reach a substitute file. One name, `props_00.psd`
(`firehydrant.bdae`), has a same-stem file, `props_00.tga`. The original never
substitutes extensions, so that file is not used for this image. No alias was
added.

The data is flat: no file is in a subdirectory, and every image name is a bare
filename. All 560 resolved image records match a file in exact case. None of
them depends on Windows case-insensitive opens.

## Original resolution rule

`CResFileManager::updateExternalResources` (`0x2adb90`) loads each 20-byte image
record. `postLoadProcess` contains an inlined copy at `0x2ae1e2..0x2ae7d4`, which
it uses when root+8 is zero (true for all 359 retail BRES). Both copies run the
same steps for a record whose word +12 is 0. All 730 retail records have +12 = 0.

1. The log level is raised to ERROR (`setLogLevel(2)` at `0x2adcac`/`0x2ae31a`).
2. `driver->getTexture(string)` (vtable +0x58) is called with
   `getFileDir(bresPath) + "/" + name`. The separator constant at `0x4361d0` is
   `"/"`. `CFileSystem::getFileDir` (`0x1d3950`) returns the text before the
   last `/` or `\`, or `"."` when there is none or it is the final character.
3. If that returns null, `driver->getTexture(const char*)` (vtable +0x54) is
   called with the bare name.
4. The old log level is restored. If the texture is still null, the code asks
   `IReadFile::getExternalBuffer` (`0x1d3d6c`) for an embedded buffer. That
   function is the only implementation and always returns 0, so this step never
   supplies an image.

`CTextureManager::getTexture` (`0x2b8664`) passes the name through
`getAbsolutePath`. That function (`0x1d37d8`) only copies the string. Next come
the cache lookup `findTexture` and then `createAndOpenFile` (`0x1d36cc`). The
game adds no zip, folder or pak archive, so control reaches
`createReadFile` -> `CReadFile::openFile` -> `CFileSystem::open` (`0x1d3140`).
`ekd_makestringfile255` (`0x2d2818`) strips one leading `./`, and then plain
`fopen` runs. Nowhere in this chain is there a case fold, an extension change or
a search path.

For root-level BRES, the two attempts open the same name. The retail data's own
device log `_Debug_Log.txt` confirms this: each absent district texture appears
as two identical
`ERROR-fopen=0: CFileSystem::open-fullPath='<name>'` lines (format string at
`0x4014bc`). Twelve of the 111 names appear there. The other 99 have no entry.
The log covers a single session, so a missing entry does not prove the record is
never reached.

## Original failure behavior

- If `createAndOpenFile` returns null, `getTexture` logs `"Could not open file of
  texture"` at ELL_WARNING (`0x2b8766`) and returns null. Step 1 raised the
  level, so that warning is suppressed. The only visible output is the
  `ekd_debug_out` fopen line for each attempt.
- The null texture is stored in image record +0x10. Material preparation binds
  it, and `CCommonGLDriver::setTexture` (`0x2c6df4`, null branch `0x2c6ecc`)
  calls `glDisable(GL_TEXTURE_2D)` for that unit. The fixed-function stage then
  passes its incoming color, the primary color selection described in
  REMAINING_MATERIALS.md. Nothing is drawn with a substitute image.
- A file that opens but fails to decode logs `"Could not load texture"` at
  ELL_ERROR (`0x2b8758`) and leaves the same null texture.

## Native behavior

- `retailBresImageOpenPaths` / `openRetailBresImage` (`port/texture.h`) implement
  the exact two-attempt order, the `getFileDir` rule and the `./` strip. They add
  no substitution. `texture_resolution_test` checks them, including
  `props_00.psd` staying unresolved next to `props_00.tga`.
- `retail_asset_audit` now opens every BRES image record with that rule and
  reports: `560/730 BRES image records open under the original path order (560
  BRES-directory attempts, 0 plain-name attempts, 0 only case-insensitively)` and
  `111 distinct image names absent after both original attempts across 170
  records (1 with a same-stem texture of another extension, never substituted)`.
  For each absent name it prints a stderr line `Original texture load failure:`
  with both fopen strings and the referencing BRES. These 111 names are the known
  gap of the supplied data: the audit holds their count and a digest over each
  name and the scenes that refer to it, and exits 0 with exactly this gap. Any
  other missing or undecoded texture makes it exit 1.
- At runtime (OG-133), `loadCityMaterialTexture` (world_material_pipelines.cpp) loads each texture through
  `loadCityBresTexture` (`bres_texture.h`), which calls `openRetailBresImage` with
  the first owning BRES path. A missing file logs `Missing city texture <name>`;
  a file that opens but does not decode logs `Could not load texture <attempt>`
  for each failed attempt, continues to the plain-name attempt like the
  original, and ends with `City texture <name> did not decode. Stage disabled.`
  Both cases upload a neutral texel and mark the stage `enabled = false`, the
  native equivalent of the original `setTexture(null)` / `glDisable` path.
- Image-record word +12: any nonzero value selects the original
  `CImageFileList` branch (`cmp r3,#0` at `0x2adc30`, `0x2ae25a`). Native
  `rejectCityImageFileList` rejects every nonzero value with that evidence while
  reading the table. All 730 retail records hold 0.

## Limitations and follow-ups

- `CImageFileList` animated image lists are rejected, not implemented: the
  renderer has no per-frame texture track (see `IMAGE_FORMATS.md`). No retail
  record uses one.
- Owner lookup keys textures by image name, so if two BRES in different
  directories referenced the same name, the first loaded owner would be used.
  On the flat retail data every owner resolves to the same file.
- Native file opens are case-insensitive. Android `fopen` uses exact strings,
  but the original FAT-formatted sdcard was case-insensitive. The audit reports
  zero case-only matches, so the retail data does not depend on either behavior.
- Another 105 `CFileSystem::open-fullPath='image'` lines in the device log come
  from a caller that this work did not identify. The literal `image` appears in
  neither the library nor the BRES data.

## Per-path table

"Catalog mesh-buffer bindings" counts bindings the audit decodes from library
meshes. "Table only" names are referenced only by district scene image/material
tables. "Retail device log" counts fopen failures in `_Debug_Log.txt`; `-` means
no entry. Every Finding is *Absent* (no file in the ZIP or APK under any case,
extension or directory) unless noted.

| # | Referenced path | Referencing BRES | Catalog mesh-buffer bindings | Retail device log (fopen failures) | Finding |
| ---: | --- | --- | ---: | ---: | --- |
| 1 | `1062_road.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 2 | `1126_traffic.tga` | `busstop_poor_00.bdae` | 1 | - | Absent |
| 3 | `a_balcony.tga` | `a_rich_2floors_00.bdae`, `a_rich_big_00.bdae` | 2 | - | Absent |
| 4 | `a_beigedoor.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 5 | `a_beigedoor_00.tga` | `a_rich_2floors_00.bdae`, `a_rich_big_00.bdae` | 2 | - | Absent |
| 6 | `a_beigewindow.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 7 | `a_border.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 8 | `a_brownborder.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 9 | `a_browndoor.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 10 | `a_browndoor_00.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 11 | `a_brownwindoor_00.tga` | `a_rich_2floors_00.bdae` | 1 | - | Absent |
| 12 | `a_brownwindow.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 13 | `a_poor_appcom.tga` | `a_poor_appshop_00.bdae`, `s_poor_mexicanbarber_00.bdae` | 2 | - | Absent |
| 14 | `a_poor_comwin.tga` | `a_poor_appshop_00.bdae`, `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 3 | - | Absent |
| 15 | `a_poor_comwindow.tga` | `h_poor_garage_00.bdae` | 1 | - | Absent |
| 16 | `a_poor_redbrick.tga` | `s_poor_mexicanbarber_00.bdae` | 1 | - | Absent |
| 17 | `a_poor_redbricks.tga` | `a_poor_5floors.bdae` | 1 | - | Absent |
| 18 | `a_rich_concretbeige.tga` | `h_rich_onefloor00.bdae` | 1 | - | Absent |
| 19 | `b_minioffice_01.tga` | `b_minioffice_01.bdae` | 1 | - | Absent |
| 20 | `b_office_window_00.tga` | `b_office_00_left_00.bdae`, `b_office_00_middle_00.bdae`, `b_office_00_right_00.bdae` | 3 | - | Absent |
| 21 | `b_office_window_01.tga` | `b_office_00_left_00.bdae`, `b_office_00_middle_00.bdae`, `b_office_00_right_00.bdae` | 3 | - | Absent |
| 22 | `b_office_window_02.tga` | `b_office_00_left_00.bdae`, `b_office_00_middle_00.bdae`, `b_office_00_right_00.bdae` | 3 | - | Absent |
| 23 | `b_office_window_03.tga` | `b_office_00_left_00.bdae`, `b_office_00_middle_00.bdae`, `b_office_00_right_00.bdae` | 3 | - | Absent |
| 24 | `b_officeblock_mat_00.tga` | `block_buildings.bdae` | 3 | - | Absent |
| 25 | `b_officeblock_mat_01.tga` | `block_buildings.bdae` | 1 | - | Absent |
| 26 | `b_officeblock_mat_02.tga` | `block_buildings.bdae` | 1 | - | Absent |
| 27 | `b_officeblock_mat_03.tga` | `block_buildings.bdae` | 3 | - | Absent |
| 28 | `b_officeblock_mat_04.tga` | `block_buildings.bdae` | 1 | - | Absent |
| 29 | `b_woodfloor_00.tga` | `s_beachnightclub_00.bdae` | 1 | - | Absent |
| 30 | `beige_concrete.tga` | `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 2 | - | Absent |
| 31 | `blk_rails_00.tga` | `blk_rails_00.bdae` | 2 | - | Absent |
| 32 | `brick_00.tga` | `a_poor_beigesquare_00.bdae`, `h_rich_onefloor00.bdae` | 2 | - | Absent |
| 33 | `brickpink.tga` | `s_rich_mexicanbarber_00.bdae` | 1 | - | Absent |
| 34 | `brown_00.tga` | `h_rich_onefloor00.bdae` | 1 | - | Absent |
| 35 | `busstop_poor_00.tga` | `busstop_rich_00.bdae` | 1 | - | Absent |
| 36 | `car_shadow.tga` | `s_scrapyard_gameplay_01.bdae` | 0 (table only) | 2 | Absent |
| 37 | `cliff.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 38 | `color_bluebeige_00.tga` | `a_poor_townhbue_00.bdae` | 1 | - | Absent |
| 39 | `concrete_00.tga` | `a_poor_beigesquare_00.bdae`, `h_rich_onefloor00.bdae`, `s_cardealer.bdae` | 4 | - | Absent |
| 40 | `concrete_stairs_00.tga` | `a_poor_appshop_00.bdae`, `a_poor_beigesquare_00.bdae`, `a_rich_2floors_00.bdae` | 3 | - | Absent |
| 41 | `fence_iron_00.tga` | `a_poor_appshop_00.bdae`, `h_rich_onefloor00.bdae` | 2 | - | Absent |
| 42 | `fence_iron_01.tga` | `a_poor_townhbue_00.bdae` | 1 | - | Absent |
| 43 | `fence_wood_00.tga` | `s_beachnightclub_00.bdae` | 1 | - | Absent |
| 44 | `garage_door.tga` | `s_cardealer.bdae` | 1 | - | Absent |
| 45 | `ground_grass_00.tga` | `beverly_hills.bdae`, `hollywood.bdae`, `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 6 | Absent |
| 46 | `h_beigedoor.tga` | `a_poor_beigesquare_00.bdae` | 1 | - | Absent |
| 47 | `h_beigewin.tga` | `a_poor_beigesquare_00.bdae` | 1 | - | Absent |
| 48 | `h_beigewindoor.tga` | `h_poor_garage_00.bdae` | 1 | - | Absent |
| 49 | `h_bigwin_00.tga` | `h_rich_onefloor00.bdae` | 1 | - | Absent |
| 50 | `h_bluedoor_00.tga` | `a_poor_townhbluebeige.bdae`, `s_beachnightclub_00.bdae`, `s_shop_02.bdae`, `s_shopalone_00.bdae` | 4 | - | Absent |
| 51 | `h_door_00.tga` | `h_rich_onefloor00.bdae` | 1 | - | Absent |
| 52 | `h_poor_blue_00.tga` | `a_poor_townhbue_00.bdae` | 1 | - | Absent |
| 53 | `h_poor_bluedoor.tga` | `a_poor_townhbluebeige.bdae` | 1 | - | Absent |
| 54 | `h_poor_bluewin.tga` | `a_poor_townhbluebeige.bdae` | 1 | - | Absent |
| 55 | `h_poor_garagedoor.tga` | `h_poor_garage_00.bdae` | 1 | - | Absent |
| 56 | `h_poor_greenwin.tga` | `a_poor_townhbluebeige.bdae` | 1 | - | Absent |
| 57 | `h_rich_door.tga` | `s_rich_mexicanbarber_00.bdae` | 1 | - | Absent |
| 58 | `h_rich_win2.tga` | `s_rich_mexicanbarber_00.bdae` | 1 | - | Absent |
| 59 | `h_roofblue_00.tga` | `a_poor_townhbluebeige.bdae`, `a_poor_townhbue_00.bdae`, `s_beachnightclub_00.bdae` | 3 | - | Absent |
| 60 | `h_roofbrown_00.tga` | `a_poor_beigesquare_00.bdae`, `h_poor_garage_00.bdae`, `h_rich_onefloor00.bdae` | 3 | - | Absent |
| 61 | `h_slidedoor_00.tga` | `b_minioffice_01.bdae`, `b_office_00_left_00.bdae`, `b_office_00_middle_00.bdae`, `b_office_00_right_00.bdae`, `o_blue_01.bdae`, `s_beachnightclub_00.bdae` | 6 | - | Absent |
| 62 | `hotel_blue_grey_doors.tga` | `s_cardealer.bdae` | 1 | - | Absent |
| 63 | `light_parking.tga` | `light_park_00.bdae` | 3 | 2 | Absent |
| 64 | `light_street_00.tga` | `light_street_00.bdae`, `light_street_03.bdae` | 2 | - | Absent |
| 65 | `light_traficsingle_00.tga` | `light_trafic_00.bdae`, `light_traficsingle_00.bdae` | 2 | - | Absent |
| 66 | `makeadeal.tga` | `s_cardealer.bdae` | 1 | - | Absent |
| 67 | `o_blue_01.tga` | `b_minioffice_01.bdae`, `o_blue_01.bdae` | 2 | - | Absent |
| 68 | `o_blue_02.tga` | `o_blue_01.bdae` | 1 | - | Absent |
| 69 | `o_blue_03.tga` | `o_blue_01.bdae`, `o_short_white_00.bdae` | 2 | - | Absent |
| 70 | `o_short_beige_00.tga` | `o_short_beige_00.bdae` | 1 | - | Absent |
| 71 | `o_short_beige_door_00.tga` | `o_short_beige_00.bdae` | 1 | - | Absent |
| 72 | `o_short_white_00.tga` | `o_short_white_00.bdae` | 1 | - | Absent |
| 73 | `o_short_white_01.tga` | `o_short_white_00.bdae` | 1 | - | Absent |
| 74 | `one_way_road.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 75 | `pave.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 76 | `pillar_black_00.tga` | `h_rich_onefloor00.bdae` | 1 | - | Absent |
| 77 | `props_00.psd` | `firehydrant.bdae` | 1 | - | Absent; same-stem `props_00.tga` is not substituted |
| 78 | `r_frontdoor_beige_00.tga` | `s_shop_02.bdae` | 1 | - | Absent |
| 79 | `r_frontdoor_red_00.tga` | `a_rich_big_00.bdae` | 1 | - | Absent |
| 80 | `road_cross.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 81 | `s_4shopawning.tga` | `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 2 | - | Absent |
| 82 | `s_blueborder_00.tga` | `s_shop_00.bdae` | 1 | - | Absent |
| 83 | `s_cafe.tga` | `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 2 | - | Absent |
| 84 | `s_cardealer.tga` | `s_cardealer.bdae` | 1 | - | Absent |
| 85 | `s_cardealerwin.tga` | `s_cardealer.bdae` | 1 | - | Absent |
| 86 | `s_poor_barbershop.tga` | `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 2 | - | Absent |
| 87 | `s_poor_elpicanto.tga` | `s_poor_mexicanbarber_00.bdae`, `s_rich_mexicanbarber_00.bdae` | 2 | - | Absent |
| 88 | `s_record_00.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 89 | `s_record_01.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 90 | `s_record_02.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 91 | `s_record_03.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 92 | `s_record_04.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 93 | `s_redbrick_00.tga` | `s_record_00.bdae` | 1 | - | Absent |
| 94 | `s_redbrick_01.tga` | `s_shop_00.bdae` | 1 | - | Absent |
| 95 | `s_redbrick_02.tga` | `s_shop_00.bdae` | 1 | - | Absent |
| 96 | `s_redbrickdoor_03.tga` | `s_shop_00.bdae` | 1 | - | Absent |
| 97 | `s_restovitrine.tga` | `s_shop_02.bdae` | 1 | - | Absent |
| 98 | `s_shopalone_00.tga` | `s_shop_02.bdae`, `s_shopalone_00.bdae` | 2 | - | Absent |
| 99 | `s_shopalone_01.tga` | `s_shop_02.bdae`, `s_shopalone_00.bdae` | 2 | - | Absent |
| 100 | `s_window_00.tga` | `s_beachnightclub_00.bdae` | 1 | - | Absent |
| 101 | `s_window_01.tga` | `s_beachnightclub_00.bdae` | 1 | - | Absent |
| 102 | `s_window_02.tga` | `s_shop_00.bdae` | 1 | - | Absent |
| 103 | `sand.tga` | `beverly_hills.bdae` | 0 (table only) | 2 | Absent |
| 104 | `school_court.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 105 | `sm_awning.tga` | `s_shop_02.bdae` | 1 | - | Absent |
| 106 | `sm_sidewalk.tga` | `santa_monica.bdae`, `santa_monica_lite.bdae` | 0 (table only) | 2 | Absent |
| 107 | `sm_water_tile.tga` | `beverly_hills.bdae` | 0 (table only) | 2 | Absent |
| 108 | `table_poor_base_00.tga` | `table_poor_00_00.bdae` | 1 | - | Absent |
| 109 | `table_poor_chair_00.tga` | `longchair_wood_00.bdae`, `table_poor_00_00.bdae` | 3 | - | Absent |
| 110 | `win_small_00.tga` | `a_poor_townhbluebeige.bdae`, `h_rich_onefloor00.bdae`, `s_shop_02.bdae`, `s_shopalone_00.bdae` | 4 | - | Absent |
| 111 | `win_whitevinyl_00.tga` | `h_poor_garage_00.bdae`, `h_rich_onefloor00.bdae`, `s_beachnightclub_00.bdae`, `s_shop_02.bdae` | 4 | - | Absent |
