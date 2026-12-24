#include "world_host_player_attack.h"

#include "retail_camera.h"
#include "retail_hud.h"
#include "retail_lock.h"
#include "retail_npc.h"
#include "retail_player_object.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_npc_combat_binding.h"
#include "world_host_player.h"
#include "world_host_targets.h"

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

// OG-276: see world_host_player_attack.h. Each function is the original statement sequence; the ARM
// addresses in the comments are evidence only.

namespace {
[[noreturn]] void refuse(const std::string &what) { throw RetailCombatError(what); }

RetailCombatPoint normalized(const RetailCombatPoint &v) { return retailSceneNormalizeVector(v); } // GOT +0x2278

RetailCombatPoint sub(const RetailCombatPoint &a, const RetailCombatPoint &b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// `7500.0f * d + p` per axis (0x45ea6000; snipe 0x3058fc, Vehicle::shoot 0x310b8a): (k * d.x) + p.x,
// (k * d.y) + p.y, (d.z * k) + p.z.
RetailCombatPoint far7500(const RetailCombatPoint &d, const RetailCombatPoint &p) {
    constexpr float k = 7500.0f;
    return {k * d[0] + p[0], k * d[1] + p[1], d[2] * k + p[2]};
}

RetailWeaponState &requireWeapon(RetailWeaponState *weapon, const char *callee) {
    if (!weapon)
        refuse(std::string(callee) + ": the Weapon is NULL (original NULL dereference of getWeaponType).");
    return *weapon;
}

std::shared_ptr<RetailLevelObject> shared(RetailCombatObject object, const char *callee) {
    auto live = object->weak_from_this().lock();
    if (!live)
        refuse(std::string(callee) + ": the LevelObject is not shared-owned (no native identity to store).");
    return std::dynamic_pointer_cast<RetailLevelObject>(live);
}

RetailCombatObject levelObjectOf(const std::shared_ptr<RetailTargetEntity> &entity, const char *callee) {
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity.get());
    if (!object)
        refuse(std::string(callee) + ": Character +260 holds a target that is not a LevelObject.");
    return object;
}
} // namespace

// ================================================================== ported callees
// NPC::isTargetable 0x3011e5.
bool retailNpcIsTargetable(RetailPlayerAttackWorld &world, RetailCombatObject npc) {
    auto &t = world.targets();
    if (t.isDead(npc)) // vt+0x54
        return false;
    if (world.isDying(npc)) // GOT +0x107c Character::isDying 0x2f15a1
        return false;
    return (t.flags4(npc) & 4u) != 0; // 0x30120a lsls #0x1d
}

// PlayerTest::getAttackableTarget 0x303315.
RetailCombatObject retailPlayerGetAttackableTarget(RetailCharacterCombatHost &host, RetailPlayerAttackWorld &world,
                                                   RetailCombatObject self, RetailWeaponState *weaponPointer,
                                                   RetailCombatObject fallback) {
    auto &weapon = requireWeapon(weaponPointer, "PlayerTest::getAttackableTarget 0x303330");
    auto &t = world.targets();
    const bool melee = weapon.weaponType() == 0; // 0x303330
    std::vector<RetailCombatObject> candidates;   // irr::core::array<NPC*> (sp+0x38)
    for (RetailCombatObject object = t.firstObject(); object; object = t.nextObject(object)) { // 0x303360 / +0xc
        if (host.objectCategory(object) != 5) // 0x303374 s_type
            continue;
        if (!retailNpcIsTargetable(world, object)) // 0x30338e GOT +0x3edc
            continue;
        if (!t.isVisibleOnScreen(object)) // 0x303396
            continue;
        if (!retailWorldNpcIsHostileTo(t, object, self) && !melee) // 0x3033a2
            continue;
        candidates.push_back(object); // 0x3033ba GOT +0x1214 push_back
    }
    float range = static_cast<float>(weapon.range()); // 0x3033c0
    if (melee)
        range = range + range; // 0x3033d0
    const float range2 = range * range;            // 0x3033d8
    const RetailCombatPoint at = t.position(self); // 0x3033e6 vt+0x30
    if (candidates.empty())                        // 0x3033f6
        return fallback;
    RetailCombatObject best = nullptr; // sp+0x14
    float bestScore = 0.0f;            // sp+0x1c
    for (RetailCombatObject candidate : candidates) {
        const RetailCombatPoint p = t.position(candidate); // 0x303438 vt+0x30
        const float dx = at[0] - p[0];
        const float dy = at[1] - p[1];
        const float dz = at[2] - p[2];
        const float xx = dx * dx;
        const float yy = dy * dy;
        const float xy = xx + yy;
        const float zz = dz * dz;
        const float distance2 = xy + zz;
        if (melee && range2 < distance2) // 0x303414 fcmplt
            continue;
        const RetailCombatPoint n = normalized({p[0] - at[0], p[1] - at[1], p[2] - at[2]}); // 0x3034be
        const RetailCombatPoint f = world.front(self);                                     // 0x3034d2 vt+0x3c
        const float factor = world.npcCategory428(candidate) == 1 ? 0.6f : 1.0f;          // 0x3034e8 +0x1ac
        const float nx = n[0] * f[0];
        const float ny = n[1] * f[1];
        const float nxy = nx + ny;
        const float nz = n[2] * f[2];
        const float dot = nxy + nz;
        const float ratio = distance2 / range2;
        const float closeness = 1.0f - ratio;
        const float score = (dot * closeness) * factor;
        if (best && !(score > bestScore)) // 0x303544 fcmpgt
            continue;
        best = candidate;
        bestScore = score;
    }
    return best ? best : fallback; // 0x303568 / 0x3035a4
}

// PlayerTest::acquireTarget 0x3035d1.
void retailPlayerAcquireTarget(RetailPlayerAttackContext c) {
    auto *weapon = c.world.currentWeapon(); // Application +0x50 ->getCurrentWeapon 0x3314b9
    if (c.player.target())                  // +0x108
        return;
    auto *target = retailPlayerGetAttackableTarget(c.host, c.world, c.player.self(), weapon, nullptr);
    if (!target)
        return;
    if (target == c.player.target()) // 0x303600
        return;
    c.player.setTarget(target); // 0x303608 PlayerTest::_SetTarget(target, true)
    c.player.requestLock();     // +0x161 = 1
}

// PlayerTest::snipe(Weapon *) 0x30577d.
bool retailPlayerSnipe(RetailPlayerAttackContext c, RetailWeaponState &weapon) {
    auto &host = c.host;
    RetailCombatPoint start = c.player.position(); // 0x3057ae vt+0x30 (this + 4)
    start[2] = start[2] + 75.0f;                     // 0x3057b4 (0x42960000)
    const RetailCombatPoint lookAt = host.cameraLookAt();   // CameraManager::getLookAt 0x332001
    const RetailCombatPoint camera = host.cameraPosition(); // CameraManager::getPosition 0x331ff1
    RetailCombatPoint direction = normalized(sub(lookAt, camera)); // 0x3057fe
    const float range = static_cast<float>(weapon.range());       // 0x305806
    direction = {range * direction[0], range * direction[1], range * direction[2]};
    RetailCombatPoint point{0.f, 0.f, 0.f}, normal{0.f, 0.f, 0.f};
    RetailCombatObject object = nullptr;
    const RetailCombatObject me = c.player.self();
    const bool hit = c.world.castRay(me, start, direction, point, normal, object, true); // 0x305852
    if (object && host.objectCategory(object) == 5) {                                   // 0x30586c
        c.player.showBloodSplash(point); // 0x305980 Character::showBloodSplash
        RetailCombatPoint end = far7500(direction, start);
        weapon.snipe(true, start, end, normal); // 0x3059ca
    } else {
        RetailCombatPoint end = hit ? far7500(direction, start) : point; // 0x305876
        weapon.snipe(hit, start, end, normal);                           // 0x305890
    }
    if (object) { // 0x305894
        const std::int32_t category = host.objectCategory(object);
        if (category == 5 || category == 3) {
            host.objectShooted(object, weapon.damage(), me); // vt+0x9c (getDamage 0x33036d)
            if (c.world.targets().health(object) <= 0)      // vt+0x50
                c.world.onObjectKilled(object);             // PlayerTest::onObjectKilled 0x304c05
        }
    }
    if (weapon.clip() <= 0 && c.world.ammo(weapon.ammoType()) > 0) // 0x3058b2 / 0x3059e2
        weapon.reload(false, c.world.ammoStore());                 // Weapon::reload(false) 0x330bf9
    c.world.raisePlayerEvent(2); // 0x3058de EvPlayer(22, 2)
    return true;
}

// PlayerTest::photo(Weapon *) 0x303079.
bool retailPlayerPhoto(RetailPlayerAttackContext c, RetailWeaponState &weapon) {
    auto &host = c.host;
    const RetailCombatPoint lookAt = host.cameraLookAt();
    const RetailCombatPoint camera = host.cameraPosition();
    const RetailCombatPoint direction = normalized(sub(lookAt, camera)); // 0x3030da
    RetailCombatPoint seen{0.f, 0.f, 0.f};                               // sp+0x2c
    weapon.photo();                                                      // Weapon::photo 0x330ecd
    if (c.player.photoTargetCount() == 0) // +0x1e4 / +0x1ec
        return true;
    bool photographed = false;
    for (std::size_t i = 0; i < c.player.photoTargetCount(); ++i) { // 0x30310c (the count re-read each pass)
        RetailCombatObject object = c.player.photoTarget(i);
        if (!object)
            continue;
        if (!c.world.isEnabled(object)) // LevelObject::isEnabled 0x31683d
            continue;
        const RetailCombatPoint p = c.world.targets().position(object); // vt+0x30
        const RetailCombatPoint eye = host.cameraPosition();
        const RetailCombatPoint d = sub(p, eye);
        const float xx = d[0] * d[0];
        const float yy = d[1] * d[1];
        const float xy = xx + yy;
        const float zz = d[2] * d[2];
        const double length = std::sqrt(static_cast<double>(xy + zz)); // 0x30318e f2d, sqrt
        const RetailCombatPoint n = normalized(d);                      // 0x3031a2
        const float px = direction[0] * n[0];
        const float py = direction[1] * n[1];
        const float pxy = px + py;
        const float pz = direction[2] * n[2];
        const float dot = pxy + pz;
        float cosine = dot < -1.0f ? -1.0f : dot; // 0x3031dc fcmplt(dot, -1)
        if (!(cosine < 1.0f))                     // 0x3031ee fcmplt(v, 1)
            cosine = 1.0f;
        const float angle = std::acos(cosine); // acosf
        const float half = static_cast<float>(c.world.cameraFov()) * 0.5f;
        const float limit = ((half * 0.017453292f) * 7.0f) * 0.125f; // 0x3c8efa35, 7.0, 0.125
        if (!(angle < limit))
            continue;
        if (!c.world.canSeeLevelObject(c.player.self(), object, seen)) // 0x303240
            continue;
        const std::int32_t fov = c.world.cameraFov();
        const float scaled = static_cast<float>(length) * static_cast<float>(fov); // 0x303258 d2f, i2f
        if (!(scaled < 30000.0f)) // 0x46ea6000
            continue;
        if (!(scaled > 5000.0f)) // 0x459c4000
            continue;
        c.world.hudMessage(0x3056, 3000, 9); // 0x303296
        c.world.photographed(object);        // vt+0x60
        photographed = true;
    }
    if (!photographed && c.player.photoTargetCount() != 0) // 0x3032ac
        c.world.hudMessage(0x3057, 3000, 9);
    return true;
}

// PlayerTest::attack(bool first) 0x305a1d.
bool retailPlayerAttack(RetailPlayerAttackContext c, bool first) {
    auto &weapon = requireWeapon(c.world.currentWeapon(), "PlayerTest::attack 0x305a3e");
    if (weapon.weaponType() == 8 || weapon.weaponType() == 9) {
        if (!weapon.isReady(false)) // 0x305a84
            return false;
        if (c.world.cameraMode() != 4) // CameraManager +0x10
            return false;
        if (weapon.weaponType() == 8)
            return retailPlayerSnipe(c, weapon); // 0x305b58
        if (weapon.weaponType() == 9)
            return retailPlayerPhoto(c, weapon); // 0x305abc
        return false;
    }
    retailPlayerAcquireTarget(c); // 0x305a52
    if (weapon.isGun() || weapon.isProjectile())
        return retailPlayerAttackArmed(c, first);
    return retailPlayerAttackMelee(c, weapon, first);
}

// PlayerTest::attack 0x305a1d's gun / projectile tail (0x305a5a..0x305ae4), after acquireTarget.
bool retailPlayerAttackArmed(RetailPlayerAttackContext c, bool first) {
    const float speed = first ? 2.0f : 1.0f;              // 0x40000000 / 0x3f800000
    const std::uint32_t flags = c.player.movementFlags(); // +0xf0
    if (!(flags & 0x04000000u) && !first) {                // 0x305a64 / 0x305ac2
        c.player.ready(speed);                             // Character::ready 0x2f26ad
        return false;
    }
    // OG-706, a deliberate deviation: the target was disabled after this frame's PlayerTest::Update (which releases such a
    // lock): the lock goes and the shot leaves without a target. The original dereferences NULL in isFacingTarget.
    if (c.player.targetLocked() && !c.player.target())
        c.player.setTarget(nullptr);
    if (c.player.targetLocked() && !c.player.isFacingTarget()) // +0x162, PlayerTest::isFacingTarget 0x3025cd
        return false;
    return c.player.shoot(speed, first); // vt+0x14 PlayerTest::shoot 0x303b6d
}

// PlayerTest::attack 0x305a1d's melee tail (0x305ae6..0x305b64), after acquireTarget and the gun tests.
bool retailPlayerAttackMelee(RetailPlayerAttackContext c, RetailWeaponState &weapon, bool first) {
    const RetailCombatObject target = c.player.target(); // 0x305aea
    if (target) {
        const std::int32_t category = c.host.objectCategory(target); // 0x305af6
        if ((category == 5 || category == 8) && c.world.isDown(target)) {   // GOT +0x47c8
            const std::int32_t range = weapon.range() * 2;                  // 0x305b2c
            const std::int32_t cone = weapon.cone();
            if (c.player.isTargetInRange(static_cast<float>(range), static_cast<float>(cone)))
                return c.player.kick(); // 0x305b4e
        }
    }
    if (first)
        c.player.goToIdle(); // Character::goToIdle 0x2f1cfd
    return c.player.punch(); // 0x305b0c
}

// Vehicle::shoot 0x310909.
void retailVehicleShoot(RetailCharacterCombatHost &host, RetailPlayerAttackWorld &world, RetailCombatObject vehicle) {
    host.combatRealTime(); // 0x310930 device->getTimer()->getRealTime() (the value is unused)
    RetailCombatObject driver = world.vehicleDriver(vehicle); // +0x2b8
    if (!driver)
        return;
    auto *weapon = world.characterWeapon(driver); // vt+0xd8
    if (!weapon)
        return;
    if (weapon->weaponType() == 0)
        return;
    weapon->weaponType();          // 0x310964 (the value is unused)
    if (!weapon->isReady(false))   // 0x31096c
        return;
    auto &t = world.targets();
    RetailCombatObject target = world.lockTarget(); // Lock::getInstance()->+4 (sp+0xbc)
    // OG-706, a deliberate deviation: LevelObject::disable 0x316e81 looks at Lock+4 only for the Player's own target
    // (0x316e9e), and a tap in a car stores the target in the Lock alone (CameraManager::processTouchRelease 0x333095). A
    // pooled object that a script disabled has no scene, and the original dereferences NULL in its GetPosition 0x31684e.
    if (target && !world.hasScene(target)) {
        world.lockSetTarget(nullptr);
        target = nullptr;
    }
    RetailCombatObject self = vehicle;
    if (weapon->isGun()) {
        RetailCombatPoint point{0.f, 0.f, 0.f}, direction{0.f, 0.f, 0.f}, normal{0.f, 0.f, 0.f};
        RetailCombatPoint start = t.position(self); // 0x3109aa vt+0x30
        start[2] = start[2] + 100.0f;               // 0x42c80000
        bool resolved = false;
        if (target && host.objectCategory(target) == 5 && retailWorldNpcIsHostileTo(t, target, self)) // 0x310d28
            resolved = true;
        if (!resolved) {
            if (driver == t.player()) { // Character::isPlayer 0x2f1999
                target = retailPlayerGetAttackableTarget(host, world, self, weapon, target); // 0x310c64
            } else {
                for (RetailCombatObject object = t.firstObject(); object; object = t.nextObject(object)) {
                    if (host.objectCategory(object) != 5)
                        continue;
                    if (!retailWorldNpcIsHostileTo(t, object, self)) // 0x310a18
                        continue;
                    target = object;
                    break;
                }
            }
        }
        if (target) {
            // 0x310a22: the spread aim.
            const float rx = (static_cast<float>(host.combatRand48() % 100) - 50.0f) / 50.0f;
            const float ry = (static_cast<float>(host.combatRand48() % 100) - 50.0f) / 50.0f;
            const float rz = static_cast<float>(host.combatRand48() % 100) - 50.0f;
            const RetailCombatPoint aim = t.position(target); // vt+0x30
            const float spread = 200.0f - static_cast<float>(world.characterAccuracy(driver) * 2); // +0xfc
            const float ax = rx * spread + aim[0];
            const float ay = ry * spread + aim[1];
            const float az = ((rz / 50.0f) * spread + aim[2]) - start[2];
            direction = {ax - start[0], ay - start[1], az};
            if (host.objectCategory(target) == 3) // 0x310b06
                direction[2] = az + 100.0f;
            direction = normalized(direction); // 0x310b14
        } else {
            direction = world.front(self); // 0x310d38 vt+0x3c
        }
        world.lockSetTarget(target);                              // 0x310b1c
        const float range = static_cast<float>(weapon->range());  // 0x310b22
        const RetailCombatPoint ray{range * direction[0], range * direction[1], range * direction[2]};
        RetailCombatObject object = target;
        const bool hit = world.castRay(self, start, ray, point, normal, object, false); // 0x310b64
        target = object;
        if (target)
            host.objectShooted(target, weapon->damage(), self); // vt+0x9c
        RetailCombatPoint end = hit ? far7500(direction, start) : point;
        weapon->shootFromCar(hit, start, end, normal); // 0x310bd0
    } else if (weapon->isProjectile()) {
        RetailCombatPoint direction{0.f, 0.f, 0.f};
        if (target) {
            const RetailCombatPoint to = t.position(target); // 0x310cd8
            const RetailCombatPoint from = t.position(self);
            direction = normalized(sub(to, from)); // 0x310d0e
        } else {
            direction = world.front(self); // 0x310d52 (no normalize)
        }
        weapon->shootProjectile(direction); // 0x310d14
    }
    // 0x310bd4
    if (world.vehicleDriver(vehicle) != t.player()) // +0x2b8 re-read
        return;
    if (target && t.health(target) <= 0)
        world.onObjectKilled(target); // GetPlayer()->onObjectKilled 0x304c05
    world.raisePlayerEvent(2);        // 0x310c1e
    if (weapon->clip() <= 0 && world.ammo(weapon->ammoType()) > 0)
        weapon->reload(false, world.ammoStore()); // 0x310c58
}

// ================================================================== RetailWorldPlayerAttack
namespace {
// The production Player side: the canonical RetailPlayerObject and its K05 combat context.
class PlayerSide final : public RetailPlayerAttackSelf {
  public:
    PlayerSide(RetailCharacterCombatContext combat, RetailPlayerObject &player) : c(combat), p(player) {}
    RetailCombatObject self() override { return c.self.combatSelf(); }
    RetailCombatPoint position() override { return c.self.combatPosition(); }
    RetailCombatObject target() override { return levelObjectOf(p.target().entity(), "Character +260 (+0x108)"); }
    void setTarget(RetailCombatObject target) override {
        if (target)
            p.setPlayerTarget(shared(target, "PlayerTest::_SetTarget 0x301261"), true);
        else
            p.setPlayerTarget(nullptr, false); // OG-706: the lock of a lost target (retailPlayerAttackArmed)
    }
    void requestLock() override { p.lockRequested = true; }
    bool targetLocked() override { return p.targetLocked; }
    bool isFacingTarget() override { return p.isFacingTarget(); }
    std::uint32_t movementFlags() override { return p.movementState().movementFlags; }
    std::size_t photoTargetCount() override { return p.photoTargets.size(); }
    RetailCombatObject photoTarget(std::size_t index) override { return p.photoTargets.at(index); }
    void ready(float speed) override { retailCharacterReady(c, speed); }
    bool kick() override { return retailCharacterKick(c); }
    bool punch() override { return retailCharacterPunch(c); }
    bool isTargetInRange(float range, float cone) override { return retailCharacterIsTargetInRange(c, range, cone); }
    void showBloodSplash(const RetailCombatPoint &point) override { retailCharacterShowBloodSplash(c, point); }
    void goToIdle() override { c.self.combatGoToIdle(); }
    bool shoot(float speed, bool pressed) override { return c.self.combatShoot(speed, pressed); }

  private:
    RetailCharacterCombatContext c;
    RetailPlayerObject &p;
};
} // namespace

RetailPlayerObject &RetailWorldPlayerAttack::player(const char *callee) {
    auto *player = o.player ? o.player() : nullptr;
    if (!player)
        refuse(std::string(callee) + " on PlayerTest::GetPlayer 0x300dc9 = NULL (before world-load step 9).");
    return *player;
}

bool RetailWorldPlayerAttack::attack(bool first) {
    auto &p = player("PlayerTest::attack 0x305a1d");
    PlayerSide side(o.playerCombat.playerCombat(p), p);
    return retailPlayerAttack({o.combat, side, *this}, first);
}

void RetailWorldPlayerAttack::acquireTarget() {
    auto &p = player("PlayerTest::acquireTarget 0x3035d1");
    PlayerSide side(o.playerCombat.playerCombat(p), p);
    retailPlayerAcquireTarget({o.combat, side, *this});
}

void RetailWorldPlayerAttack::vehicleShoot(RetailVehicle &vehicle) { retailVehicleShoot(o.combat, *this, &vehicle); }

RetailAttackableTargetWorld &RetailWorldPlayerAttack::targets() { return o.targets; }

namespace {
RetailCharacter &character(RetailCombatObject object, const char *callee) {
    auto *result = dynamic_cast<RetailCharacter *>(object);
    if (!result)
        refuse(std::string(callee) + (object ? " on a LevelObject that is not a Character." : " on NULL."));
    return *result;
}
} // namespace

bool RetailWorldPlayerAttack::isDying(RetailCombatObject object) {
    return character(object, "Character::isDying 0x2f15a1").isDying();
}

std::int32_t RetailWorldPlayerAttack::npcCategory428(RetailCombatObject object) {
    auto *npc = dynamic_cast<RetailNpc *>(object);
    if (!npc)
        refuse("NPC +428 (PlayerTest::getAttackableTarget 0x3034e0) of a category-5 object that is not an NPC.");
    return npc->npcCategory428();
}

RetailCombatPoint RetailWorldPlayerAttack::front(RetailCombatObject object) {
    if (!object)
        refuse("LevelObject vt+0x3c GetFront of NULL (original NULL dereference).");
    return object->getFront();
}

bool RetailWorldPlayerAttack::isDown(RetailCombatObject object) {
    return character(object, "Character::isDown 0x2f1581").isDown();
}

// vt+0x60: NPC::photographed 0x2fd449 (+356 |= 0x20000), Vehicle::photographed 0x307b21 (+344 |= 0x8000),
// every other LevelObject LevelObject::photographed 0x2f1439 (`bx lr`).
void RetailWorldPlayerAttack::photographed(RetailCombatObject object) {
    if (!object)
        refuse("LevelObject vt+0x60 photographed of NULL (original NULL dereference).");
    if (auto *npc = dynamic_cast<RetailNpc *>(object)) {
        npc->flags356Word() |= 0x20000u;
        return;
    }
    if (auto *vehicle = dynamic_cast<RetailVehicle *>(object)) {
        vehicle->aiFlags() |= 0x8000u;
        return;
    }
}

bool RetailWorldPlayerAttack::isEnabled(RetailCombatObject object) {
    return (o.targets.flags4(object) & 1u) != 0; // LevelObject::isEnabled 0x31683d: +4 bit 0
}

bool RetailWorldPlayerAttack::canSeeLevelObject(RetailCombatObject self, RetailCombatObject other,
                                                RetailCombatPoint &point) {
    if (!self || !other)
        refuse("LevelObject::canSeeLevelObject 0x317381 of a NULL object (original NULL dereference).");
    return o.sight.canSeeLevelObject(*self, *other, point);
}

bool RetailWorldPlayerAttack::castRay(RetailCombatObject self, const RetailCombatPoint &start,
                                      const RetailCombatPoint &direction, RetailCombatPoint &point,
                                      RetailCombatPoint &normal, RetailCombatObject &object, bool detailed) {
    if (!self)
        refuse("LevelObject::CastRay 0x3179d5 on NULL (original NULL dereference).");
    return o.sight.castRay(*self, start, direction, point, normal, object, detailed);
}

std::int32_t RetailWorldPlayerAttack::cameraMode() { return o.camera.mode; } // CameraManager +0x10

std::int32_t RetailWorldPlayerAttack::cameraFov() { return o.camera.fov(); } // CameraManager::getFOV 0x331db1

void RetailWorldPlayerAttack::hudMessage(std::int32_t text, std::int32_t durationMs, std::int32_t slot) {
    if (!o.hud)
        refuse("Message::setMessage 0x329189: Application +0x4c CHudManager (K11 RetailWorldHud) is not bound.");
    o.hud().hud().message().setMessage(text, durationMs, slot); // CHudManager +0xac message172
}

void RetailWorldPlayerAttack::onObjectKilled(RetailCombatObject target) { o.frame.onObjectKilled(target); }

RetailCombatObject RetailWorldPlayerAttack::lockTarget() {
    if (!o.lock)
        refuse("Lock::getInstance 0x2fd1cd: Lock::s_lock's owner (K03) is not bound.");
    return o.lock().getInstance().target();
}

bool RetailWorldPlayerAttack::hasScene(RetailCombatObject object) { return object->sceneNode() != nullptr; } // +0x10

void RetailWorldPlayerAttack::lockSetTarget(RetailCombatObject target) {
    if (!o.lock)
        refuse("Lock::setTarget 0x2fd205: Lock::s_lock's owner (K03) is not bound.");
    o.lock().getInstance().setTarget(target);
}

void RetailWorldPlayerAttack::raisePlayerEvent(std::int32_t code) { o.events.raisePlayerEvent(code); }

RetailWeaponManager &RetailWorldPlayerAttack::weaponManager(const char *callee) {
    auto *manager = o.weapons ? o.weapons() : nullptr;
    if (!manager)
        refuse(std::string(callee) + ": Application +0x50 WeaponManager is NULL before world-load step 9.");
    return *manager;
}

RetailWeaponState *RetailWorldPlayerAttack::currentWeapon() {
    return weaponManager("WeaponManager::getCurrentWeapon 0x3314b9").getCurrentWeapon();
}

std::int32_t RetailWorldPlayerAttack::ammo(std::int32_t type) {
    return weaponManager("WeaponManager::getAmmo 0x331409").getAmmo(type, -1);
}

RetailWeaponAmmo &RetailWorldPlayerAttack::ammoStore() {
    return weaponManager("Weapon::reload 0x330bf9").ammunitionStore();
}

// Character vt+0xd8: PlayerTest::getWeapon 0x301745 (WeaponManager::getCurrentWeapon) for the Player,
// Character::getWeapon for an NPC (its RetailWeapon's Weapon object, K17).
RetailWeaponState *RetailWorldPlayerAttack::characterWeapon(RetailCombatObject object) {
    auto &actor = character(object, "Character vt+0xd8 getWeapon");
    if (auto *player = dynamic_cast<RetailPlayerObject *>(&actor))
        return player->currentWeapon();
    auto *weapon = actor.getWeapon();
    if (!weapon)
        return nullptr;
    if (!o.npcWeapon)
        refuse("Character vt+0xd8 getWeapon of an NPC driver: the K17 Weapon object owner is not bound.");
    return &o.npcWeapon(*weapon);
}

std::int32_t RetailWorldPlayerAttack::characterAccuracy(RetailCombatObject object) {
    return character(object, "Character +252").accuracyWord();
}

RetailCombatObject RetailWorldPlayerAttack::vehicleDriver(RetailCombatObject object) {
    auto *vehicle = dynamic_cast<RetailVehicle *>(object);
    if (!vehicle)
        refuse("Vehicle +0x2b8 (Vehicle::shoot 0x310909) of a LevelObject that is not a Vehicle.");
    return const_cast<RetailLevelObject *>(vehicle->driverObject());
}
