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
  0x2ebb31. They are not ported, so `RetailAudio::endCutscene()` is an explicit
  input.
* `GLMediaPlayer` has no priority or voice stealing. Each id has its own player.

`radioTrack` stays -1 in the port because the station player is the separate
`RadioPlayback` (`retail_radio.*`). `stop(-1)` is a Java no-op, so the port does
not call it.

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

* Radio scheduling inside `SoundManager` (`_getRadioTrack`, `playRadio`,
  `changeRadioStation` and the radio branch of `update`) remains in
  `retail_radio.*`. That module is outside this task, so `radioTrack` is -1 here.
* `GLMediaPlayer.isMediaPlaying` measures time with a wall-clock duration
  (`now - beginPlay < getDuration()`). It only drives that radio branch and is
  not modelled. `RetailAudio::playing` reports whether a voice is alive.
* Pitch: Android has none. `RetailAudio::play(..., pitch)` and `setPitch` are a
  port-only WaveOut capability. No SoundManager or CarSounds path uses them.
* The ringer-mode check in `playSoundBig` (silent or vibrate means no sound)
  is not modelled.
* `RetailAudio::update(double)` runs the slot pass. The city loop in
  `vulkan.cpp` still calls `update()`, which only pumps voices. That is the same
  on Android, where the slot pass never finds a slot.
* The caller should move from `updateV6Engine` to
  `initCarSounds(engine, gear)`, `RetailVehicleSoundFeed::update(enginePitchSpeed,
  gear, ...)` and `endCutscene()` on the `GSFailure`/map events once those
  systems are ported. That change is in `vulkan.cpp` and is not part of this task.
