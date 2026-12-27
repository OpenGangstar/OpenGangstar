
# Wanted level (OG-121)

`retail_wanted.h/.cpp` ports the original `WantedLevelManager` (WantedLevelManager.cpp, an 80-byte
singleton, every function `matched` in the decompilation). `retail_hud` ports its HUD component,
`WantedMeter` (WantedMeter.cpp). `RetailWantedState` (retail_mission.h) is the one wanted-level
owner. It holds the manager, and the native world and the Script VM drive the manager through it.

## Ported functions

| Original | Address | Port |
| --- | --- | --- |
| `WantedLevelManager()` | 0x342b09 | field initialisers plus `construct(host)`, which runs attach(22), attach(16), attach(19) |
| `onEvent` | 0x343141 | `RetailWantedLevelManager::onEvent(RetailWantedEvent, host)` |
| `update(double)` | 0x342fc9 | `update(elapsedMs, host)` |
| `_processWantedLevel` | 0x342e05 | `processWantedLevel(host)` |
| `storeWantedLevel`, `lock`, `unlock` | 0x342a5d, 0x342a71, 0x342a81 | same names |
| `restoreWantedLevel`, `resetWantedLevel` | 0x342f4d, 0x342f7d | same names |
| `clean` | 0x342ad5 | `clean(host)`: detach(22), detach(16), detach(19) |
| Script opcodes 96/97/98 body (Script.cpp) | 0x33a44e / 0x33a4de / 0x33a356 | `scriptSetWantedLevel`: clamp 0..5, store +8, process |
| SpawnPoint cop limit (`SpawnPoint::spawn` 0x3067d5 reads +8) | - | `copLimit()` |
| `WantedMeter(ASprite*, int)` | 0x32c961 | `RetailHudWantedMeter(sprite, animation)` |
| `WantedMeter::update(double)` | 0x32c851 | `RetailHudWantedMeter::update(sprite, copCount)` |
| `WantedMeter::draw2d` | 0x32c7fd | `RetailHudWantedMeter::draw2d(sprite, level, out)` |
| `setWantedLevel`, `resetTimer` (inline) | - | same names |

Manager fields keep their original offsets: +8 `level`, +12 `previousLevel` (the decompilation's
`lockedLevel`: the level before the last change, or the lock level), +16 `crimeCount`,
+20 `assaultCount`, +24..+36 the stored copies, +40 `escapeDelayMs` (10000), +48 `blinkDelayMs`
(5000), +56 `escapeElapsedMs`, +64 `blinkElapsedMs`, +72 `copCount`, +76 `startEscape`,
+77 `escaping`, +78 `blinking`, +79 `locked`. The static `s_bTutoWantedLevel` is `tutorialShown`.
Only one manager exists, and SaveGame block 7 stores that flag.

## Behaviour

- **Rise.** onEvent first copies +8 into +12. EvPlayer (22) clears +56, then by state: 0 increments
  +16; 3, 4 and 5 raise the level to at least 1; 7 increments +20 and, like 6 and 8, raises the
  level to at least 2. After any handled event, a player context word (+428) of 1 sets the level to
  0. Otherwise the ladder runs: +16 > 2 gives 1, then 2; +16 > 7 or +20 > 2 gives 3; > 13 or > 5
  gives 4; > 19 or > 9 gives 5. `_processWantedLevel` then runs.
- **Cops.** EvNPC (16) from a category-3 NPC and EvNPCVehicle (19) count cops into +72: state or
  type 18 adds one and sets +76, 19 removes one. Each change prints its `%i cops` line. An EvNPC from
  another category returns before the ladder. Other states, and event ids the manager is not attached
  to, still run the ladder.
- **_processWantedLevel.** While locked, it copies +12 into +8 and does nothing else. If the level
  did not change, it returns. On a rise it shows the one-time tutorial (0x3080/0x3081, then
  GSBlockingTutorial), but only when the tutorial has not been shown, no cinematic plays and
  ScriptManager +78 is set. A rise also sets +76. In every case it calls
  `WantedMeter::setWantedLevel(+8)`. Level 0 raises EvWantedEscaped (24) and clears +16/+20. Any
  other level raises EvWantedLevelChanged (23) and loads the level table into +16/+20: 1 gives
  0/0, 2 gives 3/1, 3 gives 8/3, 4 gives 14/6, 5 gives 20/10. Finally it calls
  `recordWantedLevel(+8)`.
- **Decay (the blink phases).** While cops are counted, update resets the meter timer and clears
  +77/+78. When +76 is set, the next update clears +56 and starts the no-contact phase (+77). After
  +56 reaches 10000 ms (elapsed is added after the test), the meter timer becomes 1 and the blink
  phase starts (+78). After +64 reaches 5000 ms, the timer becomes 0 and +12 takes the level (unless
  locked). The level then drops by one. A level still above 0 sets +76 again; otherwise
  EvWantedEscaped is raised. A drop from 0 to -1 is clamped to 0 without a badge. Any other drop
  calls `recordBadgesEscaped(1)`. `_processWantedLevel` runs either way. Reaching 0 therefore raises
  EvWantedEscaped twice.
- **WantedMeter.** `update` (visible only) selects animations `frame + i`, or `frame + 5 + i` (the
  blinking stars) while +72 <= 0, and advances each AnimObject. `draw2d` (visible only) draws
  stars[0..+8). It reads the manager, not its own +76.

## Evidence

`port/build/reviews/OG-121/tools/og121_oracle.py` runs the original code under unicorn on the
`og123_emu.py` core: the WantedLevelManager.cpp text 0x342a5c-0x342bc0 and 0x342d18-0x3432b0, and
the WantedMeter.cpp text with the real HudElement, AnimObject and ASprite code over the real
`huds.bsprite`. Every callee outside that text is a recording endpoint that keeps its argument
values. That includes EventManager, MenuManager, StateMachine (through its GOT words),
AchievementManager, PlayerTest, ScriptManager, printf and the soft-float helpers. Any unhandled
callee fails the run. `og121_gen.py` writes `tests/retail_wanted_original.inc`, which holds numeric
data only. These scripts are scratch files and never a runtime dependency.

| Oracle | Cases | C++ test |
| --- | --- | --- |
| Manager scripts | 25 scripts, 834 steps: every EvPlayer state 0..9, the crime, assault and mixed ladders, context clear, foot/car cop counts, foreign categories and ids, pursuit-held decay, full decay from 5 at 1000 ms and 333 ms frames, decay at 0 (-1 clamp), crimes during decay, store/reset/lock/restore/unlock/clean, locked decay, out-of-range raw levels, the tutorial gate | `managerScripts`: each step's callee sequence (raise 23/24, attach/detach, tutorial, records, printf), fields +8..+79 (doubles bit-exact), s_bTuto, the meter level/timer and `copLimit()` |
| RetailWantedState replay | the 5 scripts made only of level stores, updates and category-3 EvNPC 18/19 (561 steps) | `wantedStateScripts`: raised ids, level, pursuit, blink phase, meter, drop result |
| Bound RetailWantedState (OG-162) | all 25 scripts (834 steps) through `bindHost`, `onEvent`, `update`, `resetWantedLevel` and `setLevel` | `boundStateScripts`: each step's callee sequence reaches the bound host; level, +72 and the meter match |
| WantedMeter | 8 cases (hidden/visible x +72 = 0, 1, 3, -1), 464 update+draw frames at levels 0..5 | `meterCases` (assets): ctor flags, frame, touch-region bits, star AnimObjects, star animation and frame bits after each update, 956 PaintFrame commands |
| HUD slot | walking show/hide, the +164 drawable | `hudIntegration` (assets) |

The run records 53 EvWantedLevelChanged, 11 EvWantedEscaped, 59 recordWantedLevel, 16
recordBadgesEscaped, 24 printf and one tutorial, and the meter timer is 1 on 158 steps. The existing
SpawnPoint oracle cases (SPAWN_POINT.md) take the cop limit as an input. `copLimit()` returns exactly
the original +8 on all 834 steps.

## Production binding

- Bind its host with `bindHost(&host)`, where the host implements `RetailWantedHost`:
  - `raise`: `RetailEventManager::raise` of EvWantedLevelChanged (23) / EvWantedEscaped (24). Those
    reach the AI cops (`RetailAiManager`, AI.md) and every other receiver of 23/24.
  - `attach` / `detach`: the EventManager registration of the manager for 22, 16 and 19.
  - `meterSetWantedLevel`, `meterResetTimer`, `meterSetTimer`: `RetailHud::wanted`.
  - `inCinematic`, `scriptTutorialsArmed`: the ScriptManager (isInCinematic, +78).
  - `showWantedTutorial`: `MenuManager::setTutorialIds(0x3080, 0x3081)`, then push
    GSBlockingTutorial.
  - `playerContextWord`: PlayerTest +428.
  - `recordWantedLevel`, `recordBadgesEscaped`: `RetailAchievements`.
  - `copCountMessage`: debug output only.
- **Construction.** Call `manager().construct(host)` once, when the WantedLevelManager singleton
  is first used (World load step 12, WORLD_LOAD.md). Call `clean(host)` when the world unloads.
- **Events in.** Deliver EvPlayer (22), EvNPC (16, with the NPC category) and EvNPCVehicle (19)
  from the EventManager to `manager().onEvent`. Once cops raise their own EvNPC 18/19,
  `setPursuers` must no longer be called; it is the native adapter for a world without them.
- **Update.** Call `update(elapsedMs)` once per GS3DStuff frame (GS3DStuff.cpp calls
  `WantedLevelManager::update` there).
- **Script VM.** Opcodes 90 and 96..98, the race store / reset / lock and the unlock / restore paths reach the manager.
- **Mission.** `resetWantedLevel()` is 0x342f7d. Opcode 96 (`setLevel(0)`) is not the same: it leaves +76/+77/+78 set.
- **AI.** `RetailAiWorld::wantedLevel()` is `manager().level`, and `processWantedLevel()` is
  `manager().processWantedLevel(host())`.
- **SpawnPoint.** `RetailSpawnPointHost::wantedCopLimit()` is `manager().copLimit()`.
- **HUD.** `RetailHud::Frame::wantedLevel` is `manager().level` and `wantedCopCount` is
  `manager().copCount`. `RetailHud` draws the meter in the +164 slot, after Cash.
- **Minimap, Item, Revive.** Read `manager().level`; it is the `WantedLevelManager+8` of their
  documents.

### OG-219: the production K32 hosts (world_host_wanted.h)

`RetailWorldWantedHost` is the world's `RetailWantedHost`: the K02 boundary returns it as
`wantedWorld()`, and `RetailSessionHost` (retail_session.cpp) binds its `RetailWantedState` to it
for all thirteen callees (OG-240). Its owners are dependencies
(`RetailWorldWantedOwners`); none is a default.

| Callee | Native owner |
| --- | --- |
| `raise(23/24)` | `RetailEventManager::raise(RetailEvent(id))` on the session's EventManager (Application +0x38): `RetailWorldWantedSession::events()` |
| `attach` / `detach` | `RetailEventManager::attach` / `detach` (22 / 16 / 19) with the WantedLevelManager receiver (`RetailSessionHost::wantedReceiver`, OG-278: `RetailWantedEventReceiver`, whose `onEvent` reads the producers' `RetailAiEvent` fields with `retailWantedEventFields`; tests/retail_wanted_events.cpp) |
| `meterSetWantedLevel`, `meterResetTimer`, `meterSetTimer` | K11: `RetailWorldHud::hud().wanted`, CHudManager +164 (`setWantedLevel` stores only values <= 5, `resetTimer` is +80 = 0, `meterSetTimer` is the +80 store) |
| `inCinematic` | `RetailSessionHost::inCinematic` (ScriptManager::isInCinematic 0x33d04d over +0x10) |
| `scriptTutorialsArmed` | `true`: ScriptManager::ScriptManager 0x33cfb9 stores +0x4e = 1 and nothing else writes it |
| `showWantedTutorial` | `RetailWorldWantedTutorial::setTutorialIds(0x3080, 0x3081)`, then `pushBlockingTutorial` (MenuManager::setTutorialIds 0x2e3e8d, StateMachine::pushState<GSBlockingTutorial> 0x3391f1). Owner: K38 / K42, the session's `RetailWorldSessionTutorial`; OG-351 pushes the native GSBlockingTutorial (STATE_MACHINE.md) on the application StateMachine |
| `playerContextWord` | `RetailWorldSessionBoundary::playerContext()` (PlayerTest::GetPlayer() +428; throws before step 9) |
| `recordWantedLevel` / `recordBadgesEscaped` | K13: `RetailWorldAchievements::state().recordWantedLevel` (0x345989) / `recordBadgesEscaped` (0x345a59) |
| `copCountMessage` | `printf` of the four .rodata formats (0x4329e0..0x432a28, `retailWantedCopCountFormats`), or the owners' `print` sink |

`RetailWorldWantedSessionBinding` is the `RetailWorldWantedSession` over a `RetailWorldSession`
resolved per call. OG-240 removed `RetailSessionHost::WantedHost`, which answered raise / attach /
detach / inCinematic / scriptTutorialsArmed itself: the K32 bodies are the only implementation, and
the session's WantedLevelManager reaches them through the boundary. `scriptTutorialsArmed` stays the
ScriptManager ctor's constant (0x33cfc4 `strb r1, [r0, r3]`, r1 = 1, r3 = 0x4e) until the K29
ScriptManager (OG-216) is on main; then it reads that owner's +0x4e.

`RetailWorldDriveWellVehicles<RetailVehicle>` is the production `RetailTravelHooks::driveWellVehicle`:
one `RetailDriveWellVehicleOf<RetailVehicle>` per genuine Vehicle, from a script-vehicle lookup that
is a K34 dependency. The 12 `RetailDriveWellHost` methods are `RetailDriveWellSlot::State`
(retail_mission.cpp, OG-166): the six Vehicle reads and the +511 store go through the adapter, and
WantedLevelManager +8 is `RetailWantedState::level()`. OG-219 ported the +511 store:
`RetailVehicle::setStopFlags`, the `strb` of `MissionConditionDriveWell::evaluate` at 0x3370b6
(`+511 &= ~2` after `bics` at 0x3370b4). The adapter no longer throws for it. The spy gauge calls
(showSpyGauge 0x323841, useDriveWellBGInSpyGauge 0x323831, useSpyBGInSpyGauge 0x323811,
Gauge::setPercentage 0x327f91) reach the bound CHudManager +152 SpyGauge (`RetailHud::spyGauge`,
OG-242), which production draws (OG-264).

**Removed fallback.** `RetailWantedState::NativeHost` is gone. `host()` throws `unbound host: ...` before `bindHost`.
Tests that drive a state without a world bind `tests/retail_wanted_test_host.h` (`RetailWantedTestHost`, the former
NativeHost answers).

- `playerContextWord = 0` stands in for PlayerTest +428.
- Its raise / attach / detach and its tutorial are counted as unbound.

The application then composes the K32 host over its RetailHud, achievements and tutorial owners.

**Evidence.** `world_host_wanted_assets` replays the original traces (`retail_wanted_original.inc`)
through a `RetailWantedState` bound to `RetailWorldWantedHost`. The owners are real:
- a `RetailEventManager`, with a listener on 23 and 24 and the manager receiver;
- `RetailWorldHud` over `RetailHud` with the retail `huds.bsprite`;
- `RetailWorldAchievements` over the retail catalogue.

24 of the 25 scripts replay, 820 steps. The 25th depends on the oracle's zeroed ScriptManager
+78. Each step checks:
- the ordered raise / tutorial / printf calls;
- the attached ids after the pending queues apply;
- stats 26 and 22;
- WantedMeter +76 / +80;
- fields +8..+79 and the double timers, bit for bit.

The test also checks the meter-reset sequence and the DriveWell adapter (one adapter per Vehicle,
evaluate's +511 store through `setStopFlags`). In `retail_world_session_assets`, the rig composes
the K32 host over the application RetailHud. There `switchPlayerContext0`'s resetWantedLevel sets
the WantedMeter +80 and +76 to 0. The load then stops at K11 `RetailPlayerHudPart::weaponHud`.

### OG-499: gunshots and gun kills

The original's wanted-level producers for the player's gun (build/reviews/OG-499/arm):

- `PlayerTest::shoot` 0x303b6d raises EvPlayer(22, 2) when Character::shoot fired (OG-496 already raised it).
  `WantedLevelManager::onEvent` 0x343141 has no state-2 case: it clears +56 and runs the ladder only. The level rises
  through the cop units: `CopController::onEvent` 0x341381 case 22 / 2 (fcmple at 0x3414c4 against literal
  0x4b095440 = 9000000.0f) and `CopVehicleController::onEvent` 0x341a3d case 22 / 2: when |player - unit|^2 <= 9000000
  cm^2 (30 m, z included), +8 below 1 takes 1 and `_processWantedLevel` 0x342e05 runs (0x34150a..0x341516,
  0x341cf8). The foot cop also runs NPC::attackTarget(the player or his car).
- A hit: `Character::shooted` 0x2f6b31 -> vt+0x84 `NPC::applyDamage` 0x2fed91 (only with +4 bit 2) ->
  `NPC::notifyAttacked` 0x2fed45: SetTarget(shooter), EvNPC {16, 9, npc}. The WantedLevelManager returns at once for a
  non-cop EvNPC and only runs the ladder for a cop's 9: a hit raises nothing by itself.
- A kill: `PlayerTest::Update` 0x304ec9's lock block (0x3051f0..0x305224): with +0x162 set and a target +0x108 whose
  vt+0x54 `Character::isDead` 0x2f1f1d holds, `PlayerTest::onObjectKilled` 0x304c05 (0x305700), then the release.
  Its NPC branch raises EvPlayer(22) 0 (+4 bit 7, +428 != 3: crime count), 7 (bit 7, +428 3: assault, level >= 2) or
  1 (no bit 7: nothing), after the kill line for +428 0..3. The other callers are PlayerTest::snipe 0x30595c,
  Vehicle::shoot 0x310d68 and ContactListener::Add 0x320be0.
- Mission scripts that silence the level do it through the manager itself (opcodes 96..98, store / reset / lock),
  so none of these paths needs its own suppression.

### OG-524: the SpawnPoint cops' CopControllers (police response)

The original's police response to a wanted level (build/reviews/OG-524/arm):

- `SpawnPoint::spawn` 0x3067d5 swaps a spawn for a cop while `s_spawnedCops` < WantedLevelManager +8 (a pedestrian
  group: FatCop 48, or Warden 161 with the player context 1; a car group: the police car 38), then
  `AIManager::addAI(npc, 0)` 0x340455 gives the NPC its controller by NPC +428: 0 / 6 CivPassive (OG-501), 1
  and 2 CivAgressive, 3 Cop (whose onEvent(EvWantedLevelChanged) runs before the append), 5 Guard.
- `CopController` (ctor 0x341305, switchState 0x341139, onEvent 0x341381; table words in the ctor) attaches 23
  (EvWantedLevelChanged) and 24 (EvWantedEscaped). 23 with +8 > 0 pursues: setTarget(player), +356 |= 0x80, and 0x100
  from level 3. 22 / 2 within 30 m: NPC::attackTarget(the player or his car) and the raise to 1 (OG-499). 24 and 23 at
  level 0: clearOnAlert, switchState(1, 19).
- `NPC::_detect` 0x2ff181 (NPC::Update, +356 0x80): the target within NPC +388 (FatCop 9000000 = 30 m) and in sight
  (in the front cone unless +356 0x100) raises EvNPC {16, 18, npc} once (+356 |= 0x200). The WantedLevelManager counts
  a +428 3 NPC's 18 / 19 into +72 (no decay while +72 > 0). Lost sight: EvNPC 19, +356 &= ~0x240.
- CopController 1 / 0 on EvNPC 18 (also 6, 7, 9, 8, 2, 3, 21) -> state 8: setTarget(player), +356 |= 0x180, |=
  0x40000 at level <= 1 (Fists: NPC::equipWeapon), then NPC::goToVehicle 0x2fe169 (the arrest attempt) when the
  player is seated and no arrest was tried, else NPC::attackTarget(). State 8 -> 10 on 19 (runToLocation(player)),
  10 -> 2 on 1 (wait 5 s), 2 -> 1 on 5; 8 / 10 / 2 -> 8 on 18.
- `GS3DStuff::checkForDespawn` 0x2dd0c1 (0x2dd1d6..0x2dd262) keeps a live type-5 object with +428 3 and +356 0x200
  while it is less than 15000 cm (literal 0x2dd338) from GetPlayer()+4's position.
- `NPC::OnDespawn` 0x2fee69: with +356 0x200, EvNPC {16, 19, npc} and +356 &= ~0x200, then Character::OnDespawn (its
  clean: AIManager::removeAI).
- `CivAgressiveController` 0x3408a9 (+428 1 and 2): EvNPC 9 / 21 -> 8 (NPC::attackTarget(NPC +260), or
  getAttackableTarget's), 8 -> 6 (attackTarget(player)), 6 / 7 -> 2 (wait 2 s), 2 -> 1 on 5.

### OG-531: the SpawnPoint police cars' CopVehicleController (pursuit, siren and lights)

The original (build/reviews/OG-531/arm):

- `SpawnPoint::spawn` 0x3067d5's car part: a traffic group (3) gets setSpeed and `AIManager::addAI(vehicle, 0)`
  0x340398; Vehicle +240 3 (the police car, Structs::Car word 72) takes the `CopVehicleController` (ctor 0x34185d:
  the VehicleController ctor's switchState(1), one GetNextRandomPos lrand48; switchState 0x34171d; onEvent 0x341a3d),
  whose onEvent(EvWantedLevelChanged 23) runs before the append: wanted > 0 pursues the player (or his car):
  setAiTarget, +344 |= 0x2000 | (lrand48() & 1 ? 0x200000 : 0x100000); at 0 clearOnAlert and switchState(1).
- `Vehicle::_processAIFlags` 0x312c82 (Vehicle::Update) with +344 0x2000 and a target: within 3000 cm
  (dist2 < 9e6) and `LevelObject::canSeeLevelObject` 0x317381, the first sight sets 0x4000, raises EvNPCVehicle
  {19, 18, vehicle} (the WantedLevelManager counts it into +72; the controller goes to state 8: +776 = +188, 0x1000) and
  calls `Vehicle::playSiren` 0x312021 for a +240 3 car not driven by the player (SoundManager::playEx(241, loop),
  +344 bit 27). Within 1500 cm of a target slower than 10: 0x40000 and EvNPCVehicle 24 (state 4: the freeze), whose
  0x80 branch raises 23 on the next frame: the crew case (the driver disabled, `GameObjectManager::spawnNPCInVehicle`
  0x316331 (48, -1), `Character::getOutOfVehicle` 0x2f4ead(true, false)), clearOnAlert (`Vehicle::stopSiren` 0x308171
  clears bit 27), +344 = 0 and EvVehicleDeactivated (21: the controller goes). A lost sight raises EvNPCVehicle 19.
- `Vehicle::UpdatePhysic`'s siren tail: bit 27 on (0x30f266) shows the +884 node (Vehicle::grabSceneNode 0x310499's
  cop_lights.bdae pool node under the car's cop_lights-node: SetMaterialFlag(2, false) at the grab; on: flags 0x200 /
  2 off, type 13, setVisible(true), setLoop(true), jumpTo(start), setScale(1)); off (0x30f1ee) hides it and parks its
  timeline.
- `GS3DStuff::checkForDespawn` 0x2dd0c1 (0x2dd264..0x2dd318) keeps a live +240 3 car with +344 0x1000 while it is
  less than 15000 cm from GetPlayer()+4.

### OG-537: the police car crew (spawnNPCInVehicle, getOutOfVehicle, exitVehicle)

The original (games/gangstar-wch/src/game; ARM in build/reviews/OG-537/arm):

- `GameObjectManager::spawnNPCInVehicle` 0x316331 (vehicle, 48, -1): `spawnNPC(48, -1, -1)` (a given metatype draws
  no lrand48) -> `SpawnGameObject` 0x315a15 (a new NPC of the metatype, `GameObjectManager::Add` to list 0), `OnSpawn`
  (+4 |= 0x81 and 2, NPC::init, Character::initPhysic), `Character::initInVehicle` 0x2f48b1 and
  `AddGameObjectOfType` (s_type 5).
- `Character::initInVehicle` 0x2f48b1: hide; setVehicle (+188); `Vehicle::setDriver` 0x308e49 (+696; a non-player:
  +968 = metatype, +972 = Character +240); +236 |= 0x400; removeCollisions; SetPosition(the car's); the scene node
  rotation quaternion(0, 0, pi / 2) * quaternion(the car's absolute transformation); the body at the left door dummy
  + right * 118 (111 low) + front * 21 (11 low); setAnimation(Vehicle::getSeatedAnimation: low ? 25 : 24, 1).
- `Character::getOutOfVehicle` 0x2f4ead (true, false): vehicle->showHighlight(-1); +236 |= 0x10000;
  `Vehicle::immobilize`; +256 = 1; +236 &= ~0x400; SetPhysicInfo(the car's); show; positionInVehicle(left) (a
  non-player: the body at the seat point); setAnimation(left ? (low ? 15 : 13) : (low ? 16 : 14), doorAnimationScale,
  false, true); `Vehicle::openDoorFromInside`; the driver cleared when it is this.
- The exit clip's end (`Character::switchAnimation` 13 / 15 -> `Character::exitVehicle` 0x2f6001(true)): the car's
  +344 &= ~0x800, the driver cleared, an immobilized car mobilized (the player driving it: CControlManager::unlock);
  +236 &= ~0x30400; setAnimation(getSpecificAnimation(165), 1, true); SetRotation(rotationFromTo((0, 0, 1), the node's
  column 2) * GetRotation()); positionAtDoor(left) (quaternion(0, 0, pi) * quaternion(the door's absolute
  transformation), the body at the door's x / y); resetCollisions; setVehicle(0); +256 = 0; then for s_type 5 and NPC
  +428 3: `AIManager::removeAI` 0x3407e5 and `addAI(npc, 8)` 0x340455 (0x2f61a6..0x2f61bc): the CopController's
  switchState(8) (SetTarget(the player or his car), +356 |= 0x180, 0x40000 at level 1, goToVehicle at the seated
  player's first arrest, else `NPC::attackTarget` 0x2fe338). +289 (markExit) would add the controller and
  attackTarget instead; +428 <= 2 raises EvNPC 1.
- Its lifetime is a list-0 NPC's: NPC::Update, GS3DStuff::checkForDespawn, GameObjectManager::despawn 0x316579 ->
  OnDespawn -> `SpawnPoint::releaseSpawnObject` 0x306569 (the NPC joins the first empty pool entry; a cop decrements
  s_spawnedCops).

### OG-532: the arrest and the busted flow (NPC::_arrest, GSFailure, Revive, GSBustedMenu)

The original's chain, read from the ARM (llvm-objdump --mcpu=arm1136jf-s) and the decomp sources:

- `NPC::_detect` 0x2ff181's shared tail 0x2ff4ec..0x2ff51e: target == GetPlayer() (+4), distSq <= 40000 (fcmple at
  0x2ff506) and PlayerTest +0xf0 (+240) < 0 (bit 31) call `NPC::_arrest` 0x2fd6c1 (bl at 0x2ff51e). The 0x100
  (aggressive) branch runs it on every sighted frame when NPC +428 is 3; the other branch only on the first sighting
  (retailNpcDetect, OG-143).
- Bit 31 of +240 is Character::setAnimation 0x2f1d91's for the get-up 164 (PlayerTest::Update after a knockdown's -1,
  and Character::hijacked); switchCombatAnimation's 164 end clears it.
- `NPC::_arrest`: GetPlayer; +417 (0x1a1) set: +424 = 0; else `_SetTarget(NULL, true)` (0x2fd6de) and +424 (0x1a8) = 1
  (0x2fd6e8). The PlayerTest ctor stores +417 = 0 (literal 0x303a30) and nothing else in the library touches it.
- `ScriptManager::update`: not dead (0x33f5c6..0x33f5e0), Mission state not 6 (0x33f7d6), ldrb +424 (0x33f908) ->
  s_failure |= 2 (0x33f916), then pushState<GSFailure> (BUSTED: stop(0x77), SetAnim(6), playPriorityAudio(0x12)).
- `GSFailure::update`'s press: isDead (0x2e21a4..0x2e21b4) or +0x1a8 (0x2e21be / 0x2e21c2) -> 0x2e220c; +424 set
  (0x2e2214) -> AchievementManager::recordNbArrests 0x345a69 (0x2e22a4, stat 23); unless achievement 3 is complete and
  4 is not (0x2e2226 / 0x2e2232), respawnFromBustedOrDie(ldrb +0x1a8) (0x2e2244 / 0x2e2248): Revive(busted);
  PlayerTest::Respawn (0x2e226a: EvPlayer 11, +240 = 0 at 0x304a2e, +424 = 0 at 0x304a36, _SetTarget(NULL, false),
  wanted 0, health, the nearest list-2 metatype-125 teleport); the +4 bit 7 despawn loop; the camera; popState.
- `Revive(busted)`: penalty (wanted + 1) * 50 capped at the cash; waits while script 90 runs; text 0x305e; at its end,
  a positive `WeaponManager::getKeepWeaponsWhenBustedCost` 0x331a09 with `isRichAsCroesus` or the cash for it pushes
  GSBustedMenu (the weapons stay), else lockAllWeapons and armour 0.
- `GSBustedMenu` (ui/GSBustedMenu.cpp, RetailGSBustedMenu, OG-266): ctor TouchScreenBase::clear, ScriptManager::pause,
  CHudManager::hide, +8 = getDepth, +4 = the cost, hideTexts, "CopBribe" SetMessage(0x305f) / SetPrice, push; update
  waits while getDepth > +8; confirmed: sound 214 and subCash; refused: sound 219, lockAllWeapons, armour 0; popState;
  dtor showTexts, CHudManager::show, ScriptManager::resume.

## Native adaptations (checked)

- `setPursuers(count)` turns the native pursuer count into one category-3 EvNPC 18 or 19 event per
  cop, in the order the count moves. OG-524: only its change since the last call (the AIManager cops raise their own).
- `update()` returns true when the level dropped. The original returns void.
- `draw2d` throws for a level above 5. The original indexes past the five stars there.

## Limitations

- Script VM executions that pass no `RetailMissionHooks` (the travel-only sites) still have no
  WantedLevelManager. A wanted read there is the existing unbound error.
- A `RetailWantedState` with no bound host throws on its first callee (OG-219 removed `NativeHost`).
- ORIGINAL_COVERAGE.md is generated and was not regenerated here.

## OG-595: an officer or an attacker pulls the player out of the car

An unarmed officer or attacker goes to the car of a seated player and pulls the player out:

1. A CopController sends an officer (0x341139, 0x341381). NPC::Update's attack branch sends an unarmed attacker
   (retailNpcAttackTarget), mission fight NPCs and gang members alike.
2. NPC::Update 0x300178..0x300204: the walk again when the car moved, and the arrival. 0x2ffe34: the player got out meanwhile;
   +356 0x2000 goes and EvNPC 13 is raised.
3. Character::enterVehicle 0x2f50c9 at the closed door, Character::openVehicleDoor 0x2f4fed: clip 22 (left) or 23 (right), +236
   0x100000, the controls locked, the car immobilized and the player shown in the seat.
4. The clip's end: Character::throwOutDriver 0x2f4cf9 through `retailCharacterThrowOutDriver`. For the player this is Vehicle::Stop,
   the puller's clip 28 or 26 and PlayerTest::stopDriving(14, true) 0x304701.
5. PlayerTest +372 14, 15, 16: clip 32 on the player's Character clock with its root motion, finishedStopDriving 0x301df9 (controls
   back, the car mobilized), then the get-up: PlayerTest::Update 0x3053f6..0x305444 selects clip 164 (no clip, health above 0), which
   sets bit 31. Character::hijacked 0x2f64b9 is not part of it: its only caller, Character::switchMoveAnimation 0x2f6640, runs for
   an NPC driver.
6. NPC::_detect's arrest in the 164, as on foot (OG-532), or the attacker's punches. The car stands empty: no driver word, not
   immobilized, and the player can get in again.

Original behaviour that looks like a fault and is kept:

- LevelObject::canGoToPoint tests its ray at the height of the feet, under the box of the car. An officer who starts straight
  across from the door on the far side walks against the car and can stay there until the car or he moves.
- A second NPC who arrives at an open door does nothing until the door closes.
- Clip 28 is replaced by the run when the next event reaches the puller (canAnimationBeInterrupted 0x2f148d allows it).

## OG-596: keys answer the bribe dialog

A Windows adaptation, and a deviation. Menus::Dialog::GotFocus 0x2e8879 calls MenuManager::clearFocus (0x2e8892), and
MenuManager's navigation is off after enterGame, so in the original only a touch answers Menus::CopBribe. In the port Enter,
Space, gamepad A, Esc and gamepad B answer it too. They put a finger on btnYes or btnNo (CONTROLS.md "The menus by keyboard
and gamepad"), and the touch then takes the original's path. Without them a player with a keyboard or a gamepad could not
leave an arrest.

## Facts of the original that belonged to deleted sections

* SpawnPoint::spawn gives a pedestrian its controller at 0x306966 and a car its controller at 0x3069ba (AIManager::addAI).
* EvNPC 9 brings a CopController to state 8, with NPC +356 0x40180.
* NPC::acquireTarget's fallback without a target (+260) is GameObjectManager::getAttackableTarget 0x3160d9.
* The arrest in a car: CopController (0x341139, 0x341381) calls NPC::goToVehicle 0x2fe169 with the player's vehicle, and
  Character::enterVehicle 0x2f50c8 (0x2f5102, 0x2f5118) and Character::throwOutDriver (0x2f4d36, 0x2f4d6e) pull the player out. NPC::attackTarget() is 0x2ff5d1.
* The bribe: Application::_Update 0x2d4a01 runs StateMachine::update (0x2d4a38), then MenuManager::update (0x2d4a42, 0x2e4e7d)
  with MenuFX::Update (0x2e501e). A tap reaches Widgets::Dialog::OnEvent 0x2ee061 (0xb or 0xd) and Menus::Confirm::Notify
  0x2e7591. Menus::ConfirmPayment is 0x2ea221.
* ScriptManager::rewindRunningScripts 0x33ec05 rewinds the scripts that run, whatever the mission.
* A car that despawns while its crew is in its exit clip: Vehicle::OnDespawn's cleanTargets (0x310ec2, 0x30a4e8) stores the
  crew's +188 = NULL (Character::setVehicle 0x2f14ad), so exitVehicle takes its NULL path.
* PlayerTest::_SetTarget(NULL, true) calls NPC::notifyTargeted(false) of an old target of category 5 (0x301302..0x301308).
* A player who is thrown out has no collisions until the clip has ended (0x30558c), so he can come to stand behind a wall.
* PlayerTest::Update skips updateAnim while +0xf0 has 0x800 (0x304f92).
* Vehicle::closeDoor 0x30a58d sets only the transition byte. The closed word and sound 113 come with the end of the clip
  (Vehicle::onDoorClosed 0x3138d5).
* PlayerTest::stopDriving 0x304701 clears +376 before it raises EvPlayer 10. In a cinematic PlayerTest::getVehicle 0x301231
  then answers NULL to a GuardController that asks for the car, and LevelObject::canSeeLevelObject 0x317381 reads address 0
  (0x3174d0).
* A seated player: `NPC::_detect` tests PlayerTest::getVehicle (0x2ff350), and LevelObject::canSeeLevelObject leaves out the
  body of the driver it looks for (0x317758). Character::punch 0x2f73d0 spares a player whose +372 is set.
* PlayerTest::Stop is 0x301a3d.
