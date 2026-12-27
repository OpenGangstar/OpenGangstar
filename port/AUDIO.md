# Original audio system (OG-129)

This document covers the retail Android audio path of Gangstar: West Coast
Hustle as it is ported in `retail_audio.h/.cpp`. The sources are the retail
`libsanangeles.so`, the retail `classes.dex` (`GLMediaPlayer`), and the
retail data from the OG-104 extraction. Every number below comes from executed
retail code or from a cited instruction.

## Retail audio inventory

`Res.array` lists 274 sounds. The `(DVD name, resource name)` pairs keep the
PC/iOS `.wav` names, but the Android build streams `raw_NNN.ogg` by sound id
(`GLMediaPlayer.loadSoundBig` builds `raw_00N`/`raw_0NN`/`raw_NNN` + `.ogg`).

| Format | Count | Native decode |
|---|---:|---|
| Ogg Vorbis, mono, 22050 Hz (`raw_NNN.ogg` in the zip) | 249 | `VorbisStream` (libvorbisfile) |
| Empty 0-byte slots (`raw_131.ogg` etc.) | 25 | none: `loadSoundBig` skips these ids, the port opens no voice |
| Ogg Vorbis in `apk/res/raw` (`m_menu`, `raw_000..002`, `sfx_back`, `sfx_confirm`) | 6 | `VorbisStream`. Loaded by the Java front end, outside SoundManager |
| WAV / MS-ADPCM / IMA ADPCM / PCM | 0 | none needed |

`retail_audio_test <data>` checks the counts and that every non-empty file is
mono 22050 Hz Vorbis. Resource names: 53 start with `m_` (music) and 221 are
effects. All 274 end in `_wav`. None start with `mem_` and none end in `_swav`.

**MS-ADPCM is not needed.** `CSoundDecoderMSADPCM::Decode` 0x3514b9 is only
reachable through `SoundManager::_getSoundData` 0x352f4d, which is only called
from `_getReadySound` 0x353095 and `allocBuffers` 0x353051. `_getReadySound`
has no caller in the library (no `bl 0x353094`). `allocBuffers` decodes only
`mem_` (0x100000) entries, and the retail data has none. No retail file is WAV
either. The decoder is not ported, so `retail_sound_decoder.*` does not exist.

## Architecture of the Android SoundManager

The Android build replaced the OpenAL `CSound` back end with Java. `CSound::Play`,
`Stop`, `SetVolume`, `SetPitch`, `SetPosition` and `Update` (0x3508f5..0x35091d)
are 2-byte `bx lr` stubs. `SoundManager` forwards everything to the JNI bridge
`jni_GLMediaPlayer.c` and then to `GLMediaPlayer.java`:

* `playEx` 0x352b69 calls `nativePlaySoundBig(id, volume * bus, loop)`. The bus
  is `playbackVolume` (+0x5c) for type bit 0x400000 (music) and
  `effectsPlaybackVolume` (+0x60) otherwise. Position, fade, the callback and the
  extra flags are ignored. playEx always returns 1.
* `stop` calls `nativeStopSoundBig`, `setVolume` calls `nativeSetVolumeBig`,
  and `stopAllSounds`/`stopAllMusic` call `nativeStopAllSounds`. Each one is
  gated on flag 2 (`init` 0x352775).
* `GLMediaPlayer` keeps one `MediaPlayer` per sound id. The port's
  `RetailMediaBackend` (WaveOut implementation `WaveOutMediaBackend`) follows its
  rules:
  * `playSoundBig` on a started or paused player only sets the volume and the
    looping flag. `MediaPlayer.start()` on a started player does not restart it.
  * A missing, stopped or completed (released by `onCompletion`) player is
    loaded again from the start.
  * `stopSoundBig` ignores negative ids.
  * `setVolumeBig` only reaches existing players.
  * Volume is absolute in [0, 1].
  * There is **no pitch** API.

### Categories and volumes (constructor 0x353525)

`SoundManager::SoundManager` takes the sound count and the base id from
`FileManager::_GetResIdsFromDvdFolder("")`. The executed values are 274 and
base 0. It then classifies each `_GetName(id)`:

| Rule | Type |
|---|---|
| `strncmp(name, "mem_", 4) == 0` | 0x300001 (memory + preload) |
| `strncmp(name, "m_", 2) == 0` | 0x400002 (music, streaming) |
| otherwise | 0x2 (streaming effect) |
| `strrchr(name, '_')` is `"_swav"` / `"_wav"` | `\|= 0x20000` / `\|= 0x40000` |

The executed retail table has 53 entries of 0x440002 and 221 of 0x40002.
`sfxVolume` starts at 1.0, `playbackVolume` at 0.8 and `effectsPlaybackVolume`
at 0.8. Every entry channel starts at -1 and every slot starts null.
`setSfxVolume` 0x352bbd and `setMusicVolume` 0x352d29 clamp the value to [0, 1].
They then push the bare bus volume to **every** player of that category,
including players with their own gain (`RetailAudio::setBusVolumes`).

### Voice and channel allocation (`_getReadySound` 0x353095, `update` 0x353175)

`soundSlots[id][4]` and `soundEntries[id].channel` make up a 4-channel
round-robin table. `RetailSoundSlots` holds the port:

* `_getReadySound` advances the entry channel modulo 4, with up to 3 attempts,
  looking for an empty slot or one whose CSound+9 ready flag is set. It returns
  -1 when all 3 attempts find busy slots. A reused slot gets `Stop(0)`
  (vtable +0x0c). It is kept for streaming (bit 2) and memory (bit 1) types,
  otherwise it is deleted (vtable +0x04). An empty slot is then refilled from
  `CStaticSoundsPool` (bit 1) or from `_getSoundData` + `CStreamingPool`
  (bit 2, -1 when no decoder exists).
* `update` gives every slot `Update((int)elapsed)` (vtable +0x1c, `__aeabi_d2iz`).
  It then releases status-4 slots by type: streaming slots go to
  `ReleaseSoundData` + `ReleaseStreamingSound`, memory slots to
  `ReleaseStaticSound`, and other slots are deleted. When the radio flag is set
  and `nativeIsMediaPlaying(radioTrack)` is false (and not paused, flag 128),
  that sound index's slot pass is replaced by the next radio pick.
* `isSoundPlaying(id, ch)` 0x352c71 is true for status 0 or 1.

Nothing installs a CSound on Android, so the retail table stays empty. This
is visible in the executed callbacks. `isSoundPlayingCallback` always returns
false and `setPitchCallback` does nothing (`RetailAudio::Callbacks`). The slot
algorithms are still ported and tested against an explicit host
(`RetailSoundSlotHost`), so a populated table behaves like retail.

### Priorities and cutscenes

* `playPriorityAudio` 0x3537cd calls `beginCutscene()` and then
  `playEx(id, 0, loop, 1.0, 0, true, 1.0, soundEndCallback)`. playEx ignores
  the callback, so `soundEndCallback` 0x353821 never runs on Android.
* `beginCutscene` 0x3533b9 calls `stop(radioTrack)` twice, sets
  `bIsInCutscene` and `++s_soundsPlaying`. If flag 16 is clear, it sets the flag
  and calls `nativeSetVolumeBig(id, 0)` for each *populated* channel of music
  and `isRestrictedSfx` ids (0x352979, 53 ids). On Android no channel is
  populated, so **no sound is muted**. Only the radio stops.
* `endCutscene` 0x352a55 decrements the depth. At zero it clears flags 0x50 and
  restores populated music channels to `playbackVolume` unless music is
  disabled (flag 256). The radio track is stopped when the radio is off, or
  given `playbackVolume` when it is on. Populated restricted effects get
  `effectsPlaybackVolume`. `bIsInCutscene` is not cleared. The callers that
  remain on Android are `GSFailure::update` 0x2e20dd and `Menus::Map::Update`
  0x2ebb31. GSFailure's pair is ported (`RetailGSFailure`, and on the Play path
  `CityMissionHost::enterFailure` and the failure press, MISSIONS.md "OG-455").
  The map's is not.
* `GLMediaPlayer` has no priority or voice stealing. Each id has its own player.

`radioTrack` is the SoundManager's own word (see [Radio](#radio-og-165)). Before
the first `playRadio` it is the constructor's -1, and `stop(-1)` is a Java
no-op, so the port does not call it. Once a track has played, `beginCutscene`
stops it before and after the mute pass. The radio flag stays set, so the next
`update` picks a new track even during the cutscene.

### 3D attenuation

There is none on Android. `setListenerPos` 0x352841 is an empty function,
`playEx` ignores its position argument, `CSound::SetPosition` is a stub, and
`convertVisual3DToSound3D` 0x352b41 (`0.01 * v`) feeds nothing. No distance
curve exists to port.

## CarSounds (Init 0x35047d, Update 0x34fdf5)

`RetailCarSounds` ports `CarSounds` over a `CarSoundCallbacks` interface.
`RetailAudio::carSoundCallbacks()` provides the retail SoundManager statics
that `Vehicle::RegisterCarSoundsCallbacks` 0x3083a5 installs (executed table:
0x35397d, 0x353901, 0x3538c9, 0x35384d, 0x35387d):

* `play(id, loop, v, pitch)` calls `playEx(id, loop, (v * 0.01f) * effects)`,
  and playEx scales by the bus a second time. It returns channel 1.
* `setVolume(id, ch, v)` (ch >= 0) calls `nativeSetVolumeBig(id, (v * 0.01f) * effects)`.
* `stop(id, ch)` (ch >= 0) calls `setVolume(id, 0)` and then `nativeStopSoundBig(id)`.
* `isSoundPlaying` is always false (empty slots), and `setPitch` has no effect.

The Android engine therefore re-sends `playBig` every frame for each sample in
its window, never changes pitch, and stops a bank only when that bank's fade-out
completes. `CarSounds::StopAllSounds` (mode 2) also stops every sample.

### Parameter curves

* RPM: clamped to `[0, maximumRpm]`. With `filterRpm` it then goes through
  `FilterRPMValues` 0x34f2dd: `y = x*in - fb*y`, truncated to int. The
  coefficients come from `SetRPMFilterCoefficients` 0x34ff89:
  `f = (float)(2 - cos(freq*pi))` and `fb = (float)(sqrt(f*f - 1) - f)`, with
  `in = fb + 1` and the state reset to 0. All four engines use `freq = 0.1`.
* On/off cross-fade: `SoundFade` uses 4 frames (`s_onOffCrossFadeDuration`).
  The gains are `(sin(-pi/2 + i*pi/5) + 1) / 2` for i = 0..5 (executed bits
  26100000 3dc3910c 3eb0e443 3f278ddf 3f678ddf 3f800000). `StartFade(1)` begins
  at gain[1] and rises to gain[5]. `StartFade(2)` begins at gain[4] and falls to
  gain[0]. A fade starts on a `previousLoad`/`load` edge only when that fade is
  idle. `Init` sets `previousLoad = 1 - initialLoad`, which makes the first frame
  an edge.
* Bank activity: a bank activates when a fade-in starts (`remaining == 4`). It
  stops every sample and deactivates when a fade-out ends.
* Per-sample windows (`UpdateOn/OffEngineSounds`): sample i plays when
  `lower <= rpm <= upper`. A playing sample stops outside `[lower-20, upper+20]`.
  `pitch = rpm/reference`. The volume:
  * ramps linearly from 0 at `lower` to the bank gain at the previous sample's
    `upper`,
  * holds the bank gain until the next sample's `lower` (`maximumRpm` for the
    last sample),
  * ramps back to 0 at `upper`.

  The bank gain is `bankGain * scale`, multiplied by the fade gain while a fade
  runs (`InterpolateLinear` 0x34f361:
  `(v-min) * ((hi-lo)/(max-min)) + lo`).
* Rumble 0x34f9a5: stops when off-throttle-only and loaded, or outside
  `(min, max)`. Otherwise a linear ramp up to `rampEnd`, then `scale*volume`,
  with optional `rpm/reference` pitch.
* Startup 0x34fa8d: plays once on `trigger` with `scale*gain`. Clutch 0x34f515:
  plays on a gear change outside neutral and first gear.
* Turbo 0x34fbf9:
  * Primary volume: `InterpolateFlatEnded` 0x34fb61 (`from + d*(1-cos(t*pi))/2`)
    between min and max RPM.
  * Pitch: `r + (1-r)*(1-basePitch)` with `r = rpm/reference`. Without custom
    RPMs the defaults are `0.3/0.6/0.08 * maximumRpm`.
  * Secondary turbo: the same curve between its own min and max, at pitch 1.
  * Auxiliary blow-off: plays on a clutch or load-off edge, picked from the
    thresholds (default spacing `maximumRpm/count`).
  * After the clutch step, `Update` overwrites the turbo RPM with `rpmCopyB`
    every frame.

No retail engine enables rumble, clutch or turbo. `Vehicle::AddTurboSounds` is
empty. These paths are verified with synthetic settings in the executed CarSounds.

### Engine presets (executed `Vehicle::Init*Sounds`)

`retailEngineSoundSettings` returns the settings the four producers build.
Vehicle data byte 176 selects the producer. All four use initial RPM 1000,
load 0, gears (-1, 1), on/off gain 100, startup gain 100 and filter 0.1.

| Producer | max RPM | on ids | off ids | startup |
|---|---:|---|---|---:|
| `Init4CylNaSounds` 0x308bb1 | 4000 | 158 161 164 162 160 159 | 167 165 168 163 157 159 | 166 |
| `InitV6naSounds` 0x308999 | 5000 | 179 178 172 171 | 180 170 181 169 | 176 |
| `InitV6TurboSounds` 0x308701 | 5000 | 192 185 193 184 189 182 | 190 187 183 191 186 182 | 188 |
| `InitV8Z06Sounds` 0x30840d | 5000 | 194 206 198 204 195 205 200 | 197 196 199 203 209 207 200 | 202 |

The reference, lower and upper RPMs are in `retail_audio.cpp`. Some retail
windows lie outside `maximumRpm`, so they are never reached. For example, the
last 4-cylinder sample has lower 7657 and upper 4000.

The retail V6na ids do not follow the resource names. The startup id is 176
(`sfx_v6na_onhigh`), while 175 is `sfx_v6na_startup`. The instruction is
`movs r3, #0xb0` at 0x308b3a. The port keeps the retail 176. The other three
startup ids match their `*_startup` names. The earlier native adaptation used
175 and a hand-merged RPM table, and both are replaced.

### Vehicle feed (`Vehicle::UpdateCarSounds` 0x30822d)

`RetailVehicleSoundFeed` derives `CarSoundParameters` from these explicit
inputs:

* `enginePitchSpeed` (vehicle simulation, not ported),
* gear,
* `soundMaximumSpeed` (vehicle data +160).

`rpm = (int)((speed / maxSpeed) * range) + 1000`, where range is 3000
(4-cylinder) or 4000. `load` is 1 while the RPM rises in the same gear, keeps
its previous value while the RPM holds, and is 0 otherwise. The value is held
for `soundLoadDuration = 10` updates after each change. `scale` is 1, and
`rpmCopyA` and `rpmCopyB` equal `rpm`. `startDriving` sets mode 1 with trigger.
`_cleanupSounds` sets mode 2, which runs one stop update and then mode 0.

`RetailAudio::updateV6Engine(running, rpm, load)` is the adapter that the
current city driver calls. Running edges map to `startDriving` and
`_cleanupSounds`. The given RPM goes through the same load derivation
(`updateRpm`). The throttle `load` argument is not a retail input and is ignored.

## Radio (OG-165)

The port has one radio implementation. It follows the original classes:

| Original | Address | Port |
|---|---|---|
| `RadioStationController::RadioStationController` | 0x352335 | `loadRetailRadio` + `RetailRadioStationController` |
| `selectRandomAd` / `selectRandomSong` / `selectRandomJingle` | 0x352069 / 0x3522b1 / 0x3520c1 | `RetailRadioStationController` |
| `s_playFreqs` {3, 1, 2}, `_resetFrequencies`, `_getRadioTrack` | 0x3528ad, 0x352e61 | `RetailRadioSchedule` |
| `playRadio`, `stopRadio`, `changeRadioStation` | 0x352f21, 0x353389, 0x3539dd | `RetailAudio` |
| `lastRadioStation`, `nextRadioStation`, `getNumRadioStations` | 0x353a35, 0x353a55, 0x35349d | `RetailAudio` |
| radio branch of `update` | 0x353175 | `RetailAudio::update(double)` |
| `pauseAllSounds`, `resumeAllSounds` | 0x353349, 0x352dc9 | `RetailAudio`, `RetailSoundSlots::resumeAll` |
| iPod and playlist calls | 0x352801..0x35283d | `RetailAudio` (Android stubs) |
| `Vehicle::onCameraEnter`, `Vehicle::_cleanupSounds` | 0x30a379, 0x3090e9 | `RetailVehicleRadio` |

`retail_radio.*` holds the controller, the scheduler and the Vehicle radio
fields. `RetailAudio` owns the SoundManager words: `radioTrack` (+48),
`radioStation` (+52) and the flags (+56: 1 radio on, 2 init, 16 cutscene,
32 iPod radio, 64, 128 paused, 256 music disabled). The previous
`RadioSelector`, the old `RadioPlayback` player and its private seed are deleted.
`RadioPlayback` now only adapts the existing `vulkan.cpp` call sites to these
calls (see the binding below).

### Data and selection

* The constructor reads `./RadioStation.gmap` and `./RadioAds.array` big endian.
  `RadioStation.gmap` holds a count, then for each station a size, a
  `Structs::RadioStation` (jingles, songs, one unused word) and a seek over any
  mismatch. `RadioAds.array` holds a count and the ids. The retail data has
  5 stations and 11 advertisements:
  * station 0: jingles 10 1, songs 37 20 14 16 48;
  * station 1: jingles 31 51, songs 0 11 28 49;
  * station 2: jingles 46 52, songs 25 9 22 50;
  * station 3: jingles 47 29, songs 44 27 33 6 5;
  * station 4: jingles 40 8, songs 7 45 3 39;
  * advertisements: 24 42 21 12 35 13 34 18 38 32 41.

  Every id is an `m_` music sound (type 0x440002).
* Each select function refills its queue from the source list when nothing
  remains. It then takes `rand() % remaining`, shifts the later entries down
  and decrements the count. The stale last word stays in the array, and the
  port keeps it too.
* `_getRadioTrack` draws a type from the 6-slot frequency table
  (3 songs = 0, 1 advertisement = 1, 2 jingles = 2) and refills the table when it
  is empty. Jingles never play twice in a row:
  * if the previous pick was a jingle, a last slot triggers a refill and a new
    draw;
  * a jingle draw then takes the next slot (wrapping around) instead.

  `previousJingle` is set by a jingle and cleared only by the jingle path, so it
  survives intervening songs and advertisements. Songs and jingles use the
  current station's queue, and advertisements use the shared queue.

### Randomizer stream

The five radio draws are `bl 0x1e07ec` at 0x35208e (ad), 0x352100 (jingle),
0x3522f0 (song), and 0x352e70 / 0x352f08 (`_getRadioTrack`). 0x1e07ec is
`irr::os::Randomizer::rand`. It loads the seed through GOT 0x4b4338, which
points to 0x4b4ddc, the same `.data` word `SpawnPoint` uses (SPAWN_POINT.md).
The radio therefore **borrows the shared stream**:

* `RetailAudio::attachRadio(catalog, RetailIrrlichtRandomizer&)` takes the
  application's instance.
* `RetailIrrlichtRandomizer` moved into the header-only `retail_randomizer.h`,
  so the assets library uses it without SpawnPoint's Box2D include chain.
* `retailApplicationRandomizer()` is the process instance for callers that have
  no context object yet.

The oracle executes the real `rand` and checks the seed after every operation.

### Playback rules

* `playRadio(station)`:
  * does nothing when the radio is on;
  * otherwise stores the station unless it is -1, picks a track and calls
    `nativePlaySoundBig(track, playbackVolume, false)` directly (no flag-2
    gate, no bus scaling);
  * then sets flag 1.
* `stopRadio` stops the track when the radio is on (`stop` is gated on flag 2)
  and clears flag 1.
* `changeRadioStation(s)` works only when the radio is on. It stops the track,
  makes the tuning cue 124 (`sfx_car_radio_tune`) the radio track with
  `playEx(124, 1.0)` (effects bus) and stores `s`. The station's first track
  starts when the cue ends. `last`/`next` wrap over `getNumRadioStations`.
* `update`: for each of the 274 sound indices, while
  `(flags & 1) && !nativeIsMediaPlaying(radioTrack) && !(flags & 128)`, that
  index's slot pass is replaced by a pick and `playEx(track, 1.0)` (music bus).
  The media query runs once per index whenever the radio is on, which is
  274 per frame.
* `pauseAllSounds` (flag 2 only) sets flag 128 and stops every player. Updates
  then pick nothing. `resumeAllSounds` clears 128 and resumes populated
  non-radio slots: music with music disabled gets Stop(0), and paused sounds get
  vtable +0x14. Both tails clear flag 64. The next update starts a new track.
* iPod (Android build):
  * `canUseIPod` and `iPodIsInitialized` return 0;
  * `getPlaylistCount`, `getCurPlaylist` and `getPlaylistIndexFromString`
    return -1;
  * `initIPod`, `cleanupIPod`, `useIPodRadio`, `setPlaylist` and
    `getPlaylistName` do nothing;
  * `useBuiltInRadio` clears flag 32.

  Nothing sets flag 32, so `Radio::show` always shows the station.
* Vehicle:
  * `onCameraEnter` does nothing unless flags344 bit 23 is set.
  * The first entry calls `playRadio(defaultStation +0x128)` and sets bit 24.
    Later entries call `playRadio(savedStation +0xc4)`.
  * It then calls `hud->hide()`, and `show()` unless a cinematic runs.
  * `_cleanupSounds` for the player's car saves `radioStation`, calls
    `stopRadio`, stops 123 and 106, sets `carSoundMode = 2` and runs
    `UpdateCarSounds`.
  * With byte +0x319 set it stops 119 (`sfx_car_fire`; the recovered source
    calls the byte skidSoundPlaying) and clears it.
* `GLMediaPlayer.isMediaPlaying(i)` is
  `0 <= i < total && now - beginPlay[i] < durationPlay[i]`, with both arrays
  starting at -1:
  * `playSoundBig` stamps `beginPlay` on every start, including a restart of a
    live player, and loads `durationPlay = getDuration()` when it is -1;
  * `stopSoundBig` of a live player sets `durationPlay = -1`;
  * `onCompletion` releases the player, so a later stop keeps the duration.

  `WaveOutMediaBackend::mediaPlaying` implements this with `steady_clock`
  milliseconds and `frames * 1000 / rate`.

  `now` is `System.currentTimeMillis` (GLMediaPlayer.smali, `isMediaPlaying`
  and `playSoundBig`), so a radio track ends on the wall clock, and
  `SoundManager::update`'s pick of the next track draws from the shared
  `irr::os::Randomizer` that `SpawnPoint` also draws from. OG-411: the smokes
  replace the clock through `RetailAudio(assets, mediaClock)`:
  * the default CityRender's `RetailAudio` reads `cityMediaClock`, which each
    opening-smoke CityRender frame advances by its simulated milliseconds;
  * the `ApplicationWorld` `RetailAudio` reads the smokes' device clock
    (`smokeClock`).

  Production passes no clock and keeps `steady_clock`. Before OG-411 a track
  ended at a wall-clock moment, so checkpoint 31's spawns, and its frame dumps,
  differed between runs. The checkpoint 31 smoke now pins both random streams
  after the van closing.

### Evidence

`port/build/reviews/OG-165/og165_oracle.py` uses `og165_base.py`, the OG-129
harness copied with its paths rewritten. It executes the code listed above:

* the real RadioStationController constructor over the retail files;
* the real Randomizer from seed 0x0f0f0f0f;
* the SoundManager constructor and the radio, cutscene, pause and iPod calls;
* `Vehicle::onCameraEnter` and `_cleanupSounds` on a vehicle record.

The scripted sequence covers:

* world-load step 13 with `getPlaylist() = 3`, plus the iPod queries;
* the first vehicle entry (default station 2) and 16 track ends;
* driving button 9 (next station with the tuning cue), and next/next wrap 4 to 0;
* a radio-swipe `last` wrap 0 to 4, and a direct change;
* pause and resume, and a cutscene during the radio;
* an exit with byte +0x319 set;
* no-ops while the radio is off;
* a second entry during a cinematic (saved station, the HUD stays hidden);
* 70 more track ends with station changes;
* driving button 8 off and on, an exit, a disabled radio entry, and the final
  `useBuiltInRadio`.

It writes `tests/retail_radio_original.inc` (numbers only). The fixture holds
the catalog, the 274 sound types, the constructor frequency table, and for each
of the 300 operations:

* the return value;
* the GLMediaPlayer and Vehicle calls (167 in total);
* the `isMediaPlaying` call count (36,168 in total);
* the Randomizer draw count (236 in total);
* 71 state words: radioTrack, radioStation, flags, the frequency table, the
  previous-jingle flag, the seed, every ad and station queue with its stale
  words, and the Vehicle radio fields.

It also covers 5 `resumeAllSounds` slot passes. `retail_radio` (CTest) replays
everything on the port and matches all of it. `retail_radio_assets` loads the
retail files to the same catalog. The manual `retail_audio_test <data>` runs the
radio on WaveOut with the wall-clock media model, including tuning-cue
completion.

### Production binding

The retail session follows this binding since OG-664 ("The radio in the retail session", below). The City path still
goes through `RadioPlayback`.

At startup, right after `RetailAudio audio(assets)` (the SoundManager
constructor):

```cpp
audio.attachRadio(loadRetailRadio(assets), applicationRandomizer);  // the instance SpawnPoint also borrows
```

World-load step 13 binds the `RetailWorldLoadHost` methods:

* `allocSoundBuffers()`: nothing (no `mem_` sounds);
* `playlist()` returns `MenuManager::getPlaylist()` 0x2e3ef1, which is not
  ported here. The iPod calls run only when it is > -2;
* `initIPod()` calls `audio.initIPod()`;
* `useIPodRadio()` calls `audio.useIPodRadio()`;
* `setPlaylist(n)` calls `audio.setPlaylist(n)`.

All three are Android no-ops, but the calls keep the original order.

Driving controls (`RetailControlHost`):

* `playRadio(s)` calls `audio.playRadio(s)` (button 8 passes -1);
* `stopRadio()` calls `audio.stopRadio()`;
* `nextRadioStation()` calls `audio.nextRadioStation()` (button 9, pressed);
* `pauseAllSounds()` calls `audio.pauseAllSounds()` (button 7).

`vehicleRadioOn` and `setVehicleRadioOn` read and write
`RetailVehicleRadio::enabled` of the player's vehicle. The radio HUD swipe
calls `last/nextRadioStation`. The original's resume callers, `GSInGameMenu`
and `Application` (GSInGameMenu.cpp:189 and Application.cpp:728 in the
decompilation), call `audio.resumeAllSounds()`.

The vehicle owns a `RetailVehicleRadio`. Initialize it from the vehicle data:
`enabled` (flags344 bit 23) and `defaultStation`. Then:

* on the camera entering the player's car, call
  `vehicle.radio.onCameraEnter(audio, host)`, where the host is the HUD
  hide/show and `ScriptManager::isInCinematic`;
* on `_cleanupSounds`, call `RetailVehicle::cleanupSounds` (OG-193, the
  canonical _cleanupSounds 0x3090e8). It runs the radio pair through
  `vehicle.radio().saveAndStopRadio` and the other statements through
  RetailVehicleHost. Do not also call `RetailVehicleRadio::cleanupSounds`:
  that whole-function copy serves only the OG-151 `RadioPlayback` stand-in,
  and calling both would run the teardown twice.

Every frame, call `audio.update(elapsedMs)` once instead of the pump-only
`update()`. This is SoundManager::update: the slot pass, the radio pick and the
voice pump. The radio advances only through this call.

Today `vulkan.cpp` keeps its `RadioPlayback` calls:

* `RadioPlayback(audio, catalog)` attaches the radio over
  `retailApplicationRandomizer()`;
* `start(station)` is `onCameraEnter` with that default;
* `stop()` is `_cleanupSounds`;
* `change(±1)` is `next`/`lastRadioStation`;
* `update()` is `audio.update(0.0)`.

OG-193: the canonical `RetailVehicle` owns its `RetailVehicleRadio` (`RetailVehicle::radio()`); its
`savedStation` is the vehicle's +196 word and `defaultStation` its +0x128 (Load stores it). The world
host's `_cleanupSounds` (`RetailVehicle`'s port over the RetailVehicleHost interface) reaches the radio
through the K08 `saveAndStopRadio`, which runs `vehicle.radio().saveAndStopRadio(k12)`: the same
0x309124 statements `RetailVehicleRadio::cleanupSounds` runs, over the `RetailVehicleRadioAudio` pair
(SoundManager +0x34, `stopRadio`). `onCameraEnter` on that struct then replays the vehicle-owned word.
`RadioPlayback`'s own `RetailVehicleRadio` (and so its separate `savedStation`) is the stand-in of the
vulkan.cpp call sites; OG-151 retires it when the application binds the canonical vehicle's radio.
`enabled` / `started` (flags344 bits 23 / 24) of the vehicle's struct are not yet written by the
unported OnSpawn / enable.

The integration should replace these calls with the binding above. It should
also drop the `radio->stop()` before a priority loop: `beginCutscene` already
stops the radio track, and the original keeps flag 1 set.

### The radio in the retail session (OG-664)

Without a radio on its SoundManager, `--retail-session` ended four frames after the player entered any car:
`Vehicle::onCameraEnter` 0x30a379 turned the radio on and the next track pick threw "The radio catalog is not attached
to the SoundManager."

**Construction.** `SoundManager::getInstance` 0x2d40cd builds the SoundManager at its first use. The constructor
0x353525 builds the RadioStationController member (call 0x35358a) and then resets the frequency table (0x35359c).
`ApplicationWorld`'s constructor therefore calls `attachRadio(loadRetailRadio(files), randomizer)` on the application's
`RetailAudio`, which has no radio after `recreate`. Neither the original nor the port draws a random number there.

**Update.** `Application::_Update` 0x2d4a01 runs the registered objects in registration order, then the state machine
(0x2d4a38), then the MenuManager (0x2d4a42). The SoundManager is the last registered object. `Application::Init`
registers the EventManager and the CHudManager (0x2d56c0, 0x2d56c8), and `startSoundThread` 0x2d446d the SoundManager
(0x2d44ac) when GSMainMenu starts. `GS3DStuff::unload` takes it out (0x2deafc) and appends it again (0x2deb18). So
`ApplicationWorld::update` calls `audio.update(elapsed)` once per frame, after `RetailWorldHud::update` and before the
session's update.

**Random draws.** `SoundManager::update` 0x353175 draws only when the radio is on, its track has ended and the sounds
are not paused. Each pick draws from the `irr::os::Randomizer` that `SpawnPoint` also uses, before that frame's world
update. A run without a car entry draws nothing here, so its random stream does not move. After a car entry, the spawns
that follow a pick differ from a run without the radio.

**Missing files or device.** A missing or malformed `RadioStation.gmap` or `RadioAds.array` stops the load of the world
with an error, as the session's other required files do. A missing audio device does not: see
[A missing or lost sound device](#a-missing-or-lost-sound-device-og-762).

**Closing the game in a car.** `ApplicationWorld::quit` first applies the EventManager's pending attaches
(`EventManager::refresh` 0x3548d9). AI controllers created since the last raised event wait there.
`AIManager::clean` deletes them, and the exit event of a seated player (raised in `GameObjectManager::Clear`) would then
attach and call the deleted controllers. The original has the same order. Quitting through the in-game menu raises events
first, so only a closed window or an error could reach it. `refresh` calls no receiver and plays nothing; it only moves
the waiting entries into the lists, where `AIManager::clean` finds and detaches them. Open: an exception thrown by a
receiver leaves the EventManager's dispatch depth above 0, and `refresh` then does nothing, so a game that ends on such
an error in a car can still crash after the error.

**Smoke.** `--drive-radio-smoke-test --retail-session` (fresh `--save-dir`) continues from the shipped save, stands the
player beside the nearest empty car, and does the rest with touches on the HUD: enter, accelerate, brake, two swipes on
the Radio, exit, pause and quit to the main menu. It checks the `updateCarInteraction` states, the distance and speed,
the station and track after each swipe, the radio off and the station kept by the car after the exit, and the main menu.
It drives a short, straight way and fails if the car is damaged, because a damaged car shows the clipped car bar of
OG-666. The test `retail_session_drive_radio` runs it. With `OPENGANGSTAR_OG664_CLOSE_IN_CAR=1` (test
`retail_session_close_in_car`) the same smoke closes the game in the car while attaches are waiting, and fails if the
exit event finds a receiver that was attached after the close began.

### Main menu, game and quit (OG-679)

The original has one SoundManager (`SoundManager::getInstance` 0x2d40cd) and one set of Java players for the whole run.

| Change | Original |
| --- | --- |
| Intro movie | `GSMoviePlayer::update`: nativeStopAllSounds, then the video |
| Splash | `GSSplash::update` 0x2e3830: `playLowFpsMusic(29, loop)` once the video has ended; the tap calls `stopLowFpsMusic` (0x2e389a) |
| Main menu opens | `GSMainMenu::ctor`: `Application::startSoundThread` 0x2d446c: `playLowFpsMusic(29, loop)` unless Application +0x98 is set, then +0x98 = 1 |
| New Game, Continue | `GSMainMenu::dtor` 0x2e2fc9: `popAll(true)`, `stopSoundThread` 0x2d4440: `stopLowFpsMusic`, +0x98 = 0 |
| In-game menu | `pauseAllSounds` (every player stops, menu sounds still play), on leaving `resumeAllSounds` and the ambient sound |
| Quit to the main menu | `GS3DStuff::unload` 0x2deaf2..0x2deb2e: both volumes read, `clear`, `init`, volumes set again; no player call. Then `GSMainMenu::ctor` |
| Application resumes | `GlobalResumingUpdate`: `playLowFpsMusic(29, loop)` when the main menu or the splash is on top |
| Session end | `Application::Quit`: `stopSoundThread`; `appDeinit`: nativeStopAllSounds |

`stopLowFpsMusic` 0x353361 is nativeStopAllSounds. So the sound of the New Game button ends as soon as the game starts
to load: that is the original's behaviour. Sound 29 is the main menu's music.

**Port.** `RetailAudio::playLowFpsMusic`, `stopLowFpsMusic`, `startSoundThread` and `stopSoundThread` are those
functions. `RetailAudio::recreate` is unload's `clear` and `init`: the flags, the radio, the car sounds and the cutscene
words start again, the volumes and the playing players stay, and Application +0x98 stays. `RetailAudio::muteOutput`
silences the output of automated runs without touching a volume.

`presentImages` owns the one RetailAudio (`applicationSound`). MenuRuntime borrows it, and through it the CityRender and
every ApplicationWorld. Before, the menu, the CityRender and each ApplicationWorld had their own output: the menu's
music never played, a menu sound ran on for the quarter of a second already queued, and a volume changed in the game did
not reach the main menu.

**Without the focus** (OG-724; STATE_MACHINE.md "Pause and resume"). `GLMediaPlayer.stopAllSounds` ends every player, and
`playLowFpsMusic(29, true)` starts the music of the splash and the main menu again, from its beginning. In a game nothing
is started again: `resumeAllSounds` 0x352dc9 is not reached while a texture reload is pending, which on Android is always.
The radio picks its next track, the pause menu's end starts the ambient sound, and a speech or a loop that a cinematic
had started stays silent, as in the original. The intro movie's sound stands still and goes on
(`IntroMovie::pauseAudio`, `resumeAudio`). `RetailAudio::suspendOutput` and `continueOutput` let the players stand still
and go on, and the time between is none of `isMediaPlaying`'s. Only the tests call them since CityRender went.

`retail_audio_test` (`retail_audio_calls`) and `menu_sound_test` (`menu_sound_assets`) hold the calls and their order over a recording media
backend. `menu_audio_output_test` (`menu_audio_output`) runs the same way (movie, splash, main menu, game, pause, main menu,
game) over a recorded output device and compares every sample with the decoded file: no gap, no repeat, no cut, and
silence where the original stops its players.

### A missing or lost sound device (OG-762)

The original's players belong to Android and cannot lose their output. On Windows a headset is unplugged, a device is
disabled, a remote desktop session changes or the audio service stops. The game goes on in silence and has its sound again
once there is a device. `wave_output.h` holds the devices of the game's sounds and of the intro movie.

- **A player without a device** (`Voice` in retail_audio.cpp) goes on counting its place with the media clock, at its
  pitch and over its loop point. It ends when it would end, a stopped one stops, a new one starts silent. `isMediaPlaying`
  uses the clock alone and never knew a device. So the radio, the car sounds and `playing` take the same course.
- **The return.** The player seeks in its file to the place where it is by then and plays from there: no start from the
  beginning and no catching up. One player a frame gets its device, each at its own place.
- **The helper thread** of each owner makes every call that can take long: open, reset and close. The frame waits for the
  device of a new sound, as it always did (about 7 ms, the first one 50 ms), but not longer than half a second for one
  call: after that the sound goes on in silence and takes the device when it is there. It does not wait for the end of a
  device. While one is missing, the thread tries to open one about once a second. When the owner ends while a call hangs,
  the thread is left alone after half a second and ends after the call, or with the program.
- **What counts as a loss.** Every failure of a waveOut call, whatever its result: a driver may answer a lost device with
  `MMSYSERR_INVALPARAM` or `WAVERR_UNPREPARED`, and Windows itself answers a wrong format with `WAVERR_BADFORMAT`, as it
  does for a device that cannot play a right one. Also a device that takes no buffer to its end for a second although no call fails (0.3 seconds when another
  sound's device is lost). One that has just started has 5 seconds for its first buffer, as a Bluetooth device may need
  long. A long frame, a debugger's stop or the computer's sleep is no standstill: the time between two looks counts as 0.1
  seconds at most. A device that does not close is tried again every second. Buffers that Windows never gives back stay
  allocated, since it may still read them.
- **What stays an error.** A missing or damaged sound file, and a wrong call of the port, which is found before Windows gets
  it: a format that is no whole PCM format, or an empty buffer. A file is read only while it sounds, so damage in the
  middle of one shows after the return.
- **The intro movie** takes its time from its sound track. Without a device that clock runs on by itself, stands still in a
  pause, and the track is heard again from its place. A damaged track is reported, and the movie goes on without it.
- One line on stderr for a loss ("The sound device is lost") and one for the return ("The sound device is back.").

**Another default device while the old one still exists.** Every device is opened as `WAVE_MAPPER`, the default. Microsoft
documents that the wave functions move such streams to the new default device by themselves, also when the old one is
removed and another takes its place
([Stream Routing](https://learn.microsoft.com/en-us/windows/win32/coreaudio/stream-routing)). So the port does nothing
then. This was not tried: it needs a change of the computer's sound settings.

**Tests.** `sound_device_loss` replaces the waveOut calls (`waveOutCalls`, `tests/wave_output_fake.h`): each failure at each
call, no device at the start, five losses, ten minutes without a device, a device that stands still, one that is slow to
start, the computer's sleep, the helper thread with devices that are slow or hang, losses and ends at any time, wrong calls,
and the intro movie. The sounds start and end in the same frames (within 64 ms), the music is at
its place, and no device or buffer stays open. `sound_device_loss_session` compares what the game reports with and without
losses. It uses `OPENGANGSTAR_AUDIO_FAULTS` (off without it; a run with it is an automated one, README.md), a list of
`<call>:<frame>:<result>[*<frames>]`, for example `all:60:noDriver*100`:

- calls: `open`, `close`, `reset`, `pause`, `restart`, `prepare`, `unprepare`, `write`, `position`, `all`;
- results: `error`, `badDeviceId`, `allocated`, `invalHandle`, `noDriver`, `noMem`, `badFormat`, `stillPlaying`;
- frames count the updates of the game's sounds. 0 is before the first one.

## World host sound part (OG-199, K12)

`RetailWorldSound` (`world_host_sound.h/.cpp`) is the K12 part of the world hosts (HOST_INVENTORY.md
K12). The original reaches one SoundManager (`SoundManager::getInstance` 0x2d40cd, application
lifetime). Natively that object is the application's `RetailAudio`. The world session takes it as
`RetailWorldSessionOwners::audio` and composes one `RetailWorldSound` over it
(`RetailWorldSession::sound()`). The part holds no audio state: every word it reads or writes is
RetailAudio's. The K02 session host (world-load step 13) uses the same RetailAudio.

The session feeds `RetailWorldSound` to every part that reaches K12. Before OG-199 these were borrowed
owners:

| Interface | Cluster | Before | Now |
|---|---|---|---|
| `RetailWorldWeaponSound` | K14 weapon hosts | `RetailWorldSessionOwners::weaponSound` | the session's `RetailWorldSound` |
| `RetailVehicleSceneSound` (with `RetailVehicleRadioAudio`) | K08 vehicle scene | `vehicleSceneSound` | the session's `RetailWorldSound` |
| `RetailPlayerSoundPart` | K04 Player host | `playerSound` | the session's `RetailWorldSound` |
| `RetailWorldMissionSound` | K30 mission host | `mission.sound` | the session's `RetailWorldSound` (`mission` is now `RetailWorldSessionMissionOwners`) |
| `RetailWorldAiSound` | K21 AI owner (built by the application before the session) | a test double | a per-call forward to `session.sound()` |
| `RetailNpcSoundPart` | K17 NPC host (built by the application before the session) | a test double | a per-call forward to `session.sound()` |

The rows of other clusters' facades forward to it: `characterPlaySound`, `combatPlaySound`,
`rocketPlaySound`, `rocketObjectPlaySound`, `weaponPlaySound`, `aiCombatPlaySound`, `vehiclePlaySound`,
`vehicleIsSoundPlaying`, `vehicleStopSoundChannel`, `vehicleSetSoundSourcePosition`, `setListener`. The
radio rows are `radioHudHide`, `radioHudShow`, `radioInCinematic` and `radioUpdateCarSounds`.
`RetailWorldVehicleRadioHost` is the `RetailVehicleRadioHost` of one vehicle over these rows.

### Bodies

* **The +0x8c bracket.** Every world caller of playEx writes SoundManager +0x8c = 1, calls
  `playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL)`, then writes +0x8c = 0. Weapon::playDrySound
  0x330a05 is an example; changeRadioStation 0x3539dd and update's radio pick 0x353282 do the same.
  No instruction of the library reads the byte. RetailAudio now carries it (`unknown140()`), and
  `playBracketed`, changeRadioStation and the radio pick of `update(double)` write it.
* **playEx 0x352b69.** Flag 2 gates the call, then
  `nativePlaySoundBig(id, volume * (music ? +0x5c : +0x60), loop)`. It returns 1. This is
  `RetailAudio::play`.
* **stop 0x353375.** Flag 2 gates `nativeStopSoundBig(id)`. The channel and fade arguments are not
  read.
* **isSoundPlaying.** `isSoundPlaying(int)` 0x352c3d and `(int, int)` 0x352c71 check flag 2, then
  the slot table (`CSound::GetStatus` 0x3508f0 <= 1). They are `RetailAudio::isSoundPlaying`.
  `isSoundPlayingCallback` 0x35397d adds `channel >= 0`.
* **setSourcePos 0x35294d.** It checks flag 2, then calls the populated slot's CSound vt+0x18
  `SetPosition` 0x350905, which is `bx lr`. Vehicle::_processAIFlags 0x312642 passes the vehicle
  position unconverted. **setListenerPos 0x352841** is `bx lr`.
* **The radio pair (K08).** `radioStationIndex` is SoundManager +0x34. `stopRadio` is 0x353389.
* **playPriorityAudio 0x3537cd.** beginCutscene, then playEx with no bracket.
* **nativeUnloadAllSounds 0x2d232d.** This is `RetailAudio::stopAll` (MISSIONS.md OG-149).
* **CarSounds callbacks.** `carSoundCallbacks()` is `RetailAudio::carSoundCallbacks()`, the five
  statics Vehicle::RegisterCarSoundsCallbacks 0x3083a5 installs. The K08 part stores this object at
  Vehicle::Load.
* **The radio host.** The original rows are CHudManager::hide 0x323d68 and show 0x3235b0, both on the
  session's K11 RetailWorldHud. `inCinematic` is ScriptManager::isInCinematic 0x33d04d on the session
  host. `updateCarSounds` is Vehicle::UpdateCarSounds 0x30822d of that vehicle (+468 engine pitch
  speed, +368 gear) through the K08 part.
* **RetailSoundSlotHost (RetailAudio::SlotHost).** `playerVolume` is `nativeSetVolumeBig`; this is
  the beginCutscene mute. The constructor 0x353525 builds the CSoundDataPool (+0x18), the
  CStaticSoundsPool (+0x08) and the CMSWavPool (+0x0c), each with 30 entries. But only
  `_getReadySound` 0x353095 installs a slot, and that function has no caller. So no CSound exists,
  and the 9 CSound / pool rows throw, naming the call:
  * CSound vt+0x0c / +0x20 / +0x1c / +0x04 / +0x14;
  * GetStaticSound 0x353d0d and ReleaseStaticSound 0x353be5;
  * `_getSoundData` 0x352f4d + GetStreamingSound;
  * ReleaseSoundData 0x350ab5 + ReleaseStreamingSound.

### Evidence

`port/build/og199/og199_oracle.py` (framework og108_oracle.py) runs the original code over a
SoundManager laid out as the constructor builds it. The table has 274 entries, and ids 0..52 are
music. The `--assets` run checks that this matches the retail Res.array classification. The oracle
executes:

* init, playEx, stop, both isSoundPlaying functions, setSourcePos with a real CSound vtable, and
  setListenerPos;
* playPriorityAudio with no radio, with radio track 17, and with populated music and restricted
  slots;
* stopRadio, on and off;
* the five callbacks;
* Weapon::playDrySound.

It writes `tests/world_host_sound_original.inc` (201 rows).

`world_host_sound` replays every section through each K12 row that reaches it, and checks 755 rows:
13 bracket rows, 4 stop rows, the vehicle and callback isSoundPlaying, the source and listener rows,
the K30 priority row, the K08 radio pair and the callbacks. Two oracle cases are not replayed:

* the original's `nativeStopSoundBig(-1)` of beginCutscene with no radio track (a Java no-op that
  RetailAudio skips);
* the `init flags=0x13` and `alreadyMuted` cases (flag 16 with `s_soundsPlaying` 0). RetailAudio has
  no such state.

`world_host_sound_assets` covers:

* the retail Res.array (274 sounds, 53 music, ids 0..52) and the replay over it;
* every retail id through the bracket, at its bus with +0x8c set during the call;
* every retail radio station through the K08 pair;
* the radio host's HUD and ScriptManager rows over a RetailWorldHud of huds.bsprite
  (`RetailVehicleRadio::onCameraEnter` in and out of a cinematic).

`retail_world_session_assets` checks two things: that `session.sound()` views the application's
RetailAudio, and that the K08 part's CarSounds callbacks are that RetailAudio's.

### What OG-151 must do (vulkan.cpp, not changed here)

* Pass `*CityRender::audio` (the one RetailAudio, created at startup with `attachRadio`) as
  `RetailWorldSessionOwners::audio`. Build no second RetailAudio and no second K12 view.
* Make the application's facades forward their K12 rows to `session.sound()`. That covers
  RetailCharacterHost, RetailCharacterCombatHost, RetailRocketHost, RetailRocketObjectHost,
  RetailVehicleHost (playSound, isSoundPlaying, stopSoundChannel, setSoundSourcePosition) and
  RetailCameraHost::setListener. Give the K21 AI owner and the K17 NPC host a forward to
  `session.sound()` for `RetailWorldAiSound` / `RetailNpcSoundPart`, as the tests do.
* Retire the duplicates below.

### Duplicates that remain (vulkan.cpp / city_view.cpp, OG-151)

* `CityMissionHost` sound rows: soundStop, playPriorityAudio, playSound and unloadAllSounds, through
  `cityMissionAudio`. They skip when there is no audio and swallow `runtime_error`. Replace them
  with `RetailWorldSound`.
* `CityPlayerCarHost::playSound / stopSound`. These have no +0x8c bracket, skip negative ids,
  swallow `runtime_error`, and stop through `playScriptCue`. Replace them with `RetailWorldSound`.
* `CityCameraHost::setListener`. It stores `CityCameraWorld::listenerPosition / LookAt / Up`, a
  native-only copy of a call that the original drops (`setListenerPos` is `bx lr`).
* `RadioPlayback`'s own `RetailVehicleRadio`. Its `savedStation` copies the canonical vehicle's +196,
  and its `carSoundMode` copies RetailVehicleSoundFeed::mode, the vehicle's +0x1c0.
  `RetailVehicleRadio::carSoundMode` is that duplicate word for the stand-in only.
* `RetailAudio::updateV6Engine`'s own RetailCarSounds and RetailVehicleSoundFeed (`carSounds`,
  `v6Feed`). These are the city driver's stand-in for the canonical vehicle's CarSounds (+428) and
  feed. They are RetailAudio members, so removing them changes the vulkan.cpp call site. They stay
  until the application drives canonical vehicles.

## Evidence and tests

* `port/build/reviews/OG-129/og129_oracle.py` (unicorn, reference only) executes
  the retail ARM code for:
  * `SoundManager::SoundManager` over the real `Res.array` names,
  * the callbacks, `playEx`, `setSfxVolume` and `setMusicVolume`,
  * `playPriorityAudio`, `beginCutscene` and `endCutscene`, with empty and
    populated slots,
  * `_getReadySound` and `update`,
  * the four `Vehicle::Init*Sounds` producers,
  * `Vehicle::RegisterCarSoundsCallbacks`,
  * `CarSounds::Init`/`Update` over both the real SoundManager callbacks
    (Android chain down to the JNI endpoints) and an explicit tracking model,
  * `Vehicle::UpdateCarSounds`.

  The libm and EABI soft-float helpers are host IEEE substitutes.
  `gen_vectors.py` writes `tests/retail_sound_oracle_data.cpp`, which only
  `tests/retail_sound_oracle_test.cpp` includes.
* `retail_sound_oracle` (CTest, no data needed) compares the call streams and
  states bit for bit: float volumes, pitches, fade gains and filter state.
* `retail_audio_test <data>` (manual, WaveOut) checks the inventory, player
  reuse, bus pushes, the priority cutscene, the V6 adapter and the radio.
* `GLMediaPlayer` behaviour comes from the baksmali output of the retail
  `classes.dex` (`apktool_2.12.0`, `port/build/reviews/OG-129/apkout`).

## Limitations

* `GLMediaPlayer.isMediaPlaying` is modelled by `WaveOutMediaBackend::mediaPlaying`
  (see [Radio](#radio-og-165)). `RetailAudio::playing` still reports whether a
  voice is alive.
* Pitch: Android has none. `RetailAudio::play(..., pitch)` and `setPitch` are a
  port-only WaveOut capability. No SoundManager or CarSounds path uses them.
* The ringer-mode check in `playSoundBig` (silent or vibrate means no sound)
  is not modelled.
* `RetailAudio::update(double)` runs the slot pass. The city loop in
  `vulkan.cpp` still calls `update()`, which only pumps voices. That is the same
  on Android, where the slot pass never finds a slot.
* The caller should move from `updateV6Engine` to
  `initCarSounds(engine, gear)`, `RetailVehicleSoundFeed::update(enginePitchSpeed,
  gear, ...)` and `endCutscene()` on the map event once that system is ported
  (the `GSFailure` press calls it since OG-455). That change is in `vulkan.cpp`
  and is not part of this task.
