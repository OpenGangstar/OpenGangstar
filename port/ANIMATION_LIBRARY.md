# Complete source actor animation library

`loadCityAnimationLibrary` exposes the original, unclipped source tracks through
the existing BRES reader. `readCityAnimationLibrary` accepts an already decoded
`CityScene` byte owner. Returned data owns its strings/keys and has no pointer
into the temporary file resource. There is no second BRES parser or clock.

The supplied `anim_ingame.bdae` contains **24 tracks, 73,176 keys and 23 target
UIDs**: one Position, one PositionZ and 22 Quaternion tracks. Every track starts
at source time0 and ends at259066, but their internal key counts/times differ.
No clip reconstruction, target deduplication, key resampling or merging is used.

## Source contract

`CityAnimationLibraryTrack` retains:

- `sourceIndex`: original top-level SAnimation array position, independently of
  its UID or target.
- `sourceUid`: SAnimation+0 string; `target`: SChannel+4 target UID. The two
  identities are not interchangeable, and duplicate strings do not merge tracks.
- `transform`: the existing typed translation/translationZ/rotation/scale lane,
  corresponding to actual source properties1/4/5/10. PositionZ's scalar value is
  stored in value[0]; original application writes it to Z of the bound position.
- `interpolationSelector`: the exact sampler word, without renaming numeric
  values as an assumed interpolation enum. Original selector0 suppresses
  interpolation; other selectors permit it subject to animator mode. All24
  supplied selectors are1.
- `inputSourceIndex` and `outputSourceIndex`: the actual selected entries in the
  source array, rather than an assumption that inputs/outputs are always0/1.
- `keys`: all signed int32 source milliseconds and original finite float words,
  including negative times, signed zero and equal adjacent times. Unused native
  value lanes are zero initialized. No clip offset or duration is applied.

`commonCacheMetadata` retains the exact SCollada+12 word (5 in this source).
Actual DefaultFactory plain animator construction uses its nonzero condition
for shared integer key-index scratch. This is separate from interpolation and
does not establish that tracks have common key arrays or common bracket indices.

No period is calculated in the decoder. Original `addAnimationTrack`0x2af67d
converts first/last signed times to float, subtracts in float and updates the
runtime integer length. The runtime must preserve that conversion and detached
unsigned-time modulo behavior. The decoder's endpoints do not replace it with
an integer-duration shortcut or a selected clip's length.

## Shared reader and preserved consumers

`readAnimationChannel` and `readAnimationSamples` are the single internal channel
and indexed-sampler record readers used by both the full source and clipped
paths. The existing 213-entry indexed catalogue, case-insensitive script lookup,
model binding and particle clipping keep their original behavior. OG-379: a
clip channel is no longer a trimmed, rebased copy of the keys inside the clip. It
is the whole library track (every key, signed source milliseconds, source order,
decoded once per library and shared by its clips) plus the clip start
(`CityAnimationChannel::clipStartMs`). A clip-relative time t samples the track at
start + t, because the original binds whole tracks and only maps time:
`CSceneNodeAnimator::applyAnimationValues` 0x2af335 hands every
`CAnimationTrack::applyValue` the timeline's absolute time (CTimelineController+4,
read at 0x2af364; `update` 0x2b2ad9 keeps it in [start, end], a one-shot clamping
to end and a loop wrapping to start + fmodf). So the clip path validates no key
order, keeps tracks with no key inside the clip, and interpolates a clip edge
that falls between two keys across the boundary. The one retail case is
anim_ingame clip 1 (car_close_door_from_inside_hi_left, 500..900), whose end lies
between keys 899 and 1000 on all 24 tracks.

OG-386: a clip is cut from the decoded library, never decoded a second time.
`readCityAnimationLibrary` decodes each SAnimation's keys once into
`CityAnimationLibraryTrack::keys` (a shared, read-only `CityAnimationKeys`);
`cityAnimationCatalog` / the clip readers give every clip channel that same array,
the clip start and the track's sampler selector
(`CityAnimationChannel::interpolationSelector`). The decoded library is the one
owner: there is no per-scene cache keyed by the identity of the BRES bytes.
`RetailActorAnimationGlobals` cuts Character's catalogue from its own decoded
anim_ingame.bdae, so the plain animator's tracks and the clip channels share one
copy. Clip readers therefore apply the library reader's checks (a non-NULL events
track, an animated CImageFileList image and an unported track class stop); none of
the 96 retail clip libraries has one.

OG-389: one decoded owner per load / session. Character::bindAnimation 0x2f23fd
names the library once, `./anim_ingame.bdae` (.rodata 0x41bcb0, passed to
`CColladaDatabase::constructAnimator` 0x298069 at 0x2f241c), and
`CResFileManager::load` 0x2aec78 keeps each loaded resource once by name.
`CityAnimationLibraries` (bres_animation.h) is that name-keyed owner; its
`library(name)` is NULL for a missing file, `require(name)` stops with the loader's
"Missing city asset" error, and the decode runs on the first request.
`RetailColladaAnimatorDatabase` is a `CityAnimationLibraries`, so the DefaultFactory
animators, the Character globals (`RetailActorAnimationGlobals(CityAnimationLibraries&)`)
and the clip readers share one library instance. The session builds its database
before the globals, which require the library at session construction as before.
The renderer load passes one database to `loadCityOpening`, `appendCitySpawnMeshes`
(`loadCitySpawnActors`) and `loadCitySpawnCars`, then keeps it as Vehicle::loadExplosion's
database. The opening's checkpoint and highlight clips are cut from the same owner's
library of their scene, once per scene name rather than once per checkpoint. The
per-consumer decodes (three in the opening / spawn loaders, the globals' own, the
separate catalogue loader and `readClip(const CityScene&)`) are removed.

OG-393: the vehicle libraries use the same owner. Vehicle::Load 0x30ff41 passes the
Car door texts (+132 / +172, stored at Vehicle +0x300 / +0x304) to
`constructAnimator(char const*, factory)` 0x298068 (calls at 0x310188 / 0x310196),
which is `CResFileManager::load` 0x2aec78. `loadCityDoorClips(CityAnimationLibraries&,
path)` cuts the clips from `require(path)`, so each door library is decoded once per
load for the opening's placed car and every SpawnPoint car that names it. A missing
file stops with the loader's message; the original dereferences the NULL animator at
0x3101aa. The effect scenes reach the same manager: `./p_smoke_00.bdae` and
`./p_fire_00.bdae` (.rodata 0x41f6dc / 0x41f6f0) through `SceneNodeManager::Pool::extend`
0x3225bc -> `constructScene(name, factory)` 0x297ddc, and `./p_explosion_00.bdae`
(0x4271cc) through `Explosion::loadExplosion` 0x32f669 -> `constructScene(name, true,
factory)` 0x297e45. Both call `CResFileManager::load` (0x297df8 / 0x297e64), and
`constructScene(bool) const` 0x297d8d builds the scene's animator from that resource.
`readCityParticleClip(CityAnimationLibraries&, scene)` therefore cuts the clip from
`require(scene.path)`. The renderer loads the effect scenes under the original names
and passes its load database. `cityParticleClip(library, scene)` is only the cut, with
no decode. The per-record and per-call decodes are removed.

The owner's keys are the exact request names, as in the original. `CResFileManager::get`
0x2aea68 builds its key with the file system's vtable +0x20 (0x2aeaac), which is
`getAbsolutePath` (word 0x4a62d4 of `vtable for CCustomFileSystem` 0x4a62a8 is
`CCustomFileSystem::getAbsolutePath` 0x2d6884; `irr::io::CFileSystem`'s slot is
0x1d37d8). Both only copy the input string (`core::string::operator=` 0x1c4e54), with
no case folding and no "./" handling. The lookup is
`core::map<stringc, CResFile*>::find` 0x2ad0f4, a byte compare. So `./a.bdae` and
`a.bdae` are two resources in the original too. The effect scenes are still read once
for the scene (`loadCityScene`) and once for the owner's library; the original reads
the file once for both. Merging them needs an owner of the scene bytes as well.

OG-386 time mapping. The original has two: with a timeline the time is
CTimelineController+4 (0x2af364, no modulo); detached it is the unsigned time %
period (`__aeabi_uidivmod` 0x2af422). `RetailColladaAnimator::applyAnimationValues`
models both (`detachedTime`, `applyAt`). Character's animator is the detached one
(`RetailActorPose`), and every production `advanceRetailAnimation` call passes it,
so Character samples go through `detachedTime`. Clip channels themselves are
bound to no animator: their samplers (`sampleRetailAnimationChannel`, city_view's
staged `sample`) take the absolute time as handed. The detached path is oracle
checked against 0x2af67d / 0x2af335 (port/build/reviews/OG-386/og386_clip.py).
The weighted applyValue (vt+0x54, 0x28d89d) is not reachable in the original:
nothing but the CSceneNodeAnimator constructors (1.0f: C1 at 0x2af828, literal
0x2af8c8; C2 at 0x2af5d8, literal 0x2af674) writes the weight +0x30.

The complete reader's bounded domain is one sampler/channel per top-level
animation, no nested animation records, signed-time source type4 and float-value
source type6. It validates spans, source indices and component counts through the
existing checked reader. Empty tracks, decreasing times and unsupported record
shapes fail explicitly. Equal times are retained. OG-376 / OG-379: decreasing
times are accepted on both paths and sample through the original search
(`retailAnimationKeyIndex` / `retailAnimationBracket` in retail_animation.h).

Since OG-169 the reader follows the original class choice of
CColladaDatabase::constructAnimation 0x297495 (jump table 0x40eed8), which
constructAnimator() const 0x297c51 applies to every SAnimation:

- Properties 1/4/5/10 are the transform tracks above.
- Property 20 is CVisibility (`CityAnimationTransform::visibility`, one float
  lane; apply shows the node when the selected key is >= 1.0f).
- The properties whose case returns NULL (0, 6..8, 17..19, 27, 62..256 and above
  261) are skipped, as the original skips them. `animationCount` keeps the
  root+16 count, and each track keeps its source index.
- Every other property builds an animation_track class that is not ported and
  is rejected.
- A non-NULL events track (root+24; setEventsTrack 0x294049) and an animated
  CImageFileList image (SImage+12 == 1) are rejected.
- The clip records (root+28/+32) are retained as `clips`.
- Non-finite key values are rejected by `BresReader::scalar`. The original copies
  key words unchecked, so this is a native domain limit, not original behaviour;
  the retail data has none.

The clip readers keep the visibility tracks since OG-589 (see below), with one staged
exception: `cityParticleClip`.

### OG-538: the shared clip cut keeps every float-keyed class

`constructAnimator() const` 0x297c51 has no per-clip filter: the loop at
0x297cc4..0x297cf6 calls `constructAnimation(i)` 0x297c3d for every root+16
SAnimation and hands each non-NULL track to `addAnimationTrack` 0x2af67d. The
clip records (root+28/+32) only bound the timeline. `readClipIndexed`
(bres_animation.cpp) still keeps the four transform classes (1/4/5/10) only.

`cutRetailAnimationClip` (retail_animation.h) is the shared cut that reader
should delegate to. It keeps every class whose keys are floats, in library
order, each the whole track plus the clip start:

- Node tracks bind to the model node the target names: CPosition, CPositionX /
  Y / Z, the quaternion, CScale and CVisibility.
- CFloat tracks (28..46) bind to the node holding the emitter the target names.
- Material colour tracks (21..25) stay library-only. Their byte keys and base
  word live in `CityAnimationLibraryTrack::color`, which `CityAnimationChannel`
  cannot hold. `RetailColladaAnimator` and `readCityColorAnimationTracks` read
  them there.

The channel sampler follows the animator. A CVisibility channel applies key k
alone (`CVisibility::applyKeyBasedValue` 0x296129 / 0x296141).
`applyRetailAnimationChannel` writes CPositionX / Y to lanes +0 / +4 and
CVisibility to `RetailAnimationPoseTransform::visible`. It throws for CFloat and
colour channels, which do not write a node pose.

Census of the retail assets (`retail_collada_animator_test --assets`, and the raw
SChannel audit in `port/build/reviews/OG-538/arm/`): 435 clips. The current cut
drops 21 channels over 9 scenes:

- CVisibility: anim_car_explode (4 wheel tracks x 2 clips) and cop_lights (2).
- CPositionX: beretta_flash (1).
- CFloat: p_explosion_00 (5) and one each in p_blood_00, p_fire_00, p_sand_00,
  p_sand_01 and p_smoke_00.

Material colour tracks are left out of the cut by design. They are in
car_light_00/01, p_explosion_00, p_fire_00, p_sand_00/01 and p_smoke_00.

Every consumer of these scenes reads the dropped tracks another way today:

- anim_car_explode: the full `RetailColladaAnimator` (OG-511).
- cop_lights: `readCityCopLightsClip` appends its CVisibility tracks (OG-531).
- beretta_flash: the weapon effects' `RetailColladaAnimator`.
- CFloat: the emitter's own `CityParticleEmitter::tracks`.
- Colour: `readCityColorAnimationTracks`.

So no scene renders differently yet. Two follow-ups are open, in files outside
OG-538's ownership:

- bres_animation.cpp: make `readClipIndexed` delegate to `cutRetailAnimationClip`,
  and give `bindCityAnimationTracks` the cut's binding rule (a CFloat channel
  binds to the node holding its emitter, not a node of the emitter's name).
  Today it rebinds by node name only, so a CFloat channel of a catalog cut with
  no model would lose its node. No door or actor library holds a CFloat track.
- city_view.cpp: drop the CVisibility append in `readCityCopLightsClip`, and
  give `applyAnimationChannel` the CPositionX / Y and CVisibility cases.

### OG-589: the CityAssets clip reader is the shared cut

This closes the first follow-up of OG-538 and supersedes its "current cut" wording.

- `readClipIndexed` (bres_animation.cpp) delegates to `cutRetailAnimationClip`; its
  own four-class copy is deleted. Every CityAssets clip (actors, doors,
  highlights, checkpoints, effects, the actor catalogue) now holds each library
  track but the material colour ones.
- `retailAnimationTargetNode` (retail_animation.h) is the one binding rule: the
  node of the target's name, or for a CFloat track the node holding that emitter.
  The cut and `bindCityAnimationTracks` both call it.
- `cityParticleClip` leaves CVisibility channels out, as a staged exception.
  `readCityCopLightsClip` (city_view.cpp) still appends the two cop_lights tracks
  itself, so keeping both would bind each track twice. The exception goes together
  with that append.

`applyAnimationChannel` (city_view.cpp) still has no case for CPositionX / Y and
CFloat, so the channels a clip gained move nothing there. The clips that gained
some are p_explosion_00, p_fire_00 and p_smoke_00 (CFloat, which the emitter reads
from `CityParticleEmitter::tracks`). beretta_flash (CPositionX) and
anim_car_explode (CVisibility) are not drawn through a CityAssets clip. The
remaining city_view / vulkan changes are in
`port/build/reviews/OG-589/OG-589-followup-city_view.patch`.

## Original validation

Original ELF SHA256:
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`.
Source/order and plain-animator evidence: database constructAnimator0x297c51,
constructAnimation0x297495, DefaultFactory createAnimator0x29d395,
addAnimationTrack0x2af67d, applyAnimationValues0x2af335 and detached timeline
setter0x288249. OG056 establishes this actual Player path separately from
AnimatorSet/Blender behavior.

`animation_library_test` covers full signed/duplicate time preservation, all four
typed lanes, raw selectors/source identities, indexed sources, malformed inputs
and a clipped particle/casefold compatibility fixture. Its optional arguments
are an asset directory and binary dump destination. Actual-source tests validate
the24/73176/23 inventory and retain213 catalogue entries and original indexed
intervals.

Ignored `port/build/OG-060-reference.py` compares every key/time/value word and
metadata field with the raw BRES independently. It then executes actual original
typed track construction for every native-decoded record and the actual default
plain animator. It verifies source order/target URI, default weight/mode,
period259066, detached unsigned wrapping, all untouched value lanes, exact-key
bits and first-slot common scratch even with a NULL first target. Ten time
profiles produce240 actual apply/direct-unweighted-get comparisons per build.

The reference supplies resolved runtime SAnimation/sampler pointers, native
destination buffers and allocation/memory/AEABI/scalar math imports. Actual
original track factories, animator constructors, add-track, binding-slot lookup
and application execute. This is not original resource-file I/O, a shipped ARM
dependency, Android libm bit-equivalence or a full native pose implementation.
Release/Debug full build/regression details are in the submission report.

The retained live scene binder, pose application, controller/body order and
renderer/CPU skinning still require their actual native implementations. This
library supplies the immutable source data those systems need; it adds no empty
host, dummy animator or guessed playback behavior. No manual gameplay is used.
