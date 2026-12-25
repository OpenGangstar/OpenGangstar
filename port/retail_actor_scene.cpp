#include "retail_actor_scene.h"
#include "retail_actor_graph.h"
#include "retail_actor_heading.h"
#include "retail_actor_pose.h"
#include "retail_actor_resource.h"
#include "retail_morph.h"
#include "retail_visibility.h"
#include "retail_particles.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
void addOriginalBox(RetailSkinBoundingBox &output, const RetailSkinBoundingBox &input) {
  // Original aabbox3d::addInternalBox0x20eaad adds MAX first, then reads MIN.
  // Keep strict comparisons, signed-zero/NaN behavior and possible alias timing.
  const auto maximum = input[1];
  for (std::size_t i = 0; i < 3; ++i)
    if (maximum[i] > output[1][i]) output[1][i] = maximum[i];
  for (std::size_t i = 0; i < 3; ++i)
    if (maximum[i] < output[0][i]) output[0][i] = maximum[i];
  const auto minimum = input[0];
  for (std::size_t i = 0; i < 3; ++i)
    if (minimum[i] > output[1][i]) output[1][i] = minimum[i];
  for (std::size_t i = 0; i < 3; ++i)
    if (minimum[i] < output[0][i]) output[0][i] = minimum[i];
}
std::string withoutFragmentMark(std::string url) {
  // The original passes url + 1 unconditionally (constructEmitter 0x296367, constructForce 0x29644b).
  if (url.empty()) throw std::runtime_error("Empty actor instance URL.");
  return url.substr(1);
}
bool originalIdentity(const RetailSceneMatrix &matrix) {
  constexpr float epsilon = 0.000001f;
  for (std::size_t i = 0; i < 4; ++i)
    if (!(1.f <= matrix[i * 5] + epsilon && 1.f >= matrix[i * 5] - epsilon))
      return false;
  for (std::size_t column = 0; column < 4; ++column)
    for (std::size_t row = 0; row < 4; ++row)
      if (row != column && !(std::abs(matrix[column * 4 + row]) <= epsilon))
        return false;
  return true;
}
} // namespace

std::shared_ptr<const RetailActorSceneSource>
loadRetailActorSceneSource(FileSystemBase &assets, const std::string &path) {
  auto source = std::make_shared<RetailActorSceneSource>();
  source->model = loadCityScene(assets, path);
  source->skins = loadCityActorSkins(source->model);
  return source;
}

const std::vector<RetailSceneMatrix> &RetailActorSceneMesh::skinMatrices() {
  if (!sourceSkin)
    throw std::logic_error("Ordinary actor mesh has no skin matrix cache.");
  if (dirty)
    prepareSkinMatrices();
  return matrices;
}
void RetailActorSceneMesh::setSkinningEnabled(bool value) {
  if (!sourceSkin)
    throw std::logic_error("Ordinary actor mesh has no skinning-enabled state.");
  dirty = !enabled && value;
  enabled = value;
}
void RetailActorSceneMesh::prepareSkinMatrices() {
  // The previous default-enabled original owner domain exposed no toggle.
  // Original disabled preparation returns without clearing shared dirty or
  // changing the existing palette; the live enabled flag now preserves that.
  if (!enabled)
    return;
  for (std::size_t i = 0; i < matrices.size(); ++i) {
    // Original collada CMatrix4*SMatrix uses rowMatrixProduct34. Live
    // cached node matrices have false identity hints, including numeric
    // identity. Preserve the literal affine arithmetic and source order.
    matrices[i] = retailSceneMultiply(*jointPointers[i],
                                      sourceSkin->joints[i].inverseBind);
    if (!bindIdentity)
      matrices[i] = retailSceneMultiply(matrices[i], sourceSkin->bindShape);
  }
  dirty = false;
}
const RetailSkinBoundingBox &RetailActorSceneMesh::boundingBox() {
  if (morphState) return base->boundingBox();
  // Unknown metadata must never expose the raw seed as a dynamic box,
  // including after palette preparation or a failed explicit compute.
  if (sourceSkin && !sourceSkin->jointBoundsCm)
    throw std::runtime_error("Missing authoritative original joint bounding boxes.");
  if (sourceSkin && dirty) {
    computeBoundingBox();
    dirty = false; // Getter clears after compute even when disabled preparation did not.
  }
  return cachedBox;
}
void RetailActorSceneMesh::computeBoundingBox() {
  if (!sourceSkin)
    throw std::logic_error(
        "Ordinary actor mesh has no dynamic skin bounds computation.");
  // Original explicit compute prepares even when clean.
  prepareSkinMatrices();
  std::vector<RetailSkinBoundsJoint> live;
  live.reserve(jointPointers.size());
  for (std::size_t i = 0; i < jointPointers.size(); ++i)
    live.push_back({jointPointers[i], jointNodes[i]->absoluteIdentityHint()});
  cachedBox = computeRetailSkinBounds(live, sourceSkin->jointBoundsCm);
}
const RetailSkinBoundingBox &RetailActorSceneNode::boundingBox() {
  if (runtimeType == retailSceneSkinnedMeshType) {
    if (skinVariant == RetailActorSkinNodeVariant::carCustomSkinned)
      // CustomSkinnedMeshSceneNode 0x307b01: node+332 skin -> skin+108 source
      // -> virtual getBoundingBox. An ordinary source returns its own box;
      // a morph (0x2a557d) forwards to entries[0]. Skin dirty is not read.
      return runtimeMesh->baseMesh().boundingBox();
    defaultSkinBoundsObserved = true;
  }
  if (runtimeMesh)
    return runtimeMesh->boundingBox();
  if (runtimeType == 0x72656164 || runtimeType == 0x6e656164)
    return emptyNodeBox; // Real CEmptySceneNode box; no child aggregation.
  // CParticleSystemSceneNode::getBoundingBox 0x2a72e9 and CForceSceneNode::getBoundingBox
  // 0x29cc0d: one function-static (-1,-1,-1)..(1,1,1) box each, never changed.
  if (runtimeType == retailActorParticleType || runtimeType == retailActorForceType)
    return emptyNodeBox;
  else
    throw std::logic_error(
        "Unsupported original actor node local bounding-box type.");
}
const RetailSkinBoundingBox &RetailActorSceneNode::transformedBoundingBox() {
  if (runtimeType == retailSceneSkinnedMeshType) {
    if (skinVariant == RetailActorSkinNodeVariant::carCustomSkinned) {
      // CustomSkinnedMeshSceneNode 0x307fc5: virtual local box, copied into
      // node+212, then transformBoxEx 0x243cad in place by the cached
      // absolute matrix (node+36). No flag0x200 test/clear, no update.
      transformedBox = boundingBox();
      transformedBox = retailSceneTransformBoxEx(cachedAbsolute, transformedBox);
      return transformedBox;
    }
    return boundingBox();
  }
  if (flags & 0x200) {
    transformedBox = retailSceneTransformBoxEx(cachedAbsolute, boundingBox());
    flags &= ~0x200u;
  }
  return transformedBox;
}
bool RetailActorSceneNode::computeBoundingBox(RetailSkinBoundingBox &output) const {
  bool found = false;
  for (auto *child : childNodes) {
    if (child->type() == retailSceneMeshType) {
      const auto &box = child->transformedBoundingBox();
      // Literal source0x2aef41/0x2aefc1: this ordinary branch never sets found.
      if (found) output = box;
      else addOriginalBox(output, box);
    } else if (child->type() == 0x6e656164) {
      RetailSkinBoundingBox box{{{-1, -1, -1}, {1, 1, 1}}};
      if (child->computeBoundingBox(box)) {
        if (found) addOriginalBox(output, box);
        else { output = box; found = true; }
      }
    }
  }
  return found;
}
RetailActorGraph *RetailActorSceneNode::sceneManager() const {
  if (manager && managerState.expired())
    throw std::logic_error("Expired borrowed original actor scene manager.");
  return manager;
}

void RetailActorSceneNode::setPosition(const std::array<float, 3> &value) {
  localPosition = value;
  flags |= 0x20;
}
void RetailActorSceneNode::setRotation(const RetailSceneQuaternion &value) {
  localRotation = value;
  flags |= 0x10;
}
void RetailActorSceneNode::setScale(const std::array<float, 3> &value) {
  localScale = value;
  flags |= 0x08;
}
void RetailActorSceneNode::setRelativeTransformation(const RetailSceneMatrix &m, bool definitelyIdentity) {
  // 0x27419a: vt+0xb4 setPosition(m[12], m[13], m[14]).
  setPosition({m[12], m[13], m[14]});
  // 0x2741ac: vt+0xac setRotation(quaternion(m)) (quaternion::operator=(matrix4) 0x1c8db1).
  setRotation(retailActorQuaternionFromMatrix(m));
  // 0x2741c8: vt+0xa4 setScale(m.getScale()). CMatrix4::getScale 0x2583d5: per basis column the
  // f32 sum (a*a + b*b) + c*c, widened to double for sqrt, narrowed back.
  const auto column = [&m](std::size_t i) {
    const float sum = (m[i] * m[i] + m[i + 1] * m[i + 1]) + m[i + 2] * m[i + 2];
    return static_cast<float>(std::sqrt(static_cast<double>(sum)));
  };
  setScale({column(0), column(4), column(8)});
  // 0x2741ec: memcpy(+0x68, m, 0x41), then +0x128 flags &= ~0x38 (no relative recomposition).
  cachedRelative = m;
  relativeIdentity = definitelyIdentity;
  flags &= ~0x38u;
}
const RetailSceneMatrix &RetailActorSceneNode::relative() {
  if (flags & 0x3f) {
    if (flags & 0x1b) {
      CityNode values{};
      values.translation = localPosition;
      values.rotation = localRotation;
      values.scale = localScale;
      cachedRelative = retailSceneRelative(values);
    } else {
      // Exact original branch includes animation mask4: do not silently
      // turn a raw animated scale write into an ordinary setScale call.
      std::copy(localPosition.begin(), localPosition.end(),
                cachedRelative.begin() + 12);
    }
    relativeIdentity = false; // 0x2738f0 / 0x27397e: both recompositions clear byte +0xa8.
    flags &= ~0x38u;
  }
  return cachedRelative;
}
void RetailActorSceneNode::updateAbsolutePosition(bool recursive) {
  if ((parentNode && (parentNode->flags & 0x40)) || (flags & 0xbf)) {
    const auto &local = relative();
    // 0x2731a8 CMatrix4::mult34 0x272c0d (parent absolute, relative): a flagged parent copies the
    // relative (0x272e9c), else a flagged relative copies the parent (0x272e90), each with its byte;
    // otherwise the product, byte cleared. Without a parent, 0x2731d6 memcpy of the relative.
    if (!parentNode || parentNode->absoluteIdentity) {
      cachedAbsolute = local;
      absoluteIdentity = relativeIdentity;
    } else if (relativeIdentity) {
      cachedAbsolute = parentNode->cachedAbsolute;
      absoluteIdentity = false;
    } else {
      cachedAbsolute = retailSceneMultiply(parentNode->cachedAbsolute, local);
      absoluteIdentity = false;
    }
    flags = (flags | 0x240u) & ~0x80u;
  }
  if (recursive)
    for (auto *child : childNodes)
      child->updateAbsolutePosition(true);
}
void RetailActorSceneNode::setOption(std::uint32_t mask, bool enabled) {
  if (enabled)
    options |= mask;
  else
    options &= ~mask;
}
void RetailActorSceneNode::notifyVisibilityChanged(bool visible) {
  inheritedVisible = visible;
  const bool before = effectiveVisible;
  effectiveVisible = localVisible && inheritedVisible;
  if (before != effectiveVisible)
    for (auto *child : childNodes)
      child->notifyVisibilityChanged(effectiveVisible);
  if (runtimeMesh && !visible)
    for (auto &byte : runtimeMesh->bufferState)
      byte = 0;
}
void RetailActorSceneNode::setVisible(bool visible) {
  if (localVisible != visible) {
    localVisible = visible;
    const bool before = effectiveVisible;
    effectiveVisible = localVisible && inheritedVisible;
    if (before != effectiveVisible)
      for (auto *child : childNodes)
        child->notifyVisibilityChanged(effectiveVisible);
  }
  if (runtimeMesh && !visible)
    for (auto &byte : runtimeMesh->bufferState)
      byte = 0;
}
void RetailActorSceneNode::onAnimate(std::uint32_t time) {
  if (rootChildOwner) {
    // OG-366: a non-actor root child (RetailActorGraph::addRootChild): its own OnAnimate (vt+0x14).
    rootChildOwner->onAnimate(time);
    return;
  }
  if (billboardState) {
    // CustomBillboardSceneNode::OnAnimate 0x2f800d (it never reaches the mesh-node tail below).
    animateBillboard(time);
    return;
  }
  // collada::CParticleSystemSceneNode::OnAnimate 0x2a7189: after ISceneNode::OnAnimate returns,
  // unconditionally (also when the base returned early for an invisible node).
  if (particleState) {
    animateBase(time);
    particleState->animate(cachedAbsolute, time);
    return;
  }
  if (!effectiveVisible)
    return;
  animateBase(time);
  // Ordinary CColladaMesh uses literal empty IColladaMesh::onAnimate0x2b2e0d.
  // Skin onAnimate calls that base then marks cache dirty. Both mesh node
  // overrides call mesh onAnimate after base returns, even with option1 set.
  if (runtimeMesh && runtimeMesh->sourceSkin)
    runtimeMesh->dirty = true;
}
void RetailActorParticleSystem::animate(const RetailSceneMatrix &absolute, std::uint32_t time) {
  lastTime = time; // +0x15c
  if (!bound.empty())
    throw std::logic_error("CParticleSystemSceneNode '" + name + "' has a bound particle_system force node "
                           "(CGravityForceSceneNode::bind 0x29c41d / bindForce<PGravity> 0x29c3c5): "
                           "PForcesModel::applyPForces is not ported in RetailParticleSystem.");
  // getWorldMatrixPtr: the node AbsoluteTransformation, as ISceneNode::OnAnimate left it.
  particles.worldMatrix = &absolute;
  // IParticleSystem::update(ui2f(ms) / 1000) through the port's onAnimate.
  particles.onAnimate(time);
}
RetailCustomBillboard &RetailActorSceneNode::billboard() {
  if (!billboardState)
    throw std::logic_error("Actor scene node is not a CustomBillboardSceneNode.");
  return billboardState->state;
}
void RetailActorSceneNode::setBillboardParent(RetailActorSceneNode *parent, const std::shared_ptr<RetailActorScene> &life) {
  auto &state = billboard();
  // setParent 0x2f79e5: a new non-NULL parent arms the animation and setVisible(true); the same
  // parent changes nothing; NULL clears it and setVisible(false). setVisible is this node's.
  const bool changes = !parent || parent != billboardState->parent;
  state.setParent(parent ? reinterpret_cast<std::uintptr_t>(parent) : 0);
  billboardState->parent = parent;
  billboardState->parentLife.reset();
  if (life) billboardState->parentLife = life;
  if (changes) setVisible(state.visible());
}
void RetailActorSceneNode::setBillboardLength(std::uint32_t length, std::optional<std::uint32_t> clipLength) {
  billboard().setLength(length, clipLength);
}
void RetailActorSceneNode::setBillboardParentOffsetZ(int offset) { billboard().setParentOffsetZ(offset); }
void RetailActorSceneNode::activateBillboardAnimation() { billboard().activateAnimation(); }
void RetailActorSceneNode::animateBillboard(std::uint32_t time) {
  auto &state = billboardState->state;
  // The +0x1fc..+0x20c logic reads ISceneNode::isVisible (the hierarchical +0x12c).
  state.setVisible(effectiveVisible);
  RetailCustomBillboard::AnimateInput input;
  input.time = time;
  if (effectiveVisible) {
    if (!billboardState->camera || !*billboardState->camera)
      throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d reads the CameraManager camera, "
                             "which is not bound to this actor scene (RetailActorScene::setBillboardCamera).");
    const auto camera = (*billboardState->camera)();
    input.cameraPosition = camera.position;
    input.cameraTarget = camera.target;
    if (billboardState->parentLife && billboardState->parentLife->expired())
      throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d: the parent's scene is gone.");
    if (billboardState->parent) input.parentPosition = billboardState->parent->position();
  }
  const auto result = state.onAnimate(input);
  if (!result.ran)
    return; // Invisible: only the last time was stored.
  setRotation(result.rotation);
  if (result.position) setPosition(*result.position);
  // CRootSceneNode::OnAnimate 0x29c541: +0x1d8 is 1 from the CRootSceneNode ctor 0x29d1ba (no
  // ported writer changes it), so it is ISceneNode::OnAnimate at the billboard's time.
  animateBase(result.rootAnimateTime);
}
void RetailActorSceneNode::animateBase(std::uint32_t time) {
  if (!effectiveVisible)
    return;
  if (!option(1)) {
    if (dispatching)
      throw std::logic_error(
          "Recursive dispatch of the same actor node animator list.");
    dispatching = true;
    try {
      // Increment after callback, as the original live linked list does;
      // appending an animator is observable within this frame.
      for (auto it = animators.begin(); it != animators.end(); ++it) {
        (*it)->animateNode(*this, time);
      }
    } catch (...) {
      dispatching = false;
      throw;
    }
    dispatching = false;
    updateAbsolutePosition(false);
    for (auto *child : childNodes)
      child->onAnimate(time);
    flags &= ~0x40u;
  }
}
RetailActorSceneNode *RetailActorSceneNode::findUid(std::string_view wanted) {
  wanted = wanted.substr(0, wanted.find('\0'));
  if (identity == wanted)
    return this;
  for (auto *child : childNodes)
    if (auto *result = child->findUid(wanted))
      return result;
  return nullptr;
}
RetailActorSceneNode *RetailActorSceneNode::findScope(std::string_view wanted) {
  wanted = wanted.substr(0, wanted.find('\0'));
  if (scopeIdentity == wanted)
    return this;
  for (auto *child : childNodes)
    if (auto *result = child->findScope(wanted))
      return result;
  return nullptr;
}
RetailActorSceneNode *RetailActorSceneNode::findMesh() {
  updateAbsolutePosition(false);
  if ((runtimeType == retailSceneMeshType ||
       runtimeType == retailSceneSkinnedMeshType) &&
      identity.find("Plane") == std::string::npos &&
      identity.find("Jump") == std::string::npos)
    return this;
  for (auto *child : childNodes)
    if (auto *result = child->findMesh())
      return result;
  return nullptr;
}
void RetailActorSceneNode::addAnimator(
    std::shared_ptr<RetailActorSceneAnimator> animator) {
  if (!animator)
    return;
  if (detaching)
    throw std::logic_error(
        "Cannot add an animator during actor target invalidation.");
  auto *retained = animator.get();
  animators.push_back(
      std::move(animator)); // Ordinary list intentionally allows duplicates.
  retained->onBind(*this);
  if (auto *current = sceneManager())
    current->notifyHierarchyChanged();
}
void RetailActorSceneNode::addBoundAnimator(
    std::shared_ptr<RetailActorSceneAnimator> animator) {
  if (!animator)
    return;
  if (detaching)
    throw std::logic_error(
        "Cannot retain an animator during actor target invalidation.");
  if (std::none_of(
          boundAnimators.begin(), boundAnimators.end(),
          [&](const auto &current) { return current.get() == animator.get(); }))
    boundAnimators.push_back(std::move(animator));
}
RetailActorSceneAnimator &RetailActorSceneNode::firstAnimator() const {
  if (animators.empty())
    throw std::logic_error("*getAnimators().begin() of an empty animator list: the original "
                           "reads the list sentinel's element word.");
  return *animators.front();
}
void RetailActorSceneNode::removeAnimator(RetailActorSceneAnimator &animator) {
  if (dispatching || detaching)
    throw std::logic_error(
        "Erasing an actor animator during dispatch/unbind is unsupported.");
  const auto found = std::find_if(
      animators.begin(), animators.end(),
      [&](const auto &current) { return current.get() == &animator; });
  if (found != animators.end()) {
    detaching = true;
    (*found)->onUnbind(*this);
    detaching = false;
    animators.erase(found);
    if (auto *current = sceneManager())
      current->notifyHierarchyChanged();
  }
}
void RetailActorSceneNode::removeBoundAnimator(
    RetailActorSceneAnimator &animator) {
  if (detaching)
    throw std::logic_error("Erasing an actor bound animator during "
                           "unbind is unsupported.");
  const auto found = std::find_if(
      boundAnimators.begin(), boundAnimators.end(),
      [&](const auto &current) { return current.get() == &animator; });
  if (found != boundAnimators.end()) {
    detaching = true;
    (*found)->onUnbind(*this);
    detaching = false;
    boundAnimators.erase(found);
  }
}
void RetailActorSceneNode::clearOrdinaryAnimators(bool destroying) {
  for (auto &entry : animators) {
    auto retained = std::move(entry);
    retained->onUnbind(*this);
    retained.reset(); // Original drops each animator before clearing list records.
  }
  animators.clear();
  if (destroying && manager && managerState.expired())
    return;
  if (auto *current = sceneManager())
    current->notifyHierarchyChanged();
}
void RetailActorSceneNode::removeAnimators() {
  if (dispatching || detaching)
    throw std::logic_error(
        "Clearing actor animators during dispatch/unbind is unsupported.");
  detaching = true;
  try {
    clearOrdinaryAnimators(false);
  } catch (...) {
    detaching = false;
    throw;
  }
  detaching = false;
}
std::array<float, 3> &RetailActorSceneNode::animationPosition(
    std::shared_ptr<RetailActorSceneAnimator> a) {
  if (!a)
    throw std::invalid_argument(
        "Animated position requires a retained animator.");
  addBoundAnimator(std::move(a));
  flags |= 4;
  return localPosition;
}
RetailSceneQuaternion &RetailActorSceneNode::animationRotation(
    std::shared_ptr<RetailActorSceneAnimator> a) {
  if (!a)
    throw std::invalid_argument(
        "Animated rotation requires a retained animator.");
  addBoundAnimator(std::move(a));
  flags |= 2;
  return localRotation;
}
std::array<float, 3> &RetailActorSceneNode::animationScale(
    std::shared_ptr<RetailActorSceneAnimator> a) {
  if (!a)
    throw std::invalid_argument("Animated scale requires a retained animator.");
  addBoundAnimator(std::move(a));
  flags |= 1;
  return localScale;
}
void RetailActorSceneNode::detachAnimators() noexcept {
  detaching = true;
  clearOrdinaryAnimators(true);
  for (const auto &animator : boundAnimators)
    animator->onUnbind(*this);
  boundAnimators.clear();
}

RetailActorSceneNode &RetailActorScene::add(std::uint32_t type,
                                            RetailActorSceneNode *parent,
                                            std::string uid, std::string scope,
                                            std::string name) {
  auto node = std::unique_ptr<RetailActorSceneNode>(new RetailActorSceneNode);
  node->liveIndex = liveNodes.size();
  node->runtimeType = type;
  node->identity = std::move(uid);
  node->scopeIdentity = std::move(scope);
  node->displayName = std::move(name);
  node->parentNode = parent;
  if (parent) {
    node->flags |= 0x80;
    node->notifyVisibilityChanged(parent->effectiveVisible);
    parent->childNodes.push_back(node.get());
  }
  auto &result = *node;
  liveNodes.push_back(std::move(node));
  return result;
}
RetailActorSceneMesh &RetailActorScene::ordinaryMesh(const std::string &uid) {
  const auto &source = decoded->model.meshes;
  const auto found =
      std::find_if(source.begin(), source.end(),
                   [&](const auto &mesh) { return mesh.name == uid; });
  if (found == source.end())
    throw std::runtime_error("Missing original actor geometry/raw mesh box: " +
                             uid);
  return ordinaryMesh(static_cast<std::size_t>(found - source.begin()));
}
RetailActorSceneMesh &RetailActorScene::ordinaryMesh(std::size_t index) {
  const auto &geometry = decoded->model.meshes.at(index);
  if (!geometry.rawBoundsCm)
    throw std::runtime_error("Missing original ordinary resource box.");
  auto mesh = std::unique_ptr<RetailActorSceneMesh>(new RetailActorSceneMesh);
  mesh->identity = geometry.name;
  mesh->sourceMesh = &geometry;
  mesh->cachedBox = *geometry.rawBoundsCm;
  mesh->bufferState.resize(geometry.buffers.size());
  mesh->sourceMaterials.resize(geometry.buffers.size()); // Actual embedded SMaterial ctor defaults.
  if (loaded) mesh->loadedStreams = loaded->currentStreams(geometry);
  auto &result = *mesh;
  liveMeshes.push_back(std::move(mesh));
  return result;
}
RetailActorSceneMesh &RetailActorScene::morphMesh(std::size_t index) {
  if (!loaded) throw std::logic_error("Morph resources require an explicit physical loaded resource.");
  const auto &controller = decoded->model.morphControllers.at(index);
  // The proved DefaultFactory path has an ordinary immediate morph source.
  // Never flatten another controller or silently use the skin's terminal UID.
  auto &ordinary = ordinaryMesh(controller.source);
  auto mesh = std::unique_ptr<RetailActorSceneMesh>(new RetailActorSceneMesh);
  mesh->identity = controller.name;
  mesh->sourceMesh = &ordinary.geometry();
  mesh->base = &ordinary;
  auto catalogue = std::shared_ptr<const CityScene>(decoded, &decoded->model);
  mesh->morphState = std::make_shared<RetailMorphState>(std::move(catalogue), index);
  for (const auto &target : controller.targets)
    mesh->targetMeshes.push_back(&ordinaryMesh(target.mesh));
  mesh->bufferState.resize(ordinary.bufferState.size());
  auto &result = *mesh;
  liveMeshes.push_back(std::move(mesh));
  return result;
}
RetailActorSceneMesh &RetailActorScene::skinMesh(const std::string &uid) {
  const auto &source = decoded->skins;
  const auto found =
      std::find_if(source.begin(), source.end(),
                   [&](const auto &skin) { return skin.controllerUid == uid; });
  if (found == source.end())
    throw std::runtime_error(
        "Unsupported/missing original actor skin controller: " + uid);
  RetailActorSceneMesh *sourceResource = nullptr;
  if (loaded) {
    if (found->sourceUid.empty()) throw std::runtime_error("Loaded skin lacks its original immediate source UID.");
    const auto &controllers = decoded->model.morphControllers;
    const auto morph = std::find_if(controllers.begin(), controllers.end(),
        [&](const auto &controller) { return controller.name == found->sourceUid; });
    sourceResource = morph == controllers.end() ? &ordinaryMesh(found->sourceUid) :
        &morphMesh(static_cast<std::size_t>(morph - controllers.begin()));
  } else sourceResource = &ordinaryMesh(found->meshName);
  auto &base = *sourceResource;
  if (base.geometry().name != found->meshName)
    throw std::runtime_error("Original skin immediate source/terminal geometry disagree.");
  auto mesh = std::unique_ptr<RetailActorSceneMesh>(new RetailActorSceneMesh);
  mesh->identity = uid;
  mesh->sourceMesh = base.sourceMesh;
  mesh->sourceSkin = &*found;
  mesh->base = &base;
  mesh->cachedBox = base.cachedBoundingBox();
  mesh->bufferState.resize(base.bufferState.size());
  mesh->bindIdentity = originalIdentity(found->bindShape);
  auto &result = *mesh;
  liveMeshes.push_back(std::move(mesh));
  return result;
}
void RetailActorScene::bindMaterials(RetailActorSceneNode &node,
                                    const CityGeometryRef &geometry,
                                    uint32_t instanceKind) {
  const auto count = node.runtimeMesh->geometry().buffers.size();
  // Original reserves exactly this many raw binding slots: missing entries
  // remain uninitialized, while extra authored entries can overwrite capacity.
  // Check that unsafe domain rather than fabricate a default material.
  if (geometry.materials.size() != count)
    throw std::runtime_error("Unsupported actor material/buffer binding count mismatch.");
  node.materials.reserve(count);
  for (const auto &binding : geometry.materials) {
    // Controller binding0x2964c9 selects the local index even if the unused
    // path/name fields disagree. Ordinary geometry0x2966f9 has an external arm.
    if (instanceKind == 3 && !binding.sourcePath.empty())
      throw std::runtime_error("External actor material database binding is unsupported.");
    if (!binding.sourceIndex || *binding.sourceIndex >= decoded->model.materialCatalog.size())
      throw std::runtime_error("Missing original actor material source index.");
    const auto index = *binding.sourceIndex;
    std::string_view uid = decoded->model.materialCatalog[index].uid;
    uid = uid.substr(0, uid.find('\0'));
    const auto found = std::find_if(materials.begin(), materials.end(),
                                   [&](const auto &owner) { return owner->uid() == uid; });
    if (found != materials.end())
      node.materials.push_back(*found);
    else {
      auto owner = std::shared_ptr<RetailActorMaterial>(new RetailActorMaterial(decoded, index));
      materials.push_back(owner);
      node.materials.push_back(std::move(owner));
    }
  }
}

void RetailActorScene::requireUnobservedSkinNodes() const {
  // The original class is fixed at createSkinNode. A Default getter result
  // that was already observable cannot be reinterpreted as CarFactory output.
  for (const auto &node : liveNodes)
    if (node->runtimeType == retailSceneSkinnedMeshType && node->defaultSkinBoundsObserved)
      throw std::logic_error("Scene skin-node bounds were already observed as DefaultFactory nodes.");
}
void RetailActorScene::useCarSkinNodes() noexcept {
  for (const auto &node : liveNodes)
    if (node->runtimeType == retailSceneSkinnedMeshType)
      node->skinVariant = RetailActorSkinNodeVariant::carCustomSkinned;
  skinVariant = RetailActorSkinNodeVariant::carCustomSkinned;
}
RetailActorScene::RetailActorScene(
    std::shared_ptr<const RetailActorSceneSource> source)
    : decoded(std::move(source)) {
  construct();
}
RetailActorScene::RetailActorScene(std::shared_ptr<RetailActorLoadedResource> resource)
    : decoded(resource ? resource->source() : nullptr), loaded(std::move(resource)) {
  construct();
}
RetailActorScene::RetailActorScene(std::shared_ptr<const RetailActorSceneSource> source,
                                   RetailActorNodeFactory factory)
    : decoded(std::move(source)), factoryKind(factory) {
  construct();
}
RetailActorScene::RetailActorScene(std::shared_ptr<RetailActorLoadedResource> resource,
                                   RetailActorNodeFactory factory)
    : decoded(resource ? resource->source() : nullptr), loaded(std::move(resource)), factoryKind(factory) {
  construct();
}
RetailActorScene::RetailActorScene(std::shared_ptr<RetailActorLoadedResource> resource,
                                   RetailActorNodeFactory factory, std::size_t subtreeNode, SubtreeTag)
    : decoded(resource ? resource->source() : nullptr), loaded(std::move(resource)), factoryKind(factory) {
  construct(subtreeNode);
}
std::shared_ptr<RetailActorScene>
RetailActorScene::constructNode(std::shared_ptr<RetailActorLoadedResource> resource, RetailActorNodeFactory factory,
                                std::string_view nodeUid) {
  if (!resource || !resource->source())
    throw std::invalid_argument("CColladaDatabase::constructNode requires its loaded resource.");
  const auto &model = resource->source()->model;
  // getVisualScene(int) 0x294e20: NULL when the library count (+0x6c) is not positive; getNode
  // 0x29709e then returns NULL, and constructNode(SNode*) 0x296e7a returns NULL for it.
  if (model.visualSceneLibrary.empty())
    return nullptr;
  const auto &first = model.visualSceneLibrary.front();
  const auto visual = std::find_if(model.visualScenes.begin(), model.visualScenes.end(),
                                   [&](const auto &scene) { return scene.uid == first; });
  if (visual == model.visualScenes.end())
    throw std::runtime_error("CColladaDatabase::getNode 0x297084: library visual scene 0 (\"" + first +
                             "\") has no SInstanceVisualScene, so its SNodes are not decoded.");
  // getNode(name, SNode&) 0x297030: strcmp(SNode+0, name), then the children (+0x38 count, +0x3c
  // 80-byte rows) in order: the decoded range is that preorder.
  for (auto i = visual->firstNode; i < visual->firstNode + visual->nodeCount; ++i)
    if (model.nodes[i].name == nodeUid)
      return std::shared_ptr<RetailActorScene>(new RetailActorScene(std::move(resource), factory, i, SubtreeTag{}));
  return nullptr;
}
void RetailActorScene::setBillboardCamera(std::function<RetailActorBillboardCamera()> camera) {
  billboardCamera = std::move(camera);
}
RetailCustomBillboard &RetailActorScene::makeRootBillboard() {
  auto &node = root();
  if (node.billboardState)
    throw std::logic_error("The scene root is a CustomBillboardSceneNode already.");
  node.billboardState.reset(new RetailActorSceneNode::BillboardState);
  node.billboardState->camera = &billboardCamera;
  node.setBillboardParent(nullptr);
  return node.billboardState->state;
}

// CColladaDatabase::constructNode 0x29692d, instance kind 9 (jump table 0x40ea90 -> 0x296aba):
// constructEmitter(SInstanceEmitter*) 0x29634d, then setRenderingLayer(+0x14) (vt+0xec) and
// prepareMaterial (vt+0x110), then the container's addChild.
RetailActorSceneNode *RetailActorScene::constructEmitter(RetailActorSceneNode &container,
                                                        const CityNodeInstance &instance) {
  const auto &model = decoded->model;
  // constructEmitter(url + 1) 0x296331 -> getEmitter 0x29630d (strcmp over SCollada+92/96) ->
  // constructEmitter(SEmitter*) 0x292519, which returns NULL for a missing emitter.
  const auto name = withoutFragmentMark(instance.target);
  const auto &emitters = model.particleEmitters;
  const auto found = std::find_if(emitters.begin(), emitters.end(), [&](const auto &e) { return e.name == name; });
  if (found == emitters.end())
    return nullptr;
  const auto index = static_cast<std::size_t>(found - emitters.begin());
  // prepareMaterial looks the DiffuseColorTrack up by the bound material's animation name; the
  // existing port (cityParticleSystem) establishes it only for a scene's single emitter.
  if (emitters.size() != 1 || index != 0)
    throw std::runtime_error("Actor scene with several SEmitters: the per-material DiffuseColorTrack selection of "
                             "prepareMaterial 0x2ac8f5 is not established.");
  // createParticleSystem 0x29cfe5: CParticleSystemSceneNode ctor 0x2a7f15 (ISceneNode(-1, 0, identity
  // rotation, unit scale), SEmitter at +0x164, appended to the root's particle list) and
  // initParticleSystem 0x2acb41 (vt+0x124) = retailParticleSettings + RetailParticleSystem::init.
  auto &node = add(retailActorParticleType, &container, found->name);
  // OG-390: +0x120 is the ISceneNode ctor's EAC_BOX (0x2a7f7c -> ISceneNode 0x274214, 0x274338); nothing on the
  // emitter's construction path sets it (the scene manager's pass-6 isCulled reads it).
  node.setAutomaticCulling(1);
  node.particleState.reset(new RetailActorParticleSystem(cityParticleSystem(model)));
  auto &state = *node.particleState;
  state.name = found->name;
  state.emitter = index;
  particleNodes.push_back(&node);
  // SInstanceEmitter+0x18: the force-node UID vector the ctor stores at +0x168 (attach reads it).
  state.forces = instance.forceUrls;
  // constructEmitter 0x29637e: each bind_material record (20 bytes, +0x10 table, +0xc count)
  // pushes getMaterial(record+8) (SCollada+72 row, 64 bytes) onto +0x170.
  std::vector<std::uint32_t> boundMaterials;
  for (const auto &binding : instance.materials) {
    if (!binding.sourceIndex || *binding.sourceIndex >= model.materialCatalog.size())
      throw std::runtime_error("Missing original particle material source index.");
    boundMaterials.push_back(*binding.sourceIndex);
  }
  // vt+0xec ISceneNode::setRenderingLayer 0x272acd(SInstanceEmitter+0x14).
  node.layer = instance.renderingLayer;
  // prepareMaterial's getAnimation(material effect name, channel 0x100, 0xff) is the
  // TextureTransformTrack: found, it sets +0x1ac (render 0x2ab2a4 then sets the material's
  // dirty |= 0x10 and an identity layer-0 texture matrix) and PColorModel's UV animation, which
  // RetailParticleSystem does not port. getAnimation 0x2973a9 matches (type & 0x100) and the
  // target; the material effect name is not decoded, so any such channel is rejected.
  for (const auto &channel : model.animationChannels)
    if (channel && (channel->type & 0x100))
      throw std::runtime_error("CParticleSystemSceneNode::prepareMaterial 0x2ac8f5: a channel-0x100 animation "
                               "(TextureTransformTrack, render 0x2ab2a4) is not ported.");
  // prepareMaterial 0x2ac8f5, per bound SMaterial: root hasLibraryMaterial(uid) 0x1b68, else
  // addLibraryMaterial (0x109c) whose new CMaterial's type 14/16/17/26 becomes 25 with dirty |= 1
  // (cityParticleMaterialMode); push_back onto +0x184, the render model's material (+0xc) and
  // SMaterial::setFlag(2, false) on CMaterial::get().
  for (const auto materialIndex : boundMaterials) {
    std::string_view uid = model.materialCatalog[materialIndex].uid;
    uid = uid.substr(0, uid.find('\0'));
    const auto existing = std::find_if(materials.begin(), materials.end(),
                                       [&](const auto &library) { return library->uid() == uid; });
    std::shared_ptr<RetailActorMaterial> owner;
    if (existing != materials.end())
      owner = *existing;
    else {
      owner = std::shared_ptr<RetailActorMaterial>(new RetailActorMaterial(decoded, materialIndex));
      auto &prepared = owner->prepared;
      const auto converted = cityParticleMaterialMode(prepared.mode);
      if (converted != prepared.mode) {
        prepared.mode = converted;
        prepared.state.dirtyFlags |= 1;
      }
      materials.push_back(owner);
    }
    owner->state().setFlag(2, false);
    node.materials.push_back(std::move(owner));
  }
  // render 0x2ab179 draws with getMaterial(0) and the render model holds the last bound material;
  // only one is established (every retail SInstanceEmitter binds exactly one).
  if (node.materials.size() != 1)
    throw std::runtime_error("CParticleSystemSceneNode with other than one bound material is not established.");
  return &node;
}

// constructNode kind 10 (0x29699a): constructForce(SInstanceForce*) 0x296445 -> getForce(url + 1)
// 0x296405 (SCollada+100/104, 16-byte rows) -> constructForce(SForce*) 0x292541 by SForce+8:
// 0 gravity (factory vt+0x48), 1 wind (vt+0x4c), 2 deflector (vt+0x50), otherwise NULL.
RetailActorSceneNode *RetailActorScene::constructForce(RetailActorSceneNode &container,
                                                      const CityNodeInstance &instance) {
  const auto &forces = decoded->model.forces;
  const auto name = withoutFragmentMark(instance.target);
  for (std::size_t i = 0; i < forces.size(); ++i) {
    if (forces[i].name != name) continue;
    if (forces[i].type > 2) return nullptr;
    auto &node = add(retailActorForceType, &container);
    node.forceState.reset(new RetailActorForce{name, forces[i].type, i});
    return &node;
  }
  return nullptr;
}

// CRootSceneNode::attachParticleSystems 0x292469: every root-listed particle system's
// attach(root) 0x2a7c31: for each +0x168 UID, getSceneNodeFromUID(uid + 1) 0x273021 from the root,
// then every child of that node whose getType is 'daef' gets vt+0x108 (bind) with the system.
// CForceSceneNode::bind 0x29c321 is `bx lr`; the gravity/wind/deflector binds add a PForce.
void RetailActorScene::attachParticleSystems() {
  for (auto *node : particleNodes) {
    auto &state = *node->particleState;
    for (const auto &uid : state.forces) {
      auto *target = rootNode->findUid(withoutFragmentMark(uid));
      if (!target) continue;
      for (auto *child : target->childNodes)
        if (child->runtimeType == retailActorForceType) state.bound.push_back(child);
    }
  }
}
void RetailActorScene::construct(std::optional<std::size_t> subtree) {
  if (!decoded || decoded->model.path.empty())
    throw std::invalid_argument(
        "Actor scene requires its shared original decoded resource.");
  const auto &model = decoded->model;
  // SCollada+16 describes a global library, not an attached animator. Actual
  // DefaultFactory scenes leave it unattached; the legacy metadata-only path
  // keeps its conservative domain. Loaded node attachments are checked below.
  if (model.hasSceneAnimations && !loaded)
    throw std::runtime_error(
        "Embedded actor scene animators require original factory composition.");
  if (!loaded && !model.morphControllers.empty())
    throw std::runtime_error("Actor morph resources require the original morph "
                             "runtime implementation.");
  rootNode = &add(0x72656164, nullptr, model.path);
  rootNode->rootOwner = this;
  std::size_t covered = 0;
  for (const auto &visual : model.visualScenes) {
    if (visual.firstNode != covered ||
        visual.nodeCount > model.nodes.size() - covered)
      throw std::runtime_error("Invalid actor active visual source ranges.");
    const auto end = covered + visual.nodeCount;
    // constructVisualScene 0x296cf1's container (createNode vt+0x20 with no SNode, setName); the
    // constructNode(SNode*) path 0x296e6c builds none.
    auto *visualNode = subtree ? nullptr : &add(0x6e656164, rootNode, {}, {}, visual.displayName);
    std::vector<std::vector<std::size_t>> children(visual.nodeCount);
    std::vector<unsigned> depths(visual.nodeCount);
    std::vector<std::size_t> roots;
    for (std::size_t i = covered; i < end; ++i) {
      const auto parent = model.nodes[i].parent;
      if (parent == -1)
        roots.push_back(i);
      else {
        if (parent < 0 || std::size_t(parent) < covered ||
            std::size_t(parent) >= i)
          throw std::runtime_error("Invalid actor source hierarchy.");
        depths[i - covered] = depths[std::size_t(parent) - covered] + 1;
        if (depths[i - covered] > 64)
          throw std::runtime_error("Invalid actor source hierarchy depth.");
        children[std::size_t(parent) - covered].push_back(i);
      }
    }
    std::function<void(std::size_t, RetailActorSceneNode &)> build =
        [&](std::size_t i, auto &parent) {
          const auto &authored = model.nodes[i];
          if (authored.factorySelector)
            throw std::runtime_error(
                "Unsupported alternate actor node factory selector.");
          // Factory vt+0x20 createNode. CGameFactory 0x2dbf59 / CCarFactory 0x30a6a1:
          // getProperty(SNode+0x48, "billboard") and atoi == 1 -> CustomBillboardSceneNode, a
          // CRootSceneNode whose getUID 0x29c2f9 is the database's (not the SNode's) and which
          // keeps no SNode scope. Its ctor 0x2f7bf1 ends in setParent(NULL): setVisible(false).
          bool customBillboard = false;
          if (factoryKind != RetailActorNodeFactory::colladaDefault)
            if (const auto value = retailVisibilityProperty(authored.userProperties, "billboard"))
              customBillboard = retailBionicAtoi(*value) == 1;
          auto &container = customBillboard
              ? add(retailActorRootType, &parent, model.path, {}, authored.displayName)
              : add(0x6e656164, &parent, authored.name, authored.jointName, authored.displayName);
          if (customBillboard) {
            container.billboardState.reset(new RetailActorSceneNode::BillboardState);
            container.billboardState->camera = &billboardCamera;
            container.setVisible(false);
          }
          container.authoredIndex = i;
          container.setPosition(authored.translation);
          container.setRotation(authored.rotation);
          container.setScale(authored.scale);
          std::vector<bool> bound(authored.geometry.size());
          for (std::size_t j = 0; j < authored.instances.size(); ++j) {
            const auto &instance = authored.instances[j];
            if (instance.kind == 9) { // SInstanceEmitter (OG-231)
              constructEmitter(container, instance);
              continue;
            }
            if (instance.kind == 10) { // SInstanceForce (OG-231)
              constructForce(container, instance);
              continue;
            }
            if (loaded && (instance.kind < 2 || instance.kind > 4))
              throw std::runtime_error("Unsupported actual loaded actor instance/animator attachment.");
            if (loaded && !instance.sourcePath.empty())
              throw std::runtime_error("External loaded actor instance requires its genuine resource factory.");
            if ((instance.kind == 2 || instance.kind == 3) &&
                instance.geometry) {
              const auto &ref = authored.geometry.at(*instance.geometry);
              if (bound.at(*instance.geometry) || !ref.sourcePath.empty() ||
                  !instance.sourcePath.empty())
                throw std::runtime_error(
                    "Unsupported duplicate/external actor mesh factory.");
              bound[*instance.geometry] = true;
              auto &mesh = instance.kind == 2 ? skinMesh(instance.target)
                                              : ordinaryMesh(ref.meshName);
              if (mesh.sourceMesh->name != ref.meshName)
                throw std::runtime_error(
                    "Actor skin controller/geometry identity mismatch.");
              const auto type = instance.kind == 2
                                    ? retailSceneSkinnedMeshType
                                    : retailSceneMeshRuntimeType(model.path);
              auto &child = add(type, &container, mesh.uid());
              child.runtimeMesh = &mesh;
              bindMaterials(child, ref, instance.kind);
              // OG-390: the +0x120 automatic culling word CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 reads.
              // A geometry instance keeps the ISceneNode ctor's EAC_BOX (0x274250 r10 = 1, stored at 0x274338;
              // CColladaMeshSceneNode ctor 0x2a2bf6 -> IMeshSceneNode 0x257780 -> ISceneNode 0x274214);
              // CColladaDatabase::constructNode's geometry branch (0x296b8c prepareMaterial) sets none. A controller
              // instance gets setAutomaticCulling(EAC_FRUSTUM_BOX) at 0x296c60 (after the skin ctor's own 2 at
              // 0x2b2660 / 0x2b26be).
              child.setAutomaticCulling(instance.kind == 2 ? 2 : 1);
            } else if (instance.kind == 3) {
              if (!instance.localSpline || !instance.sourcePath.empty())
                throw std::runtime_error(
                    "Missing actor ordinary geometry instance.");
            } else if (instance.kind == 4) {
              // constructLight(url + 1) 0x29689d -> getLight (SCollada+44 rows) -> NULL when
              // unresolved; otherwise createLight 0x29d375 (collada::CLightSceneNode ctor 0x2a00f1)
              // appended to the root light list (0x293eee) and added to the container (OG-231).
              if (const auto *light = model.findLight(instance.target)) {
                auto &node = add(retailActorLightType, &container, light->uid);
                node.lightState.reset(new RetailActorLight{
                    light->uid, static_cast<std::size_t>(light - model.lights.data())});
                lightNodes.push_back(&node);
              }
            } else if (instance.kind == 1 || instance.kind == 2 || instance.kind == 11)
              throw std::runtime_error(
                  "Unsupported actor instance factory kind.");
          }
          if (std::find(bound.begin(), bound.end(), false) != bound.end())
            throw std::runtime_error(
                "Missing actor authored geometry metadata.");
          for (auto child : children[i - covered])
            build(child, container);
        };
    if (!subtree) {
      for (auto i : roots)
        build(i, *visualNode);
    } else if (*subtree >= covered && *subtree < end) {
      // constructNode(SNode*, root) 0x29692d for the found SNode, then root->addChild (vt+0x6c).
      build(*subtree, *rootNode);
    }
    covered = end;
  }
  if (covered != model.nodes.size())
    throw std::runtime_error("Missing actor active visual-scene grouping.");
  if (subtree) {
    // constructNode(SNode*) const 0x296e6c returns without CRootSceneNode::onPostLoad 0x293da9: the
    // absolute transforms stay the construction values, the +0x1e0 cache its ctor value, no particle
    // system is attached to its forces and +0x1d4 stays clear. A skin node's CColladaSkinnedMesh would
    // stay unattached (attachSkin never runs, and addSkinnedMesh 0x29e2e0 attaches only once +0x1d4 is
    // set); that unattached skin runtime is not ported.
    for (const auto &mesh : liveMeshes)
      if (mesh->sourceSkin)
        throw std::runtime_error("CColladaDatabase::constructNode 0x296e6c: the subtree's skin controller \"" +
                                 mesh->identity +
                                 "\" stays unattached without onPostLoad 0x293da9 (attachSkin); that "
                                 "skinned-mesh state is not ported.");
    return;
  }
  rootNode->updateAbsolutePosition(
      true); // Default root postLoad precedes attachSkin.
  // Actual CRootSceneNode::onPostLoad0x293da9 computes this separate private
  // cache before attaching skins. Getter side effects remain observable even
  // when the helper's literal false return prevents descendant aggregation.
  rootNode->computeBoundingBox(postLoadBox);
  for (auto &mesh : liveMeshes) {
    if (!mesh->sourceSkin)
      continue;
    for (const auto &joint : mesh->sourceSkin->joints) {
      auto *node = rootNode->findScope(joint.scope);
      if (!node)
        throw std::runtime_error("Missing live actor joint scope: " +
                                 joint.scope);
      mesh->jointNodes.push_back(node);
      mesh->jointPointers.push_back(&node->cachedAbsolute);
    }
    mesh->matrices.resize(mesh->jointPointers.size(), retailSceneIdentity);
  }
  // onPostLoad: attachSkin (above), attachCameras (no camera node is constructed here), then
  // attachParticleSystems; the root's +0x1d4 byte is then set.
  attachParticleSystems();
  postLoadedFlag = true;
}
RetailActorScene::~RetailActorScene() {
  liveness.reset(); // OG-246: animator material / emitter slots see the records go
  RetailActorGraph::detachOwnedRoot(*rootNode);
  // OG-244: ~ISceneNode 0x274814 starts with removeAll 0x273b4d: a nested scene added under one
  // of these nodes (ISceneNode::addChild 0x273479) loses its Parent and this edge's grab here,
  // while every node of this scene still exists.
  RetailActorGraph::releaseForeignChildren(*rootNode);
  for (auto &node : liveNodes)
    node->detachAnimators();
  // All target invalidation is complete while every matrix/record is alive.
  liveMeshes.clear();
  liveNodes.clear();
}
bool RetailActorScene::isDeformationSource(const RetailActorSceneMesh &source) const {
  if (source.skin() || source.morphRuntime() ||
      std::none_of(liveMeshes.begin(), liveMeshes.end(), [&](const auto &mesh) { return mesh.get() == &source; }))
    return false;
  std::function<bool(const RetailActorSceneMesh&)> contains = [&](const auto &mesh) {
    if (&mesh == &source) return true;
    if (mesh.skin() || mesh.morphRuntime()) {
      if (contains(mesh.baseMesh())) return true;
      for (auto *target : mesh.morphTargets()) if (contains(*target)) return true;
    }
    return false;
  };
  for (const auto &mesh : liveMeshes)
    if ((mesh->skin() || mesh->morphRuntime()) && contains(*mesh)) return true;
  return false;
}

std::unique_ptr<RetailActorSubtree>
RetailActorScene::extractOrdinarySubtree(RetailActorSceneNode &root, RetailActorPose *allowedPose) {
  if (&root == rootNode)
    throw std::logic_error("Actor root is not an ordinary detachable subtree.");
  if (allowedPose && !allowedPose->boundTo(*this))
    throw std::logic_error("Bound shadow transfer requires this actor's genuine live plain pose.");
  std::set<RetailActorSceneNode *> nodes;
  std::set<RetailActorSceneMesh *> meshes;
  std::function<void(RetailActorSceneNode &)> visit = [&](auto &node) {
    if (!nodes.insert(&node).second)
      throw std::logic_error("Cyclic or repeated borrowed actor subtree.");
    if (std::none_of(liveNodes.begin(), liveNodes.end(),
                     [&](const auto &owned) { return owned.get() == &node; }))
      throw std::logic_error("External borrowed subtree ownership is unsupported.");
    if (!node.animators.empty())
      throw std::logic_error(
          "Ordinary frame-animator subtree transfer is unsupported.");
    // The root particle/light lists, the scene-owned billboard camera and force bindings would
    // all leave with such a node (OG-231).
    if (node.particleState || node.forceState || node.lightState || node.billboardState)
      throw std::logic_error("Subtree transfer of particle, force, light or billboard nodes is unported.");
    if (!node.boundAnimators.empty()) {
      if (!allowedPose || std::any_of(node.boundAnimators.begin(), node.boundAnimators.end(),
                                     [&](const auto &entry) { return entry.get() != allowedPose; }))
        throw std::logic_error("Only the genuine explicitly supplied plain pose may move with its shadow.");
      bool actualTarget = false;
      for (std::size_t i = 0; i < allowedPose->bindingCount(); ++i)
        actualTarget = actualTarget || allowedPose->target(i) == &node;
      if (!actualTarget)
        throw std::logic_error("Moved node retains a plain pose without its actual live target binding.");
    }
    if (node.runtimeMesh) {
      if (node.runtimeMesh->sourceSkin || node.runtimeMesh->base)
        throw std::logic_error(
            "Skinned subtree ownership requires its external joint dependencies.");
      meshes.insert(node.runtimeMesh);
    }
    for (auto *child : node.childNodes)
      visit(*child);
  };
  visit(root);
  for (auto *mesh : meshes)
    if (isDeformationSource(*mesh))
      throw std::logic_error("Detached ordinary resource is still a live skin/morph dependency.");
  for (const auto &mesh : liveMeshes)
    for (auto *joint : mesh->jointNodes)
      if (nodes.count(joint))
        throw std::logic_error(
            "Detached ordinary subtree is still borrowed by a live skin cache.");
  for (const auto &node : liveNodes)
    if (!nodes.count(node.get()) && meshes.count(node->runtimeMesh))
      throw std::logic_error(
          "Mutable ordinary mesh is shared outside the detached subtree.");
  auto result = std::unique_ptr<RetailActorSubtree>(new RetailActorSubtree);
  result->decoded = decoded;
  result->liveNodes.reserve(nodes.size());
  result->liveMeshes.reserve(meshes.size());
  result->rootNode = &root;
  for (auto it = liveNodes.begin(); it != liveNodes.end();)
    if (nodes.count(it->get())) {
      result->liveNodes.push_back(std::move(*it));
      it = liveNodes.erase(it);
    } else
      ++it;
  for (auto it = liveMeshes.begin(); it != liveMeshes.end();)
    if (meshes.count(it->get())) {
      result->liveMeshes.push_back(std::move(*it));
      it = liveMeshes.erase(it);
    } else
      ++it;
  // Allocation IDs are never renumbered; owner vectors remain dense iteration
  // views. Moved node/mesh/matrix addresses and source indices are unchanged.
  return result;
}
