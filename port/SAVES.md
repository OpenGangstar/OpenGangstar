# Saves (OG-127)

`retail_save.*` is the single save implementation. It ports the original
`SaveGame` (LoadAndApply 0x34425d, SampleAndSave 0x344821), `Persistence`
(PeekBlock 0x343309, ReadBlock 0x343559, SeekBlock 0x34365d, WriteBlock
0x3434ed and the Block writers) and `Preferences` (SampleAndSave 0x3438e5,
LoadAndApply 0x343a39, GetOrientation 0x343835). The byte codec
(`decodeRetailSave`, `encodeRetailSave`), the Windows checkpoint
(`OpenGangstar.sav`) and the achievement restore use the same block writer
and the same LoadAndApply dispatch.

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
volumes the menu's and the worlds' SoundManagers start with) and
`readRetailLanguagePreference` (block 2, read by main.cpp before
Application::Init) remain. OG-398 retired the writers `saveRetailAudioPreferences`
and `saveRetailLanguagePreference` (they rounded with `lround(clamp)` where the
original truncates with `__aeabi_f2iz`): `sampleAndSaveRetailPreferences` over
the application's `RetailWorldPreferences` is the only writer, reached from
Widgets::Volumes::OnEvent and Widgets::Language::OnEvent.

**Open failure (OG-398).** Preferences::SampleAndSave 0x3438e5 opens
`FileStream(filename, write)` 0x3438fa and, when `IsValid` is false, returns
without sampling or writing: the menu carries on and the previous file stays.
`sampleAndSaveRetailPreferences` publishes through
`ResourceFileSystem::replaceSaveFile`, which throws when the save directory
cannot take the file. The difference is kept: the throw names the failure, and
a silent skip would hide a lost preferences write; the previous file stays in
place either way.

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
  blocks. `restoreRetailSavedState` (Windows checkpoint) and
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

`sampleRetailSave(RetailSavedState, ...)` is still the Windows checkpoint
encoder. It writes only the fields a snapshot has, and inserts a block 12
before an armor pair so that LoadAndApply puts the armor in the right
context. `OpenGangstar.sav` is a Windows file, so it does not have to match
SampleAndSave's fixed layout. It uses the same block writer.

OG-315: Continue reads `OpenGangstar.sav` as `ScriptManager::loadGame(false)`
0x33ef25 would: `restoreRetailSavedState(blocks, 0, scriptCount)` runs the
LoadAndApply dispatch over a ScriptManager of the loaded `allscripts.gmap`
count. `RetailSavedStateTarget::resetGame` (`resetGame(true, -1)` 0x33ed95)
returns the model to its reset state, with every script locked;
`findScript` is `ScriptManager::findScript` 0x33d021 (NULL from +8 on, a
negative id throws); `completeScript` (`Script::setState(2, context)`)
leaves the restored running set. Without a count the target is the save
codec alone and records every block 0 / 15 script. `readWindowsOpeningCheckpoint`
validates only the player fields, so Continue is offered for every
well-formed checkpoint. `windowsCheckpointHandoff` maps the running set to
the production handoff (18, 19, 20, 25..33, 36 + 43, 37 + 43). Any other
set (for example script 59 or 62) makes Continue stop with
`requireWindowsCheckpointHandoff`'s `unbound host: ScriptManager::update
0x0033f511 / Script::execute 0x0033cf55` error, which names the scripts,
before the world loads. It never falls back to the opening checkpoint. The
scripts themselves need the world session's ScriptManager (OG-183).

## Mission binding

`RetailMissionHost::sampleAndSave()` (Mission::start 0x3363d1,
`SaveGame game; game.SampleAndSave(SaveGame::GetDefaultFilename())`) binds to:

```cpp
RetailSaveGame save(files, source);   // files: ResourceFileSystem with a save directory
void sampleAndSave() override { save.sampleAndSave(); }   // result ignored, as in Mission::start
```

`source` is the production `RetailSaveSource`. For each method it reads the
player, script, achievement and flag state. Weapons, ammo and the weapon
limit come from `RetailWeaponSaveSource` (OG-153, see below). `RetailAchievementState`
supplies `stat`/`statCount` and `completed`/`achievementCount`. The write
goes to `<save dir>/Gangstar2.sav`, which is the original's
`GetDefaultFilename`. It replaces any imported retail save there, as the
original replaces its own. Production smoke tests must use a fresh
`--save-dir`. vulkan.cpp is not changed by this task.

### Production status (OG-149): not bound

OG-149 checked every `RetailSaveSource` method against production state. Production has
genuine values for only some of them:

- `gameLoaded`: a `CityRender` is in gameplay.
- `cash`: `CityPlayback::playerCash`.
- `position`: the player, or the occupied vehicle (`saveOpeningCheckpoint`).
- `contextArmor(0)`: `CityPlayback::playerArmor`.
- `context`: 0, the only production context.
- `statCount`, `stat`, `achievementCount` and `achievementCompleted`: `CityRender::achievements`.

The rest have no production owner. An answer for them would be invented:

- `ammo`, `weapon` and `weaponLimit` (blocks 3, 2 and 13). Production has no WeaponManager.
  The player fights unarmed and the shop sells only health and the vest. OG-143 ported the
  Character and NPC combat, not the WeaponManager inventory. `lockAllWeapons` 0x3319a1 shows
  what the inventory would hold: weapon 0 is always kept, weapons 1 to 9 are locked, and there
  are 7 ammo counters per context. Production has no weapon objects to hold that state.
- `scriptCount` and `savedScript` (block 15). Production has per-site `RetailScriptExecution`s.
  It has no ScriptManager table of root scripts with their states and contexts.
- `flag` (blocks 6, 7, 9, 10, 11, 18 and 19). Production never runs the systems that set these
  flags: `Checkpoint::enable`, the wanted tutorial, the GSFailure cutscenes, and the camera and
  sniper tutorials.
- `contextArmor(1)` and `playerFlag383` (PlayerTest +0x17f).

Writing these blocks from defaults would put a file in `Gangstar2.sav` that the original would
load as a different game state. `CityMissionHost::sampleAndSave` therefore stays counted as
unbound (MISSIONS.md, "Still unbacked"). The fresh-directory smoke test writes no
`Gangstar2.sav`, and the directory stays empty. The binding above applies unchanged once a
WeaponManager and a ScriptManager script table have production owners.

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
manager borrows, because block 13 follows block 12. Nothing is bound in vulkan.cpp.

Evidence: `port/build/reviews/OG-153/og153_save.py` runs the original SaveGame text of the
OG-127 harness with the weapon callees made real (WeaponManager.cpp text and the Weapon
getters, setters, lock and unlock over an original manager and twenty Weapon objects). There are
120 sampled states (byte digests) and 222 loads of those files onto other states (the weapon,
ammo, index and context state plus the ordered recordWeapon/toggleWeaponSelector calls). All 342
match `retail_weapon_manager_test` (family 3).
