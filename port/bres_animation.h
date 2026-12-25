#pragma once

// The animation libraries of BRES scenes: whole tracks, the clips cut from them and one decoded copy per file.

#include "bres_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class CityAnimationLibraries;
class FileSystemBase;

struct CityAnimationKey {
    int32_t timeMs; // OG-379: signed source milliseconds of the whole library track
    std::array<float, 4> value;
};

// OG-379: a clipped channel's keys are the whole library track (every key of its SAnimation, signed
// source times, in source order), shared by every clip read from that library. The original binds the
// whole track and only maps time: CSceneNodeAnimator::applyAnimationValues 0x2af335 hands each
// CAnimationTrack::applyValue the timeline's absolute time (CTimelineController+4, 0x2af364), so a
// clip is only its start (CityAnimationChannel::clipStartMs). Read-only, vector-like access.
// OG-386: the one decoded copy of a track's keys. readCityAnimationLibrary decodes each SAnimation once
// into CityAnimationLibraryTrack::keys; every clip channel cut from that library (cityAnimationClip)
// shares the same array, so a library and its clips never hold two copies.
class CityAnimationKeys {
  public:
    using value_type = CityAnimationKey;
    using const_iterator = std::vector<CityAnimationKey>::const_iterator;
    CityAnimationKeys() = default;
    CityAnimationKeys(std::initializer_list<CityAnimationKey> keys)
        : shared(std::make_shared<const std::vector<CityAnimationKey>>(keys)) {}
    explicit CityAnimationKeys(std::shared_ptr<const std::vector<CityAnimationKey>> keys) : shared(std::move(keys)) {}
    explicit CityAnimationKeys(std::vector<CityAnimationKey> keys)
        : shared(std::make_shared<const std::vector<CityAnimationKey>>(std::move(keys))) {}
    std::vector<CityAnimationKey> copy() const { return all(); } // an editable copy (fixtures)
    size_t size() const { return shared ? shared->size() : 0; }
    bool empty() const { return size() == 0; }
    const CityAnimationKey& operator[](size_t index) const { return (*shared)[index]; }
    const CityAnimationKey& front() const { return shared->front(); }
    const CityAnimationKey& back() const { return shared->back(); }
    const_iterator begin() const { return all().begin(); }
    const_iterator end() const { return all().end(); }
  private:
    const std::vector<CityAnimationKey>& all() const
    {
        static const std::vector<CityAnimationKey> none;
        return shared ? *shared : none;
    }
    std::shared_ptr<const std::vector<CityAnimationKey>> shared;
};

// OG-169: `visibility` is the full-library CVisibility track (SChannel property 20,
// one float lane; key value >= 1.0f shows the node).
// translationX / translationY (OG-191): CPositionX / CPositionY (SChannel property 2 / 3).
// OG-246: materialColor (CColorCommonVirtual diffuse classes, SChannel properties 21..25) and
// emitterParameter (CFloat, properties 28..32 / 34..38 / 40..46): the plain animator binds them to a
// root library material and to an IParticleContext parameter (forceBind 0x2b3614).
// OG-589: a clip (cutRetailAnimationClip) carries every class but materialColor, whose byte keys stay in
// the library track (CityAnimationLibraryTrack::color).
enum class CityAnimationTransform { translation, translationZ, rotation, scale, visibility, translationX, translationY,
                                    materialColor, emitterParameter };

struct CityAnimationChannel {
    std::optional<size_t> node;
    CityAnimationTransform transform;
    CityAnimationKeys keys; // OG-379: the whole library track, not a trimmed copy
    std::string target;
    // OG-379: the clip's signed source start (SLibraryAnimationClips record +4). A clip-relative time t
    // samples the whole track at clipStartMs + t, as the original timeline / Character clock hand it.
    int32_t clipStartMs = 0;
    // OG-386: the track's sampler word 0 (SAnimation+0x10, CityAnimationLibraryTrack::interpolationSelector).
    // CAnimationTrack::applyValue 0x28da89 / 0x28dc6d interpolate only when the animator's flag (mode != 1)
    // is set AND this word is nonzero (`ldr r3, [r12]; cmp r3, #0`, 0x28d91e in the weighted 0x28d89d).
    // Every retail transform track carries 1 (165 of 165 in the clip libraries), the default here.
    uint32_t interpolationSelector = 1;
};

struct CityAnimationSource {
    uint32_t index;
    int32_t startMs, endMs;
};

struct CityAnimationClip {
    std::string name;
    uint32_t durationMs;
    std::vector<CityAnimationChannel> channels;
    std::optional<CityAnimationSource> source; // Original indexed range, not a name-derived identity.
};

// OG-132: original Collada material color tracks. CColladaDatabase::constructAnimation
// 0x297495 selects a CColorCommonVirtual track for SChannel properties 21..25 (material
// diffuse: whole SColor, red, green, blue, alpha). Value sources are type 1 bytes: four per key
// (SColor bytes 0..3: red, green, blue, alpha as GL reads them) for property 21, one per key otherwise. Times stay signed
// source milliseconds. `baseWord` is the 32-bit word the original copies from
// *(SAnimation+0x20) before it writes the key bytes; when that word is itself a BRES
// relocation (`baseRelocated`) its runtime value is the load address plus `baseWord`.
struct CityColorAnimationKey {
    int32_t timeMs;
    std::array<uint8_t, 4> value; // full SColor bytes, or value[0] for a component track
};

struct CityColorAnimationTrack {
    uint32_t sourceIndex;
    std::string sourceUid, target;
    uint32_t property;              // SChannel+8: 21 color, 22 red, 23 green, 24 blue, 25 alpha
    uint32_t interpolationSelector; // sampler word 0
    uint32_t baseWord;
    bool baseRelocated;
    std::vector<CityColorAnimationKey> keys;
};

// Every material color track (properties 21..25) of the scene, in source order.
std::vector<CityColorAnimationTrack> readCityColorAnimationTracks(const CityScene& scene);

// Unclipped source data for the original plain animator. Times remain signed
// source milliseconds; neither clip rebasing nor a second animation clock is
// applied. Source order/UID and target UID are separate identities.
// OG-386: one key type for library tracks and the clip channels that share their arrays.
using CityAnimationLibraryKey = CityAnimationKey;

struct CityAnimationLibraryTrack {
    uint32_t sourceIndex;
    std::string sourceUid, target;
    CityAnimationTransform transform;
    uint32_t interpolationSelector;
    uint32_t inputSourceIndex, outputSourceIndex;
    CityAnimationKeys keys; // OG-386: the one decoded array, shared with the clip channels cut from it
    // OG-246: SChannel+8 (the constructAnimation 0x297495 / forceBind 0x2b3614 selector).
    uint32_t property = 0;
    // OG-246: a materialColor track's byte keys and base word (keys above then carry the same
    // times with zero values, for the shared key search and addAnimationTrack range).
    std::optional<CityColorAnimationTrack> color;
};

struct CityAnimationLibrary {
    std::string path;
    // Exact SCollada+12 word. The original plain animator uses nonzero to
    // select shared key-index scratch; this is not an interpolation selector.
    uint32_t commonCacheMetadata;
    std::vector<CityAnimationLibraryTrack> tracks;
    // OG-169: root+16 SAnimation count, including the records whose class
    // constructAnimation 0x297495 maps to NULL (those have no track above).
    uint32_t animationCount = 0;
    // OG-169: root+28/+32 SLibraryAnimationClips in source order (name, the signed
    // source range; no channels). The CSceneNodeAnimator ctor attaches them to its
    // CTimelineController.
    std::vector<CityAnimationClip> clips;
    // OG-246: the decoded BRES image, retained only when a materialColor track's base word is a
    // relocation. CResFileManager relocates it by the resource's load address, so the original
    // component track copies the low bytes of a pointer into its record; the native counterpart is
    // the address of the same record in this retained image (retailColorTrackBaseWord).
    std::shared_ptr<const std::vector<unsigned char>> image;
};

// OG-393: an effect scene's AUTO_SceneAnims_Range clip. The original loads p_smoke_00 / p_fire_00
// (SceneNodeManager::Pool::extend 0x3225bc -> constructScene(name, factory) 0x297ddc) and p_explosion_00
// (Explosion::loadExplosion 0x32f669 -> constructScene(name, true, factory) 0x297e45) through
// CResFileManager::load 0x2aec78, and constructScene(bool) const 0x297d8d builds the scene's animator
// from that same named resource. So the clip is cut from the load's one library of `scene.path`
// (CityAnimationLibraries::require), bound to the caller's (post-processed) scene nodes.
CityAnimationClip readCityParticleClip(CityAnimationLibraries& libraries, const CityScene& scene);
// The cut itself, from an already decoded `library` of `scene` (no decode here).
CityAnimationClip cityParticleClip(const CityAnimationLibrary& library, const CityScene& scene);
// Exact source-order/index catalogue. Names retain source case and duplicates;
// legacy script-name lookup remains separate and case-insensitive.
std::vector<CityAnimationClip> loadCityAnimationCatalog(FileSystemBase& assets, const std::string& path);
// OG-386: the same catalogue cut from an already decoded library: every clip's channels share the
// library's track arrays (CityAnimationLibraryTrack::keys), so no second decoded copy exists.
std::vector<CityAnimationClip> cityAnimationCatalog(const CityAnimationLibrary& library);
// The SCollada animation library that CColladaDatabase::constructAnimator() const
// 0x297c51 reads (OG-169): every SAnimation in source order through the class of
// constructAnimation 0x297495 (jump table 0x40eed8). Properties 1/4/5/10 are the
// transform classes, 20 is CVisibility; the NULL cases (0, 6..8, 17..19, 27,
// 62..256, above 261) are skipped as the original skips them; every other class
// is rejected. Also rejects a non-NULL events track (root+24, setEventsTrack /
// event dispatch unported) and an animated CImageFileList image (SImage+12 == 1).
// Non-finite key values are rejected: the original copies them unchecked, but
// every native sampler (validateLibraryTrack, slerp) rejects them; the retail
// data has none.
CityAnimationLibrary readCityAnimationLibrary(const CityScene& scene);
CityAnimationLibrary loadCityAnimationLibrary(FileSystemBase& assets, const std::string& path);

// Character::bindAnimation 0x2f23fd's resource literal (.rodata 0x41bcb0), the only name the original
// gives the global actor animation library: CColladaDatabase::constructAnimator 0x298069 at 0x2f241c.
inline constexpr char retailActorAnimationResource[] = "./anim_ingame.bdae";

// OG-389: the decoded animation libraries of one load / session, keyed by resource name, as
// CResFileManager::load 0x2aec78 keeps each loaded resource once (CColladaDatabase::constructAnimator
// 0x298069 reaches it). Every consumer of a library (the Character globals, the opening / spawn clip
// readers, the DefaultFactory animators of RetailColladaAnimatorDatabase, which is this owner) asks the
// one instance, so a library is decoded once and every consumer sees the same immutable object. The
// decode runs on the first request, so a strict reader error surfaces where that consumer first needs
// the library.
class CityAnimationLibraries {
  public:
    explicit CityAnimationLibraries(FileSystemBase& files) : files(files) {}
    // NULL for a missing file (CResFileManager::load 0x2aec78 returns NULL); otherwise the one decoded,
    // immutable library of that name.
    std::shared_ptr<const CityAnimationLibrary> library(const std::string& name);
    // A library the caller cannot run without: a missing file throws as loadBres does.
    const std::shared_ptr<const CityAnimationLibrary>& require(const std::string& name);

  protected:
    FileSystemBase& files;

  private:
    std::map<std::string, std::shared_ptr<const CityAnimationLibrary>> loaded;
};

// OG-393: a car's door library (Car text +132 / +172). Vehicle::Load 0x30ff41 passes each to
// CColladaDatabase::constructAnimator(char const*, factory) 0x298068 (calls at 0x310188 / 0x310196),
// i.e. CResFileManager::load 0x2aec78: one decoded library per name, shared by every vehicle record
// that names it. The clips are cut from the load's owner; a missing file stops in `require` with the
// loader's message (the original dereferences the NULL animator at 0x3101aa).
std::vector<CityAnimationClip> loadCityDoorClips(CityAnimationLibraries& libraries, const std::string& path);
void bindCityAnimationTracks(std::vector<CityAnimationClip>& clips, const CityScene& model);

// The clip `index` of `library` under `name`; without a `model` its channels stay unbound.
CityAnimationClip readClipIndexed(const CityAnimationLibrary& library, const CityScene* model, uint32_t index,
                                  const std::string& name, bool allowEmpty);
// The first clip of that name, letter case ignored; a missing or empty one throws.
CityAnimationClip readClip(const CityAnimationLibrary& library, const CityScene* model, const std::string& name,
                           bool allowEmpty = false);
