# Original mission lifecycle (OG-119)

`retail_mission_lifecycle.h/.cpp` port these classes from `libsanangeles.so`:

- **Mission** (Mission.cpp): `load` 0x335e61, `start` 0x3363d1, `update`
  0x3365f1, `end` 0x336961, `draw` 0x33620d, `fail` 0x335d8d, `idle` 0x3365a5,
  `message` 0x336345, `objective` 0x3363bd, `registerCondition` 0x335c4d,
  `clearConditions` 0x335c65, and the accessors (`getState`, `failureCause`,
  `failureCount`, `setFailureCount`, `skipFadeOut`, `resumeFadeOut`,
  `getLastObjectiveText`, `getCurrentMessage`, `mission`).
- **Checkpoint** (Checkpoint.cpp): `Load` 0x2f7601, `Update` 0x2f76f1,
  `enable` 0x2f7569, `show` 0x2f7809 and `hide` 0x2f77b9.
- **Reward** (Reward.cpp, HUD component +180): `setAnim` 0x32ad65,
  `setMessage` 0x32ad75 and `update` 0x32addd.
- **Revive** (Revive.cpp): the constructor 0x338e79, `update` 0x338c41 and
  `finishCashLostAnims` 0x338b55.

Every one of these functions is `matched` in
`games/gangstar-wch/config/functions.tsv`. The port follows the matched C++
statement by statement and was checked against the disassembly. The world
callees are host interfaces (`RetailMissionHost`, `RetailCheckpointHost`,
`RetailRewardHost`, `RetailReviveHost`), and each method names its original
callee. There are no default implementations.

## Composition with existing ports

- **RetailMissionTextState** (OG-115) holds the original Mission's
  `currentMessage`, `unknown8`, `unknown12` and `lastObjectiveText`.
  `RetailMission` keeps a reference to it and does not copy those fields.
  - `CHudManager::message172` requests from Mission and Revive are recorded
    in that struct: `Message::setMessage` updates `hud` and `hudRequests`.
  - OG-119 added `hudClears` and `hudClearAnimation` for
    `Message::clearMessage`.
  - `Mission::message` has one implementation, `retailMissionMessage`. Both
    `RetailMission::message` and the Script VM adapter call it.
- **Script VM** (OG-114/115): `RetailMissionHooks` has two new fields,
  `mission` and `missionHost`. When both are set, the ScriptManager wrappers
  in `RetailMissionScriptHost` run the ported Mission:
  - `missionStart` 0x33e8e9 runs `start`.
  - `missionOver` 0x33e889 runs `end` and then `bIsInCutscene = false`.
  - `missionFail` runs `fail`, and `missionIdle` runs `idle`.
  - `message` runs `message`, and `missionObjective` runs `objective`.
  - `missionState` reads `getState`, and `missionLastObjectiveText` reads
    `getLastObjectiveText`, which returns -1 outside state 4.
  - `Mission::update` from `resumeBlockingCommands` runs `update`.
  - `missionSkipFadeOut` and `missionResumeFadeOut` also set the flag in
    `RetailScriptWorldFields`.

  The existing `startMission`, `finishMission` and `showObjective` hooks then
  only present the result, and only when they are bound. When the two fields
  are not set, the previous behaviour is unchanged.
- **Conditions**: Mission holds up to 8 `IMissionCondition` pointers at
  +0xc4. The port counts them in `conditionCount`, and the host answers
  `evaluate` (vt+8), `cause` (vt+0x10), `draw` (vt+0xc) and `delete` (vt+4) by
  slot. OG-147: `RetailMissionConditionSlots` (retail_mission.h) adapts
  `RetailMissionConditions` to those calls. Slot i is list entry i, because
  `ScriptManager::missionRegisterCondition` 0x33e869 with the Mission bound
  runs `Mission::registerCondition` and then adds the condition to the list (a
  ninth condition goes to neither). `RetailMissionConditions::evaluate(slot)` is
  the per-condition test `update()` applies, without `update()`'s
  clear-on-failure. `missionClearConditions` runs `Mission::clearConditions`,
  whose in-order deletes clear the list.
- **DriveWell slot kind (OG-166)**: `RetailMissionCondition` has a sixth kind,
  `RetailDriveWellSlot` (retail_mission.h). It holds the OG-120 port
  `RetailMissionConditionDriveWell` (retail_side_mission.h, SIDE_MISSIONS.md);
  nothing of it is reimplemented. Script opcode 72 constructs it on the
  player's vehicle and registers it through `retailMissionRegisterCondition`
  with cause -1 (its vtable 0x4ace60 keeps `IMissionCondition::cause` 0x336a6d).
  The slot's `evaluate` is `MissionConditionDriveWell::evaluate` 0x336e11, its
  `delete` (`RetailMissionConditions::destroy`, run by
  `RetailMissionConditionSlots::remove` and by `clear`) is the destructor
  0x337311, and its `draw` 0x336dc1 is empty. While the spy gauge is shown the
  slot presents `Gauge::setPercentage`'s value as `spyGauge`, which is
  `CityRender::spyGauge`. SIDE_MISSIONS.md "Production binding" lists every
  host method's owner.
- **Checkpoint::Load**: `retailCheckpointLoad(record)` takes the
  `RetailCheckpointRecord` that the OG-116 `Structs::Checkpoint::Read` 0x315585
  reader produced (`RetailGameObjectManager::loadGameObject`). It is a template
  so that the header does not pull in the physics library. The function
  performs only the four stores of 0x2f7601:
  - radius +84 = `unknown88`
  - +88 = `unknown84`
  - +92 = `unknown80`
  - +96 = `unknown92`

  The preceding `Transformation::Load(data, CGameFactory::getInstance())` is
  the caller's LevelObject load. There is no second parser.
- **Mission::load** takes the records that `loadCityMissions` (city_assets)
  decoded from `Missions.gmap`. That reader has the same field order as
  `Structs::Mission::Read` 0x335e0d.

## Mission state machine (as executed)

`unknown8` is the countdown and `unknown12` its duration. `unknown16` = 1 means
fade-in. `update` first subtracts `elapsed` from `unknown8` while it is
positive.

| state | entered by | leaves when | to |
|---|---|---|---|
| 0 idle | ctor, `idle`, state 5 exit | `start` | 1 (or 2) |
| 1 fade-in | `start(id, d)`: timers = d; d = -1 gives 500 ms and text `field28` | `unknown8 <= 0` or skipped | 2, timers 3000, message slot 11 duration -1 |
| 2 intro | state 1; `start` after `skipFadeOut` (3000 ms, message slot 11) | screen press, skipped, or a timer <= 0 | 3 (timers 1000, `unknown16` 0, clearMessage(false)); with skipped: 4 directly |
| 3 fade-out | state 2 | `unknown8 <= 0` or skipped | 4, timers 0, touch inputs on, HUD shown if it was visible and not in a cinematic, clearMessage(true) |
| 4 playing | state 3 | a condition's `evaluate` is false: `lastFailureCause = cause()`, `fail()` | 6 |
| 5 complete | `end()`: timers 3000, text `completionTextId`, `addCash(cashReward, 3000)` | a timer <= 0 or skipped | 0, id -1, `setText(10, -1)` |
| 6 failed | `fail()` in state 4: `failures++`, conditions deleted | `idle()` (ScriptManager s_failure path) | 0 |

After the switch, `update` clears `currentMessage` when it is >= 0 and a timer
is <= 0. A failure in state 4 clears it directly.

`draw`:
- States 1 and 3 draw a black rectangle with alpha `unknown8*255/unknown12`.
  The product wraps in 32 bits, the quotient truncates, and only the low byte is
  stored. The alpha is inverted when `unknown16 == 1`. State 1 uses 255 when
  `unknown12 <= 0`.
- State 2 draws an opaque rectangle and the intro animation, if one is set.
- State 5 is `setText(10, 0x3049)`.
- Every other state draws the conditions.

`start` and `end`:
- `start` returns false for an id outside the loaded records.
- `start` reloads the intro sprite only when its name differs from the
  current one.
- `end` returns false when no mission is running.

## Checkpoint, Reward and Revive (as executed)

- **Checkpoint::Update.** It calls `GetPosition` twice and keeps the second
  result. It then computes `dx*dx + dy*dy + dz*dz` in single precision, in
  that order, against the camera position. A shown checkpoint (flags bit 2) is
  hidden when the distance squared is above `1e8f`, which is 100 m. A hidden
  checkpoint is shown when it is at or below that value. Then it calls
  `LevelObject::Update`.
- **show and hide.** Each grabs or drops the scene node only when
  `s_nodePoolID[metatype] != 0xff`. Each sets or clears bit 2, removes the
  checkpoint from its object list, and calls `GameObjectManager::Add(this, 0)`
  for show or `Add(this, 1)` for hide.
- **Checkpoint::enable.** It runs `LevelObject::enable`. Then it shows the
  "call your contact" tutorial (0x307e, 0x307f) once per process, using the
  static `s_bTutoCallContact`. The conditions are: tutorials are enabled, the
  metatype is 26, the mission failure count is above 0, and the game is not in
  a cinematic.
- **The radius test** belongs to WaitCheckpoint in the Script VM (OG-114). It
  uses the +84 radius from `retailCheckpointLoad`.
- **Reward payout timing.**
  - `setMessage(amount, duration)` acts only for `amount > 0`: it sets
    `timer = duration`, starts the reward animation, sets the cash and marks
    the reward active.
  - `update` returns at once in a cinematic.
  - While the reward animation is the current one, `update` advances it by
    `(int)elapsed`. When it ends, the cash is shown and the count-down starts.
  - The count-down computes `timer = (int)((double)timer - elapsed)`. At
    `timer <= 0` it hides the cash, clears `active`, and sets animation -1.
- **Revive timing.**
  - The constructor sets the penalty: 200 when dead, or
    `(wantedLevel + 1) * 50` when busted. The penalty is capped at the
    player's cash and passed to `SetCash` and `subCash`. The state becomes 2.
  - `update` first subtracts `elapsed` from `cashAnimationTime` while it is
    positive.
  - State 2:
    - It hides a visible skip button.
    - If script 17 is running, the state becomes 4.
    - When busted, it waits while script 90 runs, then calls
      `lockSwitchWeapon`.
    - When dead, it locks all weapons, switches the HUD weapon and clears the
      context armor, then waits while script 91 runs.
    - Finally it starts animations 12 and 13 and sets state 3.
  - State 3:
    - While animation 12 plays, it updates animation 13 (while 13 plays) and
      then animation 12.
    - When 12 ends, it sets `cashAnimationTime = 2000`, requests message
      0x305e (busted) or 0x305b (dead) for 2000 ms in slot 9, and shows the
      cash.
    - After the 2000 ms, it clears the slot-9 text and starts animation 14.
      When 14 ends, or when the Cash value is 0, it finishes.
  - Finishing calls `unlockSwitchWeapon`. A busted player with a positive
    keep-weapons cost who can pay it (or `isRichAsCroesus`) gets
    `GSBustedMenu`, and `update` returns true. Otherwise it locks all weapons,
    clears the armor and returns true.
  - State 4 calls `setCash(0)` and finishes the same way.
  - In state 0, `update` sets state 2 and returns false. Any other state
    returns false.

## Evidence

`port/build/reviews/OG-119/tools/og119_oracle.py` and `og119_cases.py` are
review-only and are never a runtime dependency. They build on the OG-099,
OG-111 and OG-140 oracles and execute the original ARM functions under
unicorn.

- **What executes.** Only the functions under test run, together with the
  Mission.cpp helpers they call with `bl` (`setTextToPrint`,
  `clearConditions`, `fail`, `message`). Mission::load also runs DataStream's
  typed reads.
- **Callees.** Every other callee, direct or through a vtable, is an endpoint
  that records a numeric token and returns a configured value. Stores to
  `bIsInCutscene`, `s_bTutoCallContact` and the inline
  `PlayerTest::setContextArmor` are tokens at the point where they happen. An
  unexpected callee or vtable slot stops the run.
- **Doubles.** AnimObject doubles store the animation id at +0x10 and count
  down a configured number of updates. The native recording host in
  `tests/retail_mission_lifecycle.cpp` models the same doubles and emits the
  same tokens.
- **Fixture.** The generated fixture `tests/retail_mission_lifecycle_cases.h`
  holds only numbers: 98 cases and 295 operations. Every operation's callee
  sequence and resulting state must match exactly:
  - **Mission, 19 scenarios.**
    - success: start, 500 ms fade-in, intro, fade-out, conditions, objective,
      end, completion box, idle.
    - failure: start with duration 0, screen-press skip, a failing condition,
      a repeated `fail`, `idle`.
    - Skips: `skipFadeOut` before start, a skip inside a cinematic, and skipped
      blocking commands in states 3 and 5.
    - Guards: invalid ids, and `end`/`fail` outside a mission.
    - Text: message and objective text with sound 224, and expiry of the
      message timer.
    - Draw: nine cases, including negative timers, the `unknown12 <= 0` branch,
      both fade directions, state 2 with and without an intro, the condition
      loop, state 5 and state 6.
    - Conditions and sprites: the 8-condition cap, reuse and reload of the
      intro sprite.
  - **Checkpoint, 67 cases.**
    - Update, 18 cases: flags 0, 2 and 6 at the exact 1e8 boundary, one float
      ulp past it, and above and below it.
    - show and hide, 12 cases: with and without a scene node pool.
    - enable, 33 cases: every combination of the tutorial conditions.
    - Load, 4 records.
  - **Reward, 4 scenarios:** payout timing over fractional frame times, zero
    and negative amounts, cinematic pauses, and another current animation.
  - **Revive, 8 scenarios:**
    - death and busted;
    - the busted menu, both by cost and by `isRichAsCroesus`;
    - a keep-weapons cost of 0;
    - script 17 running;
    - states 0 and 5;
    - the 14 animation ending before the cash reaches 0.
- **Missions.gmap.** The original `Mission::load` over the retail
  `Missions.gmap` gives 66 records. It reads 3931 of the 3933 bytes, and no
  record needs a seek. All seven integers and both string lengths of every
  record equal `loadCityMissions` (`retail_mission_lifecycle_assets`).
- **Script VM binding.** `testScriptBinding` runs MissionStart, then
  MissionObjective, then MissionOver on the VM with the ported Mission bound.
  MissionStart blocks for 35 updates of 100 ms: 5 for the fade-in and 30 for
  the intro. After that the objective's sound 224 plays, `end` pays the reward
  with `addCash(100, 3000)`, and `missionOver` clears `bIsInCutscene`.

## Production (vulkan.cpp, OG-147)

Production runs the one ported Mission over Missions.gmap. `CityRender::mission`
is loaded by `Mission::load` over `loadCityMissions` in `prepareCityTextures`,
and it shares `scriptMissionText` with every Script VM execution. Its hosts
are `CityMissionHost` (`RetailMissionHost` and the ScriptManager subset),
`CityRewardHost`, `CityReviveHost` and `CityCheckpointHost`. Each method names
the CityRender or CityPlayback field it reads or writes. The renderer-independent
pieces are in `retail_mission_production.h/.cpp`, which
`tests/retail_mission_production.cpp` tests.

### What replaced each approximation

- **Title card: Mission states 1 to 3.** These timers are gone:
  `missionTitleMs`, `missionRevealMs` and the
  `500 + min(3000, animation)` completion.
  - Every production mission start calls `beginMissionTitle`, which is
    `Mission::start(title id, -1)`. The start sites are the opening handoff,
    the end of the next-mission fade, the Script 33/36 arrivals, the post-LC
    marker and the LC mission. A rewound opening after a failure also starts
    again, because the script's MissionStart runs again.
  - `stepCityMission` runs the ScriptManager::update statements once per retail
    game update. `RetailMissionClock` splits the frame into
    1000 / FramePerSecond ms steps with integer elapsed times.
  - Mission states drive the presentation:
    - Mission::draw's rectangle alpha multiplies the scene brightness. State 1
      fades to black over 500 ms, state 2 is opaque and state 3 fades in over
      1000 ms.
    - State 2's `introAnimation.Draw` selects the title step by AFrame.
      `RetailMissionIntro` is the AnimObject over the title sprite that
      production loaded. The steps are checked to be that animation's AFrames.
    - The title label is drawn while MenuManager text slot 11 holds the
      record's `field28`. That is message172's `setMessage(field28, -1, 11)`,
      published when OBJECTIVE ends.
  - Production holds the opening playback and the route while Mission is in
    state 1 or 2 (`missionTitleActive`).
  - The route's mission cinematic starts when Mission leaves state 2, so it runs
    under the state 3 fade.
- **Mission complete: MissionOver, state 5.** `completeOpeningMission` is now
  `Mission::end` followed by `bIsInCutscene = false`. This covers the cinematic
  `missionOverMs` sites. The Script VM sites reach `Mission::end` through
  `RetailMissionHooks::mission`, and their `finishMission` hooks keep only the
  route work.
  - `end` calls `PlayerTest::addCash` 0x301389, which is
    `CHudManager::reward->setMessage` plus the cash.
    `CityPlayback::creditOpeningMission` adds the cash and marks the route
    mission paid.
  - It also records the achievements, stops sound 14, plays priority audio 25,
    loops ambient sound 101 and resets the wanted level.
  - The completion box is message172's `setMessage(completionTextId, 3000, 9)`.
    The completion caption is drawn while text slot 9 holds a record's
    `completionTextId`.
  - The `missionObjectiveAnimations` (OBJECTIVE/OBJECTIVE_END) and
    `missionCompleteMessageMs` are removed.
- **Reward.** `missionRewardFrameEnds`, `missionRewardMs` and
  `missionCashRewardEndMs` are removed.
  - `CityRender::reward` is `RetailReward(13)`, the same as
    `Reward(huds.bsprite, 13)`. `updateCityHud` updates it after message172 in
    every HUD update.
  - Its AnimObject plays MISSION_END. The load checks that animation 13 is
    MISSION_END and that the steps are its AFrames.
  - Drawing follows Reward::draw2d: while active and not in a cinematic, draw
    the AFrame's step, then the Cash amount while Cash is shown.
- **Failure: `Mission::fail`, state 6, and the s_failure path.**
  - A failed condition or a lost race (`CityPlayback::missionFailure`) calls
    `Mission::fail`, so state 4 becomes 6 and `failures` increases by 1.
  - A death sets PlayerTest flags240 0x4000 (`playerDeathFailure`).
  - `RetailMissionManager`, the ScriptManager::update 0x33f511 subset, then
    takes s_failure 1 or 5 and calls `enterFailure`. That runs `Mission::idle`,
    clears text slot 2 and then the GSFailure::ctor 0x2e1fd5 statements: HUD
    hide, ScriptManager pause, touch inputs off, and `missionIdle` (state 5) or
    `missionFail`.
  - The next update after the resume rewinds the scripts.
- **Revive.** The acknowledgement press of a death failure is GSFailure::update
  0x2e20dd.
  - The press creates `RetailRevive(busted = false)` unless achievement 3 is
    complete and 4 is not. This is `ScriptManager::respawnFromBustedOrDie`
    0x33e7ed. The press also resumes the ScriptManager.
  - `RetailMissionManager` calls `Revive::update` on every game update until it
    returns true.
  - The constructor's penalty goes through `PlayerTest::subCash` (cash and
    `recordCashSpent`). Its animations 12, 13 and 14 are AnimObjects over
    huds.bsprite, the same sprite as `CHudManager::reviveSprite`.
  - The busted path is genuine state flow in `RetailRevive`. OG-532: production
    enters it: a SpawnPoint cop's `NPC::_arrest` stores PlayerTest +424
    (`CityPlayback::playerArrested`), `playerUnknown424` reads it, and
    `keepWeaponsCost` / `richAsCroesus` / `pushBustedMenu` are bound (WANTED.md
    "OG-532"). Before OG-532:
    OG-149 checked for a producer and found none. The OG-143 `retailNpcArrest`
    (`NPC::_arrest` 0x2fd6c1) is the only writer of +424, through
    `RetailNpcCombatHost::setPlayerUnknown424`. It is reached only from
    `RetailAiNpcBinding::arrest`, which the ported NPC::Update calls. Production
    instantiates neither `RetailAiNpcBinding` nor `RetailNpcCombatBinding`: its
    NPCs are the native `CityFightOpponent`s, and they have no police AI. See
    "Still unbacked" for what the busted path needs.
- **Checkpoint markers.** `CityRender::checkpointMarkers` holds one
  `RetailCheckpoint` per marker mesh.
  - presentCity builds each marker's enable condition (the draw condition of
    its surfaces) as `markerOn`.
  - `Checkpoint::Update` 0x2f76f1 runs for every enabled marker against the
    frame's camera eye. The marker is shown within 100 m and hidden beyond.
  - A marker's surfaces are drawn only while bit 2 is set. A marker that is not
    enabled is reset to hidden.
  - `cityMarkerPosition` returns the posed checkpoint's position (the vehicle
    objective position or the race waypoint for those two markers).
- **Condition adapter.** `RetailMissionConditionSlots` (see "Composition")
  answers Mission's per-slot `evaluateCondition`, `conditionCause`,
  `drawCondition` and `deleteCondition`.
- **Condition ownership (OG-149).** Mission::update in state 4 is the only
  evaluator of production conditions. `CityPlayback::missionConditions` holds
  the condition objects of Mission +0xc4, and `Mission::conditionCount` is
  their count.
  - Registrations go through `retailMissionRegisterCondition`
    (retail_mission_lifecycle.h), which is ScriptManager::missionRegisterCondition
    0x33e869: first Mission::registerCondition, then the list. The registering
    sites are:
    - the Script VM, at every site;
    - the opening ProtectCar (`CityPlayback::updateMission`);
    - the post-LC tail conditions and the El Toro ProtectNPC
      (`registerCityMissionCondition`).
  - Deletions go through `retailMissionClearConditions`, which is
    Mission::clearConditions, or through Mission::fail, end and idle. The
    deleting sites are:
    - the Script VM's MissionClearConditions;
    - the payphone route's MissionClearConditions;
    - the failure retry (`acknowledgeFailure`);
    - the 20 route resets (`clearCityMissionConditions`).
  - OG-443: the failure retry rebuilds the playback (`*this = CityPlayback{}`)
    but keeps the list's CHudManager and PlayerTest bindings, because the
    condition objects reach `Application::GetInstance()->GetHudManager()`
    (Application +0x4c) and the retry does not rebuild it. A retried opening
    ProtectCar runs its ctor 0x337718 again, which calls
    `CHudManager::useDriveBadBGInSpyGauge` 0x323820. That function loads the
    +0x98 SpyGauge and calls `SpyGauge::useDriveBadBG` 0x32b90c (+0x54 = +0x60),
    so `CityRender::hud` shows the DriveBad background. Before this fix the
    rebuilt list was unbound, and the retry stopped with `unbound host:
    CHudManager::useDriveBadBGInSpyGauge 0x00323821`. That happened in the Play
    path and in `city_collision_test <assets>`. CTest runs that mode as
    `city_collision_assets` when `OPENGANGSTAR_RETAIL_ASSETS` is set.
  - Both helpers throw `RetailMissionError` if the Mission count and the list
    ever disagree. No production site edits the list directly.
  - OG-166: the Script VM's opcode 72 (DriveWell) registers a
    `RetailDriveWellSlot` through the same helper. It needs
    `RetailTravelHooks::driveWellVehicle` (the genuine RetailVehicle) and
    `RetailMissionHooks::wanted`. OG-175: `bindRetailScriptWorld` binds the
    first at every production site to the CityPlayback car's RetailVehicle
    (SIDE_MISSIONS.md "OG-175"). A name without a RetailVehicle is reported
    as `unbound host: MissionConditionDriveWell(Vehicle*) 0x00337151 ...`,
    not as a RetailMissionError.
  - `bindMissionLifecycle` binds `mission`, `missionHost` and `conditions`
    together. The six Script VM sites that bound only `conditions` now bind
    the Mission as well:
    - the van protection fight;
    - the tagged fight;
    - the van acquisition, re-entry and handshake;
    - the mission car drive;
    - the post-basketball vehicle;
    - the Hummer route tutorials.
  - Before each evaluation, `CityMissionHost::evaluateCondition` sets the frame
    the condition objects read (`cityMissionConditionFrame`):
    - During the post-LC tail, the frame holds the tailing actors at
      `postLcTailMs`, with the cinematic flag clear.
    - Otherwise it is `CityPlayback::missionConditionFrame`: dialogue as the
      cinematic flag, the player position (or the opening vehicle's), the fight
      NPCs, and the opening vehicle.
  - A failing condition makes Mission::update set `lastFailureCause = cause()`
    and call `fail()`, so state 4 becomes 6 and `failures` increases by 1. In
    the frame tail, `CityPlayback::presentMissionFailure` turns a
    `failureCount` increase that no production failure source reported into
    `missionFailure = Mission::failureCause`. That failure has already run
    Mission::fail, so the tail does not call fail again.
  - `CityRender::spyGauge` is what the StayBetween slot presents in
    Mission::draw's condition loop.
  - CityPlayback::updateMission keeps only the explosion update and the
    ProtectCar registration.
- **nativeUnloadAllSounds (OG-149).** `CityMissionHost::unloadAllSounds` is
  `RetailAudio::stopAll`.
  - In the original, nativeUnloadAllSounds 0x2d232d makes a
    `CallStaticVoidMethod` on `unloadAllID` (GOT +0x6624), the Java
    `GLMediaPlayer.unloadAllSounds`. The OG-129 apkout smali shows that this
    method calls `unloadSoundBig(i)` for every index. That call releases the
    index's MediaPlayer, clears it and sets its state to 1.
  - The port's `WaveOutMediaBackend` represents a missing (released) player as
    an erased voice. That is the state `stopAll` (`voices.clear()`) leaves.
  - RetailAudio's flag-2 gate is set by init and never cleared, so it does not
    change the result.
  - Not modelled: Java's `System.gc()`, the log line and the `numPlayerPlayed`
    counter.
- **HUD clears.** `feedCityHudMessage` presents new
  `RetailMissionTextState::hudClears` through `Message::clearMessage`
  0x328e7d (`hudClearAnimation`), as well as new `hudRequests`.
  `stepCityMission` feeds after every game update, so requests and clears stay
  in call order. Message::update's MenuManager::setText calls are kept in
  `CityRender::menuTexts`, and Message::update receives
  `ScriptManager::isInCinematic`.

### Host methods without a genuine production backend (still unbacked)

The callees in the first list are counted in `CityRender::missionUnboundCalls`.
The opening smoke test prints that list. OG-149 leaves 11 entries:

1. `SaveGame::SampleAndSave` (`Mission::start`). There is no production
   `RetailSaveSource`, because most of what SampleAndSave writes has no
   production owner (SAVES.md, "Mission binding"):
   - the WeaponManager weapons (block 2), ammo (block 3) and weapon limit
     (block 13);
   - the ScriptManager script table (`scriptCount`, `savedScript`, block 15);
   - the tutorial and cutscene flags (blocks 6, 7, 9, 10, 11, 18 and 19);
   - the context-1 armor;
   - PlayerTest +0x17f.

   The opening smoke test counts 3 calls.
2. `PlayerTest::clearPhotoTargets` 0x301061 (`Mission::end` and `fail`).
   Production has no PlayerTest photo-target list. The smoke test counts 2
   calls.
3. Revive `WeaponManager::lockAllWeapons` 0x3319a1. The disassembly shows what
   it does: it sets +0x1c[context] to -1, locks weapons 1 to 9 of the current
   context, zeroes its 7 ammo counters and calls
   `CHudManager::toggleWeaponSelector(false)`. Production has no WeaponManager.
4. Revive `CHudManager::switchWeapon` 0x3238ad. It calls
   `WeaponManager::nextWeapon(1)`, `AnimatedButton::setWeaponAnim`,
   `WeaponManager::swapWeapon` and `Ammo::setWeapon`. Production has no
   WeaponManager and no weapon button.
5. Revive `ScriptManager::hideSkipButton` 0x33d195. It calls
   `skipButton->hide` (vt+0xc) and `setText(3, -1)`. It is unreachable in
   production: Revive calls it only while `isSkipButtonVisible` is true, and
   production's skip control (the startup cinematic's `canSkip`) has ended
   before any Revive exists.
6. Revive `findScript(17)->getState()`.
7. Revive `findScript(90)->getState()`.
8. Revive `findScript(91)->getState()`.

   OG-471: 6 to 8 are bound. They read the production script table
   (`CityRender::routeScripts`, a `RetailScriptStateTable`). Script 17 is in it
   from the startup script 94's UnlockScript(17) to its closing (the payphone
   handoff's UnlockScript(18) and Script::finalize), so a death in the opening
   takes Revive state 4 (`PlayerTest::setCash(0)`), as in the original. OG-491:
   scripts 90 and 91 (the busted and death cutscenes) are read from
   `CityRender::failureCutsceneScripts`, which runs them from GSFailure's press to
   their Script::finalize, so Revive waits on them as in the original (section
   "OG-491").
9. Revive busted path: `WeaponManager::getKeepWeaponsWhenBustedCost` 0x331a09.
10. Revive busted path: `PlayerTest::isRichAsCroesus` 0x300de5.
11. Revive busted path: `pushState<GSBustedMenu>`.

    OG-532: bound (WANTED.md "OG-532": the Player WeaponManager's cost, false,
    and CityRender::bustedMenu). Before OG-532 these three threw, and a genuine
    busted path needed four things:
    - a production PlayerTest +424 owner that `ScriptManager::update` reads
      (`playerUnknown424`);
    - a production NPC that runs `RetailAiNpcBinding` with a
      `RetailNpcCombatHost` whose `setPlayerUnknown424` writes it (police
      `NPC::_arrest` 0x2fd6c1);
    - `GSFailure`'s busted cutscene (script 90);
    - GSBustedMenu and the keep-weapons cost (the WeaponManager).

The following callee is also unbacked, but it is not counted:

- `Checkpoint::enable` (the "call your contact" tutorial) is not bound. Its
  `CityCheckpointHost` methods throw.

OG-149 bound `nativeUnloadAllSounds` 0x2d232d (see above). Before OG-149, the
opening smoke test counted it twice.

These are answered from production facts rather than a dedicated system:

- `areBlockingCommandsSkipped` is the mission cinematics' ScriptManager +0x14
  (OG-541, HUD.md "OG-541": the +0x48 skip button's skipCutscene sets it until
  the skipped CinematicEnd's State3); CityStartupPlayback's skip ends before any
  Mission::start.
- `PlayerTest +424` is false (no arrest).
- `getAmbientSound` is 101 (context 0).
- `GetScreenDimensions` is 480x320, the HUD space.
- `rewindRunningScripts` is done by the failure acknowledgement's per-site
  resets.
- Checkpoint `LevelObject::Update` is `poseCityCheckpoint`.
- The scene-node pool, grab, drop and GameObjectManager lists are the marker
  mesh's drawn or not drawn state.

These are stores with no production reader:

- `bIsInCutscene`, `CameraManager::touchScreenInputs` and `CHudManager`
  visibility.
- The weapon-switch lock.
- Revive's `Cash::AlignLeft`/`SetPosition`. Revive::draw2d, their only reader,
  is unported (HUD.md).
- Text slots other than 9 and 11.

### Production limitations

- **Condition timing (OG-149).** The conditions are now evaluated in the retail
  game updates of `stepCityMission`, and only while Mission is in state 4. The
  frame values are read when each condition is evaluated, which is before that
  frame's player movement, and their elapsed time is the update's integer
  elapsed time. Before OG-149 they were evaluated once per frame after
  movement, with `clamp(delta, 0, 1000)`, whatever the Mission state was.
  Conditions registered while Mission is not in state 4 wait for state 4, as in
  the original.
- **The opening smoke test does not reach a condition.** Its fixtures register
  none (one clear, with a count of 0, in state 4), so conditions are covered by
  CTest: `city_collision_assets` over the retail opening, and
  `retail_mission_production`. OG-452: `--opening-retry-smoke-test` plays the
  opening's ProtectCar in live frames, fails it, retries it and plays on to the
  payphone handoff (see "OG-452" below).
- **Smoke probes.** Three checks in the Continue walkthrough (Script 20 ally
  protection) copy `missionConditions` and call `RetailMissionConditions::update`
  on the copy. They read the list's verdict and do not fail the Mission. That
  branch was not run.
- **The Script VM sites bind the Mission** (`bindMissionLifecycle`). These are
  `missionStart/Over/Fail/Idle`, `message`, `missionObjective`, `missionState`,
  `missionUpdate` and, since OG-149, `missionRegisterCondition` and
  `missionClearConditions`.
- **Revive and Cash draws.** `Cash::update` has no count-down, and the Revive's
  Cash value is genuinely the constructor's penalty, so the Revive ends through
  animation 14 (HUD.md, OG-149). `Revive::draw2d` and `Cash::draw2d`/`drawCash`
  are unported, and production draws no Revive.
- **Per-site scripts.** Production has no single ScriptManager. The vehicle
  name banner, the cinematic bars, the achievement widget and the weapon
  tutorial of ScriptManager::update stay with the per-site executions and
  CityStartupPlayback.
- **The Continue walkthrough** branch of the opening smoke test (taken only with
  a saved checkpoint) was updated for the Mission state and Reward fields, but
  it was not run.

## OG-217: the production Mission host (cluster K30)

`RetailWorldMissionHost` (world_host_mission.h) is the production `RetailMissionHost`: the 33
callees of the ported Mission outside Mission.cpp, over native owners. The world session composes it
(`RetailWorldSession::missionHost`) and the K02 boundary returns it as `missionHost()`, so
ScriptManager::missionIdle (resetGame's first statement) runs `Mission::idle` on it during world-load
step 11. Owners:

| Callee group | Native owner |
| --- | --- |
| bIsInCutscene | the application byte (`RetailWorldSessionOwners::hudInCutscene`) |
| SaveGame::SampleAndSave | `RetailSaveGame` over the save directory and the K41 `RetailSaveSource` |
| MenuManager::setText | the application `RetailMenuManager` |
| CameraManager::setTouchScreenInputs | the application `RetailCameraManager` |
| introSprite / introAnimation (Mission +0x78 / +0x20) | the host: `readRetailSprite` of the record's sprite, a `RetailAnimObject` (Reset / SetPosition / SetAnim / Restart / IsAnimOver / Update / Draw bodies) |
| SoundManager / nativeUnloadAllSounds | the K12 `RetailWorldMissionSound` dependency |
| CHudManager isVisible / hide / show | the session's K11 `RetailWorldHud` |
| WantedLevelManager::resetWantedLevel | the session's WantedLevelManager (`RetailSessionHost::resetWantedLevel`) |
| ScriptManager checkScreenPress / areBlockingCommandsSkipped / isInCinematic | Application +0x2c `TouchScreenBase` and GetScreenDimensions; ScriptManager +0x14 (the loaded `RetailScriptVm`'s cursor, the ctor's 0 before loadScript); +0x10 (`RetailSessionHost::inCinematic`). checkScreenPress's +0x18 store is held by the host (`lastScreenPress`). |
| PlayerTest addCash / clearPhotoTargets / getAmbientSound | the session's Player (`RetailPlayerWeaponState`, `photoTargets`, `getAmbientSound`); addCash's CHudManager +0xb4 `RetailReward::setMessage` over the K31 `RetailRewardHost` |
| AchievementManager recordMissionCash / recordMissionEnded | the session's K13 `RetailAchievementState` |
| IMissionCondition objects (Mission +0xc4) | the host's `RetailMissionConditions` through `RetailMissionConditionSlots`; each evaluate reads ScriptManager::isInCinematic, the Player's GetPosition and the K33 `RetailWorldMissionTargets` |
| Application::GetScreenDimensions, IVideoDriver::draw2DRectangle | the application screen size (dependency); the rectangle and the intro `AnimObject::Draw` commands are recorded in issue order (`takeDraws`) for the renderer |

Ported for it: nothing outside world_host_mission.cpp. `PlayerTest::addCash` 0x301389 and
`clearPhotoTargets` 0x301061 (the +0x1e4 irr::core::array clear, whose +0x1f1 byte is the array's
is_sorted flag), `ScriptManager::checkScreenPress` 0x33f4c9 and the Mission +0x20 `AnimObject::Reset`
statements are host bodies; the rest call existing ports.

Evidence: `world_host_mission_assets` replays `tests/world_host_mission_original.inc`
(port/build/og217/og217_oracle.py: the original Mission::idle / start / update / end and the callee bodies
under unicorn) through the ported Mission over this host: 33 sections, 348 of the 361 rows (every K30
call in order and the Mission / message172 / cash / Reward / intro / touch state after). The other 13 are
callee bodies of session owners: `retail_world_session_assets` compares the isInCinematic row of the
session's state (0), the areBlockingCommandsSkipped cursor 0 row (also among the 348) and the four
getAmbientSound rows (every context, over the session's playerContext). Not compared: the isInCinematic
states 1..7 (no ported statement writes ScriptManager +0x10; the session holds the ctor's 0) and the
cursor -1 row (no ported Script command makes +0x14 negative). `retail_world_session_assets` checks the
session's composition: loadScript (called in GS3DStuff::load order, after step 9's switchContext(0))
runs Mission::idle and, with the session's K14 hosts (OG-210), resetGame's `PlayerTest::switchWeapon`,
and completes; its only other-cluster reaches are rig answers (K17 RetailCharacterHost::inCinematic and
the two RetailMenuHost::findText of Mission::idle's setText). inCinematic, blockingCommandsSkipped and
ambientSound of the session match the original rows.

Not done: the K12 / K31 / K33 / K41 dependencies have no production implementation (the session borrows
them). The application (OG-151) must pass them and the screen size, and present `takeDraws()`. The conditions' texts need no
reader: the session's condition list writes them into the MenuManager itself (OG-753).

### vulkan.cpp CityMissionHost (OG-151 duplicate analysis)

CityMissionHost implements the same 33 methods over CityRender / CityPlayback copies. OG-151 replaces it
with `RetailWorldSession::missionHost()`. Method by method:

| Method | CityMissionHost | Production | OG-151 consequence |
| --- | --- | --- | --- |
| clearInCutscene | `CityRender::scriptInCutscene = false` | `bIsInCutscene` owner | same byte once the application passes scriptInCutscene as `hudInCutscene` |
| sampleAndSave | counted in `missionUnboundCalls`; nothing saved | RetailSaveGame (Gangstar2.sav when a game is loaded) | needs the K41 source; mission starts begin to save |
| setText | `CityRender::menuTexts` (RetailMenuTexts) | `RetailMenuManager::setText` (MenuFX fields) | the slot 9 / 11 presentation must read MenuManager |
| setTouchScreenInputs | `CityRender::touchScreenInputs` | `RetailCameraManager::touchScreenInputs` (+0x98) | delete the CityRender flag |
| loadIntroSprite .. drawIntroAnimation | `RetailMissionIntro` over title sprites preloaded by name (throws for others); draw records an AFrame index | the record's ASprite read at start; `AnimObject::Draw` paint commands in `takeDraws()` | the title textures come from `introSprite()`; RetailMissionIntro becomes unused |
| soundStop / playPriorityAudio / playSound / unloadAllSounds | `city.audio`, skipped without audio, `runtime_error` printed and swallowed | K12 dependency, nothing swallowed | K12 binds RetailAudio |
| hudVisible / hideHud / showHud | OG-502: `CityRender::hud` (CHudManager isVisible / hide / show; show also clears scriptInCutscene) | K11 RetailWorldHud over RetailHud | delete hudVisible |
| resetWantedLevel | `CityRender::wanted` (duplicate RetailWantedState) | the session's WantedLevelManager | covered by OG-219's wanted duplicate |
| screenPressed | `std::exchange(missionScreenPressed, false)` | TouchScreenBase::isRegionPressed(whole screen) + clear, ScriptManager +0x18 | the frame's press flag goes away |
| blockingCommandsSkipped | CityRender::missionCommandCursor (OG-541) | ScriptManager +0x14 | a skipped cutscene now ends the title fade |
| inCinematic | startup / payphone / post-fight playback present | ScriptManager +0x10 | per-site cinematics must drive the session ScriptManager |
| clearPhotoTargets | counted unbound | PlayerTest +0x1e4 clear | real |
| addCash | Reward + `creditOpeningMission` / saturating `playerCash`; no rich-as-Croesus | PlayerTest::addCash (rich test, wrapping add) on the session Player | the route's mission credit must come from the Player's cash |
| recordMissionCash / recordMissionEnded | `city.achievements` when present (skipped otherwise) | the session's K13 state | covered by the K13 duplicate |
| ambientSound | constant 101 | getAmbientSound of the Player's context (100 for context 1) | context 1 plays 100 |
| evaluateCondition .. deleteCondition | `missionConditionSlots` over `CityPlayback::missionConditions`, frame from the playback / post-LC tail actors | the host's list; frame from ScriptManager, the Player and K33 | the Script VM sites register into `missionHost().conditions()`; K33 provides the targets |
| screenDimensions | constant 480 x 320 | the application screen size | wide screens fade the whole screen |
| drawRectangle | throws unless 480 x 320; keeps the last alpha | every rectangle recorded in order | the renderer presents takeDraws() |

The `RetailMissionManagerHost` part of CityMissionHost (8 methods) is K31's.

## Limitations

- The Mission's condition objects are host slots. `RetailMissionConditionSlots`
  presents a condition's timer, warning and gauge from its last `evaluate`; the
  original condition objects compute their own draw state in `draw`.
- `introSpriteName` is a `std::string`. The original copies the name with
  `strcpy` into a 64-byte buffer, so a name of 64 characters or more would
  overflow there, and the port does not reproduce that.
- `Mission::draw` in state 3 with `unknown12 == 0` throws
  `RetailMissionError`. The original divides by zero, but `update` never
  leaves state 3 with that value.
- `start` and `end` index the mission array without a check in the original;
  the port throws `RetailMissionError` for an out-of-range current id.
- `loadCityMissions` rejects a zero count and trailing record bytes. The
  original accepts both and seeks past trailing bytes. The retail file has
  neither.
- Checkpoint::Load against all 370 retail checkpoints is covered only
  indirectly: `buildRetailScriptObjectIndex` performs the same four-field
  mapping. The oracle cases verify the mapping itself.
- `Revive` keeps the constructor's `Cash::SetCash` value in `penalty` for
  callers. The host's `cash()` is `Cash::GetCash`. The two are separate,
  as in the original, where the Cash widget counts down on its own.

## OG-404: script 18 (the LC mission) in live frames

The cp18 Continue smoke step runs all of script 18 in 16 ms frames with
presses (vulkan.cpp, `!postLc` branch): the intro (0-76), the Hummer entry
and pier drive (77-81, OG-295), the pier scene (82-111), the weapon shop
drive and scene (112-138), the shop approach, tutorial, unlock, highlight
and entrance (139-147), the shop menu, the return to the Hummer and the LC
drive (148-151), and the LC closing scene (152-199) with its reward and the
script 25 handoff. The step teleports the player to markers and the Hummer
onto its drive checkpoints, as the other checkpoint steps do.

Stops found and ported:

- `unbound host: Shop::trigger 0x00305e29 [script 0 opcode 64 record 3]`.
  WaitCheckpoint 0x33a8fe's first run on a Shop source is `addAi(source,
  true)`, which calls Shop::trigger(false) 0x305e29
  (`if (flags & 2) +0x68 = value`). The CityRender host left it unbound.
  `RetailTravelHooks::shopTrigger` now carries it, and CityRender keeps the
  entrance's Shop +0x68 (`weaponShopTriggered`). The enter press is
  Shop::trigger(true) (handleEnterShopPressed 0x32e5bd: +0x68 and
  pushState<GSWeaponShopMenu>), and Shop::triggered 0x305ccd reads +0x68.
  Before, `shopTriggered` was the press of the current frame.
- Script 18 145 HudHighlight(5) (111, 0x339de8) was decoded and dropped
  from the shop program. It now runs: CHudManager::blink 0x323705 has one
  owner, `retailHudBlink` (retail_hud.cpp), shared by `RetailWorldHud::blink`
  and the CityRender binding (`blinkHud`), and blinks the enter shop button
  (CHudManager +72, force).

Vehicle repair at the handoff: script 18 6 Enable(Marker_Hummer_LC,
aHummer_00) 0x33b490 calls the Vehicle's vt+0x74, Vehicle::enable 0x30bb65,
which always ends in Vehicle::repair 0x30b9a5. Repair sets health to
getMaxHealth (vt+0x4c, +0x394), clears +0x1a5 (exploding), and resets the
deformation. Mission 1's damage is therefore gone in the original too, and
the port's reset and placement at the handoff matches it. The cp18 step
damages the car before the marker and asserts the repaired state.

OG-717: the CityRender weapon shop menu is GSWeaponShopMenu 0x2e3c49 /
Menus::InGameWeaponShop (0x2ea1b5, menu_runtime_fx), opened by Shop::trigger,
which records the shop (AchievementManager::recordShopWeapon 0x345925). The
ScriptManager is paused under it, so script 18 goes on when it has closed.

OG-404 review: the payphone fight's HudHighlight(3) (script 17 103) now
runs first in the payphone lock program and blinks the attack button
(CHudManager +76) through the same `retailHudBlink` (`blinkCityHud`).
Script 17's earlier tutorial HudHighlights (32, 38, 44, 45: elements 0, 4,
1, 2) are still decoded and discarded by the generic decoder
(city_assets.cpp, opcode 111): the CityRender opening tutorial does not
run them as commands.

## OG-409: script 25 (the Loco mission) in live frames

The cp25:2 Continue smoke step runs all of script 25 in 16 ms frames with
presses (vulkan.cpp, `postLc && !postLoco` branch): the marker, title and
intro (0-43), the Hummer drive (44-47), the arrival fade and Loco scene
(48-97), the tail (98-113), the confrontation (114-164), the two walking
checkpoints (165-166), the phone scene (167-205), the third checkpoint
(206), the fight introduction (207-227) and the fight (228-237) through
MissionOver, the reward and the script 26 marker (238 unlocks script 26).
The step teleports the player to markers and targets, the Hummer onto its
drive checkpoint, and the player 4500 cm away from the Locos for the
fight's WaitEscape gates. It sets no script state; the earlier step's
direct `CityPayphonePlayback::advance`, `CityPlayback::drive` and
`postLcTailMs` writes are gone.

Stops found and ported:

- Script stuck at WaitStolen (44) where the original continues: script 25
  37 MoveTo(aHummer_00, Player) is ScriptManager::moveObject 0x33f0f9 with
  a vehicle (s_type 3) target: PlayerTest::setVehicle (vt+0x10), +0x138 =
  the car and +0x174 = 5 (0x33f1a8..0x33f1be), so the next PlayerTest
  update (case 5: enterCar, flags240 0x400) seats the player. The port
  decoded the cue but put the player on foot beside the car and waited for
  an entry press. `CityCinematicPlacement::seatVehicle` now records the
  seat, and `activatePostLcDrive` seats the player in the Hummer (native
  occupied car, last used vehicle, CamDefault's cameraEnterMode(2, car,
  0.1)); WaitStolen passes on its first run.
- Tail 107 / 108 WaitPathEnded (49, 0x33ab38) were dropped by the timeline
  reader: the walks to the d markers (109 / 110) started at 8000 ms over the
  paths (104 / 106), so the Locos jumped to their path ends. The reader keeps
  them (`CityMissionCinematic::pathWaits`) and `bindCityPathWaits` delays
  every later motion, fade, audio cue and tutorial, and the scene's end, to
  the end of the actor's path motion.
- Tail 102 blocking ShowTutorial(0x3079, 0x3078) (112, 0x339dbc) was
  dropped. It is kept (`CityMissionCinematic::blockingTutorials`, caption
  from sheet 3) and, as script 18's vehicle tutorial, it holds the tail
  (postLcTailMs) and the player (`cityBlockingTutorialShown`) until a press
  dismisses GSBlockingTutorial. 114 HideTutorial then pops nothing (Tutorial
  depth 0), as in the original.

Review fixes (OG-409 review):

- 0x339dbc pushes only when ScriptManager +0x4e is set (`ldrb` at
  0x339dc2). That byte is a user option: the ctor 0x33cfc6 stores 1,
  Menus::OptionGameSettings::Notify and Preferences::LoadAndApply block 3
  write it. The tail site and the CityRender script hooks (vehicle, shop,
  fight tutorials) now read the application's word
  (`RetailApplication::scriptManagerTutorials`) instead of a constant true.
  Production has no writer yet, so the value is the ctor's 1.
- GSBlockingTutorial::ctor 0x2e0cf4 calls ScriptManager::pause (+0x4c = 1)
  and ScriptManager::update 0x33f510 returns on entry while it is set;
  StateMachine::update 0x2d6368 updates only the top state. CityRender no
  longer runs Mission::update (`stepCityMission`) while either
  GSBlockingTutorial caption is shown (`cityBlockingTutorialShown`).
- `bindCityPathWaits` throws when a timed entry it does not delay (camera,
  dialogue, placement, vehicle drive, deferred disable, actor animation,
  follow camera, MissionOver) is at or after a WaitPathEnded.
- The cp25:2 step also checks the seat's last used vehicle and vehicle
  camera, that a held forward key, Mission::update and the tail do not
  advance under the tutorial, and that no mission condition is registered
  when the fight introduction's 208 MissionClearConditions (dropped by the
  timeline reader) would run.

Recorded, not changed:

- LimitToWeapon(0) / release (80 / 81: 5, 41, 56, 94, 117, 158, 170, 204)
  are dropped by the timeline reader (city_assets readCinematic), as in the
  other missions' scenes. Their effect is the HUD weapon switch
  (hudLimitToWeapon, CHudManager), HUD code that OG-407 owns. (OG-496: the timeline reader now records them
  and CityRender runs them at their scene time, except 204, which runs after the scene in another command run;
  VEHICLE.md "OG-496".)
- Fight 228 / 229 NPCWeapon(Loco_00 / Loco_01, 0) are validated by the reader and, since OG-422,
  run at the fight handoff (`postLcFightWeapons`, `CityPlayback::setNpcWeapon`): both Locos keep
  Fists (their record weapon is the Beretta), and keep +392 = 0 into script 27 in a chain.
- Confrontation 120 / 122 StopObject(Loco_00 / Loco_01) are dropped by the
  timeline reader; the next commands (121 / 123 MoveTo) place both Locos.
- While a GSBlockingTutorial caption is up, CityRender holds the player,
  Mission::update and script 25's tail timeline, but not every other
  per-frame update of its world; the original updates only the top state.
- Fight intro 208 MissionClearConditions is dropped by the timeline reader;
  the step asserts the condition list is empty there.

## OG-412: script 26 (the guard and Cooper mission) in live frames

The cp26:3 Continue smoke step, and the script 26 part of cp25:2, run all
of script 26 in 16 ms frames with presses (vulkan.cpp, `postLc &&
!postCooper` branch): the marker, fade and title (0-2), the intro (3-30),
the guard (31-34: Enable(LocoGuard_00), WaitKilled, Wait 500,
StopObject(Player)), the Cooper scene (35-50), and the chase (51-57:
Enable(Loco_00), VehicleChasePlayer(Loco_00, aCooper_00), WaitEscape(Loco_00,
20000), Release x3, MissionOver), the reward and the script 27 marker (58
unlocks script 27). The guard falls to real F (punch) key
messages through `touch->message` (OG-447: the punch press takes the lock, as
PlayerTest::attack does; Q only releases one). OG-449: before the punches the
step taps the guard with a real left click at its screen point (once it is on
screen), and requires that the tap locked it (CameraManager::processTouchRelease ->
tappedTarget); the earlier step's 50 to 1000 ms frames
and direct `punchLocoOpponent` calls are gone. The step teleports the
player to the marker, next to the guard, and 1 cm inside then 1 cm outside
the 20000 cm escape distance from the Cooper (OG-346's 3D length) for
WaitEscape, as the other checkpoint steps do; it sets no script state. The
first frame outside ends the wait, and the Cooper and the Hummer then carry
their released flags or are gone (review: both were unchecked before).

Stops found and ported:

- None raised an exception or reached an unbound host, and no command
  stuck where the original continues.
- Silently dropped: 54 Release(Loco_00), the Cooper's driver. Release
  0x33b322 sets LevelObject +4 bit 0x400 (the adapter's
  `disableActor(name, false)`). GS3DStuff::checkForDespawn 0x2dd0c1, for
  an object with `+4 & 0x490`: a live NPC (type class 5, not isDead
  vt+0x54) is kept while its +0x1ac is 3, +0x164 has 0x200 and the player
  is within 15000 cm; a live vehicle (class 3) likewise (+0xf0, +0x158
  0x1000), and also while it is the player's vehicle (+0x170 / +0x138 /
  +0x13c). Otherwise it is despawned when +4 has 0x800, or its squared
  distance from SpawnPoint::s_outterCenterCiv (camera + 1700 cm) reaches
  9e6 (3000 cm), from s_outterCenterCar (camera + 3900 cm) 0x1ee56f2
  (about 5692 cm) for a vehicle, or its class is 12. The escape program's
  `disableActor` ignored every name other than the Cooper and the Hummer.
  CityRender holds the driver only as the Cooper's occupant
  (VehicleChasePlayer's initInVehicle), and 55 Release(aCooper_00)
  follows in the same command run, so the driver now leaves with the
  Cooper explicitly (it must be seated); any other name throws
  `logic_error` naming Release 0x0033b322. The escape program is script
  26's commands 53-57 only (city_assets checks the opcodes; retail script
  26 releases Loco_00, aCooper_00, aHummer_00 there), so no other script's
  Release reaches the throw: the 280 Release commands of the 49
  other scripts go through their own `disableActor` bindings.

Recorded, not changed:

- 5 / 36 LimitToWeapon(0) and 28 / 48 release (80 / 81) are dropped by the
  timeline reader, as in every other scene (HUD, OG-407; see OG-409). (OG-496: recorded and run at their
  scene time; VEHICLE.md "OG-496".)
- The Cooper's chase was `pursueCityVehicle` (straight pursuit at the scene's
  CarSetSpeed). Since OG-441 it is the vehicle AI VehicleChasePlayer 0x33afda
  installs (addAI(8), ai target, flags344; VEHICLE.md "OG-441").
- The released Cooper, and with it the seated driver, is removed when it
  leaves the camera frustum (`cooperRemovalPending`), not by
  checkForDespawn's distance tests, which the Hummer already uses
  (`cityReleasedCarCheck`). At 55 the player is at least 20000 cm away,
  beyond the 15000 cm hold and both thresholds, so the original despawns
  both at the next GS3DStuff::update; the port may keep them drawn until
  the Cooper leaves the frustum.
- The guard, like every CityRender fight opponent, starts attacking only
  once hit (`CityFightOpponent::attacking`); script 26 has no ActorAttack.

## OG-413: script 27 (the Hummer drive and three-Loco fight) in live frames

The cp27:4 Continue smoke step, and the script 27 part of cp25:2 and cp26:3,
run all of script 27 in 16 ms frames with presses (vulkan.cpp, `postLc &&
!postBrawl` branch): the marker, fade and title (0-2), the intro (3-19:
Enable / ProtectCar(aHummer_00), PlayScript 101 / 84, WaitStolen), the drive
(20-23: MissionObjective, WaitCheckpointCar, StopObject(aHummer_00), FadeOut
300), the C2M501 arrival scene (24-74, with 70 Release(aHummer_00)), the
fight (75-83: opcode 46, TagForKill x3, the tagged-kill wait 91, Release x3,
Wait 3000), the closing scene (84-106, MissionOver), the reward and the script
28 marker (107 unlocks script 28). The player enters the Hummer with a real E
key message, drives it with W held, and fights the three Locos with F (punch,
pressed again as each punch clip ends; OG-447: the punch press takes the lock) through `touch->message`.
The earlier step's 250 to 1000 ms frames, `CityPlayback::drive` call, direct
`health = 0` / `health = 1` writes and direct `punchLocoOpponent` calls are
gone. Before the marker the player restocked at the unlocked weapon shop (E at
its entrance, Down / Enter / Enter for each of its two services, health and
vest, that is not full, Escape), as a player facing three Locos unarmed would;
OG-415 removed that restock (see OG-415 below).
The step teleports the player to the marker, beside the
Hummer and next to each Loco, and the Hummer onto CheckpointDrive_C2M501, as
the other checkpoint steps do; it sets no script state.

Stops found and ported:

- None raised an exception or reached an unbound host, and no command stuck
  where the original continues.
- Silently dropped: arrival 46 WaitForStop(LC_00) (Script::executeCommand
  case 5, 0x33b6be). For an NPC the wait passes when +0x164 & 0x4000
  (0x33bbce..0x33bbd6); NPC::walkToLocation 0x2fd7c5 clears that bit (+0x164
  &= 0xffffbfe1, |= 1) and NPC::Update sets it at 0x300848..0x30084e (with an
  EventManager event and Character::startTurn) when the walk ends; the player
  and a Character test the 0xfe movement bits, a vehicle its speed. The
  timeline reader ignored opcode 5, so 47-74 (Wait 400, LC_00's
  cut_gesture_pointFront, the dialogue, cameras, 70 Release(aHummer_00), the
  fade-in) ran while LC_00 still walked 40 ActorWalkTo(LC_00, Marker_C2M5LC01).
  The reader now keeps every WaitForStop (`CityMissionCinematic::stopWaits`)
  and `bindCityStopWaits` delays every timed entry after the wait, and the
  scene's end, to the end of the actor's last walk read before it: script 27's
  arrival waits at 1250 ms for the walk ending at 4325 ms (scene 6675 ->
  9750 ms). It throws `unported: WaitForStop 0x0033b6be ...` for an actor
  without a walk before the wait (the stopped state of an actor never told to
  walk is not established), a driven vehicle, a wait followed by a timed entry
  at its own time, or a scene that also has WaitPathEnded. Only
  `cooperNextArrival` is bound, so no other scene reaches those throws.

Recorded, not changed:

- WaitForStop in other timeline scenes is still dropped by the timeline
  reader (stored in `stopWaits`, not bound; bound by OG-416, below). Scripts on the matrix route that
  contain it: 29 (49), 30 (48), 31 (129, 131, 139, 222), 32 (18), 33 (48),
  37 (25, 28, 29, 72); others: 0, 1, 2, 4, 5, 17, 34-36, 38, 39, 41, 42, 45,
  47-49, 51-66, 75. Each needs its own bind and live-frame check.
- 5 / 26 LimitToWeapon(0) and 69 / 84's release (80 / 81) are dropped by the
  timeline reader, as in every other scene (HUD, OG-407; see OG-409). (OG-496: recorded and run at their
  scene time; VEHICLE.md "OG-496".)
- (Superseded by OG-423: 75, opcode 46 0x33ac02, sets the three Locos attacking
  the player at the fight's start, `factionsAttack`.) The Locos, like every
  CityRender fight opponent, started attacking only once hit
  (`CityFightOpponent::attacking`); script 27 has no ActorAttack, and the port
  ran 75 as a clear of faction 1 / 2 attacks (`clearActorAttacks`).
  One Loco punches back to back once hit, so the step presses F as each of the
  player's punch clips ends; a press every 320 ms lost to the third Loco
  (mission failed with the player at 0 health). The three Locos cost 288
  vitals: a cp27:4 Continue starts the fight with 300 (health, no armor) and
  the cp25:2 / cp26:3 chains with 168, which lost after one Loco. Hence the
  shop restock (500). The NPC punch cadence was `pursueMeleeTarget`'s
  approximation (back to back, contact at half the clip), not NPC::Update's
  melee AI; OG-415 replaced it with the ported melee AI and removed the
  restock. The player cannot fire a bought weapon at CityRender opponents
  (pre-existing). OG-422 arms the Locos with their record Beretta (in a
  chain Loco_00 / Loco_01 keep script 25's NPCWeapon 0); the step's vitals
  and its 0 NPC shots are unchanged (COMBAT.md OG-422), so the restock stays
  removed.
- The shop is the two-service panel (OG-404 deviation), not
  GSWeaponShopMenu.
- 22 StopObject(aHummer_00) and WaitCheckpointCar's own stop (Checkpoint +96
  stops player: `h.stop(player)`, 0x33a8fe) both stop the seated Hummer; the
  step fails only when both are removed (mutation record in the OG-413
  review notes).
- 70 Release(aHummer_00) marks the Hummer for removal
  (`hummerRemovalPending`); script 28 keeps the released Hummer while it is
  the player's last used vehicle (OG-320).

## OG-417: script 28 (the basketball-court guards) in live frames

The cp28:5 Continue smoke step, and the script 28 part of cp25:2, cp26:3
and cp27:4, run all of script 28 in 16 ms frames with presses (vulkan.cpp,
`postLc && !postBasketball` branch): the marker, FadeOut 400 and title (0-2),
the intro (3-20: PlayScript 101 / 93, MissionObjective), the drive (21
WaitCheckpoint(CheckpointDrive_bball), 22 StopObject(Player)), the arrival
scene (23-43: FadeOut 300, Wait 300, Enable LocoGuard_00..02, three cameras,
two lines, CamDefault, MissionObjective), the fight (44-51: Wait 1000,
ShowTutorial, Wait 2000, opcode 46, TagForKill x3, the tagged-kill wait 91),
the closing scene (52-76: FadeOut 1000, HideTutorial, Wait 600, two cameras,
three lines, Release(LocoGuard_00..02), MissionOver, FadeIn 600), the reward
and the script 29 marker (77 unlocks script 29). The player enters a car
with a real E key message, drives it with W (or S, when the parked car's
nose is blocked) held, leaves it with E after the arrival scene and fights
the three guards with F (punch, pressed again as each punch clip
ends; OG-447: the punch press takes the lock) through `touch->message`. The earlier step's 250 to 4000 ms frames,
direct `health = 0` / `health = 1` writes on the guards and direct
`punchLocoOpponent` calls are gone. Before the marker the player restocked
at the unlocked weapon shop, as at script 27 (OG-413), until OG-415 removed
it. The step teleports the player to the marker, the checkpoint, beside the car and
next to each guard, and the car onto CheckpointDrive_bball, as the other
checkpoint steps do; it sets no script state.

Checked per command: title only after the 400 ms fade; the intro played for
at least its timeline; 21 holds 30 frames with the player on foot inside the
radius (message 0x3023) and 60 or 120 frames while the car drives away from
the checkpoint; the checkpoint releases with the car on it and 22 leaves it
stopped and occupied; the arrival scene is the authored one (opening FadeOut
300 at 0 ms, 3 cameras, 2 lines) and plays at least its timeline; the three
guards spawn idle, alive and untagged; the tutorial appears on the tick past
1000 ms (63 frames, one Tutorial menu state, the selected caption) and the
tags on the tick past the following 2000 ms (126 frames); every live guard
stays tagged and unreleased and each kill clears its tag within 2 frames;
the closing starts in the kill's command run with the tutorial still shown,
the fallen guards not yet released and no cash paid; HideTutorial runs after
the 1000 ms FadeOut (63 frames from the last kill); no guard is released
before the closing's Release time and all three are released by its end;
+500 is paid once at MissionOver, `openingMissionsPaid[5]`, reward index 5,
stat 49 = 6, the next marker.

Stops found:

- No exception, no unbound host, no command stuck where the original
  continues, and no silently dropped command. Script 28 (78 commands) and its
  children 101 (4) and 93 (8) have no WaitForStop (opcode 5) and no
  WaitPathEnded (49), so neither `bindCityStopWaits` nor `bindCityPathWaits`
  applies; the timeline reader's motion and animation slots are null for the
  arrival and closing scenes, which hold no 6 / 7 / 25 / 26 / 34 / 35.
- The step's own drive: the parked SpawnPoint car a Continue enters (OG-332)
  did not move with W held (CityPlayback::drive's car-footprint wall test,
  `crossesWallInCar`, refused every forward step and reset the speed to 0),
  as a player in a nose-in parked car would find; the step now reverses (S)
  when W leaves the car where it was. The kept Hummer of a chain through
  script 27 drives forward. Review finding: this is the level data. The car
  is PorscheBlack (metatype 116) at SpawnParkedCar_30, (-20746, -33071),
  rotation (0, 0, -175). SpawnPoint::Load 0x306b10 passes the record's three
  rotation ints to SpawnPoint::SetRotation 0x306475 (degrees to radians, Euler
  quaternion), and SpawnPoint::spawn 0x3067d5 applies it with vt+0x48 before
  SetPosition. That quaternion faces an authored yaw t to (-sin t, -cos t), so
  the car's pose yaw is 175, not -175 (OG-659: the port mirrored it until
  then; the numbers below are at the corrected heading). The nose faces
  a raised island: the ground steps from -56 to -4 cm 210..340 cm ahead, and
  its heightmap cliff (CityTerrain::walls 25648..25659, z -67..33; the
  OG-417 review called it a Plane outline, but no Plane is there) crosses the
  car's axis 216 cm ahead. The footprint (front 259 cm, rear 280 cm, half
  width 115.8 cm) is the shape Vehicle::CreateBody 0x30fac8 gives the Box2D
  chassis: a box of half width MaxX / 100 between MinY + MaxX and MaxY - MaxX
  of the model's bounding box (0x30fb62..0x30fc0a), plus end circles. So the
  front circle starts 41.8 cm into the island, and forward is blocked in the
  original too. Of the 182 parked SpawnPoints, 6 start inside the collision
  at their record heading (OG-659; 7 at the mirrored heading: two of those
  stood in a building's Plane). The 6 include three more points of this lot
  (scheduler indices 182, 183 and 185; this car is 184). The OG-417
  expectation that the original's Box2D pushes this car out (about 42 cm
  back) does not hold: in Box2D the cliff is the car's own local cliff
  strips (RetailHeightController::updateEdges), and ContactFilter::
  ShouldCollide 0x31dc7d refuses the spawn pair (strip interval -57.0..-4.2
  cm against the load-pose box 13.3..142.9 cm), so the original keeps the
  car nose-in, 32.8 cm inside, and the port (a Box2D body since OG-425) does
  the same. See VEHICLE.md "OG-419" (points 182..185).

Recorded, not changed:

- 72-74 Release(LocoGuard_00..02) (0x33b322, LevelObject +4 |= 0x400) are
  the closing scene's deferred disables: the fallen guards become
  `disablePending` and are removed once out of the camera frustum. The
  original's GS3DStuff::checkForDespawn 0x2dd0c1 takes a dead NPC (vt+0x54)
  to the common test: despawn at once when +4 has 0x800, else when its
  squared distance from SpawnPoint::s_outterCenterCiv reaches 9e6 (3000 cm;
  0x2dd10e..0x2dd194, `retailGs3dCheckForDespawn`). This frustum rule is
  every CityRender fight opponent's (scripts 25-27, 29 onward), so it needs
  its own task with an adapter from CityFightOpponent to RetailGs3dWorld.
- The guards cost the same 288 vitals as script 27's Locos (the
  `pursueMeleeTarget` cadence, OG-413 / OG-415). A cp28:5 Continue starts
  with 300 (health, no armor) and the chain through script 27 with 212, which
  cannot survive the fight; hence the shop restock (500), which OG-415
  removed. The step prints the vitals at the start. OG-422 arms the guards
  (record Beretta); the fight's vitals (24 lost) and its 0 NPC shots are
  unchanged, so the restock stays removed. The script 26, 27 and 28 lines
  now also print the playback's armed NPC shot count; the script 26 step
  drives one armed shot of the guard from 1000 cm (COMBAT.md OG-422).
- The player's car exit after the arrival takes about 146 to 157 frames
  (door clip) before the player is on foot. (Superseded by OG-423: the guards
  have their GuardController from 26-28 Enable, see NPC::_detect the player and
  shoot; 47, opcode 46, sets them attacking.) Before OG-423 the guards did not
  attack a player who had not hit them (`CityFightOpponent::attacking`), as at
  scripts 26 / 27, so the fight started after the tags with the player on foot.
- 22 StopObject(Player) and WaitCheckpoint's own Checkpoint +96 stop
  (`h.stop(player)`, 0x33a8fe) both stop the seated car (as at script 27).
- 53 HideTutorial is folded into the closing at the 52 FadeOut's end
  (`basketballTutorialHideMs`, OG-331), a direct flag write there.

## OG-416: WaitForStop in every route timeline scene

Script::executeCommand case 5 (WaitForStop, 0x33b6be) holds the script until
the named object has stopped. OG-413 bound it for script 27's arrival only;
every other timeline scene still dropped it. The retail scripts hold 151
WaitForStop commands (110 on NPCs, 39 on the Player, 2 on vehicles; the full
table is in the OG-416 review notes). Eleven are in scenes the port reads,
and all of them are now bound:

| script | command | actor | walk before it | scene | wait, walk end | scene length |
|---|---|---|---|---|---|---|
| 27 | 46 | LC_00 (NPC) | 40 ActorWalkTo | cooperNextArrival | 1250, 4325 ms (OG-413) | 9750 ms |
| 29 | 49 | Loco_00 (NPC) | 44 ActorRunTo | postBasketballAmbush | 5800, 7530 ms | 10050 -> 11780 ms |
| 30 | 48 | Loco_01 (NPC) | 46 ActorWalkTo | elToroArrival | 5650, 11792 ms | 12150 -> 18292 ms |
| 31 | 129 | YakuzaB_00 (NPC) | 122 ActorRunTo | vanHandshake | 1600, 3064 ms | 5700 -> 11941 ms |
| 31 | 131 | Juan_00 (NPC) | 130 ActorWalkTo | vanHandshake | 3064, 5717 ms | (same scene) |
| 31 | 139 | Juan_00 (NPC) | 138 ActorWalkTo | vanHandshake | 8717, 10841 ms | (same scene) |
| 31 | 222 | Latisha_00 (NPC) | 207 ActorWalkTo | vanFourthArrival | 4500, 9879 ms | 11150 -> 16529 ms |
| 32 | 18 | Latisha_00 (NPC) | 17 ActorWalkTo | script32Intro | 3800, 5441 ms | 13350 -> 14991 ms |
| 33 | 48 | Player | 42 ActorWalkTo | script33Intro | 10200, 12011 ms | 19100 -> 20911 ms |
| 36 | 86 | YakuzaA_00 (NPC) | 80 ActorWalkTo | script36Arrival | 1500, 4477 ms | 11450 -> 16731 ms |
| 36 | 126 | YakuzaA_00 (NPC) | 125 ActorRunTo | script36Arrival | 12377, 14681 ms | (same scene) |

The times are after the earlier waits of the same scene. Script 37's four
(25 Latisha_00, 28 Player, 29 Juan_00, 72 aPickup_00) are after its
checkpoint, the only command of script 37 the port reads (the cp37 step
stops at the marker). Scripts 0-5, 17, 34, 35, 38-66 and 75 are not read by
the port's timeline reader at all.

The player's case (script 33). PlayerTest::walkToLocation 0x301535 sets
+0xf0 |= 0x8000 and calls Character::walkToLocation 0x2f400d, which stores
the walking state 2 in the low byte of Character +0xec (PlayerTest +0xf0, the
word case 5 tests & 0xfe at 0x33bf78..0x33bf7e). PlayerTest::Update 0x304ec9
tests 0x8000 (0x305112). Once the squared distance to the destination is
below +0x7c (0x305192), it clears the bit (0x30565e, mask 0xffff7fff) and
calls vt+0xc. That slot is PlayerTest::Stop 0x301a3d (vtable 0x4aaf30 + 8 +
0xc), whose Character::Stop 0x2f1d3d stores the idle state 1. So the
player's wait also ends when the walk ends, as an NPC's does, and the same
bind applies.

Changes (city_assets):

- `StopWait` records its script and command index (`CityScriptMap::commandAt`)
  and `after`: the timed entries read after the wait at the wait's own time,
  by kind (cameras, fades, dialogue, audio, placements, drives, deferred
  disables, blocking tutorials, follow camera, MissionOver; animations by
  actor). The reader counts them for every wait at that time.
- `bindCityStopWaits` used to throw for an entry at the wait's own time. It
  now moves such entries with the wait. It first checks that every entry of
  that kind at that time is one read after the wait, and throws if not (an
  entry read before the wait at the same time would keep its order only by
  chance). Motions read after the wait always move. Earlier, a motion at the
  wait's own time (script 31 130 ActorWalkTo(Juan_00)) did not move.
  `extras` moves route times taken from the scene's commands: script 31's 142
  ActorEnterCar(Player, aVan_00) (`vanHandshakeEntryMs`).
- The seven scenes above are bound after their cameras are resolved, next to
  OG-413's bind.

Strict stops that remain are all inside `bindCityStopWaits`, and no scene the
port reads reaches them (the retail load passes):

- no walk motion before the wait (the stopped state of an actor never told to
  walk is not established);
- a driven vehicle (vehicle speed == 0, 0x33b6fe..0x33b704, is not modelled
  for cinematic drives);
- a wait in a scene with WaitPathEnded;
- an entry of a moved kind at the wait's time read before the wait;
- a route time at the wait's own time.

The only vehicle waits are script 1 49 (aCadillac_00, after 44 CarDriveTo)
and script 37 72 (aPickup_00, after 70 Enable and 71 opcode 53, with no
drive). The only wait with no earlier move is script 66 1 (Player). None of
them is read.

Checks: `city_cinematic_entrance_test` checks every route scene's waits.

- Each is a retail WaitForStop, and its actor's walk outlasts it.
- No entry starts while the walk runs.
- The command after the wait, past its Waits, starts at the walk's end plus
  those Waits.
- The set of bound commands is exactly the eleven above.
- No other opcode 5 is in the route's scripts, except script 37 past its
  checkpoint.
- Script 31's van entry follows the handshake's last walk.

Removing any one bind call fails the test, and so do the `after` shift, the
motion shift at the wait's own time, the van-entry extra, half shifts and a
dropped carried delay (mutation record in the OG-416 review notes).

Recorded, not changed:

- The walk's length is bindMotions' model: distance times clip length over
  stride, to the destination. The original stops at the arrival radius
  (+0x78, 100 cm squared for NPC walks; +0x7c for the player), so each wait
  can end up to about one stride earlier than the port's. (OG-420 fixed
  this: the walks now end inside the radius; the lengths above are the
  OG-416 ones, the OG-420 section has the new ones.)
- Script 30's 46 ActorWalkTo(Loco_01) is 6142 ms in that model, the longest
  of these walks (5410 ms since OG-420).
- The checkpoint steps of scripts 29-36 still run their scenes on coarse
  frames; they play the longer scenes unchanged. Live-frame checks of each
  scene are per-mission work.

## OG-415: the fights under the ported melee AI

The CityRender fight opponents now run the original NPC melee AI (COMBAT.md OG-415) instead of
`pursueMeleeTarget`: an NPC punches only from combat idle once its 500 to 1500 ms attack delay
has passed, after turning to face the player, and the hit lands in the frame of the punch. The
fights cost far fewer vitals than the old back-to-back cadence (288 for three opponents), so
the cp27:4 and cp28:5 steps no longer restock at the weapon shop. Each step prints the vitals
at its start. Measured with and without the restock (`build/reviews/OG-415/scripts/mutate.py`
`noshop`, then with the restock removed):

| Chain | Script 27 vitals at the start | Script 27 fight lost | Script 28 vitals at the start | Script 28 fight lost |
| --- | ---: | ---: | ---: | ---: |
| cp25:2 | 276 | 36 | 240 | 24 |
| cp26:3 | 288 | 36 | 252 | 24 |
| cp27:4 | 300 | 36 | 264 | 24 |
| cp28:5 | - | - | 300 | 24 |

With the restock (before OG-415 removed it) every fight started from 500 and lost the same 36
and 24. The opponents stay unarmed: the original Locos and guards carry a Beretta (record
weapon 1) that NPC::attackTarget equips, which the port does not model (COMBAT.md OG-415).

## OG-420: scripted walks end inside the 100 cm arrival radius

Before OG-420 every timeline walk (`bindMotions`) ended exactly on its
marker. The original ends it inside a 100 cm arrival radius. The ARM
(llvm-objdump `--mcpu=arm1136jf-s`; listings in the OG-420 review notes):

- Character::setDestination 0x2f2105 stores the destination at +0x5c..+0x64
  and `limit * limit` (an int, `muls`) at +0x78. NPC::walkToLocation 0x2fd7c5
  (0x2fd7e8), NPC::runToLocation 0x2fd789 (0x2fd7ac),
  PlayerTest::walkToLocation 0x301535 (0x301558) and
  PlayerTest::runToLocation 0x3014ed (0x301510) all pass 100. Path waypoints
  go through NPC::goToNextPoint 0x2fe085 and NPC::goToLocation 0x2fd479, which
  call the same two NPC functions. So the radius is 100 cm for walks and runs,
  NPCs and the player.
- NPC::Update 0x300558 and PlayerTest::Update 0x305192 test
  `dx * dx + dy * dy < (float)[+0x78]` (`__aeabi_i2f`, then
  `__aeabi_fcmplt`: strict). The destination is +0x5c / +0x60 for the NPC
  (PlayerTest +0x60 / +0x64). There is no z term: the NPC never loads z, and
  the player's z term is `fsub(destZ, destZ)` = 0 (0x305154). The position is
  GetPosition (vt+0x30) of this update, that is after the previous physics
  step.
- On arrival nothing writes the position. The NPC clears the walk flags & 3
  and calls Stop (vt+0x70) unless it follows a path (0x400000). Then, with
  0x800 and 0x2000 clear, 0x300848 sets 0x4000, raises EvNPC 1 and calls
  startTurn(8). The hand-off happens in that same update (OG-420 review):
  EventManager::raise 0x35494c calls each listener at once,
  NPCController::onEvent 0x34228c looks the (state, code 1) transition up and
  calls switchState (vt+0xc) at once, and switchState's state 1 (for example
  CivPassiveController 0x340bda) calls NPC::goToNextPoint, which sets the next
  waypoint's destination. NPC::Stop 0x2fd821 = Character::Stop 0x2f1d3d (idle state 1,
  animation 212) plus `&= ~3`. The player clears 0x8000 (0x30565e), calls
  PlayerTest::Stop 0x301a3d (Character::Stop, then zero velocity on the
  collision body) and startTurn(8). So the actor stops where it is.
- A plain Character (s_type 1) has no arrival test: Character::walkToLocation
  0x2f400d and Character::Update 0x2f405d never call setDestination. No
  route walk is on one.
- Facing: each update calls Character::turnToward(adjusted destination)
  0x2f3e98, which sets the rotation at once, so a walk heads straight for its
  current destination. The adjusted destination (+0x68) is the destination
  when Character::CheckDestination 0x2f2135 finds it reachable
  (LevelObject::canGoToPoint); the port does not model the detour target it
  picks otherwise.

The change (city_assets, vulkan.cpp):

- `arriveCityCinematicWalk` builds every scripted walk. From the start, the
  actor heads for each destination in turn, leaves it 100 cm short (a path's
  waypoint) or stops there (the last). The duration is the first whole
  millisecond past the legs' length at the clip speed (strict test), and
  the last leg runs to `speed * duration`, so the speed stays the clip's.
  The stop lies in (100 - speed, 100) cm of the marker. A walk that starts
  inside the radius has duration 0.
- `CityCinematicWalk` keeps the authored `destinations` and the clip's
  `speedCmPerMs`; `to` and `waypoints` are the walked points.
- `bindMotions` (all route scenes), the payphone's script 17 79
  ActorWalkTo(Juan_00) (held by 80 WaitForStop) and script 36's live
  debrief retarget (vulkan.cpp) use it.
- Everything that reads a walk's end follows: the WaitForStop binds
  (OG-413/416), the WaitPathEnded binds (OG-409), the next walk's start
  (`prior->travel` in bindMotions), and every scene-end placement
  (`cityCinematicTravelPosition(..., durationMs)`).
- OG-443: a path walk sampled at or after its end is exactly `to` (the last
  walked waypoint), the point where the actor stopped. Before OG-443 the
  sampler summed the legs again in float and stopped a rounding error short
  of it. For Script 25's Loco_00 path the z value was 0.116132 instead of
  0.116131, and the `city_collision_test <assets>` endpoint check failed.

Frame quantisation: the original ends the walk on the first update whose
position is inside the radius, so the stop is up to one frame of travel
(about 2.2 cm walking, 6.9 cm running at 16 ms) inside it. The port's
timeline ends the walk on the first millisecond inside it. Its consumers
sample the timeline at their own frames, so a wait still passes on the first
frame at or after that millisecond. The timeline itself is not quantised.

Scene lengths (OG-416 -> OG-420):

| scene | waits | OG-416 | OG-420 | delta |
|---|---|---|---|---|
| 27 cooperNextArrival | 46 walk | 9750 | 9018 | -732 |
| 29 postBasketballAmbush | 49 run | 11780 | 11547 | -233 |
| 30 elToroArrival | 48 walk | 18292 | 17560 | -732 |
| 31 vanHandshake | 129 run, 131 walk, 139 walk | 11941 | 10926 | -1015 |
| 31 vanFourthArrival | 222 walk | 16529 | 15797 | -732 |
| 32 script32Intro | 18 walk | 14991 | 14259 | -732 |
| 33 script33Intro | 48 Player walk | 20911 | 20179 | -732 |
| 36 script36Arrival | 86 walk, 126 run | 16731 | 15766 | -965 |
| 25 postLcTail | 107/108 WaitPathEnded | 42842 | 41679 | -1163 |
| 17 payphone cinematic | 80 WaitForStop | 17511 | 16779 | -732 |

100 cm takes 732 ms walking and 233 ms running. Script 31's handshake is
1015 ms shorter, not the review's 1697 ms. 138 ActorWalkTo(Juan_00) starts
where 130's walk stopped, 100 cm short of its marker, so it is 383 cm, not
290 cm, and loses only 50 ms. The script 25 tail's paths now cut each
waypoint at the radius (Loco_00 1163 ms, Loco_01 1220 ms shorter; the tail
waits for the later one). Script 25's first Loco_01 path starts 80 cm from
its first waypoint, so that leg is skipped. Script 19's two Loco walks
(script19Arrival) start 100.2 and 100.3 cm from their markers and now last
2 and 3 ms.

Checks: `city_cinematic_entrance_test`.

- It pins the ten lengths above.
- It checks every route walk and the payphone's against the rule,
  independently: a straight walk lasts floor((d - 100) / v) + 1 ms and
  stops on its line, v * duration along it; a path leaves each waypoint
  100 cm short; the speed is the opening's walk or run clip speed.
- It pins four walks (27/40, 29/44, 33/42, 17/79).
- It checks synthetic walks: the strict millisecond, a steep walk (no z),
  a start inside the radius, and a corner.

The mutations fail it (OG-420 review notes): radius 0 (exact destination),
radius 50, radius 150, a 3D distance, a non-strict test, and a stop on the
marker with the shortened duration.

Checkpoints: the whole matrix passes. cp25:2's tail is 41679 ms (2626
frames, was 2699). cp27:4's arrival takes 603 frames, down from 663. 46 of
the 60 frames are the shorter scene. The other 14 come from the step's
Continue presses, which fall every 20 frames (320 ms), so the shorter scene
lands its blocking lines at a different phase of that cadence. In the
cp26:3 run, which plays scripts 26 to 28, script 28's title takes 243
frames, not 244, for the same reason. cp28:5 is unchanged. No expectation was
edited. cp31's random-state pin (Randomizer 0x2a54c4e5, lrand48
0x831bc4101596) is unchanged: no draw depends on these scene lengths.

## OG-424: script 36's pickup explosion (Vehicle::explode on the mission car)

The cp36 Continue smoke step (the `postScript33 && !postScript36` branch in vulkan.cpp, checkpoint
argument `36`) used to stop when the dead pickup's Vehicle::Update timer exploded it:
`unbound host: Vehicle::explode 0x003130a1 (aPickup_00): no native owner of Vehicle +344 (...),
Explosion::applyExplosionDamage 0x0032f769, EventManager::raise 0x0035494d (EvVehicleDestroyed),
Vehicle::stopSiren (...), Vehicle::cleanupTargetDetection 0x00310881 (+344)`. On the default Play
path a player who destroyed the pickup got the same stop. The driver (retailExplodeStageVehicle,
OG-356) and the stage, effects, stopDriving, +421, hideHighlight and recordDestroyedVehicle owners
were already in place (OG-294 / OG-323 / OG-334); the five callees below were not.
OG-295's `placeOpeningVehicle` is not involved: the pickup is bound by `bindMissionVehicle` at the
debrief's end and is the CityPlayback car when it dies.

Now owned (vulkan.cpp `CityMissionCarExplosion`, retail_mission_car_explosion.h):

- Vehicle +344 (`CityMissionCarExplosion::flags344`, Vehicle(int) 0x30a955's 0x800000). Explode reads
  bit 16 (0x3130ce; set: LevelObject::showHighlight(-1) and ScriptManager::displayOnMinimap(false)
  through the car's marks), bit 27 (Vehicle::stopSiren 0x308171) and bit 14
  (Vehicle::cleanupTargetDetection 0x310881). Their only writers are Vehicle::rent (rent(true) only
  from Menus::ServiceCarRental), Vehicle::playSiren (only from _processAIFlags) and
  Vehicle::_processAIFlags (only from Vehicle::Update), none of which runs on the CityPlayback car,
  so the bits are clear. Bits 27 / 14 set would be unowned (the siren channel's SoundManager::stop,
  EvNPCVehicle 19): the explode would name them.
- Explosion::applyExplosionDamage 0x32f769 (radius 700, damage 800, the car as source) through
  retail_weapon_effects.cpp's one body, over the CityRender LevelObjects (`cityExplosionVictims`):
  the player, the enabled fight opponents, the payphone attacker, Cooper's car, the race rival and
  the SpawnPoint objects. b2World::Query runs on a scratch PhysicAttributes::s_world holding each
  Character's 0.5 m circle, so Box2D 2.0.1's quantised broad phase decides who is in the box.
  PlayerTest::applyDamage 0x30142d (bool argument 1: no armor) and NPC::applyDamage 0x2fed91 (+4
  bit 2) with notifyAttacked's EvNPC 9 to WantedLevelManager::onEvent and the StayBetween conditions.
  Stops, before anything is applied (the preflight runs in `owns`): a Vehicle within 10 m of the box
  or a seated player in reach (no CityRender Box2D bodies for either; OG-426: the seated player is no
  longer a stop, see below), an ambient pedestrian in the
  box (no CityRender health word), a live NPC with +4 bit 2 (its NPCController, which the melee AI
  does not keep) and an NPC in a vehicle (the dead-in-vehicle branch).
  OG-427: a Vehicle of the CityRender world (Cooper's car, the race rival, a SpawnPoint traffic or parked car) and a
  SpawnPoint pedestrian with its CityCharacterBody are no longer stops: the real CityRender world's query returns their
  shapes and they take Vehicle::applyDamage 0x30a2e1 (once per shape) and NPC::applyDamage 0x2fed91 (VEHICLE.md
  "OG-427"). A car pose without a Vehicle and a pedestrian without a body keep the stops above.
  OG-689: an NPC or pedestrian in a vehicle is no stop any more (VEHICLE.md "OG-689").
- EventManager::raise of EvVehicleDestroyed: its one receiver is AIManager (AIManager() attaches 17
  / 18 / 20 / 21; no other attach call site names 20), whose onEvent removes the car's
  VehicleController. CityRender runs AIManager::addAI for no CityPlayback car, so none is removed.

Also on this path:

- loadCityCamera's `CityCameraWorld{}` reset dropped the application's lrand48 stream that
  presentImages bound to `CityCameraWorld::random`, so the explosion's camera shake
  (drawExplosion's s_cameraShakeTimer = 1000) stopped at CameraManager::update 0x33283c. The reset
  keeps the binding.
- CityPlayback's health words hold a dead object as 0 (its writers clamp, `updateLocoFight`'s
  defeat test is `health == 0`). The original's unclamped `+0xdc -= amount` on a dead Loco
  (Loco_02, 552 cm away, takes 168) left it at -168, which `updateLocoFight` read as alive: the
  dead Loco then shot Juan 80 during the reinforcement scene. The victims are written as
  `max(health - amount, 0)` (`RetailCityExplosionVictim::zeroIsDead`): the same value while alive,
  dead stays dead.

The cp36 step now places the player 650 cm from the pickup before the 5000 ms timer frame and checks
PlayerTest::applyDamage's unarmored loss, and runs to "Verified Script 36's pickup handoff, both
fights, and closing payout." cp36 is in the checkpoint matrix (`build/reviews/OG-424/scripts`).

Other scripts that reach Vehicle::explode (allscripts.gmap, all 106 scripts dumped): only script 36
(WaitKilled on aPickup_00) on the current default path; scripts 54 (WaitKilled aAmbulance_01), 59
(SetUsUpTheBomb / DestroyCar aVan_00) and 62 (SetUsUpTheBomb aPorsche_00) are past it. Any
CityPlayback car wrecked to health 0 also reaches it through the same timer and owner. Opcodes 106 /
74 still stop on the effects, stopDriving and +421 (no CityVehiclePose::exploded owner, OG-323).

Open items: the scripted VehicleController that Enable (opcode 21, kind 6 -> AIManager::addAI) gives
the pickup in the original has no CityRender owner; NPCs CityRender does not keep after their
scene (a Released YakuzaA_00 before its despawn) are no victims; the pedestrian, traffic, seated
player and live-NPC victims stop.

OG-424 review. In play the pickup can only lose health to wall impacts while the player drives it
(Vehicle::collision is CityRender's one vehicle-damage source; OG-425: the car's own RetailVehicle, before it
CityVehiclePose::applyWallImpact), so the explosion 5000 ms
later finds the player either still seated or on foot beside it:

* On foot within 437 cm the 800-point explosion kills the 300-health player (the armor is skipped).
  The original's ScriptManager::update death test does not depend on the script (flags240 0x4000 ->
  s_failure 5), so `script36PickupScript` joins the scripts whose `playerHealth == 0` fails the
  mission. Without it the dead player went on into the reinforcement scene (probe: player 100 cm
  away, health 0, no failure, next frame of the scene). With it the failure screen, the Revive and
  the checkpoint come back as for a death in the fights.
* Still seated, the explosion stops at the seated-player preflight (probe: `unbound host:
  Explosion::applyExplosionDamage 0x0032f769 (Player: the seated player, ...)`). The original zeroes
  the driver's +0xe0 in the effects (0x3131ec..0x313346, PlayerTest::GetPlayer()->vt+0x1c == this) and then
  PlayerTest::applyDamage's seated branch passes the amount to the car's applyDamage and to
  AchievementManager::recordDamage (stat 18, a persistent maximum). Whether the driver's circle is in
  the query depends on where PlayerTest keeps its body while it drives (Character::removeCollisions
  only clears the filter), which is not ported; the effects' player death is not applied on this path
  either. This stays a strict stop and is the likeliest one in play.
* Ambient SpawnPoint pedestrians and traffic also stop the explosion inside the box (pedestrians) or
  within 10 m of it (vehicles). Standing beside the pickup's staged spot for 180 s the nearest
  pedestrian stayed 21.8 m (box distance) away and the nearest vehicle 20.5 m, so none was reached
  there; a pickup wrecked on a busy street can still reach them.

## OG-426: the seated driver's pickup explosion (Vehicle::explode with the player in the car)

On CityRender the pickup only loses health to wall impacts while the player drives it, so when Vehicle::Update's
5000 ms timer explodes it the player is usually still seated. The explode then stopped with `unbound host:
Explosion::applyExplosionDamage 0x0032f769 (Player: the seated player, ...)`, on the default Play path. Any
CityPlayback car wrecked with the player inside took the same timer, owner and stop (CityMissionCarExplosion
serves whichever car is the CityPlayback car).

The original (llvm-objdump `--mcpu=arm1136jf-s`; PlayerTest vtable 0x4aaf30 read from the ELF):

- Vehicle::explode's effects: 0x3131e2..0x3131e8 health (+0x398) = 0, then 0x3131ec..0x3131fa
  `PlayerTest::GetPlayer()->vt+0x1c` (PlayerTest::getVehicle 0x301231: +0xc0, NULL in a cinematic while +376
  is clear) `== this` -> 0x31333e..0x313346 PlayerTest +0xe0 = 0. Then playEx(110), drawExplosion and
  applyExplosionDamage (0x31325a), and only then Vehicle::stopDriving (0x313260, setDriver(0) and +4 |= 4; it
  does not move the player).
- PlayerTest::applyDamage 0x30142d's seated branch: +0xf0 bit 0x400 (0x30146e) with +0xc0 (0x3014ac) ->
  +0xc0's vt+0x84 (0x3014b0..0x3014bc, Vehicle::applyDamage 0x30a2e1: +4 bit 2 or driver == player ->
  health -= amount, unclamped) and AchievementManager::recordDamage 0x345881 (0x3014c6: setMaxStat(18, amount)
  between two Stat::getValue reads). No +0xe0 store.
- The body: Character::removeCollisions 0x2f2b69 only zeroes the shape filters and Refilters (Box2D 2.0.1's
  RefilterProxy recreates the proxy; b2World::Query ignores filters), so the circle stays queryable. Its
  position is written only by the door placement (+372 1), positionInVehicle (entry anims 2 / 4 and the
  exits) and the exits' SetXForm; PlayerTest::Update 0x304ec9 skips updateAnim while hideMesh's +0xf0 0x800 is
  set. The body stays where the player got in.
- After the explosion: PlayerTest::Update sees +0xe0 <= 0 and calls die(false) for a seated player (flags240
  0x4000, no death animation; Character::die), ScriptManager::update's death test (0x4000 without 0x2000) sets
  s_failure 5 whatever the script, GSFailure, and PlayerTest::Respawn clears flags240, leaves the car
  (setVehicle(0), exitCar) and teleports to the nearest respawn point.

Now ported (vulkan.cpp CityMissionCarExplosion, retail_mission_car_explosion.h):

- The effects' driver death: `CityMissionCarExplosion::call(effects)` stores the car's health = 0 and, when
  `cityPlayerVehicleIsPlaybackCar` (RetailPlayer::getVehicle of city.scriptPlayerCar, the native PlayerTest's
  +0xc0, or the car's occupancy without the player car clips), CityPlayback::playerHealth = 0. +0xc0 still names
  the car while the player climbs out, so the exit animation does not save the driver either.
- The seated branch: `cityExplosionVictims` marks the player seated with PlayerTest::applyDamage's test
  (`cityPlayerSeatedInPlaybackCar`: flags240 0x400 with +0xc0) and puts its circle where the body stays,
  CityPlayback::player (the walking pose CityPlayback::drive leaves where the enter press found the player).
  `retailCityApplyExplosionDamage` passes a seated player's amount to `RetailCityExplosionReceivers::
  vehicleApplyDamage` (CityVehiclePose::applyDamage of the CityPlayback car, which the player still drives
  there) and `recordDamage` (CityRender::achievements, RetailAchievementState::recordDamage = setMaxStat(18);
  captured into the save with the other stats). The seated preflight stop is gone; the explode's owns() names
  applyExplosionDamage only if a seated player is in reach without an AchievementManager.
- The death: a player killed while the CityPlayback car has exploded fails the mission as a death
  (`missionFailure = -1`, `playerDeathFailure`) in every script, not only script 36 (ScriptManager::update's
  death test is script independent; outside the fight scripts the exploded car is the damage source). The
  failure press then runs the existing rewind (health restored, the car dropped, the native PlayerTest on foot).
- The rewind's checkpoint after scripts 32 and 33 (`activatePostLcCheckpoint`): script 36's entrance wait
  (CheckpointMission_C3M2) after script 33, script 33's after script 32, as a Continue from their saves picks
  them. Before, a death in script 36 brought back script 19's checkpoint, and the C3M2 marker never returned.
  OG-426 review: while script 32's start checkpoint waits (CityRender::script32Unlocked, from script 20's closing
  until the wait triggers) the rewind selects script 32's wait (as a Continue from the post-script-20 save does and
  as the travel hooks' currentCheckpoint already did). Before, a seated explosion death in that free roam (the
  script 20 car is still the CityPlayback car) brought back script 20's El Toro wait while the marker showed at
  script 32's checkpoint, which then never triggered (review probe in cp20: 'script 32 marker triggers 0'; with
  the fix 1). Deviation (port-side): CityRender runs no ScriptManager for these scripts, so the start that
  ScriptManager::rewindRunningScripts 0x33ec05 would rewind the running mission script to is chosen from the paid
  flags and script32Unlocked. OG-430 replaced this ladder with the route scripts' own states (see "OG-430").

The cp36 step now runs script 36 to WaitKilled(aPickup_00) twice.
1. The player gets into the pickup (E) and drives it (W) into the wall 22 m ahead. OG-425: that hit is at
   61.6 km/h and takes 10.
2. The player gets out and back in beside it (E, E).
3. The player rams the wall (W, S to back off, W) until it is wrecked. Since OG-425 the rams go through the
   pickup's own Vehicle::collision. OG-428: the run-ups after backing off hit at 20-25 km/h and lose 3-4
   each, so the pickup's 500 health would take some 125-170 of them. A full-speed ram (135 km/h) loses 24,
   which is 21 rams. The pickup is staged at 12 before the rams, which take the rest (4 impacts, 12 -> -2).
4. 5000 ms later it explodes with the player seated. The driver's health is 0 and the mission fails as a
   death. The body 318 cm from the car is in the query, so stat 18 goes 10 -> 437
   (800 * (700 - 318) / 700).
5. The press rewinds to the C3M2 marker with health 300, no car, the PlayerTest on foot and stat 18 kept.
6. The second run is the OG-424 step (the player on foot 650 cm away) to the closing payout.

A scratch probe in cp28 (script 28's car wrecked seated) gave the same death, failure and rewind before
OG-425.

Open items: CityRender keeps no PlayerTest body, so the seated body is the enter press position, not the door
dummy plus the entry clip's root motion (within the enter press's 350 cm); OG-427: the race rival, Cooper's car,
the traffic and the SpawnPoint pedestrians with bodies are victims in the CityRender world (VEHICLE.md "OG-427"; a car
pose without a Vehicle and a pedestrian without a body still stop strictly); Character::die's
AchievementManager::recordDeath is not run on the CityRender death path (any death, not only this one); the
rewind after a failure inside script 32's own cinematic (after its wait triggered) would still select script 19's
checkpoint, and after script 36's completion (openingMissionsPaid[12]) the ladder would bring back the C3M2
wait; no current failure source reaches either (script 36's closing drops the CityPlayback car, and script 32's
cinematic has no damage).

## OG-425: the player car's original Vehicle in the checkpoint steps

The CityRender player car is the ported Vehicle (VEHICLE.md "OG-425"). The checkpoint steps still drive it
with the real keys. Two steps needed changes:
- cp31. The step wrote `vehicle->speed = 300` before StopObject(aVan_00). The Vehicle has no speed setter, so
  the playback now throws on such a write.
  - W is held through the wait's last second, as two 500 ms frames: Vehicle::Update stores the speed at a
    frame's start, and a car at rest gets no ground force at its first step. The step's 7 s are unchanged.
  - The step then requires the van to move, StopObject to zero it, and the briefing to queue.
  - The random-state pin moved from Randomizer 0x2a54c4e5, lrand48 0x831bc4101596 to 0x4a8de8d,
    0x923dae607142. The van draws lrand48 itself for its sound picks (two draws on this path), and it moves
    differently from the scaffold, so the spawns around it draw differently. Two runs gave the same states.
- cp36. The rams' "stopped against the wall" test was an unchanged position. The Vehicle's bodies settle
  without an exact rest, so the test is now |speed| < 30 cm/s for 10 frames.
  - Each key is held at least 30 frames. Toggling W/S every frame never released Vehicle::Update's 200 ms
    stop latch, so S never reversed.
  - Each ram prints its speed and health loss ("OG-428 ram").

Every other step passes unchanged: cp18, 19, 20, 25:2 (the Hummer drive), 26:3, 27:4, 28:5, 29:6, 30:7, 32,
33 and 37, the opening smoke and the retail session.

## OG-423: opcode 46 and the guards' GuardController in the route fights

Opcode 46 (0x33ac02) sets every faction 1 / 2 NPC attacking (NPC::attackTarget(NULL), the target from
getAttackableTarget), and the LocoGuards (+428 5) get their GuardController at Enable (COMBAT.md and
AI.md OG-423). In the route:

- Script 26 (no opcode 46): LocoGuard_00 starts in GuardController state 3 (+356 0x80, target the
  player). The step now checks the armed shot during the approach: the player stands 1000 cm in front of
  the guard, NPC::_detect raises EvNPC 18, state 8, and the guard fires its Beretta (clip - 1, muzzle flash)
  before any hit. Then the punch and lock as before. The OG-422 order (punch first, back off, wait for a
  shot) cannot happen: with Fists equipped up close, the guard's 0x80 blocks the gun switch on distance.
- Script 27 (75, opcode 46): Loco_00..02 attack the player from the fight's start (0x40,
  attackIssued). Juan_00 and LC_00 are reached by opcode 46 too (OG-438: now as fight bodies, below).
- Script 28 (47, opcode 46): LocoGuard_00..02 arrive under their GuardController (state 3 or 8 with
  0x80) and, from 47, attack.
- Script 36 (142, 215, opcode 46): the Locos and YakuzaA_00 aim at the player (Juan_00's +4 0x240 is not
  attackable); Juan and Latisha (faction 1) aim at a Loco.

Shop restock: not restored. Every chain survives from its Continue without OG-413's weapon-shop restock
(measured on eed0e28, `build/reviews/OG-423/scripts/vitals.py`; vitals are health + armour, the
restock variant from `scripts/restock_variant.py` buys health and armour at both OG-415 anchors):

| Chain | Script 26 armed shot | Script 27 start / lost | Script 28 start / lost | NPC shots (cumulative) |
| --- | --- | --- | --- | --- |
| cp25:2, no restock | missed after 15 frames | 288 / 84 | 204 / 80 | 1 / 1 / 5 |
| cp25:2, restock | missed after 15 frames | 500 / 96 | 500 / 80 | 1 / 1 / 5 |
| cp26:3, no restock | missed after 162 frames | 300 / 48 | 252 / 160 | 1 / 3 / 7 |
| cp26:3, restock | missed after 162 frames | 500 / 48 | 500 / 200 | 1 / 3 / 8 |
| cp27:4, no restock | - | 300 / 116 | 184 / 80 | 3 / 6 |
| cp27:4, restock | - | 500 / 116 | 500 / 120 | 3 / 7 |
| cp28:5, no restock | - | - | 300 / 160 | 4 |
| cp28:5, restock | - | - | 500 / 120 | 3 |

The lowest margin is cp26:3 (252 at script 28's start, 160 lost, 92 left); cp27:4 keeps 104. These runs
are deterministic (pinned lrand48) but owe part of their margin to missed shots. OG-423 review worst case
(a review-only build in which every NPC shot at the player hits, same chains, no restock): cp25:2 ends
script 28 with 4 vitals, cp27:4 with 24, cp28:5 with 140, and cp26:3 dies in script 28 (132 vitals at its
start: the script 26 guard's shot and both script 27 shots hit). So without the restock the chains do not
survive the worst case; with OG-413's restock (500 at each anchor) they should, by the same arithmetic
(not run; OG-437 below restores the restock and measures it). Script 36 keeps 300 vitals
through the first fight and 243 through the second. Those script 36 numbers say little: the step ends
both fights by writing the opponents' health to 0 (`first.health = 0` and the rest in vulkan.cpp), as it
has since OG-415. That write is a harness shortcut of the test step, not game logic: no game code path
sets a fight opponent's health this way, and the script 36 fights themselves are not played to the end
by input.

## OG-435: the other cars as Vehicles in the checkpoint steps

Since OG-435 the race rival, the Cooper's car and the SpawnPoint traffic and parked cars are Vehicles of the
player car's world (VEHICLE.md "OG-435"). The player's car can no longer drive through them. OG-434: a car the death
water finished is never exploded by the pose's 5000 ms timer.

Every checkpoint step passes unchanged on the same real inputs: cp18, 19, 20, 25:2 (the Hummer drive), 26:3 (the
Cooper chase), 27:4, 28:5, 29:6, 30:7, 31 (the van), 32, 33 (the race), 36 (the rams) and 37, the opening smoke and
the retail session. No step input changed.
- The cp31 pin is unchanged: Randomizer 0x4a8de8d, lrand48 0x923dae607142. No car-car contact happens on that
  path, so no extra Vehicle::collision sound draws reach lrand48.
- cp36's rams hit the same wall at the same speeds (61.6 km/h, then 25.0, 24.7, 20.3, 20.3 km/h).
- A probe build (`build/reviews/OG-435/scripts/probe.md`, `logs/probe`) counted the Vehicles of the world. The
  drive steps hold 3 to 5 at once: the player's car, the rival in cp33, and the SpawnPoint cars around the player.
  No step reached a car-car Vehicle::collision. The steps' routes do not cross the spawned cars. The ram cases are
  covered by `city_vehicle_steering_test` (VEHICLE.md "Evidence (OG-435)").

## OG-437: the weapon-shop restock before scripts 27 and 28

The script 27 and 28 steps again restock at the unlocked weapon shop before their marker, as OG-413 did
(OG-415 had removed it): the player is placed at the shop entrance, presses E, buys each service that is
not full (Down, Enter, Enter) with the cash the chain earned, and leaves with Escape. The shop code sells,
charges and heals; the step only checks the price came off the cash and the service is full. A restock is
what a player facing three armed opponents does, so it is kept rather than splitting the chains: the
chains still play scripts 25 / 26 / 27 / 28 from one Continue, carrying the cash and the script state.
Each step prints the vitals before the shop and at the start.

Vitals (health + armour) on aa75501 + OG-439 (the same on 0309fbd + OG-439), `build/reviews/OG-439/scripts/vitals.py`. The all-hits
build is review-only (`scripts/allhits_variant.py`: in Character::shoot every shot whose target is the
player takes hit = target, blocked = false; reverted, never in the patch):

| Chain | Build | Script 26 shot | Script 27 shop / start / lost | Script 28 shop / start / lost | Least left |
| --- | --- | --- | --- | --- | --- |
| cp25:2 | normal | missed | 288 / 500 / 96 | 404 / 500 / 80 | 404 |
| cp25:2 | all hits | hit, -40 | 248 / 500 / 96 | 404 / 500 / 160 | 340 |
| cp26:3 | normal | missed | 300 / 500 / 48 | 452 / 500 / 200 | 300 |
| cp26:3 | all hits | hit, -40 | 260 / 500 / 128 | 372 / 500 / 200 | 300 |
| cp27:4 | normal | - | 300 / 500 / 116 | 384 / 500 / 120 | 380 |
| cp27:4 | all hits | - | 300 / 500 / 156 | 344 / 500 / 160 | 340 |
| cp28:5 | normal | - | - | 300 / 500 / 120 | 380 |
| cp28:5 | all hits | - | - | 300 / 500 / 120 | 380 |

Without the restock the same all-hits build (OG-423 review) left cp25:2 4 vitals and killed the player in
cp26:3's script 28. With it every chain keeps at least 300 of 500 even when every guard shot hits, so a
change in the lrand48 consumption can no longer turn these steps red through the shots. The normal runs
equal the OG-423 restock-variant measurements.

## OG-452: the opening protection failure and retry in live frames

`gangstar-wch.exe <assets> --save-dir <fresh> --opening-retry-smoke-test` (matrix case `retry`) is a separate
smoke, so the opening smoke (`--opening-smoke-test`, digest 0x51cf5fe1673f877f) is unchanged. It starts the
same New Game (Skip, the mission title, the first dialogue line), then plays the opening in live 16 ms frames
over presentImages' Play-path branches. Input is the window's own messages: screen touches (WM_LBUTTONDOWN /
WM_LBUTTONUP at the screen centre; the failure prompt is "Touch the screen to continue") on each 10th frame
while a dialogue line or a blocking tutorial waits, and the E and W keys.

1. Script 17's ProtectCar(aLincoln_00) registers at 25350 ms. MissionConditionProtectCar ctor 0x337718 calls
   CHudManager::useDriveBadBGInSpyGauge 0x323820, so `CityRender::hud`'s SpyGauge shows DriveBad
   (+0x54 == +0x60). The list is bound to that HUD, holds one condition, and the Mission counts one.
2. The player reaches CheckpointWalk_c2m0 and the car (placeSmokePlayer, the harness shortcut every Continue
   step uses for walks), presses E and is seated. The HUD is shown (CHudManager::isVisible).
3. The wreck. Nothing within script 17's WaitEscape radius (1600 cm from the car's start) can wreck the
   Lincoln: the nearest wall is 20 m ahead and the run-up to it leaves the radius first, which runs
   MissionClearConditions (measured: the car crosses 16 m at 140 frames of W and meets the wall at 144); the
   open road on the other sides has no static obstacle within the radius. WaitEscape's 3500 ms delay does not
   open a window: the player is seated 1968 ms after the entry and full W first reaches 16 m at 4000 ms, so the
   crossing frame itself clears the condition (OG-452 review: W, S, W+A, W+D, S+A, S+D and a ram-and-reverse
   loop never lowered the Lincoln's 500 health). So, as script 36's WaitKilled step
   does for its pickup, the step stages the car's health at 0 (a labelled harness shortcut). The rest is the
   original path with the player seated: Vehicle::Update's 5000 ms timer (the car explodes 5008 ms later),
   Vehicle::explode (OG-424 / OG-426: the driver is killed) and ScriptManager::update's death test (s_failure 5).
   The explosion 110 plays; the next ScriptManager::update's GSFailure entry ends it and plays priority sound 18
   (OG-455).
4. GSFailure. A touch inside the first second is refused. The touches every 250 ms are refused until
   GSFailure::update's 1000 ms timer has run out (OG-456: the caption animation does not gate the press); the 4th
   is taken. acknowledgeFailure runs the retry: the Revive (a death), PlayerTest::Respawn 0x3049e5's ambient loop
   (OG-456) and Factions::init (0x304ba0), CHudManager::show (below) and ScriptManager resume. No sound is stopped
   (OG-456 removed the port's `RetailAudio::stopAll`). Then:
   - the playback is rebuilt with the list still bound to `CityRender::hud` (OG-443), no condition, and the spy
     background that ~MissionConditionProtectCar 0x3378dc left (+0x54 == +0x64);
   - no car, no player pose, full health (300) and one failure;
   - GSFailure's priority sound 18, playing at the accepted touch, plays on beside MissionStart's priority sound 14
     and Respawn's ambient loop 101 (OG-456; a stop added back to the press fails the step);
   - the Revive finishes.
5. The rewound script plays its MissionStart and the handoff cue (sound 2, script 17's priority loop) again.
   ProtectCar registers again with DriveBad on `CityRender::hud`. The player is respawned with full health, walks
   to the car and is seated again; the HUD is shown and the failure count is still 1.
6. The drive away: W until WaitEscape runs MissionClearConditions (no condition, the spy background again).
   Then the car is moved to Checkpoint_payphone00 (a labelled harness shortcut, as script 18's drives are), and
   the payphone scene plays with touches to the gameplay handoff (payphoneGameplayMs and the WaitForLock script).

The step found one retry bug, now fixed:

- **The HUD stayed hidden after a retry.** CityMissionHost::enterFailure hides the HUD, as GSFailure::ctor 0x2e1fd5
  does (CHudManager::hide 0x323d69 at 0x2e1fe6). popState deletes the GSFailure, and GSFailure::dtor 0x2e1f65
  calls CHudManager::show 0x3235b1 at 0x2e1fb0, before ScriptManager::resume at 0x2e1fb8. The Play path's retry did
  not call it. The rewound MissionStart then saw the HUD hidden (Mission +hudWasVisible, retail_mission_lifecycle)
  and never showed it, so the CHudManager +164 WantedMeter stayed off for the rest of the game. This happened after
  every retry, including script 36's rewind. The acknowledgeFailure branch now calls `missionHost->showHud()` before
  `missionManager.resume()`.

The OG-443 bug is caught. With the OG-443 rebinding reverted in `CityPlayback::acknowledgeFailure`, the step fails
right after the touch with "the retry did not rebuild the playback with the spy gauge binding kept". Without that
check, the retried ProtectCar would stop the game with `unbound host: CHudManager::useDriveBadBGInSpyGauge
0x00323821`. With the showHud call reverted, the step fails at "the seated player lost the ProtectCar or the HUD".

Open (not retry bugs; the step does not depend on them):

- The failure entry's sounds: ported by OG-455 (below).
- A death is not counted as a Mission failure, as in the original: ScriptManager::update's s_failure block
  (0x33f5fe) runs Mission::idle 0x3365a5 (+4 = -1, state 0) before GSFailure::ctor's missionFail, and Mission::fail
  0x335d8d only increments +0xec when +4 >= 0 and the state is 4. The step therefore checks the port's own
  attempt counter, CityPlayback::missionFailureCount.

## OG-455: GSFailure's failure-entry sound and cutscene on the Play path

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv):

- GSFailure::ctor 0x2e1fd5: TouchScreenBase::clear, CHudManager::hide (0x2e1fe6), ScriptManager::pause, the
  AnimObject (SetAnim 4), setTouchScreenInputs(false), +8 = 1000, then missionIdle (Mission state 5) or
  missionFail (0x2e2048). After the s_failure block's Mission::idle (0x33f5fe) the state is 0, so the ctor
  calls Mission::fail 0x335d8d, which runs nativeUnloadAllSounds (0x335daa) on every path. Then
  SoundManager::beginCutscene (0x2e2052) and:
  - dead (PlayerTest +4 vt+0x54): SoundManager::stop(0x77, -1, 0) (0x2e2072), SetAnim(4, 0), playPriorityAudio(0x12, false)
    (0x2e2086);
  - busted (PlayerTest +424): stop(0x77, -1, 0) (0x2e20a4), SetAnim(6, 0), playPriorityAudio(0x12, false);
  - otherwise: SetAnim(5, 0), playPriorityAudio(0x16, false) (0x2e20be).
- SoundManager::stop 0x353375 is nativeStopSoundBig(id) when flag 2 is set; the other two arguments are not read.
  Sound 0x77 (119) is sfx_car_fire_wav (`CityVehiclePose::fireSoundId`), 0x12 (18) m_pub_bullet_time_1_wav
  (4996 ms), 0x16 (22) m_radio_hiphop_03_wav.
- playPriorityAudio 0x3537cd calls beginCutscene itself before playEx, so the entry opens two cutscene levels
  (SoundManager::s_soundsPlaying 0x4bc1f0 + 2). GSFailure::update 0x2e20dd's first statement on the press is
  SoundManager::endCutscene 0x352a55 (0x2e2164), which closes one; playPriorityAudio's end callback
  (soundEndCallback 0x353821) is never called on Android (AUDIO.md), so the other stays open.
- beginCutscene 0x3533b9 is audio only: stop(radioTrack) before and after, bIsInCutscene 0x4b67b0 = 1,
  ++s_soundsPlaying, and, only while flag 16 is clear (it then sets it), the nativeSetVolumeBig(id, 0) mute pass of
  populated music and restricted effects. endCutscene 0x352a55 decrements s_soundsPlaying under flag 16 and restores
  the volumes (clearing flags 0x50) only when it reaches 0. It draws no letterbox, locks no input and moves no camera;
  those are the ctor's other statements (CHudManager::hide, setTouchScreenInputs(false)), already in
  CityMissionHost::enterFailure.
- The explosion's sound 110 does not survive the entry. Vehicle::explode 0x3130a1 plays it (playEx(0x6e) at
  0x313220) and kills the driver inside the GameObjectManager update loop of GS3DStuff::update (vt+0x6c at
  0x2e081e), which precedes ScriptManager::update (0x2e0a46). That ScriptManager::update's death test pushes
  GSFailure, whose Mission::fail unloads every sound, 110 included, in the same game frame.

Port:

- `retailGSFailureEnterCutscene` (retail_gs_failure.h) is the one body of 0x2e2052..0x2e20c2.
  `RetailGSFailure::ctor` (the world session) and `CityMissionHost::enterFailure` (the Play path) both call it.
  The City host, `CityFailureCutsceneHost`, maps beginCutscene, stop and playPriorityAudio to
  `RetailAudio::beginCutscene` / `stop` / `playPriority`. "Dead" is `CityRender::playerDeathFailure`, the word
  `CityMissionHost::playerFlags` reports as 0x4000. "Busted" is `CityPlayback::playerArrested` (OG-532: NPC::_arrest's
  +424, `playerUnknown424`). SetAnim is stored in `CityRender::failureCaptionAnimation`.
- The order is the original's. The tail of the failure frame no longer plays sound 22: the next
  ScriptManager::update's enterFailure runs Mission::fail's unload (`RetailAudio::stopAll`), then the cutscene and
  the sound. Before, the port played 22 with `play` in the failure frame's tail, and enterFailure's unload cut
  it a game update later. A death now plays priority sound 18 after stop(119).
- On the press, presentImages' acknowledgeFailure branch calls `RetailAudio::endCutscene` first, then the
  Revive, Factions::init, CHudManager::show and ScriptManager resume (OG-456: no longer `RetailAudio::stopAll`). It does
  so only when enterFailure ran (`CityRender::failureStateEntered`). A failure that no ScriptManager::update
  turned into GSFailure (a lost race while the Mission is not in state 4) has no cutscene to end, as the
  original has no GSFailure then.
- The touch gate is unchanged. The press is refused in the first 1000 ms (OG-456: and no longer until the failure
  animation ends, which never gated it in the original).
  `CityPlayback::failureElapsedMs` counts from the failure frame, one game update before GSFailure::ctor's +8 =
  1000. This is an existing difference of at most one game update.
- `--opening-retry-smoke-test` (OG-452's step) now checks:
  - 110 plays in the explosion frame;
  - the entry leaves only 18 playing, with the depth + 2 and caption animation 4;
  - 18 is still playing at the accepted touch (simulated media clock);
  - after the press only MissionStart's 14 plays;
  - the depth after the press equals the entry's: endCutscene -1, MissionStart's playPriorityAudio(14) +1.
  So the press's `audio->stopAll()` is observed. Without it, 18 is still playing after the press. (OG-456 replaced
  the last two checks: see below.)
- That `audio->stopAll()` (OG-452's "SoundManager stop") has no original counterpart. GSFailure::update 0x2e20dd,
  ScriptManager::respawnFromBustedOrDie 0x33e7ed, Revive, PlayerTest::Respawn 0x3049e5, ScriptManager::
  rewindRunningScripts 0x33ec05 and GSFailure::dtor 0x2e1f65 call no nativeStopAllSounds / nativeUnloadAllSounds
  (their only callers are appDeinit, GSMoviePlayer::update, SoundManager::stopAllMusic / stopAllSounds /
  pauseAllSounds / stopLowFpsMusic, Mission::fail and Mission::end). Mission::start 0x3363d1 stops only sound 25
  (stop(0x19)) before playPriorityAudio(14), and PlayerTest::Respawn plays the ambient loop. In the original,
  priority sound 18 therefore plays on over the retry until its 4996 ms end. The smoke pins the port's stop so
  that removing it is a deliberate change (queue item). OG-456 removed it.
- The cutscene depth is never closed, as in the original: each failure and retry adds 2 (entry + 2, press - 1,
  MissionStart's playPriorityAudio(14) + 1), and the opening's priority sounds already left flag 16 set before the
  first failure (depth 2 at the entry), so the entry's mute pass and endCutscene's restore never run on the Play
  path. Only the smokes read `cutsceneDepth`.
- Script 36's death failure (the seated pickup explosion step, matrix case 36) takes the same enterFailure and
  press branch. The step now also requires, without new output, that priority sound 18 plays while the failure
  screen waits, that the caption animation is END (4), and that the press leaves GSFailure.

Open:

- presentCity draws the FAILED steps (cinematics_hud.bsprite animation 5) for every failure kind. A death
  selects END (4), as `failureCaptionAnimation` records. Done by OG-456.
- bIsInCutscene has two port words on the Play path:
  - `RetailAudio::cutsceneFlag`, set by beginCutscene;
  - `CityRender::scriptInCutscene`, cleared by Mission::fail / CHudManager::show.

  Neither has a Play-path reader.

## OG-456: the retry's sounds and the failure caption on the Play path

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; call graph by
`port/build/reviews/OG-456/scripts/callgraph.py`):

- **No stop on the retry.** GSFailure::update 0x2e20dd, GSFailure::dtor 0x2e1f65 (its player vt+0xc is
  PlayerTest::Stop 0x301a3d, from _ZTV10PlayerTest 0x4aaf30), ScriptManager::respawnFromBustedOrDie 0x33e7ed (Revive),
  PlayerTest::Respawn 0x3049e5 and ScriptManager::rewindRunningScripts 0x33ec05 reach, three calls deep, no
  SoundManager::stop, nativeStopAllSounds, nativeStopSoundBig or nativeUnloadAllSounds. Their only sound calls are
  update's SoundManager::endCutscene (0x2e2164) and Respawn's playEx (0x304abe). Mission::start 0x3363d1 stops only
  sound 25 (stop(0x19) at 0x3364f4) before playPriorityAudio(14) (0x3364fe).
- **MissionStart over a playing priority sound.** playPriorityAudio 0x3537cd is beginCutscene and playEx;
  SoundManager::playEx 0x352b68 is nativePlaySoundBig(id, volume, loop) under flag 2 and stops nothing.
  beginCutscene's mute pass does not run either: flag 16 is already set (OG-455). So sound 14 starts beside a
  still-playing 18 (or 22), which plays on until its own end.
- **Respawn's ambient loop.** With PlayerTest +0xc0 (Character +188, the vehicle word: `ldr [r6, #0xc0]` at
  0x304a5e) set, Respawn runs door = 0, CControlManager::exitCar(true), setVehicle(NULL), +316 = 0, +372 = 0,
  ResetPlayerTest(false), then SoundManager +140 = 1, playEx(GetPlayer()->getAmbientSound(), NULL, true, 1.0f, 0,
  true, 1.0f, NULL), +140 = 0. GSFailure::update calls Respawn only for a dead or busted player (0x2e21a4 /
  0x2e21b6 -> 0x2e220c .. 0x2e226a). A driver killed in his car still holds the word: Vehicle::explode 0x3130a1 only
  calls Vehicle::stopDriving 0x309189 (_cleanupSounds and setDriver: the car's side) and zeroes the player's
  +0xe0, and Character::die 0x2f2d95 does not touch +0xc0.
- **The press gate.** GSFailure::update stores +8 = (int)(+8 - StateMachine::getTimeStamp()) (0x2e210c), then:
  if AnimObject::IsAnimOver, +8 > 0 returns (0x2e211e); otherwise it runs the animation's update (vt+0) and +8 > 0
  returns (0x2e2142). Either way +8 <= 0 reaches CameraManager::setTouchScreenInputs(true) and
  ScriptManager::checkScreenPress (0x2e2154). The press waits for the 1000 ms timer only, not for the animation.
- **The caption.** GSFailure::draw2d 0x2e1e15 draws the +4 AnimObject (AnimObject::Draw at 0x2e1e9c), the animation
  GSFailure::ctor's SetAnim selected over ScriptManager::getCinematicsHudSprite (cinematics_hud.bsprite): END 4 for a
  death, BUSTED 6, FAILED 5 otherwise. END, FAILED and BUSTED share AFrames 3..6 and the timing (3, 3, 3, 3, 1 ticks,
  13 in all); only the last AFrame differs (7 / 8 / 9). Once the animation is over, draw2d sets the MenuManager
  texts. Text 4 is 0x305a for a failure cause with bit 4 (a death), 0x305d with bit 2 (busted), else 0x304d.
  Text 5 is -1, or Mission::failureCause for a plain failure. Text 6 is the 0x5001 prompt while +8 < 0 and
  (+8 & 0x200). Before Draw, a death or busted cause (cause & 6) also fills the screen with draw2DRectangle: blue
  for cause bit 2 (busted), else red, so red for a death (ScriptManager::update's s_failure |= 5 at 0x33f5dc;
  SColor bytes red, green, blue, alpha (OG-741): 0xff at +0 or +2 by `lsls #0x1e` at 0x2e1e68, as
  RetailGSFailure::overlayColor), alpha 128 - +8 * 128 / 1000 (128 once +8 <= 0).

Port:

- The press branch (presentImages' acknowledgeFailure) no longer calls `RetailAudio::stopAll`. GSFailure::ctor's
  18 or 22 plays on beside the rewound MissionStart's 14. The car fire loop's tracker (`fireSoundActive`) is no
  longer forced off: the rebuilt playback has no burning car, so the next fire update stops 119 as the car's sound,
  a no-op after the entry's Mission::fail unload.
- PlayerTest::Respawn's ambient loop: for a death with the vehicle word set (`cityPlayerHoldsVehicleWord`: the
  native PlayerTest's `scriptPlayerCar.vehicle` with the player car clips, else the car's occupancy), the press
  plays `ambientSound()` (101) looped through `CityMissionHost::playSound` (RetailAudio::play, the +140 bracket),
  before Factions::init. The word is read before acknowledgeFailure rebuilds the playback. Respawn's other
  vehicle-branch statements stay the playback rebuild's.
- `CityPlayback::acknowledgeFailure` no longer takes `animationFinished`: the gate is `failureElapsedMs >= 1000`.
  With the 13-tick animations (833 ms at the port's half tick per 16 ms update) this changes no timing; the retry
  smoke still takes the 4th touch.
- presentCity draws `CityRender::failureCaption()`: `failureCaptions[failureCaptionAnimation - 4]`, the END /
  FAILED / BUSTED steps rasterised through the same rasterRetailSpriteAnimation path at load. The load checks that
  animations 4..6 of cinematics_hud.bsprite are named END, FAILED, BUSTED. The failure frame before
  CityMissionHost::enterFailure (one game update) and a failure that never reaches it (Mission not in state 4) have
  no GSFailure in the original. The port still shows its failure screen there, with FAILED as before.
  `failureAnimationFinished` (the title and prompt are drawn once it is over) reads the drawn animation's frame
  ends.
- No digest includes the caption. The opening smoke digest is the opening camera's batch draw list, and the
  retail session digests are the world session's. Matrix case 36 (a death) draws END now; its .out/.err are
  byte-identical to the base (orch b121), because it prints no caption, the three animations' timings are
  identical and the press gate is the same 1000 ms. A press whose dead player still holds the vehicle word also
  starts the ambient loop 101; case 36 prints no sound list, so that is not visible in its output.
- Busted: the port has no player arrest (`CityFailureCutsceneHost::playerArrested` is false, PlayerTest +424 is
  `playerUnknown424`), so BUSTED (6) is selected only by the shared body's world-session test. When an arrest
  lands, map `playerArrested` to the +424 store and the BUSTED caption follows.

`--opening-retry-smoke-test` now checks:

- right after the accepted touch, exactly 14, 18 and 101 play;
- 101 plays on through the Revive and the rewound opening;
- once the player is seated in the Lincoln again, 101 no longer plays (PlayerTest::startDriving 0x303ab9 stops
  getAmbientSound() at 0x303ae0, RetailPlayer::startDriving; OG-456 review), so the loop does not play on forever;
- the death's screen draws END (`failureCaption` is `failureCaptions[0]`, 5 steps, frame ends 3, 6, 9, 12, 13, the
  same for all three).

18's own end is not checked. The WaveOut voice is decoded in wall-clock time, not on the simulated media clock.

Mutations (all fail the smoke):

- `stopAll` added back to the press;
- `stop(0x12)` added to the press;
- the Respawn playEx removed;
- the caption fixed to FAILED;
- startDriving's stop of the ambient sound removed (OG-456 review).

Not caught: the Respawn loop played unlooped (raw_101.ogg lasts 36.7 s, longer than the observed window, and
RetailAudio has no loop-flag query), and a press gate later than 1000 ms (the smoke counts touches without pinning
the 4th; tests/city_collision.cpp's 999 / 1000 ms gate test fails instead).

Open:

- draw2d's texts and rectangle on the Play path. presentCity draws `failureTitle` (0x304d) and the 0x5001 prompt for
  every failure, so a death should show 0x305a and no reason. The red (death) and blue (busted) fade rectangle is not
  drawn. Done by OG-458.
- Respawn's vehicle-branch statements other than the ambient loop are left to the playback rebuild. Done by OG-458,
  except exitCar's camera.
- The busted mapping waits for a player arrest (above).

## OG-458: the failure screen on the default Play path

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in
`port/build/reviews/OG-458/disasm/`):

- **draw2d's texts.** GSFailure::draw2d 0x2e1e15 sets the MenuManager texts once AnimObject::IsAnimOver
  (0x2e1ea2). Text 4 is 0x305a when getFailureCause has bit 2 (`lsls #0x1d` at 0x2e1eb6, a death: s_failure 5),
  else 0x305d with bit 1 (`lsls #0x1e` at 0x2e1f1a, busted: s_failure 2), else 0x304d. Text 5 is -1 for the first
  two and Mission::failureCause (0x2e1f2e) for 0x304d, so a death has no reason line. Text 6 is 0x5001 while
  +8 < 0 (0x2e1ee0) and +8 bit 9 is set (`lsls #0x16` at 0x2e1f02), else -1.
- **The rectangle.** Before the animation, while getFailureCause & 6 (0x2e1e3a): alpha = +8 <= 0 ? 0x80 :
  0x80 - (+8 << 7) / 1000 (`__aeabi_idiv` at 0x2e1e4c), drawn only while alpha > 0 (0x2e1e54), as
  IVideoDriver vt+0xc8 draw2DRectangle(SColor, rect(0, 0, width, height), NULL). The SColor bytes are red,
  green, blue, alpha, as setupArrays 0x2c75f4 hands them to glColorPointer (OG-741): 0xff at +2 (blue) when cause
  bit 1 is set (`lsls #0x1e` at 0x2e1e68), else at +0 (red). A death is red, busted blue
  (RetailGSFailure::overlayColor, OG-256).
- **The timer.** GSFailure::ctor stores +8 = 1000 (0x2e2030). GSFailure::update 0x2e20dd stores +8 =
  d2iz(i2d(+8) - getTimeStamp()) (0x2e210c) first, every frame. StateMachine::update 0x2d6369 updates only the
  top state, and Application::Update skips `_Draw` in the frame whose `_Update` changed the top state
  (STATE_MACHINE.md), so the ctor's frame neither updates nor draws the GSFailure; its first draw follows its
  first update (+8 = 1000 - frame time). The alpha therefore ramps from 0 to 0x80 over the 1000 ms input lock.
- **A lost race.** Script 33's wait race end (opcode 104, 0x339f64): while Race::evaluate 0x338891 is true it
  waits; then, unless Race::isPlayerWinner 0x338639 (+0x14 == 1), MenuManager::setText(12, -1), Race::reset
  0x3386c9 and ScriptManager::missionFail 0x33e8ad (0x33c580..0x33c5a0), and the command returns false (r5 = 0),
  so the script stays on it. Race::reset stores +4 (the player path) = 0, +0x14 = 0 and +0x18 = 0, so the next
  tick's evaluate returns false at once (0x3388a2 -> 0x3388ce) and isPlayerWinner false: the command runs
  setText / reset / missionFail again on every tick. ScriptManager::missionFail calls Mission::fail 0x335d8d when
  Mission +0x3c is set. Mission::fail clears bIsInCutscene, then only for +4 >= 0 and state 4 (0x335da2..0x335da8)
  zeroes +8 / +0xc, increments +0xec, sets state 6, setTextToPrint(-1), clearConditions, clearPhotoTargets and
  resetWantedLevel; on every path nativeUnloadAllSounds (0x335daa). State 6 is ScriptManager::update's s_failure 1
  (GSFailure: FAILED, 0x304d). In any other Mission state nothing but the sound unload happens, every tick: no
  GSFailure, no failure screen and no retry; the script never leaves command 104.
- **PlayerTest::Respawn 0x3049e5** (with OG-275's world-session port, RetailPlayerObject::respawn): flags240
  (+0xf0, Character +0xec) = 0 at 0x304a2e, then with the Character vehicle word (+0xc0, 0x304a5e) +324 = 0
  (0x304a6a), CControlManager::exitCar(true) (0x304a70), vt+0x10 setVehicle(NULL) (0x304a7c; PlayerTest::setVehicle
  0x301f01 returns on NULL after Character's store), +316 = 0 (0x304a82), +372 = 0 (0x304a8a), ResetPlayerTest(false)
  0x3013bd (0x304a8e: GetFront into the facing, camera offset (0, 1, 0), setAnimation(165), resetCollisions), then
  the ambient playEx (OG-456).
- **The ambient loop.** PlayerTest::stopDriving 0x304701 plays getAmbientSound() looped (0x304750) and
  PlayerTest::startDriving 0x303ab9 stops it (0x303ae0); every car interaction of the original goes through them.

Port:

- `RetailGSFailure` (retail_gs_failure.h) now exports draw2d's selections as one source for both presenters:
  `overlayRectangle(cause, timer)` (overlayAlpha and overlayColor, the existing OG-256 pieces), `captionText`,
  `captionHasReason`, `promptShown` and the four text ids. draw2d keeps its own host calls (the original's call
  sequence is compared with unicorn rows) and uses the same constants and `promptShown`; tests/retail_gs_failure.cpp
  (`failureDrawSelection`) runs draw2d for causes 0..7 and 14 timers and requires the helpers to give the same
  rectangle and texts 4 / 5 / 6.
- **Texts.** loadCityOpening loads 0x305a ("YOU BEEN MURKED") and 0x305d beside 0x304d
  (`VehicleProtection::deathTitle` / `arrestTitle`); presentCity rasterises all three (`CityRender::failureTitles`)
  and draws `failureTitles[failureTitleIndex(captionText(s_failure))]`, s_failure being the Play path's
  `RetailMissionManager::failure()` (5 for a death, 1 for a failed Mission, 2 for busted). The reason line (text 5)
  is still not drawn on the Play path for 0x304d (open). The prompt is `promptShown(+8)`, which replaces the old
  `fmod(t - 1000, 1024) < 512` window (the original's (0, 512] ms, off by one at the edges).
- **The rectangle.** presentCity draws `overlayRectangle(s_failure, +8)` before the caption through the existing
  overlay path: a 1x1 white texture (`CityRender::failureRectangle`, one more descriptor set) on the full-screen
  overlay quad, with city.frag's -2 tint mode carrying the SColor's red, green and blue, `diffuseAlpha` its alpha,
  brightness 1, through `captionPipeline` (alpha blended). No new pipeline. The overlay lambda's draw body is now
  `drawOverlay`, shared by `overlay` and the rectangle.
- **The timer.** `CityRender::failureTimerMs` is GSFailure +8: CityMissionHost::enterFailure stores 1000, and the
  failure branch of presentImages lowers it by `retailD2iz(+8 - delta)` from the frame after the entry
  (`failureTimerEntryFrame`). The rectangle, the caption animation clock (1000 - +8: the AnimObject advances from
  the state's first update) and the prompt read it. The press gate stays `CityPlayback::failureElapsedMs >= 1000`
  (OG-456; its clock starts at the entry frame, so it opens with +8 <= 16 rather than <= 0: the existing one-update
  difference). The entry frame itself draws with +8 = 1000 (alpha 0, the caption's first step), where the original
  skips that frame's draw.
- **No port-only failure screen.** presentCity draws GSFailure only while `failureStateEntered`, and
  `CityRender::failureCaption` no longer falls back to FAILED. The press reaches `acknowledgeFailure` only while
  `failureStateEntered` (only GSFailure::update asks checkScreenPress). In the failure frame before enterFailure (one
  game update) nothing of GSFailure is drawn.
- **The lost race.** `CityPlayback::failLostRace` is command 104's lost branch, run every frame while script 33's
  race is finished and lost and no failure is pending: Mission::fail through the Mission host. A running Mission
  (state 4) fails (state 6): failLostRace reports the failure (missionFailure -1, the attempt count), and the next
  ScriptManager::update's s_failure 1 enters GSFailure with FAILED as before. Any other state gets only
  Mission::fail's unload (`RetailAudio::stopAll`) every frame, with no failure screen and no retry, as in the
  original. The race block no longer sets `missionFailure` itself, and the frame tail no longer calls Mission::fail
  for a lost race. MenuManager::setText(12, -1) and Race::reset have no further Play-path effect (the race text
  slot is not drawn; the rival's path ends with `race.finished`).
- **Respawn's other statements.** `cityRespawnPlayerTest` runs on the native PlayerTest (`CityRender::
  scriptPlayerCar`, with the player car clips) at the death retry, after the rebuild: flags240 = 0, the door feed
  back on foot (`RetailPlayerDoorFeed::respawned`), and with the vehicle word +324 = 0, Character +188 = NULL
  (setVehicle(NULL)), +316 = 0 (`scriptPlayerLastUsedVehicle`, read by GS3DStuff::checkForDespawn), +372 = 0 and
  ResetPlayerTest's setAnimation(165). The facing and camera offset are the rebuilt CityPlayback's (there is no
  player pose yet to read GetFront from); resetCollisions has no production body; exitCar(true)'s camera
  (enterMode(0, player, 0.3, 0)) is not run: the rebuilt playback has no player pose for the camera, and the
  rewound opening's camera takes over, as GSFailure::update's own camera call after Respawn is not ported either
  (open).

  Before, the door feed was still in its seated phase after the retry, so its next frame fed an exit press:
  PlayerTest::stopDriving on the dead car's word (which the rebuild left), which played 101 a second time and ran
  the exit's lock / showMesh callees, a port-only exit. The playback rebuild had covered only the feed's
  car-removed reset (carState, door, vehicle, the seat bit), and only when the car was gone.
- **No-clips ambient loop.** Without the player car clips (no native PlayerTest), `cityNoClipsAmbientSound`
  makes CityPlayback::drive's seat stop 101 (startDriving's stop) and its exit play 101 looped (stopDriving's
  playEx). A Respawn loop started for such a car now ends at the next seat, as with the clips.

`--opening-retry-smoke-test` now checks:

- the entry frame: +8 = 1000, s_failure 5, no rectangle and no text drawn;
- the first GSFailure update (+8 984): the blue rectangle at alpha 3 (0x030000ff);
- the touches every 256 ms in 16 ms frames (was every 250 ms in one frame, which drew one frame per touch): every
  GSFailure frame draws `overlayRectangle(5, +8)`, blue, from 0x050000ff at +8 968 to 0x800000ff at +8 <= 0; text
  0x305a is drawn once the END animation is over, and the prompt blinks while +8 < 0 (the press gate is unchanged;
  with touches 256 ms apart the smoke reports touch 5);
- after the press: PlayerTest::Respawn's flags240, door, vehicle word, +316 and +372 are clear and the native
  PlayerTest's animation is 165.

Mutations (Release build, `--opening-retry-smoke-test` or the unit tests; source restored and byte-compared):
| Mutation | Check that failed |
| --- | --- |
| `overlayRectangle` takes the colour from cause bit 2 (red for a death) | retail_gs_failure: overlayRectangle differs from draw2d's rectangle (cause 2, timer 999) |
| `captionText` tests bit 1 before bit 2 | retail_gs_failure: captionText differs from draw2d's text 4 (cause 6, timer 1000) |
| `failLostRace` reports a failure without a Mission::fail state change | city_collision: A lost race failed an idle Mission. |
| presentCity draws 0x304d for every failure | retry smoke: did not draw text 0x305a and the blinking prompt |
| +8 also lowered in GSFailure's entry frame | retry smoke: GSFailure's entry frame drew its rectangle or texts |
| the retry does not run `cityRespawnPlayerTest` | retry smoke: did not run PlayerTest::Respawn's vehicle branch |

Open:

- Text 5 (Mission::failureCause, the reason line of a 0x304d failure) is not drawn on the Play path. Done by OG-460.
- exitCar(true)'s camera and GSFailure::update's camera call after Respawn (enterMode(0 / 2, ...), 0x2e21c4) are
  not run at the retry; the rewound opening's camera owns the view.
- Respawn's other statements (EvPlayer(22, 11), +0x1a8, _SetTarget, the wanted level, the nearest metatype-125
  teleport, the weapon) stay the playback rebuild's and the press branch's.
- The no-clips seat and exit of scripted paths (moveObject's seat, the van handshake, teleportTo) do not play or
  stop 101; only CityPlayback::drive's press seat and exit do.
- The busted mapping still waits for a player arrest (OG-456).

## OG-460: failure-screen tests and polish on the default Play path

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in
`port/build/reviews/OG-460/disasm/`):

- **Application::Update 0x2d50f1.** It loads the top state (`[[this+0x40]+0x10] - 4`, 0x2d514c..0x2d5158) into r8
  before `_Update` (0x2d515c) and compares it with the top after (0x2d5160..0x2d5168). Only when they are equal does it
  call `_Draw` 0x2d4fe1 (0x2d51ce), which runs the states' draw2d, ScriptManager::draw (Mission::draw), MenuManager::draw
  and the frame's end. StateMachine::_pushState 0x2d65dd stores the new top at once (0x2d65fc..0x2d6602), and so does
  popState 0x2d63f9 (0x2d642e). So the frame whose update pushes GSFailure (ScriptManager::update's s_failure block,
  pushState<GSFailure> 0x33e775) and the frame whose update pops it (GSFailure::update's press, popState at 0x2e2206,
  reached by every press path) present nothing new.
- **GSFailure::draw2d 0x2e1e15 text 5.** Once AnimObject::IsAnimOver (0x2e1ea2), MenuManager::setText(5, id) (0x2e1ed8):
  Mission::failureCause 0x335c9d (0x2e1f2e) when text 4 is 0x304d, else -1. GSFailure::dtor 0x2e1f65 sets texts 4, 5 and 6
  to -1 (0x2e1f74 / 0x2e1f84 / 0x2e1f94). Mission::failureCause is +232: Mission::start clears it to -1, Mission::update's
  failing condition stores the condition's cause before Mission::fail (state 4), and Mission::fail itself stores none.
- **Race::evaluate 0x338891.** A NULL PlayerTest::getVehicle (vt+0x1c, 0x301231: Character +0xc0 outside cinematics)
  loses (0x3388b8..0x3388c6 -> 0x3388ce: +0x14 = 0, +0x18 = 3, return 0). The vehicle word is cleared by the exit's
  finishedStopDriving, at the end of the exit animation, not at the exit press.
- **PlayerTest::Respawn 0x3049e5** (statements before the OG-458 vehicle branch): EventManager::raise(EvPlayer: id 0x16,
  state 0xb) (0x304a1c); flags240 (+0xf0) = 0 (0x304a2e); byte +0x1a8 (424, the arrest flag) = 0 (0x304a36);
  _SetTarget(NULL, false) (0x304a3c); WantedLevelManager +8 = 0 and _processWantedLevel 0x342e05 (0x304a48 / 0x304a4a);
  +0xe0 (health) = vt+0x4c (0x304a5c). After the vehicle branch: the nearest object of metatype 125 (0x304af2) is the
  teleportTo 0x304895 target (0x304b7a), then vt+0x20, Weapon::show, switchWeapon(true), CControlManager::unlock,
  clearPhotoTargets, Factions::init (0x304ba0) and the animation reset.

Port:

- **The lost race in live frames** (`--lost-race-smoke-test`, matrix case `33+lost` / cp33_lost). With a script 33
  checkpoint the opening smoke's Continue runs script 33's steps as matrix case 33 does up to the live race (the
  output of case 33 itself is unchanged). Then the player leaves the Lincoln with the E key (real input, no staged
  state). The loss does not depend on the rival's driving (OG-441): Race::evaluate loses on the NULL vehicle word. The
  step checks: the race ends exactly in the frame the exit clears PlayerTest's vehicle word (2368 ms after the press);
  in that frame Mission::fail takes the running Mission from state 4 to 6 (failures + 1, the attempt count + 1);
  the next frame enters GSFailure with s_failure 1, FAILED (animation 5), +8 = 1000 and presents no image; every
  GSFailure frame draws no rectangle, text 4 is 0x304d once FAILED is over, text 5 is -1 (Mission::failureCause after
  Mission::start) and the prompt blinks; a touch every 256 ms is accepted at the 5th; the press frame presents no
  image; and in the 24 s (1500 frames) after the retry no second failure follows (the rebuilt playback has no race).
- **The race's vehicle word.** CityRace::update took a car whose `occupied` was false as lost. CityPlayback::drive clears
  `occupied` at the exit press, so an exit lost the race at the press, 2.3 s before the original. The race block now
  passes the car only while the player holds the vehicle word (`cityPlayerHoldsVehicleWord`: the native PlayerTest's
  with the player car clips, else the occupancy), and CityRace::update loses on a NULL car only.
- **A car removed during an exit.** The lost-race retry rebuilds the playback (no car) while the native PlayerTest was
  still exiting (+372 6). The door feed's car-removed reset ran after the frame's PlayerTest::Update, whose
  updateCarInteraction case 6 called Vehicle::immobilize on the removed car and stopped the game ("unbound host:
  Vehicle::immobilize 0x0030a231 (aLincoln_00 is not the production car)"). The reset now also runs before
  PlayerTest::Update when a car interaction is in progress (+372 != 0). The reset itself is unchanged, and it still
  runs after the update for a seated player, so finishedStopDriving after a cinematic Disable still runs.
  `testDoorFeedCarRemovedDuringExit` (tests/retail_player.cpp) checks that nothing acts on the removed car. With the
  race's vehicle-word fix (above) the lost-race step itself no longer retries during the exit, so it no longer reaches
  this path; the unit test is what fails without the change (mutations m5 / m5b).
- **The drawn rectangle.** `CityRender::drawnFailureRectangle` is now read back from the fragment constants the draw
  pushed (`cityFragmentColour`: city.frag's -2 tint red, green and blue and diffuseAlpha, each rounded to a byte), and
  only when the draw is issued. A rectangle drawn opaque now fails the retry smoke (OG-458 review m8).
- **The entry and press frames.** `CityRender::stateMachineTopChanged` is set by CityMissionHost::enterFailure (the
  push) and by the press branch that leaves GSFailure (the pop). presentCity then returns before Mission::draw and the
  frame's command buffer (`failureDrawSkipped`): no image is acquired or presented, so the swapchain keeps the last
  one. The steps before that point are GS3DStuff::update's (CameraManager::update, the spawns, checkForDespawn) and
  still run. The retry smoke and the lost-race step check that `CityRender::probe.presented` does not change in either
  frame.
- **Text 5.** `RetailGSFailure::reasonText(failureCause, missionFailureCause)` is draw2d's text 5 selection
  (tests/retail_gs_failure.cpp `failureDrawSelection` requires it to equal draw2d's setText(5) for causes 0..7 and 14
  timers). syncCityMenuTexts sets MenuManager slot 5 to it while GSFailure is entered and its caption animation is over,
  and to -1 afterwards (the dtor's setText(5, -1)). The text is drawn by the existing Texts layer (the original's
  newmenu.swf field). The slot is not touched before the first GSFailure, so no other output changes.
  `CityRender::drawnFailureReason` records the id. tests/city_collision_script.cpp `verifyFailureReason` checks
  Mission::failureCause: a failing condition's cause, -1 after the retry's Mission::start, and none from a lost race.
  The retry smoke checks that a death's text 5 is -1.
Mutations (Release; sources restored and byte-compared; `port/build/reviews/OG-460/scripts/mutate.py`):

| Mutation | Check that failed |
| --- | --- |
| the rectangle drawn opaque (`diffuseAlpha = 1`) | retry smoke: first update did not draw the blue rectangle at alpha 3 |
| no draw skip after a push or pop | retry smoke: GSFailure's entry frame presented an image |
| the press does not mark the pop | retry smoke: the press frame presented an image |
| `reasonText` ignores the caption | retail_gs_failure: reasonText differs from draw2d's text 5 |
| the door feed's early car-removed reset dropped | retail_player: the frame after the car's removal acted on it (the lost-race smoke passes: see above) |
| CityRace loses on `!occupied` again | lost-race smoke: the race did not end with the vehicle word / state 4 -> 6 |
| text 5 set before the caption animation is over | lost-race smoke: text 5 was set before the FAILED animation was over |
| a lost race stores a failure cause | city_collision: A lost race stored a failure cause |

Open:

- Other top-state changes (GSBlockingTutorial, the shop menus, GSFailure's paths outside the Play path) do not skip
  the frame's draw yet; only the GSFailure push and pop do.
- Respawn's EvPlayer(22, 11) and wanted-level reset (WantedLevelManager +8 = 0, _processWantedLevel): not observable on
  the Play path. The retry runs the rewound MissionStart in the press frame (beginMissionTitle), and Mission::start
  0x3363d1 calls WantedLevelManager::resetWantedLevel (0x33651c), so a wanted level staged on the failure screen is 0
  after the press with or without them (tried and reverted: the mutation survived). In the original the MissionStart
  follows later, so the window between the press and MissionStart is the only difference.
- Respawn's other statements: +0x1a8 (the arrest flag; production has no arrest, so it is always clear), _SetTarget
  (the rebuilt playback has no lock target), +0xe0 (the rebuild's full health), the metatype-125 teleport and the
  weapon steps (the rewound opening places and arms the player), and exitCar(true)'s and GSFailure::update's camera
  (the rewound opening's camera owns the view). None has an observable Play-path effect apart from the rebuild's own
  values.
- The no-clips seat and exit of scripted paths (moveObject's seat, the van handshake, teleportTo) still do not play or
  stop 101.
- After the lost-race retry the playback is rebuilt from the opening handoff (the port's rewind stand-in), so script 33
  does not replay its own MissionStart in this step. That is the existing retry rebuild, not changed here.

## OG-462: the retry follows GSFailure's press and the next ScriptManager::update's rewind

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in `port/build/reviews/OG-462/disasm/`):

- **The failure frame and the entry.** A failure (a death: flags240 0x4000 without 0x2000; Mission state 6; the
  arrest byte +0x1a8) is seen by ScriptManager::update 0x33f511 (0x33f5c6..0x33f5e0), which sets s_failure, runs
  ScriptManager::setState(0), MenuManager::popAll, Mission::idle (0x33f5fe), setText(2, -1), hideDialogArrow and the
  character SetAnim(-1), then pushes GSFailure. GSFailure::ctor pauses the ScriptManager (+0x4c), and
  StateMachine::update 0x2d6369 updates only the top state, so neither GS3DStuff::update (the objects, PlayerTest
  included) nor ScriptManager::update runs while GSFailure is on top: the world, a car exit included, is frozen.
- **The press** (GSFailure::update 0x2e20dd, once +8 <= 0 and checkScreenPress): SoundManager::endCutscene (0x2e2164);
  unless script 17 is in state 2 the first unseen failure cutscene script (0x5b death, 0x5a arrest, 0x5c mission
  failure; one static byte each) is set to state 2; then only for a dead (vt+0x54) or arrested (+0x1a8) player
  (0x2e21a4..0x2e21c2 -> 0x2e220c): recordNbArrests (arrest), respawnFromBustedOrDie 0x33e7ed (a Revive) unless
  achievement 3 is complete and 4 is not, the MiniMap's player (+0x88 +0x44), PlayerTest::Respawn 0x3049e5
  (0x2e226a) and the despawn of every GameObject with +4 bit 7. Every press then sets the camera at 0x2e21c4:
  enterMode(2, getVehicle(), 0.0f, 0) when flags240 & 0x400 and Character::getVehicle (vt+0xbc), else enterMode(0,
  player, 0.0f, 0), and popState (0x2e2206). A living player (a lost race, a failed condition) gets no Respawn: he
  stays where he is, with his car interaction state, health and cash.
- **GSFailure::dtor 0x2e1f65** (from popState): texts 4, 5, 6 = -1, the AnimObject deleted, CHudManager::show
  (0x2e1fb0), ScriptManager::resume (0x2e1fb8), CControlManager::unlock (0x2e1fc2), then the player's vt+0xc,
  PlayerTest::Stop 0x301a3d (0x2e1fce): Character::Stop, with the vehicle word (+0xc0) the car's vt+0x70
  Vehicle::Stop 0x309ead (its motion zeroed), the body velocity (+0xb8 +0x40..+0x48) = 0 and _SetTarget(NULL, false).
  Application::Update skips this frame's _Draw (OG-460).
- **The rewind** is the next ScriptManager::update (the next frame's GS3DStuff::update, after the GameObjectManager
  update, so a frozen exit takes one more step first): with s_failure set it calls rewindRunningScripts 0x33ec05
  (0x33f6a2) and clears s_failure (0x33f6a8), then Mission::update (0x33f6ae) and the script loop. rewindRunningScripts
  stores -999 in two fade statics, then for each script whose context (+0x38) is the player's (+0x1ac): running
  (state 2) Script::rewind 0x3399f1, then state 0 if it has a parent (Script::getParent, 0x33ec94); frozen (1) or
  waiting for a child (3) Script::rewind and state 2; then Mission::idle 0x3365a5 (0x33ec66: +4 = -1, the timers,
  setTextToPrint(-1), clearConditions, texts 10 and 9 = -1, Message::clearMessage(true), state 0). Script::rewind of
  a script not ended: Race::reset when the race state != 0 (0x339c5a), then for each action object: an action-active
  one (bit 0) that is a Vehicle (s_type 3), not
  Vehicle::isDead 0x307b71 (+920 > 0), PlayerTest::getVehicle (vt+0x1c), with flags240 & 0x400 and
  Character::getVehicle 0x2f1459 set gets +4 |= 0x400 (0x339c32) and stays; any other active object gets its vt+0x78
  (Vehicle::disable 0x310fa9 for a car, 0x339afa); highlights -1, minimap blips off, shop locks undone, the race's
  WantedLevelManager unlock / restoreWantedLevel, kill tags, the weapon limit, the placed items and a cinematic's
  camera (setState 3 or 6, setSceneCamera(0), enterMode(2 or 0), touch inputs on). Then +0x20 = 0, +0x48 = 0, +0x44 = 0,
  +0x28 = -1 (command 0), and a SpyGauge above 0 is hidden. The rewound script then runs from its first command in the
  same update's script loop.
- **What survives.** Nothing in the rewind touches the player's position, health, cash, weapons or the paid missions;
  a death's Respawn (at the press) sets the health (+0xe0 = getMaxHealth), clears the vehicle word and teleports to the
  nearest metatype-125 object. The car the player is seated in survives the rewind; a car the running script enabled
  is disabled otherwise. PlayerTest::stopDriving 0x304701 clears flags240 0x400 at the exit press, so a car left
  mid-exit is disabled while PlayerTest still holds its word. Vehicle::disable 0x310fa9 then sees PlayerTest::getVehicle
  == the car (0x310fd6): it stores the MiniMap's player, and without the seat bit calls CameraManager::enterMode(0,
  player, 0.3f, 0) (0x3110c0) and PlayerTest::setVehicle(NULL) (vt+0x10, 0x3110cc), so the vehicle word goes (with the
  seat bit: stopDriving(7, true), CHudManager::walking and CControlManager::exitCar(true)); LevelObject::disable
  (0x311064) then takes the car off the enabled lists, so it is no longer drawn. (OG-462 review: corrected; the worker's
  first text said the exit finishes on the live Vehicle.)
- **The opening (script 17).** A death: Respawn at the press, the rewind at the next update restarts script 17 at
  command 0 (the port's handoff: its MissionStart). A non-death failure (ProtectCar of a wrecked car with the player
  outside) takes the same rewind with no Respawn.
- **Script 33's race.** A race lost by the exit fails the Mission in the frame finishedStopDriving clears the vehicle
  word (OG-460), so at the rewind the player is on foot: Script::rewind resets the race, disables aLincoln_00 (33:8
  Enable) and the rival, and script 33 is back at 0 WaitCheckpoint (CheckpointMission_C3M1). The player stays where the
  exit left him. A race lost while seated (the rival finished first) keeps the Lincoln with the player in it. So the
  Lincoln does not survive the lost-race retry made by the exit.

Port:

- **The press** (presentImages' failure branch) is GSFailure::update's and its dtor's statements only.
  `CityPlayback::acknowledgeFailure(deltaMs, pressed)` takes the press (failureAcknowledged) and rewinds nothing; the
  branch runs endCutscene, for a death the Revive and `cityRespawnPlayer`, for a living player the camera's
  enterMode(2 / 0, 0.0 s), then CHudManager::show, ScriptManager resume, CControlManager::unlock and
  `cityPlayerTestStop` (PlayerTest::Stop: the walk, the held car's speed, _SetTarget(NULL, false)).
  `playback.missionFailure` stays set until the rewind, so nothing else of the world runs in the press frame (before,
  the rebuilt playback ran in the press frame).
- **The rewind** is `CityMissionHost::rewindRunningScripts` (RetailMissionManager::update calls it at the first
  ScriptManager::update with s_failure set, as 0x33f6a2): `rewindCityMissionAttempt` (CityPlayback::rewindFailedAttempt,
  then the per-site resets that used to run at the press) and Mission::idle. The opening's rewound MissionStart is a
  script command: it runs after that update's Mission::update (`rewoundMissionStart`, stepCityMission), not in the
  press frame.
- **rewindFailedAttempt.** In a scripted mission whose script enabled the car (`nextMissionVehicleActive`) the playback
  is not rebuilt: the player's pose, health, cash and paid missions stay, and the car stays only when
  `cityRewindPlayerSeatedInCar` (Script::rewind's test: car health > 0, the player's seat bit 0x400 and vehicle word on
  the CityPlayback car; without the player car clips its occupancy). It no longer resets the health (a living player's
  is untouched; a death's Respawn set it at the press). Otherwise the playback is still rebuilt from the opening
  handoff, the port's stand-in for the rewound opening script, but it now keeps the cash and the paid missions (no
  rewind statement stores them; before, the rebuild zeroed them, and a rebuild in a later mission then reactivated the
  post-LC checkpoint instead of the mission's entrance). `postLcVehicleActive` follows the kept car.
- **Respawn** (`cityRespawnPlayer`, the press of a dead player): EvPlayer(0x16, state 0xb) to the WantedLevelManager
  (the Play path's EvPlayer receiver), flags240 = 0, _SetTarget(NULL, false), WantedLevelManager +8 = 0 and
  _processWantedLevel, health = getMaxHealth, OG-458's vehicle branch and OG-456's ambient loop, CControlManager::unlock
  and Factions::init. +0x1a8 has no production field (no arrest: CityMissionHost::playerUnknown424 is false).
- **The door feed's early car-removed reset** (OG-460, retail_player.cpp) stays, reworded: the retry press no longer
  removes the car, but the rewind disables (the port removes) a script's car that the player is leaving, as
  Script::rewind does mid-exit; the original's Vehicle::disable clears the player's vehicle word (setVehicle(NULL)) and
  hides the car, the port's feed returns the player to foot at once. testDoorFeedCarRemovedDuringExit still covers it.
- **Respawn without the player car clips** (OG-462 review): the car's occupancy is the vehicle word, so
  `cityRespawnPlayer` clears it (setVehicle(NULL)); otherwise the next update's rewind kept a scripted mission's car
  for a player who died in it, where Script::rewind disables it (Respawn cleared flags240 and the word).

Both smokes also check that the press frame's skipped draw cleared GSFailure's drawn rectangle, title and prompt (the
OG-460 reviewer's r4). `--opening-retry-smoke-test` now checks the press frame and the rewind separately: at the press PlayerTest::Respawn's
health and wanted-level reset are done (a wanted level 2 staged on the failure screen, a labelled harness shortcut, is
0) and its vehicle branch ran, while the playback still holds the wrecked car and the player, the Mission is idle and
only 18 and 101 play; the next ScriptManager::update (a frame or two later) rebuilds the playback with the spy gauge
binding and runs the rewound MissionStart (Mission state 1, sound 14 joins 18 and 101).

`--lost-race-smoke-test` (matrix `33+lost`) now lowers the player's health by 100 on the frozen failure screen (a
labelled harness shortcut, restored after the checks, so a Respawn's getMaxHealth would show) and checks that the press
leaves the race, the Lincoln, the player's pose and health and the idle Mission alone, and that the rewind then disables the Lincoln (the player is on foot after the
exit), keeps the player's pose, health, cash and paid missions, and leaves script 33 at its entrance checkpoint with no
MissionStart; then no second failure in 24 s as before.

tests/city_collision_script.cpp `verifyRetryRewind`: the press without a rewind, a second press refused, the rewind
keeping or disabling the car by the seat test, the player, cash, paid missions and health kept, no second rewind, and
the opening rebuild keeping the cash and paid missions.

Open:

- PlayerTest::Respawn's metatype-125 teleport (0x304af2 / 0x304b7a), its weapon steps (Weapon::show, switchWeapon) and
  exitCar(true)'s camera: in the opening the next update's rebuild places the player and the rewound opening's camera
  owns the view. GSFailure::update's camera call after a death's Respawn is not run either; a living player's is. In a
  scripted mission (nextMissionVehicleActive, no rebuild) a dead player therefore stays where he died, with no camera
  call (OG-462 review: as before OG-462, which reset only the car and the health there).
- Frame order of the rewind frame: the original's GS3DStuff::update runs the GameObjectManager update (PlayerTest::Update
  0x2e08a4, the vehicle steps) before ScriptManager::update (0x2e0a46), so the objects take one step before the rewind;
  the port's presentImages runs stepCityMission (the rewind) before the playback's advance, so the world steps after it.
  No reachable smoke differs (the lost race's exit is already finished at the failure).
- Vehicle::disable's player branch for a car the player still holds (the MiniMap store, enterMode(0, player, 0.3f, 0),
  setVehicle(NULL) or the seated exit) is not ported; the port removes the car and the door feed resets.
- The failure cutscene scripts 0x5a / 0x5b / 0x5c started by the press, the despawn of +4 bit 7 objects and the
  MiniMap's player store are not run on the Play path.
- The opening (and missions 1..3 without nextMissionVehicleActive) still rebuild the playback, so a non-death opening
  retry moves the player back to the handoff instead of leaving him where he stood.
- The disabled car of a mid-exit rewind is removed rather than disabled (the door feed's reset returns the player to
  foot); the original's +372 dispatch after Vehicle::disable's setVehicle(NULL) is not verified.
- Which car a Play-path mission's script enabled is not tracked: rewindFailedAttempt treats the CityPlayback car of a
  nextMissionVehicleActive mission as the running script's action-active car.
- Other top-state changes (GSBlockingTutorial, shop menus) still do not skip the frame's draw; the no-clips seat and
  exit of scripted paths still do not play or stop 101 (OG-460's open items).

## OG-466: the retry's remaining statements on the default Play path

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in `port/build/reviews/OG-466/disasm/`):

- **Vehicle::disable 0x310fa9** (Vehicle vtable +0x78, Script::rewind's disable at 0x339afa). After
  LevelObject::isEnabled (0x310fb6) and the +344 bit-25 tagForKill (0x31107c): PlayerTest::GetPlayer()->vt+0x1c
  getVehicle == this (0x310fd6) branches to 0x311094, which stores the player in CHudManager +0x88 (the MiniMap) +0x44
  (0x3110a8), then:
  - with flags240 & 0x400 (0x3110ae) and Character vt+0xbc getVehicle (0x3110f0): stopDriving(7, true) (0x3110fc),
    Character vt+0xa0 setAnimation(165, 1.0, 0, 0, 0) (0x311114), CHudManager::walking (0x31111c),
    CControlManager::exitCar(true) (0x311128);
  - otherwise CameraManager::enterMode(0, player + 4, 0.3f, 0) (0x3110c0);
  - both then vt+0x10 PlayerTest::setVehicle(NULL) (0x3110cc; 0x301f01 stores the Character word and returns at
    0x301f16).

  Back at 0x310fd8, whoever held it: PlayerTest +0xc8 == this -> 0 (0x31108a); +0x108 (the lock target) == this ->
  Character vt+0xdc(0) and _SetTarget(NULL, true) (0x3110d0..0x3110e2); +0x170 (+368) == this -> 0 (0x311090);
  +0x138 (+312) == this -> 0 (0x311084). Then the car's own cleanup (sounds, target detection, repair, Stop, vt+0x80,
  vt+0xa0, +0x8c = 0, EventManager event 0x15, +0x158 = 0x800000) and LevelObject::disable (0x311064). +372 is not
  touched.
- **What follows with the NULL word.** PlayerTest::finishedStopDriving 0x301df9 is NULL-safe: Vehicle::mobilize only
  behind +0xc0 (0x301e58), setVehicle(NULL) returns at once. So +372 = 7 / 11 / 16 finish the exit, 8 / 10 / 15 wait on
  their animations, 2 / 4 / 13 do nothing. Cases 1 / 3 / 12 (+312) and 5 / 6 / 9 / 14 (the vehicle word) would
  dereference NULL. The original never meets those: GS3DStuff::update 0x2e078d runs PlayerTest::Update (0x2e08a4) before
  ScriptManager::update (0x2e0a46), so the rewind frame's object pass consumes a +372 = 6 / 9 that an exit press of the
  failure frame left (stopDriving runs after the dispatch) before rewindRunningScripts reaches Vehicle::disable.
- **The seat tests.** Script::rewind's keep test (0x339be0..0x339c32) reads Vehicle::isDead 0x307b71 (`ble`: +920 <= 0
  is dead) first, then getVehicle == the object, flags240 & 0x400 and Character vt+0xbc. GSFailure::update's camera test
  (0x2e21c4..0x2e21e2) is not the same test: flags240 & 0x400 (0x2e21ce) and Character vt+0xbc (0x2e21dc) only, then
  enterMode(2, getVehicle(), 0.0f, 0) (0x2e21fa), else enterMode(0, player, 0.0f, 0) (0x2e230c). A dead car under a
  seated player therefore gets the vehicle camera at the press and Vehicle::disable's seated branch at the rewind.
- **GSFailure::update's press after a death** (0x2e220c..0x2e2284): recordNbArrests for an arrest, the achievement 3/4
  gate and respawnFromBustedOrDie, the MiniMap store (0x2e2264), PlayerTest::Respawn (0x2e226a), the despawn loop over
  GameObjectManager::GetFirst(0) of objects with +4 bit 7 (0x2e2290: GameObjectManager::despawn 0x316579), then the
  camera selection at 0x2e21c4 that every press reaches. After Respawn flags240 is 0, so it is enterMode(0, player,
  0.0f, 0).
- **PlayerTest::Respawn's teleport** (0x304ac4..0x304b7a): GameObjectManager::getObjectList(2), first to last, the
  objects whose LevelObject::GetMetatype is 0x7d (125); the squared distance (dx*dx + dy*dy) + dz*dz from the player;
  the first object is taken, later ones only when strictly nearer (`__aeabi_fcmplt`); teleportTo(LevelObject*) 0x304895
  when one exists. Then vt+0x20 getWeapon, Weapon::show (0x304b88) and switchWeapon(true) (0x304b90; switchWeapon's
  unarmed branch is CHudManager::switchWeapon(0), retailPlayerSwitchWeapon).
- **The failure cutscene scripts** (0x2e2168..0x2e22f6): unless findScript(17)->getState() == 2, the press starts at
  most one of three once-only scripts with setState(2, -1): 0x5b for a dead player (static byte GOT 0x34cc), else 0x5a
  for an arrested one (GOT 0x465c), else 0x5c (GOT 0x125c) unconditionally, and sets that byte.
- **PlayerTest::Stop 0x301a3d**: Character::Stop (0x301a42), vt+0x70 Vehicle::Stop of the +0xc0 word (0x301a4a /
  0x301a52), the body velocity +0x40/+0x44/+0x48 = 0, _SetTarget(NULL, false) (0x301a68).

Port:

- **Fixtures for the OG-462 survivors.** The two retry tests are now unit code in city_view.cpp:
  `cityRewindKeepsPlayerCar` (Script::rewind's keep test, behind vulkan.cpp's `cityRewindPlayerSeatedInCar`) and
  `CityPlayback::failureScreenDestroyed` (GSFailure::dtor's CControlManager::unlock then PlayerTest::Stop:
  `playerTestStop`, `clearPlayerTarget`). The CityRender part of Stop's _SetTarget (the payphone lock, the camera from
  mode 1) is `cityPlayerClearTargetScene`. tests/city_collision_script.cpp `verifyRetrySeatTest` and
  `verifyFailureScreenStop` kill the review's m3 (no Stop in the dtor) and m6 (the seat test ignores the car's health).
- **Vehicle::disable's player branch** is `RetailPlayer::vehicleDisabled` (retail_player.cpp), run by
  `cityVehicleDisablePlayer` from `rewindCityMissionAttempt` before rewindFailedAttempt drops the car of a
  nextMissionVehicleActive mission that fails the keep test. It returns whether the caller owes enterMode(0, player,
  0.3f, 0) (the port calls it after setVehicle(NULL), not before; neither reads the other). The seated branch's
  stopDriving(7) leaves the seat through Vehicle::stopDriving at once, as teleportTo's does (CityPlayerCarHost
  `teleporting`). +0xc8 has no port field, and the port's lock targets are never cars (the +0x108 branch). The MiniMap
  store is equivalent: CityRender derives the MiniMap's followed object each frame from the occupancy (OG-124), and after
  the branch the player is on foot. Without the player car clips the occupancy is the word: the seated branch clears it
  with exitCar(true)'s camera (enterMode(0, player, 0.3f, 0)).
- **The door feed's early reset (OG-460) is narrowed, not removed.** It now runs only when the +372 dispatch would read
  the removed car: the vehicle word still set (the opening's rebuild runs no Vehicle::disable), or cases 1 / 3 / 12 /
  5 / 6 / 9 / 14. Every other state is dispatched as the original's next PlayerTest::Update does, so a seated disable
  (+372 = 7, the feed still seated) finishes through finishedStopDriving (touch inputs, exitCar, unlock,
  setVehicle(NULL)) instead of the reset. The remaining reset is kept because the port rewinds before the frame's
  object pass (Open, below): a +372 = 6 left by the failure frame's exit press can wait at the rewind with the NULL
  word, and case 6 would immobilize NULL (tests/retail_player.cpp `testVehicleDisabled`: mutation g3, case 6 left out
  of the reset, dereferences NULL; g2, no reset, acts on the removed car in testDoorFeedCarRemovedDuringExit).
- **The press's camera after a death.** The camera selection now runs on every press, after the death branch, with
  GSFailure's own test (`cityFailureCameraSeated`: no isDead, no car identity); after Respawn it is enterMode(0, player,
  0.0f, 0), in the opening and in a scripted mission. Respawn's exitCar(true) restoreWalkingCamera (enterMode(0,
  player, 0.3f, 0)) runs in its vehicle branch (CityPlayerCarHost::exitCar; without the clips the same call), and the
  press's enterMode replaces it in the same frame. Before, a living player's camera used Script::rewind's keep test, so
  a dead car under a seated player got the on-foot camera.
- **Weapon steps.** CityRender has no production player weapon (the player fights with Fists only), so Weapon::show
  and switchWeapon(true)'s CHudManager::switchWeapon(0) select what is already selected. The host's showWeapon is a
  presentation no-op (CityPlayerCarHost::showWeapon).

`--opening-retry-smoke-test` adds one line and one check: the press after the death moves the camera from mode 2 (the
driver's) to mode 0 on the player with a 0 s transition (exitCar's 0.3 s one is replaced in the same frame). `--lost-race-smoke-test` (33+lost) is unchanged: the player is on foot at the press
and at the rewind, so the camera is mode 0 either way and Vehicle::disable's player branch is not taken. (Review:
the retry smoke also stages a walk on the failure screen and checks after the press that GSFailure::dtor's unlock and
PlayerTest::Stop ran: no walk, no lock, no lock target. Respawn does not end the walk, so the check covers the dtor's
failureScreenDestroyed call, which no smoke checked before. The check prints nothing.)

tests/retail_player.cpp `testVehicleDisabled`: mid-exit (+372 = 7: only setVehicle(NULL), the camera owed, then case 7's
finishedStopDriving with the NULL word and no call on the car), seated in a dead car (stopDriving(7), setAnimation(165),
walking, exitCar(true), setVehicle(NULL) in that order, then finishedStopDriving), +372 = 6 (the reset, no call on the
car), and a car the player does not hold (only +312 / +368 naming it cleared). tests/city_collision_script.cpp
`verifyRetrySeatTest` (the keep test with and without the clips, health 1 / 0 / -25, each condition alone; the camera
test reading neither isDead nor the pose) and `verifyFailureScreenStop`.

Open:

- PlayerTest::Respawn's metatype-125 teleport on CityRender. RetailPlayerObject::respawn (world session) ports it over
  GameObjectManager list 2; CityRender has no list-2 objects with metatypes and positions, nor a LevelObject teleport
  target for them, so in a scripted mission a dead player still respawns where he died. In the opening the next
  update's rebuild places him. No smoke dies in a scripted mission.
- The despawn of +4 bit 7 objects after a Respawn (0x2e2290) touches the ambient spawns (OG-463's traffic area) and is
  not run.
- The failure cutscene scripts 0x5a / 0x5b / 0x5c: production has no ScriptManager script table for them (the mission
  host's scriptState 17 / 90 / 91 are unbound), so the once-only scripts do not start.
- Which car the running script enabled is still not tracked: rewindFailedAttempt and the player branch treat the
  CityPlayback car of any nextMissionVehicleActive mission as the running script's action-active car. Each mission's
  Enable command and the script that issued it would have to be bound per site (bindMissionVehicle).
- The opening and missions 1..3 without nextMissionVehicleActive still rebuild the playback on retry. The opening is a
  CityPlayback timeline, not a rewound Script, so there is no command-0 restart to stand on; a non-death opening retry
  still moves the player back to the handoff.
- The rewind frame's order: the port runs the rewind (stepCityMission) before the frame's object pass (the playback's
  drive, the door feed, the vehicles), the original after it (0x2e08a4 before 0x2e0a46). The object pass is spread over
  presentImages after the mission sites, so it is not a local reorder. It is what keeps the narrowed door-feed reset.

## OG-468: the rewind after the frame's object pass, and PlayerTest::Respawn's teleport

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in `port/build/reviews/OG-468/disasm/`):

- **GS3DStuff::update 0x2e078d**, in order: Vehicle::initializeDriver of a pending driver (0x2e07ba);
  SceneNodeManager::update (0x2e07d6); the timer's dt; SpawnPoint::UpdateSpawnCenters (0x2e07fe); GameObjectManager
  list 1, each vt+0x6c Update(dt) (0x2e080c..0x2e0824); the static vehicle and item vectors cleared; list 0 with
  checkForDespawn (0x2e0880 / 0x2e0894), each visible object either pushed to the vehicle vector (s_type 3) or updated
  (vt+0x6c), +4 bit 3 pushed to the item vector (0x2e0b18..0x2e0b8e); **PlayerTest::Update (0x2e08a4)**; the vehicles'
  vt+0x6c Update(dt) (0x2e08f0); the fixed-step loop on +0x60 (min(dt, 250) / 1000, steps of 1/60 = 0x3c888889):
  Vehicle::UpdatePhysic (0x2e093c), b2World::Step(1/60, 10) (0x2e095a), Vehicle::stepPhysic (0x2e0976); the player
  body's +0x40 / +0x44 = 0 (0x2e09c4); PlayerTest::UpdateSceneNode when not seated (0x2e0ad2); Vehicle::step
  (0x2e09fc); checkVehicleProximity when not seated and +0x174 == 0 (0x2e0c00); checkPickableProximity (0x2e0a3c);
  **ScriptManager::update (0x2e0a46)**; CameraManager::update (0x2e0a5a); the singleton's vt+0xc(dt) (0x2e0a76);
  TrailMgr::Update (0x2e0a7e); updateVisibility (0x2e0a8e); EventManager::attach once (0x2e0ab0).
- **PlayerTest::Update 0x304ec9**: CControlManager::update (0x304fc2), the +372 dispatch (updateCarInteraction
  0x3054b2, or finishedStopDriving 0x30549e through 0x30535e), then updateAnim (0x30539a), whose switchAnim stores
  the next +372 (3 / 5 during an entry, 11 at an exit's end). A value updateAnim stores is dispatched by the next frame.
- **The press arrives outside the frame**: nativeOnTouch 0x2d13a1 -> appOnTouch 0x2d2511 is its own JNI entry, not
  nativeRender's Application::Update (Application::_Update 0x2d4a01: the updatables, then the StateMachine). An exit
  press's stopDriving(6) (or 9 above 18 speed, 0x304701) is therefore dispatched by the next frame's PlayerTest::Update
  before that frame's ScriptManager::update.
- **The rewind frame.** GSFailure's press pops it (0x2e2206); the next GS3DStuff::update runs the object pass first and
  ScriptManager::update's rewindRunningScripts (0x33ec05) last, so Vehicle::disable (Script::rewind 0x339afa) clears
  the vehicle word, +312 and +368 after that frame's dispatch.
- **updateCarInteraction with the cleared words**: case 3 reads +312 (cleared by Vehicle::disable at 0x311084); case 5
  calls CControlManager::enterCar (0x304282, PlayerTest::startDriving with +312) and Vehicle::setDriver on the vehicle
  word (0x3042c8). The original dereferences NULL in both when updateAnim stored 3 / 5 in the rewind frame.
- **PlayerTest::Respawn's teleport** (0x304ac4..0x304b7a, disasm/respawn_teleport.txt): getObjectList(2) (0x304ace),
  GetFirst, each LevelObject::GetMetatype (0x304aee) compared with 0x7d; the player's vt+0x30 GetPosition and the
  object's; (dx * dx + dy * dy) + dz * dz in floats; the first object taken (r10 == 0, 0x304b58), a later one only when
  `__aeabi_fcmplt` (0x304b5e); teleportTo (0x304b7a) when one was found, after the vehicle branch and before
  Weapon::show (0x304b88). teleportTo 0x304895 ends with the target's GetRotation (vt+0x34) into the scene node
  (0x3048fa..0x304900), SetPosition (vt+0x40, 0x304916) and PhysicAttributes::Init(GetMatID, GetTriID, GetPosition)
  (0x304944).
- **Level data.** metatypes.gmap gives "Respawn" metatype 125. The cityparts districts hold eight of them, all type-10
  markers with objectFields [3, 2, 400, -1] (list 2): santa_monica Respawn_00 (-46599, -30971, 682) and Respawn_01
  (-25132, -26798, -10) yaw 40, suburbs Respawn_00 (860, -17404, 116) yaw 80 and Respawn_01 (16004, -39990, 110)
  yaw -90, harbor Respawn_00 (54641, 7874, 67) yaw 180 and Respawn_01 (39531, -21234, -1392), downtown Respawn_00
  (-28374, -1378, 1358) yaw 166, prison Respawn_Prison01 (187409, 8958, 9) yaw -90. GS3DStuff::load step 5 loads the
  districts in index order and LevelObject::Load appends each object to list objectFields[1], so that is list 2's order.

Port:

- **The rewind's ScriptManager::update after the object pass.** presentImages' frame is not GS3DStuff::update's order:
  its stepCityMission (Mission::update and, with it, the rewind) runs before the titleEnded block, the fade timers, the
  pending cinematics and the walking block, and the object pass (the playback's walk and drive, the car entry, the door
  feed with PlayerTest::Update, the fight) sits inside the walking block, before the script sites. Moving
  stepCityMission after the object pass for every frame is not faithful: the sections between would then precede
  Mission::update although they are ScriptManager::update's own script statements (the title's end, the fades, the
  cinematic starts). Only the frame that rewinds moves: `CityPlayback::rewindPending` (the failure is acknowledged, its
  rewind has not run) defers that frame's stepCityMission to `stepDeferredCityMission`, run once, right after the object
  pass (before vanProtectionScript and the other script sites), or, in a frame without the object pass (a cinematic, a
  fade, the walking gate closed), after the frame's other world steps. The failure branch is skipped while the rewind
  is pending (GSFailure is gone), and the walking gate admits a failure whose rewind is pending (the original's object
  pass runs). After the deferred rewind the frame's edges (walking, occupied, the checkpoint reached, the achievements'
  previous maxima) are measured again, so the script sites below see the rewound attempt, as they did when the rewind
  ran first. The mission clock steps in fixed ticks, so a pending rewind can last more than one render frame; each such
  frame runs the object pass on the respawned player and tries the step again. Every other frame is unchanged.
- **Moved outputs.** In the rewind frame the object pass now runs on the pre-rewind state (the respawned player, the
  failed car) instead of the rebuilt or rewound one, then the rewind. The smokes' printed values do not change (the
  retry smoke's and the lost-race smoke's lines and digests are the same); each adds one line and a check that the
  rewind ran after its frame's object pass (`CityRender::rewindAfterObjectPass`). The spawn call (updateCitySpawns,
  OG-469's area) is not moved.
- **The car's occupancy in Respawn's vehicle branch.** With the clips, the branch cleared the native word but left the
  CityPlayback car occupied; before, nothing read it between the press and the rewind. Now the rewind frame's object
  pass does: the door feed would observe a seat with the feed on foot and replay an entry on the dead player's car, and
  teleportTo's CHudManager::walking refuses an occupied car. The occupancy goes with the word, as without the clips.
- **The door feed's reset (OG-460 / OG-466) keeps cases 1 / 3 / 12 / 5 / 6 / 9 and the set vehicle word, and drops 14.**
  A +372 an earlier frame left is now dispatched on the live car before the rewind (+372 = 6 becomes 8, whose animation
  test reads no car). What stays reachable is set after the rewind frame's dispatch: updateAnim's 3 / 5 (the original
  dereferences NULL at its next dispatch; the port resets, a checked adaptation), +312 for 1 / 12, and the port feed's
  exit step, which runs after the dispatch where the original press precedes the frame (6 / 9). Case 14 is set only by
  Character's stopDriving(14) (an NPC pulling the driver out), which no production path runs; a removed car there now
  reaches case 14's require and throws RetailPlayerNullDereference instead of a silent reset.
- **PlayerTest::Respawn's teleport.** `loadCityRespawnTargets` (city_assets.cpp) reads the cityparts districts in index
  order and keeps the records linked into list 2 (objectFields[1] == 2, SpawnPoints never linked) whose metatype is 125,
  as MoveTo-style teleport targets (position, rotation in degrees, Marker +72 / +76 through cityTransformationTriangle);
  a metatype-125 object that is not a Transformation throws. CityRender::respawnTargets holds them from the world load.
  `cityNearestRespawnTarget` (city_view.cpp) is the selection. cityRespawnPlayer runs teleportTo after the vehicle
  branch and before controlUnlock: with the clips the door feed's teleport (`teleportCityPlayerTo`, split out of
  teleportCityPlayer without ScriptManager::moveObject's second PhysicAttributes::Init), without them teleportTo's three
  pose statements on the production host (ResetPlayerTest's animation and walking have no host there). In the opening
  the next update's rebuild still places the player at the handoff; in a scripted mission the player now respawns at
  the nearest marker instead of where he died.

`--opening-retry-smoke-test` adds two lines: the teleport from where the driver died, (-43691, -32937, 555.184), to list-2
object 0, santa_monica Respawn_00 (-46599, -30971, 682), checked against cityNearestRespawnTarget; and the rewind after
the object pass. `--lost-race-smoke-test` (33+lost) adds the rewind line.

Tests: tests/retail_player.cpp `testRewindAfterObjectPass` (+372 = 6 dispatched on the live car in the rewind frame,
then case 8 with no car call; +372 = 5 from switchAnim after the dispatch still reset; 14 with a removed car throws).
tests/city_collision_script.cpp `verifyRespawnNearest` (empty list, first of equal distances, strictly nearer later
object, the z term). tests/city_collision_assets.cpp `verifyRetailRespawnTargets` (the eight retail targets in list
order with their poses and heightmap references, and two selections). Mutations (logs/mutations.log in the review):
the reset without `entered` dereferences NULL in startDriving; the reset with 14 fails the require test; `<=` and a
selection without the z term fail verifyRespawnNearest; dropping the list-2 test is equivalent on the retail data (all
eight metatype-125 objects are in list 2) and survives; the deferral off (stepCityMission first) fails the retry
smoke's order check; Respawn without the occupancy clear fails the retry smoke (CHudManager::walking with the native
car occupied).

Open:

- The failure cutscene scripts 0x5a / 0x5b / 0x5c: still no production ScriptManager script table for them (the mission
  host's scriptState 17 / 90 / 91 are unbound), so the once-only scripts do not start.
- The despawn of +4 bit 7 objects after a Respawn (0x2e2290) is GameObjectManager::despawn over the ambient spawns,
  OG-469's area; not run.
- Which car each running script enabled is still not tracked (the CityPlayback car of any nextMissionVehicleActive
  mission stands in). Each mission's Enable command would have to be bound to the script that issued it.
- The opening still rebuilds its playback on retry (a CityPlayback timeline, not a rewound Script).
- Without the clips, Respawn's teleport runs only teleportTo's pose statements (no native PlayerTest for
  ResetPlayerTest and CHudManager::walking). No smoke runs without the clips.
- The door feed's exit step still follows the dispatch (the press's position in the frame), so 6 / 9 keep the reset.

## OG-430: ScriptManager::rewindRunningScripts over the route scripts' states

The original (ARM, `llvm-objdump --mcpu=arm1136jf-s`):
- `ScriptManager::update` 0x33f511 calls `rewindRunningScripts` 0x33ec05 at 0x33f6a2 while `s_failure` is set,
  clears it (0x33f6a8), then runs `Mission::update` and the scripts.
- `rewindRunningScripts` stores 0xfffffc19 (-999) in `s_fadeTime` and `s_fadeIntensity` (0x33ec16, 0x33ec1c). It
  reads PlayerTest +0x1ac, the player's context (0x33ec28). Then, for each script in ScriptManager +0 order (count
  +8) whose +0x38 equals that context (0x33ec46):
  - `getState` 2 (running): `Script::rewind` 0x3399f1, then `setState(0, -1)` when `getParent` is set
    (0x33ec88..0x33eca4).
  - 1 (frozen) or 3 (waiting for a child): `Script::rewind`, then `setState(2, -1)` (0x33ec70..0x33ec80).
  - 0: nothing.
  It ends with `Mission::idle` 0x3365a5 (0x33ec66).
- `Script::rewind` 0x3399f1 undoes the script's action objects and restarts the script at command 0. The cinematic
  action is handled at 0x339b4c..0x339b9a: `ScriptManager::setState` 3 or 6 (0x339b4e / 0x339bdc),
  `setSceneCamera(0)`, `enterMode` to the player (mode 2 on the player's enabled vehicle, 0x339c38..0x339c52) and
  `setTouchScreenInputs(true)`. Nothing in the rewind stores the player's position, cash, wanted level, vehicles
  or timers.
- `reachRunningCommand` 0x33d271 copies the state-2 scripts into a `new[]` array (0x33d282..0x33d2b6), calls
  `Script::nextCommand(command)` 0x33ce19 on each, then frees the array.
- The retail session already ran both in `RetailScriptVm`. The cheat page's Restart Mission (case 6) and
  `reachRunningCommand(3)` (case 5) bind them (OG-481). The per-script step is now
  `retailRewindRunningScriptStep`, which `RetailScriptVm` and the new `RetailScriptStateTable` both use.

CityRender runs no ScriptManager for the route's scripts. Its rewind used to choose the restarted mission entrance
from the paid flags and `script32Unlocked`. That ladder was wrong in two places. After script 36's closing
(`openingMissionsPaid[12]`) it brought back script 36's C3M2 wait, but the running scripts are 37 and 43. In
script 32's own cinematic (after its wait triggered) it selected script 20's wait, but script 32 is still running.
Now:
- `CityRender::routeScripts` (`RetailScriptStateTable`) keeps the route scripts' states:
  - each closing's UnlockScript is `unlockRouteScript` / `handOffRouteScripts`, with the Script::finalize of the
    closing script;
  - script 33's closing unlocks 36 and its parallel 43;
  - the opening unlocks 18;
  - `restoreOpeningCheckpoint` follows LoadAndApply: resetGame clears the table, then setState(2) for each saved
    script (the handoff script, plus 43 after script 33).
- `rewindCityMissionAttempt` runs the shared script loop. The branches that used the ladder restart each rewound
  running script at its command 0 (`activateRewoundRouteScripts`).
- `cityRouteScriptEntranceWait` (city_assets) maps a script id, as the route's UnlockScript commands name it, to the
  entrance WaitCheckpoint read from that script's first commands. Script 32's wait is command 1, after its
  MissionObjective, which `script32Unlocked` stands for. Scripts 37 and 43 keep only their markers, because
  CityRender runs none of their commands, exactly as after a Continue from the post-script-36 save. Any other id
  throws.
- A rewind while a mission cinematic is still playing throws. Script::rewind's cinematic action has no CityRender
  statement.

Tests (retail_script_vm_test), none of which need the matrix:
- `testRewindStep`: every state, with and without a parent.
- `testRewindStates`: the VM over a waiting parent, its running child, a frozen script and another context.
- `testRouteScriptStates`: the whole hand-off sequence, script 32 in its cinematic, 36 with 43 (also frozen),
  after 37's unlock, another context, and resetGame.
- `testRouteScriptEntrances`: every route entrance, 37/43 marker-only, unknown ids, and an unread wait.

Deviations and open items:
- Only top-level scripts are tracked. A PlayScript child's parent waits in state 3 and ends rewound in state 2, the
  same as a running script.
- Review: script 29's closing also runs UnlockScript(21) (164 UnlockScript(30), 165 UnlockScript(21), the Michelle
  race chain 21..24), which the table does not track, as script 43's later chain (34, 35) is not: CityRender runs and
  draws neither, and the post-script-29 save writes only script 30. A rewound race script would restart at its
  CheckpointRaceStart wait in the original.
- Review: `Script::finalize` 0x339c81 of a top-level script also runs `ScriptManager::saveGame` (0x339caa); the
  closings' `saveOpeningCheckpoint` stands for it, as before.
- MissionStart's freeze of 43 is not modelled. A frozen and a running 43 both end running at command 0.
- **Open: Script::rewind's cinematic action during a playing mission cinematic throws instead of returning the
  camera.** No current failure source reaches it: script 32's cinematic has no damage.
  Review: this is not structurally excluded. The throw covers every mission cinematic of the post-LC route, and
  stepCityMission (Mission::update and its failure conditions) is not gated on a playing cinematic; no smoke or
  matrix case reaches it. Porting the action needs CityRender's cinematic teardown, not only the camera calls.
- **Open: no smoke reaches either corrected case.** No failure source exists after script 36's closing, and
  script 32's cinematic has none. Both are covered by the unit tests.
- The opening's own stages (script 18 before the LC title, the loco guard, the post-LC drive) keep their per-stage
  restarts (OG-462). The loco guard branch now restarts the running route script.

## OG-471: GSFailure's despawn after Respawn, its failure cutscene start, and script 17 in the script table

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in `port/build/reviews/OG-471/arm/`):

- **The +4 bit 7 setters.** Every `orrs` of a constant with bit 7 into a LevelObject +4 word in the library (a scan of
  the whole disassembly, `arm/bit7_setters.txt`): LevelObject::OnSpawn 0x317818 (`+4 |= 0x81`, 0x31781a; vt+0x18, run
  by SpawnPoint::spawn 0x3067d5 on every SpawnPoint object it hands out), Character::switchMoveAnimation 0x2f69c4 (the
  car an NPC got seated in when the car has no name, +0x1c NULL), SideMission::stop 0x346ff8 and
  TaxiSideMission::dropOff 0x347f66. LevelObject::OnDespawn 0x31780c clears only bit 0. LevelObject::enable 0x316f55
  (a script Enable) stores `+4 |= 3`. So bit 7 marks a spawned object: on CityRender's path the SpawnPoint traffic
  cars and pedestrians (and a SpawnPoint car bound as the player's car); the fight NPCs, the payphone attacker and the
  released production car are script-enabled level objects without it, and CityRender runs no side mission and seats
  no NPC in an unnamed car.
- **GSFailure::update's despawn** (0x2e226e..0x2e229a), after PlayerTest::Respawn (0x2e226a) in a death's (or an
  arrest's) branch: GameObjectManager::GetFirst(0) (0x2e227a); for each object its next (+0xc, 0x2e228e) is read first,
  then `lsls #0x18` of +4 (0x2e2290) and GameObjectManager::despawn 0x316579 (0x2e2296) when bit 7 is set. despawn
  clears a matching Lock target, raises EvNPCDespawn for an NPC or a Vehicle, disables a named object, and for an
  unnamed one runs OnDespawn, then SpawnPoint::releaseSpawnObject and Remove (s_type 5 / 3) or RemoveAndDestroy.
- **The failure cutscene start** (0x2e2168..0x2e22f6), right after SoundManager::endCutscene (0x2e2164): unless
  findScript(17)->getState() == 2 (0x2e216c..0x2e2178), the first unseen of three static bytes selects one script for
  Script::setState(2, -1) 0x33922d (0x2e22c4..0x2e22ce) and the byte is set (0x2e22d4): s_bCutsceneDie (0x2e2180) with
  isDead (vt+0x54, 0x2e22b4) gives 0x5b (91); s_bCutsceneBusted (0x2e218e) with +0x1a8 (0x2e22e0) gives 0x5a (90);
  s_bCutsceneMissionFailed (0x2e219c) gives 0x5c (92) unconditionally. Each byte is read before its player test.
- **The scripts** (allscripts.gmap): 91 is CinematicStart (15), Dialog(0, 2, 0x305c) and CinematicEnd (16); 90 is
  CinematicStart, Dialog(0, 2, 0x3060), CinematicEnd and Wait(0); 92 is Wait(0). Each is top level, so its
  Script::finalize runs ScriptManager::saveGame. Revive::update 0x338c41 waits while 90 (busted) or 91 (dead) is in
  state 2, and takes state 4 (PlayerTest::setCash(0)) while 17 is.
- **Script 17's span.** New Game's resetGame starts script 94 (its first command is opcode 4), whose last command is
  UnlockScript(17). Script 17's last commands are PlayScript(84) (149), 150, MissionOver (151) and UnlockScript(18)
  (152); its end finalizes it in the same update. During PlayScript(84) at 26 and 149 script 17 waits for its child
  (state 3).
- **ScriptManager::isInCinematic at the press.** ScriptManager::update's failure block calls ScriptManager::setState(0)
  0x33f1ed (0x33f5f0) before it pushes GSFailure, and isInCinematic 0x33d04d reads that +0x10. Nothing sets it while
  GSFailure is on top, so PlayerTest::Respawn's teleportTo sees false (and reads it only in the seated branch, which
  Respawn's flags240 = 0 skips).

Port:

- **The despawn after Respawn.** `cityFailureDespawnObjects` (city_view) is the loop over list 0 in Add order with
  `cityListZeroObjectSpawned` (bit 7 is OnSpawn's: the SpawnPoint slots). `despawnCityFailureSpawnedObjects`
  (vulkan.cpp) runs it on the press after `cityRespawnPlayer`, over the occupied SpawnPoint slots and the fight NPCs
  (CityPlayback::fightNpcObjects), and despawns each through `despawnCitySpawnSlot`, which the list-0 walk's
  checkForDespawn and forceDespawn despawns now share (the code was the walk's lambda). The Lock target clear and
  EvNPCDespawn have no CityRender receiver, as in the walk.
- **Script 17 in the production table.** The startup's handoff (script 94's UnlockScript(17)) is
  `handOffRouteScripts(17)`, so script 17 is running in `CityRender::routeScripts` until the payphone handoff's
  `activateNextMissionCheckpoint` finalizes it and unlocks 18. A Continue clears the table as before (LoadAndApply's
  resetGame), so 17 is not running after it. The rewind loop now also rewinds 17 in the opening; it stays running (no
  parent), and the opening branch does not read the rewound list. The PlayScript(84) child phases are not tracked
  (17 stays in state 2 there; no failure source runs during those fades).
- **Revive's script states** (`CityReviveHost::scriptState`) read the table: a death in the opening takes Revive state
  4 (`setCash(0)`) instead of the penalty animations of state 3.
- **The failure cutscene start** is one body, `retailGSFailureStartCutscene` (retail_gs_failure.h), for
  RetailGSFailure::update and the City press (`CityFailureCutsceneStartHost`: the table's script 17,
  `CityRender::failureCutscenes` for the three bytes, playerDeathFailure for isDead, no arrest). In the opening script
  17 is running and nothing starts. After the opening the press selects 91 for a death and 92 for a living player,
  and sets the byte.
- **Respawn's teleport** passes false for teleportTo's cinematic flag (ScriptManager::setState(0) at 0x33f5f0).

Moved outputs (each value comes only from this change; see the review folder's `logs/`):

- `--opening-retry-smoke-test`: two added OG-471 lines (script 17 running at the press, no cutscene script, 0
  SpawnPoint objects despawned: none spawns before the payphone gameplay; Revive states `4`, cash 0). The unbound
  callee list loses `CHudManager::switchWeapon 0x3238ad x1`, `Script 17 state x1` and `Script 91 state x1`, and
  `WeaponManager::lockAllWeapons 0x3319a1` goes from x2 to x1: Revive state 4 runs only the closing lockAllWeapons and
  clearContextArmor. Everything else, the 207 cm walk included, is unchanged.
- Matrix: cp36 adds one line (script 36's death press selected script 91 and despawned 5 SpawnPoint objects, 0
  left) and cp33_lost one line (the lost race's press selected script 92, no Respawn, no despawn). No other line of
  the 15 cases moves, cp31's Randomizer and lrand48 included: after the Respawn teleport to the marker every despawned
  object was beyond its outer centre, and no lrand48 draw falls between the press and the next frame-start walk.
- Evidence: a diagnostic toggle (Revive's states answered 0, no cutscene start, no despawn) restores the base retry
  smoke and orch b158's cp36 and cp33_lost exactly (OG-471 lines aside); three identical runs of each moved case.

Tests: tests/city_collision_script.cpp `verifyFailureDespawnObjects` (Add order with equal sequences, only the bit-7
kind, the kind table); tests/city_collision_assets.cpp `verifyRetailRespawnTargets` adds a synthetic district (heap
fixture over the retail metatypes catalogue) with a list-1 Respawn, a type-9 SpawnPoint named Respawn, a list-2
object of another metatype and one list-2 Respawn: only the last is a target. RetailGSFailure::update's oracle test
(retail_gs_failure) covers the shared cutscene start. Mutations: the loader without the list-2 test (OG-468's
surviving r3) and without the SpawnPoint skip fail the fixture; the despawn without the Add-order sort or with every
kind fail verifyFailureDespawnObjects; the cutscene start gated on state 3 instead of 2, or without the death byte's
store, fail retail_gs_failure.

Open:

- ~~**The failure cutscene scripts 90 / 91 / 92 are selected but not run.**~~ Done in OG-491: they run in
  `CityRender::failureCutsceneScripts` through the Script VM, with ScriptManager +16, the bars, the slot-2 Dialog
  hosts and ScriptManager::saveGame (section "OG-491").
- ~~**The checkpoint save carries no blocks 9..11**~~ (the cutscene bytes). Done in OG-492: saveOpeningCheckpoint
  writes blocks 7 and 9..11 in SampleAndSave 0x344821's places and restoreOpeningCheckpoint restores them
  (SAVES.md, "Checkpoint blocks (OG-492)"). Blocks 6, 18 and 19 stay unwritten: no CityRender setter.
- **No smoke runs Respawn without the player car clips.** Every car the retail data binds has its clips
  (bindCityVehiclePlayerClips), so the no-clips teleport (teleportTo's three pose statements) is reachable only with
  other game data; a smoke would need a harness shortcut that drops CityOpening::vehicleCharacterClips, which also
  changes the entry and exit the retry smoke runs.
- **Which car each running script enabled is still not tracked.** rewindFailedAttempt and Vehicle::disable's player
  branch treat the CityPlayback car of any nextMissionVehicleActive mission as the running script's action-active
  car; each Enable site (bindMissionVehicle) would have to record the script that issued it.
- **The opening still rebuilds its playback on retry.** The opening is a CityPlayback timeline, not a script run by
  a VM, so there is no command-0 restart to stand on; script 17 now has a table entry, but its commands are not
  executed from it.

## OG-491: the failure cutscene scripts 90 / 91 / 92 on CityRender

Original (llvm-objdump `--mcpu=arm1136jf-s`, names from functions.tsv; listings in `port/build/reviews/OG-491/arm/`):

- **The start** is OG-471's: GSFailure::update's press calls Script::setState(2, -1) 0x33922d (0x2e22ce) on 91 for a
  dead player, 90 for an arrested one, else 92, once each (the three GSFailure statics).
- **The run** is ScriptManager::update 0x33f511's script loop (0x33f6b8..0x33f6dc, under `if (!s_failure)`), which
  follows the failure block's rewind in the same update and precedes Revive::update (0x33f9c6). Before the failure
  test, in a cinematic (isInCinematic 0x33d04d: +16 in 1..6), it calls setInCutscene, the skip button's update and
  checkScreenPress 0x33f4c9 (+24 = whole-screen press, then TouchScreenBase::clear), then the bar switch
  (0x33f91c..0x33f9a0): State1 SetAnim(+88, 0) and State2 once IsAnimOver; State3 SetAnim(+84, 0) and State0 once
  over; 4 -> 5; 6 -> 0; State2 re-selects +88 over another bar animation; Update while not over.
- **The commands.** 91 is CinematicStart (15, 0x33b614), Dialog(0, 2, 0x305c) (56, 0x33ad44) and CinematicEnd (16,
  0x33b3e6); 90 is CinematicStart, Dialog(0, 2, 0x3060), CinematicEnd and Wait(0) (57, 0x33ad06); 92 is Wait(0).
  CinematicStart outside a cinematic: MenuManager::popTo(Tutorial), setState(1) (2 when skipping), the cinematic
  action; it returns once +16 is 2. Dialog's first call: setText(2, id, &layout), +88 / +84 = 0 / 1, or 7 / 8 when
  `screen height - layout < MenuManager +416`, the +0x38 character animation SetAnim(number 2), +40 = number 1 (0:
  wait for a press), showDialogArrow; then the +40 countdown; then on `!+44 || +24` setText(2, -1), hideDialogArrow,
  SetAnim(-1), +88 / +84 = 0 / 1. CinematicEnd at State2: setState(3) (and 0 when skipping), flags240 &= ~0x8000,
  Vehicle::startDriving of a seated player's car; it returns once +16 is 0.
- **ScriptManager::setState 0x33f1ed** (`arm/scriptmanager_setstate.txt`): unchanged returns. State0: CHudManager::show,
  touch inputs on, the player's setNextAnimation(-1), CControlManager::unlock. State4: bIsInCutscene, bars word -1,
  then State1: bIsInCutscene, CHudManager::hide, showSkipButton, _SetTarget(player, 0, false), Character::goToIdle,
  touch inputs off, updateUpVector(0), CControlManager::lock, WantedLevelManager store / reset / lock(0),
  GS3DStuff::forceDespawn(3) and (5), and the PlayerTest +0x13c last-used car's relocation. State3 / 6: hideSkipButton,
  a skipped cutscene's resumeBlockingCommands, WantedLevelManager unlock / restore, PlayerTest +0x179 = 0,
  bIsInCutscene = 0.
- **GS3DStuff::forceDespawn(int) 0x2dc395** (`arm/gs3d_forcedespawn_type.txt`): list 0, objects with `+4 & 0x490`
  whose class category (GOT +0x15dc table at the +0x24 byte) is the type, except the player's +0x170 / +0x138 /
  +0x13c words, go through GameObjectManager::despawn.
- **Script::finalize 0x339c81** of these root scripts (no parent) runs ScriptManager::saveGame 0x33e8fc: SaveGame
  ctor, GetDefaultFilename, SaveGame::SampleAndSave 0x344821. So 90, 91 and 92 all save when they end.
- **Revive::update 0x338c41** waits while 90 (busted, 0x338cdc) or 91 (death, findScript(0x5b) at 0x338d66) is in
  state 2; its death branch locks the weapons, switches the HUD weapon and clears the context armor on each update
  while it waits.

Port:

- **The scripts** run in `CityRender::failureCutsceneScripts`, a `RetailScriptExecution` (the one Script VM) of a
  program holding allscripts.gmap's 90..92 at their ids. `CityFailureCutsceneStartHost::startScript` unlocks the
  script there (AnyContext, player context 0) and logs it in `failureCutsceneStarts`; the OG-471 unbound count is
  gone. They stay out of `routeScripts`, so rewindRunningScripts' route restart never sees them.
- **The update order.** `stepCityMission` calls `beginCityFailureCinematicUpdate` at the head of each retail update
  (setInCutscene, +24 = `exchange(missionScreenPressed)` in a cinematic, then the bar switch), and
  `CityMissionHost::updateRevive` runs `runCityFailureCutsceneScripts` right before Revive::update, when
  `missionManager.failure()` is 0. The achievement widget and weapon tutorial steps between them have no CityRender
  owner.
- **The bar switch** is one body, `retailScriptManagerCinematicBarsStep` (retail_mission.h), for
  RetailScriptManager::update and CityRender (`CityFailureBarsWorld`: a RetailAnimObject over cinematics_hud.bsprite,
  `retailScriptManagerAnimationOver`). presentCity draws the AnimObject's frame from BARS_DOWN 0, BARS_UP 1,
  BARS_HIGHER_DOWN 7 or BARS_HIGHER_UP 8 (`CityRender::failureBars`) while +16 is in 1..6, then the portrait.
- **ScriptManager::setState** is `setCityFailureCinematicState` (OG-502: one `cityScriptManagerSetState` body, city_view.h,
  shared with the mission cinematics): the HUD (`CityRender::hud`), bIsInCutscene, touch inputs,
  WantedLevelManager store / reset / lock and unlock / restore, forceDespawn(3) / (5) over the SpawnPoint slots
  (`forceDespawnCityObjects`; the CityPlayback car is kept while it is the player's), and the skip button's flag that
  Revive's hideSkipButton clears (`CityReviveHost`). CControlManager lock / unlock is
  `CityPlayback::syncScriptControlLock` over `cityInCinematic`, which now includes +16 in 1..6.
- **Dialog** goes through new `RetailMissionHooks` (menuTextId, menuText, dialogArrow, dialogBottomLimit,
  screenDimensions, dialogCharacterAnimation, screenPressed); `RetailMissionScriptHost` uses them only for opcode 56
  and when set, so every other run is unchanged. CityRender binds them to the in-game MenuRuntime's RetailMenuManager
  (`setText(2, id, &layout)` and +0x1a0 `dialogBottom`), `menuTexts.setId(2, id)` so syncCityMenuTexts keeps the slot,
  `failureDialogArrow` (syncCityMenuTexts' arrow), 480 x 320, the portrait (`failureDialogCharacter`, a
  cinematics_char.bsprite animation added to `CityRender::portraits`) and +24.
- **CinematicStart / End** use the cinematic hooks above, CityRender's Tutorial captions for popTo, and
  bindRetailScriptWorld's occupancy for flags240 and getVehicle (a seated player's Vehicle::startDriving stays
  unbound and throws).
- **ScriptManager::saveGame** is `saveCityFailureCutsceneGame`: the Windows checkpoint of `openingCheckpointState`,
  written with `writeWindowsOpeningCheckpoint` (not in the smoke tests, as every saveOpeningCheckpoint site). Its
  block 0 is the running route scripts of `routeScripts`, SampleAndSave's block 15 as the checkpoint writes it
  (SAVES.md "Checkpoint blocks (OG-492)"); cash, position, armor, stats, achievements and blocks 7 / 9..11 are
  sampled at the finalize. A running set that is no Windows handoff (windowsCheckpointHandoff) has no faithful
  checkpoint: nothing is written, and the refusal is printed and counted unbound.
- **Revive** reads 90 / 91 from `failureCutsceneScripts` (`CityReviveHost::scriptState`).

Moved outputs (each only from this change; logs in the review folder):

- Matrix cp36: two added OG-491 lines (script 91's Dialog 0x305c in State2 with BARS_DOWN, portrait 2, the arrow,
  slot 2 0x305c, the HUD hidden and the controls locked while Revive waits; the press ends it, CinematicEnd returns
  to State0 one frame later and saveGame samples running scripts 36 + 43 with the death byte and cash 4800, nothing
  written). OG-477's cinematic frame count goes 389 -> 412 (the 23 frames of the failure cinematic now walk as
  cinematic frames), and the later counters move with the cutscene's frames (the smoke holds the Dialog 20 frames
  without a press, then presses): OG-480 AI traffic world steps 344 -> 325 and list-0 walks 95 -> 89, OG-485
  Character bodies 2 -> 1 and Character-only frames 185 -> 211, OG-442 pedestrian bodies 2 (41 made) -> 3 (42 made).
- Matrix cp33_lost: one added OG-491 line (script 92's Wait(0) ends one frame after the rewind; saveGame samples
  script 33 with the mission failed byte and cash 5000, nothing written; no cinematic).
- No other matrix case and no smoke moves (frame timing lines aside); the retry smoke starts no cutscene (script 17
  running).
- Evidence: a diagnostic toggle (the OG-471 start: counted unbound, nothing run; the OG-491 probes skipped)
  restores orch b161's cp36 and cp33_lost exactly; three identical runs of each moved case.

Tests: tests/city_collision_script.cpp `verifyScriptDialogueMenuHooks` (heap fixtures): script 91's commands through
the hooks (State1 / State2, text 0x305c with the arrow and portrait 2, no end without the press, the press's clears
and CinematicEnd, the finalize's saveGame at State0), the 7 / 8 bars for a tall line, the unbound Dialog without the
hooks, and `retailScriptManagerCinematicBarsStep`'s six states. world_host_script_manager's oracle replays cover the
shared bar switch. Mutations: the setText routing removed fails verifyScriptDialogueMenuHooks; State1 -> 3 fails it
and the world_host_script_manager oracle; the failure arrow dropped from syncCityMenuTexts, the save without the
parallel script 43, and Revive reading 90 / 91 from the route table each fail cp36.

Open:

- **The skip button** is a flag only: showSkipButton is counted unbound, the button is not drawn, and the update's
  skip press is not run (a death's Revive hides it in its first update; 92 has no cinematic). Busted (90) is
  unreachable on CityRender (no arrest).
- ~~**Unbound setState callees** (counted): PlayerTest setNextAnimation(-1), _SetTarget, Character::goToIdle,
  CameraManager::updateUpVector, PlayerTest +0x179, the +0x13c last-used car relocation, and forceDespawn over a
  script-enabled level object.~~ Done in OG-495 (section "OG-495").
- **The save** keeps OG-492's gaps (blocks 2, 3, 6, 13, 14, 18, 19 and context 1's 17; block 15 as block 0) and
  refuses a running set no Windows handoff stages.
- **The rewinding update's rewindRunningScripts** also rewinds a just-started 90 / 91 / 92 in the original (running in
  the player's context). They are at command 0 with no actions, so it changes nothing; the port's route rewind
  (`routeScripts`) does not see them.
- **A seated player's CinematicEnd** (Vehicle::startDriving) stays unbound and throws; PlayerTest::Respawn leaves a
  dead player on foot, so no CityRender path reaches it.

## OG-495: the failure cinematic's ScriptManager::setState callees on CityRender

Original (llvm-objdump `--mcpu=arm1136jf-s`; listings in `port/build/reviews/OG-495/arm/`):

- **State0** (0x33f3fa): after CHudManager::show and setTouchScreenInputs(true), PlayerTest vt+0x98 (the Character
  subobject's secondary vtable) is Character::setNextAnimation 0x2f1f35: Character +0xf4 = -1 unless +0xec has 0x800.
- **State1** (0x33f246): _SetTarget(NULL, false) 0x301261, Character::goToIdle 0x2f1cfd (unless
  isCurrentAnimation(getSpecificAnimation(165)), vt+0xa0 setAnimation(165, 1, true, false, false)),
  CameraManager::updateUpVector(0) 0x332081 (up = rotate(angleAxis(0, look - eye), (0, 0, 1)), so (0, 0, 1)),
  GS3DStuff::forceDespawn(3) and (5) 0x2dc395, then the PlayerTest +0x13c relocation 0x33f2b0..0x33f48e: car = +0x13c;
  NULL, a NULL scene node (+0x10) or node vt+0x48 false ends it; a driver (+0x2b8) with Mission::getState() == 4 ends
  it; a car with a non-empty name (+0x1c) needs +4 & 0x400; then the octree root walk (GS3DStuff::getSceneOctTree +4,
  each root's +8 SpawnPoint) keeps the nearest point whose group table (s_metatypesSpawnCst[+0x26]) is type 11, the 3D
  squared distance from (PlayerTest +4) vt+0x30 compared only once a point is kept (`best && !(d < bestD)` skips), and
  SpawnPoint::hasCloseNeighbors 0x306d2d skipping a point with a list-0 neighbour (s_type != 6, +4 bit 0, planar d^2 <
  1000000). No point: +4 of NULL is read (a crash). At the point: pos = +4..+0xc, pos.z = PhysicAttributes::GetHeight
  (car +0x18, pos, 0, false) 0x31ff49, vt+0x48 SetRotation(point +0x10), vt+0x40 SetPosition(pos). No Stop, no
  PhysicAttributes::Init.
- **State3 / State6** (0x33f3c6): PlayerTest +0x179 = 0 (0x33f3f0).
- **forceDespawn's +4 & 0x490** (0x2dc3c0) over script-enabled objects: LevelObject::enable 0x316f55 stores
  `+4 &= ~0x400` and then `|= 3`; Character::init 0x2f1715 (Character::enable's init) clears 0x10. The other setters
  (whole-library scans, `scripts/scan_*.py` in the review folder): 0x10 only Rocket::Update 0x32fe8e; 0x400 Release
  (Script::executeCommand case 23, 0x33b342) and Script::rewind's kept seated car (0x339c32); 0x80 LevelObject::OnSpawn,
  Character::switchMoveAnimation's nameless car, SideMission::stop, TaxiSideMission::dropOff. The level car records
  carry 0x244, the city NPC records their own word (CityNpcRecord::flags4).
- **PlayerTest::Respawn** clears +0x13c in its vehicle-word branch (0x304a82) only.

Port:

- `setCityFailureCinematicState`: State0 runs `CityPlayback::playerSetNextAnimation(-1)` (the player's Character clock,
  playerCombat) and, with the player car clips, `RetailPlayer::setNextAnimation(-1)` on scriptPlayerCar. State1 runs
  `cityPlayerClearTarget` (OG-462's _SetTarget(NULL, false)), `cityPlayerGoToIdle` (`CityPlayback::playerGoToIdle`: the
  isCurrentAnimation test on combatAnimation, whose clock -1 is the idle 165, then MeleeNpc::combatGoToIdle; with the
  clips CityPlayerCarHost's isCurrentAnimation / specificAnimation / setAnimation), `RetailCameraManager::updateUpVector
  (0)`, forceDespawn(3) / (5), and `relocateCityLastUsedCar`. State3 / 6 store `scriptPlayerCar.unknown377 = false`.
  The six counted unbound callees are gone.
- `forceDespawnCityObjects`: besides the SpawnPoint slots, type 5 despawns a fight opponent (disabled) or the payphone
  attacker (payphoneOpponentDisabled) whose +4 & 0x490 holds (`cityScriptCharacterForceDespawned`: the record's 0x80,
  or Release's pending removal); type 3 despawns the released mission car (`despawnCityReleasedCar`, shared with
  cityReleasedCarCheck) and the released Cooper (`despawnCityCooper`, shared with presentCity's off-camera removal).
  Each keeps the player's +0x170 / +0x138 / +0x13c words. A fight NPC without its NPC record is counted unbound.
- `relocateCityLastUsedCar`: the car +0x13c names is the CityPlayback car (the opening vehicle actor) while it exists;
  `cityRelocateLastUsedCar` (city_view.cpp) runs the driver / Mission state 4 test (driver: occupied), the name test
  (unnamed only for a bound SpawnPoint car, `spawnPlaybackCar`) with `hummerRemovalPending` or `rewindKept` as +4 &
  0x400, `cityNearestFreeParkedCarPoint` over CitySpawnScheduler's points (district order) and `cityListZeroNeighbors`
  (player, car, Cooper, fight NPCs, payphone attacker, remaining SpawnPoint objects, list-0 Items), then
  `CityVehiclePhysics::height` and `CityVehiclePhysics::place` (SetRotation of the point's Z rotation, through authoredPoseYaw since OG-659, SetPosition) and
  the pose / physics sync. A car CityRender no longer holds counts as the original's hidden scene node (every CityRender
  drop of the playback car is a disable or despawn); the outcome is logged in `failureCinematicRelocations` and printed
  by the cp36 smoke when present. `citySpawnPointHasCloseNeighbors` is shared with CitySpawnGroup::canSpawn.
- `cityRespawnPlayer`: the no-clips vehicle-word branch now clears scriptPlayerLastUsedVehicle (0x304a82), as the
  clips branch did.
- OG-495 review: Script::rewind's +4 |= 0x400 (0x339c32) stays on the seated car it kept until the script's next
  Enable of it (LevelObject::enable 0x316f5e clears it before its isEnabled return), so a player who failed seated, then
  left the car and died on foot reaches State1 with a named car carrying 0x400: `CityVehiclePose::rewindKept` (set by
  rewindFailedAttempt, cleared by the new pose of spawnVehicle) counts as released for the relocation, and
  forceDespawn(3) of such a car that is not one of the kept words is counted unbound. The list-0 neighbours also take
  the dropped Items (Item::drop's +4 |= 0x101, moved to list 0 by Item::show: `CityItemWorld::listZeroNeighbors`);
  CitySpawnGroup::canSpawn's own neighbour list (updateCitySpawns) still omits the Items and the payphone attacker
  (open, pre-existing).

Open:

- **The Cooper as +0x13c** (CityRender::locoCooper with the cooperActor's name) has no Vehicle +0x2b8 / +4 /
  PhysicAttributes owner: counted unbound, the car stays.
- **No free type-11 point** (the original's NULL read) and **a car without its Vehicle** (before its first frame) are
  counted unbound; the car stays.
- ~~**The van closing** drops a released car at once.~~ Done in OG-671: the van stays, with the player seated in it.
- **The spawn point's X / Y rotation**: CityVehiclePhysics places a car by heading only; SetRotation's full quaternion
  is not kept (as for a SpawnPoint's parked car, CityRender's spawn).
- **The octree root order** is the original's walk order; CityRender walks the districts' spawn points in load order,
  which differs only for points at exactly the same distance.
- ~~**The retail session** (world_host_script_manager.cpp) still leaves the relocation unowned.~~ Done in OG-650 (section
  "OG-650"). A city with no free type-11 point still throws there.

## OG-500: the WaitCheckpointCar sites, and the car press after an exit

**Original.** `LevelObject::isEnabled` 0x31683d is `ldr r0, [r0, #4]; ands r0, #1`: +4 bit 0. `LevelObject::enable`
0x316f55 sets +4 |= 3; `LevelObject::disable` 0x316e81 returns at once when isEnabled is false (0x316e88), else clears
bit 0 (0x316eaa..0x316eae) and takes the object off the enabled lists. WaitCheckpoint / WaitCheckpointCar (64 / 105,
0x33a8fe; case 105 shares case 64's code) tests the required car only for a metatype 23 checkpoint (`CheckpointDrive_*`,
GameObjectManager::GetMetatypeFromName 0x315a41's longest prefix): with the player out of that car it highlights the
car, `if (isEnabled(checkpoint)) disable(checkpoint)` and shows 0x3059; seated again, `if (!isEnabled(checkpoint))
enable(checkpoint)`. So every frame on foot tests isEnabled of a checkpoint the VM adapter no longer holds in
`activeCheckpoints`.

**Port.** `bindRetailCheckpointMarker` (retail_mission.h) is the one binding of such a checkpoint: `setActive` sets or
resets the site's marker, and `checkpointEnabled` answers isEnabled from the same marker. vulkan.cpp's
`bindRouteCheckpointMarker` wraps it with the CityRender gameplay clock; every 105 site binds its checkpoint through it
(the three sites that had their own copy, OG-174 / OG-261 / OG-427 review, now share it).

**Sweep** (full table in `build/reviews/OG-500/notes.md`). CityRender runs 105 at four execution sites:
`hummerRouteScript` (script 18 pier / weapon shop / LC drives, script 25's drive, script 27's Cooper drive),
`repairDriveScript` / `deliveryScript` / `elToroDriveScript` (one site), `vanDriveScript` (script 31's four legs) and
`missionCarDriveScript` (scripts 19, 20 and 33). All but the last were bound. Script 33's drive goes to
`CheckpointDrive_C3M01_START` (metatype 23), so leaving the Lincoln before it threw "unbound host: LevelObject::isEnabled
0x0031683d" the next frame: a normal-play stop, fixed here. Scripts 19 and 20 drive to `Checkpoint_C2M1001` /
`Checkpoint_C2M1101` (metatype 18): no car test, so the checkpoint stays enabled with the player out (as in the
original), and nothing threw. The other isEnabled callers cannot reach the unbound throw in CityRender:
- 64 alone (`nextMissionScript`, the basketball / post-basketball / El Toro destinations, the walking checkpoints, script
  19's fight checkpoint) tests isEnabled only in its skip branch (`areBlockingCommandsSkipped`), and every CityRender
  `execute` passes `skipBlockingCommands = false`.
- WaitEscape (101) reads `playbackObject` (OG-293: the opponents, which `locoOpponents` never drops, Cooper, the
  driver, the Markers).
- CamDefault (13) and Script::rewind's cinematic action test isEnabled of the player's car only when
  `occupiedVehicle` names it, which answers true.
- Enable (21) is fused; VehicleChasePlayer (37) is in no CityRender program.
- Failure / retry: `rewindCityMissionAttempt` resets the site executions (no Script::rewind of them), so no disable or
  isEnabled runs then. A car destroyed during the wait fails the mission the same way.

**The lost E press (OG-427 review).** Not a port bug: the original drops it too. PlayerTest::stopDriving locks the
CControlManager at the exit press (0x3047c6) and PlayerTest::finishedStopDriving unlocks it when the exit animation ends
(0x301e9a, outside a cinematic; CControlManager::exitCar 0x301e38 switches to the on-foot handler there).
CDrivingControlHandler::onEvent 0x32dab2 and COnFootControlHandler::onEvent 0x32ed6a test `isLocked` (+0x14, 0x32d1e9)
first and drop every button but the skip under the lock. The explosion smoke's first press came 120 frames (1.9 s) after
the exit press, while the exit animation still held the lock (the leave-car smoke measures 146 locked frames for the
script 19, 20 and 33 cars) (carState 8, `doorAction` set, measured); the
second came after the unlock. CityPlayback::drive drops the press the same way (`carButtonAccepted`, OG-465).
`--explosion-victims-smoke-test` keeps its two presses and now checks that the first lands under the lock
and is dropped, and that the second, after the unlock, seats the player.

**Tests.** `retail_events_test` `testCheckpointMarkerBinding`: 105 through the binding on a metatype 23 checkpoint
(seated, then four frames on foot: disabled, isEnabled answered from the marker; seated again: enabled again; inside:
completes) and on a metatype 18 one (no car test, no disable, no query). `city_collision_test --vehicles`
`verifyDoorSounds`: a press during the exit's lock is dropped and the unlock comes with the exit's end.
`--leave-car-smoke-test` (with a script 19, 20 or 33 checkpoint): the player leaves the car during the drive's 105,
waits out the exit lock and 60 frames on foot, and gets back in with one press.

## OG-561: a failure while no mission attempt runs (the route script at its entrance)

The original (ARM, `llvm-objdump --mcpu=arm1136jf-s`, extracts in build/reviews/OG-561/arm/):
- `ScriptManager::update` 0x33f511 has one failure path whatever the Mission's state: with `s_failure` clear, a dead
  player (flags240 0x4000 without 0x2000) gives `|= 5`, else Mission state 6 `|= 1`, else PlayerTest +424 (busted)
  `|= 2`; then setState(0), popAll, Mission::idle (0x33f5fe) and pushState<GSFailure>. The next update with `s_failure`
  set calls `rewindRunningScripts` 0x33ec05 (0x33f6a2) and clears it (0x33f6a8). No test of an active mission attempt
  exists on either side, so a death or an arrest in free roam (no Mission running) takes the same GSFailure, press
  (Revive, `PlayerTest::Respawn`), and rewind.
- `rewindRunningScripts` rewinds only the scripts of the player's context in state 2 (running: rewind, then state 0
  when it has a parent), 1 or 3 (rewind, then state 2); state 0 is skipped (0x33ec50..0x33ec5a), then Mission::idle.
- A closed mission's script is in state 0: `Script::finalize` 0x339c81 is `Script::rewind` (0x339c84) then
  `setState(0, -1)` (0x339c90), and ScriptManager::saveGame (0x339cae) for a top-level script.
- So after a closing (script 18 finalized, script 25 waiting at its entrance WaitCheckpoint), or after a Continue
  (LoadAndApply's setState(2) of the saved script, which waits at its entrance), the rewind restarts the waiting
  script at command 0: its entrance WaitCheckpoint again. That script enabled no mission object yet, so
  `Script::rewind` drops nothing; nothing in the rewind stores the player's pose, cash, wanted level or cars (the
  Respawn at GSFailure's press moved and healed the player and reset the wanted level).

CityRender before OG-561: such a failure went through `rewindCityMissionAttempt`'s branches for the mission stages of
mission titles 0..3 (the index stays at the last mission shown until the next marker; a Continue starts at 0). After
a Continue from the script 18 checkpoint the playback was rebuilt from the opening handoff and the opening's
MissionStart re-armed (the first WaitCheckpoint then threw "unbound host: LevelObject::GetPosition"); after Script 18's
closing (or a later Continue) `activateNextMissionVehicle` restarted script 18's car program on the released
aHummer_00 ("unbound host"). OG-532's arrest made this reachable in free roam with a wanted level.

Now:
- `CityRender::routeEntranceWaiting` is set by a route script's start at its command 0 (`activateNextMissionCheckpoint`
  / `activateOpeningRouteEntrance` for script 18, `activateRouteScriptEntrance` for the others: UnlockScript,
  LoadAndApply, the rewind) and cleared when its entrance wait passes (nextMissionStep's locked branch). Scripts 37
  and 43 (no CityRender commands) stay at their entrance.
- With it set, `rewindCityMissionAttempt` runs `CityPlayback::rewindRunningScriptsOnly` (the acknowledged failure
  ends; the Mission is idle, its condition clear is the usual no-op; nothing is rebuilt or dropped, no Script::rewind
  car disable) and `activateRewoundRouteScripts` over `routeScripts.rewindRunningScripts(0)`: the waiting script(s)
  restart at the entrance WaitCheckpoint. `activateRouteScriptEntrance` now accepts script 18 (the payphone handoff's
  UnlockScript: its entrance is the handoff's next checkpoint). The mission title index, the HUD, the cars and the
  playback stay; no MissionStart runs.
- This applies at every title index (a later closing's wait went through the >= 4 branch before, whose per-site
  resets and WantedLevelManager reset belong to a mission attempt). No smoke or matrix case reached that window, so
  no log moved.
- Review diagnostic: `OPENGANGSTAR_OG561_OPENING_REWIND=1` sends the failure through the earlier branches (the
  `--arrest-smoke-test` case-18 run then throws at the first rewind, as before).

Tests and smoke:
- `city_collision_test` `verifyRetryRewind`: `rewindRunningScriptsOnly` returns false before the press and after the
  rewind, ends the failure and keeps the player, the car (seated or not, no +4 0x400), the cash, the paid missions and
  the health.
- `--arrest-smoke-test` with the script 18 checkpoint (make_checkpoint 18): an arrest right after the Continue
  (rewind 1: script 18 running at its entrance, title index 0, the Hummer kept), Script 18 played to its closing as
  the Continue smoke does, an arrest after the closing (rewind 2: script 25 at its entrance, title index 1), then
  script 25's marker starts its fade (title 2). The case-33 run is unchanged.

Open:
- (Closed by OG-565, below.) A death outside the script-gated death test (the frame loop raised the death failure only
  in the fight / escape scripts or beside an exploded playback car) set no failure on CityRender.
- (Closed by OG-566, below.) A failure between an entrance wait's pass and the mission intro's end of mission titles
  2..3 (the fade and the title of scripts 25..27) still took the earlier per-stage branches.

## OG-565: the ungated death test and PlayerTest::Update's death branch

The frame loop raised the death failure (s_failure 5) only in the fight / escape scripts (postLcFight, locoGuard,
taggedFight, script20Retreat, vanProtection, script36Pickup) or beside an exploded / sunk playback car, and only on
`playerHealth == 0`. A death anywhere else (free roam, the OG-561 waiting windows) left a dead player standing with
the controls off, and no GSFailure ever came.

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-565/arm/`):

- ScriptManager::update 0x33f511: with s_failure clear (0x33f5c0), PlayerTest::GetPlayer()->+0xf0 bit 14
  (`lsls #0x11`, 0x33f5ce) set and bit 13 (`lsls #0x12`, 0x33f5d4) clear gives `s_failure |= 5` (0x33f5de); else
  Mission::getState == 6 (0x33f7d6) `|= 1`; else +0x1a8 (0x33f908) `|= 2`. Then setState(0) 0x33f5f0, popAll 0x33f5f8,
  Mission::idle 0x33f5fe and pushState<GSFailure>; the next update calls rewindRunningScripts (0x33f6a2). No script,
  Mission or car test gates the death: the only gates are ScriptManager's own +0x10 state cases and the +0x2c
  AnimObject (0x33f590..0x33f5b2), which the port's RetailMissionManager subset already holds.
- Only Character::die 0x2f2d95 sets those bits (the PlayerTest ctor zeroes +0xf0; PlayerTest::Respawn 0x304a2e stores
  0): with `animate` and none of 86 / 162 / 175 / 24 / 25 / 17..21 current (0x2f2dfa..0x2f2e70) it plays 175 (or 86
  with +0xec 0x08000000, 0x2f2e76) and sets 0x2000 (0x2f2e8e..0x2f2e98); otherwise it sets 0x4000 (0x2f2db6..0x2f2dc0).
  Then Character::showBloodPuddle 0x2f2cd9 (b_isBloodOn: SceneNodeManager::grab of s_bloodpuddle, the material
  flags, the parent edge; always shadowNode->setVisible(false), 0x2f2d56), for the player Character::removeBloodPuddle
  0x2f172d (0x2f2de6: setVisible(false), removeChild, +0x124 = 0), and AchievementManager::recordDeath 0x345ba5, whose
  player branch is incrementStat(5, 1) (0x345bfc). Character::switchCombatAnimation's 86 / 175 end moves 0x2000 to
  0x4000 (retail_character.cpp, the ported switch), so the failure waits for the death clip.
- PlayerTest::Update 0x304ec9 calls die: +0xf0 0x4000 set goes to the wanted test (0x304f7a -> 0x30501e), 0x2000 set
  skips the branch (0x304f7e), health > 0 skips it (0x305060); Character::isInHitByCarAnimation 0x2f1675 (17..21)
  defers it (0x30506c); die(false) when +0xf0 0x400 with vt+0xbc getVehicle (0x30507c, 0x305706..0x305714) or with
  +0x180 (Character::hitByCar's byte, 0x305086), else die(true) (0x30508e); then lrand48() % 2 (0x305094..0x3050a4,
  the signed remainder at 0x305748): 0 plays 138 (0x30573c), 1 plays 127 (0x3050da), each with SoundManager +140 = 1.

Why the gate existed: the frame loop's death test predates CityRender's player death (OG-147 added it for the post-LC
fight; OG-424 / OG-426 / OG-435 widened it script by script). CityRender had no PlayerTest::Update death branch, so
health 0 stood in for +0xf0 0x4000, and each widening only added the next damage source a smoke reached. No harness
smoke depends on it: every death a smoke or matrix case reaches is one of those (the explosion victims, the Lincoln
and the pickup with the player seated, script 36's pickup). The missing pieces were the death branch itself
(Character::die for the player, the death clip and the 0x2000 -> 0x4000 wait, the blood puddle pair, stat 5, the death
sound); the caption (GSFailure's animation 4), the hospital respawn (PlayerTest::Respawn's nearest metatype-125
teleport, OG-468), Revive and the failure cutscenes were already the shared flow.

Now ported (city_view.cpp, vulkan.cpp):

- `CityPlayback::updatePlayerDeath` is PlayerTest::Update's death branch over the player's Character clock word
  (`playerCombat.movementFlags`, +0xf0 / Character +0xec) and `MeleeNpc::npcCharacterDie` (retailCharacterDie) with the
  player's own removeBloodPuddle (CityItemDrops::removeBloodPuddle) and recordDeath
  (`CityPlayback::recordPlayerDeath`: RetailAchievementState::recordPlayerDeath). `seated` is cityFailureCameraSeated
  (+0xf0 0x400 and the Character vehicle word; without the player car clips the car's occupancy), +0x180 is
  `playerHitByCar`. The frame runs it before the death test (PlayerTest::Update precedes ScriptManager::update) and
  plays the death sound with RetailAudio::play. Counters `playerDeaths`, `playerDeathSound`.
- The frame loop's death test is ScriptManager::update's: `playerCombat.movementFlags` 0x4000 without 0x2000 raises the
  death failure (`missionFailure = -1`, `playerDeathFailure`) wherever the player is. It takes the one existing flow:
  GSFailure (caption 4, sound priority 0x12), the press (Revive(false), cityRespawnPlayer, the failure cutscene start,
  the despawn), then the next update's rewind (OG-561's entrance rewind while a route script waits, else
  rewindCityMissionAttempt's branches). No second failure flow.
- `cityPlayerCombatClip` holds a dead player's death clip at its end (the clock's -1 after 175 / 86 with +0xf0 0x4000
  and health 0: the original's -1, whose animator stops on the last frame) until Respawn (flags240 0, health).
- Review toggle `OPENGANGSTAR_OG565_SCRIPT_GATED_DEATH=1`: the earlier script-gated health test, no death branch (the
  earlier baselines byte for byte).

What moves without the toggle (retail behaviour): a seated death (die(false): 0x4000 at once, so the failure frame is
unchanged) now plays the death sound and draws one lrand48, records stat 5 and grabs (and drops) a blood puddle.
In run196's smokes only `--opening-retry-smoke-test` shows it ("sounds playing at the failure: 110 138"); in the
matrix only cp36 (script 36's seated pickup death): the extra lrand48 draw moves the later SpawnPoint draws (pedestrian
bodies made, Character-only world frames, and in the legacy 480 run the AI traffic world steps). An on-foot death in the fights now plays the death clip first (the failure follows its end,
about 0.8 s later), as the original's.

Smoke: `--death-smoke-test` (main.cpp) with the script 18 checkpoint (make_checkpoint 18): `--arrest-smoke-test`'s two
OG-561 windows with a death instead of the arrest (`cityDeathSmoke`; labelled harness shortcuts: the phase setup with
seed 565 and one PlayerTest::applyDamage of the player's health plus armour). Each death: die(true), clip 175, 0x2000,
0x4000 after 52 frames, death sound, stat 5 + 1, GSFailure caption 4, the press (Revive(false), Respawn at the nearest
Respawn_*, failure cutscene 91 the first time, then 92), Revive's end, then `cityEntranceRewindSmokeCheck` (script 18
after the Continue, script 25 after the closing) and script 25's fade.

Open:
- Character::showBloodPuddle's shadowNode->setVisible(false) is stored on the player's clock state (`shadowHidden`)
  only: CityRender draws no Character shadow for the player either, and the Respawn path that shows it again is not
  modelled.
- Death water on foot (PlayerTest::Update's PhysicAttributes MATERIAL_TYPE_DEATH_WATER health store) is not part of
  this change.

## OG-566: a failure in a route intro (after the entrance wait, before the intro scene's end)

The window: the route's main script passed its entrance WaitCheckpoint and runs its intro: the FadeOut before the
mission title (`nextMissionFadeMs`), the MissionStart title (Mission states 1..3), the FadeOut before an entrance scene
(scripts 32 / 33 / 36: `hummerArrivalFadeMs`, `pendingHummerCinematic`) and the intro scene. A death (OG-565) or an
arrest (OG-532) can land there (the world's object pass runs in the fade and title frames).

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-566/arm/`):

- ScriptManager::update 0x33f511 raises the failure with no mission or script test (0x33f5c0..0x33f5de, OG-561 /
  OG-565) and idles the Mission at once (0x33f5fe): the title ends. In that update `cmp s_failure, 0` at 0x33f636 skips
  Mission::update (0x33f6ae) and the script loop (0x33f6ca..0x33f6d8), so the blocking MissionStart and the FadeOut
  (Script::executeCommand case 42, its CControlManager::lock at 0x33ae90) do not run; GSFailure::ctor pauses
  ScriptManager until GSFailure::dtor (0x2e1fb8 resume, 0x2e1fc2 CControlManager::unlock).
- The next update calls rewindRunningScripts 0x33ec05 (0x33f6a2): -999 into s_fadeTime / s_fadeIntensity (0x33ec16 /
  0x33ec1c; ScriptManager::draw skips drawFade at -999, 0x33ff24, and a later FadeOut starts over), then for each script
  of the player's context (+0x38 == PlayerTest +0x1ac, 0x33ec46): state 2 rewind (0x33ec8c) and setState(0) only with a
  parent (0x33eca4); 1 or 3 rewind and setState(2) (0x33ec74 / 0x33ec80); 0 skipped (0x33ec5c); Mission::idle
  (0x33ec66). The route's main script (state 2, no parent) restarts at command 0, its entrance WaitCheckpoint; the
  closed missions' scripts (Script::finalize 0x339c81: rewind, setState(0)) are skipped, so script 18's car program
  does not restart.
- Script::rewind 0x3399f1 undoes only the script's object actions: in this window the entrance WaitCheckpoint's
  checkpoint (ActiveObject, case 64; the restarted wait enables it again). FadeOut, StopObject and MissionStart set no
  action, so no car, wanted level, cash or world state is reset; PlayerTest::Respawn (GSFailure's press) moved and
  healed the player and reset the wanted level.

CityRender before OG-566: such a failure took `rewindCityMissionAttempt`'s per-stage branches. At title 2 (script 25,
after Script 18's closing) `nextMissionVehicleActive` was still set, so `activateNextMissionVehicle` restarted script
18's car program; at title 3 `postLcIntroFinished` sent it to `activatePostLcDrive` (script 25's drive); at titles >= 4
the attempt branch dropped the car and reset the wanted level but left `nextMissionFadeMs` running. The fade also ran
on under the pending failure and, at its end, started the title; and a failure that idled the title in state 2 counted
as the title's end, so the intro scene started under GSFailure (the `--death-smoke-test` intro death then threw
"unbound host: ScriptManager::update ... hummerRouteScript runs in a cinematic frame").

Now (vulkan.cpp):
- `CityRender::routeIntroRunning` is set by nextMissionStep's locked branch for an entrance that starts an intro
  (script 32's, script 36's first entrance (not its travel wait), script 33's, a post-LC title's, script 18's title; not
  the weapon shop's), cleared when the mission scene that follows ends (`routeIntroSceneStarted`) and by every route
  script start at command 0.
- With it set, `rewindCityMissionAttempt` runs the OG-561 path (`rewindRunningScriptsOnly`, then
  `activateRewoundRouteScripts(routeScripts.rewindRunningScripts(0))`) after the fade statics' store: the FadeOuts end
  (`nextMissionFadeMs`, `hummerArrivalFadeMs`) and the pending entrance scene (the restarted script's later command)
  with its OG-540 holds is dropped. The mission title index stays (the restarted entrance sets it again). Counter
  `introRewinds`. A failure while the intro scene plays throws (Script::rewind's cinematic action 0x339b4c is
  unported), as the >= 4 branch did.
- The FadeOut before a mission title is held while a failure is pending (as the arrival fades already were), and a
  failure that idles the title does not start the intro scene (stepCityMission).
- Review toggle `OPENGANGSTAR_OG566_INTRO_STAGE_REWIND=1`: all three changes off (the earlier branches and timing).

The in-mission windows keep their branches (the retry smoke's opening rewind, the matrix's lost race, script 36's
pickup death), so no earlier smoke or matrix log moved.

Smoke: `--death-smoke-test` with the script 18 checkpoint goes on after script 25's fade starts (the OG-561 step): a
third `cityDeathSmoke` ("in script 25's intro"; the FadeOut is 350 ms, so the death, 52 frames after the harness damage,
lands in the title, Mission state 2), then `cityIntroRewindSmokeCheck` (script 25 running at its entrance, fade ended,
no title, no intro scene, no Hummer program, no playback car, title index 2) and script 25's marker starts its fade
again. Under the toggle the run throws at the third rewind.

Open:
- (Closed by OG-572, below.) The intro scene itself: a failure while it plays threw: Script::rewind's cinematic action
  (setManagerState 3 / 6, the camera back to the player) had no CityRender statement.
- Only the title stage is in the smoke; the FadeOut stage was checked once with the title 2 FadeOut lengthened to
  1400 ms in an uncommitted build (`build/reviews/OG-566/logs/experiment/`).

## OG-572: a failure while a mission scene plays (Script::rewind's cinematic action)

The window: a mission scene (CityRender's timeline cinematic, `postFightCinematic`) between its CinematicStart (15) and
its CinematicEnd (16): a route intro's scene (script 25's after its MissionStart title) or, from title 4 on, a scene in
the mission attempt. A death (OG-565) can land there: the scene's commands run beside the player's PlayerTest::Update.

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-572/arm/`):

- **The failure is raised in a cinematic.** ScriptManager::update 0x33f511's isInCinematic call (0x33f586) and its +16
  cases 1 / 3 / 4 / 6 / 2 (0x33f590..0x33f5ae: the skip button and checkScreenPress at 0x33f8c0..0x33f8fe, the bar
  switch at 0x33f91c / 0x33f93e / 0x33f960 / 0x33f954 / 0x33f7ba) all branch back to 0x33f590 / 0x33f5b0 / 0x33f5b2 and
  fall through to the failure test at 0x33f5c0 (`ldr s_failure; cmp 0`, then the 0x4000 / 0x2000 death test, Mission
  state 6, +424). None of them is a gate: a death or an arrest in a cinematic fails at once. (The OG-565 review's F3
  read them as gates; OG-569 has no retail gate to port.) The failure branch's setState(0) (0x33f5f0) ends the cinematic
  section at once: State0 0x33f3fa (CHudManager::show, setTouchScreenInputs(1), setNextAnimation(-1),
  CControlManager::unlock); the bars are drawn only while isInCinematic, so they go with it. In that update and under
  GSFailure (ScriptManager::pause in GSFailure::ctor; StateMachine::update updates only the top state) neither the
  script loop nor GS3DStuff's objects run: the scene holds.
- **NPC::_detect 0x2ff181** reads isInCinematic (0x2ff19a) only to set NPC +356 bit 0x800000 (no attack); its
  NPC::_arrest calls (0x2ff51e) test the player's +0xec sign bit and the 200 cm distance, not the cinematic. State1's
  forceDespawn(3) / (5) despawns the SpawnPoint cops at the 15, so an arrest in a scene needs a cop the scene itself
  enabled; none of CityRender's scenes has one, and the smoke uses a death.
- **The cinematic action.** CinematicStart (15) stores `setScriptObjectAction(0, 512)` (Script.cpp 1811) and
  CinematicEnd (16) unsets it; CinematicStart 17 / CinematicEnd 18 use 1024 (the startup's script 94). Script::rewind
  0x3399f1 walks the action map in key order, so the key-0 entry comes first; for 512 / 1024 (0x339b44..0x339b9e):
  ScriptManager::setState(3), or 6 for 1024 (0x339b4e / 0x339bdc, 0x339b52); CameraManager::setSceneCamera(0)
  (0x339b5c); enterMode(2, PlayerTest::getVehicle, 0.1f, 0) (0x339c52) when the player's vehicle is enabled
  (LevelObject::isEnabled 0x339b70), else enterMode(0, player, 0.0f, 0) (0x339b90); setTouchScreenInputs(true)
  (0x339b9a). State3 (0x33f3c6): hideSkipButton, the skipped-cutscene resume (+0x4d), WantedLevelManager unlock and
  restoreWantedLevel (the level the 15's State1 stored), PlayerTest +0x179 = 0, bIsInCutscene = 0; it locks nothing.
  The following updates' bar switch sets +84 (BARS_UP) and stores State0 once it is over (0x33f93e..0x33f958), as after
  a CinematicEnd: isInCinematic stays true for that span. Then the script restarts at command 0.
- **What the rewind does not undo.** The scene's walks, drives and camera moves are GS3DStuff's objects and its sounds
  SoundManager's: no rewind call stops them. Objects the script enabled (action 1) are disabled; the player's
  scripted-movement bit 0x8000 (cleared by the 16, not by the rewind) and position are PlayerTest::Respawn's at the press
  (flags240 = 0). GSFailure::ctor / update / dtor have no cinematic test.
- **One +16.** A failure cutscene script started at the press (script 91 / 92 / 90) runs its 15 in the rewind's own
  update, after rewindRunningScripts: it finds +16 3 (isInCinematic) and waits (0x33b622) until the bar switch's State0.

CityRender before OG-572: the mission scene went on advancing under GSFailure (its commands and tracks ran with the
failure pending), and the rewind threw "unported: ... while a route intro's scene plays (Script::rewind's cinematic
action 0x339b4c)" (titles >= 4: "while a mission cinematic plays").

Now (vulkan.cpp):
- `CityMissionHost::enterFailure` records the scene whose 15 ran and whose 16 did not (`failureCinematicScene`, from
  `missionCinematicPhase` before the setState(0) phase reset) and the scene time (`failureSceneMs`).
- The frame loop does not advance a mission scene while a failure is pending (`cityPostFightPhase` is skipped with
  `playback.missionFailure` set): the scene holds until the rewind.
- `rewindCityCinematicAction` (the intro branch, and the attempt branch from title 4 on, before the car's disable):
  the scene is dropped (`postFightCinematic`, `activeMissionCinematic`: the restart at command 0), and with a recorded
  action `setCityScriptManagerState(missionCinematicState, 3)` (the State3 body above), `cityCameraDefault(..., 0)`
  (setSceneCamera(0), enterMode 2 / 0, setTouchScreenInputs(true)) and `touchScreenInputs = true`; then
  `missionRewindBarsSpan` keeps the mission bar switch (`missionBarsSpanActive`, `stepCityMissionCinematicBars`) until
  its State0. Without the bars span (OPENGANGSTAR_OG539_NO_BARS_SPAN=1 / OG505_SCENE_BOUNDS=1) State0 follows at once.
  A pending scene whose 15 ran before its pre-scene commands (OG-540) takes the same action.
- While the span runs, `cityInCinematic` is true, the CControlManager lock sync holds no lock, and the failure cutscene
  scripts' `cinematicPhase` reads the mission word (the one +16).
- `introRewindStage` reads "the intro scene"; the `>= 4` throw stays only under the toggle.
- Strict: the intro scenes of titles 3, 4 and 9..11 follow the mission car's Enable at the title's end; a failure in
  them throws "unported: ... (Script::rewind's disable, vt+0x78 at 0x339afa, of the car its Enable staged at the
  title's end)" (ported by OG-576, below). The titles 1..3 attempt branches (which restart a stage, not the script: OG-566's open item) keep
  their scene as before.
- Review toggle `OPENGANGSTAR_OG572_NO_SCENE_REWIND=1`: the scene advances under the failure, the intro throw, no
  cinematic action (the behaviour before OG-572).

Smoke: `--death-smoke-test` with the script 18 checkpoint goes on after OG-566's step: script 25's marker started its
fade again; the frames run until script 25's intro scene plays with +16 2 (its 15 released); a fourth `cityDeathSmoke`
("in script 25's intro scene"; the death fails 52 frames later, at scene time 855 ms, before the scene's 16 at 7850
ms), then `cityIntroSceneRewindSmokeCheck`: one cinematic action, the scene time at the failure equal to the rewind's
(held), camera mode 0, touch inputs on, a bars-up span of 6 State3 updates and one State0 store, +16 0, skip button
hidden, HUD shown, no lock, no cinematic, script 25 running at its entrance WaitCheckpoint with the scene dropped; then
script 25's marker starts its fade again. Under the toggle the run throws at the fourth rewind.

Open:
- The attempt branches of titles 1..3 (script 18's and script 25's in-mission scenes) keep the scene through the
  rewind: they restart a stage, not the script (OG-566 open item 4).
- (Closed by OG-576, below.) The intro scenes that follow a title-end car Enable (titles 3, 4, 9..11) threw
  (Script::rewind's car disable).
- No smoke reaches a scene failure from title 4 on, a pre-scene 15's action or a seated player (enterMode 2). (OG-576's
  death is its run's first, so the death cutscene script 91 starts at the press beside the span; that smoke checks the
  flow's end, not script 91's wait itself.)
- CityRender's scene actors and their walks are the scene's timeline tracks, so they end with the dropped scene,
  where the original's GS3DStuff objects walk on (the rewind disables only the objects the script enabled).

## OG-576: a failure in an intro scene after a title-end car Enable (Script::rewind's car disable)

The window: the intro scene of mission titles 3 and 4 (the Hummer), 9 and 10 (the post-basketball car) and 11 (script
33's Lincoln). The route's main script enables that car right after its MissionStart title (CityRender: the frame loop's
title end, `CityPlayback::spawnVehicle`) and its scene follows. A death (OG-565) can land in the scene. Before OG-576
the rewind threw "unported: ... (Script::rewind's disable, vt+0x78 at 0x339afa, of the car its Enable staged at the
title's end)".

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-576/arm/`; function ranges from functions.tsv):

- **Which command records the enable.** Script::executeCommand case 21, Enable (0x33b490..0x33b548; matched by its body against the decomp's case 21): findObject of
  the object and of its marker, Vehicle::disable first only for an enabled object with +4 0x400 (a car a rewind kept),
  LevelObject vt+0x74 enable, vt+0x48 SetRotation and vt+0x40 SetPosition from the marker, PhysicAttributes::Init, an
  AIManager::addAI for an NPC or a car with +240 != -1, then `setScriptObjectAction(car, 1)` (0x33b548, `movs r2,#1`).
- **The action list is per script.** setScriptObjectAction 0x33999d ORs the bit into the Script's own std::map keyed
  by the LevelObject pointer (Script objectActions). Script::rewind walks that map from its leftmost node (`ldr r5,
  [r6,#8]`, 0x339a66) to the header, and clearScriptObjectAction 0x3399c5 empties it at the end. rewindRunningScripts
  0x33ec05 rewinds only the scripts of the player's context. A finalized script (Script::finalize: rewind, setState(0))
  is skipped, so only the running route script's own Enable is undone, never an earlier mission's car.
- **Key order.** The map's key 0 is the scene's CinematicStart entry (512, OG-572). It is visited first, so the
  cinematic action (setState(3), setSceneCamera(0), enterMode 2 or 0, setTouchScreenInputs) runs while the car is
  still enabled. The car's entry follows.
- **Action 1** (0x339ade..0x339afe, 0x339be0..0x339c32). For an object of s_type 3 (`ldrb [r0,#0x24]`, `cmp 3`):
  - not Vehicle::isDead (vt+0x54 = 0x307b71, 0x339be2);
  - the object is PlayerTest::getVehicle (vt+0x1c, 0x339c02);
  - flags240 & 0x400 (0x339c1a) and Character vt+0xbc (0x339c26).

  When all three hold, the rewind stores +4 |= 0x400 (0x339c32) and the car stays. Otherwise, and for any other type,
  it calls vt+0x78 (0x339afa).
- **vt+0x78** of Vehicle's vtable (0x4ab1f8, entries from +8, R_ARM_RELATIVE) is Vehicle::disable 0x310fa9; vt+0x74 is
  Vehicle::enable and vt+0x54 Vehicle::isDead (LevelObject's: 0x316e81 / 0x316f55 / 0x2f74f5).
- **Vehicle::disable 0x310fa9.** If the car is not enabled, it returns (0x310fbc). Otherwise:
  - it calls tagForKill(false) for a tagged car (+344 bit 25);
  - it runs the player branch when PlayerTest::getVehicle is the car (0x310fd6). That branch sets the MiniMap's
    followed object. With flags240 & 0x400 and a vehicle word it calls stopDriving(7, true), setAnimation(165),
    CHudManager::walking and CControlManager::exitCar(true). Otherwise it calls enterMode(0, player, 0.3). Then it
    calls setVehicle(NULL);
  - it clears the player's +0xc8 / +0x108 (_SetTarget) / +0x170 / +0x138 when they name the car;
  - it calls stopSiren (the GOT call at 0x311008), _cleanupSounds, cleanupTargetDetection and repair. Then it calls
    vt+0x70 Stop (the velocities), vt+0x80 clean (AIManager::removeAI, the collision body destroyed, the scene node
    hidden) and vt+0xa0 cleanTargets. It stores +0x8c = 0 and raises EvVehicleDeactivated (0x15). It stores +344 =
    0x800000, then calls LevelObject::disable 0x316e81 (+4 &= ~0x403, scene node hidden, GameObjectManager list 0 ->
    2).
- **Position and driver.** Vehicle::disable stores no position: the car leaves the world where it stood, and the next
  Enable places it at its marker. It touches no driver other than the player. The car's AI goes with clean's
  removeAI, and the title-end cars carry no NPC driver.

CityRender before OG-576: `rewindCityMissionAttempt`'s intro branch threw for these titles' scenes.

Now (vulkan.cpp):
- `rewindCityTitleCar` runs after `rewindCityCinematicAction` in the intro branch, for a failure while the intro scene
  of title 3, 4 or 9..11 plays. CityRender's one playback car is the car the title end enabled (spawnVehicle replaced
  the pose).
  - For a seated player (`cityRewindPlayerSeatedInCar`, the same test as the attempt branch), the car is kept with
    `rewindKept` (+4 0x400).
  - Otherwise `cityVehicleDisablePlayer` runs (Vehicle::disable's player statements). Then the car is dropped
    (`playback.vehicle.reset()`, as `rewindFailedAttempt` drops the mission car), its geometry is restored and its
    damage effects are reset (repair).
  - `postLcVehicleActive` follows the kept car (`openingVehicleRetired`), as in the attempt branch.
  - Counters: `titleCarDisables` and `titleCarsKept`.
- The restarted script's marker, title and title end enable the car again at its placement.
- Review toggle `OPENGANGSTAR_OG576_NO_TITLE_CAR_REWIND=1`: the earlier throw.

No pin, smoke or matrix log moved: no earlier run reaches the window (it threw).

Smoke: `--death-smoke-test` now also accepts the script 26 checkpoint (`make_checkpoint 26 3`, matrix case 26:3). Its
next mission is script 26, title 3, so the first title-end car Enable that any checkpoint reaches is the Hummer of title
3, with the player on foot and no earlier failure. Title 4 (case 27:4) would need script 26's whole mission first, and
death18 would need script 25's. The phase is labelled; no harness step sets a script, scene, car or title state:
- after the title, the frames run until the intro scene (`locoNextIntro`) plays with +16 2 and the Hummer enabled;
- `cityDeathSmoke` ("in script 26's intro scene"). The death fails at scene time 800 of 3600 ms; the run's first death
  starts script 91 at the press;
- `cityTitleCarRewindSmokeCheck`:
  - one cinematic action (camera mode 0, the bars-up span and its State0);
  - one title car disabled, none kept, no playback car, post-LC car inactive;
  - script 26 running at its entrance WaitCheckpoint, title index 3, no title, no scene, no lock;
- script 26's marker starts the fade again, and the title end enables the Hummer at the same placement and starts the
  scene again.

Under the toggle the run throws at that rewind.

Open:
- The title end's spawnVehicle replaces CityRender's one playback car. A car the player arrived in is gone from
  CityRender after the title, where the original keeps it (the rewind disables only the script's car). That is the
  existing one-car model of the title end, not the rewind.
- No smoke reaches titles 4 and 9..11 or a seated player (`rewindKept`) in this window. Those paths are the same
  function with the attempt branch's tested seat test (OG-466 unit test).

## OG-573: a failure in a mission attempt of titles 1..3 (Script::rewind's restart at command 0)

Before OG-573, a failure in the attempt of mission titles 1..3 after the intro took `rewindCityMissionAttempt`'s
per-stage branches. These restart a stage in the middle of the mission:
- script 26's guard branch;
- `activatePostLcDrive`, script 25's drive: also taken for script 26 after its guard, for example in the Cooper chase;
- `activateNextMissionVehicle`, script 18's car program.

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-573/arm/`; case addresses from the opcode jump table,
`arm/jumptable.py`):
- ScriptManager::rewindRunningScripts 0x33ec04 is the same as in OG-566:
  - it stores -999 in the fade statics;
  - running scripts of the player's context: Script::rewind, then setState(0) only for a child; frozen or waiting
    scripts: rewind, then setState(2); state 0 scripts are skipped;
  - it ends with Mission::idle.
  The route's main script (state 2, no parent) restarts at command 0, its entrance WaitCheckpoint, wherever the
  attempt stood.
- Script::rewind 0x3399f0 walks the script's action map in key order, then sets commandIndex = 0. Each entry is undone
  as follows:
  - 1: disable, except that the car the player is seated in is kept (+4 |= 0x400);
  - 2: showHighlight(-1);
  - 4: displayOnMinimap(false);
  - 8 / 16: Shop unlock / lock;
  - 32: the kill tag;
  - 64: the race's wanted lock;
  - 128: limitToWeapon(-1) if limited;
  - 256: the placed items;
  - 512 / 1024: the cinematic action.
- What scripts 18, 25 and 26 record:
  - Enable (case 21 0x33b490: action 1), undone by Disable (case 22 0x33b250, unset 1 at 0x33b268);
  - VehicleChasePlayer (37, 0x33afda: the driver's enable, action 1);
  - WaitStolen (89, 0x33a2aa: set 2 / 4 at 0x33a344 / 0x33a350), WaitKilled (87, 0x33a526) and WaitEscape (101,
    0x33a0a2: set 2 / 4 at 0x33a10e / 0x33a118, unset 1 / 2 / 4 when the wait ends);
  - WaitCheckpoint / WaitCheckpointCar (64 / 105, 0x33a8fe: the checkpoint's 1 / 4, cleared when it passes);
  - LimitToWeapon 80 (0x33a67c: set 128 at 0x33a68e) and release 81 (0x33a64c: unset 128 at 0x33a672). Script 18
    limits at 5 and releases only at 139. Scripts 25 and 26 release at the end of each scene;
  - ShopLock 76 / ShopUnlock 77 (script 18 141 / 144: 8 / 16);
  - CinematicStart 15 (512) until CinematicEnd 16.
  No Script::rewind entry stores the player, cash, wanted level or a timer. PlayerTest::Respawn 0x3049e4 (nearest
  Respawn_*, health, wanted 0) runs at GSFailure's press for a death or an arrest, not at a checkpoint. A failed
  condition's press calls none.
- At the restart, every mission car and NPC the attempt had enabled is disabled: the Hummer unless the player is seated
  in it, LC_00 / Juan_00 / Matadore_00, the Locos, the guard (alive or dead), the Cooper and its driver. The restarted
  script enables them again from its later commands.

Now ported (vulkan.cpp, `rewindCityTitleMission`), for a failure with mission title 1..3 that is neither at the entrance
(OG-561) nor in the intro (OG-566 / 572 / 576). It runs, in order:
1. `rewindRunningScriptsOnly`;
2. key 0, bit 128 (tested first, 0x339ab4): the weapon limit (`rewindCityWeaponLimit`): `cityHudLimitToWeapon(-1)`
   when the last LimitToWeapon is the running script's and a weapon is limited. `lastWeaponLimitCommand` is reset,
   because the restarted script runs its commands again;
3. key 0, bit 512 (0x339abc): the cinematic action of a scene the failure caught (`rewindCityCinematicAction`, OG-572).
   A still-pending mission cinematic throws "unported", as in the title >= 4 branch;
4. the Hummer's action 1 (`rewindCityTitleCar`: kept for a seated player, else Vehicle::disable);
5. the fight NPCs (`clearFightOpponents`), the Cooper and its driver (`despawnCityCooper`), and the escape and guard
   marks (2 / 4);
6. CityRender's per-stage programs and flags for scripts 18 / 25 / 26 go back to command 0. For title 1 this includes
   the weapon shop flags. For title 2 it includes `postLcIntroFinished`;
7. `activateRewoundRouteScripts`.

Review fix: the route intro rewind (OG-566 / 572 / 576) also runs `rewindCityWeaponLimit` before its cinematic action.
The intro scenes of scripts 18, 25 and 26 run LimitToWeapon at command 5, so a failure in the scene left the weapon
limited until the restarted scene's release, and the scene dedupe skipped the restarted LimitToWeapon. The original
releases it at the rewind (bit 128). Under the toggle the intro rewind keeps the earlier behaviour. The death smoke's
chase line prints the CHudManager::limitToWeapon calls so far: 6 (LimitToWeapon 5, the intro rewind's release, 5 again
in the restarted scene, its release 28, the Cooper scene's 36 and 48), 4 under the toggle (no release at the rewind,
the restarted 5 skipped by the dedupe).

Counters and diagnostics: `missionScriptRewinds`, `missionRewindStage`, `missionRewindDisabled` / `Kept`,
`missionRewindWeaponRelease`. Review toggle `OPENGANGSTAR_OG573_STAGE_REWIND=1` keeps the per-stage branches.

What moved: no run200 smoke, no pin and no matrix case. None of them reaches this window. The retry smoke (207 cm) is
the opening's script 17 protection failure, mission title 0. Its rebuild branch is not part of this ticket and is
unchanged. The explosion-victims smoke's failure in script 18's drive ends before its rewind.

Smoke: `--death-smoke-test` on the script 26 checkpoint continues after OG-576's rewind. The restarted script runs
through the intro scene, the guard, the Cooper scene and into the chase. With the player on foot inside the escape
distance, the labelled `cityDeathSmoke` kills the player. The rewind then:
- disables aHummer_00 and aCooper_00 (with its driver);
- clears both escape marks;
- releases no weapon limit;
- restarts script 26 at its entrance with title index 3, no programs, no Cooper, no car, the HUD shown and no lock.
Script 26's marker then starts the fade, title and intro scene again with the Hummer at its placement. Under the
toggle, the same death is sent to `activatePostLcDrive` (script 25's drive).

Open:
- Only title 3's chase is in a smoke. Title 1 (script 18 after its intro) and title 2 (script 25 after its intro, where
  the player is seated in the Hummer) take the same function, but no smoke reaches them.
- CityRender's weapon shop lock is `weaponShopUnlocked`, which also selects script 18's stage. A rewind at or after
  command 141 unlocks the shop in the original: LockShop 76 sets entry 8 (0x33a6e6), UnlockShop 77 at 144 adds 16
  (0x33a6c8) without clearing 8, and Script::rewind tests 8 first (Shop::unlock 0x339b24) and 16 only otherwise.
  CityRender sets the flag back to its first-entrance value (locked) instead. Setting it would also move the stage
  selection (the marker, the intro test), so the two need separating first (follow-up).
- The playback car is taken as the script's Hummer. A car the player took instead is dropped unless the player is
  seated in it (CityRender's one-car model, as in the title >= 4 branch).
- LC_00, Juan_00 and Matadore_00 are scene actors only on CityRender (not world objects after their scene), so their
  disable has no CityRender statement.

## OG-591: the weapon shop's lock apart from script 18's stage (shared part)

OG-573's open item: CityRender's `weaponShopUnlocked` is both script 18's stage (the entrance marker,
`routeIntroRunning`, the stage label) and the weapon shop's lock. The shared mission code now holds the lock on its
own, as `RetailShopLock` (retail_mission.h / .cpp). CityRender does not use it yet. The wiring is a vulkan.cpp
follow-up (`build/reviews/OG-591/notes.md`), so runtime output does not move.

The original (llvm-objdump `--mcpu=arm1136jf-s`, `build/reviews/OG-591/arm/`):
- **The lock** is LevelObject +4 bit 0. Shop::unlocked 0x305cc5 reads +4 & 1, the same bit as
  LevelObject::isEnabled 0x31683d. Its only caller is MenuManager::_drawMap 0x2e6c06, which draws only unlocked shops.
  - Shop::lock 0x306341 calls MiniMap::deregisterForMapTracking, then LevelObject::disable (vt+0x78).
  - Shop::unlock 0x3060dd has two branches. When the squared camera distance is above 1e8 (100 m), it sets
    +4 |= 1 and calls GameObjectManager::Add(shop, 1). Otherwise it calls Checkpoint::enable (vt+0x74). Both branches
    then call MiniMap::registerForMapTracking.
- **The first entrance.** ScriptManager::resetGame 0x33ed95 calls Shop::lock (0x33edc8) on every list-0 object of
  s_type 13. New Game and Continue both run it. After LevelObject::Load stores the record's flags, Shop::Load 0x305d81
  neither locks nor unlocks the shop.
  - Script 18 is the only script that names CheckpointShopWeapon_santamonica00 (allscripts.gmap). Its commands are
    141 LockShop, 144 UnlockShop and 146 WaitCheckpoint.
  - So the shop is locked from the start until 144.
- **The action map.** Script::setScriptObjectAction 0x33999d records three shop actions:
  - LockShop 76 sets 8 (0x33a6e6);
  - UnlockShop 77 sets 16 (0x33a6c8);
  - WaitCheckpoint 64 / 105 on a Shop source (s_type 13, 0x33a9bc) calls Shop::unlock (0x33b7ec) and sets 16
    (0x33b7f6) on every run.

  No unsetScriptObjectAction call passes 8 or 16 (all 56 call sites checked: 27 set, 29 unset), so 8 stays set
  after 144 and 146.
- **Script::rewind 0x3399f1** walks the map only for a script that is not ended (isEnded 0x339a06, beq 0x339a0c). The
  shop statement is: bit 8, Shop::unlock (0x339a80 / 0x339b24); else bit 16, Shop::lock (0x339a84 / 0x339bca).
  clearScriptObjectAction (0x339a10) then drops the map in both cases.
  - A rewind of script 18 before 141 leaves the shop as resetGame left it: locked.
  - A rewind at or after 141 unlocks it, including 141..143, where the shop is still locked before the rewind.

`RetailShopLock` ports these statements:
- `unlocked`, `lock`, `unlock`;
- `resetGame`, for resetGame's Shop::lock;
- `scriptCommand(script, opcode)` for 76 / 77 / 64 / 105. It calls Shop::lock or Shop::unlock and records 8 or 16.
  Any other opcode throws;
- `rewind(script, ended)`, the shop statement, then the entry's clear;
- `actions(script)`.

Tests (`retail_mission_lifecycle`):
- After resetGame the shop is locked, whatever the record loaded with.
- For every command k of script 18 (its 200 commands; with `--assets` the decoded script's own count), commands
  0..k run, then the rewind:
  - before the rewind, the shop is locked before 144 and unlocked from 144 on;
  - the entry is 0 before 141, 8 for 141..143, and 24 from 144 on;
  - after the rewind, the shop is unlocked exactly when k >= 141, and the entry is gone.
- An ended script's rewind does not unlock the shop.
- Bit 16 alone (64, 77 or 105) is locked by the rewind.
- Another script's rewind does not touch script 18's entry.
- With `--assets`, allscripts.gmap's commands naming the shop are exactly 18:141 LockShop, 18:144 UnlockShop and
  18:146 WaitCheckpoint, and the sweep runs over them.

Open (follow-ups in the notes): both closed by OG-611 (section below).
- CityRender's wiring: done in OG-611, except the map gating (CityRender draws no shop map icon from the lock).
- Continue: done in OG-611. `requireCheckpointResetState` now also checks that this lock is locked after every handoff.

## OG-611: the weapon shop's lock on CityRender

CityRender now keeps OG-591's `RetailShopLock` for the weapon shop (`CityRender::weaponShopLock`, vulkan.cpp). Its
calls stand where the original's Shop::lock / Shop::unlock / Script::rewind run. The addresses were re-read with
llvm-objdump --mcpu=arm1136jf-s on libsanangeles.so (port/build/reviews/OG-611/arm/).

| Original | CityRender |
|---|---|
| New Game: loadScript's loadGame, resetGame 0x33ed95, Shop::lock 0x33edc8 on each list-0 Shop | `weaponShopLock.resetGame()` where the CityRender of a New Game is made |
| Continue: LoadAndApply's resetGame(true, -1) 0x344734 | `resetGame()` in `restoreOpeningCheckpoint` |
| 18:141 LockShop 0x33a6d2 (Shop::lock 0x33a6dc, set 8 0x33a6e6) | `scriptCommand(18, 76)` at the weapon shop cinematic's end (CityRender's shop program starts at 142) |
| 18:144 UnlockShop 0x33a6b4 / 18:146 WaitCheckpoint on the Shop (Shop::unlock 0x33a6be / 0x33b7ec, set 16) | `setShopUnlocked(name, true)`: the stage flag, then `scriptCommand(18, opcode)` with the running command's opcode (77 or 64; any other throws) |
| Shop::lock from that program (`unlocked == false`) | throws: only 141 locks the shop, and it is not in that program |
| A title-1 failure: rewindRunningScripts, Script::rewind 0x3399f1 (bit 8: Shop::unlock 0x339b24, else bit 16: Shop::lock 0x339bca) | `rewind(18, false)` in `rewindCityTitleMission`'s title-1 block, before the stage flags go back to command 0 |
| Script 18's end: Script::finalize 0x339c81, whose rewind skips the walk (isEnded 0x339a06) | `rewind(18, true)` at the LC closing scene's end |
| Shop::Update 0x305f5d looks for the player only on an enabled Shop | the entrance press (both CityRender sites) is gated on `weaponShopLock.unlocked()` |

The marker, `routeIntroRunning` and the stage label still read `weaponShopUnlocked`, which is script 18's stage.

**Continue after script 18: the shop is locked, as in the original.**
- ScriptManager::loadGame 0x33ef25 calls LoadAndApply (0x33ef62). LoadAndApply calls resetGame(true, -1) at 0x344734,
  whose GetFirst(0) walk locks every s_type 13 object (`cmp r3, #0xd` at 0x33edc2, Shop::lock at 0x33edc8).
- GS3DStuff::load loads the objects (loadCityGameObjects 0x2dfc9c / 0x2dfeae) before loadScript (0x2e0330). Nothing
  after it enables a Shop.
- None of LoadAndApply's callees reaches a LevelObject (SAVES.md's block table; its `bl` list in
  arm/SaveGame_LoadAndApply.txt).
- Block 15 restarts only root scripts whose state is not 0. Script::finalize sets script 18's state to 0
  (setState 0x339c90), so script 18 is not restarted.
- The Shop::unlock callers are only 0x339b24 (rewind), 0x33a6be (77) and 0x33b7ec (WaitCheckpoint). Every one is a
  command of a script naming the shop, and only script 18 names it (OG-591's scan).
- LevelObject::enable's direct callers are 0x2f19e6, 0x2f756e (Checkpoint::enable) and 0x30bb72 (Vehicle::enable)
  (arm/census_enable_shoplock_shopunlock.txt).

So after any handoff past script 18 the weapon shop cannot be entered. `requireCheckpointResetState` now checks this
too: the new `RetailCheckpointCityState::shopLockUnlocked` must be false after every handoff (tests/retail_save.cpp
rejects true). Its `shopUnlocked` stage check is unchanged.

**The script 27 / 28 restock (OG-437): a harness deviation.** Those steps run after a Continue. In the original the
restock cannot happen there, because the entrance press finds a locked Shop. Without a restock, cp25:2, cp26:3 and
cp28:5 still pass, but cp27:4 dies in script 28: 192 vitals at its start, against 280 lost with the restock
(logs/matrix/og607m-noshortcut). The restock was the step's own choice, not game logic. So the step now:
1. prints that the shop is locked after the Continue;
2. unlocks the Shop's lock (a labelled harness shortcut);
3. restocks as before;
4. locks it again.
The default matrix moves by exactly that one printed line per restock. `OPENGANGSTAR_OG611_LEGACY_SHOP_LOCK=1` gates
the entrance on the stage again and drops the shortcut, which restores the old output byte for byte.

Why this deviation (OG-611 review): the shortcut is in `restockAtWeaponShop`, inside the `--opening-smoke-test` steps
only, so no normal run reaches it. It leaves the lock as it found it, and its line says it is a harness shortcut. The
cp27:4 failure without it is the step's scripted punch fight, not a game defect: after the Continue the player has
300 vitals (Respawn) and no vest, and script 27's fight costs 108 of them. A retry after the death in script 28 (the
title failure's rewind and Respawn) is the retail-possible path, but it would replace the whole script 28 part of the
cp27:4 log and needs a death branch in the step. The shortcut is the smaller change.

**Smoke hook.** `OPENGANGSTAR_OG611_SHOP_REWIND_SMOKE=1` with `--death-smoke-test` on the script 18 checkpoint:
1. At the weapon shop approach (after 141) the lock is locked with bit 8. The player dies there (cityDeathSmoke).
2. The title-1 rewind's Script::rewind unlocks the shop and drops the entry. The stage goes back to command 0.
3. An E press at the entrance opens the shop. The run then ends.
With the legacy toggle, the same press leaves the shop closed. Without the hook, no smoke reaches a title-1 failure
after 141.

Mutations:
- Without `rewind(18, false)` the hook fails: "Script::rewind did not unlock the weapon shop".
- Without the `shopLockUnlocked` test in requireCheckpointResetState, retail_save fails: "A broken reset value passed
  the Continue reset-state check".

Open:
- Shop::lock / unlock's MiniMap (de)registration and the far branch's GameObjectManager::Add(shop, 1) are not modelled
  (OG-591). CityRender draws no shop map icon from this lock.
- The shortcut stands in for a retail-possible way through script 28 after a Continue at cp27:4: a retry after the
  death, or a better fight.

## OG-650: the retail session's last-used-car relocation and weapon tutorial

Two statements of the retail session's `RetailWorldScriptManagerHost` (world_host_script_manager.cpp) that threw. This
closes the "retail session" item under OG-495's Open list.

**`ScriptManager::setState` 0x33f1ed, 0x33f2c0..0x33f48e** (states 1 and 4 with PlayerTest +0x13c set). The original is
described under OG-495. The body is `retailRelocateLastUsedVehicle` and the SpawnPoint walk
`retailNearestFreeParkedCarPoint` (world_host_script_manager.h), templates over the owner of the car and of the points.
The session's owner is `RetailWorldScriptManagerSessionBinding::relocateLastUsedVehicle`:

| Original | Session |
| --- | --- |
| +0x10 scene node, vt+0x48 isVisible | `RetailVehicle::sceneNode()->root().visible()` |
| +0x2b8 driver, then `Mission::getState` == 4 | `driverObject()`, `RetailMission::getState` (a NULL Mission throws) |
| +0x1c name, +4 & 0x400 | `name()`, `flags()` |
| `GS3DStuff::getSceneOctTree` +4 roots, root +8 | `RetailVisibilityOctTree::roots()`, `RetailSpawnPointSystem::point` |
| `(s_playerTest + 4)` vt+0x30 | `RetailPlayerObject::getPosition` |
| `SpawnPoint::hasCloseNeighbors` 0x306d2d | `RetailSpawnPoint::hasCloseNeighbors` |
| `PhysicAttributes::GetHeight`(pos, 0, false) 0x31ff49 | `RetailWorldVehiclePhysics::height` |
| vt+0x48 SetRotation, vt+0x40 SetPosition | `RetailVehicle::setRotation`, `setPosition` |

Every exit is the +0x10 store. No free point is still a throw: the original reads +4 of the NULL best point (0x33f45a).
The retail city does not reach it: its octree holds 182 type-11 points, 181 of them free in the loaded test session, and
at least 108 of them are more than 20 m apart, so blocking all of them needs at least 108 list-0 objects.

**`ScriptManager::update` 0x33f708..0x33f784.** `showWeaponTutorial` runs `MenuManager::setTutorialIds`(0x3074, 0x3075),
`push`("Tutorial", true), `CHudManager::blink`(6) and stores PlayerTest +0x17f = 1. There is no popAll: the menu depth is
<= 0 at that point (0x33f710).

**Tests** (tests/world_host_script_manager.cpp). The `weaponTutorial` and `weaponTutorialMission4` traces now match to
their last row. With the retail data, the host also runs over a loaded `RetailWorldSession`: the tutorial through
`RetailScriptManager::update`, and the car that `Menus::ServiceCarRental` stores in +0x13c through states 1 and 4.

**Open**

- CityRender still does not show this tutorial (it has no ScriptManager::update tutorial step); OG-601 covers script
  commands 47 and 48 only.

## OG-659: authored yaws were mirrored

**Original.** Every authored rotation (a level record's three rotation ints, a marker's Transformation) becomes a
quaternion through `quaternion::set` 0x2185c9 (degrees times pi / 180, Euler), and the scene draws it with
`quaternion::getMatrix_transposed` 0x1c7f4d. So an authored yaw t faces (-sin t, -cos t): `LevelObject::GetFront` 0x31782d
and `Transformation::GetFront` 0x30794d give the same. The ARM code was run for 0, 30, 45, 90, 135, -175 and 180 degrees
(`build/reviews/OG-646/review/logs/yaw`).

**The bug.** A CityRender pose yaw y faces (sin y, -cos y), and CityRender used the authored number as the pose yaw. Every
authored yaw that is not a multiple of 180 degrees was therefore mirrored: parked cars across their bays, traffic, NPCs,
staged mission cars, the player after a teleport, checkpoint models, and the traffic test of `canSpawn`.

**The fix.** Pose yaws keep their meaning; records keep the authored number. The conversion is at the boundary, in
city_assets.cpp:

| Function | Use |
| --- | --- |
| `authoredPoseYaw(t)` = -t | an authored yaw as a pose yaw |
| `poseAuthoredYaw(y)` | the inverse, where a live pose is written into an authored field |
| `authoredPoseRotation({x, y, z})` | the whole rotation as `placementTransform`'s angles |
| `authoredPoseHeading({x, y, z})` | a character's heading at a tilted marker |

`rotationDegrees`, `targetRotationDegrees` and a SpawnPoint's `rotation` are always authored. `CityRender::SpawnPose::
rotation` and every `yaw` are pose angles.

**Tilts.** `placementTransform` is Rz Ry Rx and the original scene matrix is the transpose of Rz Ry Rx, so an authored X or
Y tilt had the wrong sign too. Five retail records have one: SpawnParkedCarSU_11, _12 and _13 (1 degree),
Marker_C2M9van01 (159, 0, -85) and Marker_C2M10Loco05 (-180, 25, 175). `authoredPoseRotation` gives the original matrix for
all of them (ARM comparison, largest element error 4e-7). The physics tilt `chassisTilt` was already right: it equals
`Vehicle::stepPhysic` 0x3116dd's yaw * pitch * roll. A car that becomes the CityPlayback car drops the SpawnPoint's tilt,
because stepPhysic rebuilds the root rotation from the wheels.

At Marker_C2M10Loco05 the original front points to (-0.079, -0.996), the opposite of what the Z angle alone gives, because
the 180 degree X rotation turns the character over. A character placed there takes the heading of that front.

**Sniper and FPS aim.** `PlayerTest::SetRotation(GetRotation() * quaternion(0, 0, angle))` is a rotation of the same kind,
so `rotatePlayer` now subtracts the angle. Before, D and a drag turned the player the wrong way.

**Parked cars that start inside the collision** (`retailDoorParkedSpawnDepenetration`, now over all 182 parked points):

| Point | Mirrored heading | Authored heading |
| --- | --- | --- |
| 175 SpawnParkedCar_21 | in a Jump, 163.4 cm | in a Jump, 40.1 cm |
| 182 SpawnParkedCar_28 | own local cliff, 6.1 cm | own local cliff, 41.1 cm |
| 183 SpawnParkedCar_29 | own local cliff, 44.2 cm | own local cliff, 79.2 cm |
| 184 SpawnParkedCar_30 | own local cliff, 30.4 cm | own local cliff, 32.8 cm |
| 185 SpawnParkedCar_31 | own local cliff, 51.2 cm | own local cliff, 54.0 cm |
| 189 SpawnParkedCar_35 | in a building's Plane, 43.0 cm | clear |
| 709 SpawnParkedCarBH_26 | clear | own local cliff, 3.5 cm |
| 2746 SpawnParkedCar_35 | in a building's Plane, 11.8 cm | clear |

The ContactFilter refuses the spawn pair at all six remaining points, so the original leaves those cars where they are and
so does the port. The conclusions of OG-419 hold: the basketball-court cars stay nose-in. The table in VEHICLE.md
"OG-419" has the authored headings.

**Tests.** `checkAuthoredYaw` (tests/city_collision_world.cpp) checks each kind of placement at 30, 90, -90, 135 and -175
degrees against the original relation, the aim's turn direction, the tilted records, and `chassisTilt`. `retailDoorAuthoredYaws`
(tests/city_collision_assets.cpp) checks nine retail records: each stands along or square to its nearest kerb or building
edge within 3 degrees, and the mirrored heading is at least 18 degrees off.

**Diagnostic.** `OPENGANGSTAR_OG659_LEGACY_MIRRORED_YAW=1` brings the mirrored conversion back. The regression pins that
depend on headings (the opening billboard pose, checkpoint 31's random streams) and the side of the OG-524 smoke's officers
follow it, so the shipped exe then gives the output of the version before OG-659.

**Open.** The original draws a character enabled at Marker_C2M10Loco05 with the marker's X and Y tilt until its first own
rotation. CityRender draws it upright from the start (`actorTransform` keeps the actor record's tilt, not the marker's).

## OG-671 / OG-619: released cars stay, and one removal path for a car that leaves

**The stop (OG-671).** A player who finished script 19 seated in aPimpCarF_00 ended the game. CityRender dropped the car when
the closing started, and the scene's MoveTo(Player) then ran `PlayerTest::stopDriving` on a car that was gone ("aPimpCarF_00 is
not the production car").

**The original.** Release (opcode 23, 0x33b322) is `LevelObject +4 |= 0x400` (0x33b33c..0x33b346) and nothing else, unless
blocking commands are being skipped (0x33b330): then it is vt+0x78, `Vehicle::disable` (0x33bc40..0x33bc48). The order in script
19 is 109 Release(aPimpCarF_00), 110 cinematic start, 112 MoveTo(Marker, Player). `PlayerTest::teleportTo` 0x304894 calls
stopDriving 0x304701 for a seated player, so he leaves a car that is still there. `GS3DStuff::checkForDespawn` 0x2dd0c1 removes
a released car later: not while PlayerTest +0x170, +0x138 or +0x13c names it (a living car, 0x2dd29c..0x2dd2c2), otherwise at a
squared distance of 32397042 from s_outterCenterCar. `GameObjectManager::despawn` 0x316579 of a named car is vt+0x78,
`Vehicle::disable` 0x310fa9.

**Now.** `releaseCityScriptCar` stores the released bit at the four closings that dropped the car: script 18 192 (aHummer_00),
19 109 and 29 158 (aPimpCarF_00), and 31 262 (aVan_00, where the player stays seated and drives on). `cityReleasedCarCheck`
removes the car as it already did for script 30's Cooper.

Script 18's Hummer is therefore still there when script 25 starts. An Enable (case 21) of a car that is still enabled with
the released bit runs vt+0x78 `Vehicle::disable` first (0x33b4aa..0x33b4b6, 0x33c150..0x33c156), then enables it at the
marker. So 25 6 Enable(aHummer_00) puts a player seated in it on foot and stages the Hummer at Marker_Hummer_LC for the intro
scene, and a failure in that scene disables it (Script::rewind's action 1). `bindMissionVehicle` does the same for scripts 20
and 27, whose car the script before released. Open: when that Hummer is gone (a Continue, or despawned by distance), the
intro scenes of scripts 18 and 25 only draw the Hummer; its Vehicle exists from the scene's end.

**One removal path (OG-619).** `disableCityPlaybackCar` is Vehicle::disable for the CityPlayback car. `leaveCityPlaybackCar` is
its part that makes everything let go of the car: the PlayerTest branch and +368 / +312, the player's +0xc8 / +0x108, the
DriveWell adapter's repair, `Vehicle::cleanTargets` 0x30a491 (the police's and the fight NPCs' +260 / +196 / +188, every other
Vehicle's +0x8c) and the car's own +0x8c. All sites use them: a released car's despawn and forceDespawn(3), script 25 75
Disable(aHummer_00), the end of script 36, the rewinds, and `bindMissionVehicle` when another car takes the place.
`despawnCityCooper` and `disableCityRaceRival` run the same target rows for the two cars outside the playback slot. Before, only
the rewinds ran the player branch and nothing ran cleanTargets, so a police NPC could keep a pointer to a destroyed Vehicle.

**Arriving seated.** A player can drive the car one script leaves to the next script's entrance. Enabling the next script's car
replaced the car under him, which also ended the game (script 26 in a parked car, script 19 in the van) or left the door feed in
a car he no longer held (script 29). `bindMissionVehicle` now takes him out first.

The one-car limit's deviations listed here before (the seated player put on foot by Enable, a car that goes when another one is
taken, script 36's wreck) are gone with OG-579 below.

**Tests.** `--arrive-seated-smoke-test` (matrix suffix `+seated`) runs a Continue smoke with the player arriving in the car the
script before leaves, and in the same car at the later WaitCheckpoints of scripts 29, 30 and 36. Script 19 ends seated. Its end
also checks that a removal clears planted +312, +368, +260 and +0x8c words. Script 31 goes on, seated in the released van with
police targeting it, into script 19. Scripts 20 and 33 end with the entry of a parked car, beside which the script's car
stays (OG-579). Script 32 has no such case: its
entrance is a CheckpointWalk, which refuses a seated player (message 0x3024).

## OG-579: a parked car before script 18

**The stop.** After a Continue at script 18, or after the payphone mission, taking a parked SpawnPoint car ended the game: first
because CityPlayback already held the opening car, and with that car out of the way because `CityPlayback::drive` still waited
for the opening's vehicle tutorial (`nextMissionVehicleActive` is only set when script 18's intro ends).

**Now.** No script needs a car there. Script 17 is over (`openingMissionsPaid[0]`) and script 18 waits at its entrance
WaitCheckpoint, which names no car. `cityPlaybackCarEntry` therefore lets the opening car go and sets
`CityPlayback::openingCarLeft`: `drive()` steps the parked car without the tutorial gate, the opening car is neither placed nor
drawn again, and the end of script 18's intro stages the Hummer as before. A failure at the entrance wait keeps the parked car
(OG-561).

**Test.** `--park-car-smoke-test` (matrix suffix `+park`) at checkpoint 18 takes a parked car, drives it, arrives at the entrance
seated in it and plays script 18.

## OG-579: every script car lives on, whoever drives what

**The original.** A car is a Vehicle in GameObjectManager's lists; the player's car is only a pointer (PlayerTest +0xc0, +312,
+316, +368). Taking a parked car changes nothing for the car a script enabled:

- ProtectCar's evaluate 0x3376b9 reads its own Vehicle: it fails when isDead 0x307b71 (vt+0x54, health <= 0) and the
  exploded byte +0x1a5 are both set.
- WaitStolen (89, 0x33a2aa) compares the name (+0x1c) of the player's getVehicle with the command's. A SpawnPoint car has no
  name, so the wait goes on. WaitCheckpointCar (105) compares the player's car with its own object (0x33c5ba); meanwhile it
  highlights and marks that object (0x33c5c2, 0x33c5d0) and disables its checkpoint (0x33c5f8).
- Release (23), Disable (22), Enable (21), MoveTo (24), StopObject (99), WaitKilled (87) and DestroyCar (106) use
  `ScriptManager::findObject(name)`.
- `GS3DStuff::checkForDespawn` removes a released car by distance only; Script 36's aPickup_00 and script 33's aLincoln_00 are
  never released and stay.

**Now.** `CityPlayback::vehicle` is the car the player drives, or the running script's car while he is on foot.
`CityPlayback::leftCars` holds every other level car by name (`CityLeftCar`: its actor, its pose with the same Vehicle and body,
and the released bit); a SpawnPoint car goes back to its slot. `CityPlayback::namedCar` finds a car by name wherever it is, and
everything that names a script's car goes through it. `leaveCityCarInWorld` and `takeCityLeftCar` are the two moves between the
places; neither touches the Vehicle. `settleCityScriptCar` makes the running script's car (`CityRender::scriptCar`) the
CityPlayback car again when the player is on foot, because the scripts' stages move, stop and mark it there.
`disableCityLevelCar` is OG-619's removal path for a car in either place. A left car is stepped, hit, damaged, burnt, exploded,
drawn (each level car has its own geometry binding, `CityRender::levelCars`), marked on the minimap and entered like any other.
Enable of a script's car while the player sits in another one places it beside him (`spawnCityScriptCar`): he keeps his car
until the script's MoveTo(Player), or for good after 29 21, which has none. The car he is walking to (+368) and the one he is
getting out of count as his too. An enter press during that walk only ends it (PlayerTest::initDriving 0x301911) and chooses
no other car. A PlayerTest word that names a car which is no longer the CityPlayback car (+312, for the rest of the frame after
he got out) resolves to that car's Vehicle, in `leftCars` or in its slot (`cityPlayerLevelObject`).

Script 17 is covered too: from its Release(aLincoln_00) (49) on, the player can take a parked car in the payphone fight. Before
that no SpawnPoint has spawned a car.

**Open.**

- After a Continue the original has every level car disabled (+4 0x244). CityRender still draws the opening car at checkpoint 18
  until the player takes another one; then it goes (`openingCarDisabledAtLoad`).
- When the player takes another car within about a second after the script's car exploded as the CityPlayback car, the
  smoke and fire particles still in the air vanish at once. An exploded car emits no new ones, and the burst plays on.
- Script 26's Cooper and script 33's rival are cars of their own owners and cannot be entered.
- Without the Hummer the intro scenes of scripts 18 and 25 only draw it (OG-671).

**A parked car that despawns while the player gets out of it (OG-690).** `Vehicle::OnDespawn` 0x310e75 asks
PlayerTest::getVehicle (0x310ee6) and, when it still names the car, calls PlayerTest::setVehicle(NULL) (0x310f88): the word goes,
with no stopDriving and no camera change. A living car the player drove last is kept (+0x138, +0x13c, +0x170), so this happens
to a wreck whose fade ends. `cleanCitySpawnCarTargets` does the same; the exit's door clip ends with the car, so the control lock
it holds is released then, and the door feed puts the player on foot.

**Tests.** `+park` at 18, 19, 20, 25, 26, 27, 29, 30, 31, 33 and 36, and `--opening-retry-smoke-test --park-car-smoke-test` for
script 17. With the script waiting for its car the player takes a parked one. Checked: the script's car is the same Vehicle
where it stood, found by the commands' world calls, stopped and released alone, drawn, damaged and rammed by the player's car;
WaitStolen goes on waiting; WaitKilled's marks stay (36). Script 19 then loses the car (ProtectCar fails the mission, the rewind
disables it and leaves the player his own car) and starts again with a skipped intro; script 20's player dies in the parked car.
In the other cases he gets out, takes the script's car and plays the mission to its end.

## OG-686: taking a traffic car from its driver

Before this the enter press beside a traffic car ended the game. Listings: `port/build/reviews/OG-686/arm/`.

**Original.**

- **Which car.** GS3DStuff::checkVehicleProximity 0x2dc715 stores the nearest car in PlayerTest +312: |dx|, |dy| and |dz| each
  below Vehicle +928, and one clear door at least. When the nearest car is dead (0x2dc88e) +312 is NULL, however near another one
  is. No speed, lock, fire, police or mission test exists. PlayerTest +316 / +320 hold the chosen door.
- **The walk.** PlayerTest::initDriving 0x301911 starts it and raises EvNPCVehicle(10) (0x30531e). A civilian VehicleController
  goes to state 4 and stands from then on, also after the player gave up: its table has no row out of state 4. A
  CopVehicleController goes to state 8, which without a target does not stop the car. A car that leaves the range first makes +312
  NULL, which cancels the walk. A second press cancels it as well, and that branch runs justStoleCar: the car counts as stolen.
- **The driver** exists from the opened door on. PlayerTest::updateCarInteraction case 1 stores GS3DStuff::s_vehicle, and the
  next GS3DStuff::update (0x2e07ba) runs Vehicle::initializeDriver 0x30a8bd: only for a car an AI drives (+344 0x800) without a
  name. He has the car's +968 metatype (48 in a police car, 104 in the ambulance), or the one GameObjectManager::spawnNPC
  0x316215 draws. A police car holds this one officer; no car has passengers.
- **The pull-out.** At the left door +372 runs 2, 12, 13, 3, 4, 5: the player plays clip 26 or 28 and the driver 30 or 32. At the
  right door it runs 2, 12, 3, 4, 13, 5: the player sits down first and the driver leaves by his own door with clip 7. An empty
  car runs 2, 3, 4, 5. A driver of metatype 48 raises EvPlayer(8), which makes the player wanted (level 2 at least). Any other
  driver changes no wanted level.
- **The driver afterwards.** Character::hijacked 0x2f64b9 at his clip's end: +188 = NULL, collisions on, clip 164, a shout. When he
  has got up, AIManager::addAI(npc, 9) and EvNPC 22 decide by NPC +428: a passive one flees (state 5), an aggressive one and an
  officer attack (state 8). Character::throwOutDriver 0x2f4cf9 is an NPC's own carjacking, not the player's.
- **The car afterwards.** Vehicle::startDriving 0x311180 raises EvVehicleDeactivated (21), clears +344 0x800 and sets 0x10. So a
  car the player leaves has no controller and gets no new driver. justStoleCar 0x301759 counts stats 21 and 29 once per car.

**Port.** `cityPlaybackCarEntry` binds the traffic car as it binds a parked one (`bindCitySpawnPlaybackCar`); its controller goes
on until startDriving. `initializeCityDoorVehicleDriver` is initializeDriver's call and shares `citySpawnNpcInVehicle` with the
police crew. `stepCityDriverPull` carries the two animation ends the door feed has no phase for.
`CityPlayback::pedestrianSetAnimation`, `cityPedestrianHijacked` and `MeleeNpc::addNpcAi` are the driver's side, over the shared
`retailCharacterHijacked`. `releaseCityUnusedSpawnCar` gives a car whose walk ended before the door opened back to its SpawnPoint.
A punch on a car is Vehicle::applyDamage(5) (OG-672). Vehicle::immobilize 0x30a231 / mobilize 0x30a3e5 and justStoleCar now act
on every player car's own Vehicle; `OPENGANGSTAR_OG686_LEGACY_CAR_HOST=1` (diagnostic, implied by the legacy exit) turns that off.

**Deviations and open points.**

- CityRender draws a driver in a mesh slot reserved at the load. With none idle, the farthest pedestrian of his metatype despawns
  for him; when every one of them sits in a car the car has no driver (`driversNoSlot`).
- Only a traffic car uses the original's range box; every other car keeps 350 cm and 180 cm in height (OG-332).
- An unarmed attacker of the seated player holds where he is: NPC::goToVehicle, his own carjacking, is OG-595. That includes an
  aggressive driver without a gun and the police driver.
- The player is no longer drawn while he sits in a SpawnPoint car (hideMesh 0x300d85), nor in a level car since OG-703.
- SpawnPoint cars open and close their own doors since OG-546 (VEHICLE.md).
- A driver, a police crew or the player who leaves a car high above the ground is on the ground at once, as PhysicAttributes::
  GetHeight 0x31ff49 puts him there (OG-662). The player's exit first tries the two sides with ground in reach and no wall between;
  with neither it takes the nearest ground, because PlayerTest would otherwise wait in +372 8 with the controls locked.
- A player whose health reaches 0 in the two frames before he sits (+372 13 at the right door, or 5) takes the death clip into the
  seat, where PlayerTest::Update returns before updateAnim (+0xf0 0x800, 0x304f92). In the original the clip never ends and no
  failure follows. OG-700: `CityPlayback::updatePlayerDeath` makes him dead at once, and the normal failure follows.

**Tests.** `--take-car-smoke-test` (matrix suffix `+jack`, ctest `take_traffic_car`) at checkpoint 18: a cancelled walk, the left
door, driving, leaving and entering again, the right door, a police car whose driver needs another officer's slot, and a dead car.
At a later checkpoint the player takes, drives and leaves a traffic car beside the script's own one, which then carries the mission
on; checkpoints 28:5, 32 and 37 have no such car, and the test fails there. The harness places the player at the door and holds the right-door car and the police car until their doors open.
`OPENGANGSTAR_OG686_SOAK=<seed>:<frames>` runs random thefts instead. `verifyThrownOutDriver` (tests/city_collision_vehicles.cpp)
covers the seat, the throw, hijacked, both controllers, the punch, and a car 20 m above the ground, whose driver and player both
come to the ground.
## OG-694: the attacked target of a SpyTarget mission (retail session)

`MissionConditionStayBetween` (opcode 100 SpyTarget) is the only mission condition that is an IEventReceiver. Its
constructor 0x337eb4 attaches `this + 4` to event 16 (EvNPC) of the Application's EventManager (0x337f06), its
destructors 0x338094 / 0x338110 detach it, and `onEvent` 0x337d5c stores +0x14 = 1 when the event's state is 9 and its NPC
is the target (+8). `evaluate` 0x337db8 answers false on that byte (0x337dce) before it reads a position. State 9 comes
from one place, `NPC::notifyAttacked` 0x2fed44, whoever attacks.

- The retail session binds `RetailStayBetweenEvents` to its condition list: a StayBetween is attached to the session's
  EventManager while it is registered. Before, nothing was attached, and only the target's death or the distance failed the
  mission.
- The failure has no reason line. The condition does not override `IMissionCondition::cause` 0x336a6c (-1), so
  GSFailure::draw2d shows the caption 0x304d (MISSION FAILED) alone.
- Scripts 1 (YakuzaB_00) and 25 (Loco_00) spy on NPCs. Script 37 spies on aPickup_00, a Vehicle. No EvNPC 9 ever names a
  Vehicle, so attacking that pickup does not fail the mission through this event, in the original or here.
- Script 1's ring is 2005 to 2230 cm and most guns reach 2000 cm: in it, only the weapons 7 (4000 cm) and 8 (13000 cm) can hit
  the target.
- CityRender: OG-697 below.
- Not modelled: the constructor's LevelObject::showHighlight(0) and the destructors' showHighlight(-1).

`world_host_script_manager_assets` checks the attach, the target and state compares, the failure and the detach on the
loaded session.

## OG-697: the attacked target of a SpyTarget mission (CityRender)

Which scripts: CityRender reaches script 25 (its tail 98..113, SpyTarget(Loco_00, 2000, 200)). It never reaches script 1: a save
with script 1 running stops with "restored running script(s) [1], which no production Script VM site runs". Script 37's target
is a Vehicle, which no EvNPC 9 names (OG-694 above).

Cause: the tail's Locos were positions of the mission scene only. They had no Character, so no shot, punch, car or explosion
could reach them and nobody raised the event.

- `CityPlayback::followSpiedTarget` gives each target of the tail's conditions a Character (`CityFightOpponent::spied`) at the
  place where the scene has him, each time Mission::update evaluates his condition. The scene still moves and draws him: he has no
  NPC::Update and no controller. The tail's end, a retry and a rewind remove him.
- His body walks (`CityCharacterBody::walk`) and is not placed again: Character::SetPosition's Refilter in every frame would end his
  contact with a car's sensor, _processAIFlags would not brake, and traffic would run him over and fail the mission.
- Everything that reaches a fight NPC reaches him: the attack button's lock (PlayerTest::getAttackableTarget), the punch, the
  shot's ray, a car's contact and an explosion. All end in NPC::applyDamage 0x2fed90 and NPC::notifyAttacked 0x2fed44, the only
  place that raises EvNPC 9.
- `MeleeNpc::raiseNpcEvent` passes his event to the WantedLevelManager and then, for the value 9, to
  `RetailMissionConditions::targetRemoved`, which is MissionConditionStayBetween::onEvent's byte +0x14. The next evaluate fails
  the mission, without a reason line, as in the retail session.
- A punch reaches 150 cm and the ring starts at 200 cm. In script 25 the distance has failed the mission before a punch can land,
  in the original too. The unit test proves the punch with a wider ring.

Deviation: the target shows no hit clip in the frames before the failure screen, because the scene draws him.

Tests: `city_collision` (tests/city_collision_spy_target.cpp: punch and explosion on the target and on somebody else, nobody
attacked, the end of the tail) and `city_collision_vehicles` (a car's sensor keeps the walking target). Automated runs of checkpoint 25:2 with `OPENGANGSTAR_OG697_SPY=shot|car|blast|none`
(city_spy_target_smoke.cpp): each attack fails the mission inside the ring and brings the failure screen; "none" plays on.

## OG-736: the wanted level after a death in a mission title

The port does what the original does. The level can come back after the Respawn, and it comes from the intro scene:

| Step | Original | Level | Saved |
| --- | --- | ---: | ---: |
| The mission starts | Mission::start 0x33651c: resetWantedLevel | 0 | 0 |
| A crime in the title | EvPlayer | 2 | 0 |
| The title ends while the death clip plays; the scene starts | setState(1) 0x33f292: store, reset, lock(0) | 0 | 2 |
| GSFailure's press | PlayerTest::Respawn 0x304a48: +8 = 0 | 0 | 2 |
| The rewind | Script::rewind 0x339b4c: setState(3): unlock, restore 0x33f3e2 | 2 | 2 |
| Script 91 plays | its CinematicStart and CinematicEnd: store, restore | 2 | 2 |

If the clip ends before the scene starts, nothing was stored and the level stays 0. The values are the original
WantedLevelManager code's under unicorn (`build/reviews/OG-734/arm/og736_oracle.py`); `retail_wanted` checks the port against them.

## OG-748: the script checks of the retail session

`--session-script-smoke-test <script>[:<case>] --retail-session` (session_script_checks.cpp) writes a save in which only that
script waits, continues it and takes the script through its stages: `Script check N: RESULT ended|stands|failed|error`. Exit
code 0 means that the script ran to its end, that the scripts it unlocks run and that the expected number of failures came.

- Nothing sets a script's result. The conditions are staged through the game's own functions: the target of a checkpoint
  command is reached with `ScriptManager::moveObject` and the car's or the player's `setPosition`, the player gets into a car
  by the button at its door, targets lose their health by `applyDamage`, the wanted level comes from the manager's own
  setter, photographs are taken with the camera weapon through its sight, and menus, captions and the failure screen are
  answered by touches and keys. The player's health is kept up, except where a case asks for his death.
- What the mission protects is kept up too: every 10 frames `ScriptCheck::keepMissionObjects` gives the living object of a
  ProtectNPC (69), ProtectCar (70) or SetUsUpTheBomb (74) of the script its full health, so that traffic cannot fail the
  mission. So a check does not show that such a car or person survives the way through the city, and a log that shows the
  health of such a car says nothing about collisions (OG-756). "Drive badly" (86) is staged with `applyDamage`, not with
  collisions.
  With the refill switched off all 121 checks still pass, and only the run of script 0 changes (it ends three frames earlier).
- The stages follow the opcodes, not the scripts: no script has code of its own.
- The simulation runs on the smoke clock (33 ms a frame), so a run repeats: the same stages, frames and digest. The digest
  covers the positions of all enabled objects, the script position and every eighth drawn frame.
- Cases: `lost` (a race), `death`, `death-in-scene` (OG-747), `arrest` (bribe paid), `arrest-refused`, `arrest-seated`, `crew`
  (a policeman gets out of his car), `leave` (out of the mission's car and back), `seated` (to the start by car), `traffic`
  (a car out of the traffic), `timeout` (the time of a BeQuick, a bomb or a photograph runs out). The script has to go on to
  its end after them.
- `timeout` asks that the timer runs down on the screen (menu text 15). After every mission no text of a condition may stay
  there (OG-753).
- `OPENGANGSTAR_OG748_TRACE=1` prints every step of the staging.
- Scripts without a waiting command (10 to 16, 79 to 83, 85, 88, 93, 100, 101) are over within the frame that starts them;
  the check then asks that Continue did start them.

These checks are not a run through the story. The ctests `retail_session_script_*` run ten of them.

The checks found one fault: the constructor of MissionConditionPhotographQuickly 0x3374b5 registers its target with
`PlayerTest::addPhotoTarget` (0x3374d4). The port did not, so no photograph of script 1 ever counted and its mission could not
be won. `RetailScriptFlowWorld::playerAddPhotoTarget` does it now.

## OG-753: the calls of the mission conditions (retail session)

Every constructor, destructor, evaluate and event handler of the eight conditions was compared call by call with the
session. These calls were left out, without a comment, a throw or an inventory row:

| Original | Call | Effect in the game |
| --- | --- | --- |
| StayWithin constructor 0x3381a9 | `displayOnMinimap(target, true, true)` 0x3381d8, `showHighlight(1)` 0x3381e0 | the place or car to stay near was neither on the minimap nor highlighted (scripts 48 and 76) |
| StayWithin destructor 0x3385d9 | `displayOnMinimap(target, false, true)` 0x3385f4, `showHighlight(-1)` 0x3385fe, texts 15 and 16 NULL | |
| StayBetween constructor 0x337eb5 / destructor 0x338111 | `showHighlight(0)` 0x337f0e / `showHighlight(-1)` 0x338148 | the target to follow had no highlight |
| BeQuick, SetUsUpTheBomb, PhotographQuickly, StayWithin evaluate | `MenuManager::setText(15, "mm:ss:t")` (BeQuick 0x336bbc) | the time left was never shown |
| StayWithin evaluate 0x33820d | `MenuManager::setText(16, ...)` | the "come back" warning was never shown |
| PhotographQuickly evaluate 0x3373d1 | `PlayerTest::clearPhotoTargets` 0x337486 | the photo targets stayed registered after the photograph |

- `RetailMissionConditionWorld` is the conditions' way to the MenuManager, the StringManager and the player.
  `RetailWorldMissionHost` binds it. A list without it (CityRender) only reports the values, as before.
- `RetailMissionConditions::add` takes the part of a destructor that needs the script facade. `destroy` runs it once, for
  every way a condition ends: opcode 68, the mission's end or failure, and the unloading of the session.
- The original's destructor uses its target pointer without a check. In the session the target may be destroyed first when
  the world is unloaded, so the calls hold the object through `RetailScriptFlowWorld::keepObject` and are left out for a
  destroyed one.
