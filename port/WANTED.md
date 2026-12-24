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

- **Owner.** One `RetailWantedState`, the existing `CityRender::wanted`. Bind its host with
  `bindHost(&host)`, where the host implements `RetailWantedHost`:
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
- **Script VM.** Set `RetailMissionHooks::wanted = &city.wanted`. With it set, opcodes 90 and 96..98,
  the race store/reset/lock and the unlock/restore paths reach the manager.
- **Mission.** `RetailMissionHost::resetWantedLevel` should call `city.wanted.resetWantedLevel()`
  (0x342f7d). Before OG-162, vulkan.cpp called `setLevel(0)`. That is opcode 96, and it left
  +76/+77/+78 set.
- **AI.** `RetailAiWorld::wantedLevel()` is `manager().level`, and `processWantedLevel()` is
  `manager().processWantedLevel(host())`.
- **SpawnPoint.** `RetailSpawnPointHost::wantedCopLimit()` is `manager().copLimit()`.
- **HUD.** `RetailHud::Frame::wantedLevel` is `manager().level` and `wantedCopCount` is
  `manager().copCount`. `RetailHud` draws the meter in the +164 slot, after Cash.
- **Minimap, Item, Revive.** Read `manager().level`; it is the `WantedLevelManager+8` of their
  documents.

OG-121 wired none of this into vulkan.cpp. OG-162 binds it (below).

### OG-162: what vulkan.cpp binds

`bindCityWanted` runs when the world's `CityRender` is created (the singleton's first use). It
binds `CityWantedHost` to `CityRender::wanted` and calls `construct`. `~CityRender` calls
`clean`. Each host method and the production state behind it:

| Callee | Production binding |
| --- | --- |
| `raise(23/24)`, `attach`, `detach` | **Unbound.** Production has no EventManager. Each call is counted in `CityRender::missionUnboundCalls`. Nothing receives 23/24: the native cops read `wanted.level()` directly. |
| `meterSetWantedLevel`, `meterResetTimer`, `meterSetTimer` | `CityRender::wantedMeter`, the +164 `RetailHudWantedMeter` (HUD.md). |
| `inCinematic` | `cityInCinematic(city)`, the ScriptManager::isInCinematic that `CityMissionHost::inCinematic` also answers. |
| `scriptTutorialsArmed` | `true`. ScriptManager +78: `ScriptManager::ScriptManager` (ScriptManager.cpp:35) stores true, and the recovered source has no other writer. The production `RetailMissionHooks::tutorialsEnabled` sites answer the same. |
| `showWantedTutorial` | **Unbound.** Production has no in-game MenuManager tutorial state (setTutorialIds, GSBlockingTutorial). The call is counted. `s_bTutoWantedLevel` is still set, as the original does before the call. |
| `playerContextWord` | `0`. Production has no PlayerTest or RetailPlayerObject. Its one context is 0: `saveOpeningCheckpoint` stores `save.context = 0` (PlayerTest +0x1ac = +428), and every production Script VM `execute` passes playerContext 0. |
| `recordWantedLevel` | `RetailAchievementState::setStat(26, level)` (AchievementManager::recordWantedLevel: `s_stats[26] = value; updateStat(26)`). |
| `recordBadgesEscaped` | `setStat(22, stat(22) + count)` (incrementStat(22, count): `s_stats[22] += count; updateStat(22)`). |
| `copCountMessage` | The original printf text on stdout, for example `1 cops: +1 foot cop`. |

- **Events in.** EvPlayer (22): `CityPlayerCarHost::raisePlayerEvent` (RetailPlayer's
  EventManager::raise(EvPlayer) for states 8, 9 and 10) now calls `RetailWantedState::onEvent`.
  EvNPC (16, category 3) 18/19: `setPursuers`, the native cops' adapter, as before. EvNPCVehicle (19)
  has no production source: native cop cars are counted as category-3 EvNPC.
- **Update.** `updateCitySpawns` delivers the cop events, then calls `update(elapsedMs)`. `presentCity`
  runs it after `stepCityCamera` (CameraManager::update) and before `updateVisibility`, the
  GS3DStuff order. It runs only on the gameplay frames where the spawns update, as before (not in a
  cinematic, a failure or the payphone reveal).
- **Script VM.** `bindMissionLifecycle` sets `RetailMissionHooks::wanted` at every site that has
  mission hooks. The van-escape site's `wantedLevel` lambda is removed.
- **Mission.** `CityMissionHost::resetWantedLevel` calls `wanted.resetWantedLevel()` (0x342f7d).
- **Script 31 police reveal.** `setLevel(2)` (opcode 96) now records stat 26 through the host.
  The explicit `setStat(26)` after it is removed.
- **Failure retry.** The native route reset (`wanted = {}`) rebinds the host and keeps
  `s_bTutoWantedLevel`, which is a static in the original.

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

**Removed fallback.** `RetailWantedState::NativeHost` is gone. `host()` throws
`unbound host: ...` before `bindHost`. Production always binds a host: the session binds
the boundary's `wantedWorld()` (K32) in its constructor, and vulkan.cpp binds `CityWantedHost` in
`bindCityWanted` and again at the retry reset. Tests that drive a state without a world bind
`tests/retail_wanted_test_host.h` (`RetailWantedTestHost`, the former NativeHost answers).

**Duplicates (for OG-151).** vulkan.cpp `CityWantedHost` duplicates `RetailWorldWantedHost` over
CityRender's own copies:
- `CityRender::wantedMeter` stands in for the K11 `RetailHud::wanted`.
- `cityInCinematic` stands in for `RetailSessionHost::inCinematic`.
- `playerContextWord = 0` stands in for PlayerTest +428.
- `city.achievements->setStat(26 / 22)` stands in for `RetailAchievementState::recordWantedLevel` /
  `recordBadgesEscaped`, which have the same bodies.
- Its raise / attach / detach and its tutorial are counted as unbound.

OG-151 replaces `CityRender::wanted` / `wantedHost` / `wantedMeter` with the session's
`RetailWantedState` and this host. The application then composes the K32 host over its RetailHud,
achievements and tutorial owners.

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

### OG-499: gunshots and gun kills on CityRender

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

The port, through the one WantedLevelManager path (`CityAiManager`, `bindCityAiManager`):

- `retailAiRaiseWantedLevel` and `retailCopHearsPlayerShot` (retail_ai.h) are the cop units' raise and range test,
  shared by `RetailCopController`, `RetailCopVehicleController` and CityRender's native cops.
- `CityAiManager` answers `RetailAiWorld::wantedLevel` / `processWantedLevel` with CityRender's `RetailWantedState`
  (before OG-499 a cop controller there threw), and attaches a native-cops receiver for 22 after the
  WantedLevelManager: on EvPlayer(22, 2) each unit of `cityNativeCopUnits` (vulkan.cpp) runs the rule. A unit is a
  SpawnPoint pedestrian with NPC words, +428 3 and no Character::die bits (SpawnPoint::spawn's addAI(npc, 0)
  0x306966 gave it a CopController; NPC::die's EvNPCDeath removes it), or a cop traffic car (group 3, Vehicle +240 3,
  not exploding: addAI(vehicle, 0) 0x3069ba's CopVehicleController). Positions are the slot poses. With the level 0
  SpawnPoint spawns no cop (cop limit +8), so the rule raises the level when a cop left from an earlier level, or a
  scripted cop, stands within 30 m.
- `CityPlayback::updatePlayerLock` (OG-507) runs the lock block once per frame on foot, whatever the attack path, and
  calls `cityPlayerOnNpcKilled` (the OG-442 onObjectKilled NPC branch) for a dead locked fight NPC or a dead locked
  payphone attacker.

Evidence: `city_vehicle_steering_assets` (`nativeCopsPlayerShot`: 30 m boundary in x / y / z, one rise for two
cops, level 3 kept, only state 2 reads the units, the unbound throw), `city_items` (`playerLockKill`: EvPlayer 7 /
0 / 1 with their lrand48 draws; `playerGunFight`: the dead Loco's EvPlayer 1), `city_collision` (verifyPlayerLock's
dead target), and `--pedestrian-hit-smoke-test` (the LocoGuard kills keep the level; with a harness-placed officer
40 m away a shot keeps 0, at 10 m it raises 1).

Open: CityRender's pedestrians are not lock candidates (COMBAT.md), so a gun kill of a pedestrian or a cop never
runs onObjectKilled (in the original a locked pedestrian's death is a crime, a cop's an assault); the native cops do
not attack on the shot (their pursuit follows the level; OG-524: the SpawnPoint foot cops have their CopControllers); no pedestrian panic (CivPassiveController flee on EvNPC 9
is unported). OG-507 closed the payphone path's missing lock block and gave the payphone attacker's lock its block.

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

The port, through the one AIManager (`CityAiManager`'s pedestrian side, `CityPedestrianAi`, city_view.cpp):

- `CityPlayback::addPedestrianAi` gives +428 1 / 2 / 3 their ported controllers (`RetailCivAgressiveController`
  for 1 and 2, `RetailCopController` for 3; retail_ai.cpp's `RetailAiManager::addAI`, original-verified by OG-113) besides OG-501's 0
  / 6. No SpawnPoint metatype has +428 5 (GuardController; OG-524's metatypes.gmap dump): it throws. A pedestrian
  spawned without its body gets no attacking controller, counted in `pedestrianUnboundCalls`.
- The pedestrian NPC adapter binds the controller calls the cops and gang members make: NPC::SetTarget
  (`npcSetTarget`), NPC::attackTarget(obj) (`retailNpcAttackTarget`), runToLocation, clearOnAlert
  (`retailNpcClearOnAlert`), canSeeLevelObject (the NPC shot ray world) and target(); the player's car maps to the
  Player as for the fight NPCs. NPC::goToVehicle runs `npcGoToVehicle` (OG-595 below).
- `CityPlayback::updatePedestrian` runs NPC::Update's parts for a controlled pedestrian: `_detect` (`meleeDetect`)
  with +356 0x80, the attack branch with +356 0x40 (NPC::attackTarget() 0x2ff5d1: the run to the target, the punch or
  Character::shoot over the shared fight code, the combat SFX), the run arrival (EvNPC 1) and the wait end (EvNPC 5).
  The cops load the Beretta clips (55..58, 141) and the melee clips (city_assets.cpp).
- `CityWantedHost::raise` delivers EvWantedLevelChanged / EvWantedEscaped through the session's AIManager (before:
  counted unbound).
- `cityNativeCopUnits` and both `policeContact` stand-ins skip a pedestrian with a controller: the stand-in pursuit
  and the OG-499 native units now cover the cop cars (and controller-less cops) only.
- `walkCitySpawns`' despawn hook ports checkForDespawn's cop keep (`CityRender::copDespawnKeeps`);
  `CityPlayback::releasePedestrianBody` ports OnDespawn's EvNPC 19.
- `RetailWantedState::setPursuers` delivers only the stand-in count's change, so the cops' own 18 / 19 stay in +72.
- `CityVehiclePhysics`' UpdatePhysic siren(off) of a police car is counted (`sirenOffCalls`). Retail car_cop.bdae has
  a cop_lights-node; the original's cop_lights.bdae pool node under it is hidden from Vehicle::grabSceneNode on and
  only siren(on) shows it, so off changes nothing drawn while the siren was never on. (OG-531: siren(on) and the lit
  node are ported, see "OG-531".) Before, a police car's first UpdatePhysic threw.

Evidence: `city_collision_vehicles` (`verifyPedestrianCop`: addAI's CopController, EvPlayer 22/2's attackTarget and
raise, EvWantedLevelChanged's pursuit, EvNPC 9's state 8 with +356 0x40180 and the counted goToVehicle, setPursuers'
delta, OnDespawn's EvNPC 19, a gang member's CivAgressiveController; the OG-501 flee test's cop now has its controller;
six mutations, all killed after review: build/reviews/OG-524/logs/mutations.log and review/; the review's +260 check
kills M5), `city_collision_assets` (every retail SpawnPoint NPC's +428 is 0, 1, 2, 3 or 6, and 3 only for the police
metatype) and `--pedestrian-hit-smoke-test`'s OG-524 lines
(a shot beside an officer: level 1, _detect, state 8 with Fists, the run and the punch; at level 2 an officer shoots the
player with its Beretta; EvWantedEscaped returns every cop to state 1).

Review diagnostic: `OPENGANGSTAR_OG524_NO_COP_AI=1` gives +428 1 / 2 / 3 no controller and leaves 23 / 24 unbound,
as before OG-524.

Open (ticket text in build/reviews/OG-524/notes.md):
- Cop cars: ported by OG-531 (below); their crew by OG-537.
- The arrest: NPC::_arrest 0x2fd6c1 and the busted flow are ported by OG-532 (below); NPC::goToVehicle 0x2fe169 /
  Character::enterVehicle 0x2f50c8 (pulling the seated player out) stay open there.
- The CivAgressiveController (+428 1: the gang girls and mammas; 2: the gang men) runs, but only its EvNPC 9 -> 8 path is
  evidenced (city_collision); GuardController has no SpawnPoint NPC.
- `MeleeNpc::attackableTarget` (GameObjectManager::getAttackableTarget 0x3160d9, NPC::acquireTarget's fallback when
  NPC +260 is NULL) walks the fight NPCs and the Player only (COMBAT.md OG-423), not the SpawnPoint pedestrians that
  are now combatants: a CivAgressiveController's attackTarget(NULL) cannot pick a pedestrian as the original's list 0
  walk can.
- The native retry reset (`wanted = {}`, OG-162) also zeroes +72, which the original never resets. It runs after
  Mission::fail's resetWantedLevel (GSFailure's retailFailureEnterMission), whose EvWantedEscaped already took every
  cop's +356 0x200 off with its EvNPC 19 (CopController 24: clearOnAlert), so no detected cop survives it on the
  game's path.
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

The port, through the shared vehicle AI (CityAiManager, OG-463 / OG-469):

- `CityVehicleBody::spawn` gives a kind-3 SpawnPoint car its `RetailCopVehicleController` (retail_ai.cpp, OG-441's
  port) in the CityPlayback's AIManager; the AIManager's player takes the player's scene (`adoptPlayerScene`) so the
  pursuit's `canSeeLevelObject` runs the shared ray (RetailRaycastHost over the vehicle world: the cars and the
  player). `CityAiManager::lrand48` falls back to the session's stream (`applicationRandom48`) for a controller call
  outside a world frame (the WantedLevelManager's raise of 23 / 24).
- `CityVehiclePhysics` binds playSiren / stopSiren (SoundManager::playEx / stop / setSourcePos through RetailAudio),
  the UpdatePhysic siren tail (`Effects::siren`, `sirenOnCalls`), and the held crew: `spawnNPCInVehicle(48, -1)`
  answers a counted crew object whose getOutOfVehicle is counted (`crewHeld`); its other calls throw (open item 1).
- CityRender draws the +884 node: `readCityCopLightsClip` (the AUTO_SceneAnims_Range clip plus the library's
  CVisibility tracks), `appendCityCopLights` per police car slot, `cityVehicleSirenTime` (the looping timeline) and
  `poseCityCopLights` under the car's cop_lights-node, queued additive with the tail's words.
- The stand-ins: `cityNativeCopUnits` and both `policeContact` lambdas skip a police car with its controller, so
  `setPursuers` no longer counts it (its EvNPCVehicle 18 / 19 reach +72 through the AIManager's forwarder);
  walkCitySpawns' despawn hook ports the cop car keep (`copCarDespawnKeeps`).

Deviations (checked):

- The +884 grab's time: the original grabs the cop_lights pool node at `Vehicle::OnSpawn` (hasSceneNodePool &&
  !sceneNode -> grabSceneNode) and drops it at despawn. CityRender's draw data cannot grow after the load, so
  `appendCityCopLights` appends each police car slot's node geometry at the load (as OG-511's smoke / fire pool nodes),
  drawn only while the slot's spawned car shows it. Nothing the original draws changes; the load's "Presented ... retail
  opening scene triangles" count grows by 64 per police car slot (177709 -> 177901 in every matrix case).
- `readCityCopLightsClip` adds the library's CVisibility tracks to the clip, which `readClipIndexed` cuts to the
  transform classes for every CityRender clip (the generic posers throw on a visibility channel); only
  `poseCityCopLights` reads it. Other pool / effect scenes with CVisibility tracks are not audited (follow-up).

Evidence: `city_vehicle_steering_test` "police car" (addAI at level 2: +344 0x2000 and a side bit; sight, EvNPCVehicle
18 and playSiren in one frame, lit by the same frame's tail with flags 0x200 / 2 off and type 13; states 8 then 4;
24 and 23; the crew case clears +344, removes the controller and hides the node), "cop_lights" (two meshes flashing by
their CVisibility tracks on car_cop.bdae's roof), "SpawnPoint cars" (a kind-3 car's controller, two lrand48);
`--pedestrian-hit-smoke-test`'s "OG-531: police car" line (a SpawnPoint police car at level 2: sight, siren, the lit
node in the presented frame, +72, the crew; build/reviews/OG-531/screenshots).

Review diagnostic: `OPENGANGSTAR_OG531_NO_COP_CAR_AI=1` gives a police car the OG-435 follower and the stand-ins, as
before OG-531 (the 18-case matrix is byte-identical to b185 with it). `OPENGANGSTAR_OG531_COP_VIEW=1` draws the smoke's
watched frames from behind the police car (the frame dump); nothing else changes.

Open (ticket text in build/reviews/OG-531/notes.md):
1. The crew's NPCs: ported by OG-537 (below).
2. The traffic cars have no driver NPC (+696 NULL, OG-469's deviation): the crew case's driver disable is skipped
   (still open: OG-537's open item 1).
3. PlayerTest +368 (playerMoveTarget) is NULL in the vehicle host (still open: OG-537's open item 2).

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

The port shares the SpawnPoint pedestrian code (OG-490 / OG-501 / OG-524):

- The pool (`CitySpawnPool`, SpawnPoint::s_spawnPool and s_spawnedCops): a slot is a drawn object; the pool holds a
  count of objects per metatype. `acquire` is getSpawnObject (a pooled object, s_spawnedCops + 1 for a cop),
  `acquireNew` SpawnGameObject's new object (no pool object, s_spawnedCops unchanged) and `release`
  releaseSpawnObject (the object joins the pool while an entry of the 256 is free; a cop then decrements a non-zero
  s_spawnedCops). The crew slots (`CitySpawnPool::addSlots`): one more FatCop mesh per police car pool slot after the
  pool's (`appendCitySpawnMeshCopies`). A crew NPC is a `CityPedestrianNpc` in a FatCop `spawnPoses` slot: the pool
  pedestrian's walk, NPC::Update (`updatePedestrian`), body (`spawnPedestrianBody`), CopController
  (`addPedestrianAi`), draw and despawn (`despawnCitySpawnSlot`). A released crew is a pooled FatCop that a SpawnPoint
  can spawn again (in any idle FatCop slot).
- `CityAiManager::spawnCrew` (bound by `bindCityAiManager` to `cityCrewSpawn`) is the CityRender spawnNPCInVehicle:
  `acquireNew(48)` (pose at the car, `nextListZeroAdd`, the NPC words, the body) and
  `CityPlayback::pedestrianInitInVehicle` (initInVehicle; it returns the crew's AIManager NPC, kept in
  `CityPedestrianAi::crew` until its controller exists). The NPC's `getOutOfVehicle` is
  `cityPedestrianGetOutOfVehicle`, its exit clip's end `MeleeNpc::combatExitVehicle` -> `cityPedestrianExitVehicle`:
  OG-350's `retailCharacterGetOutOfVehicle` / `retailCharacterExitVehicle` (retail_character_vehicle.h) over
  `CityCrewTransition` (exitVehicle's removeAI, then `addPedestrianAi(slot, 8)`, which keeps the crew's NPC under the
  controller).
- `CityVehiclePhysics::seatFrame` reads the car's scene root and door dummy absolute matrices (the world's last
  animateRoot), position, axes and isLowVehicle (`retailCharacterSeatPosition` / `retailCharacterSeatRotation`). The
  crew clips (13 / 15 car_exit_*_left, 24 / 25 car_seated_idle_*) load for every +428 3 pedestrian actor
  (`cityCrewClipNames`, checked by name). A hidden NPC is not drawn.
- `--pedestrian-hit-smoke-test`'s OG-531 phase goes on after the crew case: the "OG-537: police car crew" line (seated,
  getOutOfVehicle, exitVehicle's frame, the CopController's states, the attack branch and the player's hit).

Deviations (checked):

- The crew's draw data: the original's SpawnGameObject makes a new NPC whose scene node OnSpawn grabs. CityRender's
  draw data cannot grow after the load, so each crew slot's FatCop mesh is appended at the load, after the static city
  and the cop lights (the opening's billboard pin keeps its surface numbers). The load's "Presented ... retail opening
  scene triangles" count grows by the crew meshes in every matrix case (build/reviews/OG-537/notes.md).
- FatCop slots: the pool's three plus one per police car pool slot. The original makes a new NPC at every crew case
  (and every released one stays in the pool); CityRender draws at most that many FatCops at once. A crew case with no
  idle FatCop slot answers the held crew (`CityAiManager::crewHeld`, `CityRender::crewNoSlot`), and a pooled FatCop
  with no idle slot to draw it is not spawned (`CitySpawnPool::meshShortfalls`); both need more FatCops alive at once
  than the pool's three cops plus three crews.
- `Vehicle::openDoorFromInside` runs on the car's own door animators since OG-546 (VEHICLE.md); `crewDoorsUnanimated` counts a
  car without them (no animator database). The door dummy for the seat is
  read by its uid ("dummy_door_front_left-node"): the CityRender loadScene leaves +316 / +320 NULL.
- The exit clip's root motion moves the officer's body since OG-696 (COMBAT.md "OG-696"); the positionAtDoor placement at
  its end follows it.
- OG-621: a car that despawns while its crew is in its exit clip: the car's OnDespawn cleanTargets (0x310ec2 ->
  0x30a4e8) stores the crew's +188 = NULL (Character::setVehicle 0x2f14ad, `cityCrewSetVehicleNull`), so exitVehicle
  takes its +188 NULL path (no car words, so no mobilize of the despawned car, and no door placement), as the original
  does (no longer a deviation). A crew +188 naming a car that left without cleanTargets throws (only
  OPENGANGSTAR_OG617_LEGACY_TARGETS=1, which before OG-621 counted it as `crewCarGone` and went on).
- `CityCrewTransition::copyVehiclePhysicInfo` (getOutOfVehicle's SetPhysicInfo of the car's PhysicInfo): the pose
  keeps its CityTerrain ground triangle (the one initInVehicle took under the car), from which the seat placement
  finds the ground; the car's heightmap triangle has no pose form.

Evidence: `city_collision_test` `checkSpawnRules` (OG-537: acquireNew, the crew's release into the pool, the clamped
s_spawnedCops, the fourth pooled FatCop drawn in the crew slot, the counted shortfall, the full pool),
`city_collision_test --vehicles` "OG-537" (`verifyPedestrianCrew`: initInVehicle's words, the seat point and
clip; getOutOfVehicle(true, false); the exit clip's end at the left door with the CopController in state 8; the
despawn), `city_vehicle_steering_test` "police car" crew modes (spawnCrew reached once with the police car and its
seat frame; getOutOfVehicle(true, false) on the returned NPC, nothing held; a NULL answer holds the crew),
`--pedestrian-hit-smoke-test` (build/reviews/OG-537/logs, screenshots; the crew's despawn line: one more pooled
FatCop, s_spawnedCops decremented).

Review diagnostic: `OPENGANGSTAR_OG537_NO_CREW=1` appends no crew meshes and leaves spawnCrew unbound (the held crew),
as before OG-537.

Open (ticket text in build/reviews/OG-537/notes.md):
1. The traffic cars' driver NPC (+696, NULL since OG-469): the crew case's driver disable / setDriver(NULL) is skipped.
2. PlayerTest +368 (playerMoveTarget) in the vehicle host.
3. (Ported in review: the crew's `SpawnPoint::releaseSpawnObject` pool join and s_spawnedCops.)
4. Door animators on CityRender spawn cars (openDoorFromInside's door words, drawn door and sounds 122 / 113).
5. (Done in OG-696: the exit clip's root motion.)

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

The port (CityRender, where the SpawnPoint cops live):

- `MeleeNpc`'s `detectPlayerFlags240` is the seat bit plus the player's Character clock word
  (`CityPlayback::playerCombat.movementFlags`, which carries the 164 get-up's bit 31); `arrest` is `retailNpcArrest`
  over the cop's MeleeNpc (counted in `npcArrestCalls`); `playerUnknown417` is false (above); `setPlayerUnknown424` is
  `CityPlayback::playerArrested` (`npcArrests`); `playerClearTarget` is `CityPlayback::clearPlayerTarget` plus
  `bindCityArrest`'s camera part (enterMode(0, player, 0.3, 0) when the camera is in mode 1 or +240 & 0xfe is clear;
  the payphone lock released).
- `CityMissionHost::playerUnknown424`, the frame loop's s_failure 2 (after the death test) and both GSFailure hosts'
  `playerArrested` read `CityPlayback::playerArrested`, so the arrest shares the death's GSFailure: the BUSTED caption,
  the red rectangle and title 0x305d, the press, script 90, Revive and Respawn. The press records the arrest and passes
  `busted` to Revive; `cityRespawnPlayer` clears the clock word and `playerArrested` (0x304a2e / 0x304a36).
- `CityReviveHost::keepWeaponsCost` is the Player WeaponManager's `getKeepWeaponsWhenBustedCost`; `richAsCroesus` is
  false (only the debug menu sets it, and CityRender has none); `pushBustedMenu` makes `CityRender::bustedMenu`
  (`RetailGSBustedMenu` over `CityBustedMenuHost`), the StateMachine top: while it is up the frame runs its update
  alone (no GS3DStuff::update), then MenuManager::update, and presentCity. OG-596: `CityBustedMenuHost` derives from
  `RetailGSBustedMenuMenuManagerHost` over the in-game MenuRuntime's MenuManager (`CityRender::menu`), so the "CopBribe"
  is the MenuFX's Menus::CopBribe (Menus::ConfirmPayment 0x2ea221, widget 0x1c Widgets::ConfirmPayment with message
  0x305f and the price). `cityCopBribeMenuFrame` runs MenuManager::update 0x2e4e7d after GSBustedMenu::update
  (Application::_Update 0x2d4a01's order: StateMachine::update 0x2d4a38, then MenuManager::update 0x2d4a42) over the
  application TouchScreenBase and the StateMachine timestamp (bindManagerOwners at the hand-off), so its MenuFX::Update
  (0x2e501e) plays the show / hide animations and a left-button touch on btnYes / btnNo is the Android tap:
  Widgets::Dialog::OnEvent 0x2ee061 stores 0xb / 0xd, Menus::Confirm::Notify 0x2e7591 stores +0x6c and pops silently,
  and the state pops in the next update, as GSBlockingTutorial's. Each such frame rasterises the in-game MenuFX into the
  menu text layer (presentCity draws it after the HUD); the frames go on after the pop until
  MenuManager::updateWidgetVisibility hid widget 0x1c. MenuManager::push's playEx 0xdf plays on CityRender's
  SoundManager (`CityRender::audio`, bound to the MenuRuntime by `pushBustedMenu`), the output the OG-532 push sound
  used. GS3DStuff::resume's TouchScreenBase::clear follows the pop.

Evidence: `--arrest-smoke-test` (with the script 33 checkpoint, matrix case 33: `make_checkpoint <assets> <dir> 33`,
then `--opening-smoke-test --arrest-smoke-test`). On foot at script 33's Lincoln objective, with the harness shortcuts
labelled in `cityArrestSmoke` (the phase setup, the Beretta unlocked as a shop purchase, one FatCop 4 m behind the
player, SetWantedLevel 1): the cop's Fists knock the player down (84 / 85 / 86), the 164 get-up sets bit 31, its
_detect arrests once, GSFailure shows BUSTED, the press (after 1136 ms) records stat 23, takes the 100 penalty at level
1, respawns at the nearest Respawn object with +240, +424 and the wanted level cleared, starts script 90, and Revive
pushes GSBustedMenu (cost 25); a left-button tap on Menus::CopBribe's btnYes pays it (OG-596; before it, Enter on the
raster stand-in), keeps the Beretta, shows the HUD and resumes the scripts; the rewind takes script 33 back to its
entrance WaitCheckpoint and the mission is played on to the end of the case-33 smoke. OG-596 / OG-563:
`--arrest-refused-smoke-test` runs the same with Esc (the adaptation's tap on btnNo): GSBustedMenu::update's refused
path keeps the cash, locks the Beretta and clears the armour.

Review diagnostic: `OPENGANGSTAR_OG532_NO_ARREST=1` keeps _detect's +240 to the seat bit (no arrest), Respawn's two
stores off the clock word and `playerArrested`, and the CopBribe raster unloaded, as before OG-532.
OG-596 review diagnostic: `OPENGANGSTAR_OG562_RASTER_BRIBE=1` keeps the OG-532 raster stand-in (`CityRasterBribeHost`,
`CityRender::RasterBribe`: the 0x305f panel with the price and English key hints, Enter / Esc as its answer, the push
sound through cityMissionAudio) and `--arrest-smoke-test`'s Enter line, as before OG-596.

Open:
- (Closed by OG-595, below, which binds what this item lists as open. The item names Character::hijacked for the player's
  164; that function is an NPC driver's only, see step 5 there.) The car arrest: CopController's `NPC::goToVehicle(playerVehicle, true, true, false, true)` (CopController.cpp 143 /
  225, 0x341139 / 0x341381), the run to the door and `Character::enterVehicle` 0x2f50c8 / throwOutDriver pulling the
  seated player out (`Character::hijacked` 0x2f64b9, Character.cpp 1777: the player's 164 with bit 31, which then
  reaches _detect's arrest as on foot). `MeleeNpc::npcGoToVehicle` still holds the NPC where it is (COMBAT.md OG-415)
  and counts the call (`pedestrianUnboundCalls`); the door walk, enterVehicle's seat swap and the player's hijacked
  animation have no CityRender owner yet.
  OG-560 made the NPC side one shared body (retail_npc.h): `retailNpcGoToVehicle` (NPC::goToVehicle 0x2fe169: +356
  &= 0xffffbfe0, run 2 / walk 1, force 0x800 and ~0x2000, flag 0x2000, setVehicle, +192 = the side's door,
  setDestination(door, 100), Character::runToLocation / walkToLocation of +104), `retailNpcReapproachVehicle`
  (NPC::Update 0x300178..0x300204: +188 = 0 and vt+0xe0 again, (…, true, false) for 0x800 and (…, false, true) for
  0x2000) and `retailNpcArriveAtVehicle` (the arrival at the destination: speed <= 10, SetPosition at the nearest
  door, Character::enterVehicle(that door is the left one, true, false) for 0x800 or (…, false, true) for 0x2000) over
  `RetailNpcVehicleApproach`. The canonical RetailNpc runs them (its 619 unicorn cases are unchanged) and the OG-560
  unit cases cover the arrest's goToVehicle(car, true, true, false, true). For the arrest, enterVehicle(left, false,
  true) at a closed door runs openVehicleDoor and +236 |= 0x100000 (0x2f5102..0x2f5118); the door clip 22 / 23 ends in
  switchMoveAnimation's throwOutDriver(left) (retail_character.cpp), whose Player-driver branch (0x2f4d36..0x2f4d6e)
  is Vehicle Stop, the cop's left throw clip 28 / 26, and PlayerTest::stopDriving(14, true). Still open (CityRender,
  outside the NPC files): `MeleeNpc` as a `RetailNpcVehicleApproach` (its +188 / +192 words, the player's car as a
  `RetailNpcVehicle`), `CityPlayback::updatePedestrian` calling the re-walk and arrival, a CityRender
  `RetailCharacterVehicleTransition` for the cop with the door rows (isDoorClosed, openDoor, positionAtDoor) and
  `MeleeNpc::combatThrowOutDriver`, and the player side: PlayerTest::stopDriving(14, true) 0x304701, PlayerTest's car
  state 14 (PlayerTest.cpp 985: setAnimation(32, the car's doorAnimationScale, false, true, false), `_SetTarget(0,
  !isInCinematic)`, state 15 while a 30..33 clip runs, then 16 and finishedStopDriving) and the thrown clip's end
  (Character::switchMoveAnimation 30..33: Character::hijacked 0x2f64b9, the 164 with bit 31 that _detect's arrest
  reads). Until then the hold and its count stay.
- OG-561 (closed): an arrest while the next mission waits at its marker after a closing, or before the first mission
  title of a Continue, used to rewind through `rewindCityMissionAttempt`'s per-stage branches for mission titles 0..3
  and throw "unbound host" (the released aHummer_00, or the opening rebuild's first WaitCheckpoint). As in the original
  (ScriptManager::update has no mission test; rewindRunningScripts 0x33ec05 rewinds the running scripts only), the
  rewind now restarts the waiting route script at its entrance WaitCheckpoint and keeps the rest (MISSIONS.md
  "OG-561"); `--arrest-smoke-test` with the script 18 checkpoint arrests in both windows.
- GSBustedMenu's refused path (sound 219, lockAllWeapons, armour 0) and the CopBribe's `getDepth` > +8 wait are covered
  by the RetailGSBustedMenu unit tests. OG-562: `world_host_menu_assets` also runs both over the retail newmenu.swf
  MenuFX (a btnNo tap refuses). OG-596 (closes OG-563): `--arrest-refused-smoke-test` refuses on CityRender (Esc, the
  adaptation's tap on btnNo).
- isRichAsCroesus has no CityRender debug menu.
- OG-596 (closed the OG-532 raster deviation): the "CopBribe" is Menus::CopBribe on the in-game MenuFX on CityRender too
  (above). The OG-532 raster stand-in stays only under `OPENGANGSTAR_OG562_RASTER_BRIBE=1`. The world session's
  `BustedMenuStateHost` derives from the same `RetailGSBustedMenuMenuManagerHost`.
- Deviation (Windows adaptation, OG-596): Enter / Space / gamepad A and Esc / gamepad B answer the CopBribe dialog.
  Retail has no key path here: MenuManager navigation is off after enterGame and Menus::Dialog::GotFocus 0x2e8879
  calls MenuManager::clearFocus (0x2e8892), so only a touch answers it. Without the keys a keyboard or gamepad player
  could not leave an arrest (the OG-532 stand-in took them). The frame loop's GSBustedMenu block therefore posts a
  left-button touch through the touch screen (Win32TouchInput::message) at `MenuRuntime::centreOf("btnYes")` /
  `centreOf("btnNo")` and lifts it in the next frame (`CityRender::copBribeKeyTap`). The tap then takes the original
  path (MenuManager::update's cursor, Widgets::Dialog::OnEvent 0xb / 0xd, Menus::Confirm::Notify's +0x6c and pop(true),
  GSBustedMenu::update). OG-705: MenuKeyNavigation puts the finger there (CONTROLS.md "The menus by keyboard and gamepad"):
  the first key shows the focus on No, the arrows move it, Enter / Space / A press it for one frame, and Esc / B are No at
  once; `copBribeKeyTap` is gone. `--menu-keys-smoke-test` answers one bribe by pad and one by keys. The adaptation never writes +0x6c and never pops a state. `--arrest-refused-smoke-test` drives
  it with Esc; `--arrest-smoke-test` taps btnYes with the left button.
- `_SetTarget(NULL, true)`'s NPC::notifyTargeted(false) of an old category-5 target (0x301302..0x301308) is not called,
  as in Stop's and Respawn's `_SetTarget` on CityPlayback (`clearPlayerTarget` drops the fight lock only).

## Native adaptations (checked)

- `setPursuers(count)` turns the native pursuer count into one category-3 EvNPC 18 or 19 event per
  cop, in the order the count moves. OG-524: only its change since the last call (the AIManager cops raise their own).
- `update()` returns true when the level dropped. The original returns void.
- `draw2d` throws for a level above 5. The original indexes past the five stars there.

## Limitations

- The cop cars' pursuit still uses `setPursuers`, because they have no CopVehicleController (OG-524: the
  SpawnPoint foot cops raise their own EvNPC 18 / 19).
- Script VM executions that pass no `RetailMissionHooks` (the travel-only sites) still have no
  WantedLevelManager. A wanted read there is the existing unbound error.
- A `RetailWantedState` with no bound host throws on its first callee (OG-219 removed `NativeHost`).
- ORIGINAL_COVERAGE.md is generated and was not regenerated here.
- **Script 31 Continue smoke (OG-162).** With an OpenGangstar.sav at script 31, the Continue branch
  of the opening smoke test now gets past the El Toro WaitCheckpoint wanted read. It then stops at
  the first van entry, in code outside this task:
  1. `CameraManager::goBehind` is unbound (`CityPlayerCarHost::cameraGoBehind`).
  2. With that skipped in a scratch build, `travel.stopObject` takes opcode 99 before the site's
     `actorGetOut`.
  3. The van drive site has no `trackVehicle` and no mission hooks.

  The wanted part of the self-test (reveal level 2, 70 ticks of police contact, 130 ticks away)
  passed in a scratch build that runs only that part (OG-162 review notes).

  OG-174 fixed all three; the Continue self-test now runs Script 31 to its payout. See
  SCRIPT_VM.md, "Script 31 van (OG-174)".

## OG-595: an officer or an attacker pulls the player out of the car (CityRender)

Before OG-595 `MeleeNpc::npcGoToVehicle` held the NPC where it was, so a seated player was safe from every unarmed NPC.
Now CityRender runs the original's path over the shared bodies of retail_npc.h and retail_character_vehicle.h. Nothing is
ported a second time.

1. NPC::goToVehicle 0x2fe169 (`cityNpcGoToVehicle`, `CityNpcVehicleApproach` as the `RetailNpcVehicleApproach`): +356 0x2000,
   +188 the car, +192 its door, the run to the door. A CopController sends an officer (0x341139, 0x341381). NPC::Update's attack
   branch sends an unarmed attacker (retailNpcAttackTarget), mission fight NPCs and gang members alike.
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

Two port faults kept this from starting:

- The seated player's token named the player, so the car's own body hid them from every NPC. The original tests the Vehicle
  (0x2ff350 PlayerTest::getVehicle, the driver compare 0x317758). `MeleeNpc::canSee` now does the same.
- `playerUnknown372` read a door flag. It now reads the native PlayerTest +372. Character::punch 0x2f73d0 spares a player whose
  +372 is set. Without this, a punch during clip 32 replaced the clip and the controls stayed locked.

Deviations from the original:

- `CityPlayback::stepDriverPulls` ends a pull whose NPC died, despawned or lost the door clip: it unlocks the controls and
  mobilizes the car. In the original only the end of clip 22 or 23 does that, so the player would stay locked in a held car.
- The root motion of the thrown-out clip stops at walls, as OG-608's jump-out does. In the original the player has no collisions
  until the clip has ended (0x30558c) and can come to stand behind the wall.
- A door an NPC opened counts as closed from the start of its close clip, and sound 113 plays there. In the original Vehicle::closeDoor
  0x30a58d sets only the transition byte; the closed word and the sound come with the clip's end (Vehicle::onDoorClosed 0x3138d5). The
  car closes a door only above 10 km/h, so it matters to a puller only when the car stops again within that clip.
- An NPC can pull the player out while a cinematic runs. PlayerTest::stopDriving 0x304701 clears +376 before it raises EvPlayer 10, so
  PlayerTest::getVehicle 0x301231 answers NULL to a GuardController that asks for the car, and LevelObject::canSeeLevelObject
  0x317381 reads address 0 (0x3174d0). Here the guard sees no car (+372 14 in a cinematic only; any other NULL still stops the game).
- The door moves in the picture only on a car with door clips (the opening car). A SpawnPoint car has none, so the player comes out
  through its closed door. The door words, the sounds and the puller's clip run all the same.
- A player who gets in through a door an NPC left open plays the open clip again. The original's updateCarInteraction case 1 goes on
  to the seat (Vehicle::isDoorOpened).

Original behaviour that looks like a fault and is kept:

- LevelObject::canGoToPoint tests its ray at the height of the feet, under the box of the car. An officer who starts straight
  across from the door on the far side walks against the car and can stay there until the car or he moves.
- A second NPC who arrives at an open door does nothing until the door closes.
- Clip 28 is replaced by the run when the next event reaches the puller (canAnimationBeInterrupted 0x2f148d allows it).

Open: a player who dies in the seat before the pull keeps the seat window until the failure screen (PlayerTest::Update skips
updateAnim with +0xf0 0x800, 0x304f92), as before this ticket.

Diagnostics: `OPENGANGSTAR_OG560_NO_CAR_ARREST=1` restores the hold and the two faults, for a comparison with older logs. Holds are
counted by reason in `CityPlayback::vehicleApproachHolds`; counters are `vehicleApproaches`, `vehicleDoorsOpened`,
`playerThrowOuts`, `driverThrowOuts`, `driverPullsReleased` and `playerThrownClipEnds`.

Tests: `city_collision_vehicles` (tests/city_collision_pull_out.cpp: an officer to the arrest, an attacker to the fight, and the
puller killed, hit, despawned, the player leaving, a second officer, a punch still running at the door); ctest `car_arrest` (`--continue-smoke-test
--take-car-smoke-test` with `OPENGANGSTAR_OG595_CAR_ARREST=1`, city_car_arrest_smoke.cpp). `OPENGANGSTAR_OG595_SOAK=<seed>:<frames>`
runs a seeded soak: stolen cars, wanted levels 1 to 5, officers and unarmed gang members as attackers, and an interruption in a random
phase of each pull-out (0 the way, 1 the door, 2 the thrown-out clip, 3 the get-up). `<seed>:<frames>:<interruption>:<phase>` forces
one interruption: 0 none, 1 throttle, 2 exit press, 3 player hurt, 4 player killed, 5 attacker killed, 6 attacker hit, 7 attacker
despawned, 8 car destroyed, 9 wanted level 0, 10 second officer, 11 car rolls, 12 mission failure, 13 mission scene, 14 the left door blocked by
another car.

Character +124 is one word in the original and two here (`RetailPlayer::currentAnimation` and the player's Character clock). When
another clip replaces the thrown-out or the jump-out clip (PlayerTest::Stop 0x301a3d as a failed mission's screen closes),
`beginCityPlayerDoorFeed` hands the clock's clip to the native PlayerTest, so that states 15 and 10 end. Before, +372 stayed 15 with the
driving controls, and the next car button stopped the game.
