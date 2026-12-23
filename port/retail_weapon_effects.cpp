#include "retail_weapon_effects.h"

#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_game_object_manager.h"
#include "retail_scene.h"
#include "retail_timeline.h"

#include <cmath>

namespace {
using Point = RetailEffectPoint;
Point sub(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float length3(const Point &a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
// irr::core::lerp<vector3d<float>>0x243dfd: a + t * (b - a), per component
// (operator*(float, vector)0x243dbd scales the difference).
Point lerp(const Point &a, const Point &b, float t) {
    return {a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), a[2] + t * (b[2] - a[2])};
}
} // namespace

// ---- Explosion ------------------------------------------------------------

std::vector<RetailEffectObject> retailExplosionQueryOwners(
    b2World &world, float lowerX, float lowerY, float upperX, float upperY,
    const std::function<RetailEffectObject(const RetailPhysicsOwnerState &)> &owner) {
    b2AABB bounds;
    bounds.lowerBound.Set(lowerX, lowerY);
    bounds.upperBound.Set(upperX, upperY);
    b2Shape *shapes[100] = {};
    const int32 count = world.Query(bounds, shapes, 100);
    std::vector<RetailEffectObject> out;
    for (int32 i = 0; i < count && shapes[i]; ++i) {
        const auto *data = static_cast<const RetailPhysicsBodyData *>(shapes[i]->GetBody()->GetUserData());
        out.push_back(data && data->owner ? owner(*data->owner) : nullptr);
    }
    return out;
}

void retailDrawExplosion(RetailExplosionGlobals &globals, RetailExplosionHost &host, const Point &position) {
    host.loadExplosion(globals);
    void *node = globals.explosion;
    if (!node)
        throw RetailWeaponEffectError("Explosion::loadExplosion left s_explosion NULL (original NULL dereference).");
    host.setNodeVisible(node, true);
    host.setNodePosition(node, position);
    host.updateNodeAbsolutePosition(node, true);
    host.setMaterialFlag(node, 2, false);
    host.restartExplosionTimeline(node);
    globals.cameraShakeTimer = 1000.0f;
}

void retailApplyExplosionDamage(RetailExplosionHost &host, RetailEffectObject source, const Point &position,
                                float radius, std::int32_t damage) {
    const auto owners = host.queryOwners((position[0] - radius) / 100.0f, (position[1] - radius) / 100.0f,
                                         (radius + position[0]) / 100.0f, (radius + position[1]) / 100.0f);
    for (std::size_t i = 0; i < owners.size() && i < 100; ++i) {
        RetailEffectObject object = owners[i];
        if (!object || object == source)
            continue;
        if (!source)
            throw RetailWeaponEffectError("applyExplosionDamage without a source (original NULL dereference).");
        // Original order: the victim's GetPosition (vt+0x30) before the source's.
        const auto victimAt = host.objectPosition(object);
        const float factor = (radius - length3(sub(victimAt, host.objectPosition(source)))) / radius;
        float clamped = factor < 0.0f ? 0.0f : factor;
        clamped = clamped < 1.0f ? clamped : 1.0f;
        const auto amount = static_cast<std::int32_t>(static_cast<float>(damage) * clamped);
        host.objectApplyDamage(object, amount, nullptr, true);
        if (host.objectCategory(object) == 5) {
            if ((host.objectFlags240(object) & 0x10000u) && host.objectHealth(object) <= 0) {
                host.storeObjectFlags4(object, host.objectFlags4(object) & ~2u); // 0x32f8fe ldr / bics / str +4
                if (void *scene = host.objectSceneNode(object)) {
                    host.setNodeVisible(scene, false);
                    void *shadow = host.objectShadowNode(object);
                    if (!shadow)
                        throw RetailWeaponEffectError("Explosion victim without a shadow (original NULL dereference).");
                    host.setNodeVisible(shadow, false);
                }
                if (!host.objectIsPlayer(object) && host.lockTarget() == object)
                    host.lockClearTarget();
            }
        }
    }
}

// ---- Rocket ---------------------------------------------------------------

RetailRocketValues RetailRocketValues::fromRecord(const RetailRocketRecord &data) {
    // Rocket::Load0x32fb19: +64 = w76, +68 = w80, +72 = w92, +76 = w84, +80 = w72, +84 = w88.
    RetailRocketValues v;
    v.damage = data.unknown72[1];
    v.radius = data.unknown72[2];
    v.speed = data.unknown72[5];
    v.bodyRadius = data.unknown72[3];
    v.explosionScale = data.unknown72[0];
    v.launchDuration = data.unknown72[4];
    return v;
}

RetailRocket::RetailRocket(b2World &w, RetailRocketHost &h, RetailExplosionGlobals &globals,
                           RetailExplosionHost &explosionOwner, RetailRocketValues record)
    : world(w), host(h), explosion(globals), explosionHost(explosionOwner), values(record) {
    explosionHost.loadExplosion(explosion); // Explosion::loadExplosion (Rocket(int) tail)
}

void RetailRocket::beginDestruction() {
    if (begun)
        throw std::logic_error("RetailRocket::beginDestruction ran twice (one Rocket D2 0x32fd15).");
    begun = true;
    if (rocketBody) {
        rocketBody->SetUserData(nullptr); // the host owns the PhysicsBodyData record
        world.DestroyBody(rocketBody);
        rocketBody = nullptr;
    }
    if (isLaunched) {
        host.ownerRocketLaunched();
        timer88 = 0;
        isLaunched = false;
    }
}

RetailRocket::~RetailRocket() {
    if (begun)
        return;
    try {
        beginDestruction();
    } catch (const std::exception &e) {
        retailTeardownAbort("Rocket D2 0x32fd15 without RetailRocket::beginDestruction", e.what());
    }
}

void RetailRocket::launch(Point direction) {
    direction96 = direction;
    host.copyOwnerPhysicInfo();
    start108 = host.rocketPosition();
    isLaunched = true;
    timer88 = 0;
    host.reparentToRootKeepingTransform();
    if (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2] == 0.0f) {
        const Point right = host.rocketRight();
        direction = {-right[0], -right[1], -right[2]};
    } else {
        host.setRotation(retailSceneRotationFromTo(direction, {1.f, 0.f, 0.f}));
    }
    host.updateAbsolutePosition(false);
    host.setVisible(true);
    b2BodyDef definition;
    definition.linearDamping = 0.0f;
    definition.angularDamping = 0.0f;
    definition.isBullet = false;
    const float x = host.rocketPosition()[0] / 100.0f;
    definition.position.Set(x, host.rocketPosition()[1] / 100.0f);
    definition.allowSleep = true;
    rocketBody = world.CreateBody(&definition);
    if (!rocketBody)
        throw RetailWeaponEffectError("b2World::CreateBody failed for the rocket (original NULL dereference).");
    b2CircleDef circle;
    circle.radius = static_cast<float>(values.bodyRadius) / 100.0f;
    circle.density = 1.0f;
    circle.restitution = 0.0f;
    circle.friction = 0.3f;
    circle.filter.categoryBits = 2;
    circle.filter.maskBits = 0xffff;
    circle.filter.groupIndex = static_cast<std::int16_t>(host.physicsIndex() + 1);
    circle.isSensor = true;
    rocketBody->CreateShape(&circle);
    rocketBody->SetMassFromShapes();
    rocketBody->SetUserData(host.rocketBodyData());
    host.gomAdd();
    const float speed = static_cast<float>(values.speed);
    rocketBody->SetLinearVelocity(b2Vec2(speed * direction[0], speed * direction[1]));
    rocketBody->WakeUp();
    host.setIsOnGround(0, false);
}

void RetailRocket::update(std::int32_t elapsed) {
    if (rocketBody) {
        const float y = rocketBody->GetXForm().position.y * 100.0f;
        const float z = (y - start108[1]) / direction96[1] * direction96[2] + start108[2];
        host.rocketSetPosition({rocketBody->GetXForm().position.x * 100.0f, y, z});
    }
    if (isLaunched) {
        timer88 = static_cast<std::int32_t>(static_cast<std::uint32_t>(timer88) + static_cast<std::uint32_t>(elapsed));
        if (timer88 >= values.launchDuration) {
            host.ownerRocketLaunched();
            timer88 = 0;
            isLaunched = false;
        }
    }
    const float z = host.rocketPosition()[2];
    if (z <= host.groundHeight(host.rocketPosition()))
        explode(true);
    if (exploded92) {
        host.rocketFlags4() |= 16u;
        exploded92 = false;
    }
}

void RetailRocket::explode(bool drawEffect) {
    if (!rocketBody)
        throw RetailWeaponEffectError("Rocket::explode before launch (original NULL body dereference).");
    rocketBody->PutToSleep();
    exploded92 = true;
    host.playSound(260);
    if (drawEffect)
        retailDrawExplosion(explosion, explosionHost, host.rocketPosition());
    retailApplyExplosionDamage(explosionHost, host.rocketObject(), host.rocketPosition(),
                               static_cast<float>(values.radius), values.damage);
}

// ---- BulletTraceManager ----------------------------------------------------

RetailBulletTraceManager::RetailBulletTraceManager(RetailBulletTraceHost &h) : host(h) {
    for (std::size_t i = 0; i < 24; ++i) {
        indices[i] = static_cast<std::uint16_t>(i);
        vertexArray[i].color = i % 3 == 2 ? 0xff007777u : 0xffaaaaaau;
    }
}

void RetailBulletTraceManager::playBulletTrace(const Point &start, const Point &target, bool flag, const Point &impact) {
    if (activeTraces >= 8)
        return;
    RetailBulletTrace &trace = records[static_cast<std::size_t>(activeTraces)];
    trace.start = start;
    trace.target = target;
    trace.impactNormal = impact;
    trace.showImpact = !flag;
    const float length = length3(sub(trace.target, trace.start));
    trace.progress = 250.0f / length;
    trace.rate = 400.0f / length;
    trace.current = trace.rate + (-0.01f * trace.progress) * static_cast<float>(host.traceRand48() % 100);
    if (trace.current + trace.progress > 1.0f)
        trace.current = trace.rate - trace.progress;
    ++activeTraces;
}

void RetailBulletTraceManager::onAnimate() {
    for (std::int32_t i = 0; i < activeTraces; ++i) {
        auto &trace = records[static_cast<std::size_t>(i)];
        trace.current += trace.progress;
        if (trace.current > 1.0f) {
            if (trace.showImpact) {
                const auto n = static_cast<std::size_t>(i);
                host.impactSetVisible(n, true);
                host.impactSetPosition(n, trace.target);
                host.impactSetRotation(n, retailSceneRotationFromTo(trace.impactNormal, {1.f, 0.f, 0.f}));
                host.impactUpdateAbsolutePosition(n, true);
                host.impactRestartTimeline(n);
            }
            trace = records[static_cast<std::size_t>(activeTraces - 1)];
            --activeTraces;
            --i;
        }
    }
}

void RetailBulletTraceManager::onRegisterSceneNode(RetailBulletTraceSceneNode &node) const {
    if (activeTraces <= 0) // 0x2f036a ble
        return;
    const std::int32_t culling = node.automaticCulling();
    node.setAutomaticCulling(0); // EAC_OFF
    node.registerNodeForRendering(nullptr, nullptr, 6); // vt+0xbc (this, 0, 0, RenderPass6)
    node.setAutomaticCulling(culling);
}

void RetailBulletTraceManager::render() {
    const Point camera = host.cameraAbsolutePosition();
    host.setMaterialAndIdentity();
    for (std::int32_t i = 0; i < activeTraces; ++i) {
        const auto &trace = records[static_cast<std::size_t>(i)];
        const Point head = lerp(trace.start, trace.target, trace.current);
        const Point tail = lerp(trace.start, trace.target, trace.current - trace.rate);
        const Point view = sub(camera, head);
        const Point along = sub(tail, head);
        Point side{-view[1] * along[2] + view[2] * along[1], -view[2] * along[0] + view[0] * along[2],
                   -view[0] * along[1] + view[1] * along[0]};
        side = retailSceneNormalizeVector(side);
        side = {side[0] * 3.0f, side[1] * 3.0f, side[2] * 3.0f};
        const auto v = static_cast<std::size_t>(i) * 3;
        vertexArray[v].position = head;
        vertexArray[v + 1].position = {head[0] + side[0], head[1] + side[1], head[2] + side[2]};
        vertexArray[v + 2].position = tail;
    }
    host.drawTriangles(vertexArray, indices, static_cast<std::uint32_t>(activeTraces * 3),
                       static_cast<std::uint32_t>(activeTraces));
}

// ---- BulletTraceManager's scenes and driver calls (OG-431) ----------------------------------------------------------

RetailBillboardMaterial retailBulletTraceMaterial() {
    RetailBillboardMaterial material; // SMaterial ctor (0x2f101e)
    material.state.setFlag(2, false);
    material.state.setFlag(256, false);
    material.setType(13);
    material.state.setFlag(512, false);
    material.state.setFlag(1024, false);
    return material;
}

void retailWepaonAnimCallback(RetailTimeline &, void *node) {
    if (!node)
        throw std::invalid_argument("WepaonAnimCallback with NULL callbackData (the original calls through it).");
    static_cast<RetailActorSceneNode *>(node)->setVisible(false);
}

std::shared_ptr<RetailActorScene> retailConstructDefaultFactoryScene(const std::shared_ptr<RetailActorLoadedResource> &resource,
                                                                     RetailColladaAnimatorDatabase &animators,
                                                                     const std::string &name) {
    if (!resource)
        throw RetailWeaponEffectError("CColladaDatabase::constructScene(\"" + name +
                                      "\", true, DefaultFactory) without its CResFileManager load.");
    auto scene = std::make_shared<RetailActorScene>(resource);
    animators.attachSceneAnimator(*scene, name); // the constructScene(true) tail (OG-235)
    return scene;
}

std::shared_ptr<RetailActorScene> retailConstructBulletImpact(const std::shared_ptr<RetailActorLoadedResource> &resource,
                                                              RetailColladaAnimatorDatabase &animators) {
    auto scene = retailConstructDefaultFactoryScene(resource, animators, retailBulletImpactPath);
    scene->root().setVisible(false); // vt+0x50
    return scene;
}

void RetailBulletTraceSceneHost::impactSetVisible(std::size_t i, bool value) { bulletImpact(i).root().setVisible(value); }

void RetailBulletTraceSceneHost::impactSetPosition(std::size_t i, const RetailEffectPoint &p) {
    bulletImpact(i).root().setPosition(p);
}

void RetailBulletTraceSceneHost::impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion &q) {
    bulletImpact(i).root().setRotation(q);
}

void RetailBulletTraceSceneHost::impactUpdateAbsolutePosition(std::size_t i, bool recursive) {
    bulletImpact(i).root().updateAbsolutePosition(recursive);
}

bool RetailBulletTraceSceneHost::impactRestartTimeline(std::size_t i) {
    auto &scene = bulletImpact(i);
    if (scene.root().animatorCount() == 0)
        throw RetailWeaponEffectError("BulletTraceManager::OnAnimate: impact " + std::to_string(i) +
                                      " has no animator; the original reads the empty list's head.");
    auto *timeline = retailFirstAnimatorTimeline(scene.root());
    if (!timeline)
        return false;
    timeline->setLoop(false);
    timeline->jumpTo(timeline->startTime());
    timeline->setCallback(retailWepaonAnimCallback, &scene.root());
    return true;
}

void RetailBulletTraceSceneHost::setMaterialAndIdentity() {
    driverMaterial() = bulletTraceMaterial(); // setMaterial(material), setTransform(ETS_WORLD, matrix4())
}

void RetailBulletTraceSceneHost::drawTriangles(const std::array<RetailBulletTraceVertex, 24> &vertices,
                                               const std::array<std::uint16_t, 24> &indices, std::uint32_t vertexCount,
                                               std::uint32_t primitiveCount) {
    const auto &material = driverMaterial();
    if (!material)
        throw RetailWeaponEffectError("BulletTraceManager::render draws before its setMaterial.");
    RetailBulletTraceDraw draw;
    draw.material = *material;
    draw.vertices = vertices;
    draw.indices = indices;
    draw.vertexCount = vertexCount;
    draw.primitiveCount = primitiveCount;
    recordBulletTraceDraw(draw);
}
