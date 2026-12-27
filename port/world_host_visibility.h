#pragma once

// OG-200 (HOST_INVENTORY.md cluster K23): the production RetailVisibilityHost, the scene-graph side of
// GS3DStuff::updateVisibility 0x2dd7e1 (RetailVisibilityPass, retail_visibility.cpp, ports the pass)
// over the world session's own owners. Node identities:
//
//   [0, N)      the step-4 city graph (RetailVisibilityWorld::graph indices, the octree's scene nodes
//               and GS3DStuff::lightsNodes). ISceneNode::IsVisible / setVisible are this host's flags:
//               the step-4 state: BuildRootNodes 0x2dbbc9's setVisible(false) nodes (roots.hiddenNodes)
//               minus those SetVisibility(city, true) showed again (getMaterialCount() != 0: the mesh /
//               skinned nodes), so the moved billboard roots and the LOD roots stay hidden;
//               the children are the graph's minus the CColladaMeshSceneNodes the step-4
//               compile drawAll detached (RetailBatchCityStream::registeredNodes, CleanParents).
//   N           GS3DStuff::s_bulletManager (the K02 boundary's attached BulletTraceManager, ESNT_UNKNOWN,
//               no children).
//   N + 1 ...   the scene of one dynamicScene() call, numbered in the order the pass meets them: the
//               boundary's sky box ('sky_', no children) and sun glow billboard, its trail mesh nodes
//               (Trail +68: CMeshSceneNode 'mesh', visibility RetailTrail::visible()), and the
//               RetailActorSceneNodes of the actor graph (the objects' scenes, the Player, the Lock
//               billboard, the bullet impacts), whose children are numbered when the pass reads them.
//
// updateSpawnPoint is SpawnPoint::Update 0x307781 of the session's SpawnPoint system. The pass's
// CollisionBodyDef bodies (CreateStaticBodies 0x2ddf79; the inline b2World::DestroyBody / CreateBody +
// CreateShape of 0x2dd7e1) are the session's RetailGs3dCollisionBodies (OG-279, world_host_gs3d.h):
// destroyCollisionBodies / createCollisionBodies are its destroy / create; without that owner (NULL)
// both throw.

#include "retail_visibility.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class RetailActorScene;
class RetailGs3dCollisionBodies;
class RetailActorSceneNode;
class RetailGameObjectManagerLists;
class RetailLevelObject;
class RetailLockInstance;
class RetailPlayerObject;
class RetailSpawnPointSystem;
class RetailWorldCharacterCombat;
class RetailWorldExplosion;
class RetailWorldSessionBoundary;
struct RetailTrailMeshNode;
struct RetailBatchCityStream;
struct RetailCharacterCombatGlobals;
struct RetailExplosionGlobals;

// The scene nodes of other clusters' opaque statics (dynamicScene reads them only when set).
class RetailWorldVisibilityParts {
  public:
    virtual ~RetailWorldVisibilityParts() = default;
    // K15: Explosion::s_explosion (loadExplosion's scene; Explosion::getExplosionNode 0x32f625 returns it).
    virtual RetailActorSceneNode &explosionNode(void *explosion) = 0;
    // K18: Character::m_bloodSplash.
    virtual RetailActorSceneNode &bloodSplashNode(void *bloodSplash) = 0;
};

// OG-274: the production parts over the statics' native owners, resolved per call:
//   explosionNode    K15 RetailWorldExplosion::explosionScene's root (loadExplosion 0x32f68a stores it in
//                    s_explosion); a pointer that is not that root throws
//   bloodSplashNode  K18 RetailWorldCharacterCombat::bloodSplashScene's root (showBloodSplash 0x2f30d5's
//                    grab(s_bloodsplash) scene, m_bloodSplash); a pointer that host never grabbed throws
// An owner that is not composed answers NULL and throws naming the static.
struct RetailWorldVisibilityPartOwners {
    std::function<RetailWorldExplosion *()> explosion;     // K15
    std::function<RetailWorldCharacterCombat *()> combat; // K18
};

class RetailWorldVisibilityNodes final : public RetailWorldVisibilityParts {
  public:
    explicit RetailWorldVisibilityNodes(const RetailWorldVisibilityPartOwners &);
    RetailActorSceneNode &explosionNode(void *explosion) override;
    RetailActorSceneNode &bloodSplashNode(void *bloodSplash) override;

  private:
    RetailWorldVisibilityPartOwners o;
};

struct RetailWorldVisibilityOwners {
    std::function<const RetailVisibilityWorld *()> world;        // step 4 (NULL before)
    std::function<const RetailBatchCityStream *()> stream;       // step 4 compile (NULL before)
    std::function<RetailSpawnPointSystem *()> spawnPoints;       // SpawnPoint::s_spawnPoints (step 2)
    std::function<RetailGameObjectManagerLists *()> manager;     // GameObjectManager lists (GetFirst(0))
    std::function<RetailPlayerObject *()> player;                // GS3DStuff::playerTest
    std::function<RetailWorldSessionBoundary *()> boundary;      // sky box, sun glow, trails, bullets
    std::function<RetailLockInstance &()> lock;                  // Lock::getInstance 0x2fd1cd
    RetailExplosionGlobals &explosion;                           // Explosion::s_explosion
    RetailCharacterCombatGlobals &combat;                        // Character::m_bloodSplash
    RetailWorldVisibilityParts &parts;
    // OG-279: the CreateStaticBodies 0x2ddf79 CollisionBodyDefs (step 4; NULL before).
    std::function<RetailGs3dCollisionBodies *()> collisionBodies = {};
};

class RetailWorldVisibilityHost final : public RetailVisibilityHost {
  public:
    explicit RetailWorldVisibilityHost(const RetailWorldVisibilityOwners &);
    ~RetailWorldVisibilityHost() override;
    RetailWorldVisibilityHost(const RetailWorldVisibilityHost &) = delete;
    RetailWorldVisibilityHost &operator=(const RetailWorldVisibilityHost &) = delete;

    std::uint32_t type(std::uint32_t node) const override;
    bool visible(std::uint32_t node) const override;
    void setVisible(std::uint32_t node, bool) override;
    std::vector<std::uint32_t> children(std::uint32_t node) const override;
    void updateSpawnPoint(std::int32_t spawn, std::uint32_t elapsedMs) override;
    void destroyCollisionBodies(std::int32_t collision) override;
    void createCollisionBodies(std::int32_t collision) override;
    RetailVisibilityDynamic dynamicScene() override;
    // OG-670: one list-0 object's record of dynamicScene: its s_type category and its scene nodes, numbered as the
    // current pass's next identities.
    RetailVisibilityObject objectNodes(RetailLevelObject &object) const;

    std::uint32_t cityNodes() const; // N (throws before step 4)
    std::uint32_t bulletManagerNode() const { return cityNodes(); }
    // OG-399: the step-4 city graph the identities [0, N) number (its mesh bindings) and the step-4 compile stream
    // (its texture table); both throw before load step 4.
    const RetailVisibilityWorld &cityWorld() const;
    const RetailBatchCityStream &cityStream() const;
    // The RetailActorSceneNode of a dynamic identity (NULL for any other identity).
    RetailActorSceneNode *actorNode(std::uint32_t node) const;
    // OG-765: whether the scene of an actor identity was destroyed after the pass that listed it (the pointer is stale).
    bool actorDestroyed(std::uint32_t node) const;
    // OG-387: the scene node class behind an identity of the last pass (CCustomSceneManager::OnRegisterSceneNode
    // 0x2d7a59 calls each renderable entry's own vt+0x10): a step-4 city graph node, s_bulletManager, or one of the
    // current dynamicScene's nodes. An identity outside them throws.
    enum class NodeClass { city, bulletManager, skyBox, sunGlow, trail, actor };
    NodeClass nodeClass(std::uint32_t node) const;
    // The boundary's RetailTrailMeshNode of a trail identity (NULL for any other identity).
    const RetailTrailMeshNode *trailNode(std::uint32_t node) const;

  private:
    enum class Kind { skyBox, sunGlow, trail, actor };
    struct Dynamic {
        Kind kind;
        // RetailSkyBox, the boundary SunGlowNode, RetailTrailMeshNode or RetailActorSceneNode
        const void *object;
        // OG-765: the life of an actor node's scene. The list is read until the next pass, and the original keeps bare
        // pointers in it.
        std::weak_ptr<const void> scene = {};
        bool ownedByScene = false;
    };
    void bindCity() const;
    std::uint32_t add(Kind, const void *) const;
    std::optional<std::uint32_t> actor(RetailActorSceneNode *) const;
    std::optional<std::uint32_t> scene(RetailActorScene *) const;
    std::optional<std::uint32_t> trail(const void *trail) const;
    const Dynamic &dynamic(std::uint32_t node) const;
    RetailGs3dCollisionBodies &collisionBodies(const char *call) const;

    RetailWorldVisibilityOwners o;
    // The city graph's node flags (bound once, after step 4).
    mutable const RetailVisibilityWorld *city = nullptr;
    mutable std::vector<std::uint8_t> shown, detached;
    // The current dynamicScene's identities (N + 1 + index).
    mutable std::vector<Dynamic> dynamics;
};
