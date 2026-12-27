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

- **Script VM** (OG-114/115): `RetailMissionHooks` holds `mission` and `missionHost`. When both are set, the ScriptManager wrappers in
  `RetailMissionScriptHost`, the adapter the tests use, run the ported Mission. The game's own script host is
  `RetailWorldScriptHost` (world_host_script_facade.h); it calls the same functions:
  - `missionStart` 0x33e8e9 runs `start`.
  - `missionOver` 0x33e889 runs `end` and then `bIsInCutscene = false`.
  - `missionFail` runs `fail`, and `missionIdle` runs `idle`.
  - `message` runs `message`, and `missionObjective` runs `objective`.
  - `missionState` reads `getState`, and `missionLastObjectiveText` reads
    `getLastObjectiveText`, which returns -1 outside state 4.
  - `Mission::update` from `resumeBlockingCommands` runs `update`.
  - `missionSkipFadeOut` and `missionResumeFadeOut` also set the flag in
    `RetailScriptWorldFields`.
  The `startMission`, `finishMission` and `showObjective` hooks then only present the result, and only when they
  are bound.
- **Conditions**: Mission holds up to 8 `IMissionCondition` pointers at
  +0xc4. The port counts them in `conditionCount`, and the host answers
  `evaluate` (vt+8), `cause` (vt+0x10), `draw` (vt+0xc) and `delete` (vt+4) by
  slot. `RetailMissionConditionSlots` (retail_mission.h) adapts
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
  slot presents `Gauge::setPercentage`'s value as `spyGauge`. SIDE_MISSIONS.md "Production binding" lists every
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
- **Mission::load** takes the records that `loadCityMissions` (game_assets.cpp)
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

## Production hosts of the game session

### Condition ownership (OG-149)

Mission::update in state 4 is the only evaluator of the conditions. The list of condition objects is Mission +0xc4,
and `Mission::conditionCount` is its count.

- Registrations go through `retailMissionRegisterCondition` (retail_mission_lifecycle.h), which is
  ScriptManager::missionRegisterCondition 0x33e869: first Mission::registerCondition, then the list.
- Deletions go through `retailMissionClearConditions`, which is Mission::clearConditions, or through Mission::fail,
  end and idle.
- Both helpers throw `RetailMissionError` if the Mission count and the list ever disagree.
- The constructor of MissionConditionProtectCar 0x337718 calls `CHudManager::useDriveBadBGInSpyGauge` 0x323820. That
  function loads the +0x98 SpyGauge and calls `SpyGauge::useDriveBadBG` 0x32b90c (+0x54 = +0x60).
- Opcode 72 (DriveWell) registers a `RetailDriveWellSlot` through the same helper, on the vehicle the command names
  (MissionConditionDriveWell(Vehicle*) 0x00337151).
- A failing condition makes Mission::update set `lastFailureCause = cause()` and call `fail()`, so state 4 becomes 6
  and `failures` increases by 1.

### nativeUnloadAllSounds (OG-149)

NativeUnloadAllSounds 0x2d232d makes a
`CallStaticVoidMethod` on `unloadAllID` (GOT +0x6624), the Java
`GLMediaPlayer.unloadAllSounds`. The OG-129 apkout smali shows that this
method calls `unloadSoundBig(i)` for every index. That call releases the
index's MediaPlayer, clears it and sets its state to 1.

In the game `RetailWorldSound::unloadAllSounds` (world_host_sound.cpp) calls `RetailAudio::stopAll`. The port's
`WaveOutMediaBackend` represents a released player as an erased voice, and that is the state `stopAll` leaves.

### OG-217: the Mission host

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

Evidence: `world_host_mission_assets` replays `tests/world_host_mission_original.inc` (the original Mission::idle / start /
update / end and the callee bodies under unicorn) through the ported Mission over this host: 33 sections, 348 of the 361
rows (every host call in order, and the Mission, message172, cash, Reward, intro and touch state after). The other 13 are
callee bodies of session owners: `retail_world_session_assets` compares the isInCinematic row of state 0, the
areBlockingCommandsSkipped cursor 0 row and the four getAmbientSound rows (every context). The isInCinematic states 1..7
and the cursor -1 row of that recording are not compared.

The conditions write their texts into the MenuManager themselves (OG-753 below).

### OG-218: the Reward, Revive and ScriptManager::update hosts

world_host_mission_flow.h holds the hosts of the mission flow outside Mission.cpp. The file lists each method with its
original callee and its owner.

- `RetailWorldRewardHost`: Reward (CHudManager +0xb4, Reward::Reward 0x32ae69).
- `RetailWorldReviveHost`: Revive (ScriptManager +0x40, Revive::Revive(bool) 0x338e79).
- `RetailWorldMissionManagerHost`: the callees of ScriptManager::update 0x33f511 that enter a failure, rewind the scripts
  and run the Revive, and ScriptManager::respawnFromBustedOrDie 0x33e7ed.

`world_host_mission_flow` replays the original rows of tests/world_host_mission_flow_original.inc through them.
Three callees that explain what the player sees:

- `WeaponManager::lockAllWeapons` 0x3319a1. The disassembly shows what
  it does: it sets +0x1c[context] to -1, locks weapons 1 to 9 of the current
  context, zeroes its 7 ammo counters and calls
  `CHudManager::toggleWeaponSelector(false)`.
- `CHudManager::switchWeapon` 0x3238ad. It calls
  `WeaponManager::nextWeapon(1)`, `AnimatedButton::setWeaponAnim`,
  `WeaponManager::swapWeapon` and `Ammo::setWeapon`.
- `ScriptManager::hideSkipButton` 0x33d195. It calls
  `skipButton->hide` (vt+0xc) and `setText(3, -1)`.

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

## Failure, retry and rewind in the original

The session runs the original functions: `RetailScriptManager::update`, `RetailGSFailure` (retail_gs_failure.h), `RetailRevive`,
`RetailPlayerObject::respawn` and `RetailScriptVm`. This section records what the original does. The addresses are from
llvm-objdump `--mcpu=arm1136jf-s`, the names from functions.tsv.

### Raising the failure

- ScriptManager::update 0x33f511: with s_failure clear (0x33f5c0), PlayerTest::GetPlayer()->+0xf0 bit 14
  (`lsls #0x11`, 0x33f5ce) set and bit 13 (`lsls #0x12`, 0x33f5d4) clear gives `s_failure |= 5` (0x33f5de); else
  Mission::getState == 6 (0x33f7d6) `|= 1`; else +0x1a8 (0x33f908) `|= 2`. Then setState(0) 0x33f5f0, popAll 0x33f5f8,
  Mission::idle 0x33f5fe and pushState<GSFailure>; the next update calls rewindRunningScripts (0x33f6a2). No script,
  Mission or car test gates the death: the only gates are ScriptManager's own +0x10 state cases and the +0x2c
  AnimObject (0x33f590..0x33f5b2).
- `ScriptManager::update` 0x33f511 has one failure path whatever the Mission's state: with `s_failure` clear, a dead
  player (flags240 0x4000 without 0x2000) gives `|= 5`, else Mission state 6 `|= 1`, else PlayerTest +424 (busted)
  `|= 2`; then setState(0), popAll, Mission::idle (0x33f5fe) and pushState<GSFailure>. The next update with `s_failure`
  set calls `rewindRunningScripts` 0x33ec05 (0x33f6a2) and clears it (0x33f6a8). No test of an active mission attempt
  exists on either side, so a death or an arrest in free roam (no Mission running) takes the same GSFailure, press
  (Revive, `PlayerTest::Respawn`), and rewind.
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
- **Race::evaluate 0x338891.** A NULL PlayerTest::getVehicle (vt+0x1c, 0x301231: Character +0xc0 outside cinematics)
  loses (0x3388b8..0x3388c6 -> 0x3388ce: +0x14 = 0, +0x18 = 3, return 0). The vehicle word is cleared by the exit's
  finishedStopDriving, at the end of the exit animation, not at the exit press.
- **A lost race.** The wait for a race's end (opcode 104, 0x339f64): while Race::evaluate 0x338891 is true it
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
- A death is not counted as a Mission failure, as in the original: ScriptManager::update's s_failure block
  (0x33f5fe) runs Mission::idle 0x3365a5 (+4 = -1, state 0) before GSFailure::ctor's missionFail, and Mission::fail
  0x335d8d only increments +0xec when +4 >= 0 and the state is 4.

The failure can come at any time. No case below is a gate:

- In a free walk or while a script waits at its entrance: the same failure screen, the same press and the same rewind.
- ScriptManager::update 0x33f511 raises the failure with no mission or script test (0x33f5c0..0x33f5de) and idles the Mission at once (0x33f5fe): the title ends. In that update `cmp s_failure, 0` at 0x33f636 skips
  Mission::update (0x33f6ae) and the script loop (0x33f6ca..0x33f6d8), so the blocking MissionStart and the FadeOut
  (Script::executeCommand case 42, its CControlManager::lock at 0x33ae90) do not run; GSFailure::ctor pauses
  ScriptManager until GSFailure::dtor (0x2e1fb8 resume, 0x2e1fc2 CControlManager::unlock).
- **The failure is raised in a cinematic.** ScriptManager::update 0x33f511's isInCinematic call (0x33f586) and its +16
  cases 1 / 3 / 4 / 6 / 2 (0x33f590..0x33f5ae: the skip button and checkScreenPress at 0x33f8c0..0x33f8fe, the bar
  switch at 0x33f91c / 0x33f93e / 0x33f960 / 0x33f954 / 0x33f7ba) all branch back to 0x33f590 / 0x33f5b0 / 0x33f5b2 and
  fall through to the failure test at 0x33f5c0 (`ldr s_failure; cmp 0`, then the 0x4000 / 0x2000 death test, Mission
  state 6, +424). None of them is a gate: a death or an arrest in a cinematic fails at once.  The failure branch's setState(0) (0x33f5f0) ends the cinematic
  section at once: State0 0x33f3fa (CHudManager::show, setTouchScreenInputs(1), setNextAnimation(-1),
  CControlManager::unlock); the bars are drawn only while isInCinematic, so they go with it. In that update and under
  GSFailure (ScriptManager::pause in GSFailure::ctor; StateMachine::update updates only the top state) neither the
  script loop nor GS3DStuff's objects run: the scene holds.
- **NPC::_detect 0x2ff181** reads isInCinematic (0x2ff19a) only to set NPC +356 bit 0x800000 (no attack); its
  NPC::_arrest calls (0x2ff51e) test the player's +0xec sign bit and the 200 cm distance, not the cinematic. State1's
  forceDespawn(3) / (5) despawns the SpawnPoint cops at the 15, so an arrest in a scene needs a cop the scene itself
  enabled.

### The failure screen

- **The failure frame and the entry.** A failure (a death: flags240 0x4000 without 0x2000; Mission state 6; the
  arrest byte +0x1a8) is seen by ScriptManager::update 0x33f511 (0x33f5c6..0x33f5e0), which sets s_failure, runs
  ScriptManager::setState(0), MenuManager::popAll, Mission::idle (0x33f5fe), setText(2, -1), hideDialogArrow and the
  character SetAnim(-1), then pushes GSFailure. GSFailure::ctor pauses the ScriptManager (+0x4c), and
  StateMachine::update 0x2d6369 updates only the top state, so neither GS3DStuff::update (the objects, PlayerTest
  included) nor ScriptManager::update runs while GSFailure is on top: the world, a car exit included, is frozen.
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
  Sound 0x77 (119) is sfx_car_fire_wav , 0x12 (18) m_pub_bullet_time_1_wav
  (4996 ms), 0x16 (22) m_radio_hiphop_03_wav.
- playPriorityAudio 0x3537cd calls beginCutscene itself before playEx, so the entry opens two cutscene levels
  (SoundManager::s_soundsPlaying 0x4bc1f0 + 2). GSFailure::update 0x2e20dd's first statement on the press is
  SoundManager::endCutscene 0x352a55 (0x2e2164), which closes one; playPriorityAudio's end callback
  (soundEndCallback 0x353821) is never called on Android (AUDIO.md), so the other stays open.
- beginCutscene 0x3533b9 is audio only: stop(radioTrack) before and after, bIsInCutscene 0x4b67b0 = 1,
  ++s_soundsPlaying, and, only while flag 16 is clear (it then sets it), the nativeSetVolumeBig(id, 0) mute pass of
  populated music and restricted effects. endCutscene 0x352a55 decrements s_soundsPlaying under flag 16 and restores
  the volumes (clearing flags 0x50) only when it reaches 0. It draws no letterbox, locks no input and moves no camera;
  those are the ctor's other statements (CHudManager::hide, setTouchScreenInputs(false)).
- The explosion's sound 110 does not survive the entry. Vehicle::explode 0x3130a1 plays it (playEx(0x6e) at
  0x313220) and kills the driver inside the GameObjectManager update loop of GS3DStuff::update (vt+0x6c at
  0x2e081e), which precedes ScriptManager::update (0x2e0a46). That ScriptManager::update's death test pushes
  GSFailure, whose Mission::fail unloads every sound, 110 included, in the same game frame.
- **The timer.** GSFailure::ctor stores +8 = 1000 (0x2e2030). GSFailure::update 0x2e20dd stores +8 =
  d2iz(i2d(+8) - getTimeStamp()) (0x2e210c) first, every frame. StateMachine::update 0x2d6369 updates only the
  top state, and Application::Update skips `_Draw` in the frame whose `_Update` changed the top state
  (STATE_MACHINE.md), so the ctor's frame neither updates nor draws the GSFailure; its first draw follows its
  first update (+8 = 1000 - frame time). The alpha therefore ramps from 0 to 0x80 over the 1000 ms input lock.
- **The caption.** GSFailure::draw2d 0x2e1e15 draws the +4 AnimObject (AnimObject::Draw at 0x2e1e9c), the animation
  GSFailure::ctor's SetAnim selected over ScriptManager::getCinematicsHudSprite (cinematics_hud.bsprite): END 4 for a
  death, BUSTED 6, FAILED 5 otherwise. END, FAILED and BUSTED share AFrames 3..6 and the timing (3, 3, 3, 3, 1 ticks,
  13 in all); only the last AFrame differs (7 / 8 / 9).
- **draw2d's texts.** GSFailure::draw2d 0x2e1e15 sets the MenuManager texts once AnimObject::IsAnimOver
  (0x2e1ea2). Text 4 is 0x305a when getFailureCause has bit 2 (`lsls #0x1d` at 0x2e1eb6, a death: s_failure 5),
  else 0x305d with bit 1 (`lsls #0x1e` at 0x2e1f1a, busted: s_failure 2), else 0x304d. Text 5 is -1 for the first
  two and Mission::failureCause (0x2e1f2e) for 0x304d, so a death has no reason line. Text 6 is 0x5001 while
  +8 < 0 (0x2e1ee0) and +8 bit 9 is set (`lsls #0x16` at 0x2e1f02), else -1.
- **GSFailure::draw2d 0x2e1e15 text 5.** Once AnimObject::IsAnimOver (0x2e1ea2), MenuManager::setText(5, id) (0x2e1ed8):
  Mission::failureCause 0x335c9d (0x2e1f2e) when text 4 is 0x304d, else -1. GSFailure::dtor 0x2e1f65 sets texts 4, 5 and 6
  to -1 (0x2e1f74 / 0x2e1f84 / 0x2e1f94). Mission::failureCause is +232: Mission::start clears it to -1, Mission::update's
  failing condition stores the condition's cause before Mission::fail (state 4), and Mission::fail itself stores none.
- **The rectangle.** Before the animation, while getFailureCause & 6 (0x2e1e3a): alpha = +8 <= 0 ? 0x80 :
  0x80 - (+8 << 7) / 1000 (`__aeabi_idiv` at 0x2e1e4c), drawn only while alpha > 0 (0x2e1e54), as
  IVideoDriver vt+0xc8 draw2DRectangle(SColor, rect(0, 0, width, height), NULL). The SColor bytes are red,
  green, blue, alpha, as setupArrays 0x2c75f4 hands them to glColorPointer (OG-741): 0xff at +2 (blue) when cause
  bit 1 is set (`lsls #0x1e` at 0x2e1e68), else at +0 (red). A death is red, busted blue
  (RetailGSFailure::overlayColor, OG-256).
- **Application::Update 0x2d50f1.** It loads the top state (`[[this+0x40]+0x10] - 4`, 0x2d514c..0x2d5158) into r8
  before `_Update` (0x2d515c) and compares it with the top after (0x2d5160..0x2d5168). Only when they are equal does it
  call `_Draw` 0x2d4fe1 (0x2d51ce), which runs the states' draw2d, ScriptManager::draw (Mission::draw), MenuManager::draw
  and the frame's end. StateMachine::_pushState 0x2d65dd stores the new top at once (0x2d65fc..0x2d6602), and so does
  popState 0x2d63f9 (0x2d642e). So the frame whose update pushes GSFailure (ScriptManager::update's s_failure block,
  pushState<GSFailure> 0x33e775) and the frame whose update pops it (GSFailure::update's press, popState at 0x2e2206,
  reached by every press path) present nothing new.
- **The press gate.** GSFailure::update stores +8 = (int)(+8 - StateMachine::getTimeStamp()) (0x2e210c), then:
  if AnimObject::IsAnimOver, +8 > 0 returns (0x2e211e); otherwise it runs the animation's update (vt+0) and +8 > 0
  returns (0x2e2142). Either way +8 <= 0 reaches CameraManager::setTouchScreenInputs(true) and
  ScriptManager::checkScreenPress (0x2e2154). The press waits for the 1000 ms timer only, not for the animation.

`RetailGSFailure` exports the selections of draw2d: `overlayRectangle(cause, timer)`, `captionText`, `captionHasReason`,
`promptShown` and the four text ids. `retail_gs_failure` (`failureDrawSelection`) runs draw2d for causes 0..7 and 14 timers and
requires the helpers to give the same rectangle and texts 4 / 5 / 6.

### The press

- **The press** (GSFailure::update 0x2e20dd, once +8 <= 0 and checkScreenPress): SoundManager::endCutscene (0x2e2164);
  unless script 17 is in state 2 the first unseen failure cutscene script (0x5b death, 0x5a arrest, 0x5c mission
  failure; one static byte each) is set to state 2; then only for a dead (vt+0x54) or arrested (+0x1a8) player
  (0x2e21a4..0x2e21c2 -> 0x2e220c): recordNbArrests (arrest), respawnFromBustedOrDie 0x33e7ed (a Revive) unless
  achievement 3 is complete and 4 is not, the MiniMap's player (+0x88 +0x44), PlayerTest::Respawn 0x3049e5
  (0x2e226a) and the despawn of every GameObject with +4 bit 7. Every press then sets the camera at 0x2e21c4:
  enterMode(2, getVehicle(), 0.0f, 0) when flags240 & 0x400 and Character::getVehicle (vt+0xbc), else enterMode(0,
  player, 0.0f, 0), and popState (0x2e2206). A living player (a lost race, a failed condition) gets no Respawn: he
  stays where he is, with his car interaction state, health and cash.
- **No stop on the retry.** GSFailure::update 0x2e20dd, GSFailure::dtor 0x2e1f65 (its player vt+0xc is
  PlayerTest::Stop 0x301a3d, from _ZTV10PlayerTest 0x4aaf30), ScriptManager::respawnFromBustedOrDie 0x33e7ed (Revive),
  PlayerTest::Respawn 0x3049e5 and ScriptManager::rewindRunningScripts 0x33ec05 reach, three calls deep, no
  SoundManager::stop, nativeStopAllSounds, nativeStopSoundBig or nativeUnloadAllSounds. Their only sound calls are
  update's SoundManager::endCutscene (0x2e2164) and Respawn's playEx (0x304abe). Mission::start 0x3363d1 stops only
  sound 25 (stop(0x19) at 0x3364f4) before playPriorityAudio(14) (0x3364fe).
- **MissionStart over a playing priority sound.** playPriorityAudio 0x3537cd is beginCutscene and playEx;
  SoundManager::playEx 0x352b68 is nativePlaySoundBig(id, volume, loop) under flag 2 and stops nothing.
  beginCutscene's mute pass does not run either: flag 16 is already set. So sound 14 starts beside a
  still-playing 18 (or 22), which plays on until its own end.
- **GSFailure::dtor 0x2e1f65** (from popState): texts 4, 5, 6 = -1, the AnimObject deleted, CHudManager::show
  (0x2e1fb0), ScriptManager::resume (0x2e1fb8), CControlManager::unlock (0x2e1fc2), then the player's vt+0xc,
  PlayerTest::Stop 0x301a3d (0x2e1fce): Character::Stop, with the vehicle word (+0xc0) the car's vt+0x70
  Vehicle::Stop 0x309ead (its motion zeroed), the body velocity (+0xb8 +0x40..+0x48) = 0 and _SetTarget(NULL, false).
  Application::Update skips this frame's _Draw.
- **PlayerTest::Stop 0x301a3d**: Character::Stop (0x301a42), vt+0x70 Vehicle::Stop of the +0xc0 word (0x301a4a /
  0x301a52), the body velocity +0x40/+0x44/+0x48 = 0, _SetTarget(NULL, false) (0x301a68).
- **The failure cutscene start** (0x2e2168..0x2e22f6), right after SoundManager::endCutscene (0x2e2164): unless
  findScript(17)->getState() == 2 (0x2e216c..0x2e2178), the first unseen of three static bytes selects one script for
  Script::setState(2, -1) 0x33922d (0x2e22c4..0x2e22ce) and the byte is set (0x2e22d4): s_bCutsceneDie (0x2e2180) with
  isDead (vt+0x54, 0x2e22b4) gives 0x5b (91); s_bCutsceneBusted (0x2e218e) with +0x1a8 (0x2e22e0) gives 0x5a (90);
  s_bCutsceneMissionFailed (0x2e219c) gives 0x5c (92) unconditionally. Each byte is read before its player test.
- **The scripts** (allscripts.gmap): 91 is CinematicStart (15), Dialog(0, 2, 0x305c) and CinematicEnd (16); 90 is
  CinematicStart, Dialog(0, 2, 0x3060), CinematicEnd and Wait(0); 92 is Wait(0). Each is top level, so its
  Script::finalize runs ScriptManager::saveGame. Revive::update 0x338c41 waits while 90 (busted) or 91 (dead) is in
  state 2, and takes state 4 (PlayerTest::setCash(0)) while 17 is.
- **The start**: GSFailure::update's press calls Script::setState(2, -1) 0x33922d (0x2e22ce) on 91 for a
  dead player, 90 for an arrested one, else 92, once each (the three GSFailure statics).
- **ScriptManager::isInCinematic at the press.** ScriptManager::update's failure block calls ScriptManager::setState(0)
  0x33f1ed (0x33f5f0) before it pushes GSFailure, and isInCinematic 0x33d04d reads that +0x10. Nothing sets it while
  GSFailure is on top, so PlayerTest::Respawn's teleportTo sees false (and reads it only in the seated branch, which
  Respawn's flags240 = 0 skips).

### Respawn

- **PlayerTest::Respawn 0x3049e5** (statements before the vehicle branch): EventManager::raise(EvPlayer: id 0x16,
  state 0xb) (0x304a1c); flags240 (+0xf0) = 0 (0x304a2e); byte +0x1a8 (424, the arrest flag) = 0 (0x304a36);
  _SetTarget(NULL, false) (0x304a3c); WantedLevelManager +8 = 0 and _processWantedLevel 0x342e05 (0x304a48 / 0x304a4a);
  +0xe0 (health) = vt+0x4c (0x304a5c). After the vehicle branch: the nearest object of metatype 125 (0x304af2) is the
  teleportTo 0x304895 target (0x304b7a), then vt+0x20, Weapon::show, switchWeapon(true), CControlManager::unlock,
  clearPhotoTargets, Factions::init (0x304ba0) and the animation reset.
- **PlayerTest::Respawn 0x3049e5** (RetailPlayerObject::respawn): flags240
  (+0xf0, Character +0xec) = 0 at 0x304a2e, then with the Character vehicle word (+0xc0, 0x304a5e) +324 = 0
  (0x304a6a), CControlManager::exitCar(true) (0x304a70), vt+0x10 setVehicle(NULL) (0x304a7c; PlayerTest::setVehicle
  0x301f01 returns on NULL after Character's store), +316 = 0 (0x304a82), +372 = 0 (0x304a8a), ResetPlayerTest(false)
  0x3013bd (0x304a8e: GetFront into the facing, camera offset (0, 1, 0), setAnimation(165), resetCollisions), then
  the ambient playEx.
- **Respawn's ambient loop.** With PlayerTest +0xc0 (Character +188, the vehicle word: `ldr [r6, #0xc0]` at
  0x304a5e) set, Respawn runs door = 0, CControlManager::exitCar(true), setVehicle(NULL), +316 = 0, +372 = 0,
  ResetPlayerTest(false), then SoundManager +140 = 1, playEx(GetPlayer()->getAmbientSound(), NULL, true, 1.0f, 0,
  true, 1.0f, NULL), +140 = 0. GSFailure::update calls Respawn only for a dead or busted player (0x2e21a4 /
  0x2e21b6 -> 0x2e220c .. 0x2e226a). A driver killed in his car still holds the word: Vehicle::explode 0x3130a1 only
  calls Vehicle::stopDriving 0x309189 (_cleanupSounds and setDriver: the car's side) and zeroes the player's
  +0xe0, and Character::die 0x2f2d95 does not touch +0xc0.
- **The ambient loop.** PlayerTest::stopDriving 0x304701 plays getAmbientSound() looped (0x304750) and
  PlayerTest::startDriving 0x303ab9 stops it (0x303ae0); every car interaction of the original goes through them.
- **PlayerTest::Respawn's teleport** (0x304ac4..0x304b7a): getObjectList(2) (0x304ace),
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
- **GSFailure::update's despawn** (0x2e226e..0x2e229a), after PlayerTest::Respawn (0x2e226a) in a death's (or an
  arrest's) branch: GameObjectManager::GetFirst(0) (0x2e227a); for each object its next (+0xc, 0x2e228e) is read first,
  then `lsls #0x18` of +4 (0x2e2290) and GameObjectManager::despawn 0x316579 (0x2e2296) when bit 7 is set. despawn
  clears a matching Lock target, raises EvNPCDespawn for an NPC or a Vehicle, disables a named object, and for an
  unnamed one runs OnDespawn, then SpawnPoint::releaseSpawnObject and Remove (s_type 5 / 3) or RemoveAndDestroy.
- **The +4 bit 7 setters.** Every `orrs` of a constant with bit 7 into a LevelObject +4 word in the library (a scan of
  the whole disassembly, `arm/bit7_setters.txt`): LevelObject::OnSpawn 0x317818 (`+4 |= 0x81`, 0x31781a; vt+0x18, run
  by SpawnPoint::spawn 0x3067d5 on every SpawnPoint object it hands out), Character::switchMoveAnimation 0x2f69c4 (the
  car an NPC got seated in when the car has no name, +0x1c NULL), SideMission::stop 0x346ff8 and
  TaxiSideMission::dropOff 0x347f66. LevelObject::OnDespawn 0x31780c clears only bit 0. LevelObject::enable 0x316f55
  (a script Enable) stores `+4 |= 3`.  So bit 7 marks a spawned object.
- **PlayerTest::Respawn** clears +0x13c in its vehicle-word branch (0x304a82) only.

### OG-462: the rewind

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
- `rewindRunningScripts` stores 0xfffffc19 (-999) in `s_fadeTime` and `s_fadeIntensity` (0x33ec16, 0x33ec1c). It
  reads PlayerTest +0x1ac, the player's context (0x33ec28). Then, for each script in ScriptManager +0 order (count
  +8) whose +0x38 equals that context (0x33ec46):
  - `getState` 2 (running): `Script::rewind` 0x3399f1, then `setState(0, -1)` when `getParent` is set
    (0x33ec88..0x33eca4).
  - 1 (frozen) or 3 (waiting for a child): `Script::rewind`, then `setState(2, -1)` (0x33ec70..0x33ec80).
  - 0: nothing.
  It ends with `Mission::idle` 0x3365a5 (0x33ec66).
- A closed mission's script is in state 0: `Script::finalize` 0x339c81 is `Script::rewind` (0x339c84) then
  `setState(0, -1)` (0x339c90), and ScriptManager::saveGame (0x339cae) for a top-level script.
- So after a closing (script 18 finalized, script 25 waiting at its entrance WaitCheckpoint), or after a Continue
  (LoadAndApply's setState(2) of the saved script, which waits at its entrance), the rewind restarts the waiting
  script at command 0: its entrance WaitCheckpoint again. That script enabled no mission object yet, so
  `Script::rewind` drops nothing; nothing in the rewind stores the player's pose, cash, wanted level or cars (the
  Respawn at GSFailure's press moved and healed the player and reset the wanted level).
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
- **What survives.** Nothing in the rewind touches the player's position, health, cash, weapons or the paid missions;
  a death's Respawn (at the press) sets the health (+0xe0 = getMaxHealth), clears the vehicle word and teleports to the
  nearest metatype-125 object. The car the player is seated in survives the rewind; a car the running script enabled
  is disabled otherwise. PlayerTest::stopDriving 0x304701 clears flags240 0x400 at the exit press, so a car left
  mid-exit is disabled while PlayerTest still holds its word. Vehicle::disable 0x310fa9 then sees PlayerTest::getVehicle
  == the car (0x310fd6): it stores the MiniMap's player, and without the seat bit calls CameraManager::enterMode(0,
  player, 0.3f, 0) (0x3110c0) and PlayerTest::setVehicle(NULL) (vt+0x10, 0x3110cc), so the vehicle word goes (with the
  seat bit: stopDriving(7, true), CHudManager::walking and CControlManager::exitCar(true)); LevelObject::disable
  (0x311064) then takes the car off the enabled lists, so it is no longer drawn.
- Script::rewind 0x3399f1 undoes only the script's object actions: before the first scene the entrance WaitCheckpoint's
  checkpoint (ActiveObject, case 64; the restarted wait enables it again). FadeOut, StopObject and MissionStart set no
  action, so no car, wanted level, cash or world state is reset; PlayerTest::Respawn (GSFailure's press) moved and
  healed the player and reset the wanted level.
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
- **The rewind frame.** GSFailure's press pops it (0x2e2206); the next GS3DStuff::update runs the object pass first and
  ScriptManager::update's rewindRunningScripts (0x33ec05) last, so Vehicle::disable (Script::rewind 0x339afa) clears
  the vehicle word, +312 and +368 after that frame's dispatch.
- **updateCarInteraction with the cleared words**: case 3 reads +312 (cleared by Vehicle::disable at 0x311084); case 5
  calls CControlManager::enterCar (0x304282, PlayerTest::startDriving with +312) and Vehicle::setDriver on the vehicle
  word (0x3042c8). The original dereferences NULL in both when updateAnim stored 3 / 5 in the rewind frame.
- **The press arrives outside the frame**: nativeOnTouch 0x2d13a1 -> appOnTouch 0x2d2511 is its own JNI entry, not
  nativeRender's Application::Update (Application::_Update 0x2d4a01: the updatables, then the StateMachine). An exit
  press's stopDriving(6) (or 9 above 18 speed, 0x304701) is therefore dispatched by the next frame's PlayerTest::Update
  before that frame's ScriptManager::update.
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
- `reachRunningCommand` 0x33d271 copies the state-2 scripts into a `new[]` array (0x33d282..0x33d2b6), calls
  `Script::nextCommand(command)` 0x33ce19 on each, then frees the array.

What the scripts record, for example scripts 18, 25 and 26:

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

At the restart every mission car and NPC the attempt had enabled is disabled: the Hummer unless the player is seated
in it, LC_00 / Juan_00 / Matadore_00, the Locos, the guard (alive or dead), the Cooper and its driver. The restarted
script enables them again from its later commands.

In script 33 a race lost by leaving the car fails the Mission in the frame in which finishedStopDriving clears the vehicle
word. At the rewind the player is on foot, so the script's car aLincoln_00 (33:8 Enable) and the rival are disabled, and
the player stays where the exit left him. A race lost while seated keeps the Lincoln with the player in it.

**Script 17's span.** New Game's resetGame starts script 94 (its first command is opcode 4), whose last command is
UnlockScript(17). Script 17's last commands are PlayScript(84) (149), 150, MissionOver (151) and UnlockScript(18)
(152); its end finalizes it in the same update. During PlayScript(84) at 26 and 149 script 17 waits for its child
(state 3).

### Vehicle::disable and the car of a script

- **Which command records the enable.** Script::executeCommand case 21, Enable (0x33b490..0x33b548; case 21 of the decompilation): findObject of
  the object and of its marker, Vehicle::disable first only for an enabled object with +4 0x400 (a car a rewind kept),
  LevelObject vt+0x74 enable, vt+0x48 SetRotation and vt+0x40 SetPosition from the marker, PhysicAttributes::Init, an
  AIManager::addAI for an NPC or a car with +240 != -1, then `setScriptObjectAction(car, 1)` (0x33b548, `movs r2,#1`).
- **The action list is per script.** setScriptObjectAction 0x33999d ORs the bit into the Script's own std::map keyed
  by the LevelObject pointer (Script objectActions). Script::rewind walks that map from its leftmost node (`ldr r5,
  [r6,#8]`, 0x339a66) to the header, and clearScriptObjectAction 0x3399c5 empties it at the end. rewindRunningScripts
  0x33ec05 rewinds only the scripts of the player's context. A finalized script (Script::finalize: rewind, setState(0))
  is skipped, so only the running route script's own Enable is undone, never an earlier mission's car.
- **Key order.** The map's key 0 is the scene's CinematicStart entry (512). It is visited first, so the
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
  - it calls stopSiren (the GOT call at 0x311008), _cleanupSounds, cleanupTargetDetection and repair. Then it calls
    vt+0x70 Stop (the velocities), vt+0x80 clean (AIManager::removeAI, the collision body destroyed, the scene node
    hidden) and vt+0xa0 cleanTargets. It stores +0x8c = 0 and raises EvVehicleDeactivated (0x15). It stores +344 =
    0x800000, then calls LevelObject::disable 0x316e81 (+4 &= ~0x403, scene node hidden, GameObjectManager list 0 ->
    2).
- **Position and driver.** Vehicle::disable stores no position: the car leaves the world where it stood, and the next
  Enable places it at its marker. It touches no driver other than the player. The car's AI goes with clean's
  removeAI, and the title-end cars carry no NPC driver.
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

The VM's step over one script is `retailRewindRunningScriptStep` (retail_script_vm.h). `retail_script_vm_test` checks every
state with and without a parent, and a waiting parent with its running child.

### OG-736: the wanted level after a death in a mission title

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

### The failure cutscenes (scripts 90, 91 and 92)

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
- **ScriptManager::setState 0x33f1ed**: unchanged returns. State0: CHudManager::show,
  touch inputs on, the player's setNextAnimation(-1), CControlManager::unlock. State4: bIsInCutscene, bars word -1,
  then State1: bIsInCutscene, CHudManager::hide, showSkipButton, _SetTarget(player, 0, false), Character::goToIdle,
  touch inputs off, updateUpVector(0), CControlManager::lock, WantedLevelManager store / reset / lock(0),
  GS3DStuff::forceDespawn(3) and (5), and the PlayerTest +0x13c last-used car's relocation. State3 / 6: hideSkipButton,
  a skipped cutscene's resumeBlockingCommands, WantedLevelManager unlock / restore, PlayerTest +0x179 = 0,
  bIsInCutscene = 0.
- **GS3DStuff::forceDespawn(int) 0x2dc395**: list 0, objects with `+4 & 0x490`
  whose class category (GOT +0x15dc table at the +0x24 byte) is the type, except the player's +0x170 / +0x138 /
  +0x13c words, go through GameObjectManager::despawn.
- **Script::finalize 0x339c81** of these root scripts (no parent) runs ScriptManager::saveGame 0x33e8fc: SaveGame
  ctor, GetDefaultFilename, SaveGame::SampleAndSave 0x344821. So 90, 91 and 92 all save when they end.
- **Revive::update 0x338c41** waits while 90 (busted, 0x338cdc) or 91 (death, findScript(0x5b) at 0x338d66) is in
  state 2; its death branch locks the weapons, switches the HUD weapon and clears the context armor on each update
  while it waits.

### The callees of ScriptManager::setState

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
  (scans of the whole library): 0x10 only Rocket::Update 0x32fe8e; 0x400 Release
  (Script::executeCommand case 23, 0x33b342) and Script::rewind's kept seated car (0x339c32); 0x80 LevelObject::OnSpawn,
  Character::switchMoveAnimation's nameless car, SideMission::stop, TaxiSideMission::dropOff. The level car records
  carry 0x244, the city NPC records their own word (CityNpcRecord::flags4).

## OG-650: the last-used car and the weapon tutorial

Two statements of `RetailWorldScriptManagerHost` (world_host_script_manager.cpp).

**`ScriptManager::setState` 0x33f1ed, 0x33f2c0..0x33f48e** (states 1 and 4 with PlayerTest +0x13c set). The original is described in the section above. The body is `retailRelocateLastUsedVehicle` and the SpawnPoint walk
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

**Tests** (tests/world_host_script_manager.cpp). The `weaponTutorial` and `weaponTutorialMission4` traces match to
their last row. With the retail data, the host also runs over a loaded `RetailWorldSession`: the tutorial through
`RetailScriptManager::update`, and the car that `Menus::ServiceCarRental` stores in +0x13c through states 1 and 4.

## Script commands in the original

### Checkpoints and shops

- **WaitCheckpoint on a Shop.** WaitCheckpoint 0x33a8fe's first run on a Shop source is `addAi(source, true)`, which calls
  Shop::trigger(false) 0x305e29 (`if (flags & 2) +0x68 = value`). The enter press is Shop::trigger(true)
  (handleEnterShopPressed 0x32e5bd: +0x68 and pushState<GSWeaponShopMenu>), and Shop::triggered 0x305ccd reads +0x68.
- **The required car.** `LevelObject::isEnabled` 0x31683d is `ldr r0, [r0, #4]; ands r0, #1`: +4 bit 0. `LevelObject::enable`
  0x316f55 sets +4 |= 3; `LevelObject::disable` 0x316e81 returns at once when isEnabled is false (0x316e88), else clears
  bit 0 (0x316eaa..0x316eae) and takes the object off the enabled lists. WaitCheckpoint / WaitCheckpointCar (64 / 105,
  0x33a8fe; case 105 shares case 64's code) tests the required car only for a metatype 23 checkpoint (`CheckpointDrive_*`,
  GameObjectManager::GetMetatypeFromName 0x315a41's longest prefix): with the player out of that car it highlights the
  car, `if (isEnabled(checkpoint)) disable(checkpoint)` and shows 0x3059; seated again, `if (!isEnabled(checkpoint))
  enable(checkpoint)`. So every frame on foot tests isEnabled of a checkpoint the VM no longer holds as active.

### OG-591: the lock of the weapon shop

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

After a Continue past script 18 the shop is locked, as in the original:

- ScriptManager::loadGame 0x33ef25 calls LoadAndApply (0x33ef62). LoadAndApply calls resetGame(true, -1) at 0x344734,
  whose GetFirst(0) walk locks every s_type 13 object (`cmp r3, #0xd` at 0x33edc2, Shop::lock at 0x33edc8).
- GS3DStuff::load loads the objects (loadCityGameObjects 0x2dfc9c / 0x2dfeae) before loadScript (0x2e0330). Nothing
  after it enables a Shop.
- None of LoadAndApply's callees reaches a LevelObject (SAVES.md, table of blocks).
- Block 15 restarts only root scripts whose state is not 0. Script::finalize sets script 18's state to 0
  (setState 0x339c90), so script 18 is not restarted.
- The Shop::unlock callers are only 0x339b24 (rewind), 0x33a6be (77) and 0x33b7ec (WaitCheckpoint). Every one is a
  command of a script naming the shop, and only script 18 names it .
- LevelObject::enable's direct callers are 0x2f19e6, 0x2f756e (Checkpoint::enable) and 0x30bb72 (Vehicle::enable).

`RetailShopLock` (retail_mission.h) is a small model of these statements for the test `retail_mission_lifecycle`. The test
runs the 200 commands of script 18, rewinds after each and checks the lock. The game itself uses the ported Shop and
Script objects.

### Cars and seats

- **Enable repairs.** Enable (21, 0x33b490) of a car calls the Vehicle's vt+0x74, Vehicle::enable 0x30bb65, which always ends
  in Vehicle::repair 0x30b9a5. Repair sets health to getMaxHealth (vt+0x4c, +0x394), clears +0x1a5 (exploding), and resets
  the deformation. So damage from an earlier mission is gone.
- **MoveTo to a car seats the player.** ScriptManager::moveObject 0x33f0f9 with a vehicle (s_type 3) target:
  PlayerTest::setVehicle (vt+0x10), +0x138 = the car and +0x174 = 5 (0x33f1a8..0x33f1be), so the next PlayerTest update (case
  5: enterCar, flags240 0x400) seats the player.
- **Release.** Release (opcode 23, 0x33b322) is `LevelObject +4 |= 0x400` (0x33b33c..0x33b346) and nothing else, unless
  blocking commands are being skipped (0x33b330): then it is vt+0x78, `Vehicle::disable` (0x33bc40..0x33bc48).
  PlayerTest::teleportTo 0x304894 calls stopDriving 0x304701 for a seated player.
- **Despawn of a released object.** GS3DStuff::checkForDespawn 0x2dd0c1, for an object with `+4 & 0x490`: a live NPC (type
  class 5, not isDead vt+0x54) is kept while its +0x1ac is 3, +0x164 has 0x200 and the player is within 15000 cm; a live
  vehicle (class 3) likewise (+0xf0, +0x158 0x1000), and also while it is the player's vehicle (+0x170 / +0x138 / +0x13c).
  Otherwise it is despawned when +4 has 0x800, or its squared distance from SpawnPoint::s_outterCenterCiv (camera + 1700 cm)
  reaches 9e6 (3000 cm), from s_outterCenterCar (camera + 3900 cm) 0x1ee56f2 (about 5692 cm) for a vehicle, or its class is
  12. GameObjectManager::despawn 0x316579 of a named car is vt+0x78, Vehicle::disable 0x310fa9.
- **The player's car is only a pointer** (PlayerTest +0xc0, +312, +316, +368). Taking a parked car changes nothing for the car
  a script enabled.
- ProtectCar's evaluate 0x3376b9 reads its own Vehicle: it fails when isDead 0x307b71 (vt+0x54, health <= 0) and the
  exploded byte +0x1a5 are both set.
- WaitStolen (89, 0x33a2aa) compares the name (+0x1c) of the player's getVehicle with the command's. A SpawnPoint car has no
  name, so the wait goes on. WaitCheckpointCar (105) compares the player's car with its own object (0x33c5ba); meanwhile it
  highlights and marks that object (0x33c5c2, 0x33c5d0) and disables its checkpoint (0x33c5f8).
- Release (23), Disable (22), Enable (21), MoveTo (24), StopObject (99), WaitKilled (87) and DestroyCar (106) use
  `ScriptManager::findObject(name)`.

### OG-416: WaitForStop

Script::executeCommand case 5 (WaitForStop, 0x33b6be) holds the script until the named object has stopped. The retail
scripts hold 151 WaitForStop commands: 110 on NPCs, 39 on the Player, 2 on vehicles (script 1 command 49, aCadillac_00, and
script 37 command 72, aPickup_00).

- For an NPC the wait passes when +0x164 & 0x4000 (0x33bbce..0x33bbd6). NPC::walkToLocation 0x2fd7c5 clears that bit (+0x164
  &= 0xffffbfe1, |= 1) and NPC::Update sets it at 0x300848..0x30084e (with an EventManager event and Character::startTurn)
  when the walk ends.
- The player and a Character test the 0xfe movement bits.
- A vehicle tests its speed == 0 (0x33b6fe..0x33b704).

The player's case: PlayerTest::walkToLocation 0x301535 sets
+0xf0 |= 0x8000 and calls Character::walkToLocation 0x2f400d, which stores
the walking state 2 in the low byte of Character +0xec (PlayerTest +0xf0, the
word case 5 tests & 0xfe at 0x33bf78..0x33bf7e). PlayerTest::Update 0x304ec9
tests 0x8000 (0x305112). Once the squared distance to the destination is
below +0x7c (0x305192), it clears the bit (0x30565e, mask 0xffff7fff) and
calls vt+0xc. That slot is PlayerTest::Stop 0x301a3d (vtable 0x4aaf30 + 8 +
0xc), whose Character::Stop 0x2f1d3d stores the idle state 1. So the player's wait also ends when the walk ends.

### OG-420: the arrival radius of a walk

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
  startTurn(8). The hand-off happens in that same update :
  EventManager::raise 0x35494c calls each listener at once,
  NPCController::onEvent 0x34228c looks the (state, code 1) transition up and
  calls switchState (vt+0xc) at once, and switchState's state 1 (for example
  CivPassiveController 0x340bda) calls NPC::goToNextPoint, which sets the next
  waypoint's destination. NPC::Stop 0x2fd821 = Character::Stop 0x2f1d3d (idle state 1,
  animation 212) plus `&= ~3`. The player clears 0x8000 (0x30565e), calls
  PlayerTest::Stop 0x301a3d (Character::Stop, then zero velocity on the
  collision body) and startTurn(8). So the actor stops where it is.
- A plain Character (s_type 1) has no arrival test: Character::walkToLocation
  0x2f400d and Character::Update 0x2f405d never call setDestination.
- Facing: each update calls Character::turnToward(adjusted destination)
  0x2f3e98, which sets the rotation at once, so a walk heads straight for its
  current destination. The adjusted destination (+0x68) is the destination
  when Character::CheckDestination 0x2f2135 finds it reachable
  (LevelObject::canGoToPoint).

### Blocking tutorials

- ShowTutorial (112, 0x339dbc) pushes only when ScriptManager +0x4e is set (`ldrb` at 0x339dc2). That byte is a user option:
  the ctor 0x33cfc6 stores 1, and Menus::OptionGameSettings::Notify and Preferences::LoadAndApply block 3 write it.
- GSBlockingTutorial::ctor 0x2e0cf4 calls ScriptManager::pause (+0x4c = 1), and ScriptManager::update 0x33f510 returns on entry
  while it is set. StateMachine::update 0x2d6368 updates only the top state. So the world and the script stand still under
  the caption.

### Attack orders

Opcode 46 (0x33ac02) sets every faction 1 / 2 NPC attacking (NPC::attackTarget(NULL), the target from getAttackableTarget).

### Vehicle::explode

- Vehicle::explode reads three bits of Vehicle +344: bit 16 (0x3130ce; set: LevelObject::showHighlight(-1) and
  ScriptManager::displayOnMinimap(false)), bit 27 (Vehicle::stopSiren 0x308171) and bit 14 (Vehicle::cleanupTargetDetection
  0x310881). Their only writers are Vehicle::rent (rent(true) only from Menus::ServiceCarRental), Vehicle::playSiren (only from
  _processAIFlags) and Vehicle::_processAIFlags (only from Vehicle::Update).
- Vehicle::explode's effects: 0x3131e2..0x3131e8 health (+0x398) = 0, then 0x3131ec..0x3131fa
  `PlayerTest::GetPlayer()->vt+0x1c` (PlayerTest::getVehicle 0x301231: +0xc0, NULL in a cinematic while +376
  is clear) `== this` -> 0x31333e..0x313346 PlayerTest +0xe0 = 0. Then playEx(110), drawExplosion and
  applyExplosionDamage (0x31325a), and only then Vehicle::stopDriving (0x313260, setDriver(0) and +4 |= 4; it
  does not move the player).
- Explosion::applyExplosionDamage 0x32f769 runs with radius 700 and damage 800, and the car is the source.
  PlayerTest::applyDamage 0x30142d gets the bool argument 1, so the armor does not count.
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
- EventManager::raise of EvVehicleDestroyed has one receiver, AIManager (AIManager() attaches 17 / 18 / 20 / 21). Its onEvent
  removes the car's VehicleController.
- Scripts that make a car explode: 36 (WaitKilled aPickup_00), 54 (WaitKilled aAmbulance_01), 59 (SetUsUpTheBomb / DestroyCar
  aVan_00) and 62 (SetUsUpTheBomb aPorsche_00).

### OG-659: the direction of an authored yaw

Every authored rotation (a level record's three rotation ints, a marker's Transformation) becomes a
quaternion through `quaternion::set` 0x2185c9 (degrees times pi / 180, Euler), and the scene draws it with
`quaternion::getMatrix_transposed` 0x1c7f4d. So an authored yaw t faces (-sin t, -cos t): `LevelObject::GetFront` 0x31782d
and `Transformation::GetFront` 0x30794d give the same. The
ARM code was run for 0, 30, 45, 90, 135, -175 and 180 degrees.

Five retail records have an X or Y tilt: SpawnParkedCarSU_11, _12 and _13 (1 degree), Marker_C2M9van01 (159, 0, -85) and
Marker_C2M10Loco05 (-180, 25, 175). At Marker_C2M10Loco05 the original front points to (-0.079, -0.996), the opposite of what the Z angle alone gives, because
the 180 degree X rotation turns the character over. A character placed there takes the heading of that front.

Six parked cars start inside the collision, at their authored heading:

| Point | Where |
| --- | --- |
| 175 SpawnParkedCar_21 | in a Jump, 40.1 cm |
| 182 SpawnParkedCar_28 | own local cliff, 41.1 cm |
| 183 SpawnParkedCar_29 | own local cliff, 79.2 cm |
| 184 SpawnParkedCar_30 | own local cliff, 32.8 cm |
| 185 SpawnParkedCar_31 | own local cliff, 54.0 cm |
| 709 SpawnParkedCarBH_26 | own local cliff, 3.5 cm |

The ContactFilter refuses the spawn pair at these points, so the original leaves those cars where they are, and so does the
port. The cars at the basketball court stand nose-in to the wall (VEHICLE.md "OG-419").

### OG-686: taking a traffic car from its driver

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

The script checks have a case `traffic` that takes a car out of the traffic (OG-748 below).

## OG-694: the attacked target of a SpyTarget mission

`MissionConditionStayBetween` (opcode 100 SpyTarget) is the only mission condition that is an IEventReceiver. Its
constructor 0x337eb4 attaches `this + 4` to event 16 (EvNPC) of the Application's EventManager (0x337f06), its
destructors 0x338094 / 0x338110 detach it, and `onEvent` 0x337d5c stores +0x14 = 1 when the event's state is 9 and its NPC
is the target (+8). `evaluate` 0x337db8 answers false on that byte (0x337dce) before it reads a position. State 9 comes
from one place, `NPC::notifyAttacked` 0x2fed44, whoever attacks.

- The retail session binds `RetailStayBetweenEvents` to its condition list: a StayBetween is attached to the session's
  EventManager while it is registered.
- The failure has no reason line. The condition does not override `IMissionCondition::cause` 0x336a6c (-1), so
  GSFailure::draw2d shows the caption 0x304d (MISSION FAILED) alone.
- Scripts 1 (YakuzaB_00) and 25 (Loco_00) spy on NPCs. Script 37 spies on aPickup_00, a Vehicle. No EvNPC 9 ever names a
  Vehicle, so attacking that pickup does not fail the mission through this event, in the original or here.
- Script 1's ring is 2005 to 2230 cm and most guns reach 2000 cm: in it, only the weapons 7 (4000 cm) and 8 (13000 cm) can hit
  the target.

`world_host_script_manager_assets` checks the attach, the target and state compares, the failure and the detach on the
loaded session.

## OG-748: the script checks

`--session-script-smoke-test <script>[:<case>] ` (session_script_checks.cpp) writes a save in which only that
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

These checks are not a run through the story. The ctests `retail_session_script_*` run eleven of them.

MissionConditionPhotographQuickly 0x3374b5 registers its target with `PlayerTest::addPhotoTarget` (0x3374d4);
`RetailScriptFlowWorld::playerAddPhotoTarget` does it in the port.

## OG-753: the calls of the mission conditions

Every constructor, destructor, evaluate and event handler of the eight conditions was compared call by call with the
session. The calls that the player sees:

| Original | Call | Effect in the game |
| --- | --- | --- |
| StayWithin constructor 0x3381a9 | `displayOnMinimap(target, true, true)` 0x3381d8, `showHighlight(1)` 0x3381e0 | the place or car to stay near is on the minimap and highlighted (scripts 48 and 76) |
| StayWithin destructor 0x3385d9 | `displayOnMinimap(target, false, true)` 0x3385f4, `showHighlight(-1)` 0x3385fe, texts 15 and 16 NULL | both go away |
| StayBetween constructor 0x337eb5 / destructor 0x338111 | `showHighlight(0)` 0x337f0e / `showHighlight(-1)` 0x338148 | the target to follow is highlighted |
| BeQuick, SetUsUpTheBomb, PhotographQuickly, StayWithin evaluate | `MenuManager::setText(15, "mm:ss:t")` (BeQuick 0x336bbc) | the time left |
| StayWithin evaluate 0x33820d | `MenuManager::setText(16, ...)` | the "come back" warning |
| PhotographQuickly evaluate 0x3373d1 | `PlayerTest::clearPhotoTargets` 0x337486 | the photo targets are dropped after the photograph |

- `RetailMissionConditionWorld` is the conditions' way to the MenuManager, the StringManager and the player.
  `RetailWorldMissionHost` binds it. A list without it (in some tests) only reports the values.
- `RetailMissionConditions::add` takes the part of a destructor that needs the script facade. `destroy` runs it once, for
  every way a condition ends: opcode 68, the mission's end or failure, and the unloading of the session.
- The original's destructor uses its target pointer without a check. In the session the target may be destroyed first when
  the world is unloaded, so the calls hold the object through `RetailScriptFlowWorld::keepObject` and are left out for a
  destroyed one.
