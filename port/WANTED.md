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
| Bound RetailWantedState (OG-162) | all 25 scripts (834 steps) through `bindHost`, `onEvent`, `update`, `resetWantedLevel` and `setLevel` | `boundStateScripts`: each step's callee sequence reaches the bound host, never `native`; level, +72 and the meter match |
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

## Native adaptations (checked)

- `RetailWantedState::NativeHost` is the host for a world with no EventManager, ScriptManager or
  PlayerTest. It records the raised ids in `raised` and keeps the meter level and timer. Its answers
  are: not in a cinematic, tutorials not armed (so no tutorial is shown), context word 0. Records
  and printf go nowhere.
- `setPursuers(count)` turns the native pursuer count into one category-3 EvNPC 18 or 19 event per
  cop, in the order the count moves.
- `update()` returns true when the level dropped. The original returns void.
- `draw2d` throws for a level above 5. The original indexes past the five stars there.

## Limitations

- The pursuit still uses `setPursuers`, because the native cops raise no EvNPC/EvNPCVehicle
  events of their own.
- Script VM executions that pass no `RetailMissionHooks` (the travel-only sites) still have no
  WantedLevelManager. A wanted read there is the existing unbound error.
- `NativeHost` remains for tests and for a `RetailWantedState` that has no bound host.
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
