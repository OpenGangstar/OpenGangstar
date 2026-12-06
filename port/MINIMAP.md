# MiniMap (OG-124)

`retail_minimap.*` ports the original `MiniMap` (MiniMap.cpp, 116 bytes) and the parts of the `Map`
singleton (Map.cpp) that it drives. It is renderer independent: `draw2d` emits `RetailHudCommand`s
(retail_hud.h) in the original call order. The older approximate helpers in the same files
(`retailMinimapUv`, `retailMinimapSample`, `retailMinimapMarkerOffset`, `retailMinimapScale`,
`retailMinimapAnimationStep`) stay for the asset audit. vulkan.cpp no longer uses `retailMinimapSample`
or `retailMinimapMarkerOffset`.

## What is ported

| Original | Address | Port |
|---|---|---|
| `MiniMap::MiniMap(ASprite*, 5, 6, 7, 22)` | 0x3295a5 | `RetailMiniMap` ctor |
| `MiniMap::update(double)` | 0x3294b9 | `RetailMiniMap::update` |
| `MiniMap::_calculateXYOffset` | 0x329901 | `RetailMiniMap::calculateXYOffset` |
| `MiniMap::draw2d` | 0x32a0f9 | `RetailMiniMap::draw2d` |
| `registerForMapTracking` / `deregisterForMapTracking` / `deregisterAllForMapTracking` | 0x329679 / 0x3296f9 / 0x329565 | same names |
| `ScriptManager::displayOnMinimap` | 0x33e975 | `retailDisplayOnMinimap` |
| `Map::setMap` / `Map::draw` | 0x328b41 / 0x328c49 | `RetailMapState::setMap` / `draw` |
| `CMatrix4::buildTextureTransform` | 0x28f1c5 | `retailTextureTransform` |
| `vector3d::normalize`, `vector3d::rotateXYBy`, `vector2d::rotateBy` | 0x20a2d1, 0x254f81, 0x329381 | `retailIrrNormalize`, `retailIrrRotateXYBy`, `retailIrrRotateBy` |

### Constructor

The constructor calls `VirtualButton(sprite, frame, type 7, hand)`, which sets the HudElement flags
to 4. It then sets the following fields:

- Inset (+72): 18.
- Scale (+76): 1.
- +80..+92: zero.
- Speed thresholds (+96, +100): 30 and 100.
- Scale range (+104, +108): 1.5 and 2.5.
- North frame (+112): the last argument, 22.

It calls `TargetMarker::init(sprite, 6, 7)` and shrinks the touch region by the inset on each side.
`Map::Map` calls `setMap(1)`, the prison map. City play calls `setMap(0)`.

`setMap` sets the bounds, the origin (+60, +64), `pixelsPerUnit = width / (maxX - minX)` and its
inverse. The city bounds are -80000..80000 on both axes. The prison bounds are x 184700..190700 and
y 6000..12000.

### Update

`update` returns when there is no followed object (+68) or when flags bit 0 is clear. Otherwise it
sets the scale from `GetSpeed` (vtable +88):

- speed <= 30: 1.5.
- speed < 100: linear between 1.5 and 2.5.
- otherwise (NaN included): 2.5.

It then calls `AnimObject::UpdateFrame` on every marker registered with `flag` true. This is the
blip blinking: markers registered with `false` keep their first frame.

### Registry

The registry is an STLport list of `{LevelObject*, AnimObject*, bool}`:

- **Register.** It ignores an object whose +44 animation id is -1, and an object that is already
  listed. Otherwise it creates `new AnimObject` with the MiniMap sprite and `SetAnim(+44)`, then
  appends a 20-byte node.
- **Deregister.** It also tests +44 == -1 first. An object registered while its icon was set and
  later changed to -1 cannot be removed: the trace confirms it stays listed. It deletes the marker
  and the node.
- **Deregister all.** It deletes every marker, then clears the list.

The port keeps the ids in `std::list<Tracked>` in insertion order. The caller passes the icon that
the call reads.

`displayOnMinimap(object, visible, flag)` uses LevelObject +4 bit 0x20:

- visible with the bit set: does nothing.
- visible with the bit clear: registers the object (when CHudManager +136 is set) and sets the bit,
  even with no MiniMap.
- not visible: clears the bit and deregisters the object.

### `_calculateXYOffset(position, clip, north, special)`

This function returns a point in HUD pixels. The steps:

1. **Inputs.** `ratio = Map.pixelsPerUnit / scale`. The camera direction is `lookAt - position`
   with z set to 0, normalised. The frame size comes from the MiniMap frame's first module (113x113).
2. **Marker in range (not north).** The offset from the followed object has length
   `sqrt(double)` of the float square.
   - A zero length returns `(int)(ratio * followed.X), (int)(ratio * followed.Y)` with no frame
     offset. This is the original's raw scaled world position.
   - Otherwise the angle is `acosf` of the clamped cosine to the camera direction. Its sign comes
     from the side of the direction rotated by 90 degrees.
   - When `ratio * length` is under `(int)sqrtf(halfW^2 + halfH^2)` of the clip, the function
     rotates `(0, distance)` by `(angle + pi) * 57.29578f` degrees and adds it to the frame centre.
     If that point is strictly inside the inset, it returns the point plus the module offset.
   - Otherwise a `special` call returns `(-1, -1)` plus the module offset (-6, -3), which is never
     drawn.
3. **North.** The angle is taken against the position vector (0, 1, 0). It is negated when
   `direction.X > 0`.
4. **Edge clamp.** The function maps the angle onto the square inset border. Each exact multiple of
   pi/4 has its own corner or mid-edge. Between them it interpolates linearly along the edges, as
   the decompiled source spells out. Then it adds the module offset.

### `draw2d`

`draw2d` returns when there is no followed object or the MiniMap is hidden. Otherwise:

1. **Map texture position.**
   - `u = (X - minX) / (maxX - minX)` and `v = (-Y - minY) / (maxY - minY)`.
   - The pixel centre is `(int)(u * width)`, `v * height`.
   - The rotation is `acosf(dir.y / |dir|)`, negated unless `dir.x > 0`.
2. **Map singleton.** It writes the rotation, the offset (u, v) and the scale. The destination is
   `(module.x + 18, module.y + 18)` = (13, 16). The source rectangle is the 77x77 texture window
   centred on the player.
3. **`Map::draw`.** It emits these calls:
   - `setTransform(ETS_WORLD, I)`.
   - `setTransform(ETS_TEXTURE_0, buildTextureTransform(rotation, -offset, offset, (scale, scale)))`.
   - `draw2DImage(texture, dest, source, 0, 0xffffffff, true)`.
   - `setTransform(ETS_TEXTURE_0, I)`.
4. **`PaintFrame(5, 0, 0, 0)`.** The MINIMAP_BG frame.
5. **`PaintFrame(22, north)`.** The MINIMAP_NORTH frame.
6. **Tracked objects, in list order.** The category is `LevelObject::s_type[byte +36]`, an int
   table.
   - Category 13 is skipped.
   - Category 15 with +88 == 3 (Item) is drawn only while `WantedLevelManager +8 > 0` and
     `Item::unlocked` (+96 >= +92). It is then a `special` call.
   - The marker is `SetPosition(x, y, 0)` + `AnimObject::Draw` when x > 0 and y > 0.
7. **Player arrow.** It normalises the followed object's `GetFront` (vtable +60). The TargetMarker
   angle is `acosf` of its cosine to the camera direction, negated on the +90-degree side. The
   arrow sits at the frame centre (51, 54). Then `TargetMarker::draw`.

`RetailHudCommand` gains two ops for Map::draw: `setTextureTransform` (`transformed` false means the
identity) and `drawMapImage` (x, y = destination; clip = source rectangle). The world reset reuses
`resetWorldTransform`.

## Original-execution evidence

`port/build/reviews/OG-124/og124_oracle.py` (with `og124_emu.py`, the OG-123 unicorn core) runs the
retail `libsanangeles.so` code. It executes for real:

- MiniMap: the ctor, `update`, `draw2d`, `_calculateXYOffset` and the registry functions.
- The VirtualButton/HudElement ctors, the TrackableObject allocator and list clear.
- `Map::Map`, `setMap` and `draw`, plus `buildTextureTransform`.
- The Irrlicht vector helpers.
- `TargetMarker` ctor, `init` and `draw`, with `setRotationRadians`.
- `AnimObject`, the ASprite getters and `PaintAFrame`.
- `Item::unlocked` and `ScriptManager::displayOnMinimap`.

These are captured endpoints:

- `Application` and the video driver: `setTransform`, `draw2DImage` and `getTexture` are recorded.
- `CameraManager`, `Map::getInstance`, `TargetMarker::getInstance` and
  `WantedLevelManager::getInstance`.
- The LevelObject virtuals `GetPosition`, `GetFront` and `GetSpeed`.
- `ASprite::PaintFrame` (recorded).

libm calls use correctly rounded host functions, and the port does the same (see Limitations).
`og124_gen.py` writes `port/tests/retail_minimap_original.inc`, which holds numeric results only.

| Trace | Cases | What it fixes |
|---|---|---|
| ctor | 2 (city 1024², prison 512²) | flags 4, touch region, inset, scale, thresholds, north frame, TargetMarker frames 6/7, Map bounds and pixels-per-unit |
| registry | 40 steps | add/duplicate/-1 icon/remove/remove-missing/remove-all, icon changed after registration, list order, AnimObject state after `SetAnim` (frame 0, loop 0xffffff, speed 1, step 0.5, position 0) |
| displayOnMinimap | 14 steps | the +4 0x20 bit with and without a MiniMap, re-show, hide, -1 icon |
| update | 3 sessions × 40 steps | scale at 10 speeds (≤30, between, ≥100, negative); blinking only on `flag` markers; no followed object; hidden |
| `_calculateXYOffset` | 2520 | 3 scales × 7 camera directions × 3 clips × (14 targets × special false/true + 8 north vectors); in-range, edge clamp, -1/-1 special, zero length |
| draw2d | 24 (22 drawing, 234 commands, 77 tracked objects) | player positions across both maps, headings, speeds, camera poses, categories 13/15/5/1, wanted 0/1/2, locked/unlocked Items, ICON_CHECKPOINT blips after 5 updates, hidden, no followed object, plus Map and TargetMarker singleton state |

`tests/retail_minimap.cpp` (`retail_minimap`, `retail_minimap_assets`) reproduces every trace exactly:
2726 checks, floats compared bitwise. `RetailHud` integration is checked there too:

- The MiniMap leads the draw list.
- `show` and `hide` drive its HudElement flags.
- `CHudManager::hide` resets it.

`tests/retail_hud.cpp`'s OG-123 composite now drops the MiniMap's old `external` command. That
session never sets the followed object, and the original `draw2d` returns without a call in that
case (the draw2d trace with no followed object).

## RetailHud integration

- **The component.** `RetailHud` owns the MiniMap (CHudManager +136), the TargetMarker singleton
  and the Map singleton. The MiniMap is no longer `external`.
- **Visibility and reset.** `setVisible` and `hide` use the MiniMap's HudElement flags, so walking
  bit 7 and driving bit 7 show it.
- **Update and draw.** `update` runs `MiniMap::update` first, in updatable order. `draw` runs
  `draw2d` in the first drawable slot.
- **Inputs.** `RetailHud::Frame::minimap` (a `RetailMinimapScene`) carries the followed object, the
  camera, the wanted level and the tracked-object source. When it is null, MiniMap +68 is null.

## Vulkan integration (vulkan.cpp, minimap code only)

`CityRender` builds the ported MiniMap from the huds sprite. It checks that frames 5 and 22 are
MINIMAP_BG and MINIMAP_NORTH, then calls `setMap(city, 1024, 1024)` and shows the MiniMap. Each
frame that shows the minimap does the following:

- **Inputs.** The followed position is the player or the occupied vehicle, with the port's km/h
  vehicle speed (unchanged). The camera is this frame's CameraManager pose, the same eye/target that
  OG-138 feeds the visibility pass.
- **Tracked objects.** The existing `CityRender::MinimapTarget` route position and the tagged kill
  targets become tracked objects. Each one has the ICON_CHECKPOINT animation, category 1 and
  `flag` true.
- **Map.** The texture quad's UVs are the `drawMapImage` source corners mapped through the
  `setTextureTransform` matrix. This replaces `retailMinimapSample`.
- **North.** MINIMAP_NORTH is drawn at the `draw2d` position, after MINIMAP_BG and before the
  markers. This frame was not drawn before.
- **Markers.** Marker positions are `calculateXYOffset` with the `draw2d` clip, drawn only at x > 0
  and y > 0. This replaces `retailMinimapMarkerOffset` (the shrink-to-limits clamp).

On the first such frame the smoke run printed this line:

```
Presented the original MiniMap through Vulkan: map source 194,684..271,761, scale 1.5,
rotation -0.0174558, top-left UV 0.169731,0.650015, north at 52,16, 1 tracked.
```

A one-off comparison with the replaced approximation on that frame gave these results. The six map
UVs agreed within 0.0005, and the rotation sign was consistent. The difference comes from the
original's integer source rectangle. The marker moved from (0.99, 0.04) to (-0.5, -0.5) pixels from
the centre.

**Not replaced.** These parts are not exact comparisons:

- **Player arrow.** The arrow keeps its unrotated MINIMAP_PLAYER overlay, and its shadow is not
  drawn. TargetMarker's angle needs the followed object's `GetFront`. The port's yaw conventions
  are not proven to match it, so the scene passes no front. The arrow position (45, 48) is the same
  as the original's.
- **Blip animation step.** It keeps the existing route-start timing. The port has no real
  `displayOnMinimap` registration time.
- **A route target at the followed object.** This is the occupied vehicle on the port's
  `nextVehicle` route. It keeps the centred marker. The original's zero-length return applies only
  to a real registration.

## Switch-on draw (OG-407)

On the switch-on path (ApplicationWorld) CHudManager's draw list goes through the application's `RetailVideoDriver2D`
(retail_video_rect.h), which now executes Map::draw 0x328c49's calls (llvm-objdump --mcpu=arm1136jf-s):

- **Map +0.** The Map singleton's texture is `RetailMapState::texture`, the video-driver identity Map::setMap 0x328b41's
  `driver->getTexture` returned (the session's Player context writes it; it was a word of that context before). The
  `drawMapImage` command carries it (0x328d0c `ldr r1, [r6]`), and ApplicationWorld::paintHud resolves it in the
  application's `RetailVideoDriverTextures`. A NULL texture throws (Map::Map's setMap(1) is not composed).
- **setTransform(ETS_TEXTURE_0).** CCommonGLDriver::setTransform 0x2c7688 stores the matrix for state 3 and marks it
  dirty; applyMatricesChanges 0x2c81d4 loads it under glMatrixMode(GL_TEXTURE) as {M0, M1, 0, 0, M4, M5, 0, 0, 0, 0, 1,
  0, M8, M9, 0, 1} (0x2c84d4..0x2c8506) when its +0x40 identity byte is clear (buildTextureTransform 0x28f1c5 clears it,
  0x28f29c) and the texture is not a render target. The batching flush's identity texture matrices (+0x4d4, set only
  inside flush 0x2c6040..0x2c6096) are not the 2D path's. So a texture coordinate (s, t) samples (M0 s + M4 t + M8,
  M1 s + M5 t + M9): `retailTextureMatrixCoordinates` (retail_sprite_globals.h), which the CPU raster
  `retailDriver2DDrawQuad` applies per fragment and the switch-off quad's vertices use too (one mapping).
  beginScene2D 0x2c9400 resets ETS_TEXTURE_0 (0x2c949e).
- **draw2DImage(texture, pos, source, NULL, 0xffffffff, true).** Map::draw calls vt+0xbc, CCommonGLDriver::draw2DImage
  0x2c470d: set2DTexture(texture, true), set2DUseVertexAlpha(alpha != 0xff), dest (pos, pos + |source size|), the
  colour in all four corners, draw2DRectangle 0x2c77c5, whose texture branch with a NULL clip calls drawQuads directly.
  GL_LINEAR / GL_REPEAT sampling and material 0x1a, as every 2D draw (OG-337).

The retail-session smoke draws it at update 587 (HUD.md; SCENE_MANAGER.md "OG-407"). The switch-off CityRender keeps
its GPU quad: its texture-matrix UVs now come from the shared mapping, and its 127 opening-smoke frame dumps are
byte-identical before and after.

## Opening smoke test

`gangstar-wch.exe <extracted> --save-dir <fresh temp dir> --opening-smoke-test` exits 0 with the
ported MiniMap drawing. The run used a new directory under %TEMP%, not the user's saves.

## Limitations

- **libm.** cos/sin/acosf/cosf/sinf/sqrt are modelled as correctly rounded host functions (the oracle
  does the same). Bionic's results could differ in the last bit for some inputs.
- **Texture matrix meaning.** The Vulkan UV mapping assumes Irrlicht's GL texture-matrix convention:
  `(u, v, 1)` with the translation in M[8]/M[9]. The command stream is proven; the renderer's meaning
  of it is not.
- **No live registrations.** Script `displayOnMinimap` call sites, NPC/vehicle registrations and the
  WaitEscape marker are outside this task. They still reach the MiniMap only through the
  `MinimapTarget` routes in vulkan.cpp (SCRIPT_VM.md).
- **Item tracking.** The category-15 Item path (wanted level and `unlocked`) is proven, but no
  Vulkan caller provides Items.
- **Touch.** MiniMap touch handling (`processTouch`, opening the pause map) is not ported.
