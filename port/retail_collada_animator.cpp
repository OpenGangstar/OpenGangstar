#include "retail_collada_animator.h"

#include "filesystem.h"
#include "retail_actor_deformation.h"
#include "retail_animation.h"

#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {
std::string_view cString(const std::string &value) {
    const std::string_view view(value);
    return view.substr(0, view.find('\0'));
}
// __aeabi_f2iz of a float the caller already proved finite and in range.
std::int32_t floatToInt(float value) {
    if (!std::isfinite(value) || double(value) >= 2147483648.0 || double(value) < -2147483648.0)
        throw std::runtime_error("Original animator length exceeds supported int32 conversion.");
    return static_cast<std::int32_t>(value);
}

// forceBind 0x2b3614 jump table 0x40f758: the CFloat cases' parameter names (GOT-relative strings).
constexpr RetailEmitterParameter emitterParameters[] = {
    {28, "BirthRate", 0x2b39ec, &RetailParticleSettings::birthRate},
    {29, "TargetSize", 0x2b39c4, &RetailParticleSettings::targetSize},
    {30, "SizeVariation", 0x2b399c, &RetailParticleSettings::sizeVariation},
    {31, "Speed", 0x2b391a, &RetailParticleSettings::speed},
    {32, "SpeedVariation", 0x2b38f2, &RetailParticleSettings::speedVariation},
    {34, "DirectionVariation", 0x2b38a2, &RetailParticleSettings::directionVariation},
    {35, "SpinTime", 0x2b387a, nullptr},
    {36, "SpinVariation", 0x2b3852, nullptr},
    {37, "SpinPhase", 0x2b382a, nullptr},
    {38, "SpinPhaseVariation", 0x2b3802, nullptr},
    {40, "SpinAxisVariation", 0x2b37b2, nullptr},
    {41, "AnimOffset", 0x2b378a, &RetailParticleSettings::animOffset},
    {42, "AnimOffsetVariation", 0x2b3762, &RetailParticleSettings::animOffsetVariation},
    {43, "AnimLength", 0x2b373a, &RetailParticleSettings::animLength},
    {44, "AnimLengthVariation", 0x2b3712, &RetailParticleSettings::animLengthVariation},
    {45, "AnimScaleMultiplier", 0x2b36ec, &RetailParticleSettings::animScale},
    {46, "AnimScaleMultiplierVariation", 0x2b36c6, &RetailParticleSettings::animScaleVariation},
};

std::string hexWord(std::uint32_t value) {
    static const char digits[] = "0123456789abcdef";
    std::string out = "0x";
    bool started = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const auto digit = (value >> shift) & 15u;
        if (digit || started || !shift) {
            out += digits[digit];
            started = true;
        }
    }
    return out;
}

RetailActorScene &boundRootScene(RetailActorSceneNode &root, const CityAnimationLibraryTrack &track) {
    // forceBind 0x2b363e: `root - 0x64`, the IRootSceneNode of the bound ISceneNode.
    auto *scene = root.rootScene();
    if (!scene)
        throw std::logic_error("CSceneNodeAnimator::forceBind 0x2b363e casts its bound node to IRootSceneNode for the "
                               "material / emitter track '" + track.sourceUid + "'; the bound node '" + root.uid() +
                               "' is not a scene root.");
    return *scene;
}
} // namespace

const RetailEmitterParameter *retailEmitterParameter(std::uint32_t property) {
    for (const auto &entry : emitterParameters)
        if (entry.property == property)
            return &entry;
    return nullptr;
}

std::shared_ptr<RetailColladaAnimator>
RetailColladaAnimator::create(std::shared_ptr<const CityAnimationLibrary> source) {
    if (!source)
        throw std::invalid_argument("Collada animator requires its decoded animation library.");
    if (source->clips.empty())
        throw std::runtime_error("CSceneNodeAnimator ctor 0x2af7c9 with an empty clip library calls "
                                 "setRange with its unwritten +0x38/+0x3c words: not claimed (" +
                                 source->path + ").");
    // Ctor 0x2af7c9: new CTimelineController 0x2b2a5c, +0x30 = library, setClip(0)
    // (vt+0x10), then setTimelineCtrl and the local drop.
    auto clips = std::shared_ptr<const RetailTimeline::Clips>(source, &source->clips);
    auto controller = std::make_shared<RetailTimeline>(std::move(clips));
    controller->setClip(0);
    return std::shared_ptr<RetailColladaAnimator>(new RetailColladaAnimator(std::move(source), std::move(controller)));
}

RetailColladaAnimator::RetailColladaAnimator(std::shared_ptr<const CityAnimationLibrary> source,
                                             std::shared_ptr<RetailTimeline> timeline)
    : library(std::move(source)), attachedTimeline(std::move(timeline)) {
    if (!library || library->tracks.empty())
        throw std::invalid_argument("CSceneNodeAnimator requires its original source library with at least one "
                                    "track (applyAnimationValues reads the unwritten +0x58 word otherwise).");
    // addAnimationTrack 0x2af67d, once per track in source order.
    bool first = true;
    for (const auto &track : library->tracks) {
        // OG-246: the two classes' construction domain (constructAnimation 0x297495).
        if (track.transform == CityAnimationTransform::materialColor &&
            (!track.color || track.color->property != track.property || track.property < 21 || track.property > 25))
            throw std::invalid_argument("CColorCommonVirtual material track without its decoded color keys.");
        if (track.transform == CityAnimationTransform::emitterParameter) {
            const auto *parameter = retailEmitterParameter(track.property);
            if (!parameter)
                throw std::invalid_argument("CFloat track of a property outside constructAnimation 0x2978e2's cases.");
            if (!parameter->field)
                throw std::runtime_error(
                    "CFloat (vtable 0x4996b8) track '" + track.sourceUid + "' of " + library->path +
                    " binds IParticleContext parameter '" + parameter->name + "' (forceBind " +
                    hexWord(parameter->bindCase) +
                    "): the PSpin model that owns it is not ported (RetailParticleSettings has no such field).");
        }
        (void)selectRetailAnimationLibraryKey(track, 0); // validates the key domain
        const float begin = float(track.keys.front().timeMs), end = float(track.keys.back().timeMs);
        const float span = end - begin;
        if (first) { // used <= 1 (0x2af766)
            rangeStart = floatToInt(begin);
            rangeEnd = floatToInt(end);
            period = std::uint32_t(floatToInt(span));
            first = false;
        } else {
            if (float(rangeStart) > begin) // 0x2af6c8
                rangeStart = floatToInt(begin);
            if (float(rangeEnd) > end) // 0x2af6fa: the literal compare keeps the smaller last time
                rangeEnd = floatToInt(end);
            if (!(float(std::int32_t(period)) > span)) // 0x2af73c
                period = std::uint32_t(floatToInt(span));
        }
        // Tail 0x2af746: getTimelineCtrl()->setRange(+0x38, +0x3c).
        if (attachedTimeline)
            attachedTimeline->setRange(rangeStart, rangeEnd);
    }
    bindings.resize(library->tracks.size());
}

void RetailColladaAnimator::setTimeline(std::shared_ptr<RetailTimeline> timeline) {
    // setTimelineCtrl 0x288249 drops the prior attachment before taking the new one.
    attachedTimeline.reset();
    attachedTimeline = std::move(timeline);
}

void RetailColladaAnimator::onBind(RetailActorSceneNode &node) {
    validateBind(node);
    if (root == &node)
        return; // Original same-root bind does not repair targets.
    root = &node;
    forceBind();
}

void RetailColladaAnimator::forceBind() {
    prepareForceBind();
    if (!root)
        throw std::logic_error("CSceneNodeAnimator forceBind without a bound root.");
    const auto retained = shared_from_this();
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        auto &slot = bindings[i];
        const auto &track = library->tracks[i];
        slot.clear();
        const auto wanted = cString(track.target);
        if (track.transform == CityAnimationTransform::materialColor) {
            // 0x2b3690: getLibraryEffect 0x2b34a5, then CMaterial::get() 0x2a2625.
            auto &scene = boundRootScene(*root, track);
            for (const auto &material : scene.materialLibrary()) {
                if (material->effectUid().empty())
                    throw std::runtime_error("IRootSceneNode::getLibraryEffect 0x2b34a5 compares a NULL SEffect UID "
                                             "(strcmp dereferences it) in " + library->path + ".");
                if (cString(material->effectUid()) == wanted) {
                    slot.material = &material->state();
                    slot.records = scene.recordLifetime();
                    break;
                }
            }
            continue; // NULL: setTarget is skipped, the slot stays NULL (0x2b369e).
        }
        if (track.transform == CityAnimationTransform::emitterParameter) {
            // 0x2b36c6..0x2b3a28: getParticleSystem 0x2b31a5, then the parameter map entry.
            auto &scene = boundRootScene(*root, track);
            const auto *parameter = retailEmitterParameter(track.property);
            for (auto *node : scene.particleSystems())
                if (cString(node->particleSystem()->emitterName()) == wanted) {
                    slot.parameter = &(node->particleSystem()->system().settings.*(parameter->field));
                    slot.records = scene.recordLifetime();
                    break;
                }
            continue;
        }
        slot.node = root->findUid(track.target);
        if (!slot.node)
            continue; // setTarget(i, NULL): source-order NULL slot.
        switch (track.transform) {
        case CityAnimationTransform::translation:
        case CityAnimationTransform::translationX: // OG-191: CPositionX / CPositionY bind as CPositionZ
        case CityAnimationTransform::translationY:
        case CityAnimationTransform::translationZ: slot.vector = &slot.node->animationPosition(retained); break;
        case CityAnimationTransform::rotation: slot.quaternion = &slot.node->animationRotation(retained); break;
        case CityAnimationTransform::scale: slot.vector = &slot.node->animationScale(retained); break;
        case CityAnimationTransform::visibility: slot.node->addBoundAnimator(retained); break;
        case CityAnimationTransform::materialColor:
        case CityAnimationTransform::emitterParameter: break; // bound above
        }
    }
}

void RetailColladaAnimator::onUnbind(RetailActorSceneNode &node) noexcept {
    // Literal forceUnbind uses the source target UID, including after cross-root
    // rebinding. It neither unregisters old nodes nor clears the root field.
    for (std::size_t i = 0; i < bindings.size(); ++i)
        if (cString(library->tracks[i].target) == cString(node.uid()))
            bindings[i].clear(); // setTarget(i, NULL) whatever the slot's class
}

void RetailColladaAnimator::animateNode(RetailActorSceneNode &, std::uint32_t time) {
    applyAnimationValues(time); // 0x2af0a1 forwards to the virtual applyAnimationValues.
}

std::int32_t RetailColladaAnimator::detachedTime(std::uint32_t time) const {
    if (!period)
        throw std::runtime_error("Detached animator has zero modulo period (original __aeabi_uidivmod by 0).");
    return static_cast<std::int32_t>(time % period);
}

void RetailColladaAnimator::applyAnimationValues(std::uint32_t time) {
    if (attachedTimeline) {
        // updateTime 0x2b3300: timeline vt+0 update; the NULL events track dispatches nothing.
        std::int32_t input;
        std::memcpy(&input, &time, 4);
        attachedTimeline->update(input);
        applyAt(attachedTimeline->timeMs()); // timeline +4
    } else {
        applyAt(detachedTime(time));
    }
}

void RetailColladaAnimator::applyAt(std::int32_t at) {
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        const auto &track = library->tracks[i];
        auto &slot = bindings[i];
        if (!slot.bound())
            continue;
        auto &scratch = bindings[commonCache() ? 0 : i].keyIndex;
        if (weight != 1.f) {
            // The supported track classes inherit literally empty WEIGHTED
            // applyKeyBasedValue methods; search/scratch still occurs.
            scratch = selectRetailAnimationLibraryKey(track, at);
            continue;
        }
        if ((slot.material || slot.parameter) && slot.records.expired())
            throw std::logic_error("CSceneNodeAnimator applies '" + track.sourceUid +
                                   "' to a material / particle record of a destroyed scene (the original writes "
                                   "freed memory).");
        if (track.transform == CityAnimationTransform::materialColor) {
            // applyValue 0x28da89 -> applyKeyBasedValue (vt+0x18 key / vt+0x10 bracket), interpolating when
            // mode != 1 and the sampler selector is set; the selected key is the scratch output.
            const auto sample = sampleRetailColorTrack(*track.color, at, mode != 1, colorBaseWord(*track.color));
            scratch = sample.key;
            slot.material->setColor(sample.color, 0); // CColorMaterialDiffuseApplyValueEx: SMaterial +0x54
            continue;
        }
        if (track.transform == CityAnimationTransform::visibility) {
            // Exact and interpolated CVisibility variants both read key k.
            scratch = selectRetailAnimationLibraryKey(track, at);
            slot.node->setVisible(track.keys[static_cast<std::size_t>(scratch)].value[0] >= 1.0f);
            continue;
        }
        const auto interpolation = mode == 1 || !track.interpolationSelector ? RetailAnimationInterpolation::step
                                                                              : RetailAnimationInterpolation::linear;
        const auto value = sampleRetailAnimationLibraryTrack(track, at, interpolation, &scratch);
        switch (track.transform) {
        case CityAnimationTransform::translation:
        case CityAnimationTransform::scale: *slot.vector = {value[0], value[1], value[2]}; break;
        case CityAnimationTransform::translationX: (*slot.vector)[0] = value[0]; break; // 0x2922d5 lane +0
        case CityAnimationTransform::translationY: (*slot.vector)[1] = value[0]; break; // 0x292319 lane +4
        case CityAnimationTransform::translationZ: (*slot.vector)[2] = value[0]; break;
        case CityAnimationTransform::rotation: *slot.quaternion = value; break;
        case CityAnimationTransform::emitterParameter: *slot.parameter = value[0]; break; // CFloat 0x29225d / 0x29223d
        case CityAnimationTransform::visibility:
        case CityAnimationTransform::materialColor: break; // handled above
        }
    }
}

std::uint32_t RetailColladaAnimator::colorBaseWord(const CityColorAnimationTrack &track) const {
    if (!track.baseRelocated)
        return track.baseWord;
    // The relocated word is the resource's load address plus baseWord: natively, the address of the same
    // record in the library's retained image, truncated to the original's 32-bit word.
    if (!library->image)
        throw std::logic_error("Relocated color base word without the library's retained BRES image.");
    return retailColorTrackBaseWord(
        track, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(library->image->data())));
}

RetailColladaAnimatorDatabase::RetailColladaAnimatorDatabase(FileSystemBase &resources) : files(resources) {}

std::shared_ptr<const CityAnimationLibrary> RetailColladaAnimatorDatabase::library(const std::string &name) {
    if (name.find('\0') != std::string::npos)
        throw std::invalid_argument("Embedded NUL in a Collada animator resource name.");
    auto found = loaded.find(name);
    if (found == loaded.end()) {
        // CResFileManager::load 0x2aec78 returns NULL for a resource it cannot open.
        if (!std::unique_ptr<IFileStream>(files.openResource(name.c_str())))
            return nullptr;
        found = loaded.emplace(name, std::make_shared<const CityAnimationLibrary>(loadCityAnimationLibrary(files, name)))
                    .first;
    }
    return found->second;
}

std::shared_ptr<RetailColladaAnimator> RetailColladaAnimatorDatabase::constructAnimator(const std::string &name) {
    auto source = library(name);
    // constructAnimator() const 0x297c9e..0x297d7a: no SAnimation (+16), no
    // frame-list image and a NULL events track (+24) -> NULL before the factory
    // call. The reader rejects the last two, so the animation count decides.
    if (!source || !source->animationCount)
        return nullptr;
    return RetailColladaAnimator::create(std::move(source));
}

std::shared_ptr<RetailColladaAnimator> RetailColladaAnimatorDatabase::attachSceneAnimator(RetailActorScene &scene,
                                                                                         const std::string &name) {
    auto animator = constructAnimator(name); // 0x297dae
    if (animator)                            // 0x297db4: NULL skips the add and the drop
        scene.root().addAnimator(animator);  // vt+0x7c; the drop leaves the root list's reference
    return animator;
}

RetailTimeline *retailFirstAnimatorTimeline(const RetailActorSceneNode &node) {
    auto *collada = dynamic_cast<RetailColladaAnimator *>(&node.firstAnimator());
    if (!collada)
        throw std::invalid_argument("getTimelineCtrl (vt+0x44) of a first animator that is not a "
                                    "CSceneNodeAnimator construction.");
    return collada->timeline().get();
}

const void *retailColladaAnimatorTimeline(RetailActorSceneAnimator &animator) {
    auto *collada = dynamic_cast<RetailColladaAnimator *>(&animator);
    if (!collada)
        throw std::invalid_argument("getTimelineCtrl of an animator that constructAnimator did not build.");
    return collada->timeline().get();
}

RetailDeformationMesh &retailRootSceneNodeRecord(const RetailActorDeformationPipeline &pipeline) {
    for (const auto &mesh : pipeline.scene().meshes())
        if (mesh->morphRuntime() && !mesh->skin())
            return pipeline.process(*mesh);
    throw std::runtime_error("CRootSceneNode morph list is empty: the original dereferences its NULL head "
                             "(Vehicle::setupSceneNode 0x309abe).");
}

RetailVehicleSceneBindings::RetailVehicleSceneBindings(RetailColladaAnimatorDatabase &resources)
    : database(resources) {}

std::shared_ptr<RetailActorSceneAnimator> RetailVehicleSceneBindings::constructAnimator(const std::string &resource) {
    return database.constructAnimator(resource);
}

const void *RetailVehicleSceneBindings::animatorTimeline(RetailActorSceneAnimator &animator) {
    return retailColladaAnimatorTimeline(animator);
}

void RetailVehicleSceneBindings::registerComposition(std::shared_ptr<RetailActorDeformationPipeline> pipeline) {
    if (!pipeline)
        throw std::invalid_argument("Vehicle scene composition registration requires the composition.");
    for (auto it = compositions.begin(); it != compositions.end();)
        it = it->second.expired() ? compositions.erase(it) : std::next(it);
    auto &slot = compositions[&pipeline->scene()];
    if (auto current = slot.lock(); current && current != pipeline)
        throw std::logic_error("Vehicle scene already has another live composition.");
    slot = pipeline;
}

void *RetailVehicleSceneBindings::rootRecord(RetailActorScene &scene) {
    const auto found = compositions.find(&scene);
    const auto pipeline = found == compositions.end() ? nullptr : found->second.lock();
    if (!pipeline)
        throw std::invalid_argument("CRootSceneNode record of a scene without a registered live composition.");
    return &retailRootSceneNodeRecord(*pipeline);
}
