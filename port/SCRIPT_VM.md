# Original mission Script VM (OG-114)

`retail_script_vm.h/.cpp` is a native port of the retail Script VM in
`libsanangeles.so`. The VM decodes and dispatches every opcode of
`Script::executeCommand` 0x00339cb9, but in production a subset of opcodes reaches host
methods with no backing (see "Production reach of executeCommand (OG-317)").
It ports `Script::execute` 0x0033cf55, `Script::nextCommand` 0x0033ce19,
`Script::rewind` 0x003399f1 and the Script methods those functions and
`executeCommand` reach:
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
`activateStartupScripts` and `resetScripts` (OG-171: the whole of `resetGame` and `loadGame`
0x0033ef25 is ported, see "resetGame and loadGame"). Every function listed is
`matched` in `games/gangstar-wch/config/functions.tsv`, so the decompiled
`src/game/scripting/Script.cpp` and `ScriptManager.cpp` compile to the retail
bytes. The port follows those sources statement by statement.

Since OG-115, production playback runs on this VM: `RetailScriptExecution` in
`retail_mission.cpp` delegates every command to `RetailScriptVm` through the
`RetailMissionScriptHost` adapter (see "Production binding"). There is one
interpreter.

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
  `PlayerTest::switchContext` does the same for the context it leaves and the
  one it enters (section "The owner of the scripts (OG-702)").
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

## Script 31 van (OG-174)

The Continue path from a script 31 checkpoint stopped at the first van entry.
Three causes, each fixed where it lives:

1. **goBehind.** The enter press runs `PlayerTest::initDriving` 0x301911. With
   +368 null it copies +312 (the car in proximity) into +368 and calls
   `CameraManager::goBehind(+368)` 0x332201 (call at 0x3019ac). The host threw
   "unbound host: CameraManager::goBehind (aVan_00, no camera object)".
   `CityPlayerCarHost::cameraGoBehind` now binds the production player car to
   `CityCameraWorld::vehicle` through `cityCameraGoBehind` (city_view).
2. **StopObject is not an exit.** `Script::executeCommand`'s jump table
   (0x339cec) sends 99 to 0x33a280: findObject, then the LevelObject::Stop
   virtual (vtable +0x70), and nothing else. ActorGetOut is 39 (0x33af0c,
   `PlayerTest::stopDriving(6)`). The acquisition is WaitStolen(aVan_00) (89),
   Wait 7000 (57), StopObject(aVan_00) (99). The briefing that follows is
   cinematic start (15), Dialog (56), cinematic end (16), CamDefault (13) and
   MissionObjective (66): no exit and no placement. The player stays in the
   stopped van and drives on to WaitCheckpointCar (105). The site's `actorGetOut`
   hook (and the 99 fallback in retail_mission that called it) treated
   StopObject as an exit. Both are removed, together with three other
   `actorGetOut` bindings that `travel.stopObject` already made unreachable.
   The pending briefing starts with the player seated, as `vanClosing` does.
3. **Van drive site.** WaitCheckpointCar highlights the van while the player
   is not in it. It also shows messages 0x3021-0x3024 through Mission::message.
   The site now binds `trackVehicle` and the Mission lifecycle. While the player
   is out of the van, the command disables its checkpoint, then tests
   `isEnabled` (LevelObject flags & 1) before enabling it again.
   `travel.checkpointEnabled` answers it from the marker that `setActive`
   drives (`vanDriveMarker`). An object no query owns is still an explicit
   unbound error.

Character::getVehicle (+0xbc) and flag 0x400 belong to the native PlayerTest
(`city.scriptPlayerCar`, fed each frame by `feedCityPlayerDoorAnimation`).
`PlayerTest::startDriving` 0x303ab9 sets them when the entry animation seats
the player, not at the enter press. The shared `bindRetailScriptWorld`
`occupiedVehicle` now answers from `scriptPlayerCar.vehicle` and
`flags240 & inVehicleFlag` whenever the player car clips bind the native
PlayerTest. Without the clips there is no native PlayerTest, and the car's
occupancy stays the answer. The per-site `occupiedVehicle` overrides that
answered at the enter press are removed, and `objectPosition("Player")` uses
the same state.

The Continue self-test follows the faithful order:

- It waits for the entry animation before the WaitStolen timings.
- It keeps the player seated from the briefing to the first drive checkpoint.
- On foot, it expects the fourth checkpoint hidden and the van highlighted.
- After the protection kills, it gives Wait(1000) one more tick.

That extra tick follows from Wait (57). Its first call only loads the counter,
and it ends once the counter drops below zero. The kills release
wait-for-tagged-kills (91) in the 16 ms frame after the second kill, which
loads Wait(1000). The following update(1000) brings the counter to 0, not
below it, so the script ends one tick later. The fixture's update(1000) was written for
the retired interpreter and never ran under the VM, because the Continue path
stopped at the first van entry before OG-174.
## Vehicle exits in cinematics (OG-176)

No script that the production opening reaches leaves a car through ActorGetOut.
Opcode 39 occurs 13 times in allscripts.gmap: for the Player only in scripts 5,
53, 59, 62 and 64, none of them on the opening route. Between missions, the car
is left in one of two ways:

- **StopObject (99).** PlayerTest::Stop 0x301a3c stops the player and the car and
  zeroes their velocity, with no exit. The player stays seated.
- **MoveTo (24) of the Player to a marker.** Script.cpp case 24 calls
  `ScriptManager::moveObject(Player, marker)` 0x33f0f9 (the player is in a car, so
  the turn-in-place branch is skipped). A target whose s_type is not 3 (not a
  vehicle) reaches `PlayerTest::teleportTo` 0x304895. With flag 0x400 and a
  vehicle, teleportTo calls `stopDriving(MovingOut, true)`, then Vehicle::Stop,
  `exitCar`, `getWeapon()->show()` and `setVehicle(0)`. It then stores +372 = 0
  and places the player on the marker. The exit is immediate, with no door or
  exit animation, and the scripts issue it behind their fade-outs.

The cinematic start (15) and end (16) do not exit. Cinematic end restarts the
car with `startDriving` when the player still has one.

The port follows this:

- `CityCinematicPlacement::playerTeleport` marks a Player MoveTo whose target is
  not a vehicle (`resolvePlacements`, city_assets).
- OG-179: `teleportCityPlayer` (vulkan) applies it at the placement's time, in the
  payphone cinematic and the mission cinematics, through the native
  `RetailPlayer::teleportTo` 0x304895 (PLAYER.md, original cases in
  tests/retail_player.cpp), seated or on foot. It replaced OG-176's seated-only
  `CityPlayback::teleportSeatedPlayer`. The door feed's `teleport` transition sets
  the fed phase to on foot, so the next frame no longer runs the exit-press
  transitions (stopDriving(6), switchAnim). The playback pose follows from the
  production host's callees, the one native player state:
  `Vehicle::stopDriving` (setDriver(0)) leaves the seat, `Vehicle::Stop` stops the car,
  `setCameraOffset` writes `playerCameraOffset`, facing = GetFront writes
  `playerFacing` (from the pose yaw), the scene rotation sets the pose yaw
  (toEulerDegree Z), `SetPosition` places the pose, and `PhysicAttributes::Init`
  takes the triangle and its height (`CityPlayback::setTeleportedPlayer*`,
  `storeTeleportedPlayerFacing`, `initTeleportedPlayerPhysics`; a triangle the
  production heightmap does not have throws). `GS3DStuff::s_vehicle` is the host's
  `doorVehicle` (the session's reader is `RetailWorldGs3d::initializeDriver`, OG-649). `CHudManager::walking`
  checks the production walking layout, which is the car not being occupied, and
  throws if the car is still occupied.
- The target is a Transformation (marker type 10, or a checkpoint 6 / 13). The
  target reads are `cityTeleportTarget`: its rotation field (the authored degrees
  through `Transformation::setRotationEuler`, `quaternion::set`), its position,
  and GetMatID / GetTriID (Transformation.cpp:74/79). Those return the authored
  `Structs::Marker` +72 / +76 that `Transformation::Load` stores (both 0 when the
  material is above 59999). `findObject` (city_assets) reads them into
  `CityCinematicPlacement::targetMaterial` / `targetTriangle` through
  `cityTransformationTriangle`, which `RetailTransformation::load` also uses.
- `ScriptManager::moveObject` (ScriptManager.cpp:1881-1903) follows teleportTo
  with `getPhysicAttributes()->Init(GetMatID, GetTriID, GetPosition())`.
  `teleportCityPlayer` makes that second Init through the same host callee. Its
  `isEnabled` early return has no production Player state. No resolved scene
  enables or disables the Player: every Player cue is a MoveTo. `resolvePlacements`
  throws for a scene that does, so the test is never needed.
- Each MoveTo(Player) placement runs once per cinematic run (`CityCinematicRun`),
  also while a dialogue hold keeps the clock on its time. Script 33's MoveTo,
  applied after the title before the scene starts, is not repeated by the scene.
- MissionOver (67) in a cinematic track runs once per run as well (OG-232).
  Script::executeCommand case 67 (0x33a872) calls ScriptManager::missionOver
  (bl 0x33a876), whose only Mission::end call is bl 0x33e894, once, then
  unlockFrozenScripts (bl 0x33a87e), sets r5 = 1 and returns 1, so the script
  moves on. Mission::end keeps currentMissionId, and keeps returning true, until
  Mission::update state 5 clears it. A per-frame call would repeat
  recordMissionEnded (0x3459dd, called only at bl 0x336a38 in Mission::end,
  stat 49), recordMissionCash (stats 8/9),
  PlayerTest::addCash (cash and the HUD reward) and the slot-9 completion
  message. The cinematic MissionOver sites (titles 0, 5, 9, 10, 11 and 12) take
  `CityCinematicRun::firstCommand`, keyed on the field that holds the command's
  time. The sites at a scene's end (titles 1, 4, 6, 7 and 8) run once already.
  The cinematic tracks are not VM threads, so they have no frozen scripts to
  unlock.
- `isInCinematic` at the command is true in the payphone cinematic and in the
  mission cinematics. A cinematic start (15) precedes every such MoveTo:
  - script 17: 57 -> 63;
  - El Toro, script 30: 87 -> 89 and 122 -> 130;
  - script 36: 6 -> 11; the arrival MoveTo 69 has no cinematic end (16) after
    the start at 6; the closing goes 185 -> 223.

  It is false for script 33, whose MoveTo 5 comes before its cinematic start 9.
- The follow-camera commit and the payphone cinematic's end no longer place the
  player when the scene's last Player placement is a teleport with no later
  motion. teleportTo has already placed the player.
- OG-178: every pending mission scene starts with the player where they are,
  seated or on foot. It waits only for an entry or exit animation the player
  started. OG-176's per-scene list (`cinematicStartsSeated`) is gone: after
  OG-178 no forced exit precedes any scene, and ActorGetOut(Player) occurs in
  none of the scripts the route runs (see the table below).
- OG-178: every StopObject a site issues for its scene goes through
  `stopCityObject` (vulkan), which calls the VM's own binding
  (`bindRetailScriptWorld`'s `travel.stopObject`: PlayerTest::Stop for the
  Player, Vehicle::Stop for the production car). The names at the sites are the
  objects city_assets reads and checks there (it throws when the script names
  another object).
- OG-180: no per-scene table says which scenes stop the Player. city_assets
  derives each mission cinematic's entrance at load
  (`CityMissionCinematic::entrance`, `CityScriptMap::sceneEntrance`): the
  commands from the world wait (or cinematic end, 16) that triggers the scene to
  the scene's first Dialog (56), MoveTo(Player) (24) or world wait. Script::
  executeCommand runs these without yielding to the world. `playerStopped` is a
  StopObject(Player) (99, 0x33a280) in that window; `playerGetsOut` an
  ActorGetOut(Player) (39, 0x33af0c, PlayerTest::stopDriving 0x304700), which no
  route scene has. vulkan's `stopSeatedPlayerBefore` and the fade-before-scene
  stop read `playerStopped` (an ActorGetOut there: see OG-291 below). The payphone StopObject (script 17 54) is
  issued by advancePayphone's caller through `stopCityObject` when the checkpoint
  is reached. Test: `city_cinematic_entrance_assets`.
- OG-291: the per-site Player stops (script 28 22, 29 105, 30 22 / 158, 31 192,
  33 102) also go through `stopSeatedPlayerBefore`, reading the derived flag
  (the hand-read van escape debrief now has its entrance, script 31 189-193). An
  ActorGetOut(Player) in an entrance calls the native PlayerTest::stopDriving(6,
  true) (case 39's unskipped branch 0x33c782) through `travel.playerCar`, or
  throws `unbound host` without the native PlayerTest. locoCooperIntro (script 26
  32-35): the StopObject(Player) is the guard script's own 99, run by the VM; the
  scene starts with no occupancy gate. script19Closing (script 19 105-110) has no
  StopObject: the stop is the WaitCheckpoint's (Checkpoint_C2M101 +96 is set, so
  case 64 calls PlayerTest::Stop); vulkan's own `speed = 0` there is removed.
  OG-671: 109 Release(aPimpCarF_00) only sets the car's +4 bit 0x400: a player
  who finished seated is taken out by 112 MoveTo(Player), and the car stays.
  deliveryClosing (script 29 125-127) is the same: WaitCheckpointCar
  (CheckpointDrive_C2M701, +96 set; case 105 shares case 64's code) and no
  StopObject, so vulkan's `speed = 0` there is removed too.

Every site that forced the animated exit (`scriptedVehicleExit`), with its
evidence:

| Site (vulkan / city_view) | Retail commands | Faithful exit | Change |
|---|---|---|---|
| payphone (`advancePayphone`, payphone cinematic start) | script 17: 53 WaitCheckpoint, 54 StopObject(Player), 55 HideTutorial, 56 FadeOut 500, 57 cinematic start, 63 MoveTo(Marker_C2M0_CAR_P, Player) | teleport at 500 ms in the payphone cinematic | Stop bound; cinematic starts seated |
| van protection locked -> `vanHandshake` | script 31: 104-114 protection, 115 FadeOut 500, 116 cinematic start, 121 MoveTo(van), 125 MoveTo(Marker_C2M9P02, Player), 142 ActorGetIn(Player, aVan_00) | teleport at the scene's MoveTo, re-seated at the ActorGetIn | forced exit removed |
| Script 20 retreat locked -> `script20Closing` | script 20: 226 cinematic start, 227 StopObject(Player), 228 Dialog, 229 cinematic end | none | forced exit removed; Stop bound |
| tagged fight locked -> `script20Interlude` | script 20: 96 cinematic start, 97 StopObject(Player), no Player MoveTo until 136 | none | forced exit removed; Stop bound |
| tagged fight -> `script20Retreat` | script 20: 147 cinematic start, 156 MoveTo(Marker_C2M11P03A, Player) | teleport | forced exit removed |
| tagged fight -> `script19SecondDebrief` | script 19: 85 StopObject(Player), 86 cinematic start, 87 Dialog, 88 cinematic end | none | forced exit removed; Stop bound |
| tagged fight -> `script36Debrief` | script 36: 147 StopObject(Player), 150 cinematic start, 152 ActorWalkTo(Player, Juan_00), 156 StopObject(Player), 177 cinematic end | none | forced exit removed; Stop bound |
| tagged fight -> `script36Closing` | script 36: 221 FadeOut 500, 222 Wait 400, 223 MoveTo(Marker_Pedro_C3M2_03, Player) | teleport | forced exit removed |
| tagged fight -> `elToroInterlude` / `elToroDeparture` | script 30: 86 FadeOut 800, 89 MoveTo(Marker_C2M8P02, Player); 121 FadeOut 500, 130 MoveTo(Marker_C2M8P03, Player) | teleport | forced exit removed |
| tagged fight -> `basketballClosing` | script 28: 52-75, no StopObject(Player) and no Player MoveTo | none | forced exit removed |
| tagged fight -> `cooperNextClosing` | script 27: 84 FadeOut 500, 85 cinematic start, 89 StopObject(Player), 90 MoveTo(Marker_C2M5P02, Player) | teleport | forced exit removed; Stop bound |
| next mission locked, mission 11 paid -> `script36Intro` / `script36Arrival` | script 36: 0 WaitCheckpoint, 1 StopObject(Player), 2 FadeOut, 3 MissionStart, 10 FadeIn 500, 11 MoveTo(Marker_Pedro_C3M2_01A, Player); 65 WaitCheckpoint, 66 StopObject(Player), 68 FadeOut 500, 69 MoveTo(Marker_Pedro_C3M2_02, Player) | teleport | forced exit removed; Stop bound |
| next mission locked, mission 10 paid -> `script33Intro` | script 33: 0 WaitCheckpoint, 1 StopObject(Player), 2 FadeOut 500, 3 MissionStart, 5 MoveTo(Marker_Pedro_C3M1_01A, Player), 8 Enable(aLincoln_00) | teleport after the title, before the Lincoln replaces the production car | forced exit removed; Stop bound |

OG-178 audited the remaining forced sites. Each row gives the retail commands
(allscripts.gmap, `script:command`), what leaves the car in the original, and
the change. "Stop" means the site now runs the script's StopObject through
`stopCityObject` at the command's time; "teleport" means the scene's
MoveTo(Player) to a marker (`CityCinematicPlacement::playerTeleport`,
`teleportCityPlayer` -> `RetailPlayer::teleportTo`).

| Site (vulkan) | Retail commands | Original exit | Change |
|---|---|---|---|
| pending block, `fadeBeforeExit` -> `postBasketballBriefing` | 29:92 WaitEscape, 93 cinematic start, 94 FadeOut 200, 95 StopObject(Player), 96 FadeIn, 101 cinematic end; no Player MoveTo | none | forced exit removed; Stop at the fade end |
| pending block -> `script19Arrival` | 19:29 WaitCheckpointCar, 30 FadeOut 300, 31 Wait 200, 32 StopObject(Player), 33 cinematic start, 53 cinematic end; no Player MoveTo | none | forced exit removed; Stop at fade + wait |
| pending block -> `script19Interlude` | 19:60 Wait 800, 61 FadeOut 250, 62 StopObject(Player), 63 cinematic start, 70 cinematic end; no Player MoveTo | none | forced exit removed; Stop at the fade end |
| pending block -> `script20Arrival` | 20:30 WaitCheckpointCar, 31 FadeOut 500, 32 cinematic start, 33 MoveTo(Marker_C2M11P01, Player) | teleport | `occupied = false` removed; the scene's teleport |
| pending block -> `script32Intro` | 32:1 WaitCheckpoint, 2 FadeOut 500, 3 MoveTo(Marker_Pedro_C3M0_01A, Player), 8 cinematic start | teleport | `occupied = false` removed; the scene's teleport (time 0) |
| return to LC fade (`returnToLcFadeMs`) -> `lcClosingCinematic` | 18:151 WaitCheckpointCar, 152 FadeOut 200, 153 Wait, 154 StopObject(aHummer_00), 155 MissionClearConditions, 156 cinematic start, 159 MoveTo(Marker_Hummer_LC, aHummer_00), 161 MoveTo(Marker_c2m1LC, Player) | teleport | forced exit removed; Stop at fade + wait; the scene starts then (it waited for the exit before) |
| Hummer route -> `pierCinematic` | 18:81 WaitCheckpointCar, 82 HideTutorial, 83 StopObject(aHummer_00), 84 FadeOut 400, 85 cinematic start, 103 CamDefault, 112 the next WaitCheckpointCar; no Player MoveTo and no cinematic end before 133 | none: the player drives on to the weapon shop seated | forced exit removed; Stop |
| Hummer route -> `weaponShopCinematic` | 18:112 WaitCheckpointCar, 113 StopObject(aHummer_00), 114 FadeOut 500, 116 MoveTo(Marker_Hummer_gunshop, aHummer_00), 117 cinematic start, 124 MoveTo(Marker_C2M1p0, Player) | teleport | forced exit removed; Stop |
| Hummer route -> `postLcAmbush` | 25:46 WaitCheckpointCar, 47 StopObject(aHummer_00), 48 FadeOut 300, 54 cinematic start, 71 CarDriveTo(aHummer_00), 75 Disable(aHummer_00), 77 MoveTo(Marker_C2M2p, Player) | teleport (after the Hummer drove off with the player in it) | forced exit removed; Stop |
| Hummer route -> `cooperNextArrival` | 27:21 WaitCheckpointCar, 22 StopObject(aHummer_00), 23 FadeOut 300, 24 cinematic start, 27 MoveTo(CheckpointDrive_C2M501, aHummer_00), 43 MoveTo(Marker_C2M5P00, Player) | teleport | forced exit removed; Stop |
| basketball route -> `basketballArrival` | 28:21 WaitCheckpoint, 22 StopObject(Player), 23 FadeOut 300, 24 Wait 300, 25 cinematic start, 41 cinematic end; no Player MoveTo | none | forced exit removed; Stop |
| repair drive -> `repairArrival` | 29:103 WaitCheckpointCar, 104 cinematic start, 105 StopObject(Player), 106 FadeOut 250, 114 cinematic end; no Player MoveTo | none | forced exit removed; Stop |
| El Toro destination -> `elToroArrival` | 30:21 WaitCheckpoint, 22 StopObject(Player), 23 cinematic start, 26 MoveTo(Marker_C2M8P01, Player) | teleport | forced exit removed; Stop |
| El Toro drive -> `elToroClosing` | 30:157 WaitCheckpointCar, 158 StopObject(Player), 159 FadeOut 500, 160 MissionClearConditions, 161 cinematic start, 164 MoveTo(Marker_c2m8_CarStopped, aCooper_00), 188 Release(aCooper_00); no Player MoveTo | none: the player stays in the released Cooper | forced exit removed; Stop; a seated player keeps the Cooper at the scene end |
| van drive (4 legs) -> `vanArrival` .. `vanFourthArrival` | 31:27/75/158/196 WaitCheckpointCar, 28/76/159/197 StopObject(aVan_00), 29/77/160/198 FadeOut, 31/78/161/199 cinematic start, 35/82/164/205 MoveTo(Marker_C2M9P01/P02/P03/P04, Player) | teleport | forced exit removed; Stop |
| van police wait -> `vanPoliceReveal` | 31:170 MissionObjective, 171 Wait 6000, 172 cinematic start, 173-182 the police; no Player command | none | forced exit removed |
| van police escape -> `vanEscapeDebrief` | 31:186 WaitStolen(aVan_00), 188 WaitWantedLevel 0, 190 Wait 2000, 191 cinematic start, 192 StopObject(Player), 193 Dialog, 194 cinematic end | none | forced exit removed; Stop |
| Script 33 race won -> `script33Closing` | 33:100 wait race end, 102 StopObject(Player), 103 MissionClearConditions, 104 StopObject(aPimpCar_00), 106 FadeOut 500, 107 Disable(aPimpCar_00), 108 MoveTo(Marker_Pedro_C3M1_03, Player), 112 cinematic start | teleport | forced exit and the bare `speed = 0` replaced by Stop(Player); the scene's teleport |

The remaining `scriptedVehicleExit` writer is `CityPlayerCarHost::openDoorFromInside`,
the exit PlayerTest starts itself (an ActorGetOut, or a jump-out at speed); no
script site sets it.

The Continue self-tests follow the original: the van arrivals, Script 25's
ambush and Script 33's closing check the player seated until the teleport, the
debrief and Script 19's fights keep the player in the car, and the player
leaves by the exit press where the test then walks (Script 31 after the
debrief, Script 19 before its return checkpoint). Those runs reach the seated
`teleportTo` path in production.

Limitations:
- OG-179: the production frame loop feeds PlayerTest only on gameplay frames. The
  `finishedStopDriving` that the original runs on the frame after a seated teleport
  (+376 was cleared) runs on the first gameplay frame after the scene, with
  `isInCinematic` false: `exitCar(true)` restores the follow camera and the
  controls unlock then.
- OG-178: `Vehicle::GetSpeed` 0x307ba5 (vt+0x58: +976 / 1000.0f * 3600.0f, km/h) is
  bound for the production car (`cityVehicleGetSpeed`, city_view, shared by the
  city host's `vehicleSpeed` and the camera host's `speed`). PlayerTest::stopDriving
  reads it at 0x3047f6 and compares it with 18.0f (`__aeabi_fcmpgt` at 0x3047fa)
  before it tests the state, so every exit and teleport reads it; only state 6
  (the exit door) jumps out above 18 km/h (`testProductionGetSpeed`,
  tests/retail_player.cpp). Another vehicle name throws "unbound host". A seated
  player whose car is still moving at a MoveTo(Player) (El Toro 30:86-89, the
  Script 19 closing 19:105-112, script 20 20:30-33, script 32 32:1-3) is
  teleported out; teleportTo's own Vehicle::Stop stops the car.
- OG-178: the Script 19 / 20 / 33 drive site (`missionCarDriveScript`) no longer
  zeroes the speed at the WaitCheckpointCar. Only script 33 stops there
  (33:82 StopObject(aLincoln_00), through `stopCityObject`); script 19 stops at
  19:32 after the fade and wait (the pending block); script 20 issues no
  StopObject before its teleport. The script 32 walk checkpoint site dropped its
  `speed = 0` the same way (32:1-3 has no StopObject).
- Queued (pre-existing, not changed): `travel.stopObject("Player")` zeroes the
  production car's speed and the walk. It omits PlayerTest::Stop's
  `_SetTarget(0, false)` and its +0xb8 velocity zeroing, which have no production
  state here.
- OG-178: the script 18 (pier, weapon shop, LC), 28, 29 and 30 sites have no
  production self-test run (the Script 30 fixture now expects the player seated in
  the stopped Cooper through the finale and the kept Cooper after it): the Continue checkpoints 28-30 stop earlier (28: the
  basketball marker; 29, 30: `WantedLevelManager +8` unbound), both before and
  after OG-178, and the smoke test presents the script 18 scenes without the drive.
- OG-179: the production player animation (`CityPlayerCarHost::characterSetAnimation`)
  follows Character::setAnimation's lock (flags 0x800), the -1 clear and the
  same-animation return. It does not model the deferral of a non-interruptible
  running clip outside a cinematic (Character.cpp:560-566). The native door
  animation keeps no clip frame or loop state for it.
- OG-179: the self-test routes reached teleportTo only on foot. OG-178: the
  Script 31, 25 and 33 Continue runs now reach the seated path (see above).
- The payphone cinematic waits for a door animation that is still running when
  the checkpoint is reached. The original continues the entry during the scene.
- ~~The single production vehicle: a car the player leaves goes when another one
  is enabled or entered.~~ Done in OG-579 (MISSIONS.md): the car stays the
  Vehicle it is, and an Enable leaves the player seated in his own car until the
  script's MoveTo(Player).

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
This is VM coverage against recording hosts. Which opcodes do their world work in the game
depends on the bound host (section "Production reach of executeCommand (OG-317)").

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
| race, shops, items, Lock | not ported |
| factions | `RetailFactions` (retail_factions, OG-170) through `RetailTravelHooks::factions` / `npcFaction` (OG-181, "Factions (OG-181)") |
| achievements | retail_achievements (`RetailAchievementState`) |
| save | retail_save (`SaveBlock`, `RetailSavedState`) |
| `lrand48` | retail_random48 (`RetailRandom48`) |
| events refresh / NPC despawn | `RetailEventManager` (retail_events, OG-115); production passes its own refresh callback |
| ScriptManager state / setState / moveObject / displayOnMinimap | `RetailMissionHooks` phase/placement hooks (OG-115); minimap markers are only bound where a hook owns them |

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
  implementations. The production binding is `RetailMissionScriptHost`
  (OG-115), described below.

## Changes needed in files owned by others (not made)

- Done in OG-115: `readActorMovement` now maps 34 to `walkPath` and 35 to
  `runPath` (CINEMATIC_SCHEDULER.md updated), and `RetailScriptExecution`
  delegates to `RetailScriptVm`.
- Done in OG-176: the opcode 5 decoder is `decodeCityWaitForStop` (retail struct
  `WaitForStop`), and the opcode 99 decoder, formerly `decodeCityActorGetOut`, is
  `decodeCityStopObject` (`StopObject`, `LevelObject::Stop`). The payphone route no
  longer treats 99 as an exit (section "Vehicle exits in cinematics (OG-176)").
- `CityScriptTutorial` stores `text = argument1` and `title = argument2`. The
  original passes `setTutorialIds(argument2, argument1)`. Only the field names
  are a guess.

## Production binding (OG-115)

Base: main `6824c46` (OG-118). `RetailScriptExecution` keeps its public API
(city_view, vulkan and the tests use it). It holds a `RetailScriptVm` built
from the same `CityScriptProgram` with `decodeRetailScriptProgram`, and its
own command switch is gone. There is one interpreter.

- `execute(id, ...)` and `tick(...)` bind a `RetailMissionScriptHost` built
  from that call's `RetailMissionHooks`, `RetailTravelHooks`, audio, refresh
  and save callbacks. They then run `Script::execute` (tick runs the
  `ScriptManager::update` script loop in index order), unbind, and report
  `s_fadeIntensity` changes to `setFadeOpacity`. `-999` draws nothing, so it
  is reported as 0.
- `reset` is the script loop of `ScriptManager::resetGame` (`resetScripts`).
  `unlock` is `Script::setState(State2, context)`. `unlockFrozenScripts` is the
  VM's.
- The `dispatch` parameter is kept for source compatibility and is never
  called. A command that reaches a world call with no backend throws
  `RetailScriptError("unbound host: <callee> [script S opcode O record R]")` to
  the caller. There is no fallback and no silent success.
- `skipBlockingCommands = true` is `ScriptManager::skipCutscene` 0x0033d3f1. It
  acts only in a cinematic: it increments the command cursor once, sets
  `cutsceneSkipped`, and calls `Mission::update(0)`. Then
  `setManagerState(3 or 6)` resumes blocking commands, which is the
  State3/State6 case of `ScriptManager::setState`.
- `pushBlockingTutorial` (112) shows the tutorial through `blockingTutorial`.
  It pauses the scripts from the next call until the hook reports the
  dismissal. This is `GSBlockingTutorial::ctor` calling
  `ScriptManager::pause` and its dtor calling `resume`. The tick that pushed
  the tutorial finishes, because `StateMachine::_pushState` runs the ctor
  immediately and `ScriptManager::update` tests `paused` only on entry.
- Tagged kills: `NPC/Vehicle::tagForKill` set one flag bit while TagForKill
  counts every command. A death with the bit set runs `tagForKill(false)` and
  `taggedKilled` once (NPC.cpp:676, Vehicle.cpp:4132). The native death state
  is `actorKilled`, polled before each call. Retail behavior is kept: a target
  tagged twice leaves one count behind.
- The first-call Wait off-by-one is gone. `Wait(400)` at 100 ms ticks
  finishes on the 6th call and `Wait(0)` on the 2nd. At 16 ms ticks, startup
  script 94 hands off after 1132 ticks, one tick later per Wait than before.

### Retail level data (`RetailScriptObjectIndex`)

`buildRetailScriptObjectIndex(city, metatypes)` (retail_events.cpp, in
`opengangstar_physics`) walks every district object file with the
`GameObjectManager::Load` 0x315d41 framing. For each named record it stores:

- the record type and position from `GameObjectBasic` (the shared
  `readGameObjectBasic`);
- the metatype, from `CityMetatypeCatalog::find` (`GetMetatypeFromName`
  0x315a41);
- `s_type[metatype]`, set from the first record type. This follows
  `LevelObject::Load` (LevelObject.cpp:339). The retail data never mixes
  record types within one metatype, so the result does not depend on load
  order. Retail data: 3159 named objects, 370 checkpoints;
- for tags 6 and 13, the record from the original `Structs::Checkpoint::Read`.
  The builder obtains it by running the OG-116
  `RetailGameObjectManager::loadGameObject`. The checkpoint creator captures
  the record and stops the creation before any object is constructed.
  `Checkpoint::Load` 0x2f7601 maps the record as follows: radius (+84) =
  `unknown88`, +88 = `unknown84`, +92 = `unknown80`, +96 = `unknown92`. The
  radius is the same field `CityCheckpoint::radius` holds;
  `city_collision --assets` checks this for the pier checkpoint.

The player is `objectType` 254 with `s_type[254] = 8`, set in the PlayerTest
ctor (PlayerTest.cpp:2199).

### Backed host methods

| Host method | Native backend |
|---|---|
| player, gameObjectByName, objectName | name handles ("Player" is the player) |
| objectCategory | the player gives 8; level objects give `RetailScriptObjectIndex::category[metatype]`; any other object uses `objectMotion` |
| metatype, checkpointRadius, checkpointMinimum/MaximumWanted, checkpointStopsPlayer | `RetailScriptObjectIndex` |
| position | `travel.objectPosition` for objects the playback moves, else the level position of static records (tags 6, 7, 10, 13, 14) |
| playerFlags | `objectMotion` (WaitForStop and other full reads). In 16/18 only bit 0x8000 matters (`playerScriptedMovement`). Elsewhere the VM tests only 0x400 (in a vehicle, `occupiedVehicle`) and clears 0x1000 (move-to-target, set only by PlayerTest's scripted moveTo, which no native path issues) |
| setPlayerFlags, setPlayerCarState, controlLock/Unlock | accepted only when the native state already has the stored value |
| playerCarState | `travel.playerCarState` |
| speed, movementFlags, npcFlags | `objectMotion`; OG-175 review: `speed` of a name with a genuine Vehicle (`RetailTravelHooks::driveWellVehicle`) is `Vehicle::GetSpeed` 0x307ba5 (`RetailVehicle::getSpeedKmh`) |
| playerContext, refreshEvents, saveGame | the call's arguments |
| vehicle(player), isEnabled(occupied vehicle) | `travel.occupiedVehicle` |
| enable in 64/105, and disable/isEnabled of an enabled checkpoint | `travel.setActive` |
| disable (22 / other) | `placeActor` disable (22), else `disableActor(name, true)` |
| setObjectFlags(flags \| 0x400) in 23 | `disableActor(name, false)` |
| showHighlight/displayOnMinimap in 89 and 105 (vehicle "get in" highlight) | `travel.trackVehicle` |
| showHighlight/displayOnMinimap in 87 and 108, lockTarget in 108 | `markLockTarget`, `clearKilledTarget` (87 done), `actorLocked` |
| isDead | `actorKilled` |
| npcTagForKill/vehicleTagForKill | `tagKillTarget` / `clearKilledTarget` |
| vehicleExploding | `travel.vehicleExploding` |
| stop | `travel.stopObject` (99 StopObject and the WaitCheckpoint stop; never a vehicle exit, OG-174) |
| shopTriggered, shopLock/Unlock | `travel.shopTriggered`, `setShopUnlocked` |
| setNpcFaction in 44/45 | `setFightSide` |
| vehicleExplode | `explodeVehicle` |
| moveObject | `placeActor` moveTo |
| setSceneCamera + cameraEnterMode | `selectCamera` (the scene name and authored ms for CamSet, the follow camera otherwise) |
| soundPlayEx (with +140 set), soundStop, soundPlayPriority | the audio callback (playOnce, stop, playPriorityLoop). PlayMusic's stops of 25 and 14 are part of the priority cue |
| cinematicState, setManagerState | `cinematicPhase`, `setCinematicPhase` (State0..6 follow the phase order) |
| missionState, missionStart, missionOver | `missionState`, `startMission` (Mission::start's lastObjectiveText = -1 is stored), `finishMission`; with `RetailMissionHooks::mission`/`missionHost` bound (OG-119), the ported Mission (MISSIONS.md) instead |
| missionUpdate, missionFail, missionIdle (OG-119) | the ported `RetailMission::update/fail/idle` when `mission`/`missionHost` are bound; otherwise as listed under "Unbound host methods" |
| missionObjective, missionMessage, missionLastObjectiveText | the Mission message/objective port (`RetailMissionTextState`, below), plus the native `showObjective` presentation |
| setPlayerPendingVehicle (+312), setPlayerCheckpointObject (+368) | `RetailPlayerScriptState` stores (below); ScriptManager::moveObject's own +312 store too |
| missionClearConditions, missionRegisterCondition | `conditions` (`RetailMissionConditions::clear/apply`); opcode 72 DriveWell (OG-166) builds a `RetailDriveWellSlot` over `RetailTravelHooks::driveWellVehicle` (the player's RetailVehicle) and `RetailMissionHooks::wanted`, and is unbound without either |
| missionUpdate | no effect while `missionState()` is 0 (Mission::update has no state-0 transition) |
| menuDepth, menuStateDepth, menuPopTo, menuPopAll, menuPush (47) | `menuDepth`, `hideTutorial`, `showTutorial` |
| pushBlockingTutorial (112) | `blockingTutorial`, plus the ScriptManager pause above |
| setTextId(2, -1, null), hideDialogArrow and SetAnim(-1) in 56 | `clearDialogue` |
| hudLimitToWeapon, weaponLimitedTo, hudBlink, recordEndChapter, setIntroAnimation, tutorialsEnabled, wantedLevel | the hook of the same name |
| setTouchScreenInputs, setSoundUnknown140, missionSkip/ResumeFadeOut | `RetailScriptWorldFields`, pure stores that the frame loop can read |

Fused commands: 6, 7, 21, 25, 26, 29, 34, 35 and 46 each map one hook
(`animateActor`, `placeActor`, `actorMove`, `actorAttack`,
`factionsAttack`; OG-423 renamed `clearActorAttacks`: opcode 46 issues NPC::attackTarget(NULL) on every
faction 1 / 2 NPC, it does not clear attacks) onto the whole command. The command's other world reads
(position, front, rotation, flags, faction, NPC category) feed only that
command's own writes, which the hook replaces. The adapter therefore answers
them with neutral values (NaN vectors, 0) and runs the hook once per command.
No VM state depends on those values.

### Production state bound by vulkan.cpp

`bindRetailScriptWorld(CityRender&, RetailTravelHooks&)` fills the world
queries at all 22 script call sites. Each one reads the same
`CityPlayback`/`CityRender` field that the retired interpreter's predicates
read:

| Hook | Production field |
|---|---|
| `objects` | `CityRender::scriptObjects`, built once from `loadCityAssets` and `loadCityMetatypeCatalog` where the render is created |
| `occupiedVehicle` (unless a site binds its own) | `playback.vehicle->occupied`, with `opening.actors[*opening.vehicleActor].name` |
| `objectPosition` | "Player": `playback.player->position` on foot. The current vehicle: `playback.vehicle->position`. Fight actors: `playback.locoOpponents[name].pose.position`. Cooper: `CityRender::locoCooper->position`. Anything else: nullopt |
| `playerCar` / `playerCarHost` (OG-140) | `CityRender::scriptPlayerCar`, the one PlayerTest's +372 state machine (`retail_player.h`), fed each frame by `feedCityPlayerDoorAnimation` from `CityVehiclePose::doorAction`; `CityPlayerCarHost` answers its callees (below). Bound when the native player car clips exist (`opening.vehicleCharacterClips`) |
| `playerCarState` (only without those clips) | 0 with no door animation (on foot, or seated: the entry's case 5 stores 0); nullopt during `doorAction` |
| `vehicleExploding` | `CityVehiclePose::exploded` (set where `Vehicle::explode` runs) for the current vehicle |
| `stopObject` | Player: `vehicle->speed = 0` when seated and `player->walking = false`. Current vehicle: `speed = 0`. Fight actors: `pose.walking = false` |
| `missionText` | `CityRender::scriptMissionText`, the one Mission's message/objective state shared by every script execution |
| `player` | `CityRender::scriptPlayer`, the one PlayerTest's +312/+368 |
| audio (every call site) | `playCue` -> `RetailAudio::playScriptCue` -> `RetailAudio::play` (SoundManager::playEx 0x352b69, AUDIO.md): script sound opcodes and Mission::message's sound 224 |

Site hooks added:

- `shopTriggered`: the nextMission site's `enterShop` press at
  `next.weaponShopEntrance`.
- `actorAttack`: the post-basketball escape's opponent `rangedTarget`, as at
  the other fight sites. Its dispatcher used to skip opcode 29.
- `placeActor` disable: the van-handshake `locoOpponents[actor].disabled`. Its
  dispatcher used to handle opcode 22.

The fused `travel.reached` and `travel.escapePositions` predicates are removed,
because the VM computes those tests itself.

`city_view.cpp` (`CityStartupPlayback`) binds constants. Its scope has no live
variable for any of these, because the playback state lives in vulkan.cpp:

- `missionState` 0 for the startup and for `beginMission`. No mission has
  started before `beginMission`, which itself requests mission 0.
- `menuDepth` 0. No in-game menu exists during the startup.
- `controlsLocked`: true during the startup, which routes no player input.
  False for `beginMission`, after the handoff.
- `playerScriptedMovement` false. The startup issues no ActorWalkTo/RunTo.
- An empty `occupiedVehicle` for the startup. The player starts on foot and
  enters the Lincoln only by interaction after the startup.
- `cinematicPhase` for `beginMission` is the member `phase`, a live variable.

### Mission message and objective text (Mission.cpp, all `matched`)

`RetailMissionTextState` ports the state that these functions set.

`Mission::message` 0x336345:
- If `currentMessage != id`, set `currentMessage = id`. For an id other than
  -1, also play sound 224 through `playEx` with SoundManager +140 set.
- Set the timers `unknown8 = unknown12 = id != -1 ? 3000 : 0`.
- Request `message172->setMessage(currentMessage, unknown12, eText 9)`, kept
  as `hud` = {textId, durationMs, slot 9}. A -1 id clears the box (textId -1,
  duration 0).

`Mission::objective` 0x3363bd sets `lastObjectiveText`. When it is not silent,
it presents the objective through the native `showObjective` and then calls
`message(id)`. `getLastObjectiveText` 0x335c35 reads the field back, and
`Mission::start` resets it to -1.

Since OG-119, `retailMissionMessage` (retail_mission_lifecycle.h) is the one
implementation of `Mission::message`; the adapter and `RetailMission::message`
both call it. When `RetailMissionHooks::mission` and `missionHost` are bound,
the mission wrappers run the ported Mission lifecycle (MISSIONS.md):
`getLastObjectiveText` then returns -1 outside state 4, as the original does,
and `Message::clearMessage` calls are recorded in `hudClears`/`hudClearAnimation`.

The state lives in `CityRender::scriptMissionText`, like the original's single
Mission. WaitCheckpoint completion's `message(-1)` therefore clears it and no
longer throws.

Presentation is missing. vulkan.cpp has no runtime string-id text path. Its
objective texts are fixed captions, rasterized at load
(`rasterCaption(...route objective...)` into `returnToLcObjectives`,
`missionCompleteObjectives` and similar) and drawn by per-route conditions.
These parts of the HUD box are not drawn yet:
- `Message` (message172) itself: `setMessage(int, int, eText)` 0x329189,
  `update` 0x328f15 with its messageAnimation/defaultAnimation AnimObject
  sequence and timers, and `draw2d` 0x328ef9.
- The slot-9 `MenuManager::setText` text drawing.

These belong to the HUD manager, OG-123, recorded in WORK_QUEUE.json. That task
should draw `RetailMissionTextState::hud`, which is already live.

### PlayerTest +312 and +368

`RetailPlayerScriptState` (`CityRender::scriptPlayer`) holds both fields as
object names:
- **+312** is the vehicle the player is near or entering. `GS3DStuff::checkVehicleProximity`
  sets it each frame, and `initDriving`, `startDriving` and `switchAnim` use it
  to enter.
- **+368** is the move-to/steal target vehicle, set by `initMoveTo` and consumed
  by `onTargetReached` / `justStoleCar`.

The VM stores into them in two places:
- the WaitCheckpoint tail stores 0 into both, but keeps +312 while the player gets into a car (OG-708, below);
- ActorGetIn's player branch stores the car into +312. `ScriptManager::moveObject`
  stores its vehicle target into +312 (ScriptManager.cpp:1894).

Every original reader (from the matched sources and functions.tsv):

| Function | Address | Reads | Native port |
|---|---|---|---|
| PlayerTest::initDriving | 0x00301911 | +312, +368 | `RetailPlayer::initDriving` (OG-140) |
| PlayerTest::startDriving | 0x00303ab9 | +312 | `RetailPlayer::startDriving` (OG-140) |
| PlayerTest::switchAnim | 0x00303bb9 | +312 | `RetailPlayer::switchAnim`, car cases (OG-140) |
| PlayerTest::updateCarInteraction | 0x0030406d | +312 | `RetailPlayer::updateCarInteraction` (OG-140) |
| PlayerTest::Update | 0x00304ec9 | +312, +368 | the +372 dispatch only (`RetailPlayer::update`); the +368 moveTo block is not ported |
| PlayerTest::onTargetReached (justStoleCar) | 0x003017b1 | +368 | `RetailPlayer::onTargetReached` (OG-140) |
| CopVehicleController::onEvent | 0x00341a3d | +312, +368 | not ported |
| GS3DStuff::forceDespawn | 0x002db721 | +312, +368 | not ported (OG-118 ports visibility only) |
| GS3DStuff::checkForDespawn | 0x002dd0c1 | +312, +368 | not ported |
| GS3DStuff::checkVehicleProximity (inline refreshNearCar) | 0x002dc715 | +312, +368 | not ported |
| Vehicle::disable | 0x00310fa9 | +312, +368 | OG-308: RetailVehicle::disableVehicle over RetailVehicleDisableHost (cleanTargets 0x30a491 native); OG-336: the vt+0x78 override over the host bound at creation (every vt+0x78 caller, K33 included) |
| Vehicle::OnDespawn | 0x00310e75 | +312, +368 | not ported |
| Vehicle::~Vehicle | 0x00311251 / 0x00311499 | +368 | `~RetailVehicle` (`RetailVehicleHost::playerMoveTarget`; updated in OG-317) |
| Vehicle::_processAIFlags (inline isDrivenByPlayer) | see Vehicle.cpp:4725 | +312, +368 | not ported |

The other writers are the PlayerTest ctor 0x00303701, initMoveTo 0x00300dc1,
onTargetCancelled 0x00301569 and the Vehicle teardown functions above. The
OG-140 `RetailPlayer` reads and stores +312/+368 through
`RetailPlayerScriptState` (its `script` pointer); the other readers above are
still not ported. OG-317 updated only the ~Vehicle row; ORIGINAL_COVERAGE.md has the current
state of the other readers.

### PlayerTest +372 car state (OG-140)

`retail_player.h/.cpp` port the PlayerTest car interaction (PlayerTest.cpp,
all `matched`): `updateCarInteraction` 0x30406d (every +372 case),
`switchAnim` 0x303bb9 (the car-animation cases 1..33; the combat/idle cases
stay with the native Character), `stopDriving` 0x304701,
`finishedStopDriving` 0x301df9, `initDriving` 0x301911, `startDriving`
0x303ab9, `onTargetReached` 0x3017b1, `getCarAnimName` 0x301101, the +372
dispatch of `PlayerTest::Update` (PlayerTest.cpp:1913), the
`ScriptManager::moveObject` vehicle branch, and the pure Vehicle accessors
they reach (`isLowVehicle` = enter anim is `car_enter_car_low`, and the
seated/throw/thrown/eject animation ids 0x308f1d..0x309013). Every world call
is a `RetailPlayerHost` method named after its original callee.

+372 values (only 7 = `MovingOut` has an original name):

| +372 | Stored by | Handled by |
|---|---|---|
| 0 | case 5, finishedStopDriving, teleportTo, Respawn, WaitCheckpoint tail | Update calls finishedStopDriving while vehicleVisibleInCinematic is false |
| 1 | onTargetReached (the walk to the door ended) | case 1: lock, removeCollisions, immobilize; door open -> 3, else car_open_door (22 left/23 right) -> 2 |
| 2 | case 1 | switchAnim 22/23 at its end: driver -> 12, else 3 |
| 3 | case 1, switchAnim 22/23/26/28, case 12 right door | case 3: car_enter_car_low/hi (11/12 low, 9/10 hi) -> 4 |
| 4 | case 3 | switchAnim 9..12: close the door, car_close_door_from_inside (3/4 low, 1/2 hi); switchAnim 1..4: -> 5 (seated anim 24 hi/25 low), or with flag 0x80000 eject the driver -> 13 |
| 5 | switchAnim 1..4, ScriptManager::moveObject | case 5: CControlManager::enterCar (-> startDriving), unlock, flags240 \|= 0x400 -> 0 |
| 6 | stopDriving(6) (exit press, ActorGetOut) | case 6: immobilize, nearest door, openDoorFromInside, car_exit_low/hi (15/16 low, 13/14 hi) -> 8 |
| 7 | stopDriving(7) (MovingOut), switchAnim 13..16 | case 7: finishedStopDriving |
| 8 | case 6 | case 8: -> 7 once anims 13..16 are not current |
| 9..11 | stopDriving(6) above speed 18; case 9; case 10/switchAnim 7/8 | jump out (anim 7), wait, finishedStopDriving |
| 12, 13 | switchAnim 22/23 with a driver; case 12 left door | throw the driver out (no case for 13: switchAnim 26/28 -> 3) |
| 14..16 | Character.cpp:2510 stopDriving(14); case 14; case 15/switchAnim 30..33 | the player is thrown out (anim 32), wait, finishedStopDriving with camera mode 0 |

Evidence: `port/tests/retail_player.cpp` runs 160 cases generated by
`port/build/reviews/OG-140/tools/og140_cases.py`, which executes each original
ARM function from libsanangeles.so under unicorn (`og140_oracle.py`: only the
function under test and the pure Vehicle accessors execute; every other callee
is a recording endpoint; a read or write below 0x1000 is a null dereference).
The native port reproduces every case's call sequence and resulting
+372/+312/+368/+324/vehicle/flags240/+376/+377/+356/Character +256/animation
speed. Six cases dereference NULL in the original: switchAnim 22/23 (inline
`getDriver`, +312 + 0x2b8) and 1..4 (`getSeatedAnimation` -> `isLowVehicle`
reads +312 + 0x11c) with +312 = 0. The port throws `RetailPlayerNullDereference`
there.

WaitCheckpoint's tail (Script.cpp:1503) now stores into the state machine:
+372 < 5 stores 0, == 5 does nothing, > 5 calls `stopDriving(MovingOut, true)`.
OG-708 keeps +312 and +372 in the states of getting in (1 to 5, 12, 13; below).
ActorGetOut's `playerStopDriving` and `playerFinishedStopDriving` reach it too.

**Checkpoint completion during a door animation.** The tail clears +312 and
stores +372 = 0 in an entry state (2 or 4). In `GS3DStuff::update` 0x2e078d the
next frame runs `PlayerTest::Update` (updateCarInteraction, then updateAnim ->
switchAnim) and then `checkVehicleProximity` 0x2dc715, which runs only while
+372 == 0 and stores the nearest car into +312 again (GS3DStuff.cpp:2641,
2955). switchAnim tests +312 and the animation, not +372, so the open-door,
enter and close-door animations continue and the entry ends seated. Exit
states (6, 8) call stopDriving(7): +372 = 7, finishedStopDriving on the next
update, and a second finishedStopDriving when the exit animation ends. The one
case of these the original does not survive: the open-door (or close-door)
animation ending in the frame right after the tail, before checkVehicleProximity
ran; the retail process faults (the oracle's NULLDEREF).

**OG-708, a deliberate deviation.** The other states of getting in fail as well:
in 3 the next clip's end reads +312 = 0 (switchAnim), in 5 the seat is lost
(OG-701 ends it on foot), and in 12 and 13 `stopDriving(7)` reaches
`Character::positionInVehicle` 0x2f4a79 with Character +188 = 0. Any checkpoint
other than metatype 23 (which needs the player seated) can end there: the
player presses the door button inside its radius, the snap to the door carries
him into it, or its other condition becomes true. So in the states 1 to 5, 12
and 13 the tail keeps +312 and +372, clears +368 and flag 0x1000, and the entry
goes on to the seat. If the checkpoint stops the player (`Character::Stop`)
while he throws the driver out (13), the throw clip is replaced and
`endLostCarInteraction` (PLAYER.md, OG-701) ends the interaction on foot.
On foot and on the way out the tail is the original's.
`PlayerTest::stopDriving` 0x304701 without a vehicle, in a car interaction, ends
the interaction (finishedStopDriving, clip 165) where the original dereferences
NULL: `Vehicle::disable` 0x311082 takes the car away while the player gets out,
and a checkpoint can end after it. ActorGetOut during an entry goes the same
way. On foot (+372 = 0) `RetailPlayerNullDereference` is still reported.

**Production feed.** `RetailPlayerDoorFeed` turns the native door animation
into the original transitions, one `GS3DStuff::update` frame per call, in the
original order (the +372 dispatch, switchAnim at a phase end, the press, then
checkVehicleProximity). `observeCityDoorAnimation` (vulkan.cpp) maps the
production fields:

| Production (`CityVehiclePose`, `vehicleCharacterFrame`) | Feed phase | Original state |
|---|---|---|
| `doorAction`, not exiting, `elapsedMs < open.durationMs` | opening | anim 22/23, +372 2 |
| then `< open + enter.durationMs` | entering | anim 9..12, +372 4 |
| then until `doorAction` ends | closing | anim 1..4, +372 4 |
| `doorAction->exiting` | exiting | anim 13..16, +372 8 |
| no `doorAction`, `occupied` | seated | +372 0, flags240 0x400 |
| no `doorAction`, not occupied | onFoot | +372 0 |
| `doorAction->side` 0 / 1 | +324 left / right door | `dummy_door_front_left-node` is side 0 |
| player within 350 cm (xy) and 180 cm (z) of the car, not exploded | +312 proximity | CityPlayback::drive's entry test |

The press starts the entry with initDriving(true); the native animation starts
at the door, so `PlayerTest::moveTo` 0x302361 (the walk) is not run and
onTargetReached follows at once. The vehicle's enter/exit/close anim names are
the Car text fields the native clips were loaded from (the clip names without
`_left`/`_right`). `CityPlayerCarHost` answers the callees: `enterCar` runs
`startDriving`; ambient sounds go to `RetailAudio::play`/`stop`;
`immobilize`/`mobilize` keep +1006 and stop the car; `openDoorFromInside` of an
occupied car sets `CityPlayback::scriptedVehicleExit` (an exit that PlayerTest
started); `isCurrentAnimation` reads the animation the state machine set. The
remaining callees (camera, controls, collisions, pose, mesh, HUD, events,
GS3DStuff::s_vehicle, setVehicle bookkeeping) have their effect in the native
door animation and change nothing. `lrand48`, `GetMetatype` (a car with a
driver) and `GetSpeed` of a moving car throw unbound: the production cars carry
no driver, and the native speed units are not Vehicle::GetSpeed's.

Limitations: the production player has no Character weapon or +212 context, so
`getSpecificAnimation(165)` answers 165; the vehicle entry/door animation
scales (+308/+312) are not loaded natively (they set only animation speeds the
native clips do not read); a cutscene skip is not visible to the host
(`areBlockingCommandsSkipped` answers false); `ScriptManager::moveObject`'s
+372 = 5 store is ported (`RetailPlayer::moveIntoVehicle`) but the adapter's
`moveObject` does not call it, because the production placement seats the
player without the door animation the state machine would then expect. When
the native car is removed while a door animation was fed, the fields return
to PlayerTest::teleportTo's end state (no original transition does this).

### Unbound host methods

Each of these throws `unbound host: <callee>` when it is reached. A hook-backed
method also throws when its hook is not bound for that call, and the message
names the missing hook. None is reached by the opening smoke test, and
checkpoint completion no longer reaches any of them. These remain reachable in
gameplay:

- **WaitEscape (101).** `ISceneNode::isVisible` (LevelObject +20 = +0x14, the
  highlight node, not the +0x10 scene node; OG-223 K36 `sceneNodeVisible`) and its
  minimap marker. OG-140 checked both: no production object has a scene-node
  visibility (`retail_visibility` is not used by vulkan.cpp/city_view), and the
  production minimap draws one marker chosen from the fixed
  `CityRender::MinimapTarget` routes, with no per-object registration that
  `displayOnMinimap(object)` could reach. Both stay unbound.
- **WaitKilled on a production vehicle.** `Vehicle +901` (explosion finished).
  OG-140 binds `RetailTravelHooks::vehicleExplosionFinished` for a genuine
  `RetailVehicle` (its `state().explosionFinished`, set by `postExplosion`
  0x30a2ad). The production cars are `CityVehiclePose`, not `RetailVehicle`
  instances, so vulkan.cpp leaves the hook unset and the read throws
  `unbound host: Vehicle +901 explosion finished (<name> is not a RetailVehicle)`.
- **Dialog (56) when not skipped.** `MenuManager::getTextId`, the layout and
  the dialog arrow.
- **ActorGetIn (38) for the player.** `PlayerTest::initDriving(false)` stores
  +368 for `PlayerTest::moveTo` 0x302361 (the walk to the door), which is not
  ported.

The door-animation sub-states of PlayerTest +372 are no longer unbound (OG-140,
below).

Never backed: LevelObject isPhotographed, setAnimationSpeedMultiplier and the
setters outside fused commands; Character startTurn, vehicle entry/exit, follow,
health and SetTarget outside 29; NPC weapon, path queries, loop, faction outside
29/44/45, category and chase; Vehicle flags, AI, speeds, paths, driveTo,
startDriving and health; Path::getSize; Shop::trigger; PlayerTest
addPhotoTarget, initDriving (ActorGetIn), switchContext and
getAmbientSound; AIManager outside fused commands; CameraManager modes other
than 0, 2 and 3; MenuManager text other than the Dialog clear and the arrows;
Application::GetScreenDimensions; CHudManager switchWeapon, showSpyGauge and
show; WeaponManager::unlockWeapon; Item; Factions outside 29 ("Factions (OG-181)"); lrand48;
EvNPCDespawn; SoundManager fades and loops; WantedLevelManager stores; Race
(state is idle 0); Mission::update outside state 0, missionIdle and missionFail
unless the OG-119 Mission is bound (`RetailMissionHooks::mission`, which no
production site binds yet);
checkScreenPress; and displayOnMinimap outside the contexts above.

### Opening and smoke-test result

Opening smoke test (fresh `--save-dir`): exit 0, and all 54 baseline lines of
`6824c46` are identical. The smoke test activates checkpoints but completes
none. Checkpoint completion end to end is covered by tests:
- `retail_events` `testCheckpointCompletion`: marker release, Stop, message(-1),
  the +312/+368/+372 stores and the script end;
- `city_collision` `verifyScriptCheckpoints`;
- the retail-data Hummer pier arrival.

### Test impact

`tests/city_collision.cpp` script checks are rewritten against the VM. The
unrelated collision and camera checks are unchanged. The new checks cover:

- the 34/35 actions;
- Wait timing (load first, finish below zero, LockScript keeps the counter,
  completion resets it);
- skip only inside a cinematic, with the state-6 resume;
- the retail double-tag count;
- MenuManager depth gating of HideTutorial;
- WaitForStop through `objectMotion` for "Player";
- the 87 and 108 markers;
- checkpoint completion end to end;
- Mission::objective/message state and sound 224;
- unbound-host errors where no backend exists (WaitEscape, played Dialog).

With retail data, `city_collision` also runs the startup on the VM, script 17
up to MissionStart, and the script 18 Hummer route. In the Hummer route the
blocking tutorial pauses the ScriptManager after its tick, and arrival completes
the checkpoint.

## Factions (OG-181)

The only Script call into `Factions` is ActorAttack 29 (0x0033b186). When an NPC attacks the
Player, `movs r3, #0xd4; lsls r3, r3, #1; ldr r0, [r5, r3]` (0x0033c8da..0x0033c8de) loads the
attacker's NPC +424 word. That word feeds `Factions::setFactionAsEnemy` 0x002fbfcd (`bl` at
0x0033c8e0). The VM keeps that call as `RetailScriptHost::setFactionAsEnemy(npcFaction(actor))`.
The mission adapter binds both callees through `RetailTravelHooks`, inside the fused ActorAttack
too:

* `RetailTravelHooks::factions` is the ONE application `RetailFactions`. `setFactionAsEnemy`
  writes it; unset, the call is "unbound host: Factions::setFactionAsEnemy 0x002fbfcd". An NPC
  +424 word outside 0..5 throws `std::out_of_range`; the original's write there is undefined.
* `RetailTravelHooks::npcFaction` is the named NPC's +424 word, read whenever it is bound and
  independent of the table. Unset, every read is "unbound host: NPC +424 faction".
* AttackAsBad 45 / AttackAsGood 44 store 2 / 1 into NPC +424 (`str r2, [r0, r3]` at 0x0033ac94 /
  0x0033acc0 after `movs r2, #2` / `#1`). The production `setFightSide` hook stores the same word
  into the opponent.

Production binding (vulkan.cpp): `CityRender::factions` is the table. `Factions::init` runs at
these points:

* when the world load creates the CityRender (the PlayerTest ctor's 0x3039e6);
* after `restoreOpeningCheckpoint` (SaveGame::LoadAndApply 0x3447ee -> PlayerTest::Respawn
  0x304ba0);
* in the death-failure acknowledgement, after the Revive (GSFailure::update 0x2e226a ->
  PlayerTest::Respawn). The busted path that also reaches Respawn does not exist in production
  (vulkan.cpp, "PlayerTest +424 (busted)").

`bindRetailScriptWorld` binds `factions` and `npcFaction` at every script site.
`CityPlayback::npcFaction` answers a spawned `CityFightOpponent`'s live `faction` (copied at
spawn, rewritten by `setFightSide`) or else the `CityActor::npcFaction` that city_assets parses
from the type-5 record (`NPC::Load` unknown72[4], record offset 88). An NPC without the word
throws.

No production code reads the relation yet: shoot, isHostileTo and getDistanceFromAttackableTarget
are not in the production frame loop.

Native checks are in `city_collision`:

* `verifyActorAttackFactions`: the write, a non-Player target, out of range, an unbound word and
  an unbound table.
* `verifyWaitForLock`: ActorAttack bound to a table.
* The retail-data block: every retail NPC actor carries a parsed 0..5 word. A spawned opponent's
  ActorAttack on the Player makes exactly that faction an enemy, and after an AttackAsGood store it
  makes faction 1 an enemy.

## EventManager (OG-115)

`retail_events.h/.cpp` ports `EventManager` (scripting/EventManager.cpp, every
function `matched`): `_attach` 0x00354665, `_detach` 0x00354725, `attach`
0x00354861, `detach` 0x0035488d, `raiseAsync` 0x003548b9, `refresh`
0x003548d9, `raise(const IEvent&)` 0x0035494d and `update` 0x003549e1.

- **Listener groups.** There are up to 200 groups with up to 200 receivers
  each, in first-attach order. `_attach` returns false for a receiver already
  in the group. `_detach` shifts the later receivers down. When a group becomes
  empty, the later groups shift down too. It clears the slot at the old count
  and resets the group slot at the old group count. Neither slot is visible.
- **Deferred changes.** `attach` and `detach` only queue (and always return
  true). `refresh` does nothing while `dispatchDepth > 0`. Otherwise it applies
  every pending detach first and then every pending attach, in queue order.
  A living receiver attached and then detached before one `refresh` therefore
  ends up attached, as in the original. A receiver destroyed in between is the
  one difference: the original attaches the freed pointer (its destructor's
  detach ran first and found nothing), and the port drops that attach.
- **raise.** It calls `refresh`, increments `dispatchDepth`, and scans the
  groups. It calls `getEventID()` once per group visited. Only the first group
  with that id dispatches, to every receiver in order. Changes queued during
  dispatch, including nested raises, wait for the next top-level `raise`. A
  receiver of the port can throw, which the original cannot. The depth is then
  lowered as the exception leaves (OG-676), the exception itself is not
  touched, and the changes queued until then are applied by the next refresh.
- **update and raiseAsync.** No retail code calls `raiseAsync`. `update` raises
  and deletes `queued[0]` while `queuedCount > 0`, but never decrements the
  count. The oracle shows it re-raising and re-deleting the same event 29 times
  in 3000 instructions. The port raises and frees the first event once, then
  throws `RetailEventError`.
- **Capacity.** Writes past a 200-slot array alias the following count field
  in retail. The port throws `RetailEventError` before any such write.

Evidence: `og115_events_oracle.py` (review-only, in
`port/build/reviews/OG-115/tools/`, built on the OG-114 oracle) runs the
retail ARM functions under unicorn with recording receivers and events. It
covers `_attach`/`_detach` return values and group layout, raise order and
`getEventID` counts, refresh ordering, deferral during dispatch, a blocked
refresh, an empty `update`, and the non-terminating `update`.
`tests/retail_events.cpp` asserts exactly those traces and states.

## ScriptManager update (OG-115)

`RetailScriptManager` (retail_mission.h/.cpp) ports `ScriptManager::update`
0x0033f511, `pause` 0x0033d105, `resume` 0x0033cffd and `playerDrives`
0x0033d141 statement by statement. Its world callees are the explicit
`RetailScriptManagerHost` interface. The update runs in this order:

1. The paused gate.
2. The vehicle-name timer (cleared in a cinematic, or while `s_fadeIntensity`
   is positive).
3. Skip-button and screen-press polling in a cinematic.
4. The cinematic state switch: 1 to 2 and 3 to 0 when the bars animation ends,
   4 to 5, 6 to 0, and 2 keeps `unknown88`.
5. The bars update.
6. Failure detection: flags240 0x4000 without 0x2000 gives 5, mission state 6
   gives 1, and PlayerTest +424 gives 2. A failure enters GSFailure, and the
   next update runs `rewindRunningScripts` and then the scripts in the same
   tick.
7. `Mission::update` and the script loop (`executeRunningScripts`).
8. The achievement widget timer (5000 ms).
9. The weapon tutorial hint.
10. The intro animation and Revive.

The freeze paths are `freezeRunningScripts` and `unlockFrozenScripts` (VM,
OG-114), `skipCutscene` and the setState State3/State6 resume
(`RetailScriptExecution`), and `pause`/`resume` here.
`PlayerTest::switchContext` (retail_player_object.cpp) and
`SideMission::start/stop` (retail_side_mission.cpp) call the VM's
freeze/unlock through `RetailSessionHost`. The GSBlockingTutorial pause/resume is
ported in `RetailScriptExecution` (opcode 112).

`RetailScriptManager` is tested with recording hosts in the matched-source
order (`testScriptManagerUpdate`). It has no oracle run.
`CityStartupPlayback::advance` still applies the 4 to 5 and 6 to 0 transitions
itself. Production does not drive `RetailScriptManager` yet, because
city_view/vulkan own the frame loop.

**OG-147 production.** Production runs steps 1, 6, 7 (`Mission::update` only)
and 10 of the list above through `RetailMissionManager`
(retail_mission_production.h), on every retail game update. The per-site
`RetailScriptExecution` runs remain the script loop. MISSIONS.md
"Production" lists the hosts.

With `RetailMissionHooks::mission` bound, the condition wrappers also reach
the Mission:

- `missionRegisterCondition` 0x33e869 runs `Mission::registerCondition`, then
  adds the condition to `conditions`. A ninth condition is added to neither.
- `missionClearConditions` 0x33e855 runs `Mission::clearConditions`. Its
  deletes reach the list through `RetailMissionConditionSlots`.
- OG-166: opcode 72 (DriveWell 0x33a76c) with a vehicle constructs
  `RetailDriveWellSlot` (MissionConditionDriveWell ctor 0x337151) before the
  registration, as the original does. The three retail opcode-72 commands are
  script 2 record 71 and script 45 records 101 and 174
  (`retail_mission_production_assets`).

Production binds the Mission only at the VM sites that do not bind
`conditions`. `CityPlayback::updateMission` still evaluates those lists itself.

## resetGame and loadGame (OG-171)

`ScriptManager::resetGame(bool, int)` 0x0033ed95 (400 B) and `ScriptManager::loadGame(bool)`
0x0033ef25 (100 B) are ported in `retail_script_vm.h/.cpp` from the disassembly
(`resetGame` has no body in the decompiled `ScriptManager.cpp`; the GOT words were resolved
through the ELF dynamic relocations and symbols):

- `retailScriptManagerResetGame(manager, world, unknown92, skipAutomaticScripts, scriptId)`:
  `missionIdle`; the GOM list 0 walk (`GetFirst(s_gom, 0)`, `+0xc` next read after the calls):
  `LevelObject::s_type[+0x24]` 6 gives `displayOnMinimap(o, false, true)` and the `+0x10` scene
  node's vt+0x50 `setVisible(false)`, 13 gives `Shop::lock`; PlayerTest `+0xe0 =
  (+4)->getMaxHealth()` (vt+0x4c), `setCash(0)`, `switchWeapon(true)`, `+0x1fc[+0x1ac] = 0`;
  `WantedLevelManager::getInstance()->+8 = 0`, `_processWantedLevel`;
  `s_bTutoWantedLevel = 0`; `Application +0x50 -> lockAllWeapons`; `s_bCutsceneDie`,
  `s_bCutsceneBusted`, `s_bCutsceneMissionFailed = 0`; `AchievementManager::resetNumMissionStat`;
  `Checkpoint::s_bTutoCallContact`, `CControlManager::s_cameraTutorial`, `s_sniperTutorial = 0`;
  `+0x5c = 0`; the Script loop.
- The Script loop (0x0033ee7a..0x0033eef2) is one template, `retailResetGameScriptLoop`:
  for `i < +8` (re-read every iteration) `findScript(i)`, skip NULL; `rewind`; `setState(0, -1)`;
  `i == scriptId` gives `setState(2, -1)` (not counted); otherwise, unless `skipAutomaticScripts`,
  a first opcode 4 with `scriptId == -1` gives `setState(2, -1)` and `++(+0x5c)`. A NULL
  `peekCommand(0)` is dereferenced by the original; the port throws. `RetailScriptVm::resetScripts`
  (the VM's own scripts, never NULL) now runs this template, so there is one loop.
- `retailScriptManagerLoadGame(manager, world, unknown92, reset)`: `(PlayerTest +4)->
  setAnimation("move_idle", 1, false, false, false)` (vt+0x8c); `SaveGame` ctor / dtor (the
  Persistence base only); `reset || !LoadAndApply(GetDefaultFilename())` gives
  `resetGame(false, -1)`. LoadAndApply is the existing `retailLoadAndApply`; its
  `resetGame(true, -1)`, `findScript` and `Script::setState(2, -1)` go to the same ScriptManager
  (an internal `RetailSaveTarget` adapter), every other callee to `world.saveWorld()`.

On the session host (`RetailSessionHost`, `retail_session.cpp`) the manager's `resetScripts` is
`RetailScriptExecution::reset`, which runs `RetailScriptVm::resetScripts` and returns the loop's
`+0x5c` count; the session stores that value and does not recount it (OG-182). A `resetGame` id
other than -1 outside the loaded scripts (`id >= +8`, or negative) throws `std::out_of_range`
in `reset`, the only place this is checked. The original does not reject such an id: no `i`
matches it, and `scriptId != -1` disables the opcode-4 starts, so every script is rewound and
locked, none is started and `+0x5c` stays 0. `retailResetGameScriptLoop` reproduces that (the
oracle covers 8, 50 and -5). The session throws instead because neither caller (`loadGame`,
`SaveGame::LoadAndApply`) passes anything but -1. Such an id would leave the game with no
running script, so it can only come from a port bug, and failing there is better than starting a
game that never advances.

Interfaces: `RetailScriptGameManager` (the application's ScriptManager, Mission and
WantedLevelManager: `missionIdle`, `setWantedLevel`, `processWantedLevel`, `resetScripts`,
`findScript`, `completeScript`) and `RetailScriptGameWorld` (every other callee, in call order).
No defaults.

Evidence: `port/build/reviews/OG-171/og171_oracle.py` (stacked on the unmodified OG-127
`og127_oracle.py`) runs the original `resetGame`, `loadGame` and, under `loadGame(false)`, the
original `SaveGame::LoadAndApply` (and through it the original `resetGame(true, -1)`) under
unicorn over 26 configurations: loadGame(true) in both player contexts, loadGame(false) over the
shipped `Gangstar2.sav` (game loaded and not loaded, and with five appended script blocks), over an
empty and over an invalid file, the empty Script table, and resetGame for both flags with ids -1,
0, 2, 3 (a NULL script), 7, 8, 50 and -5, plus NULL `peekCommand(0)` scripts under the skip flag.
`tests/retail_script_game.cpp` (CTest `retail_script_game`, `retail_script_game_assets`) replays
each through the port and matches every token digest (`tests/retail_script_game_original.inc`).

## Production script game world (OG-192)

`RetailWorldScriptGame` (`world_host_script_game.h/.cpp`, HOST_INVENTORY.md cluster K28) is the
production `RetailScriptGameWorld`: the session's `RetailSessionBoundary::scriptGameWorld()` returns
it. The six `RetailScriptGameManager` methods were already the session's own (OG-171,
`RetailSessionHost::ScriptGame`). Every world method is the original call over its native owner:

| Method | Original | Native owner |
| --- | --- | --- |
| `firstGameObject` / `nextGameObject` | `GameObjectManager::GetFirst(s_gom, 0)` 0x314ff5, LevelObject `+0xc` | `RetailGameObjectManagerLists::first(0)` / `next()` |
| `objectCategory` | `LevelObject::s_type[+0x24]` | `RetailLevelObjectTables::category[cachedMetatype()]` |
| `displayOnMinimap` | `ScriptManager::displayOnMinimap` 0x33e975 | `retailScriptManagerDisplayOnMinimap` (flags4 0x20, `RetailMiniMap`) |
| `setSceneNodeVisible` | LevelObject `+0x10` vt+0x50 | the scene's root `setVisible` |
| `shopLock` | `Shop::lock` 0x306341 | `RetailShopObject::lock` (deregister, `LevelObject::disable` 0x316e81) |
| `playerMaxHealth` / `setPlayerHealth` | `(PlayerTest +4)` vt+0x4c `Character::getMaxHealth` 0x2f146d / `+0xe0` | the step-9 `RetailPlayerObject` |
| `setPlayerCash` / `playerSwitchWeapon` | `PlayerTest::setCash` 0x300ded / `switchWeapon(bool)` 0x3016b5 | `retailPlayerSetCash` / `retailPlayerSwitchWeapon` |
| `setPlayerActiveContextArmor` | `PlayerTest +0x1fc[+0x1ac]` | `RetailPlayerObject::contextArmor`; a context outside 0..1 throws |
| `setFlag` | the seven statics | see below |
| `lockAllWeapons` | `Application +0x50`, `WeaponManager::lockAllWeapons` 0x3319a1 | `RetailWeaponManager` |
| `resetNumMissionStat` | `AchievementManager::resetNumMissionStat` 0x344ff1 | K13 `RetailWorldAchievements` / `RetailAchievementState` |
| `playerSetAnimation` | `(PlayerTest +4)` vt+0x8c = `Character::setAnimation(const char*, int, bool, bool, bool)` 0x2f14f9 (PlayerTest secondary vtable slot 0x4aaff8) | `RetailCharacter::setAnimationByName`: `s_timelineController` vt+0x18 `CTimelineController::getClipIndex` 0x2b2a21 (`RetailTimeline::clipIndex`), then vt+0xa0 `setAnimation(id, (float)speed, ...)` |
| `loadAndApplySave` | `SaveGame::LoadAndApply(GetDefaultFilename())` 0x34425d | `loadAndApplyRetailGame` over the save directory's `Gangstar2.sav` |
| `saveWorld` | LoadAndApply's world callees | `RetailWorldScriptGame::SaveWorld`: `RetailWeaponSaveTarget` (blocks 2, 3, 13, lockAllWeapons), PlayerTest (setCash, SetPosition + Respawn, switchContext, `+0x17f`, armor), the statics, `RetailAchievementState` (`s_statCount`, setStat / updateStat, completeAchievement 0x345255, the queue drain 0x34505d / 0x345c1d) |

The seven statics have one owner each: `Checkpoint::s_bTutoCallContact` is
`RetailLevelObjectKindsGlobals::tutoCallContact` (read by `Checkpoint::enable`),
`WantedLevelManager::s_bTutoWantedLevel` is the session's `RetailWantedLevelManager::tutorialShown`
(`RetailSessionHost::wantedTutorialShown`, no getInstance), `CControlManager::s_cameraTutorial` /
`s_sniperTutorial` are `RetailControlManager::cameraTutorialShown` / `sniperTutorialShown`, and
`GSFailure::s_bCutsceneDie` / `Busted` / `MissionFailed` (no ported reader) are the new
application-owned `RetailFailureCutsceneStatics`. vulkan.cpp holds a second
`s_bTutoWantedLevel` in both `CityRender::wanted` copies (and `CityRender::achievements` is a
second AchievementManager): OG-151 deletes them.

Owners that exist only after world-load steps 2 / 9 (s_gom, GetPlayer, Application +0x50 in the
native world) and GSLoading's `s_bGameLoaded` are resolved per call through
`RetailScriptGameOwners`; `RetailWorldSessionScriptGameOwners` is the production one over
`RetailWorldSession`. Callees of other clusters are constructor dependencies: K14
`RetailPlayerWeaponHost` (PlayerTest::switchWeapon's CHudManager / Character / NPC callees) and K04
`RetailPlayerRespawn` (`PlayerTest::Respawn` 0x3049e5, SaveGame block 4).

Evidence: `tests/world_host_script_game.cpp` (CTest `world_host_script_game`,
`world_host_script_game_assets`) replays the 26 OG-171 `og171_oracle.py` configurations through the
production world over native owners (GameObjectManager lists of native Checkpoint / Shop /
Transformation objects, `RetailMiniMap`, the step-9 `RetailPlayerObject` after its real
`switchContext(0)`, `RetailWeaponManager` after `init`, `RetailAchievementState`, the static owners
and a temporary save directory). The oracle's tokens are emitted at the interface boundary while the
production world supplies every value the trace depends on. The 23 cases that do not apply the
shipped save match the original digests. The 3 that apply it match the raw digests of the OG-192
review's `og192_real_queue.py` (`tests/world_host_script_game_original.inc`, generated by
`port/build/og192/oracle/og192_save_cases.py`): the OG-171 oracle with the original
`completeAchievement` 0x345255 / `addCompletedAchievement` 0x34520d / drain code executed, so the
save's achievements 15 and 18 are queued and drained on both sides. Its `updateProgressStat`
endpoint is reached only while `GSLoading::isGameLoaded`: `RetailAchievementState` reads that word
live (`RetailWorldLoader::gameLoadedWord`), and the test checks stat 0 exactly (the save's value when
not loaded, the progress after the second completion when loaded). Their native state is also
compared with the save's blocks. In the oracle, Shop::lock is an endpoint, so the list-0
Shops of the replay have flags4 bit 0 clear (their `disable` returns at once). A separate case shows
that an enabled Shop's `disable` moves it to list 2 and the walk continues there, as in the
original.

## Production reach of executeCommand (OG-317)

The VM side of `executeCommand` is complete: every `loadCommand` opcode is decoded and dispatched, and the
differential trace ("Evidence") runs all 97 against recording hosts. Whether an opcode does its world work in
the running game depends on the `RetailScriptHost` bound to the VM, and no production host answers every
method. ORIGINAL_COVERAGE.md therefore counts the function as partial (the VM itself, not the opcode count,
is what the earlier "all opcodes" wording described). This audit is from the sources at the OG-317 base;
`port/build/reviews/OG-317/work/` holds the extraction scripts.

There are three paths:

1. **World session (GS3DStuff::update step, `RetailWorldSession::updateScripts`).** At the audit the session's
   ScriptManager update ran with no host bound and stopped before any opcode. Since OG-280b it runs on the K33
   facade (path 3), and since OG-702 the facade owns the session's Script VM: see "The owner of the scripts
   (OG-702)" below.
2. **City playback (vulkan.cpp / city_view through `RetailScriptExecution`).** The host is the hook-based
   `RetailMissionScriptHost` (retail_mission.cpp). Of its 182 methods, `host_inventory.json` records 59 that
   always throw `unbound host: ...`, 46 that throw on some branches (mixed), 41 that work only when vulkan.cpp
   binds the `RetailMissionHooks` / `RetailTravelHooks` function for that call (hook), and 36 that are real
   (35) or recorded (1).
   The table below classifies each opcode by the worst host method it can reach. OG-175 (after the audit): opcode
   86's five Vehicle methods and `speed` (OG-175 review: Vehicle::GetSpeed 0x307ba5) read the CityPlayback car's RetailVehicle through `RetailTravelHooks::driveWellVehicle`
   and throw only for a name without one, so its row is `mixed`; the counts above are the OG-317 audit's.
3. **K33 facade (`RetailWorldScriptHost`, world_host_script_facade.h).** It routes all 182 methods to native
   owners. At the audit nothing outside the tests composed it; the world session does since OG-280b (retiring `RetailMissionScriptHost` is OG-289). Its
   direct strict stops on the executeCommand path are: `enable` / `disable` of a Vehicle (opcodes 21, 22,
   23, 37, 64/105, 65 and a released checkpoint in 2 when the object is a Vehicle); `setManagerState` with a
   changed state (the K29 ScriptManager host has no owner for the state switch: 15, 16, 17, 18);
   `goToVehicle` for a Character that is not an NPC (38); `getOutOfVehicle` for the Player (39);
   and `playerAttack` when the current weapon needs the
   unported snipe, photo or target-acquisition steps (29). The audit followed each part method into its
   named native owner; deeper host bindings are tracked in HOST_INVENTORY.md.

City playback classes: `real` reaches only real methods; `vm` reaches no host method; `hook` needs a bound
hook; `mixed` reaches a method that throws on some branches; `strict` can reach a method that always throws
(on the branch that calls it). Opcode 1 lists only its own host call; in reach mode it executes the child's
commands, which have their own classes. Counts of retail commands (opcode table) per class: real 573, vm
2,919, hook 3,518, mixed 2,774, strict 2,666 (12,450 in all).

| Op | Class | Always-throwing methods | Branch-throwing methods | Hook-backed methods |
|---|---|---|---|---|
| 0 | real | - | - | - |
| 1 | real | - | - | - |
| 2 | hook | - | - | `disable`, `displayOnMinimap` |
| 3 | real | - | - | - |
| 5 | mixed | - | `playerFlags` | - |
| 6 | hook | - | - | `setAnimation` |
| 7 | mixed | - | `setNextAnimation` | `setAnimation` |
| 8 | strict | `setAnimationSpeedMultiplier` | - | - |
| 12 | hook | - | - | `cameraEnterMode` |
| 13 | mixed | - | `isEnabled`, `vehicle` | `cameraEnterMode` |
| 15 | hook | - | - | `cinematicState`, `menuPopTo`, `setManagerState` |
| 16 | strict | `vehicleStartDriving` | `playerFlags`, `setPlayerFlags`, `vehicle` | `cinematicState`, `setManagerState` |
| 17 | hook | - | - | `cinematicState`, `menuPopTo`, `setManagerState` |
| 18 | strict | `vehicleStartDriving` | `playerFlags`, `setPlayerFlags`, `vehicle` | `cinematicState`, `setManagerState` |
| 21 | strict | `shopTrigger`, `vehicleAiState` | `aiAddNpc`, `aiAddVehicle`, `initPhysics`, `isEnabled`, `materialId`, `npcCategory`, `objectFlags`, `position`, `rotation`, `setNpcSearchOrigin`, `setPosition`, `setRotation`, `triangleId` | `disable`, `enable` |
| 22 | hook | - | - | `disable` |
| 23 | mixed | - | `objectFlags` | `disable`, `setObjectFlags` |
| 24 | strict | `initInVehicle`, `raiseNpcDespawn`, `startTurn` | `front`, `position`, `setTurnDirection`, `vehicle` | `moveObject` |
| 25/26 | mixed | - | `front`, `position`, `setTurnDirection` | `moveObject` |
| 29 | mixed | - | `npcAttackTarget`, `playerAttack`, `setFactionAsEnemy`, `setNextAnimationIndex`, `setTarget` | `npcFaction` |
| 32 | strict | `setFollowTarget` | - | - |
| 33 | strict | `setFollowTarget` | - | - |
| 34/35 | mixed | - | `aiAddNpc`, `aiRemoveNpc`, `setNextAnimationIndex`, `setNpcFlags` | `npcSetPath` |
| 36 | strict | `npcLoopPath`, `vehicleLoopPath` | - | - |
| 37 | strict | `aiRemoveVehicle`, `initInVehicle`, `lrand48`, `setNpcChaseVehicle`, `setVehicleAiTarget`, `setVehicleFlags`, `setVehicleTargetSpeed`, `vehicleCruiseSpeed`, `vehicleFlags` | `aiAddNpc`, `aiAddVehicle`, `isEnabled`, `npcCategory`, `playerFlags`, `vehicle` | `enable` |
| 38 | strict | `goToVehicle` | `playerInitDriving` | - |
| 39 | strict | `getOutOfVehicle` | `playerFinishedStopDriving`, `playerStopDriving` | - |
| 41 | hook | - | - | `cinematicState`, `controlLock`, `controlUnlock` |
| 42 | hook | - | - | `cinematicState`, `controlLock`, `controlUnlock` |
| 43 | hook | - | - | `setIntroAnimation` |
| 44/45 | hook | - | - | `setNpcFaction` |
| 46 | mixed | - | `npcAttackTarget`, `setNextAnimationIndex` | `gameObjects`, `npcFaction` |
| 47 | hook | - | - | `menuPopAll`, `menuPush`, `menuStateDepth`, `tutorialsEnabled` |
| 48 | hook | - | - | `menuDepth`, `menuPopTo` |
| 49 | strict | `npcPath`, `npcWaypoint`, `pathSize`, `vehiclePath`, `vehicleSetPath`, `vehicleWaypoint` | - | - |
| 52 | strict | `vehicleDriveTo`, `vehicleSetSpeed` | `position` | `moveObject` |
| 53 | strict | `setVehicleTargetSpeed` | - | - |
| 55 | strict | `aiRemoveVehicle`, `vehicleSetPath`, `vehicleSetSpeed` | `aiAddVehicle` | - |
| 56 | strict | `dialogBottomLimit`, `screenDimensions`, `screenPressed`, `showDialogArrow`, `textId` | `hideDialogArrow`, `setDialogCharacterAnimation` | `setTextId` |
| 57 | vm | - | - | - |
| 60 | mixed | - | `soundPlayEx` | - |
| 61/63 | mixed | - | `soundStop` | - |
| 62 | mixed | - | `soundPlayPriority`, `soundStop` | - |
| 64/105 | strict | `shopTrigger`, `vehicleAiState` | `aiAddNpc`, `aiAddVehicle`, `isEnabled`, `metatype`, `npcCategory`, `playerFlags`, `playerStopDriving`, `position`, `setPlayerCarState`, `setPlayerFlags`, `stop`, `vehicle` | `cinematicState`, `disable`, `displayOnMinimap`, `enable`, `missionObjective`, `missionState`, `moveObject`, `playerCarState`, `shopTriggered`, `shopUnlock`, `showHighlight`, `wantedLevel` |
| 65 | hook | - | - | `disable`, `displayOnMinimap`, `menuPopTo`, `missionStart`, `missionState` |
| 66 | hook | - | - | `missionObjective` |
| 67 | hook | - | - | `missionOver` |
| 68 | mixed | - | `missionClearConditions` | - |
| 69 | mixed | - | `missionRegisterCondition` | - |
| 70 | mixed | - | `missionRegisterCondition` | - |
| 71 | mixed | - | `missionRegisterCondition` | - |
| 72 | mixed | - | `missionRegisterCondition`, `vehicle` | - |
| 73 | mixed | - | `missionRegisterCondition` | - |
| 74 | mixed | - | `missionRegisterCondition` | - |
| 76 | hook | - | - | `shopLock` |
| 77 | hook | - | - | `shopUnlock` |
| 79 | strict | `hudSwitchWeapon`, `unlockWeapon` | - | - |
| 80 | hook | - | - | `hudLimitToWeapon` |
| 81 | hook | - | - | `hudLimitToWeapon`, `weaponLimitedTo` |
| 82 | strict | `npcEquipWeapon`, `npcSetWeapon` | - | - |
| 83 | strict | `placeItem` | `position` | - |
| 84 | strict | `removeAllPlacedItems` | - | - |
| 85 | real | - | - | - |
| 86 | mixed | - | `setVehicleEventFlags`, `speed`, `vehicle`, `vehicleEventFlags`, `vehicleHealth`, `vehicleSkid`, `vehicleWheelContacts` | `displayOnMinimap`, `missionObjective`, `showHighlight`, `wantedLevel` |
| 87 | mixed | - | `isDead`, `vehicleExplosionFinished` | `displayOnMinimap`, `showHighlight` |
| 88 | strict | `isPhotographed` | - | `displayOnMinimap`, `showHighlight` |
| 89 | mixed | - | `missionFail`, `vehicle` | `displayOnMinimap`, `moveObject`, `showHighlight`, `vehicleExploding` |
| 90 | hook | - | - | `wantedLevel` |
| 91 | vm | - | - | - |
| 96 | real | - | - | - |
| 97 | hook | - | - | `wantedLevel` |
| 98 | hook | - | - | `wantedLevel` |
| 99 | mixed | - | `stop` | - |
| 100 | mixed | - | `missionRegisterCondition` | - |
| 101 | mixed | - | `isDead`, `isEnabled`, `playerFlags`, `position`, `sceneNodeVisible`, `vehicle` | `displayOnMinimap`, `showHighlight` |
| 102 | strict | `hudShow`, `raceGo`, `raceReady`, `raceSetPlayerPath`, `setTextString` | `soundPlayEx` | `missionObjective`, `setTextId` |
| 103 | strict | `raceAddOpponent` | - | - |
| 104 | strict | `raceEvaluate`, `racePlayerWinner`, `raceReset` | `missionFail` | `setTextId` |
| 106 | hook | - | - | `vehicleExplode` |
| 107 | strict | `setHealth` | - | - |
| 108 | mixed | - | `isDead` | `displayOnMinimap`, `lockTarget`, `showHighlight` |
| 109/110 | strict | `playerAmbientSound`, `playerSwitchContext` | `soundPlayEx`, `soundStop` | - |
| 111 | hook | - | - | `hudBlink`, `tutorialsEnabled` |
| 112 | hook | - | - | `pushBlockingTutorial`, `tutorialsEnabled` |
| 113 | hook | - | - | `recordEndChapter` |
| 114 | strict | `playerAddPhotoTarget` | - | `displayOnMinimap`, `showHighlight` |
| 115 | strict | `setVehicleFlags`, `vehicleFlags` | - | - |
| 116 | strict | `isPhotographed` | - | - |
| 117 | mixed | - | `missionRegisterCondition` | - |

## The owner of the scripts (OG-702)

A Script keeps objects from one call to the next: Target +4 (`Script +0x44`, the checkpoint a waiting script has
enabled), Target +8 (`+0x48`, the car of opcode 105) and the keys of the object action map (`+0x4c`). In the port these
are `RetailScriptObject` handles, and a handle is valid only for the `RetailScriptHost` that returned it. The hook host
of `RetailScriptExecution` numbers object names, the K33 facade of a world session stands for the session's objects.

Up to OG-695 each caller bound a host for its own call. `ScriptManager::update` ran a session's scripts on the facade,
but `freezeRunningScripts` 0x33e9c1 from `PlayerTest::switchContext` 0x301a75 ran on the hook host. As soon as a script
waited at a checkpoint (opcodes 64 and 105), entering or leaving the prison, or quitting to the menu in the prison,
ended the game with "Script host received an unknown or null object.".

`RetailScriptVm::setOwner` closes this for every entry point. `RetailWorldSessionScriptFlowOwners` hands the facade to
`RetailSessionHost::bindScriptHost`, and `loadScript` 0x33ef8d makes it the owner of the new Script table before the
first script starts. From then on:

- a call without a binding runs on the owner; `boundHost()` still answers NULL outside a binding;
- `bind` throws for any other host, so no path can run the scripts on the wrong one;
- `RetailScriptExecution`'s `reset`, `unlock`, `unlockFrozenScripts` and `freezeRunningScripts` run on the owner, and
  `tick`, `execute` and a `reset` with travel hooks throw, because the hooks would be ignored.

The CityRender start has no owner and keeps the hook host for all its calls.

`PlayerTest::switchContext(context, save)` in the original's order: return when the context is the same;
`freezeRunningScripts(NULL, old context)`; store `+0x1ac`; `unlockFrozenScripts`; then the wanted level, the scene, the
weapon, the HUD, the map and the retro effect of the new context. The freeze takes a waiting script's checkpoint off the
MiniMap, disables it and clears Target +4 and +8. State1 keeps the script's context and command, so after the way back
the script runs opcode 64 again from its start: it finds, enables and marks the checkpoint anew. Every other opcode keeps
its words while the script is frozen, and a frozen script runs no command, so nothing of it is touched in between.
Opcodes 109 and 110 store the new context in their own Script first; it is therefore not frozen.

At the prison's door (script 46) two chains of optional races run beside the story: script 29 unlocks 21, then 22, 23
and 24; script 33 unlocks 43, then 34, 35, 77, 68 and 69. Each chain waits in one of its scripts or is over, which gives
35 sets. tests/world_host_script_manager.cpp reads the chains from the retail scripts and takes each set into the prison
(script 46), out by the pause menu's quit, in again and out (script 47).

## The Player's getVehicle in executeCommand (OG-635)

Script::executeCommand 0x339cb9 calls the Character slot vt+0xbc (getVehicle) at ten places. For the Player the slot is
the thunk 0x30121c to PlayerTest::getVehicle 0x301231: Character +0xc0, except NULL when ScriptManager::isInCinematic,
byte +0x178 is 0 and areBlockingCommandsSkipped is 0. (Script::rewind's 0x339c26 is an eleventh, OG-632.)

- The Player's calls: WaitEscape 0x33a136, MoveTo 0x33bb18 (its target may also be an NPC), VehicleChasePlayer 0x33bc58,
  and WaitCheckpoint 0x33bec8 (which position to measure), 0x33ca32 (a metatype-23 checkpoint, in a car) and 0x33c070 (a
  metatype-34 one, on foot). Each follows a +0xf0 / +0xec 0x400 test, and NULL takes the on-foot branch.
- WaitEscape's other four (0x33b74e, 0x33b762, 0x33bf1e, 0x33c1d0) follow an s_type 5 test, so the receiver is an NPC.

RetailMissionScriptHost::vehicle (retail_mission.cpp) is the production body of all of them. For the Player it returned
RetailTravelHooks::occupiedVehicle, the plain word. With the native PlayerTest bound (playerCar and playerCarHost) it now
returns NULL whenever RetailPlayer::getVehicle does. playerFlags and isEnabled keep the plain word: they do not call
getVehicle. The VM's reads through PlayerTest's own slot, vt+0x1c, come through the same body: that slot is
PlayerTest::getVehicle 0x301231 too (_ZTV10PlayerTest 0x4aaf30 + 8 + 0x1c), so they get the same NULL (CinematicEnd
0x33c188, StartupCinematicEnd 0x33c134, DriveWell 0x33a772, Script::rewind 0x339c00 and the others).
RetailWorldScriptNpcs::vehicle (world_host_script_npcs.cpp) already went through RetailPlayerObject::getVehicle.

The two differ only while a cinematic runs with 0x400 and +0xc0 set and +0x178 clear: updateCarInteraction case 5 seated
the Player before the last stopDriving finished, and PlayerTest::Update has not yet called finishedStopDriving. That is
one Update long, and no smoke or matrix case reaches it, so no output moves.

tests/retail_mission_wait_escape.cpp (verifyPlayerGetVehicle) runs WaitEscape and WaitCheckpoint 23 / 34 over five
getVehicle states. The full table of vt+0xbc call sites, with the ones that live in other files, is in the OG-635 notes
(port/build/reviews/OG-635/notes.md).

Open: the host's isInCinematic is the frame's value (scriptPlayerCinematic, as OG-632 left it), not the state a
CinematicStart of the same ScriptManager::update has just stored. While getVehicle is NULL here, CityRender's
objectPosition("Player") answers the CityPlayback player's pose (bindRetailScriptWorld), so WaitEscape and WaitCheckpoint
measure from it instead of throwing. Two things stay as they were before OG-635: that pose is not moved while the car
drives, and with getVehicle non-NULL objectPosition("Player") still answers nothing, so a MoveTo (24) of a seated Player
through this adapter throws `unbound host: LevelObject::GetPosition`.

## The Player's position in MoveTo and the distance conditions (OG-646)

This supersedes the end of the OG-635 section above: objectPosition("Player") now answers in every state, so a MoveTo of a
seated Player no longer throws.

MoveTo (24, 0x33b270..0x33b318 and 0x33baf6..0x33bb50) always reads both objects' GetPosition (vt+0x30). For a target of
s_type 5 or 8 at most 10 cm away (x and y), it tests +0xec 0x400 with getVehicle. Seated: ScriptManager::moveObject
0x33f0f9, as at any larger distance. Not seated: GetFront (vt+0x3c) of the marker, negated, goes to
Character::setTurnDirection 0x2f2119, then Character::startTurn(8.0f) 0x2f1781 plays clip 201 (`move_turn`, looping) and
sets the turning byte +0x120. PlayerTest::Update's first step (0x304eec..0x304f26) then runs Character::turnToward
0x2f22d5 every Update until it is aligned, and plays getSpecificAnimation(165) and clears the turn (0x305460..0x30548e).

CityRender's host stopped in every state: seated at any distance (`LevelObject::GetPosition 0x0031684d`), on foot at most
10 cm away (`Character +236`, behind which `LevelObject::GetFront 0x0031782d`, `Character::setTurnDirection 0x002f2119` and
`Character::startTurn 0x002f1781` were unbound too), and on foot farther away (moveObject had no CityRender body for the
Player: `placeActor`). RetailTravelHooks now has:

| Hook | Original | CityRender |
|---|---|---|
| objectPosition("Player") | GetPosition | CityPlayback::scriptObjectPosition: the player's pose, seated or not |
| objectFront | Transformation::GetFront 0x30794d | the front of the pose that a teleport to the marker leaves |
| playerSetTurnDirection, playerStartTurn | 0x2f2119, 0x2f1781 | CityPlayback::playerTurn |
| movePlayer | moveObject 0x33f0f9 of the Player | teleportCityPlayer (PlayerTest::teleportTo 0x304895) |

CityPlayback::updatePlayerTurn is the per-Update step; vulkan.cpp runs it at the start of the pass, before CheckDestination.
An object that is not a Transformation (record types 6, 10 and 13) still stops with "unbound host": a vehicle, an NPC or a
camera has no GetFront here, and the seat that moveObject gives the Player in a vehicle target is not bound.

The retail scripts hold 294 MoveTo commands of the Player. CityRender plays the ones it reaches as cinematic placements
(CityCinematicPlacement), not through the Script VM: the programs it builds for the VM do not contain opcode 24, and of the
whole script file it gives the VM only the startup script (94), the start of script 17 (commands 0 and 1) and the failure
scenes (90 to 92) run, which have none. So no shipped CityRender path reached the throws, and none runs the in-place turn
yet. (The world session runs script 17's MoveTo through its own host.)

Two things are open. First, the retail data often moves the Player between two markers at the same point with different
rotations: of the scripts CityRender plays, 20 (156, then 190), 25 (213, 220), 31 (35, 63), 32 (3, 25), 33 (5, 26) and 36
(49, 56). There the cinematic placement teleports him to the new rotation at once, where the original, unless he has moved
between the two commands, turns him 8 degrees each Update with clip 201.

Second, CityRender mirrors authored yaws: a marker of yaw t has the front (-sin t, -cos t) in the original, and a teleport
in CityRender leaves the Player facing (sin t, -cos t). objectFront follows the teleport, so the turn ends where the teleport
would, and both read the yaw through teleportedYaw: one correction there moves both.

MissionConditionStayWithin::evaluate (0x338232..0x338294) measures from the Vehicle when +0xf0 0x400 is set and getVehicle
is not NULL. MissionConditionStayBetween::evaluate (0x337dda..0x337e04) does the same without the 0x400 test. The city
frames used the player's pose for both, and that pose stays where the seat began while the car drives.
CityPlayback::missionConditionPlayer now fills both positions through retailStayWithinPlayerPosition and
retailStayBetweenPlayerPosition. They differ during the exit clip, when stopDriving 0x3047ee has cleared 0x400 and the
vehicle word is still set. RetailMissionConditions uses the StayBetween body for a bound Player as well, so the strict world
session, which also measured StayBetween from the Player himself, is corrected with it.

Tests: tests/retail_mission_wait_escape.cpp (verifyPlayerMoveTo), tests/city_collision_vehicles.cpp
(verifyPlayerScriptPosition), tests/city_collision_assets.cpp (verifyRetailScriptTransformations) and
tests/retail_mission_stay_within.cpp (verifyStayBetweenPlayer).

# OG-711: a death in the arrest scene, or an arrest in the death scene (deviation)

Script 90 is the scene after the first arrest, 91 the one after the first death: CinematicStart (15), one Dialog (56), CinematicEnd
(16), and in 90 Wait 0 (57). `GSFailure::update` 0x2e2168 starts one of them, once in a game. 92, the first failed mission, is Wait 0
alone.

`ScriptManager::update` reads the failures in one order (dead 0x4000, then the Mission's state 6, then arrested +424) and pushes one
GSFailure. A death and an arrest in the same frame therefore play the death scene only, and Respawn 0x3049e5 clears +424. The
trouble needs a second failure while the first one's script runs. That begins with the Player's respawn, some frames before
CinematicStart, when the traffic is still around him (an OG-706 soak, seed 8023, had an injected death there):

1. 90 runs, before its cinematic or in its Dialog, and the Player dies. GSFailure starts 91.
2. The next ScriptManager::update calls `rewindRunningScripts` 0x33ec05. 90 is running, so it starts over, next to 91.
3. Both reach their Dialog. A Dialog whose text is not in text slot 2 stores it (0x33ad44) and waits for the next update. Each finds
   the other's text on every update, so none of them takes the player's tap. The cinematic never ends.

The original does the same: ScriptManager::update under unicorn, with both Dialogs and a screen press on every update, stores
12384 and 12380 forever, whichever of them came first, while one Dialog alone ends on the third update. It has no rescue. `PlayerTest::applyDamage` 0x30142d tests
+382 only, the cheat option, so the Player can be hurt in the scene. `Revive::update` 0x338c41 hides the Skip button while 90 or 91
runs. What makes the case rare is CinematicStart: it despawns the cars and the police around the Player, locks the wanted level and
clears his target. He stands there with full health until the tap; a car that comes by later can still hit him.

The port ends the older scene in the update that rewinds the scripts (`olderFailureScene`, retail_mission.cpp): the one that has
run a command already, or, when neither has, 90 for a death and 91 otherwise. `s_failure` alone does not tell: GSFailure asks
`Character::isDead` 0x2f1f1d, which is also true for a dying Player (0x2000), so a mission that fails in that time starts 91 with
`s_failure` 1. The new failure's scene plays once. With only one of the scenes running nothing changes: it starts
over, as in the original, for example after a death whose own scene was seen before, or a failed mission.

Both modes run the rewind and this rule through one function, `rewindScriptsAfterFailure` (retail_mission.cpp, OG-720):
`RetailScriptManager::update` in the retail session, and `RetailScriptExecution::rewindRunningScripts` in CityRender, whose
`CityMissionHost::rewindRunningScripts` calls it for the failure scripts 90 to 92. Before OG-720 CityRender started the second
scene without a rewind, and both Dialogs stayed open for ever.

Tests: tests/retail_script_scene_end.cpp (`testFailureInAFailureScene`: both orders, one scene alone, a failed mission) and
tests/retail_mission_production.cpp (`testCityFailureInAFailureScene`: both orders, early and with the Dialog open, one scene
alone).

# OG-712: ActorGetOut (39) 'Player' on foot, and MoveTo (24) into a car on the way out (deviation)

The scripts 5 (@152), 53 (@97), 59 (@72), 62 (@151) and 64 (@146) let the Player get out of his car in a scene. In each of them a
WaitCheckpointCar (105) comes first, which ends only while the Player sits in the named car. CinematicStart (15), which sends the
police away, follows half a second to a second later (59: 0.5 s, 53: 1 s). FadeOut (42) locks the controls at once, except in 59, where
the player can still press the car button in that time. A police officer who stands at the door pulls the Player out in it
(`Character::throwOutDriver` 0x2f4d6e). None of the checkpoints asks for a wanted level of 0.

- **On foot at 39.** `PlayerTest::stopDriving` 0x304701 dereferences his NULL Character +188 (`positionInVehicle` 0x2f4a8c; unicorn
  agrees). The scripts 5, 53, 62 and 64 reach it. 59 does not: its MoveTo @66 seats him in 'aVan_00' again. The Skip button's branch
  has the same call. In the port the command does nothing for a Player who is at rest on foot (`playerStopDriving`,
  world_host_script_player.cpp), which is what `Character::getOutOfVehicle` 0x2f4ebc does for any other actor. The scene goes on:
  its next commands place the Player. With another car state (+372) and no vehicle his
  interaction with the car ends (OG-708).
- **On the way out at 24.** In 59 the exit clip can still run when MoveTo @66 comes. `ScriptManager::moveObject` 0x33f0f9 ends the
  driving of a seated Player only. It stores +188, +312 and +372 = 5, but +376 stays cleared (`stopDriving` 0x30471a), so
  `PlayerTest::getVehicle` 0x301231 answers NULL in the cutscene and `CControlManager::enterCar` dereferences it (0x32d3be). The port
  ends the exit first (finishedStopDriving), as the original does for the seated Player.

A continued game and a retried mission start the script at its first command, so they do not reach a command 39 without its checkpoint.
A car that explodes in that time kills the Player, and the failure takes over.

The other commands that need a vehicle, or an actor in one:

| Command | Uses | Without the vehicle |
| --- | --- | --- |
| 39 with an NPC | 1, 4, 37, 62, 66 | `Character::getOutOfVehicle` 0x2f4ebc returns |
| 38 ActorGetIn 'Player' | 31 (@142) | walks to the named car; a mission car is a named object, which is disabled and never destroyed |
| 37 VehicleChasePlayer | 4, 26, 57, 58, 60, 74, 76 | names actor and car; both are mission objects |
| 36 ActorLoopPath | 3, 53, 61, 73 | tests the category |
| 15, 16, 18, camera commands | all | test the Player's vehicle |
| 72 DriveWell | 2 (@71), 45 (@101, @174) | tests the vehicle |
| 86 drive badly | 0 (@113), 55 (@142) | waits (returns false) until the Player sits in a car |
| 89 WaitStolen | 27 scripts | tests the vehicle |
| 100 SpyTarget | 1, 25, 37 | reads the target only |
| 101 WaitEscape | 17, 20, 25, 26, 29, 42, 57, 72, 74, 76 | see below |

WaitEscape reads the car of an NPC who is disabled (he sits hidden in it) and dereferences NULL when he has none. Only an NPC with a
despawn flag (+4 & 0x490, `GS3DStuff::checkForDespawn` 0x2dd0c1) is disabled by distance. The scripts release (23) and disable (22)
their NPCs only behind the WaitEscape that names them (checked for all of them), so no retail script gets there. The strict error stays.

Tests: tests/world_host_script_player.cpp (`stopDrivingRows`) and tests/world_host_script_flow.cpp (moveObject in every +372).

# OG-747: the first failure while a child script waits for its own child (deviation)

Script 84 is the end of a mission's scene: the scripts 17 to 20, 27, 30 and 31 play it (1), and it plays 93 and 80 itself.
80 holds the CinematicEnd (16). While 80 runs, the mission's script and 84 both wait for a child (State 3).

`rewindRunningScripts` 0x33ec05 asks for the parent of a running script only (0x33ec94) and locks it when it has one. A waiting script is
set running without that question (0x33ec70). So a failure in this time starts 84 again on its own, next to the mission's script. On
the first death or arrest of a game GSFailure has just started the failure scene 91 or 90, too:

1. The failure scene opens its Dialog (56).
2. 84 plays 80 again. Its CinematicEnd ends the one cinematic there is, that of the failure scene.
3. `ScriptManager::update` reads the screen press in a cinematic only (0x33f584), so the Dialog never gets a tap. The text stays on
   the screen until the next mission starts and freezes the other scripts. The player can move.

The original does this: its ScriptManager::update with the real rewind, Script::execute and executeCommand under unicorn still has the
Dialog open after 3000 updates with a tap on every 30th, for a death and for an arrest. The failure scene beside the mission's script
alone ends at the first tap (`build/reviews/OG-748/arm/og747_oracle.py` and `.txt`).

The port locks the waiting scripts that have a parent after the rewind, but only while 90 or 91 runs (`waitingChildScripts` in
`rewindScriptsAfterFailure`, retail_mission.cpp). The rewind has undone what they did, and the mission's script starts over and plays
them again when it gets there. Without a failure scene nothing changes: 84 plays to its end on its own, as in the original.

Tests: tests/retail_script_scene_end.cpp (`testFailureWhileAChildWaits`: death, arrest, and a failure without a scene).

# OG-757: loading, drawing and saving, and what the ScriptManager keeps over the quit to the main menu

The 194 calls of ScriptManager's loading, drawing and saving that OG-748 had not compared are compared
(`port/build/reviews/OG-757/calls.tsv`, one result per call). One was different.

The original's ScriptManager lives as long as the application. `ScriptManager::unload` 0x33fcb0, which the quit to the main
menu runs, deletes the scripts, the Race and the Mission, but not the Revive (+0x40), the intro AnimObject (+0x28), the time
of the car's name (+0x50), the time of the achievement widget (+0x68) or the animations of the cinematic bars (+0x54, +0x58,
which an open or skipped Dialog low on the screen leaves at those of the high bars). So the next game's `ScriptManager::update` goes on with a police or hospital bill that was counting
down at the quit, and `Revive::update` 0x338c41 takes the weapons and the armour at its end. The port rebuilt them with each
world session, so a player who quit during the bill of an arrest and continued kept the weapons. The achievement widget
belongs to the MenuManager, which lives on too: without +0x68 nothing would hide a widget that was on screen at the quit.

`RetailScriptManagerKept` (world_host_script_manager.h) is the application's copy: `RetailWorldSession::unloadScriptManager`
fills it and the next session's constructor takes it. `world_host_mission_flow_test` compares the bill's course with a quit
at several frames against the course without one, and `world_host_script_manager_test` quits a loaded session and checks all
of them in the next one.

It does not matter how the next game starts. `loadScript` 0x33ef8d, `loadGame` 0x33ef25, `resetGame` 0x33ed95 and `loadMissions`
0x33e91d write only +0, +4, +8, +0x3c, +0x44 and +0x5c, so in the original too a bill goes on in a new game and after another
save is loaded. The kept objects hold numbers only; none of them points into the world that is gone.

| Member | After `unload` 0x33fcb0 | Port |
| --- | --- | --- |
| +0 scripts, +8 count, +0x3c Mission, +0x44 Race | deleted, 0 | gone with the session |
| +4 capacity, +0x5c started scripts | kept, but `loadScript` writes them before anything reads them | new |
| +0xc | never read | none |
| +0x10 cinematic state, +0x14 skipped blocking commands, +0x4c paused, +0x4d cutscene skipped, +0x48 skip button's visibility | kept; the in-game menu that quits cannot be opened in a cinematic, a fade or a failure, and the quit runs `endCutscene`, so they have their first values | new, first values |
| +0x18 screen pressed | kept, but written before it is read | new |
| +0x1c, +0x20, +0x24 sprites | kept | loaded again, same files |
| +0x28 intro AnimObject, +0x40 Revive, +0x50, +0x54, +0x58, +0x68 | kept | carried over |
| +0x2c, +0x30, +0x34, +0x38 AnimObjects | animation -1 | new, animation -1 |
| +0x4e tutorials | kept | the application's word |
| +0x60, +0x64 | kept | **not carried over**, see below |

A car's name that is on screen at the quit leaves +0x50 above 0 with animation -1. `update` counts it only while the animation
runs, so the weapon tutorial waits until the player has driven again. That is the original's behaviour.

Two more words survive in the original and are not carried over: `taggedCount` (+0x60) and the saved objective text (+0x64).
A quit during a "kill the marked targets" mission leaves the count of the targets that were still alive. The next mission of
that kind then adds its own and cannot end until a script with actions is rewound, which sets the count to 0. The port starts
both words fresh, which is a deviation.
