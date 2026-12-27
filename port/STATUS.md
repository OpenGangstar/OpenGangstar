# State of the Windows port

This document says what works, how it was checked, and what is open. It describes the present state only.
[README.md](README.md) says how to build and run the program.

Status words:

- **Implemented**: the code runs in the game.
- **Partial**: a named part is missing or differs.
- **Validated**: something named here checked it. A unit test, a run of the real program and a comparison with the
  original code are different things, so each statement says which one it means.
- **Not checked**: nobody and nothing has tried it.

## The program

`gangstar-wch.exe` is a native Windows x86-64 program. It draws with Vulkan and needs the player's own data files of
Gangstar: West Coast Hustle for Android. It contains one game: the original start, menus, world load, city, missions
and saves. The original game logic was written again in C++ from the Android library `libsanangeles.so`. No ARM code
runs.

By the inventory of the code (HOST_INVENTORY.md), the game calls no function that is missing. Some input that the
original cannot handle, such as damaged data, stops the program with a message. **Nobody has played it through.** Read "Not checked" below
before you rely on it.

## Implemented

| Part | State | Described in |
| --- | --- | --- |
| Start: logo, intro movie, splash, main menu. The intro can be skipped after 7 seconds | Implemented | README.md, STATE_MACHINE.md, GAMESWF.md, MENUS.md |
| Menus from `newmenu.swf`, six languages | Implemented. Text pixels differ (see "Deviations") | MENUS.md, TEXT.md, GAMESWF.md |
| World load in the original's steps, unload, quit to the menu, second load | Implemented | WORLD_LOAD.md |
| Order of one frame: objects, player, physics, vehicles, scripts, camera, wanted level, visibility | Implemented | STATE_MACHINE.md, WORLD_UPDATE.md |
| Player, people, police, their AI | Implemented | PLAYER.md, CHARACTER.md, NPC.md, AI.md, WANTED.md |
| Weapons, fighting, aim, lock, explosions | Implemented | COMBAT.md, WEAPON.md, LOCK.md |
| Cars: physics, damage, doors, lights, traffic | Implemented. A damaged car is drawn with the damaged texture (OG-536) | VEHICLE.md, DEFORMATION.md |
| Collisions with Box2D 2.0.1, ground height, jumps | Implemented | PHYSICS_DEPENDENCY.md, HEIGHT_SEARCH.md, CONTACT_LISTENER.md, JUMP_PHYSICS.md |
| Scripts and missions, failure, retry, side missions as far as the original starts them | Implemented | SCRIPT_VM.md, MISSIONS.md, SIDE_MISSIONS.md |
| Cameras | Implemented | CAMERA.md |
| City, characters, cars, sky, fog, particles, shadows | Implemented, some material parts open | SCENE_MANAGER.md, VISIBILITY.md, MATERIAL_MODES.md, TEXTURES.md, PARTICLES.md |
| HUD and minimap, for the city and the prison | Implemented | HUD.md, MINIMAP.md |
| Touch by mouse, keyboard, XInput gamepad | Implemented. The gamepad was only simulated | CONTROLS.md |
| Saves, options, achievements | Implemented | SAVES.md |
| Loss of the Vulkan device, window changes, pause when the window loses focus | Implemented. Only injected or sent as messages | VULKAN_RECOVERY.md, CONTROLS.md |

### Audio

Implemented: sound effects, dialogue, engine sounds for every car type, the radio with its stations, songs and
advertisements, menu music, volumes, and the pause of the sound. AUDIO.md describes it. The original gives no sound a
position in the room, and neither does the port. Without a sound device the game goes on in silence, and the sound comes
back with a device (AUDIO.md, "A missing or lost sound device"). All sound files of the game are Ogg Vorbis, so the original's WAV and
MS-ADPCM decoders are not ported. The tests compare the calls with the original and the samples with the decoded
files. No one has listened to the result.

## Partial

- **The original's code as a whole.** ORIGINAL_COVERAGE.md lists each of the 17,075 functions of the original library.
  In the game's own parts (cars, characters, AI, missions, camera, weapons, world) about 88 to 95 percent of the code
  bytes have evidence of a port. Libraries are replaced by the same or an equal library, and large parts of the engine
  are unused by the game. The list says that a function was ported, not that the game reaches it.
- **Menu glue.** The state objects of the menus are ported. The movie player itself is a pinned GameSWF, not the
  original's changed copy. The filter pass for glyphs is not ported, and its effect on the text was not measured
  (GAMESWF.md).
- **Not ported, because the game's data or play cannot reach it:** particle forces (`p_sand_00`, `p_sand_01`), drawing
  of light nodes, particle rotation tracks (PSpin), moving texture coordinates, animated image lists, the car
  factory's `constructNode`, decoders for WAV and MS-ADPCM. Each stops with a message that names the original
  function.
- **Development keys** of the original (spawn, cash, tuning) are not ported. The program does not pass them on, so they do
  nothing (CONTROLS.md).

## Validated, and by what

Tests that need the game's files or a graphics card are skipped where these are absent.

| Check | What it shows | What it does not show |
| --- | --- | --- |
| Unit tests (`ctest`) | Single functions. Many compare with values recorded from the original's ARM code in an emulator, often bit for bit | That the functions work together |
| `*_assets` tests | All supplied data files of a kind load and give the expected values | Other releases of the game |
| `retail_session_*` tests | The real program loads the world and plays recorded inputs: driving with radio, aiming, prison, keys, continue, damaged save, mission start, pause, quit to the menu and a second start, a car that is shot to a wreck, two achievements with their messages | Free play |
| `startup_input`, `startup_input_game` | The rules of the start, and the intro skipped in the real program by window messages | A person at the keyboard |
| `sound_device_loss`, `sound_device_loss_session` | The game goes on when the calls of the sound device fail, and the sound returns at its place | A real device that is unplugged, or a change of the default device |
| `retail_session_script_*` tests | Eleven cases of the script check: scripts 1, 17, 18, 33 and 74, with a lost race, arrests, a death, a crew that leaves its car, a car out of the traffic and a run out of time | See the next row |
| Script check over all scripts (MISSIONS.md, "OG-748") | All 106 scripts and 15 special cases gave the expected end in the real program. Scripts that wait for nothing are only checked to start | The check helps itself: it writes the save, moves the player to the markers, takes the targets' health, and refills the health of the player and of the people and cars that a mission protects. So it does not show that a player can finish the missions |
| `vulkan_validation_*`, `vulkan_recovery_*` | No errors from the Vulkan validation layer. The program goes on after an injected loss of swapchain, surface or device | A real restart of the driver |
| Host inventory (HOST_INVENTORY.md) | By its rules, no function that the session calls is an open stop | It reads the code and does not run it. Many stops for damaged data were judged file by file, not one by one |

`ctest --test-dir port/build/x64 -C Release -N` lists the tests of a build. The last full runs recorded in the reviews are 329 of
329 in Release (OG-760) and 329 of 329 in Debug (OG-763). Each was made on the tree of its own ticket. A run of the tree with
all of them together is not recorded here. The pixel tolerance of the 2D layers was measured on one graphics card (NVIDIA
RTX 5070).

Pictures: the 2D layers were compared with a reference drawn by the CPU. Draw lists, materials and matrices were
compared with the original code. **No picture was compared with a picture from a phone.**

Physics: a car's collision damage equals the original's in 640 recorded contacts (VEHICLE.md, "What a collision costs
a car (OG-756)"). 194 calls of the script manager were compared with the original (OG-757).

The scripts that ran the original code (`ogNNN_*.py`) and their logs lie in `port/build/reviews`. That folder is local
and not in the repository. A few early scripts were not kept there. The recorded values are in `port/tests/*.inc`.

## Open

1. **No play through the missions.** Difficulty, the state that one mission leaves for the next, and the ways between
   the markers are not checked. In scripts 1, 55 and 57 the automated run did not reach one marker by keys, because it
   steers in straight lines and got stuck at walls.
2. **Stops where the original would go on.** The port stops with a message in some states that the original would survive or
   read through: a camera object or the nearest shop that was destroyed while it is in use, a hit on a body without an owner, a
   spawn pool that is too small, and a missing current mission while the screen is drawn. They are named faults in world_host_camera.cpp,
   world_host_kinds.cpp, retail_raycast.cpp, retail_spawn_point.cpp and retail_script_manager_draw.cpp. No run met one, and nobody has
   proved that play cannot (review of OG-760). The stops that play could reach are gone (NPC.md, "OG-760").
3. **Texture numbers of a second session in one process.** The port keeps the order of the first session, the original
   numbers those textures again that it released (HUD.md, "OG-585"; TEXTURES.md, "OG-598"). The numbers decide the order of
   otherwise equal draws.
4. **Draws with a second texture or a texture matrix.** Their pixels are tested on the GPU, but no run of the game
   reached them.
5. **A damaged car that is repaired, or that goes back to the pool,** is in no picture check. The check with
   `--car-damage-smoke-test` ends with the wreck.

## Known defects

- Some cutscene clips whose names in the scripts differ in upper and lower case from the names in the animation file
  do not play, as in the original (AI.md).
- After a failure scene that seats the player in a car, he drives with the camera for walking until he gets out, as in
  the original.
- 111 texture names in the 3D files have no file in the supplied data. The part is drawn without that texture. The log
  of a real phone reports missing files too (MISSING_ASSETS.md).

## Deviations from the original

Each has its reason in the named document.

- **Dead ends that the original has.** The port ends them: a player killed on the way into a car (PLAYER.md, OG-700),
  controls that stay locked after a hit (PLAYER.md, OG-701), a lock without a target (PLAYER.md and LOCK.md, OG-706), a turn that
  ends a scripted walk (PLAYER.md, OG-721), a man who does not come to his marker (AI.md, OG-716), an order to run for a
  man who is down (AI.md, OG-743), a man in the way of a scripted walk (AI.md, OG-742), a second failure during a failure scene
  (SCRIPT_VM.md, OG-711 and OG-747), getting out on foot (SCRIPT_VM.md, OG-712), a checkpoint reached while getting into a
  car (SCRIPT_VM.md, OG-708), a caption closed while the pause menu opens (STATE_MACHINE.md, OG-750), and a rented car
  that is gone but still on the minimap (MENUS.md, OG-692).
- **Crashes of the original.** The port avoids them: a driver who has left his car (VEHICLE.md, OG-710), a police car
  whose pursuit is called off (AI.md, OG-726), more than 200 pending detaches (AI.md, OG-678), a stale driver (AI.md, OG-693), a
  camera that holds an earlier car (CAMERA.md, OG-751), and a rocket made during a physics step (HEIGHT_SEARCH.md, OG-738).
- **Memory that is not its own or was never written.** At six places the original reads or writes past its arrays, among them a
  car that starts its random way off the road and more than 50 objects with physics at once. The port goes on with a
  defined result and writes one line "Deviation (reported once)" (NPC.md, "OG-760"). Two timers that the original never
  sets start at -5000: a dead man (NPC.md, OG-663) and a wreck (VEHICLE.md, OG-536) lie for 5 seconds before they fade.
- **Lifetime.** The player is deleted later than in the original during an unload (VEHICLE.md, "Deviations
  (OG-486)"). Lists that grow for ever are emptied each frame (SCENE_MANAGER.md, OG-743). The weapon manager and the
  achievements belong to the session, not to the application (WORLD_LOAD.md). After a quit to the menu the count of marked
  targets and the saved objective text start fresh (SCRIPT_VM.md, OG-757). An extension of a scene pool is checked (SCENE_POOL.md).
  The loading words live in the owner, and the view box is computed when it is read (STATE_MACHINE.md).
- **Text.** Windows (GDI) draws the glyphs of the game's own font, the original uses FreeType. Pixels and widths can
  differ a little (HUD.md, "Limitations"). Five Japanese characters that the game's font lacks come from Unifont
  (GAMESWF.md).
- **Damaged files.** Where the original reads outside its buffers, the port refuses the file (IMAGE_FORMATS.md,
  SAVES.md).
- **Windows.** The menus have a focus for keyboard and gamepad (CONTROLS.md), and keys answer the bribe dialog (WANTED.md,
  OG-596). The skip button of the intro is drawn by the port, its size is assumed, and Esc or B only hides it
  (STATE_MACHINE.md, OG-763). A lost sound device gives silence (AUDIO.md, OG-762). The game pauses when the window loses
  focus. Textures keep their filter after a pause, where the original loads them again unfiltered (TEXTURES.md). An
  error goes to stderr, a log file and a dialog (README.md).

## Limits of compatibility

- Windows x86-64 only, with a 64-bit Vulkan driver and Media Foundation.
- One set of data was used: the Android release whose library has the SHA-256
  `b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`. Data of other releases was not tried.
- The game is saved in `Gangstar2.sav` in the original's format, the options in `Gangstar2.preferences`. An
  `OpenGangstar.sav` of older versions of the port is neither read nor changed.
- `sin`, `cos` and the like come from the Windows runtime. Their last bit can differ from the phone's.

## Not checked

- a play through the missions, or any longer play by a person;
- a start by hand from the intro through the menu into a new game on the present program;
- a real gamepad;
- the sound, by ear;
- a real sound device that is unplugged or exchanged;
- a damaged car, an achievement's message and the skipped intro, by eye in a played game;
- a real minimised window, locked screen, sleep or sign-out (the tests only send the messages);
- a real restart of the graphics driver;
- any other graphics card or computer;
- a comparison with a real phone, in picture, sound or speed.

## Commands

From the root of the repository, after a build:

```powershell
ctest --test-dir port/build/x64 -C Release --output-on-failure
```

Check all data files with the readers of the game. The audit reports names without a file and returns an error status
because the supplied data has such names:

```powershell
& .\port\build\x64\Release\retail_asset_audit.exe 'C:\path\to\gameloft\games\gangstar'
```

List the files of a data folder or ZIP by their real format:

```powershell
python -I port/asset_inventory.py 'C:\path\to\data.zip'
```

Check a save file without playing it. Put its `Achievements.gmap` beside it to check the achievements too:

```powershell
& .\port\build\x64\Release\retail_save_test.exe 'C:\path\to\Gangstar2.sav'
```
