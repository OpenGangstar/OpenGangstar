#include "retail_actor_deformation.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace {
// Association left in a Scene whose CarFactory composition was released. It is
// the Scene's existing weak slot, never dereferenced and never expiring.
const std::shared_ptr<RetailActorDeformationPipeline>& releasedCarComposition() {
  static const std::shared_ptr<RetailActorDeformationPipeline> sentinel(
      nullptr, [](RetailActorDeformationPipeline*) {});
  return sentinel;
}
template<class T, class U> bool sameOwner(const std::weak_ptr<T>& a, const std::shared_ptr<U>& b) {
  return !a.owner_before(b) && !b.owner_before(a);
}
template<class T> bool neverAssigned(const std::weak_ptr<T>& a) {
  const std::weak_ptr<T> empty;
  return !a.owner_before(empty) && !empty.owner_before(a);
}
bool namesBillboard(const std::string& properties) {
  std::string folded(properties);
  std::transform(folded.begin(), folded.end(), folded.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return folded.find("billboard") != std::string::npos;
}
}

std::shared_ptr<RetailActorDeformationPipeline>
RetailActorDeformationPipeline::create(std::shared_ptr<RetailActorScene> scene,
                                       RetailColladaFactory factory) {
  if (!scene || !scene->loadedResource())
    throw std::invalid_argument("Actual deformation composition requires its explicit loaded Scene.");
  if (factory != RetailColladaFactory::defaultFactory && factory != RetailColladaFactory::carFactory)
    throw std::invalid_argument("Unsupported original Collada factory composition.");
  if (sameOwner(scene->activeDeformation, releasedCarComposition()))
    throw std::logic_error("A released CarFactory Scene cannot reconstruct its eager morph state.");
  if (auto current = scene->activeDeformation.lock()) {
    if (current->constructor != factory)
      throw std::logic_error("Scene is already composed by a different original factory.");
    return current;
  }
  if (factory == RetailColladaFactory::carFactory) {
    if (!neverAssigned(scene->activeDeformation))
      throw std::logic_error("CarFactory eager construction must be the Scene's first composition.");
    // CCarFactory::createNode 0x30a6a1 builds CustomBillboardSceneNode for
    // billboard=1; that node is not implemented. Retail vehicle models carry no
    // billboard property, so reject any spelling rather than build CSceneNode.
    for (const auto& node : scene->source().model.nodes)
      if (namesBillboard(node.userProperties))
        throw std::invalid_argument("CarFactory billboard node construction is not implemented.");
    scene->requireUnobservedSkinNodes();
  }
  auto result = std::shared_ptr<RetailActorDeformationPipeline>(
      new RetailActorDeformationPipeline(scene, factory));
  // CCarFactory::createSkinNode 0x309359 builds CustomSkinnedMeshSceneNode
  // for every skin node. Recorded only once the composition exists; it stays
  // after release because the original node class never changes.
  if (factory == RetailColladaFactory::carFactory) scene->useCarSkinNodes();
  scene->activeDeformation = result;
  return result;
}
RetailActorDeformationPipeline::RetailActorDeformationPipeline(std::shared_ptr<RetailActorScene> scene,
                                                               RetailColladaFactory factory)
    : owner(std::move(scene)), constructor(factory) {
  for (const auto &mesh : owner->meshes())
    if (mesh->skin() || mesh->morphRuntime()) build(*mesh);
}
RetailActorDeformationPipeline::~RetailActorDeformationPipeline() {
  if (constructor == RetailColladaFactory::carFactory)
    owner->activeDeformation = releasedCarComposition();
}
RetailDeformationMesh::Ptr RetailActorDeformationPipeline::build(RetailActorSceneMesh &resource) {
  if (const auto found = processes.find(&resource); found != processes.end()) return found->second;
  RetailDeformationMesh::Ptr current;
  if (resource.skin()) {
    // Neither factory overrides createSkin 0x29d061: the skin stays deferred.
    current = RetailDeformationMesh::skin(build(resource.baseMesh()),owner,resource,true);
  } else if (resource.morphRuntime()) {
    auto source = build(resource.baseMesh());
    std::vector<RetailDeformationMesh::Ptr> targets;
    for (auto *target : resource.morphTargets()) targets.push_back(build(*target));
    current = constructor == RetailColladaFactory::carFactory
                  ? RetailDeformationMesh::carMorph(std::move(source),owner,resource,std::move(targets))
                  : RetailDeformationMesh::morph(std::move(source),owner,resource,std::move(targets),true);
  } else {
    current = RetailDeformationMesh::source(owner,resource,resource.loadedSourceStreams());
  }
  processes.emplace(&resource,current);
  return current;
}
RetailDeformationMesh& RetailActorDeformationPipeline::process(const RetailActorSceneMesh &resource) const {
  const auto found = processes.find(&resource);
  if (found == processes.end())
    throw std::invalid_argument("Resource is not an actual immovable dependency in this deformation composition.");
  return *found->second;
}
