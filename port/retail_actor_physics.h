#pragma once

#include "retail_height.h"

#include <memory>
#include <optional>

class RetailActorScene;
class RetailActorSceneNode;
class RetailJumpController;
struct RetailAnimationClock;

// Concrete original actor reads: explicit Character.sceneNode and getSkinMesh
// identities in the retained instance, never guessed from source indices/UIDs.
// The scene is retained; canonical owner and clock are borrowed and must outlive
// every body retaining this binding. Local setters do not refresh cached absolute
// position. Only the supported genuine skin transformed getter is accepted.
class RetailActorCollisionBinding final : public RetailPhysicsOwnerReads, public RetailPhysicsNodeReads {
public:
    RetailActorCollisionBinding(RetailPhysicsOwnerState&, const RetailAnimationClock&,
                               std::shared_ptr<RetailActorScene>, RetailActorSceneNode& actor,
                               RetailActorSceneNode& skin);
    const RetailPhysicsOwnerState& ownerIdentity() const override;
    float getPositionZCm() const override;
    float storedRootHeightCm() const override;
    RetailPhysicsZBounds transformedBoundingBoxCm() const override;
    // OG-352: LevelObject::CastRay 0x3179d5 detailed over the skin node (retailActorNodeCastRayMesh).
    bool castRayDetailedMesh(const RetailHeightPoint& start, const RetailHeightPoint& end) const override;
private:
    RetailPhysicsOwnerState& owner;
    const RetailAnimationClock& clock;
    std::shared_ptr<RetailActorScene> scene;
    RetailActorSceneNode& actor;
    RetailActorSceneNode& skin;
};

// On-foot body backend only. The world, live owner and shared terrain must outlive
// this object. An optional existing height controller is exclusively borrowed by
// this actor, must belong to the same terrain/world, and must outlive its body.
// This caller invariant is not inferred from raw addresses. Otherwise a one-slot
// height controller is
// constructed before the actor body with the original supplied-body NULL value.
// Owned attributes include the constructor's jump state (OG-644: +0x34..+0x74, one
// RetailJumpController over the live owner, which zeroes its current-jump counter);
// the owned height controller composes it as GetHeight 0x31ff49 does. Borrowed
// attributes keep their own jump state, which this object neither resets nor sees. The
// later actor body is never substituted into that constructor-only pointer.
// Body creation/destruction/placement/refiltering occur outside world.Step; native
// callbacks must not throw. The component does not install fake terrain/jump or
// scene callbacks, integrate movement, or own the live owner/scene hierarchy.
class RetailActorPhysics {
  public:
    RetailActorPhysics(RetailHeightTerrain&, b2World&, RetailPhysicsOwnerState&,
                       RetailHeightController* existingHeight = nullptr);
    ~RetailActorPhysics();
    RetailActorPhysics(const RetailActorPhysics&) = delete;
    RetailActorPhysics& operator=(const RetailActorPhysics&) = delete;
    // Original initPhysic body creation, idempotent when this actor already has
    // its body. Constant-input fixture adapter only: positionCm is the original
    // GetPosition result and the supplied bounds stand for the node's genuine
    // transformed getter result. This does not evaluate any scene getter.
    // Player is an explicit owner identity; nullptr gives the other-character role.
    void initialize(const RetailHeightPoint& positionCm, std::optional<RetailPhysicsZBounds> skinNodeBounds,
                    const RetailPhysicsOwnerState* player);
    // Live metadata retains the actual actor/getSkinMesh binding AFTER original
    // shape/mass creation. No box getter runs during initialization. Initial
    // position and player are the original initPhysic inputs; filter lookup is
    // separately live. Existing-body return precedes validation of new inputs.
    void initializeLive(const RetailHeightPoint&, std::shared_ptr<const RetailActorCollisionBinding>,
                        const RetailPhysicsOwnerState* player);
    // OG-190: PlayerTest::switchContext 0x301a75's Box2DUserInfo rebind (0x301b58..0x301b8a):
    // `delete collisionBody->data` (operator delete when non-NULL), then a fresh 28-byte record
    // {+0 the Character, +4 GS3DStuff::FindAMesh(sceneNode), +8..+0x14 0.0f, +0x18 / +0x19 0}
    // stored as the body's user data. Natively: the existing record is released and replaced by
    // {owner, no snapshot bounds, zero heights, jumpSurface false, opaque flag 0} whose live owner
    // and node reads are `binding` (the new scene's root and its FindAMesh node). No refilter
    // runs (the original calls none). A body-less actor is the original NULL collisionBody
    // dereference and throws.
    void rebindLiveMetadata(std::shared_ptr<const RetailActorCollisionBinding> binding);
    // Leaf body portion of Character::SetPosition, after the caller commits the
    // original scene setPosition/updateAbsolutePosition(false) and synchronizes
    // live owner Z/root Z. It uses the requested XY, preserves body angle and
    // refilters every shape. It does not zero velocity, reset height or cancel
    // destinations. Original out-of-world SetXForm freezing remains observable.
    void setBodyPositionAfterSceneUpdate(const RetailHeightPoint& requestedCm);
    // Fixture-only synchronization for the existing value-based metadata adapter.
    // Update when the real node bbox changes, before the original refilter site.
    // This operation alone does not invent a new refilter timing. Live bodies
    // reject this operation; their genuine getter runs inside filtering.
    void synchronizeSkinNodeBounds(std::optional<RetailPhysicsZBounds>);
    void removeCollisions();
    void resetCollisions();
    b2Body* body() const { return actorBody; }
    // Original NPC::Update dead-body release (0x2fffe0..0x30001a): delete the
    // body user data and DestroyBody, leaving PhysicAttributes alive. Native
    // order destroys first so contact callbacks still see the metadata.
    void destroyBody();
    b2World& physicsWorld() const { return world; }
    RetailPhysicsOwnerState& ownerState() const { return owner; }
    const RetailPhysicsBodyData* metadata() const { return bodyData.get(); }
    RetailHeightController& heightController() const { return *height; }
    // OG-644: the PhysicAttributes' jump state (NULL: borrowed attributes), and ContactFilter::
    // ShouldCollide's owner->+24->SetCurrentJumpShape 0x31ccf1 on it. Only GetJumpHeight 0x31a6fd from
    // 1500 cm or more clears it; destroyBody, rebinding, Init, SetPhysicInfo and ResetPhysicInfo do not.
    // Borrowed attributes throw.
    const RetailJumpController* jumpController() const { return ownedJump.get(); }
    void setCurrentJumpShape(b2Shape& surface);
    // Original saved category/mask/group; meaningful after successful initialize.
    const b2FilterData& savedFilter() const { return originalFilter; }

  private:
    b2World& world;
    RetailPhysicsOwnerState& owner;
    std::unique_ptr<RetailJumpController> ownedJump; // Outlives ownedHeight, which borrows it.
    std::unique_ptr<RetailHeightController> ownedHeight;
    RetailHeightController* height = nullptr;
    std::unique_ptr<RetailPhysicsBodyData> bodyData;
    b2Body* actorBody = nullptr;
    b2FilterData originalFilter{};
    void initializeBody(const RetailHeightPoint&, std::optional<RetailPhysicsZBounds>,
                        const RetailPhysicsOwnerState*, std::shared_ptr<const RetailActorCollisionBinding>);
};
