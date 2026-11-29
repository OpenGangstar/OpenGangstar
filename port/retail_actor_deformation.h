#pragma once

#include "retail_actor_resource.h"
#include "retail_deformation.h"

#include <map>

// The original resource factory whose overridden constructors produced the
// Scene's deformation resources. Only factory variants with implemented
// process semantics are listed; CGameFactory and the remaining factories are
// not claimed by this composition.
enum class RetailColladaFactory {
  defaultFactory, // CColladaDatabase::DefaultFactory (CColladaFactory).
  carFactory      // CCarFactory::getInstance 0x3081b5, used by Vehicle::Load.
};

// One active software composition per actual loaded Scene. Scene holds only a
// weak association; this owner retains Scene and all process dependencies.
// Returned process refs are borrowed and must not outlive it. Retained output
// views use the existing separate allocation/scene lifetime.
//
// DefaultFactory composes deferred morph/skin processes and may be recomposed
// after release. CarFactory composes the eager CCarMorphingMesh (persistent
// output and prepare gate) with the unchanged deferred base skin; it must be
// the Scene's first composition, and once released the Scene rejects any
// later composition because the original constructs that eager state once.
class RetailActorDeformationPipeline {
public:
  static std::shared_ptr<RetailActorDeformationPipeline>
      create(std::shared_ptr<RetailActorScene>,
             RetailColladaFactory = RetailColladaFactory::defaultFactory);
  ~RetailActorDeformationPipeline();
  RetailActorDeformationPipeline(const RetailActorDeformationPipeline&) = delete;
  RetailActorDeformationPipeline& operator=(const RetailActorDeformationPipeline&) = delete;
  RetailDeformationMesh& process(const RetailActorSceneMesh&) const;
  RetailActorScene& scene() const { return *owner; }
  RetailColladaFactory factory() const { return constructor; }

private:
  RetailActorDeformationPipeline(std::shared_ptr<RetailActorScene>, RetailColladaFactory);
  RetailDeformationMesh::Ptr build(RetailActorSceneMesh&);
  std::shared_ptr<RetailActorScene> owner;
  RetailColladaFactory constructor;
  std::map<const RetailActorSceneMesh*,RetailDeformationMesh::Ptr> processes;
};
