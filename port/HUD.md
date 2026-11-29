# HUD manager (OG-123)

`retail_hud.h/.cpp` ports the original HUD manager as a renderer-independent component. It
produces the original draw calls, in the original order: each `ASprite::PaintFrame(frame, x, y,
flags)` together with the `ASprite::s_global_color` tint, the ASprite clip rectangle and the
`s_global_transform` matrix that apply to it. It also produces the `MenuManager::setText` requests the
widgets issue. The sprite tables come from `retail_sprite` (`readRetailSprite`). There is no second
sprite decoder.

Original sources: CHudManager.cpp, CWalkingHud.cpp, CDrivingHud.cpp, HudElement.cpp, Gauge.cpp,
HealthBar.cpp, ArmorBar.cpp, CarBar.cpp, Ammo.cpp, TargetMarker.cpp, Message.cpp, AnimObject.cpp and
the ASprite table getters, all in `libsanangeles.so`.

## Evidence

All expectations in `tests/retail_hud_original.inc` come from running the original ARM code under
unicorn. `port/build/reviews/OG-123/og123_oracle.py` is the harness. `og123_emu.py` holds the shared
core, which follows the OG-099 harness pattern. `og123_gen.py` writes the `.inc` file. These scripts
are scratch files and are not a runtime dependency.

The harness applies the library's dynamic relocations. Each libc or libgcc import becomes a named
endpoint: the soft-float helpers, `sprintf`, `mem*`, `cos`/`sin`, `fmodf`, `operator new` and
`__aeabi_idiv`. These endpoints use IEEE single/double semantics with round-to-nearest.

The real `huds.bsprite` blob sits behind an `ASprite` object (data at +4, clip at +36..+48), so the
real `GetFrame`, `GetFModule`, `GetModule`, `GetFrameWidth`, `GetFrameBoundingRect`, `GetAFrame`,
`GetAnimDuration` and `PaintAFrame` run. `PaintFrame` is the recording endpoint.

Any other function the code reaches is recorded by name with its arguments and returns 0. This
covers external `draw2d` methods, unported constructors and Application/ScriptManager/MenuManager.

| Oracle | Original code executed | Cases | C++ test |
| --- | --- | --- | --- |
| `hud_element` | HudElement ctor 0x32894d, draw2d 0x3288a1 | 256 (2 ctors x 32 flag words x 4 blink timers) | `hudElement` |
| `ammo` | Ammo ctor 0x326125, draw2d 0x325f95, drawNumber 0x325edd | 12 (no weapon, hidden, types -1/6, 0..99999) | `ammo` |
| `target_marker` | TargetMarker::draw 0x32be75, CMatrix4::setRotationRadians | 6 (angles 0, 0.5, -1.25, pi, pi/2, disabled) | `marker` (transform bits exact) |
| `message` | Message ctor/setMessage(int)/setMessage(char*)/update/draw2d/isDisplayed, AnimObject | 9 scripts, 336 steps | `message` (state, AnimObject frame bits, setText calls, paints) |
| `huds_show` | CWalkingHud/CDrivingHud ctor, show 0x3256dd/0x3230ad, hide | 31 (flag words x vehicle metatypes) | `hudShow` |
| `ctor` | CHudManager ctor 0x324c85 (+ regDrawable 0x323be9, regUpdatable 0x32399d) at widths 1024 and 800 | 39 components | `managerTables` |
| `update` | CHudManager::update 0x324399 with real HudElements and stlport lists | 62 (48 locked menu/radio cases, 14 touch-routing cases) | `hudUpdate` |
| `gauges` | HealthBar/ArmorBar ctor, update, draw2d, Gauge::draw2d | 20 health + 8 armor steps | `gauges` |
| `composite` | the real CHudManager with real VirtualButton/HudElement/Gauge/Ammo/Message objects; CHudManager::show/driving/walking; per frame the HealthBar/ArmorBar/CarBar/message172 updates and every registered drawable's IDrawable::draw2d thunk, in order | 21 frames, 631 draw commands | `composite` |

The test runs the sprite-free cases always (397 checks, `retail_hud`). With `--assets` it also runs
the sprite-driven ones (800 checks in total, `retail_hud_assets`). A one-pixel mutation of the
TargetMarker offset or of the health blink threshold fails the test.

## CHudManager (ctor 0x324c85)

The object layout has the vtable at +0. The fields are `activeHud` +4, `initialHud` (CWalkingHud)
+8, `drivingHud` +12, `sniperHud` +16, `cameraHud` +20, `steeringMode` +24 = 0x800000,
`throttleMode` +28 = 0x30004 and `reviveSprite` +32. The components run from +36 to +188, then
`resetElements` (vector, +192..+200), `defaultReceiver` +204 = 0 and `locked` +208 = false.
`activeHud = initialHud`.

The sprite is `"./huds.bsprite"` when `sWindowWidth > 800` and `"./huds_2.bsprite"` otherwise. Then
`MakeImage(0, 0)` runs and `unknown33 = false` is set.

`retailHudComponents` lists every component with its constructor arguments, in construction order.
`RetailHudSlot` names each byte offset. Some notable entries:

- VirtualButtons with `hand = true`: 44/48/52/56/60/64 (frames 105/104/106/107/175/176), 88..100
  (98/99/174/173), enterShop 72 (111), enterCar 68 (2), attack 76 (3), 120/124 (133/132).
- HudElement 112 (frame 130, SIGHT_SNIPER, hand false).
- MiniMap 136 (5, 6, 7, 22), which initialises TargetMarker with marker 6 and target 7.
- HealthBar 140 (23/24/25), ArmorBar 144 (26/27/28), CarBar 148 (112/113/114).
- Ammo 156 (first frame 38).
- Message 172 (eText 9, animations 12 OBJECTIVE / 14 OBJECTIVE_END) and Message 176 (eText 10, -2/-3).

Each table below is checked against the execution:

- `retailHudResetElements` is the `resetElements` push order (28 entries).
- `retailHudDrawables` is the regDrawableComponents order: resetElements, then health, armor, car
  bar, ammo, cash, wanted, spy gauge, hit warning, message172, message176, reward.
- `retailHudUpdatables` is the regUpdatableComponents order.

`Application::RegisterForDrawingOnHUD` appends to `hudDrawables`. The 2D pass calls every
`draw2d()` in that order (Application.cpp), so this order is the per-frame HUD draw order.

## Visibility (IHud show/hide)

The IHud object is laid out as vtable, `visible` +4, flag word +8 and manager +12. The initial flag
words are 0x3000f1c1 (walking) and 0x19c0e198 (driving).

- `retailWalkingHudShow` is the show-call order: bit 0 stick, 5 enterCar, 26 enterShop, 6 attack,
  7 minimap, 12 health, 29 armor, 27 car bar, 13 ammo, 15 cash, 14 wanted, 8 weapon selector and its
  extra button, 25 spy gauge, 28 hit warning.
- `retailWalkingHudHide` hides all 15 of those components.
- `retailDrivingHudShow` follows the driving bit order. Bit 4 shows the radio button 128 only when
  the occupied vehicle's metatype is 39, 153 or 5. Bit 23 sets `drivingHandler +16`; driving
  `hide()` calls `disableAccelerometer` for bit 23.
- `ArmorBar::show` 0x327231 is empty: `ArmorBar::update` drives the armor bar's visibility instead.

## HudElement::draw2d 0x3288a1

The element draws only when visible (flag 1). It paints its frame at (0, 0) with flags 0:

- Blinking (flag 16) with `blinkTimer & 256` set: tint 0xbf33ffff (a 191, r 51).
- Otherwise, when the element is not used (flag 2 clear) and has the hand flag (4): tint 0x80ffffff
  (alpha 128).
- In every other case: no tint.

The constructor gives `flags = hand ? 4 : 8`. The idle touch buttons therefore draw at half alpha,
as the composite trace shows for the attack button and the driving pedals.

## Gauges

- **Gauge::draw2d 0x327ff9** paints HudElement::draw2d (the background frame). Unless `hideFill`
  is set, it paints the fill frame under clip `(fillLeft, 0, fillRight = -1, -1)`. It then paints
  the overlay frame.
- **`fillWidth`** is the width of the background frame's first module (171 for all three bars).
- **HealthBar::update** handles the blink. While health is 149 or less, it accumulates elapsed ms:
  at 1000 ms or more it clears `hideFill` and resets the timer, and at 500 ms or more it sets
  `hideFill`. Health of 150 or more clears `hideFill` without resetting the timer. It then sets
  `fillLeft = w - w * health / max` with C division.
- **ArmorBar::update** sets `fillLeft = w - w * armor / 200`. The bar is visible only when armor is
  above 0 and the active HUD is not the driving HUD.
- **CarBar::draw2d** draws when the bar is visible and a player exists.
- **CarBar::update 0x327735** uses the vehicle's health / max health. It is reached when PlayerTest
  +240 bit 10 is set and the position interface reports a vehicle.

## Ammo::draw2d 0x325f95

Nothing draws without a weapon or while the element is hidden. Otherwise:

1. `setTransform(ETS_WORLD, identity)`.
2. Ammo types -1 and 6 stop here.
3. The reserve count (WeaponManager::getAmmo) is drawn right to left from x = 470, y = 55, using the
   +64 digit table (LITTLE_*, frame `first + 10 + d`, digit 0 = `first + 20`). Each digit moves
   `x -= -7 + frameWidth`.
4. The separator `first + 10` is drawn at `x + 9 - width`.
5. `x -= 3`, then the clip count is drawn with the +104 table (BIG_*, `first + d - 1`, 0 = `first + 9`)
   at spacing -4.

The port throws for counts outside 0..99999. A negative count indexes the table with '-', and six or
more digits overflow the five-byte buffer the retail code prints into.

## TargetMarker::draw 0x32be75

TargetMarker is the pause-map player arrow, drawn by MenuManager's map rather than by the HUD list.
When enabled, it paints the target frame at `(x + 2 - w/2, y + 2 - h/2)` and the marker frame at
`(x - w/2, y - h/2)`. `w` and `h` are the first module's width and height, shifted right as signed
values.

Both paints apply the same `s_global_transform`. It is `setRotationRadians(0, 0, angle)`, computed in
double and stored as float, with the translation `rotate(-x, -y, 0) + (x, y, 0)` in float. Afterwards
the transform is reset to the identity. The test compares the matrices bit for bit.

## Message (setMessage 0x329189, update 0x328f15, draw2d 0x328ef9)

The fields are `timer`, `animationId`, `textId` (unknown80: -1 none, -2 string), the 32-byte text,
`timedDisplay`, `untimed` and `pendingMessage`. The widget has an AnimObject (frameStep 0.5, speed 1).
`SetAnim` restarts the animation and sets the loop limit when the id changes or is not positive.

**Sequence for message172.** These are the timings for `setMessage(id, 3000, 9)` at one update per
33 ms:

1. `setMessage` starts OBJECTIVE (animation 12, frames 60..65, durations 1,1,1,1,1,2, 7 ticks).
2. Each `update` advances the animation by half a tick. `draw2d` paints the animation frame
   `GetAFrame(12, int(frame))` at (0, 0).
3. On the 13th update, frame 6.5 + 0.5 reaches the end of the animation. That update issues
   `setText(9, id)` and enters the timed hold, which keeps drawing frame 65.
4. The hold subtracts `elapsed` from the timer once per update. When the timer reaches 0 or below,
   OBJECTIVE_END (14: 65, 62, 60) starts.
5. During OBJECTIVE_END, every update issues `setText(9, -1)`. When the animation is over it goes to
   -1. With animation -1, each update issues `setText(9, -1)` and nothing draws.

**Other paths:**

- **A different id during the hold:** closes through OBJECTIVE_END with `pendingMessage`, then
  reopens OBJECTIVE.
- **The same id during the hold:** restarts OBJECTIVE with no close.
- **`setMessage(-1, 0)`:** hides the box at once.
- **Untimed (-1 duration):** holds forever.
- **String messages:** send `setText(slot, text)` and then clear with the null string.
- **`ScriptManager::isInCinematic`:** `clearMessage(true)`.
- **`isDisplayed`:** `(timed && !untimed && timer > 0) || animationId != -1`.

## CHudManager::update 0x324399

- **Radio.** radio +84 bit 0 is cleared when `radioToggle +64` is toggled and set otherwise.
- **Touch routing.** This pass runs when the HUD is not locked (`retailHudRouteTouches`). Each
  resetElement in order does the following:
  - A touch initiated in its region, with the element visible: `blink(false)`, `processTouch` and
    the id goes on the used list.
  - Otherwise, if the element is used: `blink(false)` and `processTouchRelease`.
  - A visible, blinking element adds `(int)elapsed` to its blink timer.
  - `wasInRegionLastFrame` records whether any touch is in the region.

  The used list is sorted. When fewer ids are used than are down, the default receiver gets the first
  id that differs position by position. Otherwise a used default receiver gets
  `processTouchRelease`, after the "m_default->isUsed()" log.
- **Driving menu rule.** It applies while the active HUD is the visible driving HUD. At menu depth
  0, bits 0x1000010 are set. At a non-zero depth, they are cleared unless the current state is
  "BlockingTutorial". A change of bit 24 re-runs driving `hide()` and `show()`.

## RetailHud: the per-frame draw list

`RetailHud` owns the components this port draws: the VirtualButton family and the sniper
HudElement, health, armor, the car bar, ammo and both Messages. Its flag-word HUD objects drive
their visibility. `draw()` walks `retailHudDrawables`. Every component whose own `draw2d` is not
ported becomes an `external` command in its slot: RetroEffect, Background, AnalogStick,
Wheel, SlideControl, AnimatedButton, ToggleButton, Radio, Cash, SpyGauge, HitWarning and Reward. The original calls those components every frame and they test their own visibility. The
composite oracle covers a walking -> message -> driving (vehicle 300/1000, radio-button metatype 39)
-> walking session, and the port reproduces all 631 commands.

OG-124 ports the MiniMap (MINIMAP.md). `RetailHud` owns it together with the TargetMarker and Map
singletons. It runs first in both the update and the draw order, and its HudElement flags follow
the walking/driving bit 7. `Frame::minimap` supplies the followed object, the camera and the tracked
objects. Map::draw adds two command ops: `setTextureTransform` and `drawMapImage`. The composite
session never sets a followed object, so the original MiniMap draws nothing there. The composite
test therefore drops the MiniMap's old `external` entry.

OG-121 ports the WantedMeter (`RetailHudWantedMeter`, WANTED.md). It is the CHudManager +164
component `WantedMeter(sprite, 1)`: a HudElement with hand set, five star AnimObjects on animations
1..5 and the touch region of their first and last frames. It updates after the CarBar and draws in
its drawable slot after Cash. `Frame::wantedLevel` and `Frame::wantedCopCount` supply the
WantedLevelManager +8 and +72 it reads. While no cop pursues, update selects animations 6..10 (the
blinking stars). draw2d paints `stars[0..level)`. The original ctor/update/draw2d ran under unicorn
over the real huds.bsprite, giving 8 cases, 464 frames and 956 PaintFrame commands
(`tests/retail_wanted.cpp`). The composite session keeps the wanted level at 0, so the original meter
draws nothing there. The composite test therefore drops the WantedMeter's old `external` entry as
well. OG-162 binds the meter in production (below).

## Vulkan integration (vulkan.cpp, HUD code only)

- `CityRender` loads the huds sprite through `readRetailSprite` and uploads the six OBJECTIVE frames
  (60..65). OBJECTIVE_END reuses those frames, and the load checks it.
- Each change to `scriptMissionText.hudRequests` turns `RetailMissionTextState::hud` into
  `RetailHudMessage::setMessage(textId, durationMs, slot)`.
- The frame loop runs `Message::update` once per retail HUD update of `1000 / retailFrameRate` ms.
- `presentCity` draws `Message::draw2d`'s commands after Cash and before Reward, as the original
  registration order does. Each command must be an untinted, unclipped full frame at (0, 0), drawn
  as the matching full-screen raster.
- The opening smoke test opens, holds and closes the box through Vulkan. It also checks the slot-9
  `setText(0x3021)` and its clear.
- **Slot-9 text (OG-150).** The menu runtime stays alive in game (`CityRender::menu`, every widget
  hidden; MENUS.md). Before each frame, `syncCityMenuTexts` gives a changed slot-9 request (the
  `RetailHudText` that Message::update or Mission's host stored in `menuTexts`) to
  `RetailMenuManager::setText`. That runs the original chain: StringManager, the
  `Texts.txtMissionObjective` field's visibility, `RenderFX::SetText`, `set_text_value(text, html =
  true)` and the original edit_text layout (GAMESWF.md). The Texts clip is then rasterised once into
  a 480 x 320 layer, which `presentCity` draws after Message and Reward. The smoke test checks that
  0x3021 (33 glyphs) and the opening completion text lay out in slot 9 and that the clear hides the
  field. The pre-rasterised completion captions (`missionCompleteObjectives`) are deleted.
- **Slots 2 and 11 and the route objectives (OG-146).** `syncCityMenuTexts` runs at the top of
  `presentCity` and gives three slots to `RetailMenuManager::setText`:
  - Slot 2 (`txtCutsceneDialog`): the active cutscene line's StringManager text, as the Dialog
    command's `setTextId(2, id)` does. MenuManager's slot-2 rule moves the field above the dialog
    bottom. The speaker portrait is still drawn by the port.
  - Slot 11 (`txtMissionTitle`): message172's title request (`hudMessage(field28, -1, 11)`),
    published and cleared by Message::update like slot 9.
  - Slot 9: the menuTexts request while it shows a text. Otherwise it is the route objective
    caption the port's route state selects (`selectCityCaptions`, the old caption chain in its
    old order). This merge is the port's own: the original shows an objective only through
    message172.

  - The dialogArrow widget: while a cutscene line is active, the same sync calls
    `MenuRuntime::setDialogArrow(true)`, and `setDialogArrow(false)` once no line is active. The
    Dialog command 0x33ad44 calls MenuManager::showDialogArrow 0x2e41cd for every new line, whatever
    its duration, and hideDialogArrow 0x2e41a9 when it clears slot 2. In the retail ARM code both
    are `RenderFX::SetVisible(MenuManager +0xbc, "dialogArrow", 1 / 0)` (string at 0x418d38).

  The Texts clip is rasterised again when any of the three requests or the arrow changes. The caption
  textures these replace are deleted: every dialogue-line raster, the mission title label, the
  45 objective rasters, `missionTitleLabelVertex` and `dialogueCaptionVertex`. The smoke test
  checks the slot-11 title (20 glyphs) and the first dialogue line in slot 2 (116 glyphs) with
  the dialogArrow visible. After
  message172's clear it checks that slot 9 holds no message text: in that fixture slot 9 shows
  the active route objective.

- **WantedMeter (OG-162).** `CityRender::wantedMeter` is the +164 `WantedMeter(huds, 1)`, built
  with the huds sprite and shown with the walking HUD. `CityRender::hudVisible` (CHudManager
  show/hide) shows and hides it. `WantedMeter::update` runs in the same retail HUD update loop as
  Message, before it (regUpdatableComponents order), with WantedLevelManager +72. `presentCity`
  draws `WantedMeter::draw2d(level)` where the stars were drawn before. Each command must be an
  unflipped PaintFrame at (0, 0) of a STAR_01..05 frame (29..33), which is drawn as that star's
  existing texture and placement, or of EMPTY (59), the blink frame. The load checks that EMPTY's
  one 1x1 module paints no visible pixel, so EMPTY is drawn as nothing. `RetailWantedBlink` is
  deleted; WANTED.md has the binding.

Not replaced: the status gauges, the cash and the tutorial captions. Each of those is an
approximation whose comparison is not exact:

- The gauges skip the fill at 0 instead of painting it fully clipped.
- The tutorials, the failure title and prompt, the skip button and the shop and repair panels are
  still raster captions (`rasterCaption`). The original BlockingTutorial, GSFailure and shop
  widgets are not ported. Their texts are StringManager output (TEXT.md).

## Limitations

- **Only slots 2, 9 and 11 reach MenuManager.** The failure slots 4-6 and the skip button slot 3
  are still raster captions. The arrow's in-game timeline is not advanced (the menu runtime is
  not updated in game), and the MenuManager +0x84/+0x88 values that the Dialog command sets when
  the text reaches the dialog bottom have no consumer here.
- **Route objectives without the Message box.** A route objective in slot 9 is drawn without the
  OBJECTIVE frame, because message172 is not open for it.
- **Device font.** Glyph images, advances and the line height come from the port's device font
  (menu_font.cpp), not the retail bitmap glyph provider, so the text pixels are not the original's.
  Since OG-146 the face is the retail one. newmenu.swf names "Arial" (font 20) for every Texts
  field and page label, and GROBOLDpro (font 187) for one button field. Retail ships no Arial:
  TextStyles.gmap names `./font01.ttf` for all 14 styles. font01.ttf is GROBOLDpro, with the same
  EM, ascent and descent as font02.ttf and advances within 1/1000 EM. Its cmap covers every
  character of every non-Japanese `.glyph` set (dialog, objective, missiontitle, button, title
  and the rest). The provider therefore draws "Arial" with GROBOLDpro (font02.ttf, the superset it
  already loads), and Unifont for missing characters. Layout is unchanged: it is the ported
  append_text/align_line, which uses GROBOLDpro advances and line height and font 20's DefineFont3
  kerning, the original's source of kerning. Font 20 has 909 Arial kerning pairs, for example
  "A " and " A" at -1140/20480 EM. Those pairs sit tighter with GROBOLDpro glyphs.
- **No `isInCinematic` source.** vulkan.cpp has no live ScriptManager, so the integration passes
  `inCinematic = false`.
- **Collapsed requests.** Several requests between two rendered frames reduce to the last one.
- **message176's -2/-3 animations are not ported.** `IsAnimOver` would read `GetAnimDuration(-2)`
  outside the animation table, so the port throws for negative animation ids. message176 is safe
  while nothing calls `setMessage` on it.
- **External component `draw2d` methods are unported.** Cash and the other `external` components
  above are this kind. `retail_sprite` keeps its current approximate users. The MiniMap is ported
  (OG-124, MINIMAP.md). VirtualButton press states (`processTouch` overrides) are not ported.
  OG-149 read the Cash and Revive code in the disassembly:
  - `Cash::update(double)` 0x327bbd (0x16 bytes) does no count-down. If `PlayerTest::GetPlayer()`
    returns a player, it copies the player's cash (PlayerTest +0x1a4) into Cash +0x38, the value
    `GetCash` returns and `draw2d` draws. Production's HUD money display reads
    `CityPlayback::playerCash` each frame, which gives the same value.
  - The Revive constructor 0x338e79 creates its own `Cash(huds, 0x4b, 0x4a, 0x55, 0x55, 0x49)` at
    Revive +0x18. It never registers that Cash as an updatable component, and `Revive::update`
    never calls `Cash::update`. The Revive's `GetCash` therefore keeps the constructor's
    `SetCash(penalty)` value, which is what `CityReviveHost::cash()` returns. This is the
    original's behavior, not an approximation.
  - `Revive::draw2d` 0x338b8d (0x20 bytes) does the following in state 3 only:
    `cashLost->Draw()`, then `cashRemaining->Draw()`, then the Cash's `draw2d` (vt+0x3c). It is
    not ported, because `Cash::draw2d` 0x327be9 (0x144 bytes) and `Cash::drawCash` 0x327a71
    (0x14c bytes) are not ported. Those two make video-driver material calls, PaintFrame calls and
    frame-width calls. Production draws no Revive.
- **Clip rectangle in the renderer.** The clip rectangle is the one `PaintModule` applies. The
  renderer's meaning of it (module-local in the existing gauge code) is not part of this proof.
- **Fixed update rate.** The update cadence of `1000 / retailFrameRate` ms is the port's existing
  convention for AnimObject. It is not a measured Application update rate.
