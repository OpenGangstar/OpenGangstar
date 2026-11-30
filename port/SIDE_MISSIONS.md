# Original side missions (OG-120)

`retail_side_mission.h/.cpp` is a native port of the retail side-mission system in
`libsanangeles.so`. All 129 functions of the files below are `matched` in
`games/gangstar-wch/config/functions.tsv`, so the decompiled sources compile to the retail
bytes. The port follows those sources statement by statement.

| Original file | Port | Functions |
| --- | --- | --- |
| `missions/SideMission.cpp` | `RetailSideMission` | `init` 0x346b5d, `start` 0x346d1d, `update` 0x347245, `updateTimer` 0x3470d1, `stop` 0x346fd1, `getRange` 0x346b09, `calculateMoney` 0x347619, `calculateTime` 0x3476c1, `addCheckpoint` 0x346dd1, `removeCheckpoint` 0x346ec5, `getCheckpoints` 0x346e55, `enableCheckpoints` 0x3470f9, `disableCheckpoints` 0x346f9d, `isInCheckpointRange` 0x346d3d, `isInCheckpointsRange` 0x346f55, `addNPC` 0x346f05, `removeNPC` 0x346e31, `fadeInFadeOut` 0x346ce1, the accessors |
| `vehicles/TaxiSideMission.cpp` | `RetailTaxiSideMission` | `begin` 0x34810d, `pickUp` 0x347f85, `dropOff` 0x347f11, `clean` 0x347ebd, ctor 0x347ee9, messages, reward |
| `missions/AmbulanceSideMission.cpp` | `RetailAmbulanceSideMission` | `begin` 0x345fd5, `pickUp` 0x346395, `dropOff` 0x345fa9, `clean` 0x345f95, ctor 0x3461f9, messages, reward |
| `missions/DeliverySideMission.cpp` | `RetailDeliverySideMission` | `begin` 0x346655, `pickUp` 0x3468c9, `dropOff` 0x346629, `clean` 0x346615, ctor 0x346805, messages, reward |
| `missions/SideMissionManager.cpp` | `RetailSideMissionManager` | `init` 0x347b01, `update` 0x347bad, `start` 0x347b69, `stop` 0x3479c5, `draw` 0x34783d, `clean` 0x347ab1, `confirm` 0x3477a1, `initMission` 0x347961, `isMissionAvailable` 0x347925, `isInSideMission` 0x347815, `setNextMissionTimer` 0x3477ed |
| `ui/GSSideMissionMenu.cpp` | `RetailSideMissionMenu` | `ctor` 0x2e3415, `update` 0x2e365d, `dtor` 0x2e33f1 |
| `missions/MissionConditionDriveWell.cpp` | `RetailMissionConditionDriveWell` | ctor 0x337151, `evaluate` 0x336e11, dtor 0x337359, `draw` 0x336dc1 |

`SideMissionManager::debug` 0x3477b9 is empty, the `__tcf`/static-init functions are the
translation units' constructors, and `SafeDelete<...>` is `clean`.

## Side-mission kinds

functions.tsv has three `SideMission` subclasses and no other: Taxi, Ambulance and Delivery.
`SideMissionManager::initMission` picks one from the metatype of the player's vehicle: 153
Taxi, 5 Ambulance, 39 Delivery. Any other vehicle, or no vehicle, keeps the manager in step 0.
`Race` (Race.cpp) is a script feature started by Script opcodes, not a side mission.
`MissionConditionDriveWell` is a mission condition registered by Script opcode 72. It is not a
side mission, but the task lists it and its source was unported, so it is ported here.

| | Taxi | Ambulance | Delivery |
| --- | --- | --- | --- |
| Goal / start / end text | 0x30e9 / 0x30e8 / 0x30f5 | 0x30ed / 0x30ec / 0x30f6 | 0x30f1 / 0x30f0 / 0x30f4 |
| Objective 1 / 2 text | 0x30ea / 0x30eb | 0x30ee / 0x30ef | 0x30f2 / 0x30f3 |
| Pick-up | checkpoint metatype 27 placed by `GetRandomDestination` (sidewalk) and a spawned passenger (animation 181, waving) | checkpoint 27 placed the same way and a spawned patient (animation 163, lying) | every level checkpoint of metatype 22 (pizza shops) enabled |
| Drop-off | checkpoint 23 placed by `GetRandomDestination` | every level checkpoint of metatype 24 (hospitals) enabled; the nearest one gives the time and money | checkpoint 23 placed by `GetRandomDestination` |
| Time rate (s/km), level 1 / later | 150 / 80, drop-off 80 | 150 / 80, drop-off 80 | 150 / 65, drop-off 65 |
| Money rate per km | 100 | 75 | 50 |
| Completion bonus | 3000 | 2000 | 2000 |
| Achievement | `recordTaxiSideMission` | `recordAmbulanceSideMission` | `recordDeliverySideMission` |

### Timers, fares and rewards

- `getRange(level, 300, 400, 600, 700)` gives the random-destination distance window:
  `(300 + level*30)*100` to `(400 + level*30)*100` cm.
- `calculateTime` is `rate * km * (100 - 2.5*level)%` seconds, at least 30 s.
  `calculateMoney` is `rate * km * level`. Distances are `irr::core::vector3d` lengths in cm.
- At the start of a level, `SideMission::update` state 1 does one of two things. If money is
  left over from the previous level, it sets the money to 0 and leaves the timer alone, so the
  remaining time carries over. Otherwise it sets the timer to 0. `begin` then adds the
  pick-up time and sets the money. `pickUp` adds the drop-off time and money.
- The level counter runs from 1 to 10. Every finished level returns the manager to step 6.
  Step 6 pays `(int)reward` with `PlayerTest::addCash(reward, 3000)` and
  `recordMissionCash`. When the 10th level finishes, `getMoneyReward()` is added first, along
  with message176 0x3049, the end text on message172 and the achievement, and `stopReason` is
  1. After a finished run (`stopReason` 1 or 2) the manager returns to step 0. Otherwise it
  draws a new 2000-2999 ms timer (`2000 + lrand48() % 1000`) and starts the next level.
- `SideMissionManager::draw` shows the timer as `%02d:%02d:%01d` (min, s, tenths) in
  `MenuManager::MissionTimerText` (15). It clears the text when no timer runs. It does nothing
  while the story mission is in state 4.

### Passenger, patient and package handling

- Taxi: the passenger (spawned with flag 0x80 cleared, animation 181) turns toward the car
  every update while animation 181 plays. When the car reaches the pick-up, it is
  immobilized, `pickupDelay` is set to 500, the passenger runs `goToVehicle(car, false, true,
  true, false)`, and the pick-up checkpoint and marker are replaced by the drop-off. After
  500 ms: `GSFade`, the car is mobilized, and the passenger is hidden with collisions removed.
  At the drop-off: the car is immobilized, the passenger is shown with collisions reset,
  `addAI(state 0)`, `getOutOfVehicle`, and flag 0x80 is set again. The car stays immobilized.
  Every fare spawns a new NPC, and the old pointer is overwritten. If the car is already
  immobilized when it reaches the pick-up, nobody boards. `pickupDelay` goes from 0 below 0 and
  the pick-up completes at once (case `taxiImmobilized`).
- Ambulance: the patient lies down (163) at the pick-up. Reaching it runs `GSFade` and
  removes the patient (`RemoveAndDestroy`) and the checkpoint. All hospitals are then enabled
  with minimap markers, and reaching any hospital disables them all.
- Delivery: there is no NPC. All pizza shops are enabled. Reaching any of them disables them
  and places the drop-off checkpoint.

### Failure rules

- The timer runs out (`updateTimer`): `stopReason` is 2, then `stop(true)`.
- `stop(show)`, which acts only while a mission is in progress, runs these steps:
  1. message172 0x304e for 3000 ms, only when `show` is set.
  2. `unlockFrozenScripts`.
  3. If there is a passenger: set flag 0x80, `Remove` and `Add(list 0)`. A patient still lying
     (animation 163) gets `setAnimation(-1)` and `die(false)`. Any other passenger gets
     `goToIdle`, `removeAI` and `addAI(state 1)`.
  4. Reward and timer reset; the kind's `clean` removes its checkpoints and markers; the timer
     text is cleared.

  The passenger pointer is kept.
- `SideMissionManager::stop(show)` stops the current mission, clears the current pointer, the
  timer text and the radio, and returns to step 0. `GSSideMissionMenu::update` calls it with
  `true` when the offer is declined (sound 219).
- No new offer is made while the story mission is in state 4 or while a side mission runs.
  With no vehicle, `SideMission::update` only runs the timer.

### Minimap markers

`addCheckpoint` and `enableCheckpoints` register every checkpoint they enable with
`ScriptManager::displayOnMinimap(checkpoint, true, true)`. `removeCheckpoint` and
`disableCheckpoints` call `displayOnMinimap(checkpoint, false, true)`. Enabled checkpoints:
the taxi and ambulance pick-up, the taxi and delivery drop-off, all hospitals and all pizza
shops.

### ScriptManager freeze and unfreeze

`SideMission::start`, which runs at manager step 4 for every level, calls
`ScriptManager::freezeRunningScripts(0, PlayerTest::AnyContext)`. `SideMission::stop` calls
`unlockFrozenScripts`. A level that ends normally does not unlock. The scripts frozen by the
first level stay frozen through the later levels and through the successful end of the run.
The menu `ctor`/`dtor` call `ScriptManager::pause`/`resume`.

### The offer flow

Manager steps:

| Step | What it does |
| --- | --- |
| 0 | `initMission` from the vehicle; with a mission, timer and then step 1 |
| 1 | Timer counts down; when a mission is available: sound 116, radio on, `init`, step 2 |
| 2 | Waits for `start()`. Available plus step 2: radio off, `pushState<GSSideMissionMenu>` |
| 3 | Step 4 |
| 4 | `start` (freeze), step 5 |
| 5 | `SideMission::update`; step 6 when it ends |
| 6 | Reward |

The menu works as follows:

- `ctor` clears the touch screen, pauses the scripts and hides the HUD. It records the menu
  depth, hides the texts and puts the kind's start text into the "Confirm" dialog. It pushes
  "Confirm" and stops the player's car.
- `update` waits until the menu depth falls back to the recorded one. Confirmed plays sound
  214, pops the state and runs `confirm()` (step 4). Declined plays sound 219, runs
  `SideMissionManager::stop(true)` and pops the state.
- `dtor` shows the texts and the HUD and resumes the scripts.

### MissionConditionDriveWell

The ctor stores the vehicle health and the wanted level, sets the score to 1000, shows the spy
gauge and selects its drive-well background. Each `evaluate(elapsed)` subtracts these
penalties:

- 5 per health point lost.
- 20 per run-over pedestrian. This is Vehicle +511 bit 2, which is cleared.
- 25/s above 75 km/h.
- 50/s with all four wheels off the ground (+506..509 zero).
- 50/s while skidding (+648 > 0).
- 10/s while wanted.
- 100 per wanted level gained.

When each continuous penalty ends, its accumulated total is printed. `evaluate` sets the gauge
to `(1000 - score) / 1000` and fails when the score drops below 0. The dtor hides the gauge
and restores the spy background.

## Composition

The port has no world state of its own beyond the original objects' fields. Every callee is a
pure virtual of `RetailSideMissionHost` or `RetailDriveWellHost` and names its original
address. Nothing in the existing components is reimplemented:

- Checkpoint enable/show/hide (`RetailCheckpoint`, `RetailCheckpointObject`).
- Object lists (`RetailGameObjectManagerLists`).
- The minimap registry (`retailDisplayOnMinimap`).
- The vehicle (`RetailVehicle`) and the NPC/AI (`RetailNpc`, `RetailAiNpcBinding`).
- The Script VM freeze (`RetailScriptVm::freezeRunningScripts`/`unlockFrozenScripts`).
- The Mission state (`RetailMission::getState`).
- The wanted level (`RetailWantedState`).

## Evidence

1. **Source match.** All 129 functions of the seven files are `matched` in functions.tsv.
   `callees.py` lists every BL target of the disassembly (`llvm-objdump --mcpu=arm1136jf-s`)
   per function. Every target is either one of the ported functions or a host method.
2. **Execution oracle (unicorn, review-only).**
   `port/build/reviews/OG-120/tools/og120_oracle.py` executes the retail ARM code of all seven
   files under unicorn. It derives from the OG-119/OG-140 oracles, with their paths rewritten.
   - Every other callee is a recording endpoint that appends a numeric token: direct BL, GOT
     call (`AIManager::getInstance`, `StateMachine::getInstance`,
     `WantedLevelManager::getInstance`) or a virtual slot of the checkpoint, NPC, vehicle and
     GameObjectManager doubles.
   - Soft-float, `sqrt`, `sprintf`, `printf` and the stack guard are modelled.
   - The world doubles:
     - level checkpoints in the `GetFirst(2)` chain, with `s_type` 6 or 3;
     - checkpoints created by `CreateGameObjectFromMetatype`, with queued radii;
     - spawned NPCs, which remember their last `setAnimation`;
     - the player vehicle, whose `+1006` is set by `immobilize` and cleared by `mobilize`;
     - queued return values.
   - `og120_cases.py` runs the scenarios below and writes
     `port/tests/retail_side_mission_cases.h`, which holds numeric data only: config, ops, token
     streams and fields.
3. **Scenarios (start, progress, success, failure, reward):**
   - `taxiSuccess`: the offer timer, the menu, 10 fares to the 3000 bonus and the achievement.
   - `taxiTimeout`: the fare runs out mid-ride.
   - `taxiDecline`: the player leaves the car, takes another car, mission state 4 blocks the
     offer, the offer is declined, then a manager stop.
   - `ambulance`: one level, then the second patient is killed by `stop(false)`.
   - `ambulanceTimeout`: the patient lying at timeout.
   - `ambulanceSuccess`: 10 levels.
   - `delivery`: two levels, then `stop(true)`.
   - `deliveryTimeout`.
   - `deliverySuccess`: 10 levels.
   - `taxiImmobilized`.
   - `driveWell`: every penalty and its log, the gauge, and the fail below 0.
   - `driveWellJump`: an airborne failure.
4. **Native comparison.** `tests/retail_side_mission.cpp` replays every op on the port with a
   recording host that emits the same tokens. It compares each step's token stream and every
   field against the original:
   - manager step, timer and current kind;
   - each mission's state, level, timer, reward bits, stop reason, passenger and its flags;
   - the kind's checkpoint arrays, `pickupDelay` and the menu fields;
   - the DriveWell score and penalty bits and Vehicle +511.

   Result: 12 cases, 634 steps, 2747 original tokens matched, with float results bit-exact. A
   1-ulp change in `calculateMoney` fails the test. The test also checks:
   - the `getRange`, `calculateTime` and `calculateMoney` values;
   - that two original null reads are refused: `GSSideMissionMenu::ctor` without a current
     mission, and `enableCheckpoints` on an empty array (a delivery with no shop).

5. **OG-166: opcode 72 in the original Mission slots.**
   `port/build/reviews/OG-166/tools/og166_oracle.py` extends the OG-120 oracle (a copy of it)
   with the original code that owns the slots:
   - `ScriptManager::missionRegisterCondition` 0x33e869 and `Mission::registerCondition` 0x335c4d;
   - `Mission::update` 0x3365f1 (state 4 dispatches through the DriveWell vtable 0x4ace60) and
     `Mission::fail` 0x335d8d;
   - `Mission::draw` 0x33620d;
   - `ScriptManager::missionClearConditions` 0x33e855 and `Mission::clearConditions` 0x335c65
     (the deleting destructor 0x337311);
   - `IMissionCondition::cause` 0x336a6d.

   Each opcode-72 object is built the way opcode 72 builds it: operator new, then the ctor on
   the player's vehicle. `og166_cases.py` writes `port/tests/retail_mission_drivewell_cases.h`:
   - `missionDriveWell`: every penalty through Mission::update, draws, and the clear;
   - `missionDriveWellFail`: the score drops below 0, cause -1, Mission::fail (state 6, with the
     destructor inside the fail);
   - `missionDriveWellCap`: nine opcode-72 commands, eight slots, the ninth dropped.

   `testDriveWellMission` (tests/retail_mission_production.cpp) replays them on production code:
   opcode 72 through `RetailScriptExecution` with `RetailMissionHooks::mission`/`missionHost`/
   `conditions`/`wanted`, Mission::update/draw over `RetailMissionConditionSlots`, and opcode 68.
   It compares, at every step:
   - the call stream (vehicle reads, printf, Mission callees);
   - the spy-gauge state of every live slot against the original CHudManager tokens;
   - the presented gauge after Mission::draw;
   - the Mission state, count, cause and failures;
   - the first object's fields and Vehicle +511.

   Result: 3 cases, 74 steps, 197 original tokens matched. Changing the registered cause to 5
   fails the test. `retail_mission_production_assets` decodes the 3 retail opcode-72 commands and
   registers each through the Mission. `testDriveWellUnbound` checks the unbound reports: no
   vehicle hook, a vehicle that is not a RetailVehicle, and no wanted owner.

## Production binding

**Retail never runs the side-mission manager.** In the whole of `libsanangeles.so` there is no
BL to `SideMissionManager::init`, `update`, `start`, `draw` or `clean`. Their addresses appear
only in `.dynsym` and `.symtab`: no GOT entry, vtable or table holds them. The only callers of
`SideMissionManager` code are `GSSideMissionMenu::update` (`stop`, `confirm`), and that state is
pushed only by `SideMissionManager::start`. In retail, taxi, ambulance and delivery missions
therefore never start. Matching retail means leaving `RetailSideMissionManager` unwired: no
city-view or session caller is added (vulkan.cpp is untouched). A build that enables the
feature would call the following, in the in-game state:

- `manager.init` once after the world load (the constructors read the loaded level
  checkpoints);
- `manager.update(elapsed)` and `manager.draw()` every game frame;
- `manager.start()` on the radio/offer input;
- `manager.stop(false)` on world teardown;
- the menu `ctor/update/dtor` from the StateMachine state.

`MissionConditionDriveWell` is live in retail: Script opcode 72 has 3 commands in the retail
scripts (script 2 record 71, script 45 records 101 and 174). OG-166 binds it into the Mission
condition slots. Before OG-166 the raw opcode-72 command reached `RetailMissionConditions::apply`,
which has no type 72: with a lifecycle Mission bound that threw `RetailMissionError`, without one
it was reported unbound.

### OG-166: the DriveWell slot kind

`RetailDriveWellSlot` (retail_mission.h) is the sixth `RetailMissionCondition` kind. It holds the
`RetailMissionConditionDriveWell` above and is its `RetailDriveWellHost`.

1. `RetailMissionScriptHost::missionRegisterCondition` handles `Kind::driveWell` (opcode 72
   0x33a76c, which runs only when `PlayerTest::getVehicle` is not null). It resolves the vehicle
   through `RetailTravelHooks::driveWellVehicle` and constructs the slot. That is the ctor
   0x337151: it reads the health and WantedLevelManager +8 and shows the gauge. It then
   registers the slot through `retailMissionRegisterCondition`, which is
   `ScriptManager::missionRegisterCondition` 0x33e869 -> `Mission::registerCondition` 0x335c4d.
   A ninth object is constructed and then dropped from both the Mission and the list. The
   original leaks it without running its destructor.
2. Mission::update state 4 -> `evaluateCondition(i)` -> `RetailMissionConditionSlots::evaluate`
   -> `RetailMissionConditions::evaluate` -> `RetailDriveWellSlot::evaluate`, which is
   `evaluate` 0x336e11 (vt+8 of vtable 0x4ace60).
3. `conditionCause` is -1: the registration stores cause -1, because vt+0x10 is
   `IMissionCondition::cause` 0x336a6d.
4. `deleteCondition(i)` -> `RetailMissionConditionSlots::remove` ->
   `RetailMissionConditions::destroy`. This is the deleting destructor 0x337311 (which runs
   0x337359's body): it hides the gauge and selects the spy background. It runs once.
   `RetailMissionConditions::clear` also destroys every remaining entry, which covers
   opcode 68 without a Mission and `update()`'s clear-on-failure.
5. `drawCondition` reaches `MissionConditionDriveWell::draw` 0x336dc1, which is empty. The gauge
   is drawn by the HUD: while `hud().shown`, the slot presents the last `Gauge::setPercentage`
   value as `RetailMissionConditionUpdate::spyGauge`. Mission::draw's condition loop collects
   it in `RetailMissionConditionSlots::drawn()`, and production draws that as
   `CityRender::spyGauge` (`spyWidth * (1 - gauge)`, the same as `Gauge::setPercentage`'s
   `fillRight`).

`RetailSideMissionHost` maps onto existing components as follows.

**Script VM and mission**

| Host method | Binding |
| --- | --- |
| `freezeRunningScripts` / `unlockFrozenScripts` | `RetailScriptVm::freezeRunningScripts(std::nullopt, RetailScriptVm::anyContext)` / `unlockFrozenScripts()` on the production VM. `RetailScriptExecution` exposes only `unlockFrozenScripts(playerContext)` today |
| `pauseScripts` / `resumeScripts` | ScriptManager pause/resume (unported) |
| `missionState` | `RetailMission::getState()` |

**Minimap and checkpoints**

| Host method | Binding |
| --- | --- |
| `displayOnMinimap` | `retailDisplayOnMinimap(hud minimap, checkpoint flags, retailMinimapObjectId(checkpoint), icon, visible, animate)`, the same call `RetailItem::show/hide` makes |
| `enable` | `RetailCheckpointObject::enable` (`RetailCheckpoint::enable` 0x2f7569) |
| `disable` | `RetailLevelObject::disable` |
| `setPosition` | `RetailCheckpointObject::setPosition` |
| `checkpointRadius` | `RetailCheckpointObject::radius()` |

**GameObjectManager**

| Host method | Binding |
| --- | --- |
| `gameObjects(2)` | `RetailGameObjectManagerLists::first(2)` and the entity `next` chain |
| `objectType` | `RetailScriptObjectIndex::category` / `LevelObject::s_type` of the object's byte 36 |
| `metatype` | `RetailLevelObject` metatype |
| `createGameObject` | `RetailGameObjectManager::createGameObjectFromMetatype` |
| `removeAndDestroy` / `removeObject` / `addObject` | `RetailGameObjectManagerLists::removeAndDestroy` / `remove` / `add` |
| `objectFlags` / `setObjectFlags` | LevelObject +4 flags |
| `randomDestination`, `spawnNpc` | `PhysicAttributes::GetRandomDestination` 0x31aa5d and `GameObjectManager::spawnNPC(int, int, vector3d, u16, u16)` 0x316385. Neither is ported: both stay required host methods |

**Vehicle, NPC and AI**

| Host method | Binding |
| --- | --- |
| `playerVehicle` | The canonical Player's vehicle |
| `position` | `RetailLevelObject::GetPosition` |
| `immobilized` / `immobilize` / `mobilize` / `stopVehicle` | `RetailVehicle` +1006 / `immobilize` 0x30a231 (private today) / `mobilize` / `Stop` |
| `setAnimation`, `isCurrentAnimation`, `goToIdle`, `turnToward`, `show`, `hide`, `resetCollisions`, `removeCollisions`, `goToVehicle`, `getOutOfVehicle`, `die` | `RetailNpc` / `RetailAiNpcBinding` (Character and NPC methods, COMBAT.md, NPC.md) |
| `removeAi` / `addAi` | The AIManager NPC registry (AI.md) |

**HUD, menus, sound and cash**

| Host method | Binding |
| --- | --- |
| `message172`, `message176`, `message176Text` | CHudManager message boxes, owned by the HUD binding (HUD.md, OG-123); not this task |
| `getString` | `RetailText` string table |
| `setMenuText` / `menuText` | MenuManager text slots |
| `toggleRadio`, `hideHud`, `showHud` | CHudManager |
| `menuDepth`, `hideMenuTexts`, `showMenuTexts`, `setConfirmMessage`, `pushConfirm`, `confirmed`, `pushFade`, `pushSideMissionMenu`, `popState`, `clearTouchScreen` | MenuManager, StateMachine and TouchScreen of the menu layer (MENUS.md, CONTROLS.md) |
| `playSound` | SoundManager `playEx` with +140 set (AUDIO.md) |
| `addCash`, `recordMissionCash` | The same targets as `RetailMissionHost::addCash` / `recordMissionCash` |
| `record*SideMission` | AchievementManager |
| `lrand48` | `RANDOM48.md` generator |

`RetailDriveWellHost` is bound by `RetailDriveWellSlot` (OG-166) as follows:

| Host method | Binding |
| --- | --- |
| `vehicleHealth` | `RetailDriveWellVehicle::health`. `RetailDriveWellVehicleOf<RetailVehicle>` reads `tuning().health`. `Vehicle::getHealth` 0x307b69 is a plain field load (`ldr r0, [r0, r3]`) |
| `vehicleFlags511` | `RetailVehicle::stopFlags()` (`unknown511`; `RetailVehicle`'s collision sound path sets bit 2 on a type-5/8 contact above 10 km/h, 0x31385c) |
| `setVehicleFlags511` | `RetailVehicle::setStopFlags` (OG-219: the `strb` at 0x3370b6 of evaluate, `+511 &= ~2`) |
| `vehicleSpeed` | `RetailVehicle::getSpeedKmh()` (`GetSpeed` 0x307ba5) |
| `wheelContacts` | `RetailVehicle::wheelContacts()` (`unknown506..509`) |
| `skidAmount` | `RetailVehicle::skid()` (`skidAmount`) |
| `wantedLevel` | `RetailMissionHooks::wanted`, read as `RetailWantedState::level()` (WantedLevelManager +8). It is only read; the wanted owner is unchanged |
| `showSpyGauge` | `RetailDriveWellSlot::hud().shown`. While shown, the slot presents its gauge (`CityRender::spyGauge`) |
| `setSpyGauge` | `hud().percentage`, presented as `RetailMissionConditionUpdate::spyGauge` |
| `useDriveWellBackground` / `useSpyBackground` | `hud().driveWellBackground` (`SpyGauge::fillFrame`). **No production consumer:** `CityRender` draws one fixed spy-gauge fill frame |
| `log` | `printf` of `retailDriveWellLog` to stdout, or `RetailMissionHooks::driveWellLog` when set |

## Limitations

- In retail the side-mission manager has no caller. It is ported and proven against the
  original code, but not wired, matching retail. The production binding above is written but
  not instantiated.
- OG-166: DriveWell is a condition slot kind, but no production site supplies its Vehicle owner
  yet:
  - `RetailTravelHooks::driveWellVehicle`: the production cars are `CityVehiclePose`, not
    RetailVehicle instances. vulkan.cpp is outside the task.
  - `RetailMissionHooks::wanted` is bound at every production Script VM site (OG-162:
    `bindMissionLifecycle` sets it to `CityRender::wanted`).

  Until a site binds `driveWellVehicle`, opcode 72 is reported as `unbound host:
  MissionConditionDriveWell(Vehicle*) 0x00337151 ...` (a site without `wanted` reports
  `unbound host: WantedLevelManager +8 ...`). It never becomes a RetailMissionError, and no slot
  is taken.
- `RetailDriveWellVehicleOf<RetailVehicle>` is compiled (an explicit instantiation in
  tests/retail_mission_production.cpp), but no test constructs a RetailVehicle for it. The
  oracle comparison uses a vehicle double with the oracle's values.
- The spy-gauge background has no production owner (see the table above). The +511 store is `RetailVehicle::setStopFlags` (OG-219).
- The spy gauge is per slot: a slot presents only its own gauge. In the original, one CHudManager
  gauge is shared, so a DriveWell destructor would also hide a StayBetween gauge. The oracle
  cases have one condition kind only.
- `PhysicAttributes::GetRandomDestination`, `GameObjectManager::spawnNPC`,
  `ScriptManager::pause/resume`, the menu `Confirm` dialog and the CHudManager message boxes are
  unported callees. They stay required host methods.
- The oracle's world doubles model only what these functions read. A wrong double would
  diverge in both runs and go unnoticed. No double has the retail `GetRandomDestination`
  behaviour: destinations come from a fixture queue.
- `sprintf` of the unused begin/pickUp timer strings has no observable effect and is not
  reproduced. The distance computed for it is, so the `GetPosition` calls match.
- ORIGINAL_COVERAGE.md still lists these classes as `unported`, because that file is outside
  this task's writable set.
