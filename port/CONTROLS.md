# Original control layer (OG-125)

`retail_controls.h/.cpp` ports the original input layer as a renderer-independent
component:

- `CControlManager`;
- the three `IControlHandler`s;
- the touch controls that raise their events: `AnalogStick`, `Wheel`,
  `VirtualButton`, `ToggleButton` and `SlideControl`.

The original code exists in matched source (`games/gangstar-wch/src/game/input`,
`ui`, `vehicles/Wheel.cpp`). Each function is a literal port of the matched
original at the address in its comment, and the port keeps the single-precision
operand order (`/fp:strict`).

The retail session (`--retail-session`) runs on this component. OG-677 connected its keyboard, gamepad and camera
touches ("Keyboard and gamepad" below). CityRender, the default mode, has its own input path in `Win32TouchInput`.

## Structure

Events go through the canonical `RetailEventManager` (`retail_events.h`, the
original EventManager). It keeps the original ids, the payload layouts and the
deferred attach and detach rules. Handlers attach and detach exactly as the
original's `activate`/`deactivate` do. A handler switch that happens during a
dispatch therefore takes effect at the next `raise`, as in the original.

The touch controls read the original `TouchScreenBase`. This is the Win32-patched
matched source that the native build already compiles (`cmake/GameSources.cmake`;
`win32_touch.cpp` supplies the three operations that are ARM assembly in the
matched source). The port does not reimplement it.

Every call the original makes into another object is a `RetailControlHost` call at
its original call point. This covers PlayerTest, Character, Vehicle, CHudManager,
CameraManager, FPSCamera, ScriptManager, SoundManager, StateMachine and
MenuManager. Fields the original reads from those objects are host queries, and
fields it writes are host setters.

| Original | Address | Port |
| --- | --- | --- |
| CControlManager::CControlManager / ~ | 0x32d235 / 0x32d6f5 | `RetailControlManager` (constructor runs `init`; the destructor deletes on foot, then driving, then sniper) |
| CControlManager::init / lock / unlock / isLocked | 0x32d201 / 0x32d1bd / 0x32d445 / 0x32d1e9 | same names |
| CControlManager::update | 0x32d72d | `update` |
| CControlManager::enterCar / exitCar | 0x32d38d / 0x32d501 | same names |
| CControlManager::enterSniping / exitSniping | 0x32d299 / 0x32d45d | same names, with `s_sniperTutorial` / `s_cameraTutorial`; OG-504: in `RetailSnipingControls`, shared with CityRender's `CitySniperState` |
| CControlManager::enterCombat / exitCombat | 0x32d4cd / 0x32d1ed | same names |
| COnFootControlHandler::onEvent / onKeyboardEvent | 0x32ed5d / 0x32e835 | `RetailOnFootControlHandler` |
| COnFootControlHandler handle* (9), activate, deactivate, releaseKeyboardKeys, init | 0x32e589..0x32e7fd | same |
| CDrivingControlHandler::onEvent | 0x32da91 | `RetailDrivingControlHandler::onEvent` |
| CDrivingControlHandler activate / deactivate / releaseKeyboardKeys / disableAccelerometer / init | 0x32d98d / 0x32d9e5 / 0x32d8bd / 0x32d945 / 0x32da31 | same |
| SniperControlHandler::onEvent / onKeyboardEvent and handle* | 0x32f391 / 0x32f201, 0x32f0e9..0x32f18d | `RetailSniperControlHandler` (the file-static `fov` is the `fov` member, never reset) |
| AnalogStick ctor / reset / update / processTouch / processTouchRelease / switchMode | 0x326581 / 0x326431 / 0x326449 / 0x3268e1 / 0x326d3d / 0x326341 | `RetailAnalogStick` |
| Wheel ctor / update / processTouch / processTouchRelease | 0x32cbe1 / 0x32cba9 / 0x32cfcd / 0x32d131 | `RetailWheel` |
| VirtualButton ctor / update / processTouch / processTouchRelease | 0x32c4d1 / 0x32c475 / 0x32c729 / 0x32c68d | retail_hud.h `RetailHudVirtualButton` (OG-309: `RetailVirtualButton` derives from it and owns a `RetailControlHudInput`) |
| ToggleButton ctor / processTouch / processTouchRelease | 0x32c385 / 0x32c249 / 0x32c369 | retail_hud.h `RetailHudToggleButton` (bind a `RetailControlHudInput`) |
| SlideControl ctor / reset / update / processTouch / processTouchRelease | 0x32b1f5 / 0x32b1dd / 0x32b3e1 / 0x32b665 / 0x32b5ad | `RetailSlideControl` |

The touch controls derive from `RetailHudElement` (retail_hud.h), so they are the
HudElements that `retailHudRouteTouches` (CHudManager::update 0x324399) routes.
Two bindings close the CHudManager loop:

- `RetailControlHudScreen` gives that router the original TouchScreenBase
  queries: `getTouchIDInitiatedInRegion`, `getTouchIDInRegion` and
  `getTouchIDList`.
- `RetailControlCameraReceiver` is the default receiver. Its `processTouch(id)` is
  `CameraManager::processTouch` with `getTouchDisplacement(id)` and
  `getTouchPoint(id)` from the touch screen. Its `processTouchRelease` stores the
  decision (`lastRelease`) and the camera's stored touch point (`releasePoint`).
  `releasePoint` is the last point of the touch, so it is the release point that
  `tappedTarget` builds its ray from on a `tap`.

### Original outputs

- **Move vector.** `EvStickMove` (7) gives direction (radians, from
  `-atan2f(dx, dy)` or the axis constants) and magnitude (0..1, clamped at
  `stickRadius`). The on-foot handler calls `PlayerTest::move(direction,
  magnitude)` while +12 is set and the magnitude is above 0. `EvStickReleased`
  (8) calls `stopMoving(false)`, then `resumeAttacking` in combat. Keyboard
  movement sets `movementKeys[0..3]` (W, A, S, D; arrows 38, 37, 40, 39) to +12
  on a press, and on a release clears the key and calls `stopMoving(false)`.
- **Accelerate, brake and steer.**
  - Steering: `EvLeftRightStickMove` (9: the stick in Mode0, or the horizontal
    slide) and `EvWheelTurn` (14) call `Vehicle::turn(positive, amount)`.
  - Throttle: `EvUpDownStickMove` (11: the vertical slide or a Mode1 stick)
    calls `accelerate(amount)` when positive and `brake(amount)` otherwise.
  - Buttons: button 4 calls `accelerate(1.0f)` and button 5 calls
    `brake(1.0f)`, on every action including release and cancel.
  - Keyboard: the driving keys write Vehicle +984/+988/+992
    (`setVehicleControl`). The original assigns those writes inverted against the
    press (see the platform adaptation below).
  - Accelerometer (6), while +16 is set: low-pass filter, +992 steering and
    `updateUpVector(-tilt)`.
  - The release events 10, 12 and 15 have no receiver among the handlers.
- **Action events.** These are `EvVirtualButton` (13) with Pressed, Held,
  Released or Canceled and the button type:
  - VirtualButton raises Pressed on the first touched frame, then Held every
    frame. On release it raises Released when the touch is still in the region,
    otherwise Canceled.
  - The handlers act on button types 0 attack, 1 lock, 2 car, 3 shop, 4/5
    pedals, 6 weapon, 7 pause, 8 radio toggle, 9 next station, 10 exit sight and
    18 cutscene skip (only while locked or in a cinematic).
  - CControlManager::update raises button 0 Pressed and Released itself for the
    melee combo (unknown28[3], unknown44).
- **Camera touches.** A touch that no HUD element takes goes to the default
  receiver, which is `RetailControlCameraReceiver` (above).

## Evidence

`port/build/reviews/OG-125/og125_oracle.py` (with `og125_emu.py`, the OG-123
harness core) runs the retail ARM code of `libsanangeles.so` under unicorn.

**Original code that runs:**

- CControlManager, the three handlers, AnalogStick, Wheel, VirtualButton,
  ToggleButton, SlideControl and HudElement;
- the event constructors and destructors and `IEvent::getEventID`;
- the original `TouchScreenBase` (constructor, getID, touchBegan, touchMoved,
  touchEnded, update and the queries);
- the original `EventManager` (constructor, attach, detach, refresh, raise);
- the ASprite frame, frame-module and module getters over the real
  `huds.bsprite`.

**Stubs.** Every other function is a recording endpoint: PlayerTest, Vehicle,
CameraManager, the HUD, the sound and menu managers, and the soft-float and libm
leaves (IEEE single and double, with `sqrtf` and `atan2f` correctly rounded from
double).

**Recording.** A recorder receiver attached first to ids 0..15 records every
raised event. Effect calls are recorded with their register and stack arguments.
After each step, a snapshot records:

- CControlManager +0x14..+0x2e, the handler fields and the static `fov`;
- PlayerTest `movementKeys` (+0x17a..+0x17d) and `combatMode` (+0x164);
- Vehicle +984/+988/+992 and flags344 bit 23;
- the radio toggle (+0x40) and radio +0x54 bit 0;
- the minimap followed object (+0x44);
- ScriptManager `screenPressed` (+0x18);
- the tutorial statics;
- every touch control's flags, wasInRegionLastFrame (+40) and class fields.

`og125_gen.py` scripts the sequences and writes `tests/retail_controls_original.inc`
(numbers only). `tests/retail_controls.cpp` replays the same operations on the port
and the compiled TouchScreenBase:

- **Geometry.** The constructor results of all 10 controls built from the real
  sprite: flags, touch region bits, frame, radius, centres, slide limits and
  button types.
- **28 scenarios, 962 operations and 760 expected rows.** The rows are 233 events,
  255 external calls and 272 state snapshots, all equal:
  - AnalogStick in Mode2, Mode0 and Mode1, including the first-displacement
    filter, the clamp at the radius, the original `current.y - first.x` draw
    position and a hidden stick;
  - the direct invalid-id touch, which reaches the original printf;
  - the Wheel, the attack button released inside and cancelled outside its
    region, the car button, a hidden button, and the pedal buttons while
    driving;
  - the ToggleButton, which flips on every visible release;
  - both SlideControls;
  - on-foot keyboard movement, F attack and auto-fire;
  - every on-foot button type, and the locked and cinematic skip, with
    `screenPressed`;
  - the melee combo through `update` (flags240 bit 28), the 5000 ms combat
    timeout, and the ranged 250 ms and 500 ms rules;
  - enterCar/exitCar with the radio on and off and with and without the camera;
  - sniping: entry through the weapon 8 attack, keyboard zoom and aim, exit
    through button 10, the four `update` exit conditions and the tutorials;
  - every driving event and button, the door exits including the sidewalk
    fallback, the locked, cinematic and race guards, and the accelerometer with
    orientation 1 and `disableAccelerometer`.
- **The keyboard switch by execution.** There are 1,536 key events: every key
  code 0..255, pressed and released, in each handler. The original gives each
  key one of three classes:
  - no effect;
  - an effect of this layer (a recorded call or a state change);
  - development-only work: any other call, a crash, or a memory write outside
    the snapshot state. The check compares the whole image and heap before and
    after the event. For these the environment makes the original's globals
    non-null (`car` is a separate object with a driver, and `Lock::target`, the
    achievement manager and GameObjectManager are set), and it fills the
    player's vehicle with non-zero fields, so the development paths run and
    their writes show.

  The port reproduces every class. It reports development keys through
  `debugKey` and does not run them.

Native-only checks cover the following:

- a vehicle-less `enterCar` and a vehicle-less driving event throw, where the
  original dereferences NULL;
- the platform mapping;
- a camera tap routed through `retailHudRouteTouches`, whose `releasePoint` is
  the touch point;
- a touch inside the attack button, which reaches the button and not the camera.

Regenerate the fixtures with
`python port/build/reviews/OG-125/og125_gen.py port/tests/retail_controls_original.inc`.
The key sweep takes about 7 minutes.

## Platform adaptation (Win32)

The original's Win32 development build (`TouchScreenWin32::OnEvent`) used the left
mouse button as the finger and passed every Irrlicht key event through as
`EvKeyboard`. The port does the same where that gives a playable result. Where it
does not, keyboard and gamepad input become *fingers on the original controls*,
so every press still runs the original touch code: VirtualButton
Pressed/Held/Released, the AnalogStick and Wheel arithmetic, HudElement
visibility and CHudManager routing.

`RetailControlInput` is pure logic with no HWND, and the tests cover it.

OG-508: the touch points are in device-screen units, 569 x 320 at the 854 x 480 default (appOnTouch 0x2d2510's
`d2iz(x * 0.6666)`, HUD.md "Device screen"). The HUD regions are tested where the components are drawn, which is
their `RetailHudElement::touchRegion` on huds.bsprite's 568 canvas, 1:1 on that screen. The control targets above use
the same regions.

### Keyboard and gamepad

One table for the retail session (OG-677). `Win32TouchInput` queues the window's keys and merges the gamepads,
`RetailControlInput` maps them, and `ApplicationPlayInput` (application_input.h) applies the result before
`CHudManager::update`. CityRender uses the same keys and buttons, except where the last column says otherwise.

| Key | Gamepad | Where | Original input | CityRender |
| --- | --- | --- | --- | --- |
| W A S D, arrows | left stick | on foot | keys: `EvKeyboard`, raised in every frame the key is down (Win32's key repeat; `stickEnabled` is false during an attack). Stick: a finger on the AnalogStick, which walks or runs by its deflection | same |
| A D, Left Right | left stick | driving | the accelerometer reading (`EvAccelerometer`) when the options steer by tilt, else a finger on the stick, wheel or horizontal slide | same |
| W / S, Up / Down | RT / LT | driving | a finger on the accelerate / brake pedal, or on the vertical slide (a trigger's depth is the slide's) | same |
| E | A | on foot, driving | a finger on the car button (type 2), or on the shop button (type 3) when that is shown | same |
| F | Y | on foot, sights | `EvKeyboard 'F'`; with the sniper rifle or the camera in hand, a finger on the attack button, which opens the sight | same |
| F | Y | driving | a finger on the attack button | same |
| Q | X | on foot | the lock button's event (type 1; no retail HUD element raises it) | same |
| Tab | RB | on foot, driving | a finger on the weapon button (type 6) | same |
| W A S D, arrows, Q, E | right stick (turns only) | sights | keys: one `EvKeyboard` for each `WM_KEYDOWN`, repeats included: turn one step, zoom one step. Stick: the camera finger, which `FPSCamera` reads | same keys |
| X, Esc | LB, B | sights | a finger on the exit button (type 10) | X and LB only |
| Esc | B | a cinematic with its skip button | a finger on the skip button (type 18) | same |
| Esc | B | everywhere else | the Android Back key (OG-479, MENUS.md) | nothing in the game |
| Applications | Start | everywhere | the Android Menu key (OG-479) | nothing |
| R | D-pad up | driving | a finger on the radio toggle (type 8) | same |
| `[` `]` | D-pad left / right | driving | a finger that swipes 20 pixels across the Radio | same |
| Enter, Space | A | a caption, dialog or failure that waits for a touch | a finger on the caption's btnClose, else at the centre of the screen | the press of the screen that they wait for |
| arrows, Enter, Page Up / Down, Esc | D-pad, left stick, A, LB / RB, B | the menus | see "The menus by keyboard and gamepad" | same |
| Page Up / Down | D-pad up / down | a caption with more text than it shows | a finger that drags the text; the radio keeps R | none |
| right mouse button drag | right stick | on foot, driving | a second finger, which `CHudManager` hands to `CameraManager` | same effect |
| double right click | right stick click | on foot, driving | a double tap on the camera (`processTouchRelease` 0x333095) | recentres in a car |
| left mouse button | none | everywhere | the first finger: buttons, menus, camera, and a tap on a person to lock | same |

There is no map key: the map is the pause menu's first page, so Esc, B, Applications or Start open it.

Rules, each with a check in `tests/retail_controls.cpp` or `tests/win32_input.cpp`:

- **Held controls** (walk, steer, pedals, camera) let go while the game takes no input (a control lock, a cinematic, a
  menu, the arrest, the death) and go on afterwards if the key is still down. A direction held while the player gets
  into a car is the pedal or the steering there, and the other way round.
- **Presses** (car, attack, weapon, radio, back) need a key press made while the game takes input, and are one press
  each, however long the key stays down. Key repeat is ignored. A key that goes down and up between two frames counts;
  a pad is read once a frame.
- **A walk that the on-foot handler did not see end** (its event was dropped under a lock, a sight or the way into a
  car) is ended when it listens again. `CControlManager::lock` clears only the movement keys, as in the original.
- **The sight** opens after the walk has ended (one frame later for the keys, two for the stick), because the sniper
  handler takes no end of a walk. A mouse click on the attack button in the middle of a walk opens it at once, as a
  finger does in the original: the player then keeps the walk mode, without moving, until the sight is left.
- **A caption that slides in or out** has no button on the screen yet. Gamepad A does nothing then; it is not the car
  button, which would take the player out of the car.
- **Focus loss** lets every key and button go. A finger on a button slides off first, so the button is canceled and not
  released.
- **The return of the focus** starts with no finger, key or button down (OG-724): a click on the game's window only brings
  it back, and a key that is still held counts again after it was let go, or with Windows' next key repeat.
- **Two gamepads** are one: the buttons are added, and the stick or trigger that is out further counts. One that is
  unplugged takes only its own part away. An empty XInput slot is asked every two seconds.
- **The touch screen has eight slots.** `GSInGameMenu` and others clear it; a held control lands again.

The following are not forwarded:

- **The original driving keyboard.** It writes +984/+988/+992 on the inverted
  edge (a press of W/S clears +984, and a release of S sets it to −1), which
  leaves a car stuck in reverse.
- **The development keys** (digits, B C G H J L M P T U V Y Z and the F keys: spawns, cash, cameras).

Checks: `--session-keys-smoke-test --retail-session` (ctest `retail_session_keys`) plays the session by window key
messages and then by pad states. With `OPENGANGSTAR_OG677_SOAK=<seed>:<frames>` it plays random keys, pad states and mouse
fingers instead, and fails on any stop, or if anything stays held at the end.

**The pause over a caption.** `GSInGameMenu::ctor` 0x2e28de stores the MenuManager's depth and `update` 0x2e27ee leaves
the menu when the depth is back at it. In the original, a caption whose close button is down in the frame in which the
pause opens goes away after the depth was read: the menu closes at once, with its Map page still active under the game
and its Quit button at (66, 240), under the stick. In the port the Android Back and Menu keys wait while a confirm press
is on its way or a finger is on the caption's close button, so the pause opens after the caption is gone. No key is lost
by the wait. A caption that is closed after the pause has begun leaves the pause open (OG-750, STATE_MACHINE.md). The other
way round (OG-705), a confirm press does not land on the caption while a Back or Menu key is down: the pause opens over the
caption, which is still there after it.
The smoke test checks both.

### The menus by keyboard and gamepad

A Windows addition (OG-705). The original's menus take fingers only: its hardware keys are Back and Menu, which post
touches at fixed places. It has the parts of a focus, but no key moves one: `RenderFX::UpdateInput` 0x3efced, which finds
the nearest button in a direction, has no caller, and `MenuFX::SetMenu` 0x3ed3e1 gives a new menu a default focus only
under an input behaviour that the game does not use. What does work is the focus of a finger, `RenderFX::SetFocus`
0x3ef201, with its pictures in newmenu.swf.

`MenuKeyNavigation` (menu_navigation.h) moves that focus over the buttons that a finger could press at that moment, and a
press is a finger on the focused button. The animation, the sound, the conditions and the effect are therefore the
original's. The same class serves the main menu, every menu of the retail session, and CityRender's bribe, weapon shop and
car repair question (OG-717, below).

| Key | Gamepad | Effect |
| --- | --- | --- |
| arrows | D-pad, left stick | the nearest button in that direction, by `UpdateInput`'s rule; held: again after about half a second, then every 0.13 s |
| Left / Right | left / right | on a value or page between two arrows: the next value; on a volume slider: 10 % |
| Enter, Space | A | presses the button; on a volume slider: its mute button |
| Esc | B | Back. In a question: No. On the map: the quit question, as the original's Back key |
| Applications | Start | on the map: back to the game, as the original's Menu key; in a question: No |
| Page Up / Down | LB / RB | the previous / next page of the pause menu; on the map only the next one, the services |
| W A S D | right stick | moves the map, or drags a list or a long text |
| + / - | RT / LT | brings the map closer or takes it away |

- **The first key** only shows where the focus is (a page key and Back act at once). A question starts on No, the main menu
  on Continue, or on New Game without a save, and every other menu at its top left. The way back to a page finds the button
  that led away from it.
- **The picture.** Without a key the menu looks as in the original. A mouse button takes the focus away and the next key
  brings it back. Where newmenu.swf has no focus picture (the items of the shops, the volume sliders and mute buttons,
  "More Games!", the cross of a caption, the button of the page that is up) the port draws a green frame. Yes and No have it
  too: their focus pictures only swap red and green, which does not say which of the two is in focus.
- **Nothing is pressed by accident.** A key held since before a menu came up counts only after it was let go, also W A S D, the
  right stick and the triggers. Keys wait
  for the end of the last press's animation, and what was pressed for one menu is forgotten when another one comes up. A
  question starts on No, so pressing Enter again and again on the quit button never answers Yes.
  No page key goes to the quit button or to Twitter. When the focused button goes away the focus moves to the nearest one,
  and a press made in that moment is dropped.
- **Captions** over the game leave the game its keys. Enter, Space or A closes them (table above).
- **The bribe on CityRender** took Enter for Yes at once before OG-705. It is now a question like the others: the first
  key shows the focus on No, Left goes to Yes, Enter pays. Esc and B still refuse at once.
- **The weapon shop and the car repair on CityRender** were text panels of the port's own before OG-717: a single Enter or
  A paid the repair, and no mouse or finger worked in them. They are now the original's menus, `InGameWeaponShop` with its
  question `Confirm`, and `CarRepair`, run by the same `GSWeaponShopMenu` and `GSCarRepairMenu` as the retail session's.
  Mouse, finger, keys and pad work as in the table. Both questions start on No, so Enter pressed again and again never
  pays. Esc, B or "Back" leaves the shop, and Esc or B refuses the repair. The scripts wait and the HUD is hidden until
  the menu has gone. The shop sells the weapons as well, at the original's in-game prices (three quarters of the table's);
  what the player has already or cannot pay is grey. An intact car, or too little money, gives the original's message
  instead of the question.

Checks: `tests/menu_navigation.cpp` (ctest `menu_navigation_assets`) opens the 21 menus over the game's newmenu.swf and
compares every button's press by keys and by pad with a finger's. `--menu-keys-smoke-test` (ctest `menu_keys_session` with
`--retail-session`, `menu_keys_city` without) does the same rounds in the running game.
`OPENGANGSTAR_OG705_EVERY=1` also presses every button there, and `OPENGANGSTAR_OG705_SOAK=<seed>:<frames>` plays random
keys, pad states and clicks in the menus and comes back to the game by keys; without `--retail-session` it does so over
CityRender's arrests, bribes, weapon shop and repair question. `menu_keys_city` also buys in the weapon shop and refuses and
pays a repair, each by mouse, finger, keyboard and gamepad, and checks that Enter alone never pays (OG-717).

### Left click lock on the default Play path (OG-449)

On foot on the default Play path (switch off, CityRender), the left mouse button is the camera finger.
CameraManager::processTouchRelease 0x333095 handles its release, as on the device.

| Left click | Effect |
| --- | --- |
| On a targetable NPC on screen (+4 bit 2, alive: a fight Loco or guard, at any distance) | Locks it: tappedTarget 0x332f95, then `PlayerTest::_SetTarget(hit, true)`. The camera enters the lock mode. |
| On the locked NPC again | Releases the lock: `_SetTarget(0, true)`. |
| On nothing, while a target is held | Releases the lock. |
| Two clicks within 499 ms | A double tap: releases the lock. |
| Held more than 499 ms, or moved more than 9 units (device screen) on an axis | A drag: nothing is locked. OG-454: the drag turns the camera, as the right-button drag does (CameraManager::processTouch in each frame it is down). |
| On an ally (+4 without bit 2), a dead NPC, or something off screen | Nothing. |
| Begun while the camera takes no touch (a shop menu, a failure, a mission title, a cinematic, a blocking tutorial caption it dismisses) | Nothing: GSGameplay's CHudManager never passed it to CameraManager::processTouch. |

The punch press (F, gamepad Y) still takes the best target when none is held. Q and gamepad X only release.
In a car a click locks nothing: the original's `Lock::setTarget` has no production Lock. CAMERA.md
"Tap targeting (OG-449)" describes the original and the binding.

OG-454: the same closed-frame rule applies to the right button's drags and taps and to the right stick. A drag or
tap whose touch began while the camera took no touch reaches nothing, and under a blocking caption no drag or tap
reaches the camera. CAMERA.md "The camera finger (OG-454)" describes the frames.

### Weapon button on the default Play path (OG-497)

On foot on the default Play path (switch off, CityRender), the walking HUD's weapon button (CHudManager +0xbc,
AnimatedButton(0, 6): VirtualButton type 6) is drawn while a weapon other than Fists is unlocked
(CHudManager::toggleWeaponSelector 0x3236e9). Its Released is COnFootControlHandler::handleWeaponSwitched 0x32e589:
`PlayerTest::switchWeapon(false)` 0x3016b5, which steps to the next unlocked weapon (CHudManager::switchWeapon 0x3238ad:
`WeaponManager::nextWeapon(1)`), so repeated presses cycle Fists, the Beretta and any other unlocked weapon. An empty
gun is switched like any other: one press from the empty Beretta gives Fists.

| Input | Effect |
| --- | --- |
| Left click begun on the button (its touch region in device-screen units: (459, 0)..(558, 99), the top right; OG-508) | The button's finger, not the camera's: no drag, tap or lock. Released inside the region: one switch. Released outside it: nothing (the VirtualButton's Canceled). |
| Tab, outside the menus | A finger on the button: one switch when Tab lifts. A Tab pressed in a menu does nothing, even if the menu closes before it lifts. |
| Gamepad RB (right shoulder), outside the menus | The same as Tab: one switch when RB lifts. |

Tab is the retail session's weapon button key as well (the table above), so the key is the same on both paths. The
retail session's gamepad Y weapon button is not reused: on the default Play path gamepad Y is the attack button
(F), and A / X / Y / B are taken (vehicle, lock, attack, skip). RB was free on that path.

A press reaches nothing while:

- the button is hidden (only Fists unlocked);
- a CControlManager lock holds (a script lock, the car door, a cinematic) or GSBlockingTutorial holds the HUD
  (onEvent 0x32ed5d and CHudManager::lock drop it; counted);
- the weapon shop menu is open (CHudManager::lock: counted);
- PlayerTest +0x1f8 is set (Revive's `lockSwitchWeapon`): `switchWeapon` returns (counted).

Every outcome is counted in the `OG-497:` line CityRender prints with its OG-493 / OG-496 lines.

**In a car (OG-506).** The driving IHud shows the same button (CDrivingHud flag bit 8, set and cleared with the walking
one's by CHudManager::toggleWeaponSelector), at the same place, so the inputs above work while driving. The active
handler is then CDrivingControlHandler (CControlManager::enterCar 0x32d41a): its onEvent 0x32da91 drops every button
under CControlManager::isLocked and ScriptManager::isInCinematic, and the weapon button's Released runs
CDrivingControlHandler::handleWeaponSwitched 0x32d911, the same `PlayerTest::switchWeapon(false)` (0x32d91a). The gun is
not drawn while seated (the player's mesh is hidden: PlayerTest::startDriving's hideMesh 0x303b26). The press is counted
as "in a car" in the `OG-497:` line. Not modelled: onEvent's third drop, `Race::getState() == 1` (the race countdown,
0x32dacc): CityRender's race keeps no Race state word. OG-525 draws and routes the driving HUD's other buttons (below).

### Driving controls on the default Play path (OG-525)

In a car on the default Play path, the driving IHud's touch controls are drawn and routed by the original code:
CHudManager::update 0x324399's routing pass (`retailHudRouteTouches`) runs once per frame, before the frame's vehicle
update, over the accelerate and brake pedals (VirtualButtons +60 / +64, frames 175 / 176, types 4 / 5: CDrivingHud bit 3),
the exit and attack buttons (+96 / +100, frames 174 / 173, types 2 / 0: bit 22), the radio ToggleButton +0x68 (145 / 147,
type 8) and the Radio +0x6c (SwipeButton 144: bit 24). Their VirtualButton / ToggleButton / Radio code is the shared
`RetailHudVirtualButton` / `RetailHudToggleButton` / `RetailHudRadio`, reading the Win32-patched TouchScreenBase through
`CityHudInput`. Each EvVirtualButton goes to the CityRender player's CDrivingControlHandler (`RetailDrivingControlHandler`,
the world session's code, over the `RetailDrivingControls` owner interface; `CityDrivingControls` in vulkan.cpp):

| Button | Original | CityRender |
| --- | --- | --- |
| Accelerate (4) | onEvent 0x32ddbc: Vehicle::accelerate 0x307d31 (1.0) on every action | the frame's throttle +1 for CityPlayback::drive (replaces the keyboard / gamepad throttle for the frame) |
| Brake / reverse (5) | onEvent 0x32ddb2: Vehicle::brake 0x307d49 (1.0) on every action | the frame's throttle -1 (CityVehiclePhysics brakes, then reverses) |
| Attack (0) | Pressed / Held: handleAttackPressed / Held 0x32d935 / 0x32d925, Vehicle::shoot 0x310909 | Fists (Weapon type 0): Vehicle::shoot's return (getWeaponType test 0x310950, return 0x310954), counted. A gun: the drive-by is not ported (open item); each press / hold is an unbound call (`Vehicle::shoot 0x310909 with weapon type N` in the mission unbound counts), not a silent drop |
| Radio toggle (8) | Released: playRadio(-1) and Vehicle +344 bit 23 set, or stopRadio and bit 23 clear (0x32dd5a..) | RetailAudio::playRadio / stopRadio; the CityPlayback car's Vehicle flags344 bit 23 (read again at the next entry: Vehicle::onCameraEnter 0x30a379) |
| Radio swipe | Radio::processTouch 0x32a88d: getSwipeDirection 1 / 2, last / nextRadioStation | RadioPlayback::change(-1 / +1) |
| Exit (2) | Released: the car button (onEvent's car branch, stopDriving / exitVehicleToSidewalk) | the E key's car press (CityPlayback::drive's `interact`, its exit stand-in); the faithful car branch is an open item |

onEvent drops every button under CControlManager::isLocked (CityPlayback's lock word) and ScriptManager::isInCinematic;
those drops are counted. Race::getState() == 1 is not modelled (as for the weapon button). Under GSBlockingTutorial
(CHudManager::lock) and the repair / weapon shop menus the pass does not run. The pass and the drawing are off under
`OPENGANGSTAR_OG508_LEGACY_480`.

| Input | Effect |
| --- | --- |
| Left click begun on a shown driving button (regions in device-screen units: accelerate (499, 239)..(564, 320), brake (1, 250)..(65, 320), exit (430, 197)..(494, 261), attack (496, 146)..(565, 216), radio toggle (252, 2)..(291, 50), Radio (102, 2)..(252, 50)) | A TouchScreenBase touch the routing pass reads (Pressed, Held each frame, Released inside the region or Canceled), not the camera's. A drag of 12 units or more across the Radio is its swipe (right: next station). |
| F / gamepad Y with the attack button shown | A finger on the attack button (a touch at its region's centre from the press to the release); not the on-foot attack key then. |
| R / gamepad D-pad up with the radio toggle shown | A finger on the radio toggle. |
| W / S, gamepad triggers, E / gamepad A, [ / ], D-pad left / right | Unchanged port-only input (throttle, car button, station steps). |

Focus loss cancels the key and gamepad fingers (Canceled). Smoke evidence: `--driving-controls-smoke-test` with a
script 19 checkpoint (matrix case 19) touches every button through the window's own left-button messages and prints the
`OG-525:` lines (CityDrivingControlsSummary).

### Steering sign (OG-421)

The table above is the `--retail-session` path. The default Play path (switch
off, CityRender) does not use the HUD controls to drive. vulkan.cpp passes
`Win32TouchInput::movement(true)` to `CityPlayback::drive`. That vector is
(D/Right − A/Left, or the gamepad left stick X; W/Up − S/Down, or RT − LT), so a
positive x means screen right.

Screen right is `cross(forward, +Z)`. `cityCameraMatrix` uses it, as does the
original `CMatrix4::buildCameraLookAtMatrix` 0x2563f5 (x = normalize(z × up)).
The original turns towards screen right for a right control:

1. A finger right of its first point raises `EvWheelTurn` or
   `EvLeftRightStickMove` with +8 positive = 1. `Wheel::processTouch` 0x32cfcd
   stores 1 when `x − firstX > 0`, and AnalogStick sets `positiveX = dx > 0`.
2. `Vehicle::turn` 0x307d61 stores the positive flag at +336 and the amount at
   +340, and sets +344 |= 4.
3. `Vehicle::UpdatePhysic` 0x30d6c9 picks the sign +1.0 (0x30e3a4) when +336 is
   set, otherwise −1.0 (0x30f468). It then calls `b2Body::SetXForm(pivot,
   atan2(R.col1.y, R.col1.x) − turn)` (0x30e0bc..0x30e10a). So a right control
   turns the body clockwise, seen from +Z.

`RetailVehicle::turn` and its UpdatePhysic port follow the same chain, so the
`--retail-session` path already turned the right way. Its `turnLeft` member is
the original's positive flag.

`CityPlayback::drive` was native scaffolding from 8a11bb3. Its yaw rate turned D to screen left, the
handedness mistake OG-101 (ce3ca50) fixed for walking; OG-421 flipped it. Since OG-425 the scaffold is gone:
drive hands the input to the car's original Vehicle (`CityVehiclePhysics` over `RetailVehicle`, VEHICLE.md
"OG-425"). It does what `CDrivingControlHandler` does: throttle > 0 calls `accelerate(throttle)`, < 0 calls
`brake(−throttle)`, and steer ≠ 0 calls `turn(steer > 0, |steer|)`. Screen right is the positive flag. The
keyboard and the gamepad share `movement()`. The default path has no accelerometer or HUD steering input.

What the player sees is the original's:
- The steered front wheels turn at rest, and the car does not.
- An analog amount follows the 1.618 power curve, and the angle falls with speed.
- Forwards, the car's path bends towards the control.
- UpdatePhysic turns the front wheel body, not the chassis. In reverse the path (rear first) still bends
  towards the control, and the nose swings the other way, as a car's steered front wheels push it. The wheels
  lean to the control's side in both directions.
- S reverses a stopped car only after `Vehicle::Update`'s 200 ms stop latch.

`tests/city_vehicle_steering.cpp` (`--assets`, the retail opening car on a flat heightmap) holds D, Right, A,
Left and the gamepad stick at ±32767 through a real `Win32TouchInput`. It drives the car with W or RT at five
headings under the chase camera, then repeats D, A and the stick with S or LT held, reversing.
- It requires the change of the travel direction over the hold, projected on the camera's right row, to have
  the control's sign. The camera swings while the car reverses, so the change is measured, not the last
  direction.
- It requires the steered wheels to lean to the control's side.
- The reversing cases asserted the nose turning to the control's side before OG-425. That held only for the
  scaffold, which turned the chassis itself. They now assert the path and the wheels.
- The same test checks turning at rest, the steering curve, the acceleration, the brake and the top speed
  against the retail record.

## Integration contract

Owners: the player integration (vulkan.cpp, city_view, PlayerTest) and the
world-load integration (GS3DStuff::load steps 11-13).

1. **Ownership.** One `RetailEventManager`, one `RetailControlManager` (with a
   `RetailControlHost` bound to the ported PlayerTest/Vehicle/HUD/camera), and the
   CHudManager control objects:
   - `RetailAnalogStick(sprite, 0, 1)`;
   - `RetailWheel(sprite, 115)`;
   - `RetailVirtualButton`s 105/2, 104/0, 106/4, 107/5, 175/4, 176/5, 98/2,
     99/0, 174/2, 173/0, 111/3, 2/2, 3/0, 133/10 and 132/0;
   - the AnimatedButtons as `RetailVirtualButton` with types 6 and 11;
   - `RetailSlideControl` 100/101 vertical and 102/103 horizontal;
   - `RetailHudToggleButton(145, 147)` with its `input` bound to a `RetailControlHudInput`.

   All of them use the `huds` sprite, the `Win32TouchInput` (which is the
   TouchScreenBase) and the event manager. The event manager must outlive the
   manager and the controls.
2. **World load.** Construct the manager once. The constructor runs `init()`,
   which attaches the on-foot handler. Steps 11-13 call `isLocked()`, `init()`
   and `unlock()` as WORLD_LOAD.md lists. Raise or `refresh()` once before the
   first input so that the constructor's pending attaches apply.
3. **Per frame.** `ApplicationWorld::update` calls `ApplicationPlayInput::beforeHud` (window input to touches and
   events, and `cameraReceiver.inputs`), then `CHudManager::update` (routing), then `afterHud`.
4. **Camera tap targeting.** `afterHud` acts on `cameraReceiver.lastRelease`: a tap runs `tappedTarget` 0x332f95 at the
   release point and sets or clears the player's target, a double tap clears it or recentres the vehicle camera.
5. **CityRender** still uses `Win32TouchInput`'s own members (`movement`, `takeVehiclePress`, `takePunchPress`,
   `takeCameraDrag` and the others). They can go when that mode goes.
6. **Host semantics to keep:**
   - `minimapFollow(player)` is the Character subobject (PlayerTest + 4).
   - `setRadioToggle(t)` also writes radio +0x54 bit 0 = !t.
   - `skipCutscene` is the five-step sequence in the header.
   - `exitVehicleToSidewalk` is the no-door sequence in the header.
   - `raceStarting()` is `getRace() && Race::getState() == 1`.
   - `playerExists()` is consulted only by the on-foot keyboard.

## Limitations

- **Development keys.** The on-foot spawns, cash, items and car tuning, the
  driving repair, deformation weights, health, mesh visibility and camera
  tuning, and the sniper mesh show/hide are reported through `debugKey` and not
  run. The driving handler's F20/F21 camera-setting index (+20) is still kept.
- **Not ported.** AnimatedButton's own animation (`setWeaponAnim`, `draw2d`) and
  the draw2d of the toggle are not ported; HUD.md lists them as `external`. The
  CHudManager::walking/driving stick mode switch is the host's job (contract 3).
- **draw2d (OG-328).** `RetailAnalogStick::draw2d` (AnalogStick::draw2d 0x326495),
  `RetailWheel::draw2d` (Wheel::draw2d 0x32ccf5) and `RetailSlideControl::draw2d`
  (SlideControl::draw2d 0x32b42d) produce RetailHudCommands. The stick and slide
  paint base and knob frames under one s_global_color: 0xbf33ffff while blinking
  with timer bit 8, else 0x80ffffff while not used (the hand flag is not read).
  The knob offset is truncated (`__aeabi_f2iz`). An unused wheel is
  HudElement::draw2d. A used wheel paints its frame under
  `setRotationRadians(0, 0, ±displacement)` about the centre of its first module.
  `tests/retail_controls_draw_original.inc` holds 104 original-execution rows
  (`port/build/reviews/OG-328/og328_oracle.py`). `RetailControlHudDrawables`
  binds the four objects to `RetailHud::bindControls` (HUD.md).
- **Module reads.** The control constructors read module width and height
  through `retailSpriteModuleRect` (ldrsh), and the first part through the
  ldrsh frame +0x14. A negative first part throws.
- **libm in the oracle.** `sqrtf` and `atan2f` in the oracle are correctly
  rounded from double (Python), not bionic's libm. The fixtures match MSVC's
  `std::sqrt`/`std::atan2` bit for bit on every case here, but no bionic
  comparison was made.
- **Gamepad.** The gamepad right-stick click (the production recenter) has no
  mapping. On a device it is a double tap on the screen, and a synthetic double
  tap would first run a tap's targeting. The integration decides whether to keep
  `cityCameraDoubleTap` on that button.
- **Mouse clicks shorter than one frame.** A down and up within one frame begin
  and end the touch before CHudManager::update, so nothing sees it. A device
  finger has the same behaviour.
