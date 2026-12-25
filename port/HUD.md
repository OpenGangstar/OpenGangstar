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
| `ammo` | Ammo ctor 0x326125, draw2d 0x325f95, drawNumber 0x325edd | 12 (no weapon, hidden, types -1/6, 0..99999); OG-685 adds a native case for clip -1 (0x325f38 / 0x325f52) | `ammo` |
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

## OG-337: the s_global_transform every other paint inherits

Before OG-337 this file and the command defaults assumed that a paint which sets no transform of its own
draws under the identity. That is wrong after `Application::Init`. `ASprite::s_global_transform` (.bss
0x4bb734, GOT +0x2334) starts as the static initialiser's identity. Init 0x2d55c2..0x2d55f6 then stores the
translation (-0.375, -0.375, 0) into it (M12 = M13 = -0.375, literal 0x2d57dc) and clears
definitelyIdentityMatrix (+0x40). `PaintModule` 0x349e15 hands the matrix to the driver for every module.
Only two functions write it afterwards, and both end by storing the identity with +0x40 = 1:

- `TargetMarker::draw` 0x32be75, only when enabled (+0x18), at 0x32c16e..0x32c18e.
- `Wheel::draw2d` 0x32ccf5, on its flags-2 path, at 0x32ce92..0x32ceb6.

So every HUD, menu, logo and loading-screen paint before the first enabled TargetMarker or used Wheel runs
under Init's translation. Every paint after one runs under the identity.

`RetailSpriteGlobals` (retail_sprite_globals.h, owned by `RetailApplication::spriteGlobals()`) holds this
state. `restoreIdentity()` is the identity store. `RetailHud::draw(frame)` still records only what each
widget sets itself. `RetailHud::draw(frame, spriteGlobals)` resolves the rest against the application's
statics:

- Every paintFrame that sets no transform of its own gets `spriteGlobals.transform` when that is not the
  identity.
- The owned paints are the last two MiniMap paints when the TargetMarker is enabled, and the one Wheel paint
  when the bound Wheel has flags 1 and 2. After them, the identity is written back into `spriteGlobals`.
- The overload throws when `s_global_color` is set (no widget leaves it set, so that case is not modelled).
  It also throws when a non-owned paint already carries a transform, and when the Wheel slot is visible but
  unbound (the store at 0x32ceb6 would then be unknown).

`TargetMarker::draw` and `Wheel::draw2d` compare their rotation against `RetailSpriteGlobals::identity`.

The 2D driver path that consumes the matrix (draw2DImage 0x2c5a91, draw2DRectangle 0x2c77c5, the
beginScene2D ortho 0x2c4641, GL_LINEAR sampling) is described in STATE_MACHINE.md (OG-337) and
retail_sprite_globals.h. The Vulkan HUD (`presentCity`, `city_*` textures and `city.sampler`) does not take
its placement from these commands, so it does not apply the translation. That boundary is listed under
Limitations.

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
Wheel, SlideControl, the radio-button AnimatedButton, ToggleButton, Radio, Cash, SpyGauge and Reward. The original calls those components every frame and they test their own visibility. The
composite oracle covers a walking -> message -> driving (vehicle 300/1000, radio-button metatype 39)
-> walking session, and the port reproduced all 631 commands. OG-328: `RetailHud::bindControls(RetailHudControls*)`
binds +0x24 AnalogStick, +0x28 Wheel and +0x50 / +0x54 SlideControl, which retail_controls owns. The binding
must happen before any IHud show; a later bind throws. Once bound, the IHud show / hide, `component()` and
`componentVisible` reach those HudElements, and `draw()` paints each slot with its own draw2d (CONTROLS.md).
Unbound, the four slots stay `external`. Today no production session binds them. Since OG-189 the weapon-selector
AnimatedButtons and the HitWarning are ported (below), and the regenerated composite has 610 commands.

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

## World-host HUD part (OG-189, cluster K11)

`world_host_hud.h/.cpp` is the CHudManager part of the production world hosts (HOST_INVENTORY.md
K11). `RetailWorldHud` binds the native `RetailHud` to three outside owners:

- the `bIsInCutscene` byte (0x4b67b0) that `CHudManager::show` 0x3235b0 clears;
- the Player read of `CDrivingHud::show` flag bit 4 (`RetailWorldHudPlayer`;
  `RetailWorldHudSessionPlayer` reads the session's `GS3DStuff::playerTest`);
- the control objects of the IHud transitions (`RetailWorldHudControls`;
  `RetailWorldHudControlBinding` over retail_controls' `RetailAnalogStick` and
  `RetailDrivingControlHandler`).

It also borrows the WeaponManager (Application +0x50) for `switchWeapon` and `Ammo::draw2d`. It is
the only `RetailWeaponHud` implementation. The facade owners of the other interfaces forward their
K11 methods to it.

### Ported CHudManager callees

| Original | Port |
| --- | --- |
| `CHudManager::isVisible` 0x3235d4 | `RetailHud::isVisible` |
| `CHudManager::isNearShop` 0x323a44, `nearShop` 0x323a74, `notNearShop` 0x323a5c, `nearCar` 0x323aa4, `notNearCar` 0x323a8c; `CWalkingHud::isNearShop` 0x325920, `nearShop` 0x3258fc, `notNearShop` 0x325934, `nearCar` 0x3258c0, `notNearCar` 0x3258e4 | `RetailHud::isNearShop` etc. They act only while the walking IHud is active (IHud vt+0xc). The enter buttons show only while the walking IHud is visible. Flag bits 26 and 5 are set either way. |
| `CHudManager::toggleWeaponSelector` 0x3236e8; `CWalkingHud` 0x3259ac, `CDrivingHud` 0x322ffc | `RetailHud::toggleWeaponSelector`. Both IHud flag words change (bits 8 and 13). +184, +188 and +156 are shown or hidden whatever the IHud's visibility. |
| `CHudManager::isWeaponVisible` 0x323634 | `RetailHud::isWeaponVisible` |
| `CHudManager::showCash` 0x3237e0; `CWalkingHud` 0x32598c, `CDrivingHud` 0x322fdc | `RetailHud::showCash`. It changes only the active IHud's bit 15. Cash +160 follows at the next show. |
| `CHudManager::retroEffect` 0x3235fc | `RetailHud::retroEffect`. RetroEffect +132 vt+0x10 / vt+0xc are `HudElement::show` / `hide` (vtable 0x4ac5b0). |
| `CHudManager::toggleRadioCB` 0x3237bc | `RetailHud::toggleRadio`: radioButton `setAnim(43 / 42)` |
| `CHudManager::switchWeapon()` 0x3238ac, `switchWeapon(int)` 0x323d18 | `RetailWorldHud::switchWeapon` over `retailHudSwitchWeapon` (OG-153) and the two `RetailWeaponHud` calls below |
| `AnimatedButton::AnimatedButton` 0x3270f8, `setAnim` 0x327024, `setWeaponAnim` 0x326fa0, `grayOut` 0x326e40, `draw2d` 0x327058 | `RetailHudAnimatedButton` (+184, +188, +128) |
| `Ammo::setWeapon` 0x325ed4 (`str r1, [r0, #0x38]`) | `RetailHudAmmo::setWeapon` / `weapon`; `RetailWorldHud::ammoWeapon` makes `Ammo::draw2d`'s reads |
| `HitWarning::HitWarning` 0x3285e4, `update` 0x3284e8, `draw2d` 0x328640; Character::shoot's `timers[index] = 255` | `RetailHudHitWarning` (+168), `RetailWorldHud::hitWarning` |
| `RetroEffect::RetroEffect` 0x32aa98 (the `HudElement(NULL, 0, true)` part) | `RetailHud::retroEffectElement` |
| `CHudManager::show` 0x3235b0, `hide` 0x323d68, `walking` 0x323b00, `driving` 0x323b34 with `CDrivingHud::show` / `hide`'s bit 23 and `AnalogStick::switchMode` 0x326341 | `RetailWorldHud::show` / `hide` / `walking` / `driving` |

Details of the ported components:

- **AnimatedButton.** The constructor stores `VirtualButton(sprite, animation, type, hand true)` (flags 4) and an AnimObject on `animation`. The touch region comes from the first part of `GetFrameFromAFrame(animation, 0)`.
  - `setWeaponAnim` maps weapon types 0..9 to animations 15, 16, 23, 18, 21, 17, 22, 19, 20, 24. Other types leave the animation unchanged (jump table at 0x422a28).
  - `draw2d` draws nothing while the button is hidden. Flag 32 (`grayOut`) tints 0xa0ffffff. A blinking button with `blinkTimer & 256` tints 0xff33ffff, not HudElement's 0xbf33ffff. Unlike HudElement there is no half-alpha idle tint.
  - weaponSelector +184 and weaponSelectorExtra +188 are not `regUpdatableComponents`, so their AnimObject never advances.
- **HitWarning.** `update` subtracts `(int)(elapsed * (double)0.51f)` from each positive timer.
  - `draw2d` has no visibility test. Each positive timer paints `116 + i` with alpha = the timer's low byte (`strb`), so a timer of 300 paints at alpha 44.
  - Timers go negative and stay there until the next hit.
  - `RetailHud::update` runs it after the WantedMeter (regUpdatableComponents order).
- **The driving show's Player read.** `CDrivingHud::show` calls `PlayerTest::GetPlayer()` and `getVehicle` (vt+0x1c) only for flag bit 4. A NULL Player faults, so `RetailWorldHudSessionPlayer` throws `RetailPlayerNullDereference`.
  - `RetailWorldHud` makes the read only when the driving show runs: `show()` with the driving IHud active, or `driving()` from a visible HUD. `CWalkingHud::show` reads nothing outside the HUD.
- **Bit 23.** `CDrivingHud::show` stores `drivingHandler +16 = true`. `CDrivingHud::hide` calls `CDrivingControlHandler::disableAccelerometer`. `hide()`, `walking()` and `driving()` hide the driving IHud whatever its visibility, so the call happens even when it is not visible.

### Evidence

`port/build/reviews/OG-189/og189_oracle.py` reuses the OG-123 harness (`og123/og123_emu.py`,
`og123/og123_oracle.py`). `og189_gen.py` writes `tests/world_host_hud_original.inc`:

| Oracle | Original code executed | Cases |
| --- | --- | --- |
| `animated` | AnimatedButton ctor (+ VirtualButton ctor, AnimObject), setWeaponAnim, setAnim, grayOut, draw2d over the real huds.bsprite | 3 buttons, 51 steps, 714 draw2d calls (7 flag words x 2 blink timers) |
| `hit` | HitWarning ctor, update, draw2d | 32 steps (hits, 0.5..1000 ms updates, raw timers 300 / -5 / 256 / 511, hidden) |
| `retro` | RetroEffect ctor (material calls recorded) | flags 4, frame 0, empty region, `./effect.tga` |
| `session` | the real CHudManager (ctor 0x324c85) with real CWalkingHud / CDrivingHud / VirtualButton / HudElement / Gauge / Ammo / Message / AnimatedButton / HitWarning / RetroEffect objects, driven through every entry point above | 86 steps, 22 frames, 538 draw commands |

The session test compares, after every step:

- the return value, the active IHud, both IHud flag words and visibility, and every component's visibility;
- the element flags of +128 / +132 / +156 / +168 / +184 / +188 and the three AnimatedButton AnimObjects;
- Ammo +0x38, the hit timers, `bIsInCutscene` and the control calls;
- for frames, the full draw list.

The MiniMap and WantedMeter stay endpoint objects there, as in the composite. With no followed object and level 0, their ported draw2d paints nothing.

`og123_oracle.py composite` now runs with real AnimatedButton, HitWarning and RetroEffect objects (`og189_oracle.py composite`), and `og123_gen.py` regenerated `tests/retail_hud_original.inc`. Only the composite rows change. Those 21 frames now have 610 commands: +184 / +188 paint their AnimObject frames, and +168 paints nothing at timer 0. The radio button's draw2d stays a recorded endpoint (below).

A mutation of the HitWarning factor (0.51f to 0.52f) fails `retail_world_host_hud_assets` at the
first update.

### Limitations

- **radioButton +128 draw.** It keeps its AnimatedButton state (`toggleRadio`), but its draw stays `external`. It is a `regUpdatableComponents` entry, and `AnimatedButton::update` 0x327034 is unported: it is `VirtualButton::update` 0x32c474 (touch screen vt+0x38 / +0x3c, processTouch / processTouchRelease) followed by `AnimObject::UpdateFrame`.
- **RetroEffect draw2d 0x32abe8.** This is MenuManager widget visibility, video driver material draws and `lrand48`. It stays `external` in `RetailHud`, which holds the HudElement part; `RetailRetroEffect` has the rest (OG-695, below).
- **The sniper and camera IHud objects.** `RetailHud::sniping` models `CHudManager::sniping` 0x323abd (OG-277). OG-504: CityRender switches to the sniper IHud and draws its sight (+0x70) and buttons (+0x78, +0x7c) on the device screen; see VEHICLE.md "OG-504". The camera IHud (weapon 9) is not drawn: CityRender never makes the camera current.
- **AnalogStick / SlideControl `reset`** (CHudManager::hide over resetElements) stay with their owners. They are not RetailHud components. (OG-141 ports `Radio::show` into RetailHud.)
- **The WeaponManager.** `switchWeapon` and `ammoWeapon` throw until `bindWeaponManager`. The session builds the WeaponManager at step 9; the original builds it in Application::Init. The test drives `switchWeapon` through its two `RetailWeaponHud` calls. `retailHudSwitchWeapon`'s WeaponManager part is OG-153's (`tests/retail_weapon_manager.cpp`).

### vulkan.cpp duplicate (for OG-151; vulkan.cpp is not edited here)

`CityRender` owns standalone copies of `RetailHud` members, and production draws them itself:

| CityRender | Owner after OG-151 |
| --- | --- |
| `wantedMeter` (`std::optional<RetailHudWantedMeter>`; OG-502: shown and hidden with `hud`'s component bit 14 at each CHudManager call) | `RetailHud::wanted`. The walking / driving bit 14 shows it through `RetailWorldHud::show` / `hide`. `CityWantedHost::meter()` returns `hud().wanted`. |
| `hudMessage` (`RetailHudMessage{9, 12, 14}`), `feedCityHudMessage`, the message part of `updateCityHud` | `RetailHud::message172`. The setMessage / clearMessage feed stays; `RetailHud::update` runs Message::update in regUpdatableComponents order. |
| `retailMinimap`, `retailMap`, `retailTargetMarker` | `RetailHud::minimap()`, `map()`, `targetMarker()` (`RetailWorldSessionOwners::minimap` is `&hud.minimap()`) |
| (OG-502: `hudVisible` is deleted; `CityMissionHost::hudVisible` / `hideHud` / `showHud` call `CityRender::hud`'s `isVisible` / `hide` / `show`) | `RetailWorldHud::isVisible` / `hide` / `show` |
| `scriptInCutscene` (cleared by `showHud`) | the `bIsInCutscene` reference `RetailWorldHud` borrows |
| `hudSprite` | the sprite `RetailHud` is built over (`readRetailSprite("huds.bsprite")`, width > 800) |

`updateCityHud` then becomes one `RetailHud::update` per retail HUD step with a `Frame` from the
session's Player, WantedLevelManager and `RetailWorldHud::ammoWeapon`. `presentCity`'s per-component
draws become one `RetailHud::draw`. The external slots stay the renderer's: cash, spy gauge,
reward, RetroEffect, the radio button and the other unported components. The save state
(`CityRender` snapshot of `hudMessage` / the CHudManager visibility) moves with them. Until OG-151 does this,
production draws the CityRender copies and nothing constructs `RetailWorldHud`.

## OG-141: the HUD touch components

`RetailHud` now owns its touch components whole (retail_hud.h):

- **VirtualButton.** `RetailHudVirtualButton` ports the ctor 0x32c4d1, `update` 0x32c475, `processTouch` 0x32c729 and
  `processTouchRelease` 0x32c68d. Every VirtualButton table entry is one.
- **button120 / button124.** `RetailHud::update` runs their `VirtualButton::update` in regUpdatableComponents
  order (after HitWarning, before Background).
- **ToggleButton +0x68.** `processTouch` 0x32c249 sets flag 2 only. `processTouchRelease` 0x32c369 flips
  `toggled` and then runs VirtualButton's release.
- **Radio +0x6c.** This is SwipeButton 0x32bcfd plus an AnimObject. `show` 0x32a661 is the IHud show of slot 108.
  `draw2d` 0x32a7e1 is native, so the slot is no longer `external`. `processTouch` 0x32a88d handles the swipe,
  then `lastRadioStation` / `nextRadioStation`, then `SetAnim`.

What these call outside the object goes through `RetailHudInput`:

- the TouchScreenBase vt+0x38 / +0x3c / +0x50 and `clearTouchPoint`
- `EventManager::raise` of EvVirtualButton
- SoundManager +0x34 / +0x38 and last / next station

`RetailHud::bindInput` binds it. A call that reaches an unbound input throws and names the original call.
Production uses `RetailWorldHudInput` (world_host_hud.h). It runs over the original TouchScreenBase, the session
host's EventManager (resolved per raise) and RetailAudio. The world session binds it to the application
RetailHud for its lifetime.

Evidence comes from `port/build/reviews/OG-141/og141_oracle.py`, which runs the original Radio, SwipeButton,
ToggleButton and VirtualButton code under unicorn. `og141_gen.py` turns the traces into
`tests/world_host_hud_og141_original.inc`, which the `retail_world_host_hud_assets` test checks.

OG-309: retail_controls.h no longer ports VirtualButton / ToggleButton separately. `RetailControlHudInput` is the
RetailHudInput over a TouchScreenBase and a RetailEventManager (its SoundManager reads throw), and
`RetailVirtualButton` (the ScriptManager +0x48 skip button) is a `RetailHudVirtualButton` that owns one.

## OG-141b: Cash, Reward, radioButton and the manager update

- **Cash +0xa0.** `RetailHudCash` (retail_hud.h, moved from world_host_mission_flow.h) ports the ctor 0x327db0,
  `update` 0x327bbc, `draw2d` 0x327be8 and `drawCash` 0x327a70. `update` copies PlayerTest +0x1a4
  (`RetailHud::Frame::playerCash`) while a Player exists. `draw2d` needs a Player and flag 1. It resets the world
  transform, then paints the +0x74 symbol twice around `drawCash` (before it when left aligned, after it when right
  aligned). `drawCash` formats through `StringManager::formatAmount(amount, false, true)` (`RetailHudInput::
  formatAmount`), maps digits / '$' / ',' / '.' / ' ' to frames and gaps, and throws past its 33-entry stack table.
  The +0xa0 slot is no longer `external`.
- **Reward +0xb4.** `retailHudRewardDraw2d` ports `Reward::draw2d` 0x32adb1 (nothing in a cinematic or while
  +0x50 is clear; else AnimObject::Draw, then the Cash's draw2d). `RetailHud::bindReward(RetailHudRewardSource*)`
  binds the session's `RetailWorldRewardHost`, so `RetailHud::update` runs `Reward::update` 0x32addd and
  `RetailHud::draw` paints the slot. Unbound, the slot stays `external`.
- **radioButton +0x80.** `RetailHudAnimatedButton` now derives from `RetailHudVirtualButton`.
  `AnimatedButton::update` 0x327034 is `VirtualButton::update`, then `AnimObject::UpdateFrame` (always).
  `RetailHud::update` runs it after Background; its draw2d is native.
- **CHudManager::update 0x324399.** `RetailHud::updateManager` runs the radio flags and, unless `lock()`ed
  (+0xd0, 0x3235e4 / 0x3235ec / 0x3235f4), the resetElements routing pass over the bound input
  (`RetailHudInput::touchIds` is TouchScreenBase vt+0x54) with the default receiver
  (`setDefaultReceiver`, +0xcc; CameraManager::CameraManager 0x332512 stores itself there). `init()` is
  CHudManager::init 0x3235a4. The control slots (AnalogStick, Wheel, SlideControls) come from
  `RetailWorldHudControls::controlElement`; a slot no binding supplies throws. `RetailWorldHud::update` adds the
  driving menu rule over `RetailWorldHudMenu` (`bindMenu`; production `RetailWorldHudMenuBinding` over the
  application MenuManager).

Evidence: `port/build/reviews/OG-141b/og141b_oracle.py` (Cash, Reward and AnimatedButton under unicorn) and
`og141b_gen.py`, which writes `tests/world_host_hud_og141b_original.inc`. The OG-189 / OG-123 oracle copies in
`OG-141b/regen/` now run Cash and VirtualButton::update for real (formatAmount scripted as "$%d", no touches) and
regenerated `world_host_hud_original.inc` and `retail_hud_original.inc`.

Not yet ported at OG-407 (RetroEffect `draw2d` 0x32abe8 came with OG-695): RetroEffect `draw2d` 0x32abe8 and the AnalogStick 0x326494 / Wheel 0x32ccf4 / SlideControl
0x32b42c `draw2d` (retail_controls owners). OG-407: the world session binds the application's StringManager
(Application +0x44, `RetailApplication::strings`, passed as `RetailWorldSessionOwners::strings`) to
`RetailWorldHudInput` (`bindStrings`) and to its K40 side missions, so the switch-on Cash draw formats through it; a
session without an application (tests) still throws naming `StringManager::formatAmount 0x34b3c5`. Nothing calls
`setDefaultReceiver` with the camera receiver.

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
  with the huds sprite and shown with the walking HUD. OG-502: `CityRender::hud`'s CHudManager
  show / hide / walking / driving show and hide it (`syncCityHudCopies`, component bit 14). `WantedMeter::update` runs in the same retail HUD update loop as
  Message, before it (regUpdatableComponents order), with WantedLevelManager +72. `presentCity`
  draws `WantedMeter::draw2d(level)` where the stars were drawn before. Each command must be an
  unflipped PaintFrame at (0, 0) of a STAR_01..05 frame (29..33), which is drawn as that star's
  existing texture and placement, or of EMPTY (59), the blink frame. The load checks that EMPTY's
  one 1x1 module paints no visible pixel, so EMPTY is drawn as nothing. `RetailWantedBlink` is
  deleted; WANTED.md has the binding.

Not replaced: the status gauges, the cash and the tutorial captions. Each of those is an
approximation whose comparison is not exact:

- The gauges skip the fill at 0 instead of painting it fully clipped.
- The tutorials, the failure title and prompt and the skip button are still raster captions
  (`rasterCaption`). The original BlockingTutorial and GSFailure widgets are not ported. Their texts are StringManager output (TEXT.md).

OG-288 (switch on, `--retail-session`): `ApplicationWorld` runs the CHudManager components (`RetailHud::update` over
`hudFrame`, the session's Player / Vehicle / WantedLevelManager / MiniMap followed object / CameraManager), then
EventManager, then CHudManager::update 0x324399 (`RetailWorldHud::update`) in Application::_Update's IUpdatable order,
and draws `RetailHud::draw(frame, spriteGlobals)` in Application::_Draw's HUD drawables layer through
`retailSpritePaintFrameImages` / `retailDriverDraw2DImage` over `./huds.bmp`. `RetailHud::bindControls` is bound to
the four controls (`RetailControlHudDrawables`), so the only `external` slot left is RetroEffect (+132), whose hidden
path (MenuManager widget 29 Hide(true)) runs and whose visible path threw until OG-695. Tinted, Map and rectangle draws
came with OG-361 and OG-407, clipped ones (the bars' fill) with OG-666.
CityRender's HUD above is unchanged (the switch-off path); STATE_MACHINE.md "OG-288" has the
layer order.

- **CityRender HitWarning (OG-431, the switch-off path).** `CityPlayback::hitWarnings` queues Character::shoot's sides. Each frame,
  `updateCityHud` runs `RetailHudHitWarning::hit` for each queued side, then `update(delta)`, on
  `CityRender::hud`. Frames 116..119 are prepared as full-screen 480 x 320 layers, like the SpyGauge's.
  The gameplay HUD block draws `cityHitWarningLayers` (draw2d's commands) after the SpyGauge, with
  the s_global_color alpha (the timer's low byte / 255) as the overlay's diffuse alpha.

- **CityRender weapon button and Ammo (OG-497, the switch-off path).** `CityRender::hud`'s +0xbc weaponSelectorExtra
  (AnimatedButton(0, 6), the button), +0xb8 weaponSelector (AnimatedButton(15, -1), the weapon icon that
  `setWeaponAnim` sets: types 0..9 select animations 15, 16, 23, 18, 21, 17, 22, 19, 20, 24) and +0x9c Ammo(38) are
  drawn on foot while CHudManager::toggleWeaponSelector 0x3236e9 shows them (a weapon other than Fists unlocked),
  inside the gameplay HUD block (`cityWeaponButtonShown`). The load prepares every AFrame of animations 0 and
  15..24, with its AFrame flip flags, and Ammo's frames 38..58 as full-screen device-screen layers
  (`CityRender::weaponHudFrames`). huds.bsprite authors these elements for its 568-wide canvas (WEAPON_BG (459,
  0)..(558, 99), Ammo at x 440..460), shown 1:1 on the device screen (OG-508 "Device screen" below). The block draws the two AnimatedButton::draw2d 0x327058 command lists before the
  life bar (resetElements: +0xbc, then +0xb8) and Ammo::draw2d 0x325f95 after the armor bar, before the WantedMeter
  (regDrawableComponents). Ammo reads its Weapon through `retailHudAmmoWeapon` (world_host_hud.h, shared with
  `RetailWorldHud::ammoWeapon`). Each command must be an untransformed, unclipped PaintFrame of a prepared layer; a
  tinted one (AnimatedButton's 0xa0ffffff gray-out under CHudManager::limitToWeapon, or the 0xff33ffff blink) is drawn
  with the tint's colour and alpha. `updateCityHud` runs HudElement::updateBlinkTimer 0x32884d for the two elements
  while they are visible and blinking, as CHudManager::update's routing pass does. The button's touch region
  (GetFrameFromAFrame's first part: (459, 0)..(558, 99) in the retail sprite and on the device screen; (371, 0)..(470,
  99) under OPENGANGSTAR_OG508_LEGACY_480) takes the finger (CONTROLS.md "Weapon
  button on the default Play path (OG-497)"); a press clears its blink (HudElement::blink(false, false)). OG-506: the driving
  IHud's button (its bit 8) is drawn and touchable the same way ("OG-506" below).

## OG-508: Device screen (CityRender and the retail session)

OG-503 had a port-only anchor shift of huds.bsprite's 568 canvas onto a 480-wide screen. OG-508 deletes it and ports
the original screen instead (retail_device_screen.h).

**The original.** There is no per-element anchoring and no screen-width offset in CHudManager, HudElement or the
sprite drawing. The HUD canvas is the device screen:

- `appInit` 0x2d2758 creates the Irrlicht device at (sWindowWidth / 1.5, sWindowHeight / 1.5): `__aeabi_ddiv` by the
  double 1.5 (literal 0x2d27f0 = 0x3ff8000000000000) at 0x2d279c / 0x2d27b4, `__aeabi_d2iz`, then `createDevice` at
  0x2d27ce. `nativeResize` 0x2d1421 stores the GL surface size in sWindowWidth / sWindowHeight 0x4b538c / 0x4b5390
  and `glViewport`s the whole surface. The ELF default is 854 x 480, so the device screen is 569 x 320.
- `Application::GetScreenDimensions` 0x2d483d returns that driver screen size. Every HUD PaintFrame lands 1:1 on it
  (s_global_transform is Init's (-0.375, -0.375, 0) translation, OG-337).
- `appOnTouch` 0x2d2510 multiplies each touch coordinate by the double 0.6666 (0x3fe554c985f06f69, not exactly 2 / 3)
  at 0x2d2544 / 0x2d2558 and truncates it (`__aeabi_d2iz`), so touch points are in the same units. The touch regions are the frames' module rectangles, so draw and touch share
  one space.
- The layout follows the screen only through the sprite choice: CHudManager::CHudManager 0x324d0a..0x324d12 compares
  sWindowWidth with 800 (`movs #0xc8; lsls #2`). Above 800 it loads `./huds.bsprite`, else (0x3253e0) `./huds_2.bsprite`.
- huds.bsprite is authored for a 568 x 320 canvas. splash.bsprite and interrupt.bsprite's full-screen frame is exactly
  0..568 x 0..319, and BAR_LIFE_FT ends at 561.
- huds_2.bsprite holds the same 178 frames re-placed by hand for a narrower screen (800 x 480: 533 wide):
  - the right-side frames move 21..37 px left (BAR_LIFE -35, WEAPON_BG -30, BAR_CAR -24, STAR_01..05 -25..-29,
    STAR_APPEAR_01..04 -21..-24);
  - the frames centred on the canvas move 17..29 px (SIGHT_SNIPER -17, HIT_* -22..-29);
  - the left-side frames move 0..16 px (MiniMap 0, stick -3, RADIO_BUTTON -16);
  - the slide-in Message / Reward / car-name steps end where they did.
  - The moves are not one rule. The bars move by the full 35 px edge difference (568 - 533), but the stars, the
    weapon icons and the radio move close to a proportional scale (x * 533 / 568: STAR_01 383 -> 359, RADIO_BUTTON
    252 -> 236). Ammo::draw2d 0x325f95 paints its digits from a code constant x = 470 (`movs #0xeb; lsls #1` at
    0x326022), which huds_2 cannot move, so on huds_2 the original's Ammo stays at 470 while WEAPON_BG moves 30 px left.
- Only three draws read the screen size: Background::draw2d 0x327568 (the full-screen rectangle) and Cash::AlignLeft
  0x327a4d / AlignRight 0x327a29 (`x = width - x`, Revive's cash). The port gives them its own screen size.

**The port.** `retail_device_screen.h` is the one definition every 2D, touch, camera-ray and HUD site reads:

- `retailProcessDeviceScreen()` models sWindowWidth / sWindowHeight as the .data default 854 x 480 (the port's game
  window client area). The device screen is appInit's `d2iz(w / 1.5) x d2iz(h / 1.5)`, so 569 x 320.
- `Application::GetScreenDimensions` (RetailApplication's screen), CityRender's mission / script hosts
  (`screenDimensions`) and every CityRender 2D layer are on the device screen. The layers are rastered at 569 x 320
  and the overlay vertices divide by its half size.
- Win32TouchInput scales the client pixel onto the 854 x 480 surface, then applies appOnTouch's `d2iz(x * 0.6666)`
  (`retailAppOnTouchCoordinate`). `clientPoint` inverts that mapping for the smokes' synthesized touches.
- The camera ray (tappedTarget's getRayFromScreenCoordinates) uses the device screen. So do CityRender's camera aspect
  (569 / 320; the retail session's already came from GetScreenDimensions).
- sWindowWidth (854) drives CCustomSceneManager::drawAll's `> 800` heapsort (CityStaticBatches; the load step-4
  compile stream of both paths, 110 batches, the OG-144 / OG-237 oracle's sorted stream), ScriptManager::setup's
  cinematics_hud choice and CHudManager's sprite (`retailHudSpritePath`, `./huds.bsprite` above 800).
- The opening smoke's first static frame (camera words 0x3fe3999a aspect, the sorted grid) has the draw list
  0xe42c482f7a1422bf (1 registration, 7 batch draws, 3,498 indices). OG-516 confirmed it with the original code: og137_oracle.py
  on a `--width 854` dump with camera `opening508` (40 cameras, 0 mismatches) and og516_frustum.py for its frustum (33
  words, 0 mismatches), port/build/reviews/OG-516/oracle. It is an original-oracle pin (vulkan.cpp, tests/retail_batch_grid.cpp).
- **OG-515: the retail session's runtime drawAll sorts too.** Its `> 800` gate reads sWindowWidth (854), so
  CCustomSceneManager::drawAll 0x2d87a9 heapsorts the solid list (SDefaultNodeEntry::operator< 0x29f205) and the
  transparent list (STransparentNodeEntry::operator< 0x29f005) every frame, actor entries included. OG-508's port
  deviation (the gate kept at 480) is gone; `OPENGANGSTAR_OG515_UNSORTED_480=1` (diagnostic only) restores it and
  OG-508's pins. See "OG-515: actor SMaterial word images" below. CityRender's own HUD loads require the wide-screen sprites (`requireCityWideScreenSprites`).
  Application::LogoDraw paints at sWindowWidth / 3.
- The HUD is painted and touched 1:1: `RetailHudElement::touchRegion` is the region every test reads, and
  `ApplicationWorld::paintHud` paints the draw list unchanged. huds.bsprite's 568 canvas fits on 569 with nothing
  moved.
- The window is presented at 16:9 (854 x 480 client area, scaled as before to fit the monitor). setViewPort
  0x2c636d's `glViewport(x0, H - y1, sWindowWidth, sWindowHeight)` shows the device viewport stretched over the whole
  surface (uniform 1.5). CityRender draws the device screen over the whole swapchain image the same way. OG-740: the retail
  session draws the 3D scene and the 2D layers at the surface's size (`RetailVideoDriver2D::beginScene2D`'s screen,
  SCENE_MANAGER.md "Size (OG-740)"); before, it enlarged a finished 569 x 320 picture.
- The menus: MenuManager::draw 0x2e4694 sets RenderFX's viewport to the driver's (569 x 320). newmenu.swf's 480 x 320
  stage is shown stretched onto it, and the port's menu screen and pointer mapping follow that viewport.

Window size: the client area is the 854 x 480 surface and the window cannot be resized (WS_CAPTION | WS_SYSMENU; the
process is not DPI-aware, so Windows scales it as a whole). Win32TouchInput scales any client area onto the surface.
In the original, nativeInit 0x2d144c stores the display size in sWindowWidth / sWindowHeight on the first init (the
.data 854 x 480 is only the value before it), and nativeResize 0x2d1420 stores every later surface size there too
(the device screen keeps appInit's size). The port has no Android display: it models the .data default as the
display, and its fixed window never resizes the surface.

`OPENGANGSTAR_OG508_LEGACY_480=1` (diagnostic only, off in every normal run) restores the earlier 480 x 320 screen
(sWindowWidth 480, linear touch, the 3:2 window). Under it, CityRender keeps OG-503's shifts of its right-side
components (`retailHudLegacy480Shift`, retail_hud.h: -88, HitWarning -44) and the earlier pins, the
OPENGANGSTAR_OG502_STORE_ONLY checkpoint-31 lrand48 pin included (0xc4d401eb7dca; 0x485789a98525 on the device screen). The retail session's HUD is painted on
the 568 canvas unshifted, the pre-OG-503 presentation, which no pin reads.

Evidence: `tests/retail_hud.cpp` "device screen" (appInit's and appOnTouch's arithmetic, the > 800 rule, the routing
pass handing touchRegion unchanged) and "screen hud" (assets: the weapon button region (459, 0)..(558, 99), routed
regions). `tests/win32_input.cpp` `verifyDeviceScreenTouch` covers the touch mapping and its inverse. Frame dumps are
in port/build/reviews/OG-508/.

## OG-502: CityRender's HUD show / hide follows CHudManager

`CityRender::hudVisible` is deleted. Every walking / driving HUD element CityRender draws (HealthBar, ArmorBar,
WantedMeter stars, weapon button and Ammo, Cash, MiniMap) now reads `CityRender::hud` (the full RetailHud), whose
CHudManager show / hide / walking / driving calls follow the original:

- **GS3DStuff::ctor 0x2dbef9** calls CHudManager::show 0x3235b1 (at 0x2dbf38): the city load shows the HUD.
- **ScriptManager::setState 0x33f1ed** (jump table 0x42f270) is one body, `cityScriptManagerSetState` (city_view.h), for
  the failure cutscene scripts (`CityRender::failureCinematicState`) and the mission cinematics
  (`CityRender::missionCinematicState`). State0 0x33f3fa: CHudManager::show, setTouchScreenInputs(1), vt+0x98(-1),
  CControlManager::unlock. State4 0x33f234: bIsInCutscene, bars +0x10 = -1, then State1 0x33f246: bIsInCutscene,
  CHudManager::hide 0x323d69, showSkipButton, _SetTarget(NULL), goToIdle, setTouchScreenInputs(0), updateUpVector(0),
  CControlManager::lock, WantedLevelManager store / reset / lock(0), forceDespawn(3) / (5), the +0x13c relocation.
  State3 / State6 0x33f3c6: hideSkipButton, WantedLevelManager unlock / restore, +0x179 = 0, bIsInCutscene = 0.
  State2 / State5 only store. An unchanged state returns at once (0x33f1fa..0x33f206).
- **The two words are separate +16 copies.** The failure cutscene scripts persist from load (their presses and bars
  must not see a mission cinematic), so each owner keeps its word; both run the same body. GSFailure's enter first
  runs setState(0) on the mission word (0x33f5f0) and releases the timeline scene the word was set for, so no
  CinematicEnd 3 / bar-switch 0 follows under GSFailure (OG-502 review).
- **The startup** (CityStartupPlayback, Script VM) reports every store in order (`takeStateChanges`): script 94's
  CinematicStart 17 (4), the bar switch's 4 -> 5, CinematicEnd 18 (6), the bar switch's 6 -> 0. A skipped
  CinematicEnd requests 6 and then 0.
- **The timeline cinematics** (payphone, post-fight / mission scenes) have no Script VM: `cityTimelineCinematicStates`
  gives CinematicStart's 1 when a scene starts, CinematicEnd's 3 and the bar switch's 0 when it ends (both in the same
  frame: no bars AnimObject runs for them), and 3, 0, 1 when one scene replaces another. The end runs at the scene's
  end, before the commands after it (script 31's SetWantedLevel then survives WantedLevelManager::restore).
- **Mission::start 0x3363d1 / Mission::update / Mission::end 0x336961** reach the same HUD through `CityMissionHost`.
- **GSWeaponShopMenu** ctor 0x2e3c49 (hide at 0x2e3c6e) / dtor 0x2e3c1d (show at 0x2e3c2e) and **GSCarRepairMenu**
  ctor 0x2e1639 (hide at 0x2e1654) / dtor 0x2e1615 (show at 0x2e1626): OG-717: the shared states of retail_gs_menus.h make
  the calls themselves. Weapon::unlock shows the weapon button again under the shop, as in the original.
- **CHudManager::walking 0x323b01 / driving 0x323b35**: OG-506 moved them to CControlManager::enterCar / exitCar
  ("OG-506" below); before, they followed the seat each frame. Radio::show 0x32a661 reads CityRender's RetailAudio
  through `CityHudInput`.
- **ArmorBar::update 0x32728d** runs each frame: visible iff armor > 0 and not driving, independent of the IHud.
- `wantedMeter` (the +164 copy CityRender draws) follows component bit 14 at every CHudManager call.

Smoke evidence: the `OG-502:` summary line (after `OG-497:`) counts setState's show / hide calls, the HUD passes that
drew the HealthBar, the stars, the MiniMap and the Cash, and the cinematic HUD passes (which paint no star).

Moved pins: the full setState body now runs for every mission cinematic (forceDespawn(3) / (5), WantedLevelManager
store / reset / lock / restore, goToIdle, the +0x13c relocation), so traffic, pedestrians and fight timing move in the
matrix (cp19, cp20, cp25_2..cp30_7, cp36 counter lines; the leave variants) and checkpoint 31's lrand48 pin moves
(0xc4d401eb7dca to 0xda4bcdd6003; Randomizer 0x06eef1fb unchanged). `OPENGANGSTAR_OG502_STORE_ONLY=1` (review
diagnostic: the mission cinematics only store their state) reproduces the earlier matrix baseline in every case and
the old cp31 pin. The opening, retail-session and frame digests do not move (the HUD does not feed them).

Open items: (the HUD under the script fades: fixed by OG-542 below); the timeline cinematics' 3 -> 0 is collapsed
to one frame (OG-505 moved the 1 / 3 to the 15 / 16 times, below); the skip button +0x48 is not drawn for the mission cinematics (counted; OG-541 below draws and presses it). (The driving HUD's weapon button,
CarBar, radio metatype and the walking / driving switch timing: OG-506 below.)

## OG-505: timeline cinematics run setState at their CinematicStart / CinematicEnd

**The original.** Script::executeCommand case 15 CinematicStart (0x33b614): when ScriptManager::isInCinematic 0x33d04c
is false, MenuManager::popTo and then ScriptManager::setState(1) at 0x33bd84 (`movs r1, #1` at 0x33c100; 2 when
areBlockingCommandsSkipped), then (0x33bd94 -> 0x33b62c) the command blocks until +16 is 2 (the bar switch's
State1 -> State2 once the +88 bars-down animation is over, ScriptManager::update 0x33f91c..0x33f936); when it is
true the command only blocks until +16 is 2. Case 16 CinematicEnd (0x33b3e6): setState(3) at 0x33c16c when +16 is 2
(then setState(0) at 0x33cb04 when blocking commands are skipped), then it blocks until +16 is 0 (0x33b3f4; the bar
switch's State3 -> State0 once the +84 bars-up animation is over, 0x33f93e..0x33f958). So the HUD hide, the wanted
store / reset / lock, forceDespawn(3) / (5) and the other State1 statements run when the script reaches its 15, not when the commands before it (Waits, FadeOuts) start; State3's
restore and State0's CHudManager::show run when it reaches its 16, before the commands after it.

**The port.** city_assets records each timeline scene's 15 and 16 scene times (`CityMissionCinematic::cinematicStart` /
`cinematicEnd`, at any PlayScript depth; `bindCityPathWaits` / `bindCityStopWaits` delay them like a weapon limit;
`CityPayphoneRoute::cinematicStartMs` / `cinematicEndMs` for script 17). The hand-read scenes whose 15 is read just
before their first command (lcClosing, postBasketballBriefing, repairArrival, vanEscapeDebrief, script19SecondDebrief,
script20Interlude / Retreat / Closing) start at time 0; scenes whose 16 is their last command (vanEscapeDebrief,
script19SecondDebrief, script20Closing) end their section as they leave. `cityTimelineCinematicStates` (city_view.h)
keeps a `CityTimelineCinematicPhase` (the scene, whether its 15 / 16 ran) and gives 1 in the update whose scene time
reaches the 15, 3 and 0 in the update reaching the 16 (the bars-up span is still not modelled), 3 and 0 when a scene
leaves between them, and 1 for a replacing scene only at its own 15. `syncCityMissionCinematicState` (vulkan.cpp)
feeds it the scene time. 18 scenes have Waits before their 15 (weaponShop 1000 ms, postBasketballAmbush 1600, script36Arrival
1000, payphone 500, postFight 1500, ...), 43 have commands after their 16 (script36Closing 2000 ms, script36Arrival 1300,
...): city_cinematic_entrance_test pins them.

`OPENGANGSTAR_OG505_SCENE_BOUNDS=1` (review diagnostic) restores OG-502's timing (1 at the scene start, 3 / 0 as it
leaves). Smoke evidence: the `OG-505:` lines of the continue / pedestrian-hit smokes (script 18's pier cinematic keeps
the HUD shown until its 15 at 400 ms, hides it in the update reaching 400 ms, and shows it again at its 16 at 10050 ms,
before the scene end at 10300 ms).

Open items (OG-505 ticket text): the bars-down span (1 -> 2 after the +88 animation; the commands after the 15 wait for
it, and CityRender's tracks run them at their read times) and the bars-up span (3 -> 0 after the +84 animation; the
commands after the 16 wait for it); the postBasketballBriefing 15 runs before its pre-scene FadeOut in the original (OG-540);
the mission cinematics' skip button +0x48 (draw and press, ScriptManager::skipCutscene 0x33d3f1 / hideSkipButton
0x33d195, OG-355); the HUD under script fades (OG-542); GSFade, GSBustedMenu, GSCarRentalMenu, GSSideMissionMenu,
GSInGameMenu::update, Vehicle::onCameraEnter, StartRace 0x33bbb2 show / hide; the race's wanted store / restore;
failure during a timeline scene (OG-572, MISSIONS.md "OG-572": the failure's setState(0), the scene held under
GSFailure, and the rewind's Script::rewind cinematic action: setState(3) with its bars-up span on the mission bar switch
(`missionRewindBarsSpan`), the camera back to the player, the scene dropped).

## OG-539: the mission cinematics' bars span

**The original.** CinematicStart (15, Script::executeCommand 0x33b614) runs setState(1) at 0x33bd84 (setState(2) when the
blocking commands are skipped, none when already in a cinematic: 0x33b622) and then (0x33bd94 -> 0x33b62c) returns 0,
so Script::execute stops there, until ScriptManager +16 is 2; CinematicEnd (16, 0x33b3e6) runs setState(3) at 0x33c16c
(only from State2; setState(0) at once when skipped, 0x33cafe..0x33cb04) and returns 0 until +16 is 0 (0x33b3f4). ScriptManager::update 0x33f511's bar
switch (after the paused return at 0x33f51e, before Mission::update and the Script::execute loop at 0x33f6b2) sets the
+0x2c cinematicBars AnimObject to +88 in State1 and stores State2 once IsAnimOver (0x33f91c..0x33f936), sets +84 in
State3 and stores State0 once it is over (0x33f93e..0x33f958), re-selects +88 in State2 when another bar animation is
set (0x33f7ba), and Updates the AnimObject while it is not over (0x33f5b0). +84 / +88 (ctor 0x33cfb9: 1 / 0) are the
Dialog command's (0x33ad44): every new line stores 0 / 1, or 7 / 8 (BARS_HIGHER_DOWN / UP) when the screen height less
the line's setText layout is below MenuManager +0x1a0, and the line's end stores 0 / 1. ScriptManager::draw 0x33fe70
draws the AnimObject while isInCinematic. cinematics_hud.bsprite's BARS_DOWN / BARS_UP / BARS_HIGHER_DOWN / UP (0, 1, 7,
8) are one AFrame of 3 ticks each: with AnimObject::Update's frameStep 0.5, IsAnimOver 0x349444 (which looks one step
ahead) holds after 5 AnimObject::Updates, so the switch stores State2 / State0 in its 6th pass after the update whose
script ran the 15 / 16 (that update's switch ran before its script loop), and the blocked script goes on in that same
pass's script loop: each span is 6 retail updates (100 ms at GameLoop FramePerSecond 60). The camera moves, walks,
animations and sounds that earlier commands started (opcodes 12 / 13 / 6 / 25 / 26 / 60 start them and return 1) are
updated by GS3DStuff::update 0x2e078c outside the script, so they run on during a span; only the script's own time (its
Wait 57 timers, decremented in executeCommand) is held.

**The port.** One AnimObject, `CityRender::cinematicBarsObject` (OG-491's, renamed), over the same sprite, for both +16
owners. `stepCityMissionCinematicBars` (vulkan.cpp) runs `retailScriptManagerCinematicBarsStep` (the one bar switch)
at every retail update of `stepCityMission` while a timeline cinematic with its blocks owns `missionCinematicState` in
State1..State3 (`cityMissionBarsOwner`), with `CityRender::missionBarsAnimations` (+84 / +88) set by
`syncCityMenuTexts` from the timeline's Dialog line (`MenuRuntime::setText` now passes the layout height);
`beginCityFailureCinematicUpdate` (the failure cutscene scripts' switch) yields that update. The timeline's 15 / 16 are
`CityTimelineBlock`s (`cityTimelineBlocks`: a scene's `cinematicStart` / `cinematicEnd`, a 16 at the scene's end when
it has none recorded; script 17's `cinematicStartMs` / `EndMs`): `CityPlayback::advance` holds the clock at the block
(just below its time when reached from earlier, so the commands at its time wait) until `cityTimelineBlockReleased`
(+16 2 for the 15, 0 for the 16), then the commands after it run from the block's time with the frame time left after
the retail update whose switch released it (`CityRender::missionBarsReleaseLeftMs`, `CityTimelineRelease`).
`syncCityMissionCinematicState` reads the blocks reached, and `cityTimelineCinematicStates` gives 3 alone at
the 16. The bars are drawn from the AnimObject (OG-491's failureBars frames, rasterized at the OG-508 device screen)
while the mission +16 is in a cinematic, in place of the static BARS frame. A GSFailure that drops the section (no scene
owns +16) releases the block.

`OPENGANGSTAR_OG539_NO_BARS_SPAN=1` (review diagnostic; also with `OPENGANGSTAR_OG505_SCENE_BOUNDS=1`) runs without the
blocks, the mission bar switch and the AnimObject bars (3 and 0 at the 16, the static BARS frame), as before OG-539.
Smoke evidence: the `OG-539:` lines of the continue / pedestrian-hit smokes (script 18's pier: the 15 at 400 ms holds
the scene at 399.99999999999994 ms in State1 for 6 retail updates, State2 at the BARS_DOWN end, then the commands after
it from 400 ms; the 16 at 10050 ms holds it in State3 for 6 updates, State0 shows the HUD, then the scene goes on to its
end at 10300 ms). The opening-smoke matrix fixtures that read a scene's first Dialog or its end in one frame wait for
the spans (scripts 19 and 31); checkpoint 31's random-stream pin moved (the scenes end later; Randomizer 0x30291fdf,
lrand48 0xa4637cce1d6e); the pedestrian-hit smoke's 50 km/h fight-NPC run places the NPC 500 cm ahead (was 900: the
moved Continue timing put it behind a wall), and its pedestrian runs take another live pedestrian when the SpawnPoint
despawned the one picked before the run up (the span moved the despawn into the run). OG-539 review: OG-537's crew
segment then failed with the span (19 rounds into the ground and passing cars before a first hit at frame 2583): drift
of the world and the shared random streams, not the span (no cinematic state differs at the cop phases; without the
span the crew misses too once the world is moved by a few idle frames or the harness car is used at once, and with
the span it hits after 3 rounds from the harness car). Each armed-NPC phase of the smoke (OG-524, OG-531 / OG-537,
OG-504) now starts with `cityHitSmokePhaseSetup` (labelled: every SpawnPoint object despawned, wanted level reset,
player vitals restored, lrand48 / Randomizer reseeded), and the smoke passes with and without the span.

Deviations / open items (OG-539 ticket text): the bar switch runs in `stepCityMission` before the frame's timeline
advance, so a block reached in a frame starts its span at the next frame's first retail update (the 15 / 16 itself runs
in that frame's sync, after its retail updates): a span is 6 retail updates plus the rest of the reaching frame (at
16 ms frames one frame). The timeline keeps no read order among entries of one scene time, so
entries read before a 15 at its own time wait with those after it (the 15s of scripts 17..36 come before the Dialogs at
their time and the 16s after them, which the blocks keep); tracks started before a block (camera moves, walks, actor
animations, audio) are timeline-timed, so they pause for the hold instead of running on with their own world time as the original's GS3DStuff-updated objects
do (confirmed by the OG-539 review; a follow-up); the
startup's 4 -> 5 -> 6 -> 0 bars stay CityStartupPlayback's; the mission cinematics' skip button +0x48 and
checkScreenPress (OG-541).

## OG-540: an entrance's commands after its CinematicStart wait for the bars span

**The original.** Script::execute 0x33cf54 runs a script's commands in order until one returns 0 (0x33cf84);
CinematicStart (15) returns 0 until ScriptManager +16 is 2 (0x33b62c..0x33b63c), FadeOut (42, 0x33ae90) returns 0 until
its timer ends. In script 29 the briefing after the escape is 93 CinematicStart, 94 FadeOut 200, 95 StopObject(Player),
96 FadeIn 200, 97..100 Dialog / Wait, 101 CinematicEnd: setState(1) (the HUD hide, wanted store / reset / lock,
forceDespawn) runs as the escape's last wait ends, the bars span follows, and only then the FadeOut and the StopObject.
The same order holds for the StopObject(Player) after a 15 in five more entrances: script 27 85 / 89 (cooperNextClosing;
86..88 PlayMusic, Disable, Enable return 1), script 29 104 / 105 (repairArrival), script 20 96 / 97 (script20Interlude)
and 226 / 227 (script20Closing), script 31 191 / 192 (vanEscapeDebrief). Every other route scene's pre-scene FadeOut /
StopObject(Player) precedes its 15 (city_cinematic_entrance_test).

**The port.** city_assets' `CityScriptMap::sceneEntrance` records the window's CinematicStart (15) and its first
StopObject(Player) (99) and FadeOut (42) command indices (`ScriptEntrance::cinematicStartCommand` / `playerStopCommand` /
`fadeOutCommand`, checked against the independently decoded scripts). vulkan.cpp reads that order, with the bars span
(`cityOg540Order`):
- `cityEntranceStopAfterStart`: `stopSeatedPlayerBefore` defers a StopObject(Player) that follows its scene's 15
  (`deferredEntranceStop`) until that 15 ran and the bar switch released it (`cityCinematicStartReleased`: the scene owns
  `missionCinematicPhase` and +16 is 2); `runDeferredCityEntranceStop` then stops the player before the frame's pending
  scene start and timeline advance.
- `cityCinematicStartBeforeEntrance`: a pending scene whose 15 is read before its first command and before a pre-scene
  FadeOut or StopObject(Player) (postBasketballBriefing, repairArrival, script20Interlude) runs its 15 as it becomes
  pending (`syncCityMissionCinematicState` gives 1 for the pending scene, `pendingStartHeld`); its pre-scene FadeOut,
  StopObject and start wait for the span and go on with the frame time left after the releasing retail update
  (`missionBarsReleaseLeftMs`); the scene starts past its time-0 15 (`CityPayphonePlayback::beginAfterCinematicStart`).
So the briefing's HUD hide and State1 statements now run 200 ms (the FadeOut) plus the span earlier than before, and the
six StopObjects run after the span instead of before the 15.

`OPENGANGSTAR_OG540_SCENE_START=1` (review diagnostic) restores the earlier order (the 15 at the scene start, the stops at
the pending sites) and reproduces the b190 matrix byte for byte; OPENGANGSTAR_OG539_NO_BARS_SPAN=1 and
OPENGANGSTAR_OG505_SCENE_BOUNDS=1 also run without it. Smoke evidence: the `OG-540:` lines of matrix checkpoints 20 (script
20's interlude holds its StopObject and start for the span), 25, 26, 27, 29 and 31 (28 and 30 have none);
checkpoint 29 moves (the despawns and traffic of the earlier State1). A deferred StopObject whose scene stops being
pending or played before the release throws (`runDeferredCityEntranceStop`), so no stop is dropped silently.

Open items: the original's ScriptManager::update runs the 15 in the update in which the escape's last wait ends, the port
in that frame's HUD sync (as every timeline 15, OG-539); in script 27 the StopObject runs before 86..88 of the same update;
a pending scene still starts one frame after its trigger when nothing holds it; a briefing whose 200 ms FadeOut ended
in the releasing frame itself (a frame of more than 200 ms) would give its first advance that frame's time left again.

## OG-542: the city frame's 2D layers in the Application::_Draw order (the HUD fades with the scene)

**The original.** Application::_Draw 0x2d4fe1 (llvm-objdump --mcpu=arm1136jf-s): the clear, scene update / drawAll, the
scene drawables (+0xc, draw vt+8), beginScene2D (vt+0x28, 0x2d507c), the HUD drawables (+0x14, draw2d vt+0xc,
0x2d5084..0x2d5090: CHudManager's components in regDrawableComponents order, the MiniMap, Cash, Message 172 / 176 and
Reward among them), StateMachine::draw2d (+0x40 vt+0x10, 0x2d5098: GSFailure::draw2d), ScriptManager::draw 0x33fe71
(0x2d509e), endScene2D (vt+0x2c, 0x2d50a8), MenuManager::draw 0x2e4695 (0x2d50bc: the MenuFX texts, tutorials and
menus), endScene, swapBuffers. ScriptManager::draw: drawCinematicBars 0x33d351 (0x33febc), the +0x28 intro and +0x38 /
+0x30 portrait AnimObjects (0x33fefa..0x33ff18), drawFade 0x33d2f5 (0x33ff32, when s_fadeIntensity != -999), the +0x34
vehicle name (0x33ff3e), Mission::draw 0x33620d (0x33ff48), the +0x48 skip button (0x33ff52), Revive::draw2d
(0x33ff60). drawFade is one IVideoDriver vt+0xc8 draw2DRectangle(SColor(s_fadeIntensity low byte, 0, 0, 0), rect(0, 0, w,
h)) (0x33d316..0x33d340). FadeOut (42, 0x33ae4a) stores s_fadeIntensity = 255 - s_fadeTime * 255 / argument
(0x33ae94..0x33aeaa), FadeIn (41) 255 at its start, then s_fadeTime * 255 / argument. So a script fade darkens the
scene, every HUD drawable, the MiniMap, GSFailure, the bars and the portraits by the same quad, and Mission::draw (its
cover rectangle and intro title), the skip button and the MenuManager texts stay on top of it.

**The port.** CityRender::draw (presentCity) multiplied the frame's brightness (the script fades times the Mission::draw
cover) into the 3D scene and into the overlays drawn at the default shade (the touch buttons, stars, MiniMap, bars,
portraits), but drew the HealthBar / ArmorBar / CarBar, Cash, Message, Reward at shade 1 (over the fade), and some
scene parts (the background skyline, the horizon strip) did not take it. Now one owner composes the frame:
`CityDrawLayer` (vulkan.cpp) names the _Draw layers (hudDrawables, stateMachine, scriptManagerBeforeFade,
scriptManagerFade, scriptManagerAfterFade, menuManager); every overlay is filed under the layer that draws it and
`submitOverlays` submits them in layer order (a stable sort: the call order within a layer) before the render pass
ends. The script fades (the startup's, the opening's and cinematic tracks' FadeIn / FadeOut, nextMissionFadeMs,
returnToLcFadeMs, hummerArrivalFadeMs, payphoneRevealMs, script19FightFadeMs) are drawFade's black quad at
scriptManagerFade (alpha 1 - their brightness), Mission::draw's rectangle its own quad first in scriptManagerAfterFade
(before the intro title); the scene and every overlay draw at brightness 1 under them. Filing: the HUD components,
MiniMap, Cash (CHudManager's), message172 and Reward under hudDrawables; GSFailure::draw2d under stateMachine; the
static BARS frame, the +0x2c bar AnimObject and the Dialog / failure portraits before the fade; the mission intro AFrame
and the startup's skip button after it; the tutorials and the Texts
layer under menuManager. The port's route arrow (payphoneBearing, no original counterpart) stays with the HUD drawables.
The 1x1 white `rectangle2D` texture (was failureRectangle, loaded only with the vehicle-protection failure) is now
loaded for every city.

Frame evidence (OPENGANGSTAR_FRAME_DUMP, matrix checkpoints 18 and 19, opening smoke): against the same frame rendered
without the fade quad, the OG-542 frame equals unfaded * (1 - alpha) within 0.87 of a level at every pixel (cp18 frame 13,
the pre-title FadeOut at alpha 0.503 with the HUD, MiniMap and Cash up; frame 2563, a cinematic FadeOut at 0.49 with its
bars; frame 3002, a FadeIn at 0.488 with the HUD; cp19 frame 399, at 0.668), where the earlier frame was off by up to
170 levels on 4783..56434 pixels (the gauges, Cash, skyline). Frames without a fade (cp18 frame 1, cp19 frame 5 with
its Mission cover) are unchanged.

`OPENGANGSTAR_OG542_SCENE_BRIGHTNESS=1` (review diagnostic) composes as before (the brightness multiply, no quads, the
call order): its frames are byte-identical to the earlier build's. The opening, retail-session and matrix logs do not
move (nothing logged reads the composite).

Open items: drawFade's alpha is the port's float fade (s_fadeIntensity is an integer 0..255 the original computes per
command; the port's timed fades are float, and several of its fade owners multiply where the original has one static);
ScriptManager::draw's paused return (+0x4c, 0x33fe7a..0x33fe84) is modelled for the two quads only
(`cityScriptManagerDrawPaused`: GSFailure from its ctor to its press, and the GSWeaponShopMenu / GSCarRepairMenu panels:
no fade quad and no Mission::draw rectangle then); the bars, portraits, intro AFrame and skip button still draw while
paused, and GSBlockingTutorial, GSInGameMenu, GSBustedMenu, GSCarRentalMenu, GSSideMissionMenu and GSFade (which also
pause it) are not covered; the vehicle name (+0x34), Revive::draw2d and the failure cutscenes' skip button are not drawn by
CityRender (the mission cinematics' skip button: OG-541 below); the switch-on frame (ApplicationWorld::drawOverlays) already ran this order. Within
hudDrawables CityRender keeps its call order, which is not regDrawableComponents' (CHudManager.cpp: the MiniMap is
resetElements' first entry, so drawn before the buttons and gauges, and Cash +0xa0 comes before the WantedMeter, SpyGauge and
HitWarning; CityRender draws the MiniMap after HitWarning and Cash after the route arrow).

## OG-541: the mission cinematics' skip button +0x48

**The original** (llvm-objdump --mcpu=arm1136jf-s, listings in `port/build/reviews/OG-541/arm/`):

- **The button.** ScriptManager::setup 0x33ea89 (0x33ebac..0x33ebbe) builds `VirtualButton(+0x20 cinematics_hud.bsprite,
  frame 1, EvVButton 18, hand false)` and hides it. setState State1 / State4 run showSkipButton 0x33d1b9 (`if (+0x48)`
  vt+0x10 show, MenuManager::setText(3, 0x1028)); State3 / State6 and skipCutscene run hideSkipButton 0x33d195 (vt+0xc
  hide, setText(3, -1)); isSkipButtonVisible 0x33d071 is `+0x48 && isVisible()`. ScriptManager::draw draws it after
  Mission::draw (0x33ff4a..0x33ff52: `if (isVisible()) draw2d()`), so above drawFade; its paused return (0x33fe7a) draws
  nothing.
- **The press.** ScriptManager::update in a cinematic (0x33f8ba..0x33f8fa): bIsInCutscene = 1, `+0x48->update(0.0)`
  (VirtualButton::update 0x32c475: processTouch on a touch begun in the region, processTouchRelease 0x32c68d raising
  Released when the touch was still in it, else Canceled), then checkScreenPress only when no touch began in the region.
  The EvVirtualButton goes to the active handler: COnFootControlHandler::onEvent 0x32ed5d / CDrivingControlHandler::onEvent
  under isLocked or isInCinematic (0x32ed6a..0x32ed7a) take event 13, button 18, action 2 (0x32ed86..0x32ed96):
  SoundManager +140 = 1, playEx(214, 0, false, 1.0f, 0, true, 1.0f, 0), +140 = 0, skipCutscene (0x32edc6), +24 = 0.
- **skipCutscene 0x33d3f1**: nothing while +0x4d is set or isInCinematic is false; else hideSkipButton,
  skipBlockingCommands 0x33d035 (++ +0x14), +0x4d = 1, Mission::update(0) on +0x3c. areBlockingCommandsSkipped 0x33d03d is
  `(int)+0x14 > 0`; resumeBlockingCommands 0x33d3d1 runs Mission::update(0) when +0x14 is 1 and decrements it. setState
  State3 / State6 0x33f3c6: hideSkipButton, `if (+0x4d) { resumeBlockingCommands(); +0x4d = 0; }`, then the
  WantedLevelManager calls.
- **The skipped commands.** Every blocking command returns at once (Script.cpp: Wait 57 unknown40 = -1; Dialog 56
  setText(2, -1), hideDialogArrow, +0x38 SetAnim(-1), true; FadeOut 42 intensity 255, FadeIn 41 -999; walks become
  moveObject; CamSet transition 0). CinematicStart (15) outside a cinematic runs setState(2) (0x33c0fc), inside one it
  still waits for +16 == 2. CinematicEnd (16) at State2: `skip = areBlockingCommandsSkipped(); setState(3); if (skip)
  setState(0);` (0x33cafe..0x33cb04): no +84 bars-up span; then `+16 == 0` lets the script go on.

**The port** (CityRender). The button is shown while CityScriptManagerStateWorld's +0x48 flag is set for the mission
cinematics' +16 (State1 .. State2) with the bars span (`cityMissionSkipButtonShown`). presentCity draws it in
CityDrawLayer::scriptManagerAfterFade (the startup's raster `cinematicSkip`, the same cinematics_hud frame 1 with the
0x1028 caption, now loaded with every cinematics_hud CityRender), not while cityScriptManagerDrawPaused. Its touch region
is VirtualButton's (`retailHudVirtualButton(cinematics_hud, 1)`: 478,-8..568,74). Win32TouchInput::setSkipButtonRegion
makes a left touch begun inside it the button's (no screen press, no camera touch); its release inside is one Released
(takeSkipButtonRelease); Esc / gamepad Back is a finger on the shown button, as on the startup's. The region is set, and Esc / Back count, only
while the button is drawn (`cityMissionSkipButtonPressable`: not while the mission manager or ScriptManager::draw is
paused; VirtualButton::update follows ScriptManager::update's paused return 0x33f51e). The frame's Released
events reach `stepCityMissionSkipButton` at the head of the first retail update (before the bar switch): sound 214
(RetailAudio::play), `citySkipMissionCutscene` (hide, `CityRender::missionCommandCursor` +0x14 ++,
`missionCutsceneSkipped` +0x4d, Mission::update(0)), missionScreenPressed = 0. CityMissionHost::blockingCommandsSkipped
reads +0x14. The timeline advance (`CityPlayback::advance`'s `skipping`) then runs the section's commands to the 16 in
that frame (no Dialog held or left up; the scene-time commands between run then; of the audio cues between only the
StopSfx / StopMusic, as PlaySfx 60 0x33acc6 and PlayMusic 62 0x33addc test areBlockingCommandsSkipped first); a held 15
still holds. The 16 gives 3 and 0 at once (`cityTimelineCinematicStates`' `skipping`), State3's `resumeSkippedCutscene`
(cityScriptManagerSetState, after hideSkipButton) clears +0x14 / +0x4d (and runs Mission::update(0)), and the commands
after the 16 run unskipped from the next frame.

Smoke hook: `OPENGANGSTAR_OG541_SKIP_SMOKE=1` (a touch released on the button) or `=esc` on the matrix checkpoint 18 run
(`--opening-smoke-test` with make_checkpoint 18) presses it in the pier cinematic's State2 and checks the skip (the
`OG-541:` line). Tests: city_collision `verifyCitySkippedCinematic` and the State3 order in `verifyCityHudState`;
win32_input `verifySkipButton`. `OPENGANGSTAR_OG541_NO_SKIP_BUTTON=1` (review diagnostic) runs without the button as
before OG-541 (showSkipButton counted unbound, nothing drawn or pressed).

Open items: the failure cutscene scripts' (90 / 91) button is still the counted flag (not drawn, no press: their skip
would go through their Script VM's +0x14, RetailScriptExecution::skipCutscene); the eText 3 caption is the raster's
label, not a MenuManager slot; the commands after a skipped 16 start one frame later (the 16's release is seen by the
next advance); a skip while a pending scene's pre-scene commands run (OG-540) skips only the scene's timeline, not
CityRender's pre-scene FadeOut / StopObject owners; the skipped section's commands other than the per-command skip
branches below (OG-556) are CityRender's scene-time tracks evaluated at the 16 (positions and fades as the timeline gives
them there). OG-541 review: the other
ScriptManager +0x14 readers read it too (CityPlayerCarHost::areBlockingCommandsSkipped for PlayerTest::stopDriving 0x30475a, city_vehicle_physics' host through `CityPlayback::blockingCommandsSkipped` for
Vehicle::immobilize / mobilize 0x30a23e / 0x30a3f4, and playerVehicleHidden for getVehicle 0x301254): a skip pressed in
State1 holds +0x14 over the frames until the bars span lets the section run to its 16.

### OG-556: the per-command skip branches

**The original** (llvm-objdump --mcpu=arm1136jf-s, listings in `port/build/reviews/OG-556/arm/`):

- ActorWalkTo (25, 0x33b37c): areBlockingCommandsSkipped at 0x33b394, nonzero branches to 0x33ba02:
  `ScriptManager::moveObject(actor, target)` (0x33ba06), return 1; zero: setTurnDirection(-GetFront) + walkToLocation
  (vt+0xd0). ActorRunTo (26, 0x33b1e4): 0x33b1fc, nonzero to 0x33babc: moveObject (0x33bac0). CarDriveTo (52, 0x33aaf2):
  0x33ab0a, nonzero to 0x33ba92: moveObject(car, target) (0x33ba96); zero: Vehicle::setSpeed + driveToLocation.
- ScriptManager::moveObject 0x33f0f9: nothing for a disabled object (isEnabled); the Player: a vehicle target (s_type 3)
  seats it, any other PlayerTest::teleportTo 0x304895; any other object SetRotation(target GetRotation) (vt+0x48) and
  SetPosition(target GetPosition) (vt+0x40); then PhysicAttributes::Init(target GetMatID, GetTriID, GetPosition).
- CamSet (12, 0x33b5c0): setSceneCamera, then 0x33b5e8 areBlockingCommandsSkipped: nonzero enterMode(3, 0, 0.0f, 0)
  (r3 = the literal 0x33b77c, 0x00000000); zero argument2 / 1000.0f (0x33baca..0x33bad8, divisor 0x33bc24 = 1000.0f).
  CamDefault (13) has no skip test.
- The others in the decomp's Script.cpp: FadeOut 42 (intensity 255 at once), FadeIn 41 (-999), WaitForStop 5 /
  WaitPathEnded 49 (return 1), ActorGetOut 39 (stopDriving MovingOut + finishedStopDriving), WaitStolen 89 (moveObject of
  the Player into the car); ActorWalkPath / ActorRunPath (34 / 35) and MoveTo (24) test nothing.

**The port.** CityPlayback::advance with `skipping` records the span (clock before, clock after] it ran
(`CityPlayback::skippedCommands`, CityCinematicSkips; CityPayphonePlayback::skippedCommands for the scene run). Its
readers, at the command's scene time:
- `cityCinematicWalkSkipped` (a non-path walk whose time lies in a span) is the one test; `cityCinematicTravelPosition(...,
  skips)` gives moveObject's target position from the walk's time, `cityApplyCinematicMotion` a placement's position and
  rotation (target GetRotation, CityCinematicWalk::targetRotationDegrees from city_assets' bindMotions), and every
  scene-end site that took the walk track's position at the scene's end (fight opponents, allies, Juan's debrief pose)
  goes through it. poseCityActors (`missionSkips`, `payphoneSkips`: the payphone's Juan walk 17:79 is in its section too;
  CityRender::payphoneSkippedCommands keeps the ended run's) poses a skipped walk's actor on the target with its rotation
  and no walk clip. The script36Debrief rewrite gives a walk to an actor target that actor's live yaw.
- The Player: a skipped Player walk is `citySkippedPlayerWalkTeleport` (a Transformation target's position, rotation and
  GetMatID / GetTriID; an actor target, script 36's 152 ActorWalkTo(Player, Juan_00), reads the fight body's yaw and its
  ground triangle's heightmap reference) run through teleportCityPlayer in time order with the advance's MoveTo(Player)
  teleports; the scene-end Player placement then keeps that teleported pose (as after a final MoveTo(Player)).
- CarDriveTo: `cityCinematicVehiclePose` / `cityStagedVehiclePose` with the skips place a skipped drive's car on the
  target marker's position with its rotation (VehicleDrive::targetRotationDegrees), ground triangle under it, speed kept
  (no setSpeed). The two section drives: postLcAmbush aHummer_00 (4876 ms), locoCooperIntro aCooper_00 (1600 ms).
- CamSet: CityCameraTimeline::advance with the scene run's skips calls cityCameraSceneShot with `skipped` (transition 0)
  for a CamSet in a span (stepCityCamera passes the mission scene's or the payphone's).

Unchanged by OG-556 (same end state as the timeline): FadeOut / FadeIn read while skipped end at once and no section fade
runs past its 16; WaitForStop / WaitPathEnded only shift times. ActorGetOut 39 and WaitStolen 89 are not read in any
route section (scripts 17..36).

Smoke: the OG-541 skip smoke (checkpoint 18, pier cinematic) checks the recorded span, Matadore_00's 3600 ms walk placed on
its marker's position and rotation at the 16 and the camera on the pier's last skipped CamSet in the skip frame (mode 3,
transition 0; the `OG-556:` lines). Tests: city_collision `verifyCitySkippedCinematic` (span record, walks, path walk,
drive, teleport target), `verifySkippedCinematicCamSet`, and the retail postLcIntro check in city_collision_assets
(LC_00 / Player / Juan_00 walks past the 16 on their markers at the 16 and the scene's end, CamSets 1550 / 6350 skipped).

Open items:
- A walk (or path walk, or drive) begun before the skip keeps walking in the original from where the actor stands, in
  real time, after the skip; CityRender's timeline jump moves it to where its track stands at the 16 and lets it go on to
  the scene's end (weaponShopCinematic's three walks begin at the 15's release, so a skip in State2 leaves them walking;
  a skip in State1 skips them). Likewise a path walk (34 / 35, no skip test) read in the skipped span starts in the
  original at the frame the section runs to its 16 and walks its path in real time from there (postLcAmbush's Loco_00 /
  Loco_01 path walks at 0 / 325 ms under a State1 skip); CityRender poses it where its track stands at the 16. The end
  state (the walk's destination) is the same; the actor reaches it later in the original (OG-556 review follow-up).
- moveObject's isEnabled early return for an NPC is the visible placement test of cityCinematicMotion; a skipped walk's
  NPC PhysicAttributes::Init has no CityRender owner (cinematic NPCs are posed from scene data; fight bodies take the
  ground under the placed position as before).
- A skipped drive's car keeps its pose speed; its PhysicAttributes::Init is the ground triangle taken under the target.

## OG-506: CityRender's driving HUD

**The original.**

- **CControlManager::enterCar 0x32d38d** (PlayerTest::updateCarInteraction case 5, 0x304282): the active handler's
  deactivate (vt+0x10), PlayerTest::startDriving 0x303ab9 (stores the car as Character +0xc0, hides the mesh), then
  PlayerTest::getVehicle's Vehicle +0x158 (+344) bit 23 (0x800000, the car's radio on; Vehicle(int) sets it): set gives
  ToggleButton +0x68 toggled (+0x40) = 1 and Radio +0x6c +0x54 &= ~1 (0x32d3ca..0x32d3d8), clear gives toggled = 0 and
  +0x54 |= 1 (0x32d42c..0x32d43a); CHudManager::driving 0x32d3dc; MiniMap (CHudManager +0x88) +0x44 = the car
  (0x32d3f4); with the bool, CameraManager::enterMode(2, car, 0.1, 0); the handler becomes CDrivingControlHandler (+8)
  and is activated (0x32d41a).
- **CControlManager::exitCar 0x32d501**: CHudManager::walking (0x32d510) first, the handler's deactivate, MiniMap +0x44
  = the player, with the bool enterMode(0, player, 0.3, 0), then COnFootControlHandler. Its callers:
  finishedStopDriving 0x301e38, updateCarInteraction's jump-out 0x304574, teleportTo 0x3049bc, Respawn 0x304a70 and
  Vehicle::disable 0x311128. CHudManager::walking is also called directly by teleportTo 0x3048e8 and Vehicle::disable
  0x31111c, and by CControlManager::exitSniping 0x32d47a. No other code calls CHudManager::driving / walking.
- **CHudManager::driving 0x323b35 / walking 0x323b01**: wasVisible = activeHud vt+8; activeHud vt+4 hide; activeHud =
  +0xc (driving) / +8 (walking); AnalogStick::switchMode(0 / 2); show (vt+0) only when it was visible.
- **The driving IHud** (CDrivingHud, flags 0x19c0e198): bits 3 (buttons +60 / +64: frames 175 / 176, accelerate /
  brake), 4 (the +128 radio button, only for the occupied car's metatype 39 / 153 / 5: SideMissionManager's delivery,
  taxi and ambulance cars), 7 (MiniMap), 8 (weapon button and icon), 13 (Ammo), 14 (WantedMeter), 15 (Cash), 22 (buttons
  +96 / +100: frames 174 / 173, exit car / attack), 23 (the accelerometer), 24 (ToggleButton +0x68 and Radio +0x6c), 27
  (CarBar), 28 (HitWarning). No HealthBar (bit 12) and no ArmorBar (bit 29; ArmorBar::update hides it under the driving
  IHud anyway). CDrivingHud::show reads PlayerTest::getVehicle and LevelObject::GetMetatype only for bit 4.
- **CarBar::update 0x327735** (every frame, regUpdatableComponents, after ArmorBar): PlayerTest::GetPlayer, flags240 bit
  10 (0x400), the SavePrimaryInterface getVehicle (vt+0xbc), then fillLeft = fillWidth - fillWidth * Vehicle::getHealth
  (vt+0x50, +0x398) / getMaxHealth (vt+0x4c, +0x394) with __aeabi_idiv. **CarBar::draw2d 0x3279b5**: visible and a
  player (the NULL-player branch dereferences NULL + 0xf0), then Gauge::draw2d: background 112, fill 113 under the clip
  (fillLeft, 0, -1, -1), overlay 114 (BAR_CAR*, right side, 371..558).
- **The driving weapon button.** AnimatedButton::draw2d tests only its own visibility, which CHudManager::
  toggleWeaponSelector sets on both IHud flag words (bit 8 / 13), so it is drawn in a car as on foot. Its Released goes to
  CDrivingControlHandler::onEvent 0x32da91 (drops under CControlManager::isLocked 0x32dab2, ScriptManager::isInCinematic
  0x32dabe and Race::getState() == 1 0x32dacc), then handleWeaponSwitched 0x32d911: PlayerTest::switchWeapon(false), as on
  foot. The driving attack button (+100) is handleAttackPressed / Held 0x32d935 / 0x32d925: Vehicle::shoot 0x310909 (the
  drive-by); handleAttackReleased 0x32d8dd is empty.

**The port (CityRender).**

- `CityPlayerCarHost::enterCar` runs, after startDriving, `cityHudEnterCar` (city_view.h
  `cityControlManagerEnterCarHud`): `RetailHud::setRadioToggle` from the car's Vehicle flags344 bit 23
  (`cityVehicleRadioOn`: CityVehiclePose::physics' RetailVehicle, else the Vehicle(int) value), then
  `cityHudDriving`. `CityPlayerCarHost::exitCar` runs `cityHudWalking` first. The Respawn and Vehicle::disable no-clips
  branches call `cityHudWalking` where the original's exitCar / walking are.
- `cityHudFrameSync` no longer derives the IHud from the seat when the native PlayerTest owns the car interaction (the
  player car clips): it switches only where no PlayerTest call reaches CHudManager (`seatWithoutPlayerTest`): without
  the clips (no native PlayerTest: the occupancy is the seat) and for a car RetailPlayerDoorFeed::frame removed under
  the seated native PlayerTest (its carRemoved reset, which stands in for Vehicle::disable). Before, the HUD switched to
  driving at the enter press (CityPlayback::drive seats the car at the press, before the door clips) and to walking at
  the exit press; now it switches when the close-door clip ends (case 5) and when the exit clip ends
  (finishedStopDriving), or at once for a jump-out, teleportTo and Respawn, as the original.
- The radio button's metatype (`cityHudVehicleMetatype`): the CityPlayback car's actor `vehicleMetatype`
  (GetMetatypeFromName of its Structs::Car record, OG-425), read only when CDrivingHud::show runs with bit 4. A show
  without the vehicle word (PlayerTest::getVehicle NULL: `cmp r0, #0` / `beq` at 0x32314c..0x32314e skips the
  metatype test, `cityPlayerHoldsVehicleWord`) shows no radio button, as the original; a car without a metatype is
  counted in the mission unbound calls. (Review: the worker's version took a missing car for a NULL dereference and
  counted it; the original tests it.)
- `cityCarBarUpdate` (city_view.h) runs in `updateCityHud` after ArmorBar::update, over `CityRender::hud->carBar`: the seat
  bit and vehicle word are the native PlayerTest's (flags240 0x400, its vehicle word), else the occupancy; health and
  maximum are the CityPlayback car's (CityVehiclePose health / maxHealth, which its Vehicle leaves). A zero maximum is
  counted and the fill kept (no CityRender car has one).
- `presentCity` draws CarBar::draw2d's commands (`RetailHudBar::drawCarBar`) after the ArmorBar, before Ammo: each
  command must be frame 112 / 113 / 114 unmoved; they are drawn as the `carGauge` layers (`loadRetailStatusHud`, frames
  `retailStatusCarGaugeFrames`), at their canvas x like the life bar (OG-508), the fill clipped at fillLeft /
  the fill width (module-local, as the HealthBar / ArmorBar layers; the asset test checks the background and fill
  widths agree, 171).
- `cityWeaponButtonShown` no longer requires the Player on foot: the button, its icon and Ammo draw and take presses in
  a car. `cityWeaponButtonReleased` runs the driving handler's drops (CControlManager lock, cinematic, plus the
  GSBlockingTutorial HUD lock the routing pass applies) and the same PlayerTest::switchWeapon(false).
- The +128 radio button is drawn (AnimatedButton::draw2d, animations 42 / 43 rastered with the weapon button frames,
  left-anchored) whenever it is visible.

Smoke evidence: the `OG-506:` line (after `OG-502:`) counts enterCar's driving and exitCar's walking calls, the other
PlayerTest walking calls, the frame sync's switches without a PlayerTest call, the HUD passes whose IHud is not the
CityPlayback car's occupancy (inside the native PlayerTest's door sequence: the entry before case 5's enterCar and the
exit before finishedStopDriving's exitCar; otherwise: the one pass between CityPlayback seating the car and the door
feed's first step, and a cinematic that clears the occupancy while the PlayerTest is still seated), and the HUD passes
that drew the CarBar (with its last fill left), the driving weapon button and the radio button. The `OG-497:` line counts weapon button
presses "in a car" (was "seated (driving HUD: open item)").

Open items:

- OG-525 draws and routes the driving IHud's accelerate / brake (+60 / +64), exit (+96) and attack (+100) buttons, the
  ToggleButton +0x68 and Radio +0x6c ("OG-525" below). Still open: the attack button's gun drive-by (Vehicle::shoot
  0x310909's tail after 0x310962; reachable with a gun current while seated, each press / hold an unbound call in
  CityRender::missionUnboundCalls) and the radio button's press (SideMissionManager).
- CDrivingControlHandler::onEvent's Race::getState() == 1 drop of the weapon button (the race countdown) is not
  modelled: CityRender's race keeps no Race state word. (Review: CityRender has no window where the original's Race is
  in state 1 either: script 33's StartRace 102, whose Race::ready starts the 3 s countdown, is read as the race intro's
  terminator and its countdown is not played, so the race runs from the intro's end. A weapon switch in a car during
  the original's countdown seconds is therefore part of that missing countdown, not a separate divergence.)
- AnalogStick::switchMode (0 / 2) stays CityRender's touch layout (Win32TouchInput::movement(occupied)), switched from
  the occupancy, not from CHudManager::driving / walking.
- The CarBar fill clip is module-local, as the other CityRender gauges (HUD.md "Clip rectangle in the renderer").

## OG-525: CityRender's driving controls

CityRender runs CHudManager::update 0x324399's routing pass (`retailHudRouteTouches`, the retail session's code) over the
driving IHud's +60, +64, +96, +100, +0x68 and +0x6c elements once per frame (`cityDrivingHudRouting`, before the frame's
GS3DStuff::update, as Application::_Update orders them): first the Radio +0x54 bit 0 from the toggle (0x3243aa,
`RetailHud::updateRadioFlags`), then, unless CHudManager::lock holds, each element's processTouch / processTouchRelease /
blink timer and wasInRegionLastFrame through `CityHudInput`, which now reads the Win32-patched TouchScreenBase during the
pass (its touch queries are RetailControlHudInput's) and hands EvVirtualButton raises to the CityRender player's
CDrivingControlHandler and Radio swipes to RadioPlayback (CONTROLS.md "Driving controls on the default Play path
(OG-525)"). The weapon button +0xbc keeps its OG-497 path and the radio button +128 is not routed.

presentCity draws the six elements in resetElements order: the four VirtualButtons (HudElement::draw2d 0x3288a1: the hand
tint while not pressed, the blink tint), then, between +0xbc and +0xb8, ToggleButton::draw2d 0x32c328 (frame 145 on, 147
off) and Radio::draw2d 0x32a7e1 (frame 144 and the station animation 26 + SoundManager +0x34, or the off frame 146).
Their frames are rastered with the weapon button's (`weaponHudFrames`, origin 0: `retailHudLegacy480Shift` gives 0 for
these slots; CityRender neither routes nor draws them under the legacy diagnostic).

CityRender's radio start on entry now honours Vehicle +344 bit 23 (`cityVehicleRadioOn`, Vehicle::onCameraEnter
0x30a379's test): a car whose radio the toggle switched off stays silent at the next entry.

Smoke evidence: `--driving-controls-smoke-test` (script 19 checkpoint) prints the elements' regions, the pedal, toggle,
swipe, attack and exit results and the `OG-525:` counter line before and after.

### OG-527: the car button (button 2) rows

CDrivingControlHandler::onEvent's car branch (button 2, Released only: `cmp r3, #2` at 0x32dce2) is
`RetailDrivingControlHandler`'s, statement for statement (port/build/reviews/OG-527/arm): `ldrb [vehicle, #510]` nonzero
returns (0x32dcee); else the left door (+316) vt+0xb8 getAbsolutePosition and LevelObject::canGoToPoint 0x318be5
(0x32dd0e) give CameraManager::updateUpVector(0) and PlayerTest::stopDriving(6, true) (0x32dd2a); else the right door
(+320, 0x32e176) gives updateUpVector(0) and stopDriving(6, false) (0x32e190); else the no-door exit 0x32e20c..0x32e2f2
(stopDriving(7, true), the sidewalk GetRandomDestination, no updateUpVector). OG-527 makes the two Vehicle reads
free functions over a native RetailVehicle (`retailDrivingExitBlocked`, `retailDrivingDoorCanExit`,
world_host_controls_drive.h) that the world session's K26 rows run and a host holding the driven RetailVehicle can bind
directly. world_host_controls_drive_test replays every +510 / left / right combination through the native handler
against the original rows (+510 set natively, any nonzero byte blocking).

#### OG-604: the car button on CityRender

cityDrivingButtonRaise raises the exit button's events (button 2) into CityRender's RetailDrivingControlHandler like
every other driving element, and its RetailControlHost rows (vulkan.cpp CityDrivingControls) are bound:

- vehicleExitBlocked / vehicleCanExit: `retailDrivingExitBlocked` / `retailDrivingDoorCanExit` over the car's
  CityVehiclePhysics::vehicle(). The doors are Vehicle +316 / +320 (`retailDrivingDoorNode`): the pooled words, or for
  CityRender's unpooled car Vehicle::Load's `getSceneNodeFromUID("dummy_door_front_left-node" / "..._right-node")`
  (0x3101de / 0x3101ee, stored at 0x3101e8 / 0x3101f8), which RetailVehicle::loadDoorNodes stores (OG-610:
  CityVehiclePhysics::loadScene runs it at Load's position). stepVehiclePhysics reports a car model without either dummy when its Vehicle is made (doorlessVehicleLoads).
- cameraUpdateUpVector: the city CameraManager's updateUpVector.
- stopDriving(6, left) (`cityCarButtonStopDriving`): above 18 km/h (PlayerTest::stopDriving 0x3047f6) the original
  jumps out (+372 9); since OG-608 CityRender runs that jump-out too (see "OG-608" below; before it the press was
  refused and counted). Otherwise, with the player car clips,
  the native PlayerTest's stopDriving(6, left) and the CControlManager lock; Character::positionInVehicle(left) is
  CityVehiclePose::buttonExitSide, which Vehicle::getNearestDoorDummy answers. The next PlayerTest::Update's case 6
  (immobilize, goToSide, openDoorFromInside) sets scriptedVehicleExit, and drive()'s exit animation leaves the seat on
  that door (gear 1 and the lights off, as for ActorGetOut). Without the clips there is no native PlayerTest: drive()'s
  exit animation on that door starts in the same frame; the IHud follows the occupancy (cityHudFrameSync) and the
  camera is the stand-in exit's, as for every no-clips seat change.
- exitVehicleToSidewalk (`cityCarButtonExitToSidewalk`, both doors blocked, 0x32e20c..0x32e2ee): stopDriving(7, true)
  (with the clips the native one, whose Vehicle::stopDriving leaves the seat at once; without them the occupancy, gear
  1, lights off), the sidewalk PhysicAttributes::GetRandomDestination from the car's position, SetPosition, the up
  alignment, PhysicAttributes::Init, GetHeight(destination, 0, false), SetPosition, _SetTarget(NULL, true) and
  Character::goToIdle. The statements mirror the K25 RetailWorldControlsFoot::exitVehicleToSidewalk body (CityRender
  has no RetailPlayerObject). OG-607 factored the two together: CityRender now runs that one body
  (`retailCarButtonExitToSidewalk`) over `CitySidewalkExitHost` (section "OG-607" below).

CityPlayback::drive's stand-in exit (`interact` below 90 cm/s, the +-210 cm side ground test, the same frame) is gone
from CityRender (`carButtonOnHandler`); its `!airborne && scriptedVehicleExit` exit stays. On Windows, E and gamepad A
while the exit button is shown are a tap on it: a left-button touch posted at its centre before the frame's routing
pass and lifted before the next (as the cop bribe's key tap). So the seat is left two frames after the press's frame
(Released, then PlayerTest case 6, then drive()). The smokes wait for it (at most 8 frames) and print the frames and
counters. Two harness steps follow from the original's gates:

- Script 30's exit press waits while the Cooper's Vehicle +510 is set. That byte is set for the two frames the car
  settles after the departure's MoveTo seat, and onEvent ignores the button then.
- Checkpoint 31's Randomizer pin moves to 0x3c9da71a, because the player leaves by the left door two frames later.
  OPENGANGSTAR_OG527_LEGACY_EXIT=1 restores 0x30291fdf.

Diagnostics: OPENGANGSTAR_OG527_LEGACY_EXIT=1 restores the stand-in byte for byte (E and the exit button's Released are
drive()'s `interact`, button 2 is not raised into the handler). OPENGANGSTAR_OG508_LEGACY_480=1 routes and draws no
driving element, so it keeps the stand-in too.

## Limitations

- **Only slots 2, 9 and 11 reach MenuManager.** The failure slots 4-6 and the skip button slot 3
  are still raster captions. The arrow's in-game timeline is not advanced (the menu runtime is
  not updated in game), and the MenuManager +0x84/+0x88 values that the Dialog command sets when
  the text reaches the dialog bottom have no consumer here.
- **Route objectives without the Message box.** A route objective in slot 9 is drawn without the
  OBJECTIVE frame, because message172 is not open for it.
- **Device font.** Glyph images and advances come from GDI (menu_font.cpp), not from the original's FreeType
  provider, so the text pixels are not the original's. The line height is the font file's (OG-714).
  Since OG-146 the face is the retail one. newmenu.swf names "Arial" (font 20) for every Texts
  field and page label, GROBOLDpro (font 187) for one button field, and "Times New Roman" (font 234)
  for the About list. Retail ships none of them but GROBOLDpro:
  TextStyles.gmap names `./font01.ttf` for all 14 styles. font01.ttf is GROBOLDpro, with the same
  EM, ascent and descent as font02.ttf and advances within 1/1000 EM. Its cmap covers every
  character of every non-Japanese `.glyph` set (dialog, objective, missiontitle, button, title
  and the rest). The provider therefore draws every font name (OG-714) with GROBOLDpro (font02.ttf, the superset it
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
- **External component `draw2d` methods are unported.** (OG-695 ported RetroEffect.) RetroEffect and the other `external` components
  above are this kind (OG-141b ported Cash and Reward) (OG-189 ported AnimatedButton +184 / +188 and HitWarning). `retail_sprite` keeps its current approximate users. The MiniMap is ported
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
    not ported. OG-141b ported `Cash::draw2d` 0x327be9 and `Cash::drawCash` 0x327a71
    (`RetailHudCash::draw2d`), so only the Revive draw itself remains. Production draws no Revive.
- **Clip rectangle in the renderer.** The clip rectangle is the one `PaintModule` applies. The session draws it as the
  original does (OG-666). CityRender's own rule (a module-local discard in `city.frag`) is described there too.
- **Vulkan HUD ignores s_global_transform (OG-337).** `presentCity` draws the HUD from its own `city_*`
  textures with `city.sampler` (LINEAR / REPEAT) at its own placements. It does not apply Init's
  (-0.375, -0.375) translation, and it does not use `RetailHud::draw(frame, spriteGlobals)`. Only the startup
  logo, the loading screen and the retail session go through the driver's 2D quad path (`retailDriverDraw2DImage`), which
  reproduces the translation and the GL_LINEAR filtering.
- **Fixed update rate.** The update cadence of `1000 / retailFrameRate` ms is the port's existing
  convention for AnimObject. It is not a measured Application update rate.

## OG-515: actor SMaterial word images (the retail session's sorted drawAll)

**The original.** SMaterial::operator< 0x29ef81 runs updateHashValue on both operands (GOT callee) and compares word0
(the hash cache: bits 28..31 hash the type, bits 24..27 are flags bits 1..4, bits 12..23 hash the four texture words'
bytes, bits 1..11 the other flags and the colours), then `type << 4 | flags & 0x1f`, then each texture word (only "below" decides), then memcmp from +0x28
(0x2c bytes when flags bit 2, else 0x30). The texture words are ITexture pointers, so both the hash and the texture
compare follow heap addresses. collada::CMaterial::get 0x2a2625 (called by CColladaMeshSceneNode::OnRegisterSceneNode
0x2a2b1a and CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6278 before each registration) would re-reference an
effect library image (CMaterial +0x18) into layer 0 when it differs (0x2a263a..0x2a2640: +0x58 |= 2), but with the
supplied data +0x18 is always NULL and get returns at 0x2a2630 without touching a word (OG-585, "OG-585" below). The
layer words are prepareMaterial 0x2a0905's SMaterial::setTexture(i, SImage +0x10) stores over the ctor's NULL (0x2a0984
/ 0x2a09da / 0x2a0ce2 / 0x2a0d26), then any later setTexture store; setTexture sets +0x58 bit 1 only when the word changes
(0x21d7fa compares, 0x21d7fe sets). ITextures are created by
CTextureManager::getTexture 0x2b8665 / addTexture 0x2b8279, which CResFileManager::updateExternalResources 0x2adb90
calls for the whole image table of a BRES, in record order, when it loads; findTexture 0x2b852d answers an already
loaded name with the same ITexture. SDefaultNodeEntry::operator< 0x29f205 compares getRenderVertexCount (vt+0x20) when
the materials are equal (operator!= 0x20e969 false); for every actor class that registers solid entries
(CColladaMeshSceneNode, collada::CSkinnedMeshSceneNode, CustomSkinnedMeshSceneNode: vtables 0x49cbf0 / 0x4a13b8 /
0x4ab390) it is CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd: getMeshBuffer(data - 1)'s getVertexCount
(CColladaMeshBuffer 0x2a1679, or a skin's CMeshBufferProxy 0x2a2035 forwarding to its source), the mesh's source stream
vertex count.

**The port.**

- `retailActorMaterialWords` (retail_actor_material.h): the SMaterial word image (RetailBatchMaterial) of an actor
  CMaterial: word0 / dirty / flags / colours from the live state, the type, the layer words (a setTexture store on any
  layer, layer 0 included since OG-599; else the decoded image name's identity; NULL for an unbound layer), dirty bit 1
  for a textured decoded layer 0 (prepareMaterial's setTexture(0, image), 0x21d7fe), the non-identity texture
  matrices, the SMaterial ctor's other words (the same derivation as the city CMaterials',
  retailCityMeshMaterialWords, without loadCityPart's flags and SetMaterialTypeCondition).
- `RetailSceneDrawAllHost::actorMaterialWords` (retail_scene_manager.h): drawAll's sorts ask it once per sort for every
  actor entry, then run the unchanged heapsorts (the default host throws: no texture identity owner).
- `RetailWorldSessionBoundary::actorMaterialWords`: the session's texture identities are retailBatchCityTextureIdentity's
  numbering (0x0A000000 + 0x40 * k: the compile stream's table, then the names past it). One identity per name (an
  actor image named as a city image is the city's identity, as findTexture). OG-535 moved the numbering into one owner,
  `RetailTextureIdentities` (below): image tables are numbered at their loads, not at a resource's first sort.
  A setTexture store is its RetailVideoDriverTextures record's name's identity. Vehicle::repair's car_texture /
  car_texture_damage stores are the sorted layer 0 of the repairMaterial node's material 0 (OG-599: CMaterial::get
  returns at 0x2a2630 because +0x18 is always NULL with the supplied data, so nothing overwrites the store; until
  OG-599 the port kept the decoded image's identity on layer 0).
- `RetailActorSceneRenderNode::renderVertexCount`: getRenderVertexCount 0x2a26cd (the mesh's positions; data 0 or past
  the buffers throws).

**Stand-ins (documented, not claimed as the device's order).** The identity values stand for heap addresses the port
cannot reproduce; the city's compile-table order is OG-144's stand-in already (BATCH_GRID.md). (Until OG-535 actor
resources were numbered in the order they first reach a sort and a missing image still got an identity; see "OG-535".)

**Evidence.**

- og515_drawall_sort.py (port/build/reviews/OG-515/oracle, a new script on the og118 emulator base): the original
  heapsort<SDefaultNodeEntry> 0x29f32d / heapsort<STransparentNodeEntry> 0x29f149 with operator< 0x29f205 / 0x29f005,
  SMaterial::operator!= / operator< / updateHashValue, under unicorn, over every native retail-session sort holding an
  actor entry (`OPENGANGSTAR_OG515_SORT_DUMP`, diagnostic only) of `--opening-smoke-test --retail-session`: 277 sorts
  (139 solid, 138 transparent, all mixed with city / batch SMaterials; 764 actor entries), the order and every SMaterial
  word after the sort, 0 mismatches.
- tests/retail_actor_material.cpp (`og515WordImage`, `og515Sort`), tests/retail_actor_scene_draw.cpp
  (`og515RenderVertexCount`).
- Pins (vulkan.cpp, retail session; `OPENGANGSTAR_OG515_UNSORTED_480=1` restores the OG-508 column;
  `OPENGANGSTAR_OG508_LEGACY_480=1` still restores b178's, whose 480-wide gate never sorts):

  | Frame | OG-508 (unsorted) | OG-515 (sorted) |
  | --- | --- | --- |
  | update 37 | 0x30dd29eac25ee998 | 0x298b58325522ed5c |
  | update 400 | 0x2992523fe2c1246a | 0x6925457854642cc6 |
  | natural actor 485 | 0xa7ced45b173a2f33 | 0x1fc8580173443b45 |
  | skin 597 | 0x664a713a30447a1e | 0x1ac9a11e02315772 |
  | Player 685 | 0xc0f92009a9480b62 | 0xa4895ce8b656b45f |
  | Player 686 | 0xdc47a110dffa6178 | 0xa52166cc06d12c9e |

  The updates, the frame count (369), the draw counts and the HUD MiniMap pin do not move: only the order of the draws
  inside a frame does. (OG-535 moved the Player 685 / 686 sorted pins: see "OG-535".)

## OG-535: one owner of the session's texture identities (CTextureManager model)

**The original** (listings in port/build/reviews/OG-535/arm). An SMaterial texture word is an ITexture pointer.
CTextureManager::getTexture 0x2b8665 asks findTexture 0x2b852d for the name (one ITexture per name: a loaded name returns
the same pointer); for a new name it opens the file through the file system (vt+0; none: "Could not open file of
texture" at ELL_WARNING, NULL returned, nothing added, 0x2b8766), decodes it with loadTextureFromFile 0x2b7d31 (no
image: "Could not load texture" at ELL_ERROR, NULL returned, nothing added, 0x2b8758) and keeps it with addTexture
0x2b8279. CResFileManager::updateExternalResources 0x2adb90 runs, when a BRES loads, over its whole image table in
record order: driver vt+0x58 getTexture(getFileDir(bres) + "/" + name) (0x2adce0), then, when that is NULL, vt+0x54
getTexture(name) (0x2add2c), storing the result (NULL included) in the record (0x2adc6e). So ITextures are allocated in load order and a
texture that does not open or decode stays NULL: prepareMaterial's SMaterial::setTexture(0, NULL) over the ctor's NULL
changes nothing (0x21d7fc: equal words, no store and no dirty bit 1), and CMaterial::get 0x2a2625 returns at 0x2a2630
because the effect +0x18 is NULL, so layer 0 stays NULL (OG-585: get never re-binds layer 0 with the supplied data).

**The port.** `RetailTextureIdentities` (world_host_boundary.h) is the one owner of every SMaterial texture word the
session builds: city mesh registrations (`retailCityMeshMaterialWords`), actor CMaterials (`actorMaterialWords`), the
sun glow's billboard SMaterial (`retailBillboardMaterialWords`, which held the raw RetailVideoDriverTextures index + 1
until OG-535) and setTexture stores (Vehicle::repair's car_texture / car_texture_damage: `storedTexture`, the driver
record's name's identity). The numbering stays retailBatchCityTextureIdentity's (0x0A000000 + 0x40 * k):

- the compile stream's table first (bound at load step 4; OG-144's stand-in, unchanged);
- then every other name in the process's texture load order (`cityTextureLoads`, city_assets.h): each decoded BRES
  (`loadCityScene`, CResFileManager::load) appends its image table's names in record order, and a video driver
  getTexture that loads (`RetailVideoDriverTextures`: sky, sun glow, trail, map, Vehicle::repair's textures) appends its
  name; the owner numbers the names it has not seen each time it is asked for an identity;
- a name whose file does not open or decode is NULL (a driver record of that name opens; otherwise
  `loadCityBresTexture` over the image's first owning BRES, the renderer's own rule);
- a name no load reported (a resource built in memory) is numbered when first asked for, its resource's whole image
  table first (`numberImageTable`).

`RetailVideoDriverTextures::getTexture` now returns NULL for a stream the decoder rejects ("Could not load texture
<name>: <message>" on stderr) instead of throwing.

**Stand-ins and gaps (documented).** The values still stand for heap addresses. The names are image names, not the
absolute paths findTexture compares (the renderer's texture map uses the same names). OG-583 applies the NULL rule to
the compile stream's own table as well (see "OG-583" below). The load order is process-wide, so a second session in one process numbers names in the order the
process loaded them. The original does not: quitting to the main menu frees every texture whose last holder (besides
CTextureManager) was an image record of a BRES the unload destroys, and the next session allocates it again in its
own load order (traced by OG-585, see "OG-585" below; the port's second session is a deviation listed there).
updateExternalResources has a third attempt, not ported: when both getTexture calls are NULL and its IReadFile argument is non-NULL, it asks that file for the name's embedded data (vt+0x18) and decodes it from a CMemoryReadFile through driver vt+0x5c (0x2add3a..0x2addc2). CResFileManager::load(const char*) 0x2aec78 (the load loadCityScene stands for) goes through get(const char*) 0x2aea69, which passes NULL there (0x2aec3c), so those loads never make it; get(IReadFile*, bool, bool) 0x2aea25 passes a stack IReadFile word there (0x2aea22) instead.

**What moved, against the original.** In `--opening-smoke-test --retail-session` the compile table holds 33 names and
the load order adds gloweffects, char_all, car_texture, car_interior, smoke, fire, backgroundTex, add-sun, add-glow,
lock, ... (15 numbered, 12 NULL). At OG-535 the list also began with low_city_01 and low_city_02 (17 numbered); OG-582
removed them, because only the `_low` scenes name them and the original never constructs those scenes (TEXTURES.md
"OG-582"). OG-515's first-sort numbering had car_interior (k 33), car_texture (34), char_all (35), gloweffects (36): the
order the resources first reached a sort. The original allocates them when their BRES load, so the effects'
gloweffects and the characters' char_all come before the cars' textures, which is what the load order gives. Only two
sorts change their order: the solid lists of the Player frames (updates 685 and 686), where actor entries textured
with char_all and with car_texture swap places (their layer-0 words, which updateHashValue also hashes into word0,
swapped order). The glow's word (raw 5 -> add-glow's identity) changes no order: the transparent sorts decide it by
layer and distance.

| Frame | OG-515 (`OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1`) | OG-535 |
| --- | --- | --- |
| Player 685 | 0xa4895ce8b656b45f | 0x515b8c30ebf62fdf |
| Player 686 | 0xa52166cc06d12c9e | 0x52a7854478d62da8 |

Every other pin (update 37, update 400, natural actor 485, skin 597, the HUD MiniMap, the OG-508 unsorted and the
legacy-480 columns) and every other smoke and matrix log is unchanged. `OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1`
(DIAGNOSTIC ONLY, `retailOg535FirstSortIdentities`) restores OG-515's numbering byte-identically: no load order, an
identity for every name, the glow's raw driver words. Tests: tests/world_host_boundary.cpp `textureIdentities`.

### OG-583: the NULL rule in the compile stream's table

**The original** (listings in port/build/reviews/OG-583/arm). Retail keeps no texture table for the compile. The load
step 4 compile renders each registered city node. CColladaMeshSceneNode::render 0x2a2f5d takes the buffer's CMaterial
(+0x160[i]), calls it through the GOT (CMaterial::get, BATCH_GRID.md), passes the result to driver vt+0x44 setMaterial
(0x2a3044..0x2a3034), then calls vt+0xe4 drawMeshBuffer. CMaterial::get 0x2a2625 copies nothing with the supplied
data: its effect library image (+0x18) is always NULL, so it returns this+0x20 at 0x2a2630 and leaves SMaterial layer 0
(CMaterial+0x28, which is SMaterial+0x08) as it is (OG-585, "OG-585" below). Layer 0 holds what prepareMaterial
0x2a0905 stored with SMaterial::setTexture(0, SImage +0x10) (0x2a0984, 0x2a0d26): the image record's pointer, which
updateExternalResources 0x2adb90 stored at the BRES load (0x2adc6e), NULL included. setTexture of NULL over the ctor's
NULL word is a no-op (0x21d7fa compares, 0x21d7fc returns): no store and no dirty bit 1. A NULL texture therefore
stays NULL in the compiled SMaterial. The compile treats a NULL word like any other pointer: SMaterial::matches
0x2b6485 compares the texture words +0x08 / +0x10 / +0x18 / +0x20 with a plain cmp (0x2b6540..0x2b6560), and
operator< 0x29ef81 compares them unsigned (0x29efc4..0x29efd2). getTexture 0x2b8665 added no ITexture for the NULL
result (0x2b8766, 0x2b8758). So a NULL texture takes no index.

**The port.** `retailBatchCompileTextureIdentity` (retail_batch_grid.h) numbers the compile stream's table. A name
whose BRES load got NULL takes no slot: its word is 0 and it goes into `RetailBatchCityStream::nullTextures`. Other
names take the next slot (0x0A000000 + 0x40 * k, OG-144's first-use stand-in for pointer order). The getTexture
result comes from `cityBresTextureLoaded` (city_assets.h). Each decoded BRES records it, through `loadCityScene`, for
each image no earlier BRES named, using loadCityBresTexture over that BRES, the rule the renderer uses.
`RetailTextureIdentities` reads the same record in `opens`, and `bindCompileStream` takes the compile's
`nullTextures` as NULL names. Both owners therefore apply one getTexture result per name. A name that no BRES load
named, such as a CityAssets built in memory in a test, has no result and is numbered as before. Gap (documented): the
first BRES's result stays for the name. Retail added nothing for a NULL result, so a later getTexture of the name (a
later BRES load, which also tries its own directory, or a driver load) asks again; the port does not.
`OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1` also numbers every compile name, and `retailOg535FirstSortIdentities`
moved to retail_batch_grid.h for that reason.

**What moved.** Nothing, with the retail assets. All 33 compile names load: each is a file at the asset root and
decodes. The one city image that does not open, light_parking.tga, is not a compile name. The compile table, the
batch grid, every pin, smoke and matrix log are unchanged. Tests: tests/retail_batch_grid.cpp `compileTextureNullRule`,
the retail assets run's OG-583 check, and tests/world_host_boundary.cpp `textureIdentities`.

## OG-522: script tutorials on the in-game Menus::Tutorial (menu side)

The original shows a script tutorial as a MenuFX state, not a HUD caption. Script::executeCommand case 47
ShowTutorial 0x33abb8 (after the ScriptManager +0x4e "Show Tutorials" test) runs MenuManager::setTutorialIds(command
+8, command +4) and getState("Tutorial") -> MenuState::GetDepth. If that depth is non-zero it runs popAll(true), then
push("Tutorial", true). Case 48 HideTutorial 0x33ab78 runs popTo("Tutorial", true, true) while getDepth > 0. The push
runs Menus::Tutorial::Show 0x2ea435 (sound 213), GotFocus 0x2e9255 (widget 0x17 widgetTutorial shown, its listener)
and the title / body refresh. A press on widget 0x17 is MenuManager::consumeCursor: the menu takes the tap. The
"btnClose" release is Menus::Tutorial::Notify 0x2ea33d: pop(true), then sound 210. Menus::Tutorial has no Update
override (vt+0x1c is MenuState::Update 0x2e9511), so the tutorial has no timer and stays until btnClose or
HideTutorial.

The menu side is `retailMenuScriptShowTutorial` / `retailMenuScriptHideTutorial` / `retailMenuScriptTutorialDepth`
(menu_runtime_fx.h). They run over the MenuManager's +0xbc MenuFX, which is the in-game MenuRuntime CityRender draws
(`city.menu->menuManager()`). The MenuFX lookup is shared with the OG-401 achievement popup
(`retailMenuManagerFX`). Tests: tests/menu_runtime_fx.cpp `og522Rows`. CityRender still draws the raster captions:
`bindCityScriptTutorialMenu`, `cityScriptMenuDepth` and the caption flags in vulkan.cpp are not changed. The wiring is
a follow-up in port/build/reviews/OG-522/notes.md.

## OG-585: textures between sessions, and CMaterial::get's layer-0 sync

Listings in port/build/reviews/OG-585/arm (`llvm-objdump -d --mcpu=arm1136jf-s`, libsanangeles.so b322b642...).

**Session transitions (original).** Only three code paths reach the world's load and unload (`bl` scan,
arm/callers.txt; no data word holds their addresses, so there is no indirect call either): Menus::Map::Update
0x2ebb31, the confirmed quit to the main menu, calls GS3DStuff::unload 0x2de919 (0x2ebc2a) and then switches to
GSMainMenu. GSLoading::update 0x2e2c09, which runs a New Game or a Load Game from the menu, calls GS3DStuff::load
0x2dfb15 (0x2e2c64). Application::Quit 0x2d4cd1 calls GS3DStuff::tearDown 0x2df419 only when
the process exits (0x2d4d1c). So a session ends in unload, and the next one starts in load, in the same process and
with the same CTextureManager.

**What unload frees.** Among its steps, GS3DStuff::unload runs Map::clean (driver removeTexture of the map texture) and
the scene manager's removeAll plus CCustomSceneManager::clean. The scene nodes that die release their
CColladaDatabase handles:

- ~CColladaDatabase 0x295fbc drops the CResFile (0x295fd6).
- It then checks CResFileManager::s_Inst +0x18, the auto-unload byte. The ctor sets it to 1 (0x2ad43e). The
  construct* and get functions clear it only around their own temporary databases (for example 0x297e74 / 0x297e98)
  and then restore it. If the byte is set and the CResFile's refcount is now 1 (only the manager's map holds it),
  ~CColladaDatabase calls CResFileManager::unload(name, false) 0x2adabc (0x295ff6).
- unload(node, false) 0x2ad978 drops the CResFile when its refcount is at most 1 (0x2ad99a) and erases the map node.
- ~CResFile 0x2ae035 then calls CResFile::releaseTextures 0x2ad2fd (0x2ae046).
- releaseTextures walks the database's SImage table (+0x34 count, +0x38 records, 0x14 bytes each). For a local image
  (+0xc == 0) it drops the ITexture at +0x10 (0x2ad350). If the auto-unload byte is set and that ITexture's refcount is
  then 1, it calls the device's video driver's vt+0x7c, removeTexture (0x2ad414).
  - Only CTextureManager still holds a reference at that point: the grab from addTexture 0x2b8296.
  - removeTexture is CNullDriver::removeTexture 0x2c071d, the slot at vtable +0x7c of COpenGLESDriver 0x4a5268. It
    calls CTextureManager::removeTexture 0x2b7ee9, which finds the pointer in the array, drops it (0x2b7f3a; the last
    drop runs ~ITexture 0x2b87a1, which frees the object), moves the later entries down one place and stores count - 1.
  - A frame-list image (+0xc != 0) gets the same treatment for each frame texture (0x2ad38a..0x2ad3f0).

So a texture lives on into the next session when no dying BRES record holds it, or when something else still holds
it as its last dying record drops it: a live SMaterial store, or a record of a CResFile that the unload does not
destroy. Driver getTexture returns the pointer without a grab, and nothing calls removeTexture for a driver-only load.
These driver loads name no image record of any BRES in the supplied data (scan:
port/build/reviews/OG-585/review/logs/bres_image_names.log), so they survive: ./add-sun.tga, ./backgroundTex.tga (the
skybox), ./add-glow.tga and the trail texture. The other driver loads are BRES image names. findTexture keeps one
ITexture per name, whichever load came first, so the BRES rule above decides their fate: props_alpha.tga /
props_alpha_01.tga (45 / 16 BRES name them; loadCityPart's SetMaterialTypeCondition compares them with the city
materials' layer-0 words, which only matches because they are the records' ITexture), ./car_texture.tga (22 car BRES)
and ./car_texture_damage.tga (the two s_scrapyard_gameplay BRES; otherwise a driver-only load). The only game callers
of removeTexture are Map::clean / Map::setMap, MenuManager, ASprite and RetroEffect.

CTextureManager::removeAllTextures 0x2b7edd is reached only through CNullDriver::removeAllTextures 0x2c070d, the
virtual at vtable +0x80, and no game source calls it. CTextureManager::deleteAllTextures 0x2b7e91 is also reached from
CNullDriver::deleteAllTextures 0x2c0769, which only the CNullDriver / COpenGLESDriver destructors call (arm/callers.txt).
unloadAllTextures 0x2b7c49 (Application::Resume 0x2d4f36, after the GL context is lost) and reloadAllTextures 0x2b7f71 /
reloadTexture 0x2b7e65 (Application::GlobalResumingUpdate 0x2d4cb0) only call each ITexture's vt+0x30 / vt+0x2c. They keep
the objects and the array.

**Numbering.** CTextureManager keeps no number: the SMaterial word is the ITexture pointer. A released texture's next
ITexture is a new allocation made by the next session's getTexture (loadTextureFromFile 0x2b7d31), appended to the
array by addTexture 0x2b8279. Its address is the allocator's choice and can reuse freed memory. In the port's model
(identity order = allocation order) this means two things. A survivor keeps its identity. Every released texture is
numbered again, in the next session's own load order and after the survivors. So retail numbering restarts per session
for the textures unload released, and does not restart for the survivors.

**The port keeps one order (OG-598, OG-743).** `RetailTextureIdentities` belongs to the session
(RetailSessionBoundary). A new session numbers again from the compile table, but it reads `cityTextureLoads(0)`, the
process's first-ask order. `appendCityTextureLoad` (city_assets.cpp) keys that order by name and never removes a name.
So a second session in one process numbers its textures in the first session's order. Every session asks for the same
textures in the same order while it loads, so this is also the order that a fresh process has. TEXTURES.md "OG-598" has the
evidence and the reasons.

**CMaterial::get 0x2a2625 (the OG-583 review's edge).** get reads CMaterial +0x18, an effect library image. When that is
NULL it returns this + 0x20 at once (0x2a2630) and touches neither +0x28 (SMaterial layer 0) nor +0x78 (SMaterial
+0x58, the dirty mask). The ctor stores NULL there (0x29d2ee). prepareMaterial 0x2a0905 stores NULL again on its plain
path (0x2a0942). It sets +0x18 only on the effect-profile path, for a sampler whose SImage has +0xc == 1: there it
calls IRootSceneNode::getLibraryImage 0x2a07c5 (0x2a0db0..0x2a0dc2), then setTexture(i, image +0x18) and a grab. Every
other sampler takes SMaterial::setTexture(i, SImage +0x10) instead (0x2a0d26, and 0x2a0984 / 0x2a09da on the plain
path). All 730 SImage records of the 359 BRES files in the supplied data have +0xc == 0 (scan in
port/build/reviews/OG-585/logs/simage_scan.log, the same records `rejectCityImageFileList` checks at load). So with
retail assets, get always takes the early return:

- +0x28 holds whatever the last SMaterial::setTexture(0, ...) on CMaterial +0x20 stored. That is first prepareMaterial's
  base image, then any later store (Vehicle::repair / Update's car_texture / car_texture_damage).
- +0x78 keeps setTexture's bit 1 (0x21d7fe..0x21d804) until SMaterial::updateHashValue 0x20e879 clears bits 0..2
  (0x20e94a..0x20e94e; operator< runs it in every sort). Only a store that changed the word sets the bit (0x21d7fa
  compares). So a textured layer 0 has bit 1 from prepareMaterial, a NULL image over the ctor's NULL has none, and get
  never sets it again.
- In the case the supplied data never reaches (+0x18 non-NULL, the image's ITexture NULL, after a store X != NULL):
  the compare at 0x2a2636 differs, so +0x78 |= 2 (0x2a263a..0x2a2640). Nothing is grabbed (r5 NULL, 0x2a2642), X is
  dropped (0x2a265a..0x2a2666) and +0x28 = NULL (0x2a2668). The next get finds NULL == NULL and returns at 0x2a2638.

At OG-585 the port's `retailActorMaterialWords` (retail_actor_material.cpp) treated every non-empty decoded layer-0
name as an effect image. It always answered that image's identity and ignored a setTexture store on layer 0. In the
original the store stays. A damaged car's body (setTexture(0, car_texture_damage)) therefore sorts with
car_texture_damage's ITexture in the original. OG-599 (FU-2) fixed the port: a setTexture store on layer 0 now stays,
so the damaged body sorts with car_texture_damage's identity (ACTOR_MATERIAL.md "OG-599"). BATCH_GRID.md and
MATERIAL_RENDERERS.md were corrected with it. OG-600 (FU-3) corrected the same assumption in the "OG-515", "OG-535" and
"OG-583" sections above and in the retail_batch_grid.h / .cpp comments: the bit 1 of every textured material comes
from prepareMaterial's setTexture, not from get.

## OG-607: CityRender's no-door exit runs the shared K25 body

`cityCarButtonExitToSidewalk` (vulkan.cpp) no longer mirrors the statements of CDrivingControlHandler::onEvent's
no-door exit 0x32e20c..0x32e2ee. It builds a `CitySidewalkExitHost` (a `RetailCarButtonSidewalkExitHost`,
world_host_controls_foot.h) over the CityRender player and the CityPlayback car, and calls
`retailCarButtonExitToSidewalk`, the one body the world session's RetailWorldControlsFoot::exitVehicleToSidewalk also
runs. The statement list and order are that header's (llvm-objdump --mcpu=arm1136jf-s, re-read for this ticket:
GetPlayer 0x32e20c, stopDriving(7, 1) 0x32e216, the SIDEWALK ldrh 0x32e226, the +8 vt+0x30 0x32e22e,
GetRandomDestination 0x32e248, SetPosition 0x32e256, the rotation 0x32e276..0x32e2aa, the triangle ldrh 0x32e2ae,
GetPosition 0x32e2bc, Init 0x32e2c6, GetHeight 0x32e2d2, SetPosition 0x32e2e0, _SetTarget 0x32e2e8, goToIdle 0x32e2ee).
This replaces the HUD "OG-604" bullet's "factoring the two together is a follow-up".

| Host method | CityRender answer |
|---|---|
| stopDriving(7, true) | with the clips the native PlayerTest's (CityPlayerCarHost::teleporting), then the door feed on foot; without them the occupancy, gear 1, lights off (any other state throws) |
| sidewalkMaterial | `CityPlayback::sidewalkMaterial(terrain)`: the heightmap navigation's LoadArrays SIDEWALK value |
| vehiclePosition | `CityVehiclePose::position` (the +8 Vehicle the token names) |
| randomDestination | `CityPlayback::randomDestination(terrain, material, triangle, position, minimum, maximum)`: RetailRandomPosition over the application lrand48 |
| setPosition, alignRotationToSceneUp, playerPosition, initPhysicAttributes | CityPlayerCarHost |
| physicHeight | `CityPlayback::playerPhysicHeight` |
| clearTarget | `CityPlayback::clearPlayerTarget` (OG-605 notify), then `cityPlayerClearTargetScene(city, true)` |
| goToIdle | `cityPlayerGoToIdleFrom` |

OG-604's `CityPlayback::sidewalkRandomDestination(terrain, position, material&, triangle&)` is split into those two
statements. The values and the lrand48 draws are the old ones. The only reorder: with no heightmap the material read
now throws first, naming MATERIAL_TYPE_SIDEWALK.

**Defect found and fixed (OG-604's path, never run before).** With the clips, stopDriving(7) leaves the seat through
PlayerTest::stopDriving itself (+372 = 7, flag 0x400 and the vehicle word clear). The door feed still stood at its
seated phase. So the next frame fed the exit press's stopDriving(6) on a player with no vehicle and threw
"original null dereference: PlayerTest::stopDriving (Character vehicle)". The host now puts the feed on foot after the
call (`RetailPlayerDoorFeed::respawned`, as after Respawn), and the next PlayerTest::Update's case 7 runs
finishedStopDriving 0x301df9.

**Smoke hook.** `OPENGANGSTAR_OG607_SIDEWALK_EXIT_SMOKE=1` with `--leave-car-smoke-test` (scripts 19, 20 and 33)
adds `citySidewalkExitSmoke` after the leave-car step:
- It calls the driving host's exitVehicleToSidewalk with the CityPlayback car's token. That is the call onEvent makes
  after both canGoToPoint tests fail. The step skips the door tests (a labelled harness shortcut: no smoke car stands
  between two walls).
- It checks that the seat is left at once, the player stands at a sidewalk point, and no-door exits is 1.
- It waits 30 frames on foot, places the player beside a door and presses enter once to re-seat them.
Default runs do not print it, and their output is unchanged (no smoke reaches the no-door exit otherwise).

Results:
- cp19, cp20 and cp33 with the hook: rc 0. The player leaves the seat in the call's frame and stands 1644 / 1644 /
  686 cm from the car. One press re-seats them 122 frames later.
- Mutation: without `teleporting = true` in the host's stopDriving the hook fails, "the no-door exit did not leave
  Script 19's seat at once" (the car stays occupied).

Open:
- PlayerTest::stopDriving's CControlManager::lock 0x3047c6 is on its common path (after Vehicle::stopDriving 0x3047ba).
  CityRender stores the lock word through CityPlayback's door actions and `cityCarButtonStopDriving`'s
  `controlLock()`, and the no-door exit (state 7, no door action) stores none. The smoke shows the controls unlocked
  in the exit's frame. This was the same before OG-607.
- After the final SetPosition the CityPlayback player's ground triangle is unset (the smoke prints "none"). GetHeight's
  selection is not kept across `setTeleportedPlayerPosition`.
- A smoke that blocks both doors for real (canGoToPoint false on each side) is still missing (OG-607 description; OG-609).

# OG-608: the car button's jump-out above 18 km/h

The car button's PlayerTest::stopDriving(6, left) 0x304701 above 18 km/h now jumps out, as the original does. This replaces
the OG-604 refusal (the stopDriving(6, left) item above and the removed "No jump-out from a moving car" limitation).

Original (ARM in `build/reviews/OG-608/arm`, `llvm-objdump --mcpu=arm1136jf-s`):
- stopDriving: GetSpeed (vt+0x58, 0x3047f6) `__aeabi_fcmpgt` 18.0f (0x41900000) at 0x3047fa; with state 6 (0x304804) the
  branch at 0x304856 calls Vehicle::openDoorFromInside(vehicle, 1) 0x30485a and stores +372 = 9 0x304864.
- updateCarInteraction case 9 (0x30449c..0x30457e): the left door dummy (Vehicle +316) getAbsolutePosition, Character::SetPosition
  0x3044c2; b2Body::SetXForm(GetPosition X / 100, Y / 100, 0.0f) 0x3044f6; outside a cinematic CameraManager::enterMode(0,
  player, 0.0, 1) 0x30463a and setTouchScreenInputs(0) 0x304644; openDoorFromInside(1) 0x30450e; facing = -GetRight
  (0x30451c, sign words flipped); setAnimation(7, Vehicle +312 doorAnimationScale, false, true, false) 0x304550;
  _SetTarget(0, !cinematic) 0x304568; CControlManager::exitCar(1) 0x304574; +372 = 10 0x30457e.
- Case 10: +372 = 11 once neither 7 nor 8 is current. Case 11: finishedStopDriving 0x301df9 (the unlock 0x301e9a).
- switchAnim 0x303bb9, jump table words 7 and 8 -> 0x303e76: alignRotationToSceneUp, +372 = 11 0x303ed0, setAnimation(-1)
  0x303eea, then the common tail 0x303cac (+0xf0 &= ~0x200).
- PlayerTest::Update: after updateAnim 0x30539a, isCurrentAnimation(-1) with health > 0 selects 164 (0x3053f6..0x305444);
  resetCollisions 0x30558c only once the animation is none of 13..16, 30..33, 7, 8. No call on the jump path changes the
  health: the landing does no damage.

CityRender (`vulkan.cpp` CityPlayerCarHost, `city_view.cpp` CityPlayback), over the shared RetailPlayer body:
- `cityCarButtonStopDriving` runs the native stopDriving for a press above 18 km/h too (`carButtonJumpOuts`), without
  `buttonExitSide` (case 9 uses the left door).
- openDoorFromInside for the jump branch (+372 still 0, flags240 0x400 clear) and for case 9 (+372 9) starts the left
  door's `car_exit_car` clip on the car (CityVehiclePose::jumpOutDoor, drawn by vehicleDoorFrame, advanced at
  doorAnimationScale) and plays sound 122. The clip's end plays the close sound 113 (Vehicle::onDoorClosed 0x3138d5).
- rotateSceneToVehicle keeps retailPlayerSceneRotationFromVehicle(GetRotation of the car's Vehicle scene) as a pose yaw.
  moveToDoor at +372 9 stands the player at the left door dummy, on the ground, with that yaw, and leaves CityRender's
  seat (gear 1, lights off). The car keeps its speed and coasts driverless.
- syncBodyToPosition is SetXForm on the player's CityCharacterBody. faceAwayFromVehicleRight is the Vehicle's GetRight,
  negated.
- setAnimation(7 / 8) and switchAnim's -1 also run on the player's Character clock (playerCombat). CityRender loads
  anim_ingame clips 7 "car_eject_low_left" and 8 "car_eject_low_right" for the Player (the names are checked).
- The clip's end in updatePlayerReaction runs the native switchAnim (CityPlayback::playerCarSwitchAnim), clears 0x200 and
  selects 164. The next update's case 11 runs finishedStopDriving. Its unlock also clears the playback's control word,
  which no door action ends on this path.
- While the clock holds 7 or 8, the player's collisions stay removed (cityCharacterCollisionsRemoved).
- The door feed's seated step does nothing during +372 9 / 10 / 11 (`RetailPlayerDoorFeed::step`). Before, it would have
  run stopDriving a second time.
- vehicleFields now reads entry/doorAnimationScale from the car's Vehicle tuning (Car record +112 / +120). Before, both were
  1. Only the jump-out reads them.

Partial (documented stand-ins):
- Root motion: Character::updateAnimation 0x2f3489's +149 root delta into the body's velocity (0x2f3582..0x2f3658) is
  not ported for the player. `cityPlayerJumpOutRootMotion` moves the pose by the clip's whole Bip01-node displacement,
  split linearly by the cursor's progress, onto CityRender's ground. The draw removes the same linear root part. The
  collisions are removed while the clip plays, so no wall stops the player (as in the original, whose body is not
  filtered then).
- CityRender's seat is left at case 9's placement, in the press's own frame after drive(). The original's
  Vehicle::stopDriving setDriver(0) 0x3047ba runs at the press, so drive() applies the frame's input once more.
- In a level car (a SpawnPoint car opens its own door since OG-546) the door clip is CityRender's CityVehiclePose clip, not RetailVehicle::openDoorFromInside on the car's door animators
  (CityRender's player car draws its doors from the actor's door clips). toggleInterior, enableSkinning and
  enableBackfaceCulling have no CityRender counterpart.
- Without the player car clips there is no native PlayerTest: a press above 18 km/h is refused and counted
  (`carButtonJumpOutsWithoutPlayerTest`, missionUnboundCalls).
- The thrown-out exit (+372 14, Character.cpp:2510 stopDriving(14)) shares syncBodyToPosition / faceAwayFromVehicleRight.
  It still has no CityRender caller.

Diagnostics:
- `OPENGANGSTAR_OG608_JUMP_OUT_SMOKE=1` with `--driving-controls-smoke-test` or `--leave-car-smoke-test` adds
  `cityJumpOutSmoke` at the smoke's end. It holds W past 30 km/h, releases it and taps E. It checks +372 0 10 11 0, the
  counters, clip 7 and the get-up, the unlock and the car moving on. Then it re-seats the player.
- The driving-controls smoke summary now ends "OG-608: N jump-outs above 18 km/h, M refused without the player car clips"
  in place of "N refused above 18 km/h".

# OG-614 (CityRender part): the player's PlayerTest::updateAnim runs Character::updateAnimation's shared body

Original (ARM in `build/reviews/OG-614c/arm`, `llvm-objdump --mcpu=arm1136jf-s`):
- GS3DStuff::update 0x2e078d calls PlayerTest::Update at 0x2e08a4. That is after the GameObjectManager list walk and
  before Vehicle::UpdatePhysic / b2World::Step (0x2e093c / 0x2e095a). After the fixed loop it zeroes the player's
  linear velocity (0x2e09b8). PlayerTest::UpdateSceneNode reads the body back at 0x2e0ad2.
- PlayerTest::Update 0x304ec9 calls PlayerTest::updateAnim at 0x30539a. Then come the GetHeight + +156 (+0xa0) height
  and the scene node's setPosition (0x3053bc..0x3053e2), and isCurrentAnimation(-1) (0x3053f6). Then `b 0x304fbe`
  (0x30541e) reaches CControlManager::update at 0x304fc2. So the animation step comes before the frame's presses.
- PlayerTest::updateAnim 0x303fe9 returns at once when +0x80 (Character +0x7c, the animation) is -1 (0x303ffa) or the
  +164 animator is NULL. Otherwise it calls Character::updateAnimation(this + 4) (0x304008). When that returns true,
  it calls switchAnim.
- Character::updateAnimation 0x2f3489 is the one body `retailCharacterUpdateAnimation` (retail_character.cpp, OG-614
  shared part, WORLD_LOAD.md). On the velocity path (advance > 0, +149 set, +150 clear, +180 present) it writes the
  body's linear velocity from the root's local displacement through the scene node's absolute matrix. It always sets
  +156 to the root's Z and the root's position to 0, 0, 0.
- PlayerTest::moveTo 0x302361 starts the run to a point with setAnim(getSpecificAnimation(188), loop true, force
  (+149) true, false, 1.0). So the walk to the car door moves by the run clip's root motion, not at a constant speed.

Port:
- `CityPlayerAnimationHost` (city_view.cpp) is CityRender's player as a `RetailCharacterAnimationHost`:
  - clock: `playerCombat.clock`.
  - +168 bound: the Player model has a `Bip01-node`.
  - root channel: the `Bip01-node` translation track of the clip CityRender plays for the animation
    (`combatClips`, which hold whole library tracks, OG-379). A clip without that track, or an animation without a
    clip, samples a constant channel at the standing root (see Partial).
  - animator: none (NULL; see below).
  - +180 present: the player's CityCharacterBody exists and is alive. Its collisions may be removed: stopDriving's
    +260 removes them and leaves +180.
  - absolute matrix: `actorTransform(actor, &pose)` in Irrlicht column-major order.
  - WakeUp: `wakeUp()`. Velocity: `setLinearVelocity`.
  - +156: `CityMeleeState::rootHeight156`. The root's setPosition: `CityMeleeState::rootPosition`.
- `CityPlayback::updatePlayerAnimation` is PlayerTest::updateAnim. vulkan.cpp's stepFrameVehicles runs it once per
  object pass, after prepareCharacterBodies and before the drive / world step. So, as in the original, the root
  velocity it writes is integrated by the same frame's physics, and PlayerTest::UpdateSceneNode
  (CityCharacterBodies::Entry::afterPhysics) moves the pose. `playerAnimationBeforeWorldStep` tells updatePlayerFight
  not to step the clock a second time. Unit tests leave it false and keep the old place.
- OG-614 review: in PlayerTest::Update the move-to block (CheckDestination 0x304f5a) and updateCarInteraction (0x3054b2,
  then `b 0x30536c` to the updateAnim block) come BEFORE updateAnim (0x30539a), not after it. CityRender's door feed
  (both of them) runs after the world step (the OG-140 / OG-297 placement), so it follows updatePlayerAnimation. Relative
  to the world steps the order is still the original's (door feed, updateAnim, world step); only the frame boundary sits
  elsewhere. That is why the jump-out's +372 reads "0 10 0": switchAnim's 11 is consumed by the same frame's door feed,
  where the original's next PlayerTest::Update consumes it. Moving the door feed before the world step is a separate
  ticket.
- OG-618: `CityPlayerAnimationHost::animationStoredDirection` answers Character +0x38 / +0x3c from
  `CityPlayback::playerFacing` (ResetPlayerTest, orientTowards and the car exit store it). No CityRender run reaches the
  +150 branch today (moveTo's run passes mirror false; PlayerTest::move is not ported). `testCityPlayerAnimationHost`
  pins it: clip 7 with +150 and facing (0.6, -0.8) gives 6.00749 / -8.00999 m/s at yaw 90 (the length counts dZ).
- updatePlayerReaction keeps updateAnim's `animation == -1` return (0x303ffa). It then runs the shared body. Its
  `true` result is the switchAnim of the clip's end, as before.
- No animator period. animationPose is NULL, so advanceRetailAnimation samples the root track at the clock's absolute
  time start + cursor % length. The animator's `time % period` (0x2af422) is never applied. Every bound clip lies
  inside its library track, so both give the same sample. `testCityPlayerAnimationHost` pins a looped clip past its end.
- The draw: a clip on the player's clock is drawn with the root as the last updateAnimation left it (0, 0, 0), and the
  scene node is raised by +156 (`cityPlayerClockSkeleton`). OG-608's clip-7 / 8 root removal and its linear stand-in
  `cityPlayerJumpOutRootMotion` now run only under the toggle. The jump-out moves by root velocity through the body
  (afterPhysics reads it back while 7 / 8 play with the collisions removed; `jumpOutRootTravelCm` counts it).
  The idle and the stick run (-1 on CityRender's clock, see Partial) are drawn as before.
- The moveTo run (OG-602): CityPlayerCarHost::setAnim(188, ...) on the door walk now puts the run clip on the
  player's clock with the moveTo's flags (`CityPlayback::playerMoveToRunAnimation`). The run moves by root motion
  through the body. The next setAnimation ends it: 165 at the door, the door clips, or PlayerTest::Stop's 212 when
  onTargetCancelled 0x301569 ends the walk (CityPlayerCarHost::stop). `runPlayerMoveTo`, the constant-speed step toward
  the target, runs only under the toggle.
- The root cache (Character +0x44..+0x4c). Character::setAnimation 0x2f1d91 does not write it, so a clip's first
  updateAnimation measures from the previous clip's last root sample. In the original that previous clip is the idle 165
  or the run, which play on the clock. CityRender plays them off the clock (its -1), so while the clock holds -1
  `cityPlayerOffClockRootCache` sets the cache to the root of the clip the pose draws, at the clock's integer time.
  Without it, the door walk's first frame measured from a stale sample: an 87 cm jump that took the player out of
  +312's range, so onTargetCancelled ended the walk (matrix cp31).
- Checkpoint 31's random-stream pin moved to Randomizer 0x32ac5d60, lrand48 0x11ab331e44d8 (from 0x35e92530 /
  0xb91d86800b0d, which the toggle brings back). The door walks reach their doors at other frames, so the spawns and AI
  traffic after them run at other frames.
- Frame order moved: the press frame's punch clip now starts one frame earlier, relative to the frame's presses. The
  OG-465 retry smoke check expects that: no frame with unknown12 clear after the punch clip (the toggle keeps the old
  check).
- The +16 sync (vulkan.cpp syncCityMissionCinematicState) now treats GSFailure's press frame up to the rewinding
  ScriptManager::update as GSFailure's. The scene's 15 / 16 are script commands, and that update rewinds before it
  runs any command, so the held scene cannot store +16 in that window. Before, a frame of the window with no retail
  update restarted the scene's section (0, 1, 2). The rewind then found +16 at 2 and skipped its bars-up span. death18
  reached that window once the door walk ran on root motion.

Partial:
- PlayerTest::move 0x3026b9, the stick run, is not ported. walk() keeps the constant-speed stick run, with the idle
  and run drawn from pose.walking / clipTimeMs while CityRender's clock holds -1. Porting it needs the start clips 179 / 0,
  the 188 loop, the per-move +0x90 speed and the 0x204 / 0x200 flags. city_collision_fight.cpp and city_items.cpp also
  pin walk()'s 3 m/s.
- A clip without a `Bip01-node` translation track samples the standing root (the clock's rootPosition, else the bind
  translation). This gives zero displacement, so there is no velocity, and +156 is the standing root's Z. Production
  library clips all have the track. Hand-built fixture clips need the fallback.
- A Player actor with no scene nodes (the unit fixtures' meleeTestOpening) has +168 unbound. The original would return
  true every frame. CityRender steps the clock alone there (labelled in updatePlayerReaction): unit fixtures only.

Toggle: `OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1` restores the earlier behaviour: the clock-only step in
updatePlayerFight, OG-608's linear jump-out stand-in, the constant-speed moveTo run and the old OG-465 check. Every
smoke of run226.sh and the matrix are byte-identical with it.

`OPENGANGSTAR_OG602_LEGACY_DOOR_FEED` stays. It is not redundant: it restores the door feed's frame position
(OG-602), which this toggle does not touch. OPENGANGSTAR_OG527_LEGACY_EXIT and OPENGANGSTAR_OG508_LEGACY_480 imply it,
and the explX smoke and the mL matrix depend on that.

Tests: tests/retail_player.cpp `testCityPlayerAnimationHost`. It uses a flat heightmap, a Player with a `Bip01-node`,
and clips 7 / 8 with linear root tracks. Clip 7 at rate 1 for 100 ms gives a 10 m/s velocity along the node's X; at
yaw 90 the velocity turns by 90 degrees. It also checks +156 = 5 and the root at 0, 0, 0. The world step then moves the
pose 100 cm with the collisions removed (jumpOutRootTravelCm). Clip 8, looped, gives switchAnim at its end, and its
root is sampled at start + cursor % length. Clip 7 started after a -1 frame measures from the idle's root (15 m/s).
Mutations: with afterPhysics' collisions-removed return back, the test fails with "the world step did not carry the
jump-out's root velocity into the pose (moved 0 cm)". Without the off-clock cache it fails with "the clock's -1 did
not keep the root cache at the idle's root".

# OG-623: CityRender's door feed runs in PlayerTest::Update's place (before updateAnim and the world step)

The OG-614 review found that CityRender's door feed (OG-140 / OG-297 placement) ran after drive()'s world step, so it
followed the frame's updateAnim (updatePlayerAnimation). The feed now runs where the original's PlayerTest::Update runs
it. ARM (llvm-objdump --mcpu=arm1136jf-s on libsanangeles.so, CFG reachability over the dumps;
port/build/reviews/OG-623/arm):
- GS3DStuff::update 0x2e078d: the list-1 Vehicle::Update loop (0x2e0816, vt+0x6c), the list-0 checkForDespawn walk, then
  PlayerTest::Update (0x2e08a4), then the physics loop (Vehicle::UpdatePhysic 0x2e093c, b2World::Step 0x2e095a). After
  it, checkVehicleProximity (0x2e0c00, only with flags240 & 0x400 clear, 0x2e0a1a, and +372 == 0, 0x2e0a2a), then
  checkPickableProximity 0x2e0a3c and ScriptManager::update 0x2e0a46. The step is not reachable without passing
  0x2e08a4. 0x2e0c00 is reachable from 0x2e095a, not the reverse; 0x2e0a46 is reachable from 0x2e0c00, not the reverse.
- PlayerTest::Update 0x304ec9, statement order (each pair: the second reachable from the first, never the reverse):
  CheckDestination 0x304f5a; the move-to block 0x3052d6..0x305354 (EvNPCVehicle raise 0x30531e, moveTo 0x3056ea,
  onTargetReached 0x3056f6, onTargetCancelled 0x305350); updateCarInteraction 0x3054b2 (+372 != 0) or
  finishedStopDriving 0x30549e, both `b 0x30536c`; updateAnim 0x30539a; then CControlManager::update 0x304fc2 (updateAnim's
  block ends `b 0x304fbe`). checkForWeaponReload 0x30510a and the lock block (_SetTarget 0x30523a) also precede
  updateAnim; PlayerTest::move (0x30545a, 0x3055a6) precedes it too.

CityRender's frame (vulkan.cpp, stepFrameVehicles), with the feed before the world step (CityPlayback::doorStepBeforeDrive):
1. The Vehicle part's reads of the seat and of getVehicle (seatedBeforeDrive for the pedals, playerVehicleHidden) are
   taken first: Vehicle::Update's list-1 loop precedes PlayerTest::Update.
2. prepareCharacterBodies (PlayerTest's body, which CheckDestination reads, exists from the PlayerTest constructor).
3. CityPlayback::stepPlayerDoorBeforeFeed: drive()'s door part. Past drive()'s gates it takes the car button's lock test
   as the frame started, advances the player's door clip (and ends it: endDoorAction, the close sound), then, with no door
   clip playing, reports the enter press (carEnterPressed). The door clip is the player's Character clip in the original,
   advanced by updateAnim after the dispatch; CityRender keeps it on the car's doorAction, and the feed's phase steps
   still follow its advance, as they followed drive() before.
4. The door feed (feedCityPlayerDoorAnimation): CheckDestination, RetailPlayer::updateMoveTo, the +372 dispatch, the phase
   steps (switchAnim), the enter press (CControlManager::update's handleEnterCarPressed -> initDriving).
5. updatePlayerAnimation (updateAnim: Character::updateAnimation, a Character-clock clip's switchAnim).
6. drive(): no door clip advance, no `interact` read; still returns while a door clip plays. The parked car's step on the
   press frame (carEnterPressed) stays.
7. The AI traffic and Character world steps.
8. checkCityVehicleProximity: GS3DStuff::checkVehicleProximity's +312 store at 0x2e0c00's place. The feed's own last
   store (RetailPlayerDoorFeed::frame's tail, which retail_player.cpp keeps for the legacy order) is given an observation
   that names the car exactly when +312 already holds it, so it leaves +312 as the last checkVehicleProximity left it.

What moved (default run against the OG-614c references):
- The jump-out above 18 km/h (OPENGANGSTAR_OG608_JUMP_OUT_SMOKE=1 runs, port/build/reviews/OG-623/logs/jump): "+372 after
  each frame" is now `0 10 11 0` (was `0 10 0`; the toggle keeps `0 10 0`) for script 19's driving-controls run and the
  leave-car runs of scripts 19, 20 and 33. switchAnim's 11 (clip 7's end, updatePlayerAnimation) now ends the frame, and
  the next PlayerTest::Update's dispatch runs finishedStopDriving, as in the original. leave33J: the car stopped 8 frames
  after the get-up (was 7).
- The exit press (CDrivingControlHandler stopDriving(6), event routing before the object pass): its case 6 dispatch now
  runs in the same frame's PlayerTest::Update, before drive(). Matrix cp19_leave: "the car button left the seat 1 frames
  after the press" (was 2); cp33_lost: the race is lost "2384 ms after the press" (was 2400, one 16 ms frame).
- The door walk (PlayerTest::moveTo's run 188): the run clip moveTo sets now takes its first updateAnimation in the same
  frame, as updateAnim follows the move-to block, and the player moves in that frame's world step (scratch traces,
  port/build/reviews/OG-623/logs/trace2). retry: the walk to the van starts moving one frame earlier and ends at the same
  frame 0.1 cm away, so OG-468's Respawn origin reads (-43549.1, -32923, 552.603) (was -32923.1, 552.602). cont (= matrix
  cp18): after the pier cinematic the walk's run now moves 16.7 cm in its first frame (the legacy run stood still in
  that frame), reaches the door one frame earlier at another yaw (-175.9, was -174.0), and orientTowards needs 8 turn
  frames before onTargetReached (was 4): case 1's door clip starts 3 frames later; with the rest of the run the smoke
  is 4 frames longer (3043 -> 3047 HUD passes, one more cinematic pass, one more pedestrian made). The other matrix
  cases with a car entry move the same way: the summary counts of frames, HUD passes, cinematic passes, AI traffic
  world steps, Character-only world frames, pedestrian bodies and spawns, cp36's ram speeds in the 4th decimal and its
  despawn count, cp25_2's frame counts. expl: the exit's seat is left one frame earlier (pass 1405, was 1406) and the
  next walk and entry follow one frame earlier, so the car explodes at another place (-62104.5, -15945.6) and the
  victims, the second SpawnPoint car (car 3, was 24) and the presented frames (one earlier) move.
- Checkpoint 31's random-stream pin moved to Randomizer 0x7e911cc9, lrand48 0xbf2bd79b5be1 (from 0x32ac5d60 /
  0x11ab331e44d8, which OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 brings back).

Toggle: OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER=1 keeps the feed after the world step, with drive()'s door clip advance and
press and the feed's own proximity store. Every smoke of run228.sh and the matrix are byte-identical with it (timing
lines aside). The older toggles imply it, so their outputs stay the pre-OG-623 ones:
- OPENGANGSTAR_OG602_LEGACY_DOOR_FEED=1: the pre-OG-602 door feed (enter at the press, no walk) after the world step.
- OPENGANGSTAR_OG527_LEGACY_EXIT=1 and OPENGANGSTAR_OG508_LEGACY_480=1 imply OG602's toggle, so the same (explX smoke,
  the mL matrix).
- OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1: its clip step runs after the world step (updatePlayerFight), so the feed stays
  after it too.

Not moved: stepFrameFight (the melee part of CControlManager::update, 0x304fc2) still runs after the world step, as
OG-614 left it. Only the car button's part of CControlManager::update (the feed's enter press) is in PlayerTest::Update's
place now. Queued as a follow-up.

Tests: tests/retail_player.cpp `testCityDoorStepBeforeFeed`: the door part's press, one door clip advance (drive() after it
does not advance again, the legacy drive() does), its end with the close sound, and the refusal without
doorStepBeforeDrive. Mutation: drive() advancing the clip even with doorStepBeforeDrive fails with "drive() advanced the
door clip a second time after the door part (elapsed 200)".

## OG-626: CControlManager::update's part in PlayerTest::Update's place

CityRender's object pass now runs, in this order:
1. The door feed (OG-623).
2. PlayerTest::Update's lock block 0x3051f0 (updatePlayerLock; OG-626 review: it precedes updateAnim in the original).
3. updatePlayerAnimation (updateAnim 0x30539a).
4. The CControlManager::update part, stepFrameControl: the punch, lock and weapon presses, the stick events, the on-foot or
   sniper handler's update and the reload.
5. drive() and the world steps (b2World::Step 0x2e095a).
6. The melee sounds and checkPickableProximity 0x2e0a3c (stepFrameAfterWorld).

This is PlayerTest::Update's order (0x30539a, then `b 0x304fbe` at 0x30541e, then 0x304fc2), called from GS3DStuff::update
0x2e08a4 before the physics loop. The ARM and the details are in COMBAT.md "OG-626". OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1
(and the toggles implying OG623's) keeps the part after the world step.

What moved (run230.sh smokes, the matrix against OG-623's r623m):
- No smoke moved. All 22 runs (28 logs) are identical to OG-623's review logs/smokes/new, apart from frame timing lines.
  Every pin held: opening 0xe42c482f7a1422bf, retail 0x298b58325522ed5c / 0x6925457854642cc6, Player 0x515b8c30ebf62fdf /
  0x52a7854478d62da8, UNSORTED_480 0x30dd29eac25ee998 / 0x2992523fe2c1246a, legacy 0x19f2e91478d27796 /
  0x34cf3e141d84bb0e, retry 207 cm, cp31 0x7e911cc9 / 0xbf2bd79b5be1. No pin is re-pinned.
- Matrix: 3 of 36 logs moved, all `.out`: cp25_2, cp26_3 and cp27_4. These are the cases that play the script 27 / 28
  Loco fights on foot. The fight's attacks and turns read the player's and the target's poses before the world step,
  as the original does (COMBAT.md "OG-626", logs/trace).
  - The fight lines: fight frames and vitals lost in "Verified Script 27's ..." and "Verified Script 28's ...". cp25_2
    script 28: 1050 frames / 120 lost, was 1107 / 156. cp26_3 script 27: 653 / 176, was 621 / 96. cp26_3 script 28: 1045 /
    132, was 1079 / 156. cp27_4 script 27: 660, was 615. cp27_4 script 28: 922 / 192, was 1104 / 252.
  - Also in those lines: the armed NPC shots (OG-422; cp26_3 script 27: 4, was 1), and the frame counts of the next
    phases (closing, title, intro, entry). Those phases start when the fight ends.
  - cp26_3 "Script 26 Cooper pursuit ... 19489.7 -> 19489.6 cm". The chase comes after the run's first fight (the lock
    on LocoGuard_00 in logs/trace), which now ends at another pose: the first difference is 0.01 cm at pass 595, after
    a buffered attack at pass 594.
  - cp26_3 "vitals before the shop" 404 -> 324. The script 27 fight's vitals carry into script 28.
  - The summary counts that follow from the frame counts: OG-480 cinematic passes and AI traffic steps, OG-482 title /
    FadeOut passes, OG-484 released-car checks, OG-485 Character-only world frames, OG-442 pedestrian bodies, OG-502 HUD
    passes, OG-477 cinematic SpawnPoint walks and fight frames.

Toggle: with OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER=1, every smoke is identical to OG-623's references (timing lines
aside), and the matrix (og626mT) is byte-identical to r623m (36/36). The legacy-480 matrix (og626mL: OG508_LEGACY_480 +
OG505_SCENE_BOUNDS) equals b229L (36/36, ^Presented ignored).

## OG-631: the clip stays at 0 for one pass before the on-foot reload

PlayerTest::Update runs Character::checkForWeaponReload (0x30510a) at the start of its on-foot path, before the lock
block and CControlManager::update, whose attack fires the shots (COMBAT.md OG-631). A shot that empties the clip is now
reloaded at the next pass, so the pass in between ends with the clip at 0. Before OG-631 CityRender reloaded right after
the attack, in the same pass. The ped smoke's OG-496 line now reports "lowest 0" (it reads the Weapon's clip after each
pass). The Ammo HUD reads the same Weapon, so it can show 0 for that pass; no smoke checks the drawn digits.
OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 restores the same-pass reload.

## OG-652: the session's spy gauge of script opcode 86

Script opcode 86 (drive badly, `Script::executeCommand` 0x33a3a8) shows its score on the CHudManager +0x98 SpyGauge.
`RetailWorldScriptUi`, the session's K38 script host part, threw for both of its HUD calls although their bodies were
ported in OG-242. It now routes them:

- `hudShowSpyGauge(show)`: `CHudManager::showSpyGauge` 0x323841, `RetailWorldHud::showSpyGauge`. The walking HUD's part
  0x325951 runs before the driving HUD's 0x322fa1. Each shows or hides the gauge (+8 bit 0) and sets or clears bit 25 of
  its own IHud +8 word.
- `hudSetSpyGauge(f)`: `Gauge::setPercentage` 0x327f91, `RetailHud::setSpyGaugePercentage`. +0x40 becomes
  `(int)(171.0f - 171.0f * f)`, so a full score is 0 and a score of 0 is 171.

The opcode never selects another background: none of its five HUD calls (0x33a446, 0x33c274, 0x33c534, 0x33c55e,
0x33c758) is `useDriveBadBGInSpyGauge` 0x323821. `Script::rewind` 0x3399f1 hides the gauge too (0x339a3e, when the score
is above 0) and clears the score. The gauge keeps the fill frame it has (141 after the constructor).

The retail script data uses the opcode twice in 106 scripts and 12450 records: script 0 record 113 (ProtectCar on
aCadillac_00 comes before it) and script 55 record 142 (WaitStolen on aHummer_00 comes before it).

Tests: `world_host_script_ui_assets` checks the flag words and fills that the original code stored
(tests/world_host_spy_gauge_original.inc). `world_host_npc_assets` (`driveBadly`) runs the two retail records through the
Script VM over the session's script host: first pass, damage, leaving the car, returning, and the end of the command.

## OG-666: the bars' clipped fill in the session

HealthBar, ArmorBar and CarBar draw their fill under an ASprite clip rectangle. The session threw as soon as one of them
was not full. It now draws them as the original does.

- **Who sets a clip.** There is no ASprite::SetClip: the fields +0x24 (left), +0x28 (top), +0x2c (width) and +0x30
  (height) are written directly. `Gauge::draw2d` 0x327ff9 is the only function outside ASprite's constructors that writes
  them: `(fillLeft, 0, fillRight, -1)` before the fill's PaintFrame, then `(0, 0, -1, -1)` again (0x32802a..0x328032).
  No other HUD, menu or script draw uses a clip.
- **`ASprite::PaintModule` 0x349e15.** The clip rectangle is `(x + left, y + top, x + width, y + height)`, where (x, y) is
  the module's own position and a negative width or height means the module's. The width counts from x, not from left.
  Flips do not change it.
- **`CNullDriver::clip` 0x2c0a85** (`retailDriverClip`, reached through `draw2DRectangle` 0x2c77c5). A quad wholly beyond
  one clip edge is not drawn. A touching one is kept without area. Otherwise the right, bottom, left and top edges are cut
  in this order, and the texture coordinate moves by the same share, in single precision. The four corner colours are not
  interpolated (the colour argument is NULL, 0x2c7886), so they stay on the cut quad's corners.
- **Order.** The cut is in the 2D coordinates, before `s_global_transform` and the projection. Its pixels follow the
  driver's pixel centre rule (OG-337).
- **An inverted clip** (right < left) can leave a reversed quad. The 2D material does not cull, so it is drawn.
  `draw2DRectangle` 0x2c47c9 now draws an inverted rectangle for the same reason. A cut that divides by a zero extent gives
  a coordinate that is not finite; drawing one with an area throws.
- **Fill levels.** A value of 0 (or one so small that the division gives 0) leaves a quad without area. A value above the
  maximum gives a negative `fillLeft`, which cuts nothing. A negative value rejects the quad.
- **CityRender** keeps its own rule: `city.frag` discards the fragments of the fill layer left of `fillLeft / fillWidth`.
  The layer has its own placement, without the -0.375 translation and the w / (w - 1) stretch (OG-337's limitation above).
  Both cut at the same column of the bar: on the 568 x 320 screen the first pixel centre inside the cut quad is always
  the edge's own column.

Tests: `retail_video_rect` compares the clip with original execution (tests/retail_sprite_clip_original.inc) and checks
the pixels of cut quads and of the three bars at several fill levels. `retail_sprite_paint` compares PaintModule's clip
rectangles. `retail_hud_assets` does the bars over huds.bsprite, vertices and pixels.

## OG-355: the skip button and the sniper / camera sight in the retail session

`ScriptManager::skipCutscene` 0x33d3f1 is `RetailWorldScriptManagerHost::skipCutscene`: nothing when +0x4d is set or
`isInCinematic` 0x33d04d (+0x10 in 1..6) is false; else `hideSkipButton` 0x33d195, `skipBlockingCommands` 0x33d035
(++ +0x14), +0x4d = 1 and `Mission::update(0)`. `COnFootControlHandler::onEvent` 0x32ed9a and
`CDrivingControlHandler::onEvent` 0x32db3e reach it from the released button (type 18) after sound 214. The scripts then
run through their blocking commands on the next `ScriptManager::update`, and `setState` 3 / 6 takes the count and +0x4d
back.

The handlers' ScriptManager +0x18 = 0 store after the call has no native write, because nothing can read it: the event is
raised by `ScriptManager::update`'s own `VirtualButton::update` (0x33f8ca), and `checkScreenPress` (0x33f8fa) stores +0x18
again before the scripts, its only readers, run.

`CControlManager::enterSniping` 0x32d299 shows the sight through the K11 `RetailWorldHud::sniping` (OG-277).
`FPSCamera::enter` calls it a second time when the 0.3 s camera transition ends, as in the original.

`PlayerTest::attack` 0x305a1d and `Vehicle::shoot` 0x310909 had a port (OG-276) that the session never bound, so every
attack stopped the session: fists, guns, the sniper rifle, the camera and the drive-by. The session now builds
`RetailWorldPlayerAttack` in load step 9 and binds both.

The fists need `Character::s_fistsCombatSequence`, which the Player's `Character::bindAnimation` 0x2f23fd fills with
`s_timelineController` (0x2f2542..0x2f2560). The session copies it from its animation globals to the combat globals in load
step 9. Without it `Character::punch` 0x2f710d played clip 0 and hit nobody after the first punch.

The press on the failure screen (`GSFailure::update` 0x2e20dd) starts a cutscene script with `Script::setState` 0x33922d
(0x2e22ce) outside `ScriptManager::update`, so the session binds its script host for that call. Every death, arrest or
failed mission stopped the session there.

Original behaviour that may look like a fault:

- A cinematic that starts while the player aims hides the sight and gives it back when it ends; it does not call
  `exitSniping`. The skip button does nothing in it, because `SniperControlHandler::onEvent` 0x32f391 returns while the
  controls are locked.
- The sight's sprite is authored for the 480 wide screen. A wider window shows the scene beside it.

The loaded-session tests are `skipCutscene`, `sniping` and `gunAttacks` in `tests/world_host_script_manager.cpp`.

## OG-695: the RetroEffect, the film over the prison

`RetailRetroEffect` (`retail_retro_effect.h`) is the rest of `RetroEffect` (CHudManager +132): the constructor's texture and
material 0x32aa98 (the destructor 0x32ab68 is the texture's ownership) and `draw2d` 0x32abe8 (thunk 0x32abd4). `RetailHud::retroEffectElement` keeps the
HudElement part and the visibility.

| Step of `draw2d` | Original | Port |
|---|---|---|
| Widget 29 `widgetRetroEffect` | hidden: `Hide(true)` when it is visible; visible: `Show()` when it is not | the same calls on `RetailMenuFX`; a NULL widget throws, the original reads NULL +0x10 |
| Jitter | x = `lrand48() % 4 - 2`, then y the same way: -2 to 1 | two draws from the application's stream, x first |
| Quad | (x, y) to (x + 854, y + 480), texture coordinates 0 to 854 / 256 and 0 to 480 / 256, white, repeated, linear | `retailDriver2DQuad` / `retailDriver2DDrawQuad` |
| Blending | material type 13, `TRANSPARENT_ADD_COLOR` 0x2cbfc4: `GL_SRC_ALPHA`, `GL_ONE` | destination + source x alpha, clamped at 255 |

The additive material survives `draw2DImage` because `set2DTexture` 0x2c6b58 and `set2DUseVertexAlpha` 0x2c6ac4 only select
the 2D alpha type when the texture or an alpha flag changes, and neither does. `RetailDriver2DMaterial` computes this.

`./effect.tga` stays out of `RetailVideoDriverTextures`, like the HUD atlas: a load there takes a number in the OG-535
load order and moves every later stand-in texture word, which reorders the Player frames 685 and 686 of
`--opening-smoke-test --retail-session` without evidence from the original.

The quad is 854 x 480 units on every screen. The logical screen of the default window is 569 x 320, so its top left part is
seen. A screen wider than 854 units or higher than 480 is not filled, as in the original. At x = 1 or y = 1 the first column
or row stays uncovered for that frame. The quad is drawn after the MiniMap and before the sniper sight and the rest of the
HUD, so the film covers the MiniMap and lies under the buttons.

`CHudManager::retroEffect` 0x3235fc has one caller, `PlayerTest::switchContext` 0x301a75: the film is on while the Player's
context is 1. Script opcode 110 selects context 1 (scripts 46 and 48 to 51, the prison), opcode 109 context 0 (script 47).
A saved game restores the context too.

CityRender never draws the film. It has no Player context (`playerContextWord()` is 0) and its script host's
`playerSwitchContext` throws, so scripts 46 to 51 stop there before the film matters.

## The 2D layers on the graphics device

OG-752, OG-755. The original draws the 3D scene and then every 2D layer with GL on one surface. So does the retail session now, with
Vulkan. Before, it read the scene back, painted the layers on the CPU and uploaded the result. The logo, the intro movie, the splash
and the main menu go the same way (MENUS.md "The pictures before the world").

**The path.** One frame's 2D is one list, `SessionUiDraws` (session_ui_draws.h), in the order of `Application::_Draw`
0x2d4fe1: loading screen, HUD with the map image and the retro effect, `StateMachine::draw2d`, the failure, ScriptManager
(fade, bars, texts, skip button), the menus. Two kinds of draw go into it:

- `RetailDriver2DQuad` (retail_sprite_globals.h): the driver's 2D quads (`draw2DImage` 0x2c5a91, `draw2DRectangle`, `drawQuads`
  0x2c5b3c) with the vertices, the world and texture matrices, the colours and the material that the port already computed.
  `RetailDriver2DTarget` lets the same drawing code record into the list or paint an `Image`.
- Triangles with an affine texture map: what the GameSWF render handler draws (menu_raster.cpp), with its masks.

`SessionUiRenderer` (session_ui_renderer.h, shaders/session_ui.*) draws the list. `SessionPicture` (vulkan.cpp) owns the
picture: `SessionFrameRenderer::record` draws the scene into it, `SessionUiRenderer::record` the list over it, and a copy to the
swapchain image follows, all in one submission. Nothing is read back.

**What is the original's.**

| | Original | Here |
| --- | --- | --- |
| order | one draw call after the other | the order of the list; draws are joined only when no state lies between them |
| blending | `glBlendFunc` of the material renderer | the same factors in the pipeline; the surface has no alpha, a destination alpha is 1 |
| projection | `buildProjectionMatrixOrtho` 0x2c4641 over the 569 x 320 device screen, viewport the whole surface | the same matrix product per corner, on the picture's size |
| filtering | GL_LINEAR, GL_REPEAT (`ITexture::ITexture` 0x2b81a5); GameSWF below | computed in the fragment shader from the texels, with full precision |
| clipping | `CNullDriver::clip` 0x2c0a85 cuts the quad | the same function, before the quad is recorded |
| GameSWF masks | stencil | stencil |

**GameSWF's filters.** `bitmap_info_ogl::layout` 0x3caa71 makes the ITexture of a bitmap that GameSWF made itself (glyphs, the
bitmaps inside the SWF) and sets it to GL_NEAREST. The exported bitmaps are other textures: `substitute_bitmap_character`
0x3b5cb5 gives them the texture of `SwfTextureLoader` 0x2e60e9 with `set_texture` 0x3ca15d. `layout` returns at once when a
texture is there, so they keep GL_LINEAR. The port drew all of them with GL_NEAREST before. `render_handler_irrlicht::draw_bitmap`
0x3cd750 puts the four corners of a glyph on whole pixels of the 480 x 320 stage (`(int(twips) + 10) / 20 * 20`); the port left
that out. Both show in every menu, by at most half a stage pixel.

**The size.** The picture has the size of the window's client area. The original's surface has the size of the display:
`nativeInit` 0x2d144c and `nativeResize` 0x2d1420 store it in sWindowWidth x sWindowHeight, and `setViewPort` 0x2c636d's
glViewport covers it. The projection is made from the device screen, which does not follow the surface, so any size shows
the same picture with more or fewer pixels. A window of another shape stretches it, as before. The HUD's touch regions and
the pointer stay in the device screen's coordinates; `Win32TouchInput` maps the client area onto them at every size.

**Textures.** The pixels of all 2D textures lie in one storage buffer. `Image::identity` tells the renderer whether it has
them. The buffer starts with 16 MB, grows when one frame needs more, and otherwise gives up what was drawn longest ago.

**The CPU rasteriser** (session_ui_reference.h) draws nothing in the game any more. It is needed for:

- `session_ui_renderer` (tests/session_ui_renderer.cpp), which compares the device with it draw kind by draw kind, and
  `session_ui_renderer_validation`, the same under `VK_LAYER_KHRONOS_validation`;
- `OPENGANGSTAR_UI_COMPARE=<n>` (automated runs only), which compares every layer of every n-th frame of a run
  (`SessionUiCompare`). It ends the run when a pixel lies outside the tolerance below;
- the tests of the retail 2D code (`retail_video_rect`, `retail_retro_effect`, `retail_loading_screen`, `startup_logo`, the
  menu tests), which pin its pixels without a graphics device;
- the smokes that compare two menu pictures (`MenuRuntime::draw`), and CityRender's texts (`MenuRuntime::drawTexts`) until
  CityRender goes.

**The tolerance** (`sessionUiCheck`). It is worked out for every pixel. Nothing outside it is let through.

- *Rounding.* Both sides store a byte after every draw and may round the same value to different sides: 1 step of 255. The next
  draw keeps a part of the difference below it: `1 - alpha` in a normal blend, nothing under an opaque draw, all of it under an
  additive one (`RetailRoundingSteps`). A GPU may also round the source's colour and alpha to bytes before it blends them, which is
  less than 1 step (the test measures 0.69 on a RTX 5070). An opaque draw, and the first transparent one over an exact pixel, may
  therefore be 1 step off, and only further transparent ones over it more.
- *Edges and texel borders.* A pixel whose centre lies within 1/128 pixel of a turned edge, or whose sample lies within 1/2048
  texel of a GL_NEAREST border, may fall on either side. The reference is then drawn again with these edges and borders moved
  just past the pixel in each direction, and the device's colour has to lie within what these pictures show. The edges of
  rectangles are not among them: they are decided exactly on both sides.

`session_ui_renderer` also draws lists with one fault each (blend, filter, half a pixel, half a texel, a clip, the order, a mask, a
colour, a draw left out) and fails when the comparison accepts one.
