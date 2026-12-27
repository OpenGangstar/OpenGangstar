# Saves (OG-127)

`retail_save.*` is the single save implementation. It ports the original
`SaveGame` (LoadAndApply 0x34425d, SampleAndSave 0x344821), `Persistence`
(PeekBlock 0x343309, ReadBlock 0x343559, SeekBlock 0x34365d, WriteBlock
0x3434ed and the Block writers) and `Preferences` (SampleAndSave 0x3438e5,
LoadAndApply 0x343a39, GetOrientation 0x343835). The byte codec (`decodeRetailSave`, `encodeRetailSave`) and the
achievement restore use the same block writer and the same LoadAndApply dispatch.
The game writes two files into its save directory, as the original does: `Gangstar2.sav` (the game) and
`Gangstar2.preferences` (the options). Earlier versions of the port wrote `OpenGangstar.sav`. The game no longer
reads, changes or deletes that file.

## File format

Both files are a sequence of little-endian blocks:

| Field   | Size | Meaning                        |
|---------|------|--------------------------------|
| id      | 4    | block ID (int32)               |
| size    | 4    | `Block::Size() - 8` (payload)  |
| payload | size | fields of the block class      |

Block classes and their `Size()`:

| Class         | Size | Payload                                    |
|---------------|------|--------------------------------------------|
| BlockInt      | 12   | value                                      |
| BlockIntPair  | 16   | first, second                              |
| BlockString   | 12+n | length n, n bytes (no terminator)          |
| BlockV3D      | 20   | x, y, z (float bits)                       |
| BlockAmmo     | 20   | type, context, count                       |
| BlockWeapon   | 25   | weapon ID, clipSize, clip, context, locked (1 byte) |

The reader picks the block class from the ID, never from the size field.
`ReadBlock` succeeds when the bytes consumed equal `Size()`. A short read at
the end of the file advances to the end and fails.

### Gangstar2.sav (SaveGame)

`SampleAndSave` writes the blocks in this order. Nothing is written when
`GSLoading::isGameLoaded` is false.

| ID | Class    | Written by SampleAndSave                                      | Applied by LoadAndApply                            |
|----|----------|---------------------------------------------------------------|----------------------------------------------------|
| -1 | Int      | version 0x30500                                               | read only                                          |
| 15 | IntPair  | (script ID, Script +0x38 context) for each root script whose state is not 0 | findScript, then setState(2, context) |
| 1  | Int      | cash (PlayerTest +0x1a4)                                      | setCash                                            |
| 3  | Ammo     | 7 types for context 0, then ...                               | WeaponManager::setAmmo(type, count, context)       |
| 2  | Weapon   | ... 10 weapons for context 0 ...                              | getWeaponInList, setClip, setClipSize, unlock if not locked |
| 17 | IntPair  | ... (context, armor +0x1fc[context]); repeated for context 1  | armor of the **current** context = min(second, 200) |
| 4  | V3D      | player position                                               | SetPosition, then Respawn                          |
| 6  | Int      | Checkpoint::s_bTutoCallContact                                | flag = value > 0                                   |
| 7  | Int      | WantedLevelManager::s_bTutoWantedLevel                        | flag = value > 0                                   |
| 8  | IntPair  | (stat ID, value) for every stat                               | s_stats[id].value, updateStat (also in the menus)  |
| 9  | Int      | GSFailure::s_bCutsceneDie                                     | flag = value > 0                                   |
| 10 | Int      | GSFailure::s_bCutsceneBusted                                  | flag = value > 0                                   |
| 11 | Int      | GSFailure::s_bCutsceneMissionFailed                           | flag = value > 0                                   |
| 12 | Int      | player context (+0x1ac)                                       | switchContext(value, false)                        |
| 13 | Int      | getWeaponLimitedTo(-1)                                        | limitToWeapon(value, -1)                           |
| 14 | Int      | PlayerTest +0x17f byte                                        | +0x17f = 1, whatever the value                     |
| 16 | Int      | ID of each completed achievement (flags bit 1)                | completeAchievement (also in the menus)            |
| 18 | Int      | CControlManager::s_cameraTutorial                             | flag = value > 0                                   |
| 19 | Int      | CControlManager::s_sniperTutorial                             | flag = value > 0                                   |
| 0  | Int      | never written                                                 | findScript, then setState(2, -1)                   |
| 5  | String   | never written                                                 | read only                                          |

Except for 8 and 16, LoadAndApply applies a block only when a game is
loaded. When a game is loaded it first calls `ScriptManager::resetGame(true, -1)`
(ported in OG-171, SCRIPT_VM.md "resetGame and loadGame": `ScriptManager::loadGame` runs
`retailLoadAndApply` with that call routed to the ported resetGame) and `WeaponManager::lockAllWeapons`. After the blocks it pops every new completed
achievement, so restoring achievements shows no notifications. An empty file
returns false and applies nothing.

There is no garage, vehicle, radio or wanted-level block. `SampleObject` (called
for both GameObjectManager lists) writes nothing, and the wanted-level block (7)
stores only the tutorial flag. Weapons, ammo and the weapon limit are in blocks
2, 3 and 13.

The original's own losses, reproduced:

- Block 12 comes after both block 17 pairs. Both armor values load into the
  context that is current after the reset, so context 0 ends with the
  context-1 armor and context 1 keeps its value.
- Block 14 sets the flag whatever value was saved.
- Block 15's context and block 2's clip values pass through unchecked.

### Gangstar2.preferences (Preferences)

| ID | Written                                            | Applied                                               |
|----|----------------------------------------------------|-------------------------------------------------------|
| -1 | 0x30500                                            | read only                                             |
| 0  | CHudManager +0x18 (steering mode)                  | setSteeringMode                                       |
| 1  | CHudManager +0x1c (throttle mode)                  | setThrottleMode, then falls into case 2 (reads the next block as a language pack whatever the throttle read returned) |
| 2  | StringManager +0x04 (language pack)                | loadPack, switchPack, enableAsianFont(pack == 5), preloadGlyphs(true) |
| 3  | ScriptManager +0x4e byte                           | +0x4e = value != 0                                    |
| 4  | (int)(100.0f * SoundManager +0x60), truncated      | setSfxVolume((float)((double)(float)v * 0.01))        |
| 5  | (int)(100.0f * SoundManager +0x5c), truncated      | setMusicVolume (same conversion)                      |
| 6  | OptionGameSettings::GetOrientation                 | SetOrientation                                        |

`GetOrientation(file)` does eight BlockInt reads whatever they return and
returns the value of the first one whose ID is 6. A short read zero-fills its
ID and value, so a trailing `06 00` returns 0. It returns -1 for an empty
file or when none of the eight reads has ID 6.

The Windows readers `readRetailAudioPreferences` (blocks 4 / 5, for the bus
volumes the SoundManager starts with) and
`readRetailLanguagePreference` (block 2, read by main.cpp before
Application::Init) read single values early. `sampleAndSaveRetailPreferences` over
the application's `RetailWorldPreferences` is the only writer, reached from
Widgets::Volumes::OnEvent and Widgets::Language::OnEvent.

**Open failure (OG-398).** Preferences::SampleAndSave 0x3438e5 opens
`FileStream(filename, write)` 0x3438fa and, when `IsValid` is false, returns
without sampling or writing: the menu carries on and the previous file stays.
`sampleAndSaveRetailPreferences` and `sampleAndSaveRetailGame` publish through
`ResourceFileSystem::replaceSaveFile`, which throws when the save directory
cannot take the file. They catch that and go on as the original does, and the
previous file stays in place. The log names the file and the reason once
(`retailReportDeviation`; NPC.md "OG-760", OG-765).

### Saved options at startup (OG-647)

**Order.** `Application::Init` builds CHudManager (0x2d56c8), ScriptManager and
MenuManager, then calls `Preferences::LoadAndApply` 0x343a39 at 0x2d5732. The port
applies the same blocks in three places, because it needs the language before
those objects exist:

1. main.cpp reads block 2 and creates the StringManager with that pack
   (`--language` replaces it);
2. `MenuRuntime`'s constructor runs block 2's font and glyph calls and reports a
   damaged file (MENUS.md "OG-640");
3. `RetailApplication::loadPreferences` applies blocks 0, 1, 3, 4, 5 and 6 to the
   application's own objects, right after the menu is bound.

**Defaults**, kept when a block is not applied: steering 0x800000 (the
accelerometer), throttle 0x30004 (the pedals), tutorials on, volumes 1.0, the
device's language.

The game uses the application's one CHudManager. The routing pass and the drawing cover every
layout of `CDrivingHud::show` 0x3230ad, because a saved mode other than the default
hides the pedals (+0x3c / +0x40) and the exit and attack buttons (+0x60 / +0x64) and shows other ones.
E, F and the gamepad press the exit and attack buttons of the layout that is shown.

**Damaged files.** `loadRetailPreferences` reports each kind; the blocks before the
damage are applied and the others keep their defaults.

| File | Original | Port |
|------|----------|------|
| missing | returns 0 | the same, no report |
| empty (`Size()` <= 0, 0x343aa0) | returns 0 | the same, reported |
| cut inside a block | returns 0, earlier blocks kept | the same, reported |
| cut inside a block header | returns 1, earlier blocks kept | the same, reported |
| block ID outside -1..6 | loops forever at 0x343b50 | stops there, reported, as a false return |

Because case 1 falls into case 2, the block after the throttle is read as the
language whatever its ID is. A file that ends with block 1 is therefore "cut".

Loading never changes the file. The damaged file stays until the next
`Preferences::SampleAndSave` 0x3438e5 replaces it with the values in force: a change
of a volume, the language, a control or a game setting, or leaving the game
settings page. Options that were lost to the damage are then saved as defaults.

**A mode outside the Controls page's tables.** Going back to the accelerometer makes
`CHudManager::setSteeringMode` store throttle 0x400008, which is saved but is not
in `s_choiceThrottles`. After a restart `Widgets::Controls::UpdateLocalization`
0x2ee6ec finds no entry and reads the text ID before the table: 0x1018 for the
throttle, 0x74 for the steering. The port shows the same strings.

**Tutorials seen once** are not options. They are statics saved in `Gangstar2.sav`
(blocks 6, 7, 18 and 19). A New Game clears them, as `resetGame` does. A tutorial seen after the last save comes
back after a restart, as in the original.

Tests: `verifyPreferencesLoad` (tests/retail_save.cpp) for every block and kind of
damage, tests/retail_application.cpp for a save and restart over the application's
objects, tests/menu_runtime_fx.cpp for the Controls page, and
`--saved-options-smoke-test` (ctest `saved_options_session` and `saved_options_drive`) for a start of the game with saved options.

## API

- `retailSampleAndSave(RetailSaveSource&)`: the file bytes, or `nullopt`
  when no game is loaded.
- `retailLoadAndApply(bytes, RetailSaveTarget&)`: applies an opened file.
- `sampleAndSaveRetailGame(files, source)` and `loadAndApplyRetailGame(files, target)`:
  the same through `Gangstar2.sav` in the `ResourceFileSystem` save directory.
  `replaceSaveFile` publishes the write atomically. The retail data directory
  is never written.
- `RetailPersistenceReader` (`peekBlock`, `readBlock`, `seekBlock`) and
  `writeRetailBlock`: Persistence itself.
- `applyRetailSaveBlocks(blocks, target)`: the same dispatch over decoded
  blocks. `restoreRetailSavedState` and
  `RetailAchievementState::restore` (the main-menu path, with
  `gameLoaded() == false`) use it.
- `retailPreferencesSampleAndSave`, `retailPreferencesLoadAndApply`,
  `retailPreferencesOrientation`.
- `sampleAndSaveRetailPreferences(files, source)` (OG-395): writes
  `retailPreferencesSampleAndSave(source)` to `Gangstar2.preferences` in the
  save directory with `ResourceFileSystem::replaceSaveFile`. The original
  opens the FileStream before sampling; the port samples first so a throwing
  source leaves the previous file in place. Its production source is
  `RetailApplication::preferences()` (a `RetailWorldPreferences`), reached from
  Widgets::Volumes::OnEvent through `MenuRuntime::bindPreferences`.

`RetailSaveSource` and `RetailSaveTarget` list the original callees in order
of first use, each with its address. State with no native owner goes through
them explicitly: weapons, ammo and the weapon limit (the combat task),
script state, player position, context and armor, and the tutorial flags.
Nothing is dropped. `RetailSavedStateTarget` is the target into
`RetailSavedState`.

## Continue (OG-183)

### The original flow

1. `Menus::MainMenu::Notify` 0x2ea478: `Widgets::MainMenu::GetPressedButton`
   0x2ec011 returns 0 (Continue). The handler stores 1 in MainMenu +0x68
   (`strb` 0x2ea4ee) and starts the load, `StateMachine::switchState<GSLoading>`
   0x2e7479. Continue is enabled only when `FileStream::Exist` 0x34edd9 of
   `SaveGame::GetDefaultFilename()` 0x343f65 (`Gangstar2.sav`) is true.
2. `GS3DStuff::load` steps 0 to 10 build the world. Step 9 constructs the
   Player (`PlayerTest::PlayerTest` 0x303701, called at 0x2e022a).
3. Step 11 calls `GSLoading::setGameLoaded(true)` 0x2e2b2d (at 0x2e02fc) and
   `ScriptManager::loadMissions` 0x33e91d (at 0x2e0314). It reads
   `MenuManager::getState("MainMenu")` and `MainMenu::GameContinue` 0x2e738d
   (the +0x68 byte, at 0x2e0324), then calls
   `ScriptManager::loadScript(path, continuing)` 0x33ef8d (at 0x2e0330).
4. `loadScript` builds the Script table. It sets +0x5c to 0, runs the opcode-4
   `Script::setState(2)` loop and calls `addScript`, then
   `loadGame(!continuing)` (at 0x33f090).
5. `ScriptManager::loadGame(false)` 0x33ef25:
   - `PlayerTest +4` vt+0x8c `setAnimation("move_idle", 1, false, false, false)`.
   - `SaveGame::SaveGame` 0x343ff1, then
     `LoadAndApply(GetDefaultFilename())` 0x34425d (at 0x33ef62).
   - When LoadAndApply returns false (no file, an empty file, or a short
     block), it calls `getInstance()->resetGame(false, -1)` 0x33ed95 (at
     0x33ef74), which is a New Game.
   - `~SaveGame` 0x343fd1 at the end.
6. `SaveGame::LoadAndApply`: the game is loaded, so it first calls
   `ScriptManager::getInstance()->resetGame(true, -1)` and
   `WeaponManager::lockAllWeapons` 0x3319a1. The reset leaves every script
   locked and starts none. It then applies the blocks in file order, using
   the table above. The checkpoint writes -1, then 0 or 15 (the scripts,
   which `findScript` 0x33d021 bounds by +8 and `Script::setState(2,
   context)` 0x33922d restarts, reading the player context current at that
   block), then 1, 3, 2, 12, 17, 4 (`SetPosition` and `Respawn` 0x3049e5),
   6, 7, 8, 9, 10, 11, 13, 14, 16, 18 and 19. Finally it pops the new
   completed achievements.
7. Steps 12 and 13 follow (the BulletTraceManager, TrailMgr, fog, sound
   buffers and controls). The restored scripts first run at the first
   `GS3DStuff::update` (`ScriptManager::update` 0x33f511).

The save is applied inside the world load, after the Player and the level
objects exist and before the first update.

### The port

There is one implementation of loadGame, resetGame and LoadAndApply:
`retailScriptManagerLoadGame`, `retailScriptManagerResetGame` and
`retailLoadAndApply`.

`RetailSessionHost::loadScript` calls `loadGame(!mainMenuGameContinue())` over the
session's ScriptManager and the `RetailWorldScriptGame` world. That world's
`loadAndApplySave` reads `Gangstar2.sav` in the save directory.

`MenuRuntime` answers `FileStream::Exist` 0x34edd9 from `Gangstar2.sav` alone, as the
original does, and restores the menu achievements from it. The session writes that file
itself (Mission::start's SampleAndSave, world_host_mission.cpp, and
ScriptManager::saveGame).

### Continue follow-ups (OG-474)

**When LoadAndApply returns false.** `SaveGame::LoadAndApply` 0x34425d
(llvm-objdump `--mcpu=arm1136jf-s`):

- `FileStream(name, 1)` 0x344274, then `IsValid` 0x34427c: no file returns
  false (0x344284, r4 = 0).
- `FileStream::Size` 0x3442cc `<= 0` (`bgt`, else 0x34471c r4 = 0): an
  empty file returns false, before resetGame and lockAllWeapons.
- The block loop: r5 = 1 (0x3442f0), `Persistence::PeekBlock` 0x3442fa; a
  failed peek (fewer than 8 bytes left) ends the loop with r5 still 1, so the
  result is true. An id outside -1..19 (`cmp r3, #0x14; bhi` 0x344308) goes
  back to the peek without reading: the original never terminates (the port
  throws `RetailSaveError`). Otherwise `Persistence::ReadBlock`, whose result
  is r5; a short read (0x34432a `cmp r0, #0`) ends the loop with false.
- No header or version check: block -1 is read and not applied, and the
  payload size word is read and never compared (ReadBlock reads by the block
  type).

So the New Game fallback (`ScriptManager::loadGame` 0x33ef25:
`cmp r0, #0; bne` past `resetGame(false, -1)` at 0x33ef74) runs for no file,
an empty file, or a last block whose 8-byte header is whole and whose
payload is cut. A file cut inside the last header, a trailing partial
header, another version word, no version block, or a size word that
disagrees with the type all load, with the blocks read before.

**Continue smoke.** `--continue-smoke-test`
continues over a real `Gangstar2.sav`: the one the session wrote itself in
an earlier `--opening-smoke-test` run into a fresh
directory (the `--save-dir` must hold that file and the smoke marker below alone), or a copy of the
game data's shipped save in a fresh, empty directory. It presses Continue
through the menu and runs the session to GS3DStuff::load step 12. Then
ScriptManager +0x5c must be 0 (LoadAndApply's resetGame(true, -1); a New
Game would count the automatic scripts), the saved scripts must run, the
wanted level must be 0, and `retailSampleAndSave` over the session's
`RetailWorldSave` must give back the loaded file except for LoadAndApply's
own changes: block 4 respawned to the nearest Respawn object
(PlayerTest::Respawn, OG-468) and block 14 set to 1 (`movs r2, #1; strb` at
0x344442, whatever the saved value). The run writes nothing to the save directory.
What the camera sees at each of the eight Respawn objects is in CAMERA.md
(OG-754).

The in-process Continue, quit and Continue is `--quit-to-menu-smoke-test`.

### Save and menu follow-ups (OG-476)

**Quit to the main menu.** Menus::Map::Update 0x2ebb31,
the confirmed quit branch (the in-game menu's Quit button sets +0x68 = 1 in
Menus::Map::Notify 0x2e78ad, Confirm pushes "Confirm"):

- 0x2ebb96..0x2ebba4 `getMission()->getState() != 4` (no mission running),
  then 0x2ebbaa..0x2ebbbc `SaveGame` ctor, `SampleAndSave(GetDefaultFilename)`
  0x344821, dtor.
- 0x2ebbc8 `PlayerTest::switchContext(0, false)`.
- 0x2ebbd6..0x2ebbf0 `MenuManager::setText(0..16, -1, 0)`.
- 0x2ebbf6 `enableAnims(false)` (`strb r1, [r0, #0x199]`), 0x2ebbfe
  `popAll(false)`.
- 0x2ebc04..0x2ebc1c `StateMachine::popState` while the stack is not empty.
- 0x2ebc26 `SoundManager::endCutscene`, 0x2ebc2a `GS3DStuff::unload`
  0x2de919, 0x2ebc2e..0x2ebc36 `switchState<GSMainMenu>` 0x2e3771 (reached
  through the GOT, 0x4b4648).

GS3DStuff::unload's application-owner steps: 0x2de968..0x2de974 the
CHudManager +0x88 MiniMap's `deregisterAllForMapTracking` 0x329565,
0x2de97c `CHudManager::init` 0x3235a5 (+0xcc = NULL, activeHud = the walking
HUD; it does not hide the HUD), `GSLoading::setGameLoaded` 0x2deaba,
`SoundManager::clear` / `init` 0x2deb02 / 0x2deb08. GSMainMenu::ctor
0x2e2ff5: `TouchScreenBase::clear`, `SaveGame::LoadAndApply` 0x2e3014 (game
not loaded: blocks 8 / 16 only), `push("MainMenu", true)`,
`startSoundThread`. GSMainMenu::update 0x2e2fa9 enables the anims again.

Why the HUD is hidden after a quit: GSInGameMenu::update 0x2e2725's phase
0 -> 1 runs `Application::SetDrawAll(false)` (0x2e2858) and
`CHudManager::hide` (0x2e2860) as it pushes "Map". GSInGameMenu's dtor
0x2e2885 only unlocks the HUD, and GS3DStuff's dtor 0x2dad05 is empty, so the
HUD stays hidden until the next GS3DStuff::ctor shows it (0x2dbf38).

The port: `ApplicationWorld::quitToMainMenu` (application_world.cpp) runs the
confirmed branch: the quit save through the session's `RetailWorldSave`
(only when the mission state is not 4), `switchContext(0, false)`, the 17
`setText` calls, anims off and `popAll(false)`, `endCutscene`, then the
world's teardown (`quit()`; the popState loop is part of
`~RetailWorldSession`, so `endCutscene` runs before it rather than after:
a documented order difference), the MiniMap's
`deregisterAllForMapTracking` and `CHudManager::init`. The application HUD
drops its Ammo +0x38 weapon pointer with the world (`ApplicationWorld`
dtor). In the original the WeaponManager is the application's (Application
+0x50), but unload's `WeaponManager::clean` 0x3311e9 deletes its Weapons, so
the original's pointer dangles too; only `Ammo::draw2d` reads it, and the HUD
stays hidden until the next session's switchWeapon has set it again.
The program then destroys the `ApplicationWorld` (SoundManager clear), clears
the touch screen, and calls `MenuRuntime::enterMainMenu` (GSMainMenu::ctor:
the menu's LoadAndApply, `push("MainMenu", true)`).

The HUD pause button (the MiniMap) pushes GSInGameMenu, which pushes
"Map" (MENUS.md "In-game menu (OG-478)"); IGMenu button 3 pushes Confirm, and its btnYes sets Map +0x68 for
Map::Update's confirmed branch. That branch calls `ApplicationWorld::quitToMainMenu`
through the world's quit owner (`bindQuitToMainMenu`) inside MenuManager::update, as
the original's switchState<GSMainMenu> runs inside Map::Update. The world object
is released once that update has returned (`retiredWorld`), so its RetailAudio
ends after GSMainMenu::ctor's `enterMainMenu`. That is a documented order
difference: the world's sounds are already paused by the in-game menu and
SoundManager::endCutscene has run. The main menu's LoadAndApply applies over the
live AchievementManager, with no reset (GSMainMenu::ctor 0x2e3014; GS3DStuff::unload
makes no AchievementManager call). `ApplicationWorld::quitToMainMenu` hands the
session's achievements to the menu (`MenuRuntime::adoptAchievements`), and
the next session starts from the menu's manager in turn
(`RetailWorldSessionOwners::achievements`, MENUS.md "Achievements across sessions").

`--quit-to-menu-smoke-test` (fresh, empty `--save-dir`) copies the game data's
Gangstar2.sav into the save directory, and the run presses Continue (the
Continue checks). It then taps the screen centre once a second while script
17's cutscene hides the HUD (9 dialog taps). Once the HUD pause button has been
up for 30 frames, it sends Win32 left-button touches: the MiniMap (GSInGameMenu,
Menus::Map), IGMenu btnMenu3 (Confirm) and btnYes. It checks that
GS3DStuff::lastTime and the player position stay frozen under the menu, that
the world is gone, that Gangstar2.sav was written (1816 bytes), that the HUD is
hidden and that the main menu shows Continue. It then presses Continue in the
same process and runs the Continue checks again. `--pause-resume-smoke-test`
runs the same pause, then IGMenu btnBack: GSInGameMenu's phase
2 shows the HUD, and its popState gives GS3DStuff::resume's lastTime restamp.

**A save cut short: what the New Game keeps.** ScriptManager::resetGame
0x33ed95 does not touch ammo directly, but its `lockAllWeapons` 0x33ee48
(`WeaponManager::lockAllWeapons` 0x3319a1) works on the active context
(PlayerTest +0x1ac) alone:

- 0x3319b6 previousIndex (+0x1c) = -1;
- 0x3319be..0x3319da `Weapon::lock` 0x330465 on list entries 1..9 (entry 0,
  the Fists, is never locked). `Weapon::lock` calls
  `AchievementManager::recordWeapon(type, true)` 0x345935, which clears the
  weapon type's bit in stat 28;
- 0x3319dc..0x3319f6 that context's seven ammo counts (+0xc) = 0;
- 0x331a00 `CHudManager::toggleWeaponSelector(false)`.

So after a refused save the New Game keeps: the other context's ammo and
weapons, the weapons' clips, the respawned position (block 4), the stats
other than 24 / 49 (with stat 28's locked-type bits cleared), the
achievements other than 0..5, the context (12), the weapon limit (13) and
PlayerTest +0x17f (14).

The session does the same through the shared `retailScriptManagerLoadGame`.
`--continue-fallback-smoke-test <empty|truncated>` writes
an empty Gangstar2.sav, or the shipped one minus its last byte, into a
fresh `--save-dir`, presses Continue, and at step 12 compares the
session's resample with the codec's model of the applied blocks plus
resetGame's stores (stat 28 from the session's weapon types). Truncated:
14 ammo counts, 20 weapons, 50 stats, 2 achievements, +0x17f 1, all held;
+0x5c 1 (the New Game's automatic script).

**Menu achievements over a damaged save.** GSMainMenu::ctor's
LoadAndApply runs with the game not loaded, so blocks 8 / 16 apply in file
order up to the short read. `MenuRuntime::loadSavedGame` does the same through
`RetailAchievementState::loadAndApply`. It runs again on each return to the main menu (`enterMainMenu`).

**Save-dir guard.** A run of `--opening-smoke-test` or
`--quit-to-menu-smoke-test` into a fresh (absent or empty) `--save-dir`
writes the marker `OpenGangstar.smoke-save-dir` (fixed text) there first;
both refuse a `--save-dir` that already holds files.
`--continue-smoke-test` accepts a non-empty `--save-dir`
only when it holds exactly `Gangstar2.sav` and that marker with its exact
text; a user save directory never holds it. A fresh, empty directory
gets a copy of the shipped save.

## The writes of SampleAndSave

The original saves at a mission checkpoint with `ScriptManager::saveGame` 0x33e8fd (and `Mission::start` 0x3363d1):
a `SaveGame`, then `SampleAndSave(GetDefaultFilename())` 0x344821. Every block SampleAndSave
writes, in its order, with its `Persistence::WriteBlock` 0x3434ed call (the flag
statics resolved through the GOT, base 0x4b0048):

| ID | SampleAndSave (`bl WriteBlock`) | Value | LoadAndApply 0x34425d (jump table case) |
| ---- | ------ | ------ | ------ |
| -1 | 0x3448ca (`movs #1; rsbs` 0x3448c0) | 0x30500 | 0x3446fe, read only |
| 15 | 0x344d60, loop from 0x34490a (`movs #0xf` 0x3448de); root scripts with `Script::getState` 0x3390e1 != 0 | (id, Script +0x38) | 0x3443e0 findScript, setState(2, context); block 0: 0x3446c0 setState(2, -1) |
| 1 | 0x34493c | cash, PlayerTest +0x1a4 | 0x344690 setCash |
| 3 | 0x344982 / 0x34499e, 7 types x context | getAmmo 0x331409 | 0x34464a setAmmo |
| 2 | 0x3449d4 / 0x344a08, 10 weapons x context | getWeaponInList, isLocked, getClip, getClipSize | 0x34466e |
| 17 | 0x344a38 (`movs #0x11` 0x344a1e), context 0 then 1 | (context, +0x1fc[context]) | 0x34439a current context = min(second, 200) |
| 4 | 0x344a80 | player position | 0x344626 SetPosition, Respawn |
| - | GetFirst(0) / GetFirst(1) 0x344a8c / 0x344aac, SampleObject 0x343df1 | nothing | - |
| 6 | 0x344ae8 (`movs #6` 0x344acc, `ldrb` 0x344ae0) | Checkpoint::s_bTutoCallContact 0x4b7e54 | 0x3445e4 (GOT load 0x344608) |
| 7 | 0x344b08 (`movs #7` 0x344af4, `ldrb` 0x344b04) | WantedLevelManager::s_bTutoWantedLevel 0x4baa6c | 0x3445bc (0x3445e0) |
| 8 | 0x344b4a (`movs #8` 0x344b1c), every stat | (id, Stat::getValue 0x344d8d) | 0x344534 |
| 9 | 0x344b78 (`movs #9` 0x344b5c, `ldrb` 0x344b70) | GSFailure::s_bCutsceneDie 0x4b6dbc | 0x3444fa (0x34451e) |
| 10 | 0x344b8e (`movs #0xa` 0x344b7c) | GSFailure::s_bCutsceneBusted 0x4b6dbd | 0x3444d2 (0x3444f6) |
| 11 | 0x344ba4 (`movs #0xb` 0x344b92) | GSFailure::s_bCutsceneMissionFailed 0x4b6dbe | 0x3444aa (0x3444ce) |
| 12 | 0x344bc6 (`movs #0xc` 0x344bb0) | PlayerTest +0x1ac | 0x344478 switchContext |
| 13 | 0x344be8 (`movs #0xd` 0x344bd4) | getWeaponLimitedTo(-1) 0x3311d1 | 0x344448 limitToWeapon |
| 14 | 0x344c08 (`movs #0xe` 0x344bf2) | PlayerTest +0x17f byte | 0x344418, +0x17f = 1 (`strb` 0x344444) whatever the value |
| 16 | 0x344c8c (`movs #0x10` 0x344c0c), each completed achievement | id | 0x3443be completeAchievement |
| 18 | 0x344cb4 (`movs #0x12` 0x344c9c) | CControlManager::s_cameraTutorial 0x4b9885 | 0x344376 (0x344396) |
| 19 | 0x344ccc (`movs #0x13` 0x344cb8) | CControlManager::s_sniperTutorial 0x4b9884 | 0x344316, body 0x3447a8 |

The seven flag cases of LoadAndApply share one tail, 0x344520..0x344532: `strb 0` to the static (0x344524), then
`strb 1` (0x344530) when the value is > 0. They apply only when `GSLoading::isGameLoaded`; before them
`resetGame(true, -1)` 0x33ed95 clears all seven (0x33ee40..0x33ee78). So an absent block leaves its static false.

The only setter of block 6's static is `Checkpoint::enable` 0x2f7569 (tutorials enabled,
metatype 26, `Mission::failureCount` 0x335ca5 > 0, not in a cinematic; then the 0x307e / 0x307f tutorial push).

The original's own loss: the context-1 armor pair (block 17) is applied to the current context after the context-0
pair, so Continue ends with the context-1 armor in context 0. Block 14 sets +0x17f to 1.

## Mission binding

`RetailMissionHost::sampleAndSave()` (Mission::start 0x3363d1,
`SaveGame game; game.SampleAndSave(SaveGame::GetDefaultFilename())`) binds to:

```cpp
RetailSaveGame save(files, source);   // files: ResourceFileSystem with a save directory
void sampleAndSave() override { save.sampleAndSave(); }   // result ignored, as in Mission::start
```

`source` is the session's `RetailWorldSave`. For each method it reads the
player, script, achievement and flag state. Weapons, ammo and the weapon
limit come from `RetailWeaponSaveSource` (OG-153, see below). `RetailAchievementState`
supplies `stat`/`statCount` and `completed`/`achievementCount`. The write
goes to `<save dir>/Gangstar2.sav`, which is the original's
`GetDefaultFilename`. It replaces any imported retail save there, as the
original replaces its own. Smoke tests must use a fresh `--save-dir`.

### Production status (OG-149)

Every `RetailSaveSource` method has an owner in the running world. `RetailWorldSave` (world_host_save.h) samples
and applies all blocks of the table above.

## Evidence

`tests/retail_save_original.cpp` (CTest `retail_save_original` and
`retail_save_original_assets`) checks the port against digests of the
original ARM code. The code was run under unicorn by
`port/build/reviews/OG-127/tools/og127_oracle.py` over the same scripted
states (`og127_cases.py`, mirrored draw for draw by the test).
`tests/retail_save_oracle.inc` holds only lengths, FNV-1a digests and
counts.

The original code executed is the SaveGame, Persistence and Preferences text,
the DataStream and Stream text, `Stat::getValue` and `getAchievementFromID`.
The FileStream (fread/fwrite semantics over a byte buffer) and every game
callee are endpoints that record numeric tokens.

| Check                          | Cases | Compared                                           |
|--------------------------------|-------|----------------------------------------------------|
| SampleAndSave                  | 160 (145 loaded) | written or not, length, byte digest     |
| LoadAndApply                   | 145   | outcome, result, call-trace digest (as-is, truncated, size field corrupted, trailing bytes, block ID changed, menu mode) |
| LoadAndApply fixtures          | 11 hand-made, plus the shipped Gangstar2.sav in game and menu mode | same |
| SeekBlock                      | 725   | result, final file position                        |
| Preferences SampleAndSave      | 60    | length, byte digest                                |
| Preferences LoadAndApply and GetOrientation | 60 + 6 fixtures (including the shipped Gangstar2.preferences) | outcome, result, trace digest, orientation |

The native-only checks are:

- Every sampled save loaded into a full state model and sampled again
  matches, apart from the two original losses above.
- The shipped Gangstar2.sav, loaded and then sampled, gives the same bytes.
- The mission binding writes `Gangstar2.sav` in a fresh temporary save
  directory and leaves the data directory alone. Loading it back gives the
  same state.
- `retail_save_assets` round-trips the shipped save through the codec, the
  catalog check and the achievement restore.

A deliberately wrong armor clamp and a wrong cash value both fail the oracle
test.

## Limitations (native refusals where the original cannot be reproduced)

- **Block IDs outside the switch.** A block ID outside -1..19 (SaveGame) or
  -1..6 (Preferences) makes the original re-read the same header forever. The
  port throws `RetailSaveError`. The oracle confirms the loop (more than 20000
  PeekBlock calls). `decodeRetailSave` keeps such blocks as opaque bytes for a
  byte-exact round trip, and `applyRetailSaveBlocks` skips them.
- **Negative stat IDs.** A negative block 8 stat ID passes the original's
  signed bound check and writes before `s_stats`. The port throws.
- **Large strings.** A BlockString length of 2^20 or more is refused. The
  original allocates length + 1 bytes and stores `text[length]`.
- **SeekBlock.** A SeekBlock that would seek before the file start or revisit
  a header is refused. With fseek the original would fail or loop.
- **FileStream.** FileStream is modelled, not executed: fread/fwrite and
  open-for-write truncation. `sampleAndSaveRetailGame` replaces the file
  atomically, so the original's truncated-file state is never visible.
- **Unchecked IDs.** Out-of-range weapon IDs and contexts in blocks 2 and 3,
  and achievement IDs in block 16, reach the target unchecked, as in the
  original. `RetailSavedStateTarget` keeps them, and the achievement restore
  ignores out-of-range achievement IDs.
- **Volumes.** Preference volumes whose `100.0f * v` is outside the int32
  range are refused. The original's `__aeabi_f2iz` result there is not
  reproduced.

## Weapon blocks 2, 3 and 13 (OG-153)

`RetailWeaponSaveSource` / `RetailWeaponSaveTarget` (retail_weapon_manager.h) implement the
weapon methods of `RetailSaveSource` / `RetailSaveTarget` as `final` over the native
`RetailWeaponManager`, so `SampleAndSave` can be bound by deriving from them:

| Block | SampleAndSave reads | LoadAndApply calls |
|-------|---------------------|--------------------|
| 3 Ammo | `getAmmo(type, context)` (1 for a nonpositive count when ammo is unlimited) | `setAmmo(type, count, context)` (unlimited keeps a higher count; type 6 never written) |
| 2 Weapon | `getWeaponInList(id, context)`: `isLocked`, `getClip`, `getClipSize` | `getWeaponInList`, `setClip`, `setClipSize`, `unlock` when saved unlocked |
| 13 Int | `getWeaponLimitedTo(-1)` (the current context) | `limitToWeapon(value, -1)` |

LoadAndApply first calls `lockAllWeapons` (weapons 1..9 locked with their achievement record,
the context's ammo zeroed, the remembered weapon cleared, the selector hidden). The manager must be
initialized. The deriving target's `switchContext` must store the Player context word that the
manager borrows, because block 13 follows block 12. `RetailWorldSave` derives from it.

Evidence: `port/build/reviews/OG-153/og153_save.py` runs the original SaveGame text of the
OG-127 harness with the weapon callees made real (WeaponManager.cpp text and the Weapon
getters, setters, lock and unlock over an original manager and twenty Weapon objects). There are
120 sampled states (byte digests) and 222 loads of those files onto other states (the weapon,
ammo, index and context state plus the ordered recordWeapon/toggleWeaponSelector calls). All 342
match `retail_weapon_manager_test` (family 3).
