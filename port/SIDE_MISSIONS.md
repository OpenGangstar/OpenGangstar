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

### OG-529: the radio button +128 press

OG-525 review D assumed that pressing the driving HUD's radio button (CHudManager +0x80) starts the side-mission
offer through `SideMissionManager::start`. The original code says otherwise (`llvm-objdump --mcpu=arm1136jf-s`,
port/build/reviews/OG-529/arm/):

| Address | What it does |
| --- | --- |
| 0x324ee0..0x324eee (`CHudManager::CHudManager` 0x324c85) | `new AnimatedButton(sprite, 42, 11)` (`movs r2, #0x2a; movs r3, #0xb`), stored at +0x80: the radio button is EvVButton type 11 |
| 0x3237bc `CHudManager::toggleRadioCB` | its only callers are `SideMissionManager::stop` 0x3479f6, `start` 0x347b8a and `update` 0x347c86: animation 43 while an offer waits, else 42 |
| `VirtualButton::processTouch` 0x32c729 / `processTouchRelease` 0x32c68d | Pressed, Held, then Released (or Canceled) of EvVirtualButton type 11 through `EventManager::raise` 0x35494d; no sound |
| `CDrivingControlHandler::activate` 0x32d98d | attaches events 9, 11, 14, 13, 0, 6. While driving, event 13's only receiver is this handler (`COnFootControlHandler` and `SniperControlHandler` attach 13 only while they are active) |
| 0x32dab2..0x32dad2 (`onEvent` 0x32da91) | the guards: `CControlManager::isLocked`, `ScriptManager::isInCinematic`, `getRace` / `Race::getState() == 1`; a dropped event only tests type 18 Released (skip) |
| 0x32dadc..0x32daea | event switch through the table at 0x425978: entry 13 is 0x32db56 |
| 0x32db56..0x32db5a | `ldr r3, [r4, #0xc]; cmp r3, #9; bhi 0x32daf8`: button types above 9 return. The button table at 0x4259b4 has entries 0..9 only (1 and 3 also return) |
| 0x347b68 `SideMissionManager::start` | `isMissionAvailable() && s_step == 2`: `toggleRadioCB(false)`, `pushState<GSSideMissionMenu>` (0x347a30: its only reference is GOT slot 0x4b498c, R_ARM_RELATIVE, whose only offset literal is 0x347ba8 in `start`) |

Nothing calls `SideMissionManager::start`, `update`, `init`, `draw` or `clean`: no BL or B in .text, no
relocation in .rel.dyn / .rel.plt names them, and their addresses (with or without the Thumb bit) appear only in
.dynsym and .symtab. The only calls into the manager are `GSSideMissionMenu::update`'s `stop` (0x2e36b4) and
`confirm` (0x2e36f6). `isMissionAvailable` is called only by the manager itself.

So a press of the radio button in retail raises three EvVirtualButton type 11 events that the driving handler
drops after its guards. It plays no sound, pushes no GS menu (`GSSideMissionMenu` is pushed only by `start`), and
changes no state besides the button's own VirtualButton flag 2 and `wasInRegionLastFrame`. Because the manager
never runs, the button always shows animation 42. It is drawn for the taxi (153), ambulance (5) and delivery (39)
metatypes (`CDrivingHud::show` bit 4), but nothing happens when it is pressed.

The port already matches this. `RetailDrivingControlHandler::onEvent` (retail_controls.cpp) has no case for
`RetailButtonType::radio` (11), so the event falls out of its button switch after the guards, and
`RetailSideMissionManager::start` keeps no caller. `radioButtonPress` (tests/world_host_side_mission_ui.cpp)
runs the chain on production code: the manager is brought to step 2 by its own update (sound 116,
`toggleRadioCB(true)`, animation 43), and the HUD's radio button (`RetailHud::radioButton`, the huds.bsprite
region) is pressed through `AnimatedButton::update` over `RetailControlHudInput`, the native TouchScreenBase and a
RetailEventManager with an active `RetailDrivingControlHandler`. The test covers a tap (Pressed, Held,
Released), a slide off the button (Pressed, Held, Canceled) and an idle frame. It checks the raised events and
that the handler made only its guard calls (every other RetailControlHost row throws). It also checks that the
manager stays in step 2, no GSSideMissionMenu is pushed, no sound or HUD call is made and animation 43 is kept.

CityRender (vulkan.cpp, not changed here) still leaves +0x80 out of its routing pass, so a touch on the drawn
button reaches the camera instead of the button. The original consumes that touch and raises the dropped events.
port/build/reviews/OG-529/notes.md describes the wiring.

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
   is drawn by the HUD (OG-264): production draws the bound `CityRender::hud`'s
   `SpyGauge::draw2d` 0x32b961 (cursor at `fillRight`); the slot presents nothing.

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
| `showSpyGauge` | the bound `RetailSpyGaugeHud` (`RetailHud::showSpyGauge`); read back as `RetailDriveWellSlot::hud().shown` |
| `setSpyGauge` | `Gauge::setPercentage` on the bound gauge; read back as `hud().fillRight` |
| `useDriveWellBackground` / `useSpyBackground` | `SpyGauge::fillFrame` of the bound gauge (`hud().driveWellBackground`); production draws that fill frame (OG-264) |
| `log` | `printf` of `retailDriveWellLog` to stdout, or `RetailMissionHooks::driveWellLog` when set |

### OG-175: the production Vehicle

Vehicle +511 bit 2 (mask 2) in the original (`llvm-objdump --mcpu=arm1136jf-s`, every `0x1ff`
literal load of the binary):

| Address | Function | Access |
| --- | --- | --- |
| 0x3133b0 | `Vehicle::collision` 0x313385 | +511 = 0 first |
| 0x31381c..0x313820 | `Vehicle::collision`, sound path 0x31385c | `+511 \|= 2` for a type-5 / type-8 contact (an NPC / the player), car above 10 km/h after an impact above 10 km/h |
| 0x336e42, 0x3370b4..0x3370b6 | `MissionConditionDriveWell::evaluate` 0x336e11 | reads bit 2; when set, -20 points and `+511 &= ~2` |
| 0x33c31c, 0x33c322..0x33c324 | `Script::executeCommand` opcode 86 DriveBad (0x33a3a8) | reads bit 2; when set, -20 points and `+511 &= ~2` |
| 0x30ab42, 0x31119e, 0x30eff2 | `Vehicle(int)`, `startDriving`, `UpdatePhysic` (stop-drag end) | +511 = 0 |
| 0x30ff02 | `Vehicle::init` 0x30fedd (built `movs #0xfd; lsls #1` / literal 0x1fd, then `adds #2`: no `0x1ff` literal) | +511 = 0, with +506..+510 (`RetailVehicle::init`) |

The other `0x1ff` loads (`UpdatePhysic` 0x30dec6 / 0x30dfc2 / 0x30eeee, `Update` 0x31405e /
0x3148f6, `collision` 0x31352a) test or set bit 0 only. Neither reader has a failure cause of its
own: DriveWell fails through `Mission::update` with cause -1 when its score drops below 0, and
DriveBad completes its blocking command when its points reach 0. Both target the player's vehicle:
opcode 72 0x33a76c passes `PlayerTest::GetPlayer()->getVehicle()` (vt+0x1c, 0x33a784..0x33a78c) to
the ctor 0x337151, and opcode 86 stores the same vehicle as its source.

The port keeps one adapter owner, `RetailWorldDriveWellVehicles<RetailVehicle>`
(world_host_wanted.h), for both production Script VM paths:

- CityRender path: `bindRetailScriptWorld` (vulkan.cpp) binds `RetailTravelHooks::driveWellVehicle`
  at every script site to `CityRender::driveWellVehicles` over `cityScriptRetailVehicle`
  (city_view.h). That is the CityPlayback car's RetailVehicle (`CityVehiclePose::physics`), named by
  the opening vehicle actor. `RetailMissionScriptHost` (retail_mission.cpp) reads opcode 72's
  Vehicle and opcode 86's `getHealth`, +511 load/store, +506..509 and +648 through it. OG-175 review:
  `speed` (the virtual `LevelObject::GetSpeed`, vt+0x58) of such a name is `Vehicle::GetSpeed` 0x307ba5
  (`_ZTV7Vehicle` slot; opcode 86 0x33c346, evaluate 0x336e4c): `RetailVehicle::getSpeedKmh`. Other
  objects still use `objectMotion`.
- Session path: `RetailScriptFlowFacadeWorld::driveWellVehicle` calls `of()` on the same class over
  the LevelObject's RetailVehicle. The facade no longer keeps an adapter map of its own.

Tests: `retail_vehicle_test` replays every scripted collision of the og109 oracle rows and checks
bit 2 and the adapter's reads and store on the genuine RetailVehicle. `retail_mission_production_test`
runs opcode 86 through the production host (`testDriveBadVehicle`). `city_collision_vehicles` runs a
MissionConditionDriveWell over the CityPlayback car's RetailVehicle (`verifyScriptRetailVehicle`).

### OG-472: the DriveWell Vehicle's lifetime

The original never frees the Vehicle a `MissionConditionDriveWell` holds while the condition lives:

| Address | What it does |
| --- | --- |
| 0x337156 (ctor 0x337151) | `str r1, [r0, #4]`: the raw `Vehicle*`, no reference count, id or weak link |
| 0x336e1a, 0x336e3c, 0x336e90 (evaluate 0x336e11) | loads +4 and calls vt+0x50 / reads +511, +506.. with no NULL test |
| 0x337311 / 0x337359 (D0 / D2) | `showSpyGauge(false)`, `useSpyBGInSpyGauge`: the Vehicle is not touched |
| 0x315760 (`GameObjectManager::LoadGameObject`) | the only `Vehicle(int)` 0x30a955 call: a Vehicle is a GameObjectManager object |
| 0x316579 (`GameObjectManager::despawn`, `checkForDespawn` 0x2dd194) | a level car (+0x1c set): vt+0x78 `Vehicle::disable` 0x310fa9, then `LevelObject::disable` 0x316e80 moves it to list 2 (`GameObjectManager::Add(obj, 2)` 0x316eda); a spawned car: vt+0x1c `Vehicle::OnDespawn` 0x310e75, `SpawnPoint::releaseSpawnObject` 0x306568 and vt+8 `GameObjectManager::Remove` 0x314f15 (unlinked, not deleted; vt+0xc `RemoveAndDestroy` 0x315f05 is for the other types) |
| 0x311018 / 0x310ea4 | both despawn paths call `Vehicle::repair` 0x30b9a5 (+health = `getMaxHealth()`, 0x30ba6e..0x30ba78) |
| 0x311020 / 0x310eae | then vt+0x70 `Vehicle::Stop` 0x309ead: clears +344 bits 0..2 and the body velocities; the GetSpeed word +0x3d0 (0x307bac), +506..+509, +511 and +648 stay |
| 0x311024..0x311036 / 0x310eb0..0x310ec2 | then vt+0x80 `Vehicle::clean` 0x310dcd (`DestroyWheels`, `b2World::DestroyBody` of the chassis, the PhysicAttributes deleted: no contact can write the car any more) and vt+0xa0 `cleanTargets` 0x30a491; neither stores to the fields the condition reads |
| 0x2de94c / 0x2de958 (`GS3DStuff::unload`) | the only Vehicle deletion besides teardown: `ScriptManager::unload` 0x33fcb0 deletes the Mission (+0x3c) and Race (+0x44) before `GameObjectManager::Clear` 0x314fa0 deletes every object (`GameObjectList::Clear` 0x314bb8, vt+0x10); `GS3DStuff::tearDown` 0x2df418 clears the objects first, with no update after |

So the condition goes on reading a disabled, repaired Vehicle that is no longer updated, until the
Mission clears it. The port destroys its RetailVehicle wherever it drops a car
(`playback.vehicle.reset()` at hummerRemovalReady, activatePostLcDrive, activateNextMissionVehicle and
the cinematic closings, a replaced CityVehiclePose, a traffic body). The port now keeps the original's
behaviour without the dangling reference:

- `RetailWorldDriveWellVehicles::release(vehicle, despawned)` (world_host_wanted.h) freezes the car's
  adapter (`RetailDriveWellVehicleOf::freeze`, retail_mission.h): it copies the health, +511, GetSpeed,
  +506..+509 and +648 the condition reads, and from then on reads them and stores evaluate's
  `+511 &= ~2` there. `despawned` applies `Vehicle::repair`'s health. The adapter stays alive with its
  owner, so the slot's reference stays valid, and a later Vehicle at the same address gets a new one.
- Every RetailVehicle the CityRender vehicle world destroys is released first:
  `~CityVehiclePhysics` calls `CityVehicleWorld::setVehicleReleased`'s observer before anything of the
  Vehicle goes. `bindRetailScriptWorld` binds it at every script site (`cityBindVehicleReleased`,
  `retailDriveWellReleaseObserver`, which holds `CityRender::driveWellVehicles` weakly).
- hummerRemovalReady (`checkForDespawn`'s despawn) releases the car with `despawned` before the reset.
- A RetailVehicle owned by a `std::shared_ptr` (RetailLevelObject's `enable_shared_from_this`) is
  tracked: a read after it was destroyed without `release` throws `logic_error` (no silent read of freed
  memory). `of()` retires such a dead adapter, so a new Vehicle at the same address gets a fresh one.
- OG-475 / OG-486: the session path does not release. The quit to the main menu's `GS3DStuff::unload` runs
  `ScriptManager::unload` 0x33fcb0 before `GameObjectManager::Clear` (`RetailWorldSession::beginUnload`), so the
  Mission and its conditions are gone before any car; `GS3DStuff::tearDown`'s Clear (Application::Quit) frees a held
  car with nothing reading the condition again. Any other destroy of a Vehicle a live DriveWell condition holds is
  refused before it happens (`RetailGameObjectManager::setDestroyGuard`, bound to
  `RetailWorldSession::levelObjectDestroyGuard`: `std::logic_error`), and a read of a destroyed car throws (OG-472).
  OG-475's release on every manager D2 is gone (VEHICLE.md "OG-486"). A session despawn keeps the RetailVehicle
  (`retailGameObjectDespawn`: `disable` or `Remove`), so its adapter reads the live, repaired car.
- OG-475: no CityRender removal site corresponds to an original despawn under a condition: the retail opcode-72
  scripts are 2 and 45, which CityRender never runs. The only original despawn of a held car is script 2's released
  limo (206 `Release(aLimo_00)` before 212 MissionOver; VEHICLE.md "OG-475"), on the session path.

Deviation: the frozen copy does not follow a later re-`Enable` of the same level car. The port builds a
new RetailVehicle for it (a new adapter); the original would reuse the disabled object, so a condition
still holding it would see the car again. Every port site that rebuilds a car the condition could hold
(activatePostLcDrive, activateNextMissionVehicle) clears the Mission conditions first, so no retail
flow reaches this.

Tests: `world_host_wanted_test` (`driveWellRelease`, heap fixtures whose every read checks that the
object is alive), `city_collision_vehicles` (`verifyScriptRetailVehicle` resets the CityPlayback car
under a live slot; `verifyUnreleasedDriveWellVehicle` checks the throw).

## Limitations

- In retail the side-mission manager has no caller. It is ported and proven against the
  original code, but not wired, matching retail. The production binding above is written but
  not instantiated.
- OG-175: every production Script VM site binds `RetailTravelHooks::driveWellVehicle` (see
  "OG-175: the production Vehicle" above). A name without a RetailVehicle is still reported as
  `unbound host: MissionConditionDriveWell(Vehicle*) 0x00337151: <name> is not a RetailVehicle`
  (a site without `wanted` reports `unbound host: WantedLevelManager +8 ...`). It never becomes a
  RetailMissionError, and no slot is taken.
- The spy-gauge background has no production owner (see the table above). The +511 store is `RetailVehicle::setStopFlags` (OG-219).
- OG-175: in the CityRender path nothing sets +511 bit 2 yet. `Vehicle::collision` sets it only for a
  contact with a type-5 (NPC) or type-8 (player) body, and the CityVehicleWorld holds no character
  bodies (VEHICLE.md). The pedestrian penalty is reachable once pedestrians are bodies of that world.
  OG-472 records what those bodies need (VEHICLE.md, "OG-472: character bodies"); OG-475 adds why they cannot
  follow the CityPlayback pose (Character::updatePosition 0x2f42cd, the player's mass 0.01; VEHICLE.md "OG-475").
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
