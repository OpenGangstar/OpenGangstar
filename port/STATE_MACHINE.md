# Application state machine (OG-249)

The original game runs every screen as a state of one `StateMachine` (ai/StateMachine.cpp). This
document records how the native port owns it, the semantics verified from the disassembly, the
GSLoading and GS3DStuff states, and the plan of OG-151 for the application's switch to them.

Files: `port/retail_state_machine.h/.cpp`, `port/world_session.h/.cpp` (the session's use),
`port/tests/retail_state_machine.cpp`, `port/tests/retail_state_machine_original.inc`,
`port/build/reviews/OG-249/og249_state_machine.py` (the oracle, not committed: `port/build` is ignored).

## Owner

The original instance is `StateMachine::getInstance()`'s function-local static (0x4b6908).
`Application::Init` calls getInstance through the GOT (0x2d566a; GOT 0x4b4410 = 0x2d44c5) and stores
the result at Application +0x40 (0x2d566c). Every later user reads it from there or calls getInstance:

| Caller | Address | What it does with the machine |
| --- | --- | --- |
| `Application::Init` | 0x2d566c | stores it at +0x40, registers it for the scene draw, ends with `switchState<GSMoviePlayer>` |
| `Application::_Update(int)` | 0x2d4a00 | each IUpdatable, then `stateMachine->update((double)ms)` (vt+8, 0x2d4a38), then `MenuManager::update` |
| `Application::Update` | | skips `_Draw` when the top state changed during `_Update` |
| `Application::Quit` | 0x2d4cd0 | `popState` while the stack is not empty, then `GS3DStuff::tearDown` |
| `GSLoading::update` | 0x2e2c09 | `switchState<GS3DStuff>` (GOT 0x4b14c0) on its own StateMachine argument |
| `Shop::trigger` (K42) | 0x305cd9 / 0x305cf9 / 0x305d35 | `pushState<GSWeaponShopMenu / GSCarRepairMenu / GSCarRentalMenu>` |
| `pushState<GSInGameMenu>` | 0x2d40ad | the pause menu (K25) |

Native owner: the decompiled `StateMachine` class itself (ai/StateMachine.cpp, staged with
`games/gangstar-wch-patches/0002-win32-state-machine.patch`, which only replaces the STLport vector
growth by a native array). OG-249 moves the file from the `gangstar-wch` executable into the
`opengangstar_session` library, so the application and the world session compile one copy. The
application owns one `StateMachine` (the Application +0x40 object) and lends it to the world session
as `RetailWorldSessionOwners::stateMachine`; the session never creates a second machine.

## Semantics (verified from the disassembly, `retail_state_machine_original.inc`)

| Function | Address | Order |
| --- | --- | --- |
| `switchState<T>` | GS3DStuff 0x2e2be9, GSLoading 0x2e7479 | `operator new(sizeof T)`, `T()`, then `_switchState`: the new state's C++ constructor runs BEFORE the old state's dtor callback |
| `pushState<T>` | | `operator new`, `T()`, `_pushState` |
| `_switchState` | 0x2d6649 | while the stack is not empty: top `dtor(sm)` (vt+0xc), the deleting destructor (vt+4) when the pointer is not NULL, pop; then `_pushState` |
| `_pushState` | 0x2d65dd | top `pause(sm)` (vt+0x10) when the stack is not empty, `push_back`, then the new top's `ctor(sm)` (vt+8) |
| `popState` | 0x2d63f9 | nothing on an empty stack; else top `dtor`, delete, pop, then the new top's `resume(sm)` (vt+0x14) when one is left |
| `update(double)` | 0x2d6369 | timestamp (+0x18) = value, then top `update(sm)` (vt+0x18) |
| `draw` / `isDrawable` | 0x2d633d / 0x2d638d | the top state's draw / isDrawable (an empty stack is not drawable) |
| `~StateMachine` | 0x2d6769 | from the top down: `dtor`, delete (no resume, no pause) |

StateBase vtable (core/StateBase.h): `~` 0x0, deleting `~` 0x4, ctor 0x8, dtor 0xc, pause 0x10,
resume 0x14, update 0x18, draw 0x1c, draw2d 0x20, sleep 0x24, wakeup 0x28, isDrawable 0x2c,
isKindOf 0x30. The base bodies are the original empty ones (0x2dac98 ..).

A state's update may switch states: `GSLoading::update` calls `switchState<GS3DStuff>`, which deletes
the GSLoading while its update is still on the call stack; the original reads no member after the
call (0x2e2c80 -> 0x2e2c30 reads only the stack guard), and neither does `RetailGSLoading::update`.

## GSLoading (`RetailGSLoading`)

12 bytes: vtable, +4 step, +8 percent. `GSLoading()` 0x2e2dd1 stores only the vtable.

| Method | Address | Body |
| --- | --- | --- |
| ctor | 0x2e2ce5 | `TouchScreenBase::disable`; `m_background` (0x4b6ee8) = `new ASprite("./splash.bsprite")` (operator new 0x34, .rodata 0x417578) when NULL; `m_background` +0x21 = 0; +4 = +8 = 0; `MenuManager::setText(7, 0x5000, NULL)` |
| dtor | 0x2e2c99 | `setText(7, -1, NULL)`; `setText(8, (const char*)NULL, NULL)`; `GSLoading::s_bGameLoaded` (0x4b6eec) = 1; `TouchScreenBase::clear`; `TouchScreenBase::enable` |
| update | 0x2e2c09 | `RetailLoadingState::update` (retail_world_load.h): one `GS3DStuff::load` step, or the 14..17 count, and at 17 `switchState<GS3DStuff>` |
| draw | 0x2e2d45 | device vt+0x18 / driver vt+0x28; `PaintFrame(0)`, `PaintFrame(1)`, `PaintFrame((int)((float)percent / 5.0f + 2.0f))`, all at (0, 0) flags 0; device vt+0x18 / driver vt+0x2c |
| isKindOf | 0x2e2b09 | 17 |

Native: `RetailGSLoadingOwners` = the step / percent words (`RetailLoadingState`) and a
`RetailGSLoadingHost` (TouchScreenBase disable / enable / clear, both `MenuManager::setText`, the
`RetailLoadingScreen`, the `s_bGameLoaded` store and the loading step over the world loader). The
`RetailLoadingScreen` is the application's: `m_background` (`RetailLoadingBackground`, read by
`retailLoadLoadingBackground` from `./splash.bsprite`) and the three draw calls.

Documented deviation: the +4 / +8 words live in the owner (the world session's `RetailLoadingState`)
rather than inside the 12-byte state, so the final step stays observable after `~GSLoading`;
`GSLoading::ctor` zeroes them at every entry as the original does.

## GS3DStuff (`RetailGS3DStuff`)

28 bytes: StateBase vtable +0, IEventReceiver vtable +4, +8..+0x13 not written by the constructor,
+0x14 unknownFlag20, +0x15 drawable, +0x18 unknown24.

| Method | Address | Body |
| --- | --- | --- |
| `GS3DStuff()` | 0x2dc6d9 | the two vtables, +0x14 = 0, +0x15 = 0, +0x18 = 0 |
| ctor | 0x2dbef9 | `SoundManager::getInstance`, `PlayerTest::GetPlayer()->getAmbientSound()`, SoundManager +0x8c = 1, `playEx(id, NULL, true, 1.0f, 0, true, 1.0f, NULL)`, +0x8c = 0; Application +0x4c `CHudManager::show`; Application +0x2c `TouchScreenBase::clear` |
| dtor | 0x2dad05 | empty |
| resume / wakeup | 0x2dc361 / 0x2dc32d | `GS3DStuff::lastTime` = device `getTimer()->getRealTime()`; `TouchScreenBase::clear` |
| update | 0x2e078d | the per-frame world update: `RetailGS3DStuff::update` (OG-250, see below) |
| draw / draw2d | 0x2db999 / 0x2dad59 | `Lock::getInstance()->render()` / empty |
| isDrawable / isKindOf | 0x2dacc5 / | +0x15 / 1 |
| `~GS3DStuff` | 0x2e0539 / 0x2e05a1 | Application +0x38 `EventManager::detach(4, this + 4)` |
| onEvent | 0x2dba89 | `printf("%i\n", id)`; id 4: `puts("TOUCHSCREEN_PRESS")` |

Native: `RetailGS3DStuffHost` is answered by the world session over its existing owners (no second
copy): the session host's EventManager, the Player's `getAmbientSound`, the K12 part's
`playBracketed(id, true)`, the K11 HUD's `show`, the application TouchScreenBase, the device timer and
`RetailWorldLoader::setLastTime`, and `RetailLockInstance::render` (`Lock::getInstance` 0x2fd1cd, then
`Lock::render` 0x2fd291; OG-347, LOCK.md "render").

## GS3DStuff::update (OG-250)

`RetailGS3DStuff::update(StateMachine*)` 0x2e078d, statement for statement (a NULL machine throws
before any callee):

1. `GS3DStuff::s_vehicle` set: `Vehicle::initializeDriver` 0x30a8bd, then `s_vehicle = 0`.
2. `SceneNodeManager::update(d2iz(sm->getTimeStamp()))` 0x321421 (`retailD2iz`: `__aeabi_d2iz`,
   truncate, saturate, NaN 0).
3. `now = device getTimer()->getRealTime()`; `elapsed = now - GS3DStuff::lastTime` (u32).
4. `CameraManager::getCamera` 0x331dd5 (result unused).
5. `SpawnPoint::UpdateSpawnCenters` 0x307101.
6. GameObjectManager list 1: `Update(elapsed)` (vt), next read after the call.
7. `s_vehicles.clear()`, then `s_pickables.clear()`.
8. List 0: `GS3DStuff::checkForDespawn` 0x2dd0c1 until it returns the object (NULL ends the walk);
   next read before processing; scene node visible: `s_type == 3` appends to s_vehicles, otherwise
   `Update(elapsed)`; flags bit 3 also appends to s_pickables.
9. `PlayerTest::Update` 0x304ec9; the physics leaf (`RetailWorldUpdate::advance`); the player body
   `SetLinearVelocity(0, 0)`; `UpdateSceneNode` unless (flags +0xf0 & 0x400 and `getVehicle()`).
10. `Vehicle::step` over s_vehicles (size re-read each pass).
11. `checkVehicleProximity` 0x2dc715 unless in a vehicle or carState (+0x174) != 0;
    `checkPickableProximity` 0x2deba1.
12. `ScriptManager::update(elapsed)` 0x33f511, `CameraManager::update((float)elapsed)`,
    WantedLevelManager vt+0xc `update((double)elapsed)` 0x342fc9, `TrailMgr::Update`.
13. `lastTime = now`; `updateVisibility(elapsed)` 0x2dd7e1.
14. Not drawable: word24 > 0 sets drawable and `EventManager::attach(4, this + 4)`; word24 += 1.

The session answers `RetailGS3DStuffHost` over its existing owners: scene pools, the world loader's
lastTime, the camera, the K22 spawn system, the GameObjectManager lists, the level tables, the K45
eligible vehicles, the session's pickables, PlayerTest, the physics world with the session's
`RetailWorldStepState`, the trail manager and the session EventManager. `GS3DStuff::s_vehicle` is the
session's `doorVehicle()` (the Player's K06 part forwards to it). Unported callees throw naming symbol
and address (`Vehicle::initializeDriver` 0x30a8bd is complete, see "OG-649"): `GS3DStuff::checkForDespawn` 0x2dd0c1,
`checkVehicleProximity` 0x2dc715 and `checkPickableProximity` 0x2deba1. OG-254 routes the other three:
`ScriptManager::update` 0x33f511 is `RetailSessionHost::updateScripts` (RetailScriptManager::update over the
session's Script VM and the K29 `RetailWorldScriptManagerHost`, whose Revive slot is the K31
`RetailWorldMissionManagerHost`), `WantedLevelManager::update` 0x342fc9 is `RetailSessionHost::updateWantedLevel`
(over the boundary's K32 wanted world) and `GS3DStuff::updateVisibility` 0x2dd7e1 is
`RetailWorldSession::updateVisibility` (`RetailVisibilityPass::update` over the K23 `visibilityHost()` with the
CameraManager node's view-frustum box at the screen aspect; documented deviation: computed at the read, not at
the camera's last `OnRegisterSceneNode`, since the session has no draw).

## pushState<GS*Menu>

`RetailApplicationStates` (owned by the session over the application machine) is where every
`pushState<GS*Menu>` goes. The menu state classes are unported, so each push throws
`std::logic_error` at `T()`, naming the push, the constructor and the state callbacks; nothing is
allocated or pushed and the stack is unchanged.

| Push | Address | Constructor | State callbacks (ctor / update / dtor) |
| --- | --- | --- | --- |
| `GSInGameMenu` | 0x2d40ad (new 0x14) | 0x2e2941 | 0x2e28d5 / 0x2e2725 / 0x2e2885 |
| `GSWeaponShopMenu` | 0x305cd9 (new 4) | 0x2e3bfd | 0x2e3c49 / 0x2e3c15 / 0x2e3c1d |
| `GSCarRepairMenu` | 0x305cf9 (new 0x18) | 0x2e16c5 | 0x2e1639 / 0x2e1871 / 0x2e1615 |
| `GSCarRentalMenu` | 0x305d35 (new 4) | 0x2e12dd | 0x2e1329 / 0x2e12f5 / 0x2e12fd |

The K27 host's `RetailWorldKindsMenus` (Shop::trigger, K42) is now the session's `ShopMenus`, which
forwards to `RetailApplicationStates`; `RetailWorldSessionOwners::kindsMenus` is gone. Other states with
a known constructor: GSBustedMenu 0x2e1030, GSSideMissionMenu 0x2e34b0, GSBlockingTutorial 0x2e0c6c,
GSFade 0x2e1be0, GSFailure 0x2e233c (each now has a native state: OG-256, OG-281, OG-351, OG-285b).

### OG-351: GSBlockingTutorial and the GSBustedMenu MenuManager calls

`retail_gs_blocking_tutorial.h` ports GSBlockingTutorial (8 bytes: vtable 0x4a8ba0, +4 the MenuManager
depth). `pushState<GSBlockingTutorial>` 0x3391f1 is `operator new(8)`, `GSBlockingTutorial()` 0x2e0c6d
(+4 = 0), `_pushState`. Its methods:

| Method | Original |
| --- | --- |
| `ctor` 0x2e0cf5 | TouchScreenBase::clear, ScriptManager::pause, CHudManager::lock, MenuManager::popAll(false), +4 = getDepth, hideTexts, push("BlockingTutorial", false) |
| `update` 0x2e0c89 | `if (+4 >= getDepth()) StateMachine::getInstance()->popState()` (signed; `cmp r4, r0; blt`) |
| `dtor` 0x2e0cd1 | MenuManager::showTexts, CHudManager::unlock, ScriptManager::resume |
| `isKindOf` 0x2e0c5d | `kind == 2` |

draw / draw2d / pause / resume / sleep / wakeup / isDrawable are the StateBase slots. Every callee is a
`RetailGSBlockingTutorialHost` method. `tests/retail_gs_blocking_tutorial.cpp` compares the state with the
original execution (`tests/retail_gs_blocking_tutorial_original.inc`, `port/build/reviews/OG-351/og351_oracle.py`:
seven ctor / update cases, the constructor and every slot).

In the world session, `RetailWorldSessionTutorial::pushBlockingTutorial` (the K32 wanted tutorial, the K27
kinds host, K44, and the K33 / K38 opcode 112 row) pushes it on the application StateMachine over the
session's `BlockingTutorialStateHost` (touch screen, bound application ScriptManager, the K11 HUD's
lock / unlock, the application MenuManager; showTexts / hideTexts through the menu layer's
`retailMenuShowTexts` / `retailMenuHideTexts` over MenuManager +0xbc). The owner records every live state
(the original pushes one per call); `~RetailWorldSession` pops them with GSBustedMenu / GSFailure.

The session's `BustedMenuStateHost` now routes GSBustedMenu's MenuManager calls to the application
MenuManager's +0xbc MenuFX: hideTexts / showTexts (`retailMenuHideTexts` / `retailMenuShowTexts`),
`setBribeDialog` (`retailGSBustedMenuSetBribeDialog`: getState("CopBribe") once, Menus::Dialog::SetMessage,
Menus::ConfirmPayment::SetPrice) and `bribeConfirmed` (`retailGSBustedMenuBribeConfirmed`:
getState("CopBribe") ->Menus::Confirm::Confirmed). The helpers are in `retail_gs_busted_menu.h`; the
menu-layer calls are OG-285b's (menu_runtime_fx.h), not duplicated.

OG-388: the MenuFX states both ctors push now run their own overrides (menu_runtime_fx.cpp): the CopBribe push
runs Menus::Confirm::GotFocus 0x2e8899 and Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd, the
GSBlockingTutorial ctor's popAll runs Menus::Dialog::LostFocus 0x2e92b1 / Menus::Confirm::Notify 0x2e7591 and its
push runs Menus::BlockingTutorial::GotFocus 0x2e9229 and Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5.

OG-392: the dialog buttons are ported (Widgets::Dialog::OnEvent 0x2ee061, Widgets::BlockingTutorial::OnEvent
0x2eebc5), so GSBustedMenu::update's confirmed / refused branches and GSBlockingTutorial's dismissal are reached
through the original event path: a newmenu.swf release goes RenderFX::SendEvent 0x3ef139 -> MenuFX::OnEvent 0x3f02a9
-> MenuState::OnEvent 0x2e8551 -> the widget's OnEvent -> its listener's Notify (Menus::Confirm::Notify 0x2e7591:
+0x6c = (pressed button == 0xb "btnYes"), MenuManager::pop(true); Menus::BlockingTutorial::Notify 0x2ea3b9:
MenuManager::pop(true), sound 0xd2), and the next StateMachine step's GSBustedMenu::update / GSBlockingTutorial::update
sees MenuManager::getDepth back at its depth and pops. tests/world_session.cpp (retailFailureStates) releases
"widgetConfirm.btnYes" (confirmed: subCash(cost)), "widgetConfirm.btnNo" (refused: lockAllWeapons, context armor 0)
and "widgetTutoBlock.group.btnOk" over the production MenuRuntime and re-pushes each state for the quit rows.

## World session use

| Session call | Original |
| --- | --- |
| `RetailWorldSession::enterLoading()` | `switchState<GSLoading>` 0x2e7479 (new + `GSLoading()`, then `_switchState`) |
| `RetailWorldSession::update(double ms)` | one `StateMachine::update` of `Application::_Update` (the int milliseconds as a double) |
| `RetailLoadingHost::enterGame` (the session's `Loading`) | `switchState<GS3DStuff>` 0x2e2be9 on the application machine |
| `~RetailWorldSession` | `Application::Quit`'s `popState` loop, until neither of the session's states is left (their callees borrow the session's parts) |

The machine owns the states; each state's destructor clears the session's pointer to it
(`loadingStateObject()`, `gameState()`). A refused `_switchState` (an old state's dtor threw before the
push) leaves the new state unowned and the session deletes it; an exception of the new state's ctor
leaves it pushed and owned by the machine.

## Next stop (`retail_world_session_assets`)

Steps 0..13 complete; GSLoading counts 14..16; at 17 `enterGame` runs `switchState<GS3DStuff>`:
GS3DStuff(), GSLoading::dtor (setText 7 / 8, s_bGameLoaded = 1, TouchScreenBase clear / enable),
~GSLoading, GS3DStuff::ctor (the Player's looping ambient sound through the K12 part to the media
backend's `playBig`, CHudManager::show, TouchScreenBase::clear). The update returns true. The next
`StateMachine::update` runs `GS3DStuff::update 0x2e078d` (OG-250): s_vehicle is NULL,
SceneNodeManager::update, the clock and getCamera run; `SpawnPoint::UpdateSpawnCenters` 0x307101 asks
the K22 spawn host's `playerVehicle`, which calls `PlayerTest::getVehicle` 0x301231, which asks
`ScriptManager::isInCinematic` 0x33d04d through the session's K07 part (OG-205:
RetailWorldPlayerScript, the session host's +0x10). The Player has no vehicle, UpdateSpawnCenters completes and
the stop is the GameObjectManager list-0 pass's `GS3DStuff::checkForDespawn(LevelObject*)` 0x2dd0c1 (no native
owner). Door vehicle, s_vehicles, s_pickables and the world step state are still empty / zero.

`GS3DStuff::draw` is native since OG-347 (`Lock::render` 0x2fd291, `RetailLock::render`).

## OG-151: what vulkan.cpp had to switch to

This was the plan. It is done (OG-284 to OG-288 below), and vulkan.cpp is gone since OG-746: startup_loop.cpp drives the
application's machine and application_world.cpp holds the owners.

vulkan.cpp (read only for OG-249) still drove its own local `StateMachine machine` with
`StartupFrame` states and never entered the session's states. To switch:

1. Own one `StateMachine` as the application's (the Application +0x40 object) and pass it as
   `RetailWorldSessionOwners::stateMachine`; drive the startup / menu frames on that same machine
   instead of a local one.
2. Provide a `RetailLoadingScreen` (`RetailWorldSessionOwners::loadingScreen`): `createBackground` with
   `retailLoadLoadingBackground(files)`, and `beginDraw` / `paintFrame` / `endDraw` as the Vulkan
   sprite pass (frames 0, 1 and the progress frame, 2..22 over the retail percent, at (0, 0)).
3. At `MainMenu::GameStart` call `session.enterLoading()` (switchState<GSLoading>) instead of the
   current direct load.
4. Per frame: `session.update(ms)` (Application::_Update's `stateMachine->update`), then
   `MenuManager::update`; draw with `StateMachine::draw` / `draw2d` (Application::_Draw), skipping the
   draw on the frame whose update switched states (`update` returns true).
5. Route the pause menu (K25) to `session.applicationStates().pushInGameMenu()` and the busted flow to
   the same machine (`pushState<GSBustedMenu>`: OG-256 state, OG-351 MenuManager calls).
6. At shutdown destroy the session before the machine (the session pops its states, as
   `Application::Quit`), then the machine.
7. Loading pause / resume: `GSLoading::LoadingPaused` 0x2e2bb4 deletes `m_background` and
   `LoadingResumed` 0x2e2b70 recreates it and calls setText 7. OG-284a ports both as
   `RetailApplicationLoadingScreen::loadingPaused` / `loadingResumed`; call them when vulkan.cpp routes
   application pause / resume into the session.

### OG-284a: the production loading screen

`RetailApplicationLoadingScreen` (retail_loading_screen.h) is the application's `RetailLoadingScreen`:
`createBackground` reads `./splash.bsprite` and its texture `./splash.bmp` (ASprite::ASprite 0x349ac1),
and each `GSLoading::draw` 0x2e2d45 becomes a `RetailLoadingDrawList`: beginScene2D / endScene2D (driver
vt+0x28 / vt+0x2c), the three `PaintFrame` calls as `RetailHudCommand` paint commands, and every
`PaintModule` 0x349e15 `draw2DImage` (vt+0xc4, bracketed by `setTransform(1, s_global_transform)` and
`setTransform(0, IdentityMatrix)`). `rasterize` puts the list into the frame's 2D draws (OG-752) or, in the tests, into an
`Image`.
`retail_loading_screen_assets` compares 13 draws (11 percents, two with ASprite +0x21 set, which offsets
each module by (165, -80)) with the original execution (`retail_loading_screen_original.inc`, 563 rows).
Remaining for the renderer feed (OG-286 / OG-288): vulkan.cpp constructs one
`RetailApplicationLoadingScreen` over its FileSystemBase, passes it as
`RetailWorldSessionOwners::loadingScreen`, and presents `rasterize`'s image (or the draw list) on the
frames `StateMachine::draw` runs GSLoading.

### OG-284b: the application owns the loading screen and ASprite's statics

`RetailApplication::loadingScreen()` is the one `RetailApplicationLoadingScreen` (GSLoading::m_background 0x4b6ee8
lives as long as the application); a world session borrows it as `RetailWorldSessionOwners::loadingScreen`.
`RetailApplication::spriteGlobals()` (`RetailSpriteGlobals`, retail_sprite_globals.h) is the one owner of
`ASprite::s_global_color` (.bss 0x4bb778) and `ASprite::s_global_transform` (.bss 0x4bb734). Application::Init
0x2d55c2..0x2d55f6 overwrites the static initialiser's identity with the translation (-0.375, -0.375, 0)
(definitelyIdentityMatrix 0); only TargetMarker::draw and Wheel::draw2d restore the identity afterwards. So the
first GSLoading::draw paints under that translation, not the identity: the screen records it on each PaintFrame
command (`RetailHudCommand::transformed`), and `retail_loading_screen_assets` compares four draws and the Init
matrix with original execution (`retail_loading_screen_init_original.inc`,
port/build/reviews/OG-284b/og284b_oracle.py). startup_loop.cpp presents a completed draw list on the frame whose
`StateMachine::draw` produced it (`drawState`: _Draw's black clear at the screen dimensions, then the list), which
happens once a world session runs `enterLoading` on `application->stateMachine()`.

### OG-337: the 2D quad path

`rasterize(target, orthoOrientation)` no longer refuses Init's translation. Each module goes through
`retailDriverDraw2DImage` (retail_sprite_globals.h), which ports the driver chain:

- **draw2DImage 0x2c5a91.** `set2DTexture` (vt+0x4c) and material 0x1a, which is 2D_ALPHA: SRC_ALPHA /
  ONE_MINUS_SRC_ALPHA with MODULATE by white vertex colours (NULL colours become four 0xff SColors).
- **draw2DRectangle 0x2c77c5.** `u = src / texW` with no half-texel offset. Texture +0x38 bit 9 flips v.
  `CNullDriver::clip` 0x2c0a85 leaves dest alone when clip == dest; any other clip cuts it (OG-666, HUD.md).
- **drawQuads 0x2c5b3c.** Vertex order V0..V3 and indices {0,1,2,2,1,3} (0x410b18).
- **beginScene2D 0x2c9400.** The projection is `buildProjectionMatrixOrtho` 0x2c4641 over (0.5, w-0.5, h-0.5,
  0.5, -1, 1). That stretches by w/(w-1), so even an identity paint is not a texel copy. Ortho orientation
  0 (the Win32 `InitWin32` value, `RetailVideoDriverOrientation::ortho`) is required. Orientations 1..3
  (applyMatricesChanges 0x2c8556) and an unknown orientation throw.
- **Sampling.** GL_LINEAR with GL_REPEAT, sampled at the pixel centre after the inverse projection and
  world transform. A BMP texture is created through `loadTextureFromFile` 0x2b7d30 and
  `CCommonGLTexture(IImage*)` 0x2cfcf4. `ITexture::ITexture` 0x2b81ce..0x2b81de sets min/mag filter 1 and
  wrap 0, which map through 0x412f6c / 0x412f84 to GL_LINEAR / GL_REPEAT. The OG-284b note above named the
  IReadFile constructor, which serves ATC/PVR only. A non-power-of-two texture throws, because getImageData
  0x2cee04 would rescale it (splash.bmp, gameloft_logo_01.bmp and huds.bmp are all powers of two).

Tinted paints still throw. `port/build/reviews/OG-337/og337_oracle.py` runs the original draw2DImage,
draw2DRectangle, clip and drawQuads chain and `buildProjectionMatrixOrtho` under unicorn.
`tests/retail_sprite_quad_original.inc` holds the result: 7 quads and 5 projections, compared bit for bit by
`retail_loading_screen`. The startup logo (`rasterStartupLogo`, Application::LogoDraw 0x2d4a6c: white clear,
PaintFrame(0, w/3, 165, 0) after Init) uses the same path with `application->spriteGlobals()`.

Vulkan draws the quads at the size of the window (OG-752, OG-755; HUD.md "The 2D layers on the graphics device"), so the
GL_LINEAR result is not filtered a second time. The rasterizer that runs on the CPU in double precision is the tests'
reference. The GL colour format (getBestColorFormat 0x2ce030) and the GPU's interpolation precision are device dependent
and are not modelled.

### OG-319: the application owner

Step 1 is done: `RetailApplication` (retail_application.h) is the production Application of
`Application::InitWin32` 0x2d5821 / `Application::Init` 0x2d5591. startup_loop.cpp's game start path builds one and
runs its startup frames on `RetailApplication::stateMachine()` (Application +0x40); the `--texture` preview keeps
a local machine. It also owns the Init StringManager (+0x44: loadPack / switchPack(+0x54),
loadStyles("./TextStyles.gmap")), the video driver's K02 state with GS3DStuff's orientation (InitWin32's
SetOrientation(GetOrientation()) runs after the StringManager), and `RetailApplicationGSMenus`, the production
`RetailGSMenusHost`, bound into its own `RetailApplicationStates`. MenuRuntime is bound with `bindMenu` where
startup_loop.cpp constructs it. The world session was not constructed then: the owners it lacked are listed in
`port/build/reviews/OG-319/notes.md`; when one exists, bind `session.applicationStates()` to
`application.gsMenus()` (the session builds a second RetailApplicationStates over the same machine).

## The input before the menu (OG-763)

`Application::LogoUpdate` 0x2d5898 only counts 100 frames. Then `GSMoviePlayer::update` 0x2e328c calls
`GLMediaPlayer.loadMovie("intro.mp4")` and switches to GSSplash, which waits for `GLMediaPlayer.isVideoDone`. The movie
itself is an Android activity over the game, `MyVideoView`, whose rules are in the APK's `classes.dex`:

| Stage | Input | Original | Port |
| --- | --- | --- | --- |
| Logo | anything | nothing | the same |
| Movie, the first 7 seconds | a tap | nothing (`onTouchEvent`: `getCurrentPosition() > 7000`) | the same |
| Movie, later | a tap | shows the skip button at the bottom, the next one hides it | the same |
| | the skip button (`MyVideoView$9`) | ends the movie, as `onCompletion` does | the same |
| Movie | Back | `VideoPause`: the task goes to the background; on return the movie goes on from there, without the button | Esc and the gamepad's B hide the button; the movie plays on |
| | Menu | nothing | the same |
| | focus lost | `VideoPause`, the same as Back | the same (OG-724) |
| Splash | a tap | the main menu, when it is in the 480 x 320 units from the upper left corner (`isRegionPressed` 0x2e388e). The device screen has 569 x 320: its right strip does nothing | the same |
| | Back | on release the application goes to the background (`nativeNotifyPause`) | nothing |
| | Menu | nothing | the same |
| Main menu | Back | on a page the touch on `btnBack`; at the root the application goes to the background (`SetPause`) | the same; at the root nothing (MENUS.md "Android Back and Menu keys") |
| | Menu | nothing | the same; in a question it says No (OG-705) |

No flag is saved: every start has the whole movie and the same 7 seconds. `StartupMovieSkip` and `StartupSplashTap`
(startup_movie_skip.h) hold the rules.

Three things are the port's own. Enter, Space and the gamepad's A show the skip button and then press it, and they end the
splash. The button's picture is drawn by the port, because the original's `skip.png` is a resource of the APK and not in the
game data. The size of the button's frame (45 x 40 units around a picture of 25) is an assumption: the frame is Android's
own, and its size differs between phones.

`startup_input` (tests/startup_input.cpp) checks the rules, and `startup_input_game` plays them in the program by window
messages, with a second start over the same save folder, windows of other shapes and the window closed in every stage. `--focus-pause-smoke-test`
takes the focus away with the button shown, and `--menu-keys-smoke-test` presses Back and Menu on the main menu.

## Pause and resume (OG-724)

The original's activity is paused when its window loses the focus or is hidden. The Java side stops every sound and calls
the native side; addresses are libsanangeles.so's.

| Step | Original | Port |
| --- | --- | --- |
| Focus lost, `onPause` | `GameGLSurfaceView.onWindowFocusChanged(false)` / `Gangstar.pause` (once, `isPaused`): `GLMediaPlayer.stopAllSounds`, `nativePause` 0x2d13f5, `moveTaskToBack` | `RetailApplication::pause`; the window is not minimised |
| Pause | `appPause` 0x2d2731, `Application::Pause` 0x2d4269: `StateMachine::sleep` 0x2d6305 (every state's is empty), then with `GSLoading::isGameLoaded` 0x2e2b19 `SaveGame::SampleAndSave` 0x344821 to Gangstar2.sav | the same |
| Paused | `onDrawFrame` sleeps 20 ms: no update, no picture | no frame |
| Focus back | `Gangstar.resume`, `nativeResume` 0x2d13d9; the next `appRun` 0x2d269d runs `Application::Resume` 0x2d4e89 and no `Application::Update` | `RetailApplication::resume`, a frame without an update |
| Resume 1 | a texture reload with the splash's loading picture (`StartGlobalResuming` 0x2d4209), always pending because the surface is new | none: a window keeps its textures |
| Resume 2 | `PlayerTest::Stop` 0x301a3d unless +0xf0 bit 0 is set or the HUD is locked; `lastUpdateTime` +0x5c = now; `TouchScreenBase::clear` 0x34c399; `StateMachine::wakeup` 0x2d61cd (`GS3DStuff::wakeup` 0x2dc32d: `lastTime` = now) | the same |
| Resume 3 | minimap visible 0x323621 and HUD not locked 0x3235f5: `pushState<GSInGameMenu>` 0x2d40ad; else `MenuManager::isInGameMenu` 0x2e3f15: `popTo("Map", false, true)` 0x2e6419; else `resumeAllSounds` 0x352dc9, but never while a reload is pending | the same, without the last |
| Resume 4 | `GlobalResumingUpdate` 0x2d4bc1: `playLowFpsMusic(29, true)` with GSSplash or GSMainMenu on top | the same |

What the player finds after the return:

| State | Saved | Afterwards |
| --- | --- | --- |
| Intro movie | no | `MyVideoView.VideoPause` / `VideoResume`: the movie goes on from its position, without the skip button; the native side is not called |
| Logo, splash, main menu | no | as before; the music starts again |
| Loading | from step 11 of `GS3DStuff::load` on (`setGameLoaded`) | goes on |
| Playing, on foot or in a car | yes | the pause menu |
| Cinematic | yes | goes on, without the sounds that were playing |
| Pause menu | yes | its Map; the pages and questions over it are closed |
| Weapon shop, rental, repair, bribe, blocking tutorial, failure screen | yes | as before |
| Prison | yes | the pause menu |

A caption (`Tutorial`) over the game does not keep the pause menu away: the Map comes over it.

**A caption closed while the pause menu opens** (OG-750, a deliberate deviation). `GSInGameMenu::ctor` counts the open
pages (`getDepth` 0x2e28de), the caption too, and pushes the Map 150 ms later. The pause ends when the count is back at that
number (0x2e27f4). In the original, a caption that the player closes within the 150 ms makes the Map itself the counted
page: the pause ends at the next update, the game runs, and the Map stays open over it. The Android Back and Menu keys do
not lead out: they open a second pause menu, whose end finds the same Map again. Only a finger on the Map's own back
button does. The original's code, executed, does all of this. On a phone it takes an interruption; on a PC every
Alt+Tab followed by a click on the caption would do it, and a question that opened over that Map left the keys no way out.
The port corrects the count just before it pushes the Map: never more than the pages that are open then. The pause is then
the plain pause, one Back leads out of it, and nothing else changes: without a caption closed in that time the number is
the original's.

The save has no other condition. `Application::Quit` 0x2d4cd0 leaves it out in Mission state 4, `Pause` does not. The
port writes the same file through the same `retailSampleAndSave`, and replaces the old file only when the new one is
complete. A file that cannot be written is reported on stderr and the game goes on; the original ignores it.

**The Windows events** (`WindowPause`, window_pause.h). The application is paused while any of these holds:

| Reason | Begins | Ends |
| --- | --- | --- |
| another window is active | `WM_ACTIVATE` `WA_INACTIVE` | `WM_ACTIVATE` active |
| minimised | `WM_SIZE` `SIZE_MINIMIZED` | `SIZE_RESTORED`, `SIZE_MAXIMIZED` |
| Windows is locked | `WM_WTSSESSION_CHANGE` `WTS_SESSION_LOCK` | `WTS_SESSION_UNLOCK` |
| sleep | `WM_POWERBROADCAST` `PBT_APMSUSPEND` | `PBT_APMRESUMEAUTOMATIC`, `PBT_APMRESUMESUSPEND` |

- `WM_KILLFOCUS` and `WM_ACTIVATEAPP` are not used: both come with `WM_ACTIVATE`. `WM_KILLFOCUS` still lets the keys go.
- A quick Alt+Tab, over before the next frame, is a pause and a resume: the original gets both calls too.
- Moving the window, its size and other windows in front of it are no loss of the focus.
- A game that starts without the focus plays until it has had it and loses it.
- The handlers only note the reason. The frame loop pauses and resumes, never inside an update.
- With a display device that is being recovered the pause runs at once and the resume waits (VULKAN_RECOVERY.md).
- **Automated runs do not listen**: every `--*-smoke-test`, and every run whose window is made in the background
  (`backgroundWindowRequested`). The run's mode decides, not the focus.

**The end of the Windows session** (OG-750): sign out, shutdown and restart. `WM_QUERYENDSESSION` is answered with yes and
saves nothing, since another program can still say no. `WM_ENDSESSION` with TRUE saves as closing the window does, inside
the message: Windows may end the process as soon as it is answered, and waits about five seconds for the answer. If the
process lives on, the message loop ends as after a close, which at most writes the same bytes again. Automated runs ignore it, apart
from the end of the loop. During the loading nothing is saved before `setGameLoaded`, as with a close.

**Closing the window** (OG-739): `RetailApplication::saveOnQuit`, `Application::Quit` 0x2d4cda and 0x2d4dfc..0x2d4e22. A
loaded game is saved unless the Mission's state is 4, which is every running mission. The Android activity is always paused
before it ends (`onPause`; Java never calls `nativeDone`, and the only other caller of `Quit` is the main menu's own question,
0x2ea722, where no game is loaded), so the original has saved in state 4 too by then. The port does the same:
`Application::Pause` first, then the Quit, which writes the same bytes again or, in state 4, keeps the pause's save. A close
of the game that is already paused is the Quit alone. A smoke's end is no close of the window.

`--focus-pause-smoke-test` (ctest `focus_pause_session`, `focus_pause_prison`) sends the messages to
its own window in every state above and compares the save with the game's state, byte for byte. In the same states it
closes the window, ends the Windows session, and loses the display device or the swapchain while the game is away. It also
closes a caption while the pause menu opens. It never activates the window. `OPENGANGSTAR_OG724_SOAK=<seed>:<frames>[:1]` does it at random times under the random input of the other soaks.
`window_pause_test` holds the reasons, `retail_application_test` the order of the calls.

## A damaged car (OG-536)

`--car-damage-smoke-test` (ctest `retail_session_car_damage`) continues a game on the street and shoots a car of the traffic with
the player's own gun until the car burns, explodes and is gone. It writes nothing into the car. Every frame's draws of that car
are compared with the rules of `Vehicle::Update` 0x313b01, `explode` 0x3130a1 and `postExplosion` 0x30a2ad:

| Stage | Begins | Drawn |
| --- | --- | --- |
| intact | | body and wheels with `car_texture.tga`, white |
| damaged | health / full health < 0.3 | body and wheels with `car_texture_damage.tga`, smoke (type 25) |
| burning | health 0 or less | the same with fire (type 13) |
| exploding | 5000 ms of burning | colour 25, 25, 35, lighting flag off, the interior too |
| wreck | the explosion's animation ends; it lies for 5000 ms (VEHICLE.md "The wreck of a car that was never repaired") | no wheels |
| fading | the fade timer passes 0 | type 25, alpha 255 to 0 in 3000 ms, then the car is gone |

The wheels change with the body because `prepareMaterial` 0x2a2cb1 gives nodes that name the same material one material of
the scene's library.

The smoke also compares, in every frame, the layer-0 textures in the order in which `drawAll` 0x2d87a9 sorted the actors'
materials with the textures of the draws that reach the device. Until OG-536 they differed for a damaged car: the sort read the
texture that `setTexture` stored (OG-599), but `SessionFrameRenderer` drew the one of the car's file, so a damaged car looked
new. The original's material renderers bind the stored word (SOLID 0x2cbea9 passes `*(material + 8)` to `setTexture` 0x2c6df5).

## A completed achievement (OG-581)

`--achievement-smoke-test` (ctest `retail_session_achievement`) continues a save with 9 of 10 kills for achievement 15 and 99 of
100 for achievement 19. The player shoots one passer-by, which completes both in one update: `AchievementManager::recordDeath`
0x345ba5 counts statistic 2 before statistic 1, so 15 comes first. The smoke then checks what `ScriptManager::update`
0x33f511 does with them:

- The popup (widget 10) shows the retail texts 0x308c and the achievement's title, the icon frame `performance` and starts sound 0xd9.
- It stays for 5000 ms, which is 152 updates of 33 ms. The next popup comes one update after the first one goes.
- After the quit to the main menu and Continue both achievements are complete. No popup comes, not even after one more kill.

`Menus::Achievement::SetAchievement` 0x2e7d51 takes the icon of a category 3 to 12 from the table of the help pages, which
follows its own three entries. `newmenu.swf` has those ten frame labels in `widgetHelp.icon`, but not one of them in
`widgetAchievement.anim.icon`, so `GotoFrame` would leave the popup's icon as it was. `Achievements.gmap` has only the categories 0 to
2, so the game never gets there.

## Tests

`retail_state_machine` compares, against `retail_state_machine_original.inc` (234 rows, unicorn
over the original ELF): the stack ordering of switch / push / pop / update / draw / isDrawable /
~StateMachine over recording stub states (ctor, dtor, pause, resume, deleting destructor), the
GSLoading ctor / dtor / draw callees with and without `m_background`, every progress frame of 17
percents (0 .. INT_MAX, INT_MIN), the `switchState<GS3DStuff>` order over GSLoading, GS3DStuff's
constructor fields, isDrawable / isKindOf, resume / wakeup, a push and pop over GS3DStuff and the
`~GS3DStuff` detach; and the four menu-push refusals. `retail_state_machine_assets` reads
`./splash.bsprite` (23 frames; the last progress frame is 22). `retail_world_session_assets`,
`world_host_player_assets` and `world_host_npc_assets` run the session through `enterLoading` and
`update(ms)`.

`retail_gs3dstuff_update` compares `RetailGS3DStuff::update` against
`retail_gs3dstuff_update_original.inc` (186 rows, unicorn over the original ELF,
`build/reviews/OG-250/og250_update.py`): five frames over real GameObjectManager lists, a real b2World
and the session's step state (door vehicle set / clear, despawn replacement and NULL, visible /
hidden, type 3, pickable flag, in-vehicle and carState gates, the drawable / word24 transition),
section by section and every row; plus `retailD2iz` edge cases and the NULL machine.

The oracle filters the std::vector buffer allocations (STLport growth 4 / 8 / 16 bytes); the native
comparison skips the allocator lines, the entry markers of functions whose first callee is logged,
and the SoundManager / PlayerTest getters.

## OG-284: the production world session

startup_loop.cpp constructs the application's `RetailWorldSession` at the MainMenu Continue / New Game load start. Until OG-746 a
second game, CityRender, stood beside it and `--retail-session` or `OPENGANGSTAR_RETAIL_SESSION=1` chose the session. The
option is still accepted and does nothing; the variable is not read.

`ApplicationWorld` (application_world.h) holds, in Application::Init 0x2d5591 order, the owners
`RetailApplication` does not hold yet: the CNullDriver option word, Application +0x58 (Init 0x2d56f0 stores 60), the
MaterialRenderer registry with the GameSWF handler (id 27) and `s_materialRenderer`, the SoundManager
(`RetailAudio` with Preferences::LoadAndApply's bus volumes), the CameraManager, the MainMenu +0x68 byte
(Menus::MainMenu::Notify 0x2ea478: 1 for Continue only), CHudManager (`RetailHud` over `./huds.bsprite`) and
bIsInCutscene, irr::os::Randomizer, the lrand48 stream, GSFailure's cutscene statics and the K21 `RetailWorldAi`.
They are not RetailApplication members yet. The application's
StateMachine, StringManager, video driver state, orientation, sprite globals and `RetailApplicationLoadingScreen`
(OG-284b) are RetailApplication's and are lent as they are; the MenuManager is MenuRuntime's.

The owner rows whose original object is the world's are facades that resolve the session per call (it is built
after them): K15 `RetailExplosionHost` (every row to `explosionHost()`), K04 `SetMaterialFiltering` 0x2dc4a9 (the
step-9 `RetailWorldPlayerContext`), Weapon::playReloadSound 0x330acd (`npcHost().weaponState`), K05
`RetailWorldPlayerCombat` (built at the first call over the K18 combat, Character statics, K05
`playerFrame()` and K17 host), K04 `RetailWorldPlayerRespawn` (over a `RetailWorldSessionScriptGameOwners` view,
the K33 objects and the K14 host), and the CHudManager +0x24 / +0x28 / +0x50 / +0x54 controls with CControlManager
+8 (`RetailWorldHudControlBinding`, built with the session because their EventManager / CControlManager are the
session host's). A row reached before its object exists throws `std::logic_error` naming the original function.
After construction the session's `applicationStates()` are bound to `application.gsMenus()`, and the session
host's ScriptManager (`RetailWorldScriptManagerInstanceBinding` over the K29 / K31 hosts) is bound into both the
session and the application (`bindScriptManager`). MenuRuntime gets `bindManagerOwners(touch, stateMachine)`.

Load start: `ApplicationWorld`, `MenuRuntime::enterGame`, `enterLoading()` (switchState<GSLoading> 0x2e7479).
OG-345: the lrand48 stream and irr::os::Randomizer are borrowed: presentImages' `gameRandom48` (seeded once at the
Application::Init point, 0x2d56ea `srand48(device->getTimer()->getRealTime())`, RANDOM48.md) and
`retailApplicationRandomizer()`. Building an ApplicationWorld does not reseed.
Per frame (`updateWorld`): Application::_Update 0x2d4a00 with the int milliseconds (fraction carried), i.e.
the IUpdatables Init registered (OG-288: CHudManager's components, EventManager::update 0x3549e1, CHudManager::update
0x324399; later IUpdatables such as SoundManager are not composed), then `RetailWorldSession::update`, then
MenuManager::update 0x2e4e7d; then `drawState` (OG-288: the composed Application::_Draw) unless the top state changed. Application::Update 0x2d5168 compares the top state pointer;
the decompiled StateMachine keeps its stack private, so only the session's GSLoading -> GS3DStuff switch skips the
draw (a GS* menu push / pop still draws on its change frame: documented gap). Shutdown: the session is destroyed
(popping its states, while the application's ScriptManager binding is still bound for the GS* menu dtors), then the
application binding is cleared, before the menu runtime and the application.

The opening smoke as it was first (`--opening-smoke-test`, fresh save directory: New Game): GSLoading steps
0..13 complete over the retail data, steps 14..16 count, update 34 switches to GS3DStuff. Stops, recorded strictly:
* `_Draw`, update 1: `ASprite::PaintModule 0x349e15` setTransform(1, s_global_transform) under Init's (-0.375,
  -0.375) translation is not rasterised (GL_LINEAR draw2DImage 0x2c5a91; OG-337).
* `_Update`, update 35 (the first GS3DStuff::update; the smoke runs _Update only after the draw stop):
  `ScriptManager::setState 0x33f1ed` has no native owner (OG-327).

## OG-288: the application HUD and menu routing

Application::_Update 0x2d4a01 runs the IUpdatables in registration order: InitWin32's TouchScreenWin32 /
AccelerometerWin32 (not composed: `Win32TouchInput` is polled by the caller), then the CHudManager components
(regUpdatableComponents 0x32399c, called from the CHudManager ctor 0x3253c4 inside Init: `RetailHud::update` over
`ApplicationWorld::hudFrame`, its MenuManager::setText calls applied with `MenuRuntime::setText`), the EventManager
(0x2d56c0), CHudManager (0x2d56c8: `RetailWorldHud::update`, CHudManager::update 0x324399), and later the SoundManager
(startSoundThread from GS3DStuff::load 0x2deb18; not composed, OG-290). Then stateMachine->update, then
MenuManager::update 0x2e4e7d (`RetailMenuManager::update`). Correction: MenuManager::update's only caller is _Update
0x2d4a42; GS3DStuff::update 0x2e078d does not call it. `RetailHud::bindInput` (`RetailWorldHudInput`) and the Reward
were already bound by the session ctor.

`hudFrame` reads the original's owners each frame: PlayerTest::GetPlayer (the session's Player, NULL before load step 9),
Character getHealth / getMaxHealth (vt+0x50 / +0x4c), contextArmor[context], +0x1a4 cash, CarBar's flags240 & 0x400 and
getVehicle with Vehicle::getHealth 0x307b69 / getMaxHealth 0x307b61 (the Vehicle's tuning), `RetailWorldHud::ammoWeapon`,
ScriptManager::isInCinematic, WantedLevelManager +8 / +72, and MiniMap's followed object
(`RetailWorldSession::minimapFollowed`, NULL until set), the CameraManager look-at / position and the tracked
LevelObjects (id = the object, `retailMinimapObjectId`; category = getSpawnType, Item +88 / unlocked).

Application::_Draw 0x2d4fe1 (verified) is composed in `drawState`: `StateMachine::isDrawable`, the black clear, the
scene manager's update(-123456.0f, false) (vt+0xc8 at 0x2d5054, CCustomSceneManager::update 0x2d7179; unconditional;
OG-358: `RetailWorldSessionBoundary::updateScene` over the session's virtual timer, SCENE_MANAGER.md "update"), the
scene manager's drawAll when Application +0x68 is set (throws: not composed, OG-343), the scene drawables (the
StateMachine IDrawable registered by Init: `StateMachine::draw`; GSLoading's list is rasterised), beginScene2D, the HUD
drawables (`RetailHud::draw(frame, spriteGlobals)`; PaintFrame through `retailSpritePaintFrameImages` and
`retailDriverDraw2DImage` over `./huds.bmp`; tinted, clipped, Map and rectangle paints: HUD.md OG-666; the RetroEffect +132
external runs RetroEffect::draw2d 0x32abe8's hidden path, MenuManager +0x1a4 widget 29 Hide(true) when visible (a NULL
widget 29, count +0x1a8 at most 29, throws: the original reads NULL +0x10), and its visible path adds the film over the
scene (OG-695, `RetailRetroEffect`)), `StateMachine::draw2d`, ScriptManager::draw 0x33fe71 (OG-354, `RetailWorldScriptManagerDraw`, retail_script_manager_draw.h: the original dispatch; AnimObject / skip button paints rasterised; OG-361: drawFade, the Mission rectangles and the Revive Cash draw through `RetailVideoDriver2D`, retail_video_rect.h, the IVideoDriver 2D state the HUD drawables and the GS* states' draw2DRectangle share),
endScene2D, MenuManager::draw 0x2e4695 (nothing while +0xc4 all hidden and +0x194 no text; the Map view +0x44 throws;
else `MenuRuntime::draw` over the frame), present.

`ApplicationWorld` also binds `RetailHud::bindControls` (`RetailControlHudDrawables` over the four controls; the binding
outlives the world, as unbinding throws while an IHud is visible), `MenuRuntime::bindSoundManager(&audio)` (MenuManager's
playEx on the application SoundManager), `MenuRuntime::bindGameLoaded(loader().gameLoadedWord())` and
`RetailApplicationGSMenus::bindWorldRows` (the Player / Vehicle / Achievement rows) and, since OG-353,
`RetailApplicationGSMenus::bindWorldOwners(&world->hud(), &audio, &camera)`; the dtor unbinds the last four before the
session dies. The MaterialRenderer registry is MenuRuntime's renderer's (`MenuRuntime::materialRenderers`, one
registry; id 27 built once).

OG-353: the GS* menus' CHudManager / SoundManager / CameraManager callees are no longer `RetailApplicationWorldRows`
facades in ApplicationWorld. `RetailApplicationGSMenus` calls the bound owners itself: CHudManager::hide 0x323d69 / show
0x3235b1 / lock 0x3235e5 / unlock 0x3235ed on the session's K11 `RetailWorldHud` (the CHudManager view of the
application's `RetailHud` with bIsInCutscene, CDrivingHud::show's Player read and the accelerometer controls; built in
the RetailWorldSession constructor, so it lives as long as the world), SoundManager::pauseAllSounds 0x353349 /
resumeAllSounds 0x352dc9 and the +0x8c-bracketed playEx 0x352b69 (GSInGameMenu::update 0x2e27b8..0x2e27d6: `strb 1,
[sm, #0x8c]`; `playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL)`; `strb 0, [sm, #0x8c]`) on `RetailAudio`, and
CameraManager::setTouchScreenInputs 0x331de5 (+0x98) on `RetailCameraManager`. The three are bound together (a
partial binding throws `std::invalid_argument`); unbound, each row throws `std::logic_error` naming the callee and
`bindWorldOwners`. OG-290 moves the owners into RetailApplication.

Switch-on opening smoke after OG-288 (with OG-337): `_Update` runs 400 updates without a stop (GS3DStuff at update 34;
the HUD updatables run in every GS3DStuff frame). `_Draw` stops at update 1 (GSLoading) right after the clear, at
the scene manager update 0x2d5054 (`Application::_Draw 0x2d4fe1: ISceneManager::update ... is not composed on the
application path.`; GSLoading draws completed 0). Behind it, with that layer composed, the next stop is after the HUD
layer and StateMachine::draw2d, was `ScriptManager::draw 0x33fe71`, which OG-354 ports (the ScriptManager is not paused during the load). _Update's tail after
MenuManager::update (0x2d4a46..0x2d4a62: getVideoDriver, getSceneManager, then scene manager vt+0x120
CSceneManager::getParameters with the result unused) has no effect and is not composed.

OG-358: the scene manager update is composed (SCENE_MANAGER.md "update"). The switch-on smoke's `_Draw` now passes it at
update 1 (GSLoading step 1: the root walk is RetailActorGraph's root), completes the GSLoading draw (draws completed 1)
and stops at `ScriptManager::draw 0x33fe71 (cinematic bars, AnimObjects, fade, Mission::draw, skip button, Revive) is
not ported.` `_Update` still runs 400 updates without a stop (GS3DStuff at update 34). Behind ScriptManager::draw, the
scene update itself stops strictly from GS3DStuff::load step 3 on (the city node; tests/world_session.cpp).

OG-366 (with OG-354 ScriptManager::draw on the base): the root walk runs over the root's one Children list
(SCENE_MANAGER.md "The root's Children"). The switch-on smoke completes 3 GSLoading draws, then `_Draw` stops in the
scene update at the city node's OnAnimate (`ISceneNode::OnAnimate 0x273335 on GS3DStuff::loadCityPart 0x2df1f5's city
node ...`); `_Update` still runs 400 updates without a stop (GS3DStuff at update 34).

OG-343: `_Draw`'s `scene->update` / `drawAll` are not called on the switch-on path. The scene manager's
render lists have a native owner (`RetailSceneManager`, SCENE_MANAGER.md) and the BulletTraceManager
routes through it, but the root walk, the camera's OnRegisterSceneNode 0x256fbd and the 3D frame are
not yet owned (SCENE_MANAGER.md "Switch-on path: what is drawn").

## OG-649: Vehicle::initializeDriver of an occupied car

`GS3DStuff::update` runs `Vehicle::initializeDriver` 0x30a8bd on `GS3DStuff::s_vehicle`, which the Player's
`PlayerTest::updateCarInteraction` stores when it starts to open a car door. The session now runs every branch:

1. +344 bit 0x800 set and no name (+0x1c): `Vehicle::resetDriver` 0x30a1fd. `GameObjectManager::spawnNPCInVehicle`
   0x316331 spawns the +968 / +972 driver and `Vehicle::setDriver` 0x308e49 stores +696, +968 and +972.
2. +696 set: `Character::positionInVehicle(true)` 0x2f4a79. An NPC runs the K19 body
   `RetailWorldNpcCombatBindings::positionInVehicle` (OG-326, 160 original cases); the Player runs the K07 one. Before
   OG-649 the NPC case threw, although its body existed.
3. +696 read again: `Character::show` 0x2f4659, which is `RetailCharacter::show` (OG-349) for both. The old stop for a
   Player driver is gone too.

`RetailWorldGs3dOwners::npcBindings` is the new owner. `RetailWorldSession::gs3d()` gives tests the part.

For a driver, `Character::show` places the body at the same left door seat that `positionInVehicle(true)` just stored, so
the final state alone cannot tell whether step 2 ran for an NPC. A driver whose +188 is NULL can: step 2 dereferences it
(0x2f4a8c) before step 3 shows the driver, and the test checks that.

What follows was run over the retail world for the left door, the right door and a police driver (metatype 48). The
Player pulls or ejects the driver, `Character::hijacked` 0x2f64b9 releases the driver from the car, the Player is seated
and becomes +696, and the driver gets up and reacts. No step of the theft stops, also when the driver is named, dies or
is despawned before being pulled out.

A driver that `spawnNPCInVehicle` spawned and that then dies and lies down fades like any other NPC (OG-663). The fade
in `NPC::Update` 0x3007f4 reads NPC +420, which only `NPC::clean` 0x2fd869 initialises, and `spawnNPCInVehicle` never runs
`clean`: the original reads an uninitialised heap word there. The port starts +420 at -5000, a recorded deviation (NPC.md
"OG-663").

Tests: `world_host_npc_assets` (`initializeDriver`) checks a low and a tall retail Vehicle, with no driver, a spawned
driver, a kept driver and the Player as driver: +696 / +968 / +972, +188, the body's XForm bit for bit against the
literal seat arithmetic, +4 bit 2, the scene and shadow visibility, the seat rotation and the GameObjectManager list.
