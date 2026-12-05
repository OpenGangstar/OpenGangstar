#pragma once

// OG-126: the original camera system (CameraManager and its cameras) as a
// renderer-independent component. Every function is a literal port of the
// matched original at the address in its comment; soft-float operations keep the
// original operand order and association, including the additions and
// multiplications by signed zero that the compiler left in the cross products.
// The original's external calls (LevelObject/Character/Vehicle virtuals, the
// touch screen, the sound listener, lrand48, the explosion shake timer) are host
// calls at their original call points (RetailCameraHost). The Irrlicht camera
// scene node is the plain RetailCameraNode record: CameraManager only writes its
// position, target, up vector and FOV, and the node has no parent, so
// updateAbsolutePosition leaves the absolute position equal to the position.
// See CAMERA.md for the integration contract.

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

using RetailCameraVector = std::array<float, 3>;
using RetailCameraObject = int32_t;                 // host identity of a LevelObject
inline constexpr RetailCameraObject retailCameraNull = -1;  // the original NULL

// CameraManager::getInstance0x332539: CameraManager(50.f, 8000.f, 0x3f5f66f3).
inline constexpr float retailCameraNear = 50.f;
inline constexpr float retailCameraInitialFar = 8000.f;
inline constexpr uint32_t retailCameraInitialFovBits = 0x3f5f66f3;  // 50 degrees
float retailCameraInitialFov();

// The camera scene node fields CameraManager writes (CCameraSceneNode +0x150 target,
// +0x15c up, +0x168 fov, +0x170 near, +0x174 far; relative position).
struct RetailCameraNode {
    RetailCameraVector position{0, 0, 0};    // addCameraSceneNode(0, (0,0,0), (0,0,100))
    RetailCameraVector target{0, 0, 100};
    RetailCameraVector up{0, 0, 1};          // setUpVector((0,0,1))
    float fov = retailCameraInitialFov();
    float nearValue = retailCameraNear;
    float farValue = retailCameraInitialFar; // GS3DStuff::load step 5 sets 9000 (host)
    // OG-382: CCameraSceneNode::setNearValue 0x2562ad / setFarValue 0x2562c5 / setFOV 0x2562f5 store the field
    // (+0x170 / +0x174 / +0x168), then call recalculateProjectionMatrix (vt+0x164, 0x25696d), which rebuilds the
    // projection the camera keeps (+0x284). That projection is the scene owner's: the session boundary installs
    // `recalculateProjectionMatrix` when load step 5 adds the camera to its scene manager and removes it with the
    // session. With no owner installed nothing reads a projection, and the setters only store.
    std::function<void()> recalculateProjectionMatrix;
    void setNearValue(float value) { nearValue = value; recalculate(); }
    void setFarValue(float value) { farValue = value; recalculate(); }
    void setFov(float value) { fov = value; recalculate(); }

  private:
    void recalculate() {
        if (recalculateProjectionMatrix)
            recalculateProjectionMatrix();
    }
};

// AnimatableType<vector3d<float>> (begin is inline in the original).
struct RetailCameraTransition {
    RetailCameraVector start{0, 0, 0}, end{0, 0, 0}, current{0, 0, 0};
    // The original CameraManager constructor leaves progress and duration
    // uninitialized (operator new memory) and sets mode 0; zero here. Hosts call
    // enterMode before the first update (GS3DStuff world load does).
    float progress = 0;
    int32_t mode = 0;
    bool interpolate = true;
    float duration = 0;
    void begin(const RetailCameraVector& from, const RetailCameraVector& to, float time);
    void update(float elapsed);  // AnimatableType<vector3d<float>>::Update0x331df5
};

struct RetailCameraVehicleSettings {  // Vehicle +0x3a4..+0x3b4 (ints)
    int32_t minDistance = 0;          // +0x3a4
    int32_t sideDistance = 0;         // +0x3a8
    int32_t positionHeight = 0;       // +0x3ac
    int32_t lookHeight = 0;           // +0x3b0
    int32_t lookAhead = 0;            // +0x3b4
};

struct RetailCameraTouchPoint {  // Point2D<short> +4/+6
    int16_t x = 0, y = 0;
};

// The original's external calls. Objects are host identities; retailCameraNull
// is the original NULL (the original dereferences NULL where noted; the port throws).
class RetailCameraHost {
  public:
    virtual ~RetailCameraHost() = default;
    // LevelObject
    virtual RetailCameraVector position(RetailCameraObject) = 0;      // vt+0x30 GetPosition
    virtual RetailCameraVector front(RetailCameraObject) = 0;         // vt+0x3c GetFront
    virtual RetailCameraVector right(RetailCameraObject) = 0;         // vt+0x38 GetRight
    virtual bool hasSceneNode(RetailCameraObject) = 0;                // +0x10 != NULL
    // sceneNode(+0x10)->getAbsoluteTransformation() (vt+0x38) words [8], [9], [10].
    virtual RetailCameraVector sceneNodeZAxis(RetailCameraObject) = 0;
    // Character
    virtual float heightAboveGround(RetailCameraObject) = 0;          // +0x9c (ground = Z - this)
    virtual RetailCameraVector cameraOffset(RetailCameraObject) = 0;  // vt+0xcc getCameraOffset
    virtual void setCameraOffset(RetailCameraObject, const RetailCameraVector&) = 0;  // vt+0xc8
    // FollowCamera's own PhysicAttributes: SetPhysicInfo(*owner->getPhysicAttributes()->info, 0)
    // then GetHeight(position, 0, false).
    virtual float followPhysicsHeight(RetailCameraObject owner, const RetailCameraVector& position) = 0;
    virtual RetailCameraObject playerTarget(RetailCameraObject player) = 0;  // PlayerTest::_GetTarget
    // Vehicle
    virtual int32_t velocityDirection(RetailCameraObject) = 0;       // Vehicle::getVelDirec0x311cdd
    virtual float speed(RetailCameraObject) = 0;                     // vt+0x58 GetSpeed
    virtual RetailCameraVector basisX(RetailCameraObject) = 0;       // +0x50
    virtual RetailCameraVector basisY(RetailCameraObject) = 0;       // +0x44
    virtual RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) = 0;
    virtual void vehicleCameraEnter(RetailCameraObject) = 0;         // Vehicle::onCameraEnter0x30a379
    // FPSCamera::enter0x333f71 after its flag test, in order: CHudManager::sniping,
    // PlayerTest::_SetTarget(0, false), hideMesh, sceneNode->setVisible(false),
    // CControlManager::unlock.
    virtual void fpsEnter(RetailCameraObject owner) = 0;
    // FPSCamera::exit0x3340c1 except setFOV(50): CControlManager::exitSniping(false),
    // showMesh, sceneNode->setVisible(true).
    virtual void fpsExit(RetailCameraObject owner) = 0;
    virtual bool menuConsumedCursors() = 0;                          // MenuManager::consumedCursors
    // FPSCamera::updateTouchInputs: getTouchIDList, then getTouchPoint per id.
    virtual std::vector<RetailCameraTouchPoint> touchPoints() = 0;
    // FPSCamera::scroll: player->SetRotation(player->GetRotation() * quaternion().set(0, 0, angle)).
    // retailCameraFpsRotatePlayer composes it with the original leaves.
    virtual void rotatePlayer(float angleRadians) = 0;
    // CameraManager::update
    virtual void setListener(const RetailCameraVector& position, const RetailCameraVector& lookAt,
                             const RetailCameraVector& up) = 0;  // SoundManager::setListenerPos
    virtual int32_t lrand48() = 0;
    virtual float cameraShakeTimer() = 0;                        // Explosion::s_cameraShakeTimer
    virtual void setCameraShakeTimer(float) = 0;
};

// quaternion product the host applies in rotatePlayer: GetRotation() * set(0,0,angle)
// (quaternion::set0x2185c9 and operator*0x24eb35).
std::array<float, 4> retailCameraFpsRotatePlayer(const std::array<float, 4>& rotation, float angleRadians);

struct RetailCameraBase {  // Camera: +4 position, +0x10 lookAt
    RetailCameraVector position{0, 0, 0}, lookAt{0, 0, 0};
};

class RetailHeightController;
class RetailHeightTerrain;
class b2World;
struct RetailHeightState;

// OG-173: FollowCamera +0x24, the private `new PhysicAttributes(1, NULL)` 0x31b29d of
// FollowCamera::FollowCamera0x333975: a one-slot PhysicAttributes with no body (and no jump
// state: its +0x70 byte is the ctor's 0), built over the native height controller in the
// terrain context and world of the owner it measures. Its pool slot is taken when it is
// constructed.
class RetailFollowCameraPhysics {
  public:
    RetailFollowCameraPhysics(RetailHeightTerrain&, b2World&);
    ~RetailFollowCameraPhysics();
    RetailFollowCameraPhysics(const RetailFollowCameraPhysics&) = delete;
    RetailFollowCameraPhysics& operator=(const RetailFollowCameraPhysics&) = delete;
    // FollowCamera::init0x333789 at 0x3337c4..0x3337ea: SetPhysicInfo0x31eb15(ownerInfo, 0)
    // (ownerInfo is *owner->getPhysicAttributes()->info, the owner's PhysicInfo[0]), then
    // GetHeight0x31ff49(position, 0, false).
    float ownerHeight(const RetailHeightState& ownerInfo, const RetailCameraVector& position);
    void setIsOnGround(bool value);  // SetIsOnGround0x319889(0, value)
    const RetailHeightState& info() const;  // PhysicInfo[0]
    int groupIndex() const;                 // pool index + 1
    // Whether these attributes were built in the terrain context and world of `owner`.
    bool inContext(const RetailHeightController& owner) const;

  private:
    std::unique_ptr<RetailHeightController> attributes;
};

struct RetailFollowCamera : RetailCameraBase {  // FollowCamera (0x34 bytes)
    RetailCameraObject owner = retailCameraNull;  // +0x1c
    bool resynchronize = false;                   // +0x20 (flag32)
    // +0x24: bound by RetailCameraManager::bindFollowPhysics. When it is bound, init performs the
    // original tail SetIsOnGround(0, false) on it; the host's followPhysicsHeight answers
    // SetPhysicInfo + GetHeight (RetailPlayerCameraHost does so on this object). A manager
    // without it (city_view's CityCameraHost answers GetHeight from production terrain) holds the
    // tail in groundTailPending; nothing reads the ground flags there.
    std::shared_ptr<RetailFollowCameraPhysics> physics;
    // Native representation: an init tail SetIsOnGround(0, false) that ran before the attributes
    // were bound (enterMode(0, NULL) with GS3DStuff::playerTest NULL); bindFollowPhysics applies
    // it after the ctor's tail, so the bound PhysicInfo[0] holds the original ground flags.
    bool groundTailPending = false;
    float previousHeight = 0;                     // +0x28 (uninitialized until init with an owner)
    float yawRate = 0, pitchRate = 0;             // +0x2c, +0x30
    void init(RetailCameraHost&, RetailCameraObject owner, int32_t mode);  // 0x333789
    void goBehind(RetailCameraHost&, RetailCameraObject object);         // 0x3339bd
    void updateAngles(int32_t horizontal, int32_t vertical);              // 0x33321d
    void update(RetailCameraHost&, float elapsed);                       // 0x333ab1
    void updatePosition(float elapsed, const RetailCameraVector& pivot, float distance,
                        const RetailCameraVector& yawAxis, const RetailCameraVector& pitchAxis,
                        float maximumPitch, float minimumPitch);          // 0x333451
    RetailCameraVector getFacing(RetailCameraHost&) const;               // 0x3336ad
};

struct RetailLockCamera : RetailCameraBase {  // LockCamera
    RetailCameraObject owner = retailCameraNull;  // +0x1c
    void init(RetailCameraHost&, RetailCameraObject owner, int32_t);     // 0x334a81
    void update(RetailCameraHost&, float);                               // 0x334c25
};

struct RetailVehicleCamera : RetailCameraBase {  // VehicleCamera (0x50 bytes)
    RetailCameraObject vehicle = retailCameraNull;  // +0x1c
    float distance = 0;                             // +0x20 (uninitialized until init with a scene node)
    float previousSpeed = 0;                        // +0x24
    RetailCameraVector lookOffset{0, 0, 0};         // +0x28
    RetailCameraVector positionOffset{0, 0, 0};     // +0x34
    float previousHeight = 0;                       // +0x40 (uninitialized until init with a scene node)
    float yawRate = 0, pitchRate = 0;               // +0x44, +0x48
    bool entered = false;                           // +0x4c
    void init(RetailCameraHost&, RetailCameraObject vehicle, int32_t);   // 0x33530d
    void goToSide(RetailCameraHost&, bool left);                        // 0x3351dd
    void updateAngles(int32_t horizontal, int32_t vertical);             // 0x3350fd
    void enter(RetailCameraHost&);                                       // 0x3351a1
    void update(RetailCameraHost&, float elapsed);                       // 0x335849
    void updatePosition(float elapsed, const RetailCameraVector& pivot, float distance,
                        const RetailCameraVector& yawAxis);              // 0x33560d
    RetailCameraVector getFacing(RetailCameraHost&) const;               // 0x335769
};

struct RetailFpsCamera : RetailCameraBase {  // FPSCamera (0x40 bytes)
    RetailCameraObject owner = retailCameraNull;  // +0x1c
    float verticalAngle = 0;                      // +0x20 degrees
    int32_t touchCount = 0;                       // +0x24
    int32_t pinchDistance = 0;                    // +0x28
    int32_t previousX = 0, previousY = 0;         // +0x2c, +0x30
    float zoomFov = 50.f;                         // +0x34 degrees
    float zoomRate = 0.1f;                        // +0x38
    bool entered = false;                         // +0x3c
    void init(RetailCameraHost&, RetailCameraObject owner, int32_t);     // 0x333fed
    void enter(RetailCameraHost&);                                       // 0x333f71
    void exit(RetailCameraHost&, RetailCameraNode&);                     // 0x3340c1
    void incVerticalAngle(float delta);                                  // 0x333db9
    static void zoom(RetailCameraNode&, int32_t degrees);                // 0x333f59
    void zoom(RetailCameraNode&, const std::vector<RetailCameraTouchPoint>&);  // 0x3342ad
    void scroll(RetailCameraHost&, const RetailCameraNode&, const std::vector<RetailCameraTouchPoint>&);  // 0x333e41
    void updateTouchInputs(RetailCameraHost&, RetailCameraNode&);        // 0x334389
    void update(RetailCameraHost&, RetailCameraNode&, float);            // 0x3344f5
};

// FreeLookCamera: not owned by CameraManager. init/update/debug are empty in the
// original; only the angle accumulators and updatePosition do work.
struct RetailFreeLookCamera : RetailCameraBase {
    float horizontalAngle = 0, verticalAngle = 0;  // +0x1c, +0x20
    void updateHorizontalAngle(int32_t extent, int32_t delta, float elapsed);  // 0x334645
    void updateVerticalAngle(int32_t extent, int32_t delta, float elapsed);    // 0x334695
    void setPosition(const RetailCameraVector&);                               // 0x334761
    void updatePosition(float elapsed, const RetailCameraVector& pivot, float distance,
                        const RetailCameraVector& yawAxis, const RetailCameraVector& pitchAxis,
                        float maximumPitch, float minimumPitch);                // 0x3347f9
};

// SceneCamera::Load0x334fe9: position = LevelObject::GetPosition() after
// LevelObject::Load, lookAt = the record's int words +0x58/+0x5c/+0x60 as floats.
// The record's far/fov/near words are stored but never read; init/update are empty.
struct RetailSceneCamera : RetailCameraBase {
    static RetailSceneCamera load(const RetailCameraVector& objectPosition,
                                  const std::array<int32_t, 3>& lookAtWords);
};

// CameraManager::processTouch inputs (TouchScreenBase/MenuManager/ScriptManager/timer).
struct RetailCameraTouchInput {
    int32_t id = -1;                      // touch id, -1 = none
    bool menuConsumedCursors = false;
    bool inCinematic = false;
    uint32_t realTime = 0;                // device timer getRealTime
    int16_t displacementX = 0, displacementY = 0;  // getTouchDisplacement(id) +4/+6
    std::optional<RetailCameraTouchPoint> touchPoint;  // getTouchPoint(id)
};

// CameraManager::processTouchRelease's decision. The original then performs the
// action itself (Lock/PlayerTest/tappedTarget); the host does it from this result.
enum class RetailCameraReleaseAction : int32_t {
    ignored,       // inputs disabled, menu consumed or cinematic: no state change
    none,          // no active touch: only used = false
    drag,          // long press or moved: flag155 set
    doubleTap,     // second tap within 499 ms
    tap,           // single tap: tappedTarget(touchPoint, current camera position)
};
struct RetailCameraReleaseInput {
    bool menuConsumedCursors = false;
    bool inCinematic = false;
    uint32_t realTime = 0;  // both getRealTime reads
};

// getClickedTarget0x332cf5 candidate: one GameObjectManager list entry in list order.
struct RetailCameraClickCandidate {
    RetailCameraObject object = retailCameraNull;
    int32_t type = 0;                 // LevelObject::s_type[object +0x24]
    bool enabled = false;             // LevelObject::isEnabled
    bool sceneNodeVisible = false;    // +0x10 != NULL && sceneNode->isVisible (vt+0x48)
    bool visibleOnScreen = false;     // LevelObject::isVisibleOnScreen
    bool clickable = false;           // +0x4 & 4
    bool dead = false;                // vt+0x54 isDead
    bool hasMesh = false;             // vt+0x5c getSkinMesh != NULL
    RetailCameraVector position{};    // vt+0x30
    std::array<RetailCameraVector, 2> box{};             // mesh getBoundingBox (vt+0x30)
    std::array<RetailCameraVector, 2> transformedBox{};  // mesh getTransformedBoundingBox (vt+0x34), type 3
};
RetailCameraObject retailCameraClickedTarget(const std::vector<RetailCameraClickCandidate>&,
                                             const std::array<RetailCameraVector, 2>& ray, bool primary,
                                             uint32_t playerFlags240);
// aabbox3d<float>::intersectsWithLine(line3d) 0x27e441 and its (middle, vector, half) leaf 0x27e141.
bool retailCameraBoxIntersectsLine(const std::array<RetailCameraVector, 2>& box,
                                   const std::array<RetailCameraVector, 2>& line);

enum class RetailCameraKind : int32_t { follow, lock, vehicle, scene, fps };

class RetailCameraManager {
  public:
    // CameraManager(near, far, fov, target): the four cameras with init(target 0).
    RetailCameraManager() = default;

    void enterMode(RetailCameraHost&, int32_t mode, RetailCameraObject target, float transition,
                   int32_t flags);                          // 0x3322bd
    void update(RetailCameraHost&, float dtMilliseconds);  // 0x332771
    bool updateTransition(RetailCameraHost&, float elapsed);  // 0x33257d
    void goToSide(RetailCameraHost&, bool left);           // 0x332145
    void goBehind(RetailCameraHost&, RetailCameraObject);  // 0x332201
    void updateUpVector(float angle);                       // 0x332081
    void setFov(int32_t degrees);                           // 0x331d8d
    int32_t fov() const;                                    // 0x331db1
    void processTouch(const RetailCameraTouchInput&);       // 0x332bf1
    RetailCameraReleaseAction processTouchRelease(const RetailCameraReleaseInput&);  // 0x333095 decision
    void setSceneCamera(const std::optional<RetailSceneCamera>& scene) { sceneCamera = scene; }
    // OG-173: the CameraManager ctor's FollowCamera +0x24 (FollowCamera::FollowCamera0x333975:
    // new PhysicAttributes(1, NULL), then init(target 0), whose tail is SetIsOnGround(0, false)).
    // The native manager is constructed without a height context, so the owner of the world binds
    // the attributes once (the tail runs here); a second bind throws.
    void bindFollowPhysics(std::shared_ptr<RetailFollowCameraPhysics>);
    // CameraManager::clean0x332011, called by GS3DStuff::unload 0x2de9f4 at world teardown: the
    // cameras are deleted (~FollowCamera deletes +0x24: ~PhysicAttributes frees its pool slot), the
    // manager is deleted and s_instance = NULL, so the next getInstance constructs a new one. The
    // native manager returns to the ctor state; the FollowCamera attributes are released here, so
    // this must run while the world's terrain context is alive (CAMERA.md "OG-173" lifetime).
    void clean();
    void setTouchScreenInputs(bool enabled) { touchScreenInputs = enabled; }
    bool touchScreenInputsEnabled() const { return touchScreenInputs; } // +0x98 (OG-353)
    bool isUsed() const { return used; }
    const RetailCameraVector& position() const { return current().position; }  // 0x331ff1
    const RetailCameraVector& lookAt() const { return current().lookAt; }      // 0x332001

    // State (original offsets).
    RetailCameraNode node;                     // +0x8 cameraNode
    uint32_t touch = 0;                        // +0x4
    RetailCameraObject target = retailCameraNull;  // +0xc
    int32_t mode = 0;                          // +0x10
    RetailCameraKind currentKind = RetailCameraKind::follow;  // +0x14
    RetailFollowCamera follow;                 // +0x18
    RetailLockCamera lock;                     // +0x1c
    RetailVehicleCamera vehicle;               // +0x20
    uint32_t lastTapTime = 0;                  // +0x24
    RetailFpsCamera fps;                       // +0x28
    RetailCameraTransition positionTransition; // +0x30
    RetailCameraTransition targetTransition;   // +0x64
    bool touchScreenInputs = false;            // +0x98
    bool used = false;                         // +0x99
    bool dragging = false;                     // +0x9a (flag154)
    bool released = false;                     // +0x9b (flag155)
    std::array<int32_t, 2> touchPoint{0, 0};   // +0x9c
    int32_t dragX = 0, dragY = 0;              // +0xa4, +0xa8
    std::optional<RetailSceneCamera> sceneCamera;  // +0xac
    RetailSceneCamera activeScene;             // the SceneCamera currentCamera points at in mode 3

    RetailCameraBase& current();
    const RetailCameraBase& current() const;

  private:
    void currentInit(RetailCameraHost&, int32_t flags);
    void currentUpdate(RetailCameraHost&, float elapsed);
    void currentEnter(RetailCameraHost&);
    void currentExit(RetailCameraHost&);
};
