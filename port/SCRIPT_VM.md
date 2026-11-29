# Original mission Script VM (OG-114)

`retail_script_vm.h/.cpp` is a native port of the retail Script VM in
`libsanangeles.so`. It ports `Script::executeCommand` 0x00339cb9 (all opcodes),
`Script::execute` 0x0033cf55, `Script::nextCommand` 0x0033ce19,
`Script::rewind` 0x003399f1 and the Script methods those functions reach:
`setState` 0x0033922d, `finalize` 0x00339c81, `lockScript` 0x0033993d,
`unlockScript` 0x00339269, `executeSubScript` 0x0033cf15,
`setScriptObjectAction` 0x0033999d, `unsetScriptObjectAction` 0x003398b5, and
`addCommand` 0x003390a5. It also ports the ScriptManager parts the commands use:
`findObject` 0x0033ed19, `findScript` 0x0033d021, `skipBlockingCommands`
0x0033d035, `resumeBlockingCommands` 0x0033d3d1, `isInCinematic` 0x0033d04d,
`freezeRunningScripts` 0x0033e9c1, `unlockFrozenScripts` 0x0033ecc1,
`rewindRunningScripts` 0x0033ec05 and `reachRunningCommand` 0x0033d271. The
script loop of `update` 0x0033f511 is `executeRunningScripts`, and the script
loops of `loadScript` 0x0033ef8d and `resetGame` 0x0033ed95 are
`activateStartupScripts` and `resetScripts`. Every function listed is
`matched` in `games/gangstar-wch/config/functions.tsv`, so the decompiled
`src/game/scripting/Script.cpp` and `ScriptManager.cpp` compile to the retail
bytes. The port follows those sources statement by statement.

Production playback is not rewired. `city_view`/Vulkan playback and
`RetailScriptExecution` in `retail_mission.cpp` are unchanged. Integration is
OG-115/OG-005.

## Command layout and decoding

`ScriptManager::loadScript` reads a big-endian `DataStream`. The format is a
script count, then for each script a command count, then for each command a
`size` word followed by `size` bytes. `loadCommand` 0x0033ddd5 switches on
`Peek4()` and constructs one of 97 `Structs::<Command>` records. Each record's
`Read` reads `opcode = ReadInt()` and then its fields in declaration order
(`ReadInt` for `int`, `ReadAndAllocateString` for `char*`). `loadScript`
seeks to the record end, so trailing bytes are ignored. An opcode without a
case returns null, and `loadScript` does not add a null command. The command
index therefore counts loaded commands, not file records.

The record framing comes from the existing reader, `loadCityScriptProgram` in
`city_assets.cpp`, which yields `{opcode, payload}` per record. There is no
second file parser. `decodeRetailScriptProgram` decodes only the payload
fields, using the `loadCommand` schema table (`retailScriptOpcodes()`).
`city_assets` has typed decoders for about 40 opcodes and none for the rest, so
a VM-side field decoder was needed. It reuses the framing and reproduces only
the per-opcode `Read` field order. Errors are checked: a truncated payload
throws, and dropped records and trailing bytes are counted.

Retail `allscripts.gmap` has 106 scripts, 12,450 commands and 93 distinct
opcodes. No record is dropped and no record has trailing bytes. The loaded
opcodes absent from retail data are 9, 32, 33 and 98. The test
`retail_script_vm --assets <dir>` checks these counts.

`Script` fields (Script.h): `commandIndex` +32, `unknown40` +40 (Wait/Dialog/
WaitIfNotPhotographed counter), `unknown44` +44 (Dialog waits for a press),
`state` +52 (0 locked, 1 frozen, 2 running, 3 waiting for child), `context` +56,
`parent` +60, `missionId` +64, `source` +68 (per-command object, cleared by
`nextCommand(-1)`), `unknown72` +72 (WaitCheckpointCar vehicle) and
`objectActions` (`std::map<LevelObject*, int>`).

## Interpreter semantics

- **Tick order.** `executeRunningScripts(elapsed)` visits scripts in index order
  and calls `execute` on each script that is in State2 *when it is reached*.
  A script that a lower-index script unlocks or resumes runs in the same tick.
  One with a lower index waits for the next tick.
- **Execute.** While the script is in State2 and not ended,
  `executeCommand(cmd, elapsed, -1)` runs. When it returns true, the VM advances
  with `nextCommand(-1)` and then calls `EventManager::refresh`. Any number of
  commands that complete immediately run in one tick, in order. Commands at the
  same nominal timestamp keep their file order, and a blocking command between
  them holds the commands after it.
  If the index reaches the end (in any state), `finalize` runs `rewind`, sets
  the script to State0, and then sets the parent to State2 or saves the game.
  Parent links are never cleared, so a script played once as a child resumes
  that stale parent whenever it ends later.
- **Wait (57).** On the first call the counter is set to the duration and
  elapsed time is not subtracted. Later calls subtract elapsed time. The wait
  completes when the counter is below zero, or immediately while blocking
  commands are skipped. Wait(400) at 100 ms ticks completes on the 6th call.
  Wait(0) completes on the 2nd call, and never if elapsed is 0. Dialog (56)
  shares the same counter.
- **Child scripts (1).** `executeSubScript` sets the child's parent, puts the
  child in State2 and the caller in State3. The caller has already advanced
  past PlayScript. When the caller passes `argument != -1` (reach mode), the
  child also runs `nextCommand(argument)`.
- **Contexts and freeze.** `setState(State2, ctx)` takes the player context
  when `ctx` is AnyContext. A context different from the player's leaves the
  script frozen (State1) with that context. MissionStart (65) freezes every
  other running script in the player context and releases held checkpoints
  (64/105). MissionOver (67) unlocks the frozen scripts of the player context.
- **Reach mode.** `nextCommand(index)` increments the skip cursor and then runs
  commands with `elapsed = 0` and `argument = index`. Their return values are
  ignored. It stops at the opcode `index`, when the script leaves State2, or at
  a checkpoint while the mission state is 0. `resumeBlockingCommands` calls
  `Mission::update(0)` when the cursor drops from 1.
- **Rewind.** If the script has not ended, the VM resets the race and reverts
  every object action:
  - bit 1: disable the object. The exception is the player's live vehicle,
    which is flagged `0x400` instead.
  - bit 2: highlight -1. Bit 4: minimap off.
  - bit 8 and bit 16: shop unlock or lock.
  - bit 64: restore the wanted level.
  - bit 32: untag the kill target.
  - bit 128: release the weapon limit.
  - bit 256: remove placed items.
  - bit 512 and bit 1024: end the cinematic, reset the camera and enable touch
    input.
  Rewind then zeroes `taggedCount`. In every case it clears the map, the
  index, `source`, `unknown72` and the counter, and hides the spy gauge if the
  drive-badly score is above zero.
- **Operand order.** The original evaluates world-call arguments left to right
  (for example `GetMatID`, `GetTriID`, then `GetPosition` in Enable). The port
  sequences them explicitly. MSVC would otherwise evaluate them right to left.

## Script 33 ordering case

Retail script 33 commands 42-50 are WalkTo(Player), Wait 700, SetAnim2, Wait
300, Dialog(duration 0, held), Wait 400, WaitForStop(Player) (opcode 5, which
`city_assets` calls StopObject), MoveTo(Marker_Pedro_C3M1_02A, Player) and
Wait 500. The cases below use 100 ms ticks with the screen pressed from tick 20.

- If the player has stopped by the time Wait 400 ends (tick 25), Wait 400,
  WaitForStop and MoveTo all complete in tick 25 in file order. The trace shows
  three refreshes, then `moveObject(Player, marker)`, and Wait 500 starts.
- If the player is still moving, WaitForStop blocks from tick 25 to tick 29
  with the counter at -1. It and MoveTo complete in the tick the movement flags
  clear (tick 30). MoveTo never runs before the stop predicate passes.

The original ARM code produced both sequences, and the native VM reproduces
them exactly, with the decoded retail commands and with the synthetic slice.

## Opcode table

Branch is the `executeCommand` jump-table target, read from the GOT-relative
table at 0x0042e848. The default branch 0x00339cda returns true. "Blocks"
means the opcode can return false and hold the script. Counts are retail
commands. Host calls are `RetailScriptHost` methods in call order. `find` is
`findObject` (Player, Me, else `gameObjectByName`).

| Op | Struct | Operands | Branch | Count | Control/timing | World calls (host) |
|---|---|---|---|---|---|---|
| 0 | SetMe | S | 0x339cf8 | 17 | - | find, s_me := result |
| 1 | PlayScript | I | 0x33b722 | 263 | child State2, self State3 | (VM) |
| 2 | LockScript | I | 0x33b67a | 14 | target State0, release its checkpoint | displayOnMinimap, disable |
| 3 | UnlockScript | I | 0x33b716 | 70 | target State2 | playerContext |
| 4 | NoPayload | - | default | 1 | startup marker | - |
| 5 | WaitForStop | S | 0x33b6be | 151 | blocks until stopped/skip | player flags&0xfe; cat 2/3 speed==0; cat 1 movementFlags&0xfe; cat 5 npcFlags&0x4000 |
| 6 | SetAnim | SS | 0x33b642 | 361 | - | setAnimation(name,1,true,credit_dance,false) |
| 7 | SetAnim2 | SSS | 0x33b686 | 638 | - | setAnimation, setNextAnimation |
| 8 | SetAnimSpeed | SI | 0x33b34c | 2 | - | setAnimationSpeedMultiplier |
| 9 | DebugScript | S | default | 0 | - | - |
| 12 | CamSet | SI | 0x33b5c0 | 1002 | - | setSceneCamera, cameraEnterMode(3, 0, skip?0:ms/1000), setTouchScreenInputs(false) |
| 13 | CamDefault | I | 0x33b552 | 136 | - | setSceneCamera(0), vehicle, isEnabled, cameraEnterMode(2 car 0.1 / 0 player ms/1000), setTouchScreenInputs(true) |
| 15 | cinematic start | - | 0x33b614 | 246 | blocks until cinematicState 2 | menuPopTo(Tutorial), setManagerState(skip?2:1), action 512 |
| 16 | cinematic end | - | 0x33b3e6 | 109 | blocks until cinematicState 0 | setManagerState(3[,0]), player flags &~0x8000, vehicleStartDriving |
| 17 | startup cinematic start | - | 0x33b460 | 1 | blocks until state 5 | menuPopTo, setManagerState(skip?5:4), action 1024 |
| 18 | startup cinematic end | - | 0x33b43c | 1 | blocks until state 0 | setManagerState(6[,0]), vehicleStartDriving |
| 21 | Enable | SS(marker,object) | 0x33b490 | 755 | - | isEnabled/disable (released), enable, rotation/setRotation, position/setPosition, materialId, triangleId, position, initPhysics, aiAdd*, npc search origin, action 1 |
| 22 | Disable | S | 0x33b250 | 487 | - | disable, clear action 1 |
| 23 | Release | S | 0x33b322 | 284 | - | object flags \|= 0x400, or disable when skipped |
| 24 | MoveTo | SS(marker,object) | 0x33b270 | 560 | - | NPC into vehicle: raiseNpcDespawn, initInVehicle; else position x2, turn in place (<=10 cm, cat 5/8), or moveObject(object, marker) |
| 25/26 | ActorWalkTo/RunTo | SS | 0x33b37c/0x33b1e4 | 264/161 | - | front, setTurnDirection(-front), position, walk/runToLocation; skip: moveObject |
| 29 | ActorAttack | SS | 0x33b186 | 167 | - | player: setTarget, playerAttack(false); else setFactionAsEnemy (target player), setNextAnimationIndex(-1), npcAttackTarget |
| 32/33 | ActorFollow/StopFollow | SS/S | 0x33b168/0x33b152 | 0/0 | - | Character +264 follow target |
| 34/35 | ActorWalkPath/RunPath | SS | 0x33b0ec/0x33b084 | 12/36 | - | setNextAnimationIndex(-1), flags356 &~0x40, npcSetPath, aiRemoveNpc, flags356 0x8000 clear (34) / set (35), aiAddNpc(1) |
| 36 | ActorLoopPath | S | 0x33afa4 | 8 | - | vehicleLoopPath / npcLoopPath |
| 37 | VehicleChasePlayer | SS | 0x33afda | 12 | - | enable+aiAddNpc+action 1, initInVehicle, NPC +320, aiRemove/AddVehicle(8), ai target, flags344 \|=0x400800 \| lrand48 bit, target speed, 0x1000 |
| 38 | ActorGetIn | SS | 0x33af38 | 1 | - | player: pending vehicle, playerInitDriving(false); else goToVehicle |
| 39 | ActorGetOut | S | 0x33af0c | 13 | - | player: playerStopDriving(7)+finished (skip) or (6); else getOutOfVehicle |
| 41 | FadeIn | I | 0x33aeb0 | 377 | blocks for duration | controlLock/Unlock, fade statics, missionResumeFadeOut |
| 42 | FadeOut | I | 0x33ae4a | 367 | blocks for duration | controlLock/Unlock, fade statics, missionSkipFadeOut |
| 43 | SetDecal | I | 0x33ae38 | 2 | - | setIntroAnimation |
| 44/45 | AttackAsGood/Bad | S | 0x33ac9a/0x33ac6e | 27/50 | - | NPC faction 1/2 |
| 46 | factions attack | - | 0x33ac02 | 26 | - | gameObjects, per NPC faction 1/2: setNextAnimationIndex(-1), npcAttackTarget(0) |
| 47 | ShowTutorial | II | 0x33abb8 | 8 | - | setTutorialIds(arg2,arg1), menuStateDepth, menuPopAll, menuPush |
| 48 | HideTutorial | - | 0x33ab78 | 10 | - | menuDepth, menuPopTo |
| 49 | WaitPathEnded | S | 0x33ab38 | 18 | blocks until waypoint>=size | vehicle/npcPath, waypoint, pathSize, vehicleSetPath(0) |
| 52 | CarDriveTo | SS | 0x33aaf2 | 8 | - | vehicleSetSpeed, position, vehicleDriveTo; skip: moveObject |
| 53 | CarSetSpeed | SI | 0x33aaca | 52 | - | Vehicle +776 = kmh*1000/3600 |
| 55 | CarSetPath | SS | 0x33ad9e | 20 | - | vehicleSetPath, aiRemoveVehicle, aiAddVehicle(1), vehicleSetSpeed |
| 56 | Dialog | III(ms,anim,text) | 0x33ad44 | 652 | blocks: duration, or press when 0 | textId, setTextId(2), screenDimensions, dialogBottomLimit, setDialogCharacterAnimation, show/hideDialogArrow, screenPressed |
| 57 | Wait | I | 0x33ad06 | 2864 | blocks (see above) | - |
| 60 | PlaySfx | I | 0x33acc6 | 201 | - | soundPlayEx (not when skipped) |
| 61/63 | StopSfx/StopMusic | I | 0x33ae1e/0x33aab0 | 1/117 | - | soundStop(id,-1,0) |
| 62 | PlayMusic | I | 0x33addc | 116 | - | soundStop(25), soundStop(14), soundPlayPriority |
| 64/105 | WaitCheckpoint(Car) | S/SS | 0x33a8fe | 131/64 | blocks until reached | enable, aiAdd/shopTrigger, positions, metatype, radius, wanted window, marker/minimap, messages 0x3021-0x3024/0x3059, stop, disable; skip: moveObject(player) |
| 65 | MissionStart | I | 0x33a89a | 62 | blocks until mission state 3/4 | menuPopTo, missionState, missionStart(id, skip?0:-1), freeze others |
| 66 | MissionObjective | I | 0x33a888 | 210 | - | missionObjective |
| 67 | MissionOver | - | 0x33a872 | 50 | - | missionOver, unlock frozen |
| 68 | MissionClearConditions | - | 0x33a864 | 52 | - | missionClearConditions |
| 69/70/71/72/73/74/100/117 | mission conditions | IS/SI/SII/-/I/IS/SII/SI | see table | 14/45/5/3/10/2/3/1 | - | missionRegisterCondition (kind per ctor) |
| 76/77 | LockShop/UnlockShop | S | 0x33a6d2/0x33a6b4 | 2/2 | - | shopLock/Unlock, action 8/16 |
| 79 | GiveWeapon | I | 0x33a698 | 3 | - | unlockWeapon, hudSwitchWeapon |
| 80/81 | LimitToWeapon/release | I/- | 0x33a67c/0x33a64c | 115/87 | - | hudLimitToWeapon, weaponLimitedTo, action 128 |
| 82 | NPCWeapon | SI | 0x33a616 | 186 | - | npcSetWeapon, npcEquipWeapon |
| 83/84 | PlaceItem/remove | IS/- | 0x33a5e6/0x33a510 | 3/3 | - | position, placeItem / removeAllPlacedItems, action 256 |
| 85 | TagForKill | S | 0x33a59c | 194 | - | vehicle/npcTagForKill(true), taggedCount++, action 32 |
| 86 | drive badly | - | 0x33a3a8 | 2 | blocks until score 0 | vehicle, vehicleHealth, wanted, spy gauge, objectives, vehicle event/wheels/skid/speed |
| 87 | WaitKilled | S | 0x33a526 | 46 | blocks until dead | isDead, explosion finished, highlight, minimap |
| 88 | WaitShot | S | 0x33a484 | 3 | blocks until photographed | isPhotographed, highlight, minimap |
| 89 | WaitStolen | S | 0x33a2aa | 38 | blocks until player drives it | vehicle, objectName, highlight, minimap, missionFail (exploding); skip: moveObject |
| 90 | WaitWantedLevel | I | 0x33a292 | 14 | blocks | wantedLevel |
| 91 | wait tagged kills | - | 0x33a470 | 54 | blocks until taggedCount 0 | - |
| 96/97/98 | Set/Raise/DropWantedLevel | I | 0x33a44e/0x33a4de/0x33a356 | 29/6/0 | - | wantedLevel, setWantedLevel(clamp 0..5), processWantedLevel |
| 99 | StopObject | S | 0x33a280 | 216 | - | stop |
| 101 | WaitEscape | SI | 0x33a0a2 | 28 | blocks until distance >= arg | vehicle, sceneNodeVisible, highlight, minimap, positions, isEnabled, isDead |
| 102 | StartRace | S | 0x339ffc | 11 | blocks 3 s countdown | raceReady, wanted store/reset/lock, missionObjective(0x60b0), setTextString, soundPlayEx(221/216), raceSetPlayerPath, raceGo, setTextId(0x30f7), hudShow |
| 103 | AddRacer | SIS | 0x339fa2 | 15 | - | raceAddOpponent |
| 104 | wait race end | - | 0x339f64 | 11 | blocks while racing | raceEvaluate, racePlayerWinner, raceReset, missionFail, wanted unlock/restore |
| 106 | DestroyCar | S | 0x339f54 | 1 | - | vehicleExplode |
| 107 | KillNPC | S | 0x339f42 | 11 | - | Character +220 health = 0 |
| 108 | WaitForLock | S | 0x339ee6 | 1 | blocks until lock target | lockTarget, isDead, highlight, minimap |
| 109/110 | context 0/1 | - | 0x339e76/0x339e06 | 2/6 | script context := 0/1 | soundStop(ambient), playerSwitchContext, soundPlayEx(ambient) |
| 111 | HudHighlight | I | 0x339de8 | 6 | - | hudBlink |
| 112 | blocking tutorial | II | 0x339dbc | 4 | - | setTutorialIds, pushBlockingTutorial |
| 113 | record chapter end | - | 0x339dac | 7 | - | recordEndChapter |
| 114 | SetPhotoTarget | S | 0x339d68 | 2 | - | highlight, minimap, playerAddPhotoTarget |
| 115 | FlagAsInRace | S | 0x339d4a | 1 | - | flags344 \|= 0x10000000 |
| 116 | WaitIfNotPhotographed | SI | 0x339d0c | 1 | blocks for duration | isPhotographed |

Condition branches: 69 0x33a820, 70 0x33a7dc, 71 0x33a7ac, 72 0x33a76c,
73 0x33a734, 74 0x33a6f0, 100 0x33a242 and 117 0x33b40a. The jump-table slots
for opcodes 10, 11, 14, 19, 20, 27, 28, 30, 31, 40, 50, 51, 54, 58, 59, 75, 78
and 92-95 hold the default branch, and `loadCommand` constructs nothing for
them.

**Coverage.** 97 opcodes are decoded and implemented, which is every
`loadCommand` case. All 97 are executed and verified by the differential trace
described below. 91 opcodes are host-bound, meaning they can reach a world
host method. Six use only VM state: 1 and 3 read only `playerContext` through
`setState`, and 4, 9, 57 and 91 read nothing. The host has 182 methods.

## Host interface

`RetailScriptHost` holds 182 pure virtual methods, and each one names its
original callee and address, or the field it stands for. There are no default
implementations. `bind(nullptr)` and an unbound VM throw `RetailScriptError` on
the first world access. A null object that the original would dereference
throws `RetailScriptError` with the opcode and record index. The original
faults at that point.

These existing native systems could back the host methods:

| Host group | Candidate native backing |
|---|---|
| object lookup, `gameObjects` | `RetailGameObjectManagerLists` / `RetailGameObjectList` (retail_game_object_list), OG-099 LevelObject |
| enable/disable/position/rotation/physics | OG-099 LevelObject lifecycle (LEVEL_OBJECT.md), `RetailScenePoolManager` (retail_scene_pool), PhysicAttributes height state in retail_height |
| animation | retail_actor_animation / retail_actor_animation_host / retail_timeline |
| Character walk/run/turn/vehicle | retail_actor_controller (`RetailDirectPlayerController`), retail_steering, retail_actor_heading |
| NPC path, flags, AI add/remove | retail_npc_path (`RetailNpcPath`), retail_random_position; AIManager is not ported |
| Vehicle path/speed/drive/explode | not ported (Vehicle row in ORIGINAL_COVERAGE.md) |
| camera | city_view camera (scene cameras decoded in city_assets); CameraManager is not ported |
| menu/text/tutorial/dialog arrow | menu_runtime (`MenuRuntime`), retail_text |
| HUD, weapons | retail_weapon, `RetailMissionHooks::limitHudWeapon` and the HUD path in city_view |
| sound | retail_audio (`RetailAudio`), retail_radio, vorbis_audio |
| wanted level | `RetailWantedState` (retail_mission) |
| mission and conditions | `RetailMissionConditions` / `RetailBeQuick` / `RetailStayWithin` / ... (retail_mission) |
| race, shops, items, Lock, factions | not ported |
| achievements | retail_achievements (`RetailAchievementState`) |
| save | retail_save (`SaveBlock`, `RetailSavedState`) |
| `lrand48` | retail_random48 (`RetailRandom48`) |
| events refresh / NPC despawn | EventManager is OG-115 |
| ScriptManager state / setState / moveObject / displayOnMinimap | OG-115 (retail_minimap for the minimap marker) |

## Evidence

1. **Source match.** Every ported function is `matched` in functions.tsv, and
   the port follows the matched C++ in `Script.cpp` and `ScriptManager.cpp`.
2. **Jump table.** The ELF table at 0x0042e848 gives each opcode's branch. It
   agrees with the existing opcode-5 citation 0x0033b6be, with 64 and 105
   sharing one branch, and with the default slots matching the opcodes
   `loadCommand` does not construct.
3. **Execution oracle (unicorn, review-only).** `og114_oracle.py` and
   `og114_run.py` run the retail ARM `Script::execute`, `nextCommand`,
   `executeCommand`, `setState`, `rewind`/`finalize`, `findObject`,
   `freezeRunningScripts` and `unlockFrozenScripts`. World callees are
   recording endpoints. The tests use the resulting expectations for these
   cases:
   - Wait timing for {400/100, 0/100, 400/33, 1/1, 0/0}.
   - Both script-33 variants, tick by tick (index, counter, state), plus
     call order at ticks 0 and 25.
   - The PlayScript chain with its stale-parent restart.
   - Reach mode.
   - Freeze and unlock.
4. **Differential call-order trace.** `og114_trace.py` runs every
   `loadCommand` opcode once through the original `Script::execute`. The
   setup is:
   - A zero world in which every callee outside Script.cpp and the
     ScriptManager accessors is an automatic recording stub. STLport map code
     runs natively.
   - With and without skipped blocking commands.
   - With the named objects in s_type categories -1, 1, 3, 5 and 13.

   `og114_compare.py` maps the native host calls to the original callee names
   and compares the call order and the advanced command index. All 970 of 970
   cases agree. The two category-5 WaitEscape cases fault in both: the original
   dereferences the null vehicle and the native VM throws. In one case both
   dereference a null Path. The comparison found three argument-order defects,
   in Enable, ActorFollow and the checkpoint/escape distances, and they are
   fixed. `testTraceDigest` locks the native trace text against regressions.
   The scripts are in `port/build/reviews/OG-114/` and are never a runtime
   dependency.

## Limitations

- The differential trace compares callee names and command advancement, not
  argument values, and uses zero-valued world state. Paths that need specific
  world values are verified against the matched source only. These include
  checkpoint metatypes 23/34 with wanted windows, the drive-badly scoring
  arithmetic, the Dialog layout limit and race countdown text, and fade
  intensity values. Fade intensity uses integer `t*255/d` as in the source.
- Some original side effects are not reproduced:
  - `printf` warnings, `printCommand`, and `StringManager::getString` (Dialog
    debug lookup) have no state effects.
  - In WaitEscape, `__builtin_frob_return_addr` is an identity.
  - Opcode 86 drops the `printf` penalty logs.
- Null-pointer dereferences in the original throw `RetailScriptError` instead
  of faulting. `nextCommand(index)` on an empty script throws. The original
  would read past the array.
- `objectActions` iterates in `RetailScriptObject` key order, which mirrors
  the original pointer order only if handles keep address order. Rewind visits
  objects in that order.
- The host fakes in the tests are recording doubles, not world
  implementations. No production binding exists yet (OG-115/OG-005).

## Changes needed in files owned by others (not made)

- `city_assets.cpp` `readActorMovement` maps 34 to `runPath` and 35 to
  `walkPath`. `loadCommand` constructs `ActorWalkPath` for 34 and
  `ActorRunPath` for 35. 35 sets NPC flags356 bit 0x8000 and 34 clears it.
  The `CityScriptActorMovement::Action` names (and CINEMATIC_SCHEDULER.md)
  should be swapped. The behaviour difference is only the 0x8000 bit.
- `decodeCityStopObject` names opcode 5 StopObject. The retail struct is
  `WaitForStop`, and opcode 99 is `StopObject` (`LevelObject::Stop`).
- `CityScriptTutorial` stores `text = argument1` and `title = argument2`. The
  original passes `setTutorialIds(argument2, argument1)`. Only the field names
  are a guess.
- `RetailScriptExecution` (retail_mission.cpp) should be replaced by, or
  delegate to, `RetailScriptVm` in OG-115. Its Wait subtracts elapsed time on
  the first call (`waitRemainingMs`) and so differs from the original by one
  tick per Wait.
