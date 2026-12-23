#include "retail_weapon_manager.h"
#include "retail_integer.h"

#include <utility>

namespace {
[[noreturn]] void refuse(const char *what) { throw RetailWeaponError(what); }

std::int32_t addInt32(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
std::int32_t mulInt32(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}
// __aeabi_idiv: truncating signed division. Division by zero is refused.
std::int32_t divInt32(std::int32_t a, std::int32_t b) {
    if (b == 0)
        refuse("Original __aeabi_idiv by zero.");
    if (a == INT32_MIN && b == -1)
        return INT32_MIN;
    return a / b;
}

constexpr char leftWeaponUid[] = "l_h_weapon-node";
constexpr char rightWeaponUid[] = "r_h_weapon-node";
constexpr char flashNodeUid[] = "flash_dummy_gun-node";

// WeaponManager::createWeapon / init: weapon type -> metatype (retail_weapon_manager.h).
constexpr const auto& weaponMetatypes = retailWeaponTypeMetatypes;
} // namespace

// ---- Weapon ---------------------------------------------------------------------------------

RetailWeaponState::RetailWeaponState(RetailWeaponSelf &self, RetailWeaponHost &h, RetailWeaponObjects &o)
    : owner(self), host(h), objects(o) {}

RetailWeapon &RetailWeaponState::weapon() {
    if (!scalars)
        refuse("Weapon scalar read before Weapon::Load (original uninitialized field).");
    return *scalars;
}
const RetailWeapon &RetailWeaponState::weapon() const {
    if (!scalars)
        refuse("Weapon scalar read before Weapon::Load (original uninitialized field).");
    return *scalars;
}

void RetailWeaponState::loadScalars(const CityWeaponMetatype &definition) {
    scalars.reset();
    scalars.emplace(definition);
    flagWord = definition.doubleWeapon ? flagWord | 1u : flagWord & ~1u;
    flagWord = definition.twoHanded ? flagWord | 4u : flagWord & ~4u;
}

void RetailWeaponState::setFlags(std::uint32_t value) {
    if (scalars && (((value & 1) != 0) != scalars->isDouble() || ((value & 4) != 0) != scalars->isTwoHanded()))
        refuse("Weapon flag bits 0/2 differ from the loaded definition.");
    flagWord = value;
}

bool RetailWeaponState::isGun() const {
    const auto type = weaponType();
    return type == 1 || type == 2 || type == 5 || type == 6 || type == 4 || type == 3 || type == 8;
}

void RetailWeaponState::show() {
    if (isGun() || isProjectile()) {
        const auto node = owner.sceneNode();
        if (!node)
            refuse("Weapon::show of a weapon without a scene node (original NULL dereference).");
        host.setVisible(node, true);
        if (isDouble()) {
            if (!flashNodes.second)
                refuse("Weapon::show of a double weapon without its second gun.");
            host.setVisible(flashNodes.second, true);
        }
    }
}

void RetailWeaponState::hide() {
    if (isGun() || isProjectile()) {
        const auto node = owner.sceneNode();
        if (!node)
            refuse("Weapon::hide of a weapon without a scene node (original NULL dereference).");
        host.setVisible(node, false);
        if (isDouble()) {
            if (!flashNodes.second)
                refuse("Weapon::hide of a double weapon without its second gun.");
            host.setVisible(flashNodes.second, false);
        }
    }
}

void RetailWeaponState::lock() {
    host.recordWeapon(weaponType(), true);
    locked = true;
}

void RetailWeaponState::unlock() {
    host.recordWeapon(weaponType(), false);
    if (weaponType() != 0)
        host.toggleWeaponSelector(true);
    locked = false;
}

void RetailWeaponState::reloadRocket() {
    if (rocket)
        return;
    if (clip() <= 0)
        return;
    rocket = objects.createRocket();
    objects.addGameObjectOfType(rocket);
}

void RetailWeaponState::drawMuzzleFlash(RetailWeaponNode node, const std::optional<RetailWeaponTimeline> &timeline) {
    if (!node)
        return;
    host.setVisible(node, true);
    if (!timeline)
        refuse("Weapon::drawMuzzleFlash reads a never-written timeline field.");
    if (*timeline) {
        host.setLoop(*timeline, false);
        host.jumpToStart(*timeline);
        host.setFlashCallback(*timeline, node);
    }
}

void RetailWeaponState::loadWeaponFlash(const std::string &name, RetailWeaponNode parent, RetailWeaponNode &node,
                                        std::optional<RetailWeaponTimeline> &timeline) {
    if (name.empty())
        return;
    node = host.constructFlash(name);
    if (!node)
        return;
    host.setMaterialFlag(node, 2, false);
    host.setMaterialFlag(node, 16, true);
    host.setVisible(parent, true);
    if (const auto dummy = host.sceneNodeFromUid(parent, flashNodeUid)) {
        host.addChild(dummy, node);
        host.drop(node);
        host.setVisible(node, false);
    }
    if (const auto controller = host.firstTimeline(node))
        timeline = *controller;
}

void RetailWeaponState::load(const std::string &sceneName, const RetailWeaponRecord &record) {
    loadScalars({sceneName, record.ammoType, record.clipSize, record.cone, record.damage, record.dryShootFrequency,
                 record.muzzleName, record.doubleWeapon, record.twoHanded, record.range, record.shootFrequency,
                 record.weaponType});
    if (const auto main = owner.sceneNode())
        loadWeaponFlash(record.muzzleName, main, flashNodes.muzzle, flashNodes.timeline);
    if (isDouble()) {
        flashNodes.second = host.constructSecondary(sceneName);
        if (!flashNodes.second)
            refuse("Weapon::Load second gun construction returned NULL (original NULL dereference).");
        host.setMaterialFlag(flashNodes.second, 2, true);
        host.setMaterialFlag(flashNodes.second, 16, true);
        if (const auto main = owner.sceneNode(); main && (owner.flags4() & 2))
            host.setVisible(main, true);
        host.updateAbsolutePosition(flashNodes.second, false);
        host.addToRoot(flashNodes.second);
        loadWeaponFlash(record.muzzleName, flashNodes.second, flashNodes.secondMuzzle, flashNodes.secondTimeline);
        if (const auto controller = host.firstTimeline(flashNodes.second); controller && *controller) {
            host.setLoop(*controller, false);
            host.jumpToEnd(*controller);
        }
    }
    if (const auto main = owner.sceneNode()) {
        if (const auto controller = host.firstTimeline(main); controller && *controller) {
            host.setLoop(*controller, false);
            host.jumpToEnd(*controller);
        }
    }
}

void RetailWeaponState::release() {
    // OG-665: one Weapon D2. When a call below throws, the error unwinds through owners that destroy this Weapon too
    // (~WeaponManager's clean, ~CityCombatDraw): their release does nothing, so the first error is the one reported.
    if (releaseBegun)
        return;
    releaseBegun = true;
    if (flashNodes.muzzle)
        host.remove(flashNodes.muzzle);
    if (flashNodes.secondMuzzle)
        host.remove(flashNodes.secondMuzzle);
    if (flashNodes.second)
        host.drop(flashNodes.second);
}

void RetailWeaponState::playDrySound() { sound(258); }

bool RetailWeaponState::isReady(bool ignoreClip) {
    const auto now = host.realTime();
    if (clip() > 0 || ignoreClip) {
        const auto last = lastShotTime;
        return now - last >= static_cast<std::uint32_t>(divInt32(1000, shootFrequency()));
    }
    const auto last = lastShotTime;
    if (now - last >= static_cast<std::uint32_t>(divInt32(1000, dryShootFrequency()))) {
        stamp();
        playDrySound();
    }
    return false;
}

void RetailWeaponState::playReloadSound() {
    switch (weaponType()) {
    case 1:
    case 2:
        sound(254);
        break;
    case 3:
        sound(257);
        break;
    case 4:
        sound(261);
        break;
    case 5:
        sound(264);
        break;
    case 7:
        sound(251);
        break;
    case 8:
        sound(272);
        break;
    default:
        break;
    }
}

void RetailWeaponState::playReloadSound(RetailWeapon &value) {
    if (&value != &weapon())
        refuse("Reload sound for another weapon.");
    playReloadSound();
}

void RetailWeaponState::reload(bool unlimited, RetailWeaponAmmo &ammo) { weapon().reload(unlimited, ammo, *this); }

void RetailWeaponState::playShootSound() {
    switch (weaponType()) {
    case 1:
    case 2:
        sound(270);
        break;
    case 3:
        if (flagWord & 8) {
            flagWord &= ~8u;
            sound(247);
        } else {
            flagWord |= 8;
            sound(249);
        }
        break;
    case 4:
        sound(248);
        break;
    case 5:
    case 6:
        if (flagWord & 8) {
            flagWord &= ~8u;
            sound(265);
        } else {
            flagWord |= 8;
            sound(253);
        }
        break;
    case 7:
        sound(269);
        break;
    case 8:
        sound(256);
        break;
    case 9:
        sound(259);
        break;
    default:
        break;
    }
}

void RetailWeaponState::shootProjectileFromCar(const RetailWeaponPoint &direction) {
    if (weaponType() == 7) {
        rocket = objects.createRocket();
        objects.addGameObjectOfType(rocket);
        if (rocket) {
            host.launchRocket(rocket, direction);
            setClip(retailSubtractInt32(clip(), 1));
            rocket = nullptr;
        }
    }
    stamp();
    playShootSound();
}

void RetailWeaponState::photo() {
    stamp();
    host.setPhotoTaken();
    playShootSound();
}

void RetailWeaponState::snipe(bool flag, const RetailWeaponPoint &start, const RetailWeaponPoint &direction,
                              RetailWeaponPoint &result) {
    setClip(retailSubtractInt32(clip(), 1));
    host.playBulletTrace(start, direction, flag, result);
    stamp();
    playShootSound();
}

void RetailWeaponState::shootFromCar(bool flag, const RetailWeaponPoint &start, const RetailWeaponPoint &direction,
                                     RetailWeaponPoint &result) {
    const auto type = weaponType();
    if (type == 2 && (flagWord & 2)) {
        flagWord &= ~2u;
        setClip(retailSubtractInt32(clip(), 1));
        host.playBulletTrace(start, direction, flag, result);
    } else if (type == 6) {
        setClip(retailSubtractInt32(clip(), 2));
        host.playBulletTrace(start, direction, flag, result);
        host.playBulletTrace(start, direction, flag, result);
    } else {
        flagWord |= 2;
        setClip(retailSubtractInt32(clip(), 1));
        host.playBulletTrace(start, direction, flag, result);
    }
    stamp();
    playShootSound();
}

void RetailWeaponState::shootProjectile(const RetailWeaponPoint &direction) {
    if (weaponType() == 7 && rocket) {
        drawMuzzleFlash(flashNodes.muzzle, flashNodes.timeline);
        host.launchRocket(rocket, direction);
        setClip(retailSubtractInt32(clip(), 1));
        rocket = nullptr;
    }
    stamp();
    playShootSound();
}

RetailWeaponPoint RetailWeaponState::origin(RetailWeaponNode muzzle) {
    if (!muzzle)
        refuse("Weapon::shoot without its muzzle flash node (original NULL dereference).");
    return host.muzzleOrigin(muzzle);
}

void RetailWeaponState::shoot(bool flag, const RetailWeaponPoint &direction, RetailWeaponPoint &result) {
    const auto type = weaponType();
    if (type == 2 && (flagWord & 2)) {
        drawMuzzleFlash(flashNodes.secondMuzzle, flashNodes.secondTimeline);
        flagWord &= ~2u;
        setClip(retailSubtractInt32(clip(), 1));
        host.playBulletTrace(origin(flashNodes.secondMuzzle), direction, flag, result);
    } else if (type == 6) {
        drawMuzzleFlash(flashNodes.muzzle, flashNodes.timeline);
        drawMuzzleFlash(flashNodes.secondMuzzle, flashNodes.secondTimeline);
        setClip(retailSubtractInt32(clip(), 2));
        host.playBulletTrace(origin(flashNodes.muzzle), direction, flag, result);
        host.playBulletTrace(origin(flashNodes.secondMuzzle), direction, flag, result);
    } else {
        drawMuzzleFlash(flashNodes.muzzle, flashNodes.timeline);
        flagWord |= 2;
        setClip(retailSubtractInt32(clip(), 1));
        host.playBulletTrace(origin(flashNodes.muzzle), direction, flag, result);
    }
    stamp();
    playShootSound();
}

// ---- Weapon game object ---------------------------------------------------------------------

RetailWeaponObject::RetailWeaponObject(RetailLevelObjectWorld &world, RetailWeaponHost &host,
                                       RetailWeaponObjects &objects)
    : RetailLevelObject(world), weaponState(selfView, host, objects) {}

RetailWeaponObject::~RetailWeaponObject() {
    try {
        weaponState.release();
    } catch (const std::exception &e) {
        retailTeardownAbort("Weapon D2 0x3304f1", e.what());
    }
}

void RetailWeaponObject::load(RetailWeaponRecord record, RetailLevelObjectFactory &factory) {
    const std::string sceneName = record.basic.model; // strlen/new[]/strcpy before LevelObject::Load
    RetailLevelObject::load(std::move(record.basic), factory);
    binding.reset();
    weaponState.load(sceneName, record);
    nameReleased = true; // delete[] LevelObject+28; LevelObject+28 = 0
}

RetailCombatWeaponBinding &RetailWeaponObject::combat() {
    if (!binding)
        binding.emplace(weaponState.weapon(), combatView);
    return *binding;
}

const char *RetailWeaponObject::name() const { return nameReleased ? nullptr : RetailLevelObject::name(); }

void RetailWeaponObject::setName(std::string_view value) {
    RetailLevelObject::setName(value);
    nameReleased = false;
}

RetailWeaponState &RetailWeaponObject::Combat::own(RetailWeapon &value) {
    auto &state = object.weaponState;
    if (&state.weapon() != &value)
        refuse("Combat call for another weapon.");
    return state;
}
bool RetailWeaponObject::Combat::isReady(RetailWeapon &w, bool npc) { return own(w).isReady(npc); }
RetailCombatPoint RetailWeaponObject::Combat::position(RetailWeapon &w) {
    own(w);
    return object.getPosition();
}
void RetailWeaponObject::Combat::shoot(RetailWeapon &w, bool blocked, const RetailCombatPoint &target,
                                       RetailCombatPoint &normal) {
    own(w).shoot(blocked, target, normal);
}
void RetailWeaponObject::Combat::shootProjectile(RetailWeapon &w, const RetailCombatPoint &direction) {
    own(w).shootProjectile(direction);
}
void RetailWeaponObject::Combat::reloadRocket(RetailWeapon &w) { own(w).reloadRocket(); }
void *RetailWeaponObject::Combat::sceneNode(RetailWeapon &w) {
    own(w);
    return object.RetailLevelObject::sceneNode();
}
void *RetailWeaponObject::Combat::secondaryNode(RetailWeapon &w) { return own(w).nodes().second; }
std::uint32_t RetailWeaponObject::Combat::flags4(RetailWeapon &w) {
    own(w);
    return object.flags();
}
std::int32_t RetailWeaponObject::Combat::metatype(RetailWeapon &w) {
    own(w);
    return object.metatype();
}

std::shared_ptr<RetailLevelObject> retailCreateWeaponObject(RetailLevelObjectWorld &world, RetailWeaponRecord record,
                                                            RetailLevelObjectFactory &factory, RetailWeaponHost &host,
                                                            RetailWeaponObjects &objects) {
    auto weapon = std::make_shared<RetailWeaponObject>(world, host, objects);
    weapon->load(std::move(record), factory);
    return weapon;
}

RetailWeaponState *RetailWeaponGameObjects::createWeapon(std::int32_t metatype) {
    auto &object = gom.createGameObjectFromMetatype(metatype);
    auto *weapon = dynamic_cast<RetailWeaponObject *>(&object);
    if (!weapon)
        refuse("Weapon metatype produced a non-Weapon object.");
    return &weapon->state();
}

RetailLevelObject *RetailWeaponGameObjects::createRocket() { return &gom.createGameObjectFromMetatype(126); }

void RetailWeaponGameObjects::addGameObjectOfType(RetailLevelObject *object) {
    if (!object)
        refuse("AddGameObjectOfType of a NULL object (original NULL dereference).");
    gom.lists().addGameObjectOfType(gom.world().tables.category[object->cachedMetatype()]);
}

void RetailWeaponGameObjects::destroyWeapon(RetailWeaponState &weapon) {
    auto *object = weapon.self().levelObject();
    gom.preflightDestroy(*object);
    weapon.release();
    gom.destroy(*object);
}

// ---- WeaponManager --------------------------------------------------------------------------

RetailWeaponManager::RetailWeaponManager(RetailWeaponAmmo &a, RetailWeaponObjects &o, RetailWeaponHost &s,
                                         RetailWeaponManagerHost &h)
    : ammo(a), objects(o), scene(s), host(h) {
    ammo.setUnlimited(false);
}

RetailWeaponManager::~RetailWeaponManager() {
    try {
        clean();
    } catch (const std::exception &e) {
        retailTeardownAbort("WeaponManager D2 0x331265 (clean 0x3311e9)", e.what());
    }
}

std::size_t RetailWeaponManager::checked(std::int32_t context) {
    if (context < 0 || context > 1)
        refuse("Original WeaponManager context outside 0..1 (out-of-bounds table access).");
    return static_cast<std::size_t>(context);
}

std::size_t RetailWeaponManager::playerContext() const { return checked(ammo.playerContextWord()); }

std::size_t RetailWeaponManager::resolve(std::int32_t context) const {
    return context == RetailWeaponAmmo::anyContext ? playerContext() : checked(context);
}

RetailWeaponManager::Weapons &RetailWeaponManager::row(std::size_t context) {
    if (!listed[context])
        refuse("WeaponManager weapon list read before init (original NULL dereference).");
    return lists[context];
}
const RetailWeaponManager::Weapons &RetailWeaponManager::row(std::size_t context) const {
    if (!listed[context])
        refuse("WeaponManager weapon list read before init (original NULL dereference).");
    return lists[context];
}

RetailWeaponState &RetailWeaponManager::at(std::size_t context, std::int32_t id) const {
    if (id < 0 || id >= 10)
        refuse("Original weapon index outside the 10-entry list.");
    auto *weapon = row(context)[static_cast<std::size_t>(id)];
    if (!weapon)
        refuse("WeaponManager list entry is NULL (original NULL dereference).");
    return *weapon;
}

void RetailWeaponManager::clean() {
    for (std::size_t context = 0; context < 2; ++context) {
        if (listed[context]) {
            for (auto &weapon : lists[context]) {
                if (weapon)
                    objects.destroyWeapon(*weapon);
                weapon = nullptr;
            }
            listed[context] = false;
        }
        ammunition[context] = false;
    }
}

void RetailWeaponManager::init() {
    for (std::size_t context = 0; context < 2; ++context) {
        listed[context] = true;
        auto &weapons = lists[context];
        weapons.fill(nullptr);
        weapons[0] = objects.createWeapon(weaponMetatypes[0]);
        at(context, 0).unlock();
        for (std::size_t id = 1; id < 10; ++id)
            weapons[id] = objects.createWeapon(weaponMetatypes[id]);
        ammunition[context] = true;
        ammo.counts()[context].fill(0);
    }
    host.toggleWeaponSelector(false);
}

std::int32_t RetailWeaponManager::getWeaponLimitedTo(std::int32_t) const { return limit[playerContext()]; }

std::int32_t RetailWeaponManager::getAmmo(std::int32_t type, std::int32_t context) const {
    if (!ammunition[resolve(context)])
        refuse("WeaponManager ammunition read before init (original NULL dereference).");
    return ammo.getAmmo(type, context);
}

void RetailWeaponManager::setAmmo(std::int32_t type, std::int32_t count, std::int32_t context) {
    if (!ammunition[resolve(context)])
        refuse("WeaponManager ammunition write before init (original NULL dereference).");
    ammo.setAmmo(type, count, context);
}

void RetailWeaponManager::limitToWeapon(std::int32_t id, std::int32_t context) { limit[resolve(context)] = id; }

RetailWeaponState *RetailWeaponManager::getCurrentWeapon() const {
    const auto context = playerContext();
    const auto index = currentIndex[context];
    if (index < 0 || index >= 10)
        refuse("Original current weapon index outside the 10-entry list.");
    return row(context)[static_cast<std::size_t>(index)];
}

RetailWeaponState *RetailWeaponManager::getWeaponInList(std::int32_t id, std::int32_t context) const {
    const auto slot = resolve(context);
    if (id < 0 || id >= 10)
        refuse("Original weapon index outside the 10-entry list.");
    return row(slot)[static_cast<std::size_t>(id)];
}

RetailWeaponState *RetailWeaponManager::weaponOfScene(RetailWeaponNode node) const {
    if (!node)
        return nullptr;
    for (std::size_t context = 0; context < lists.size(); ++context)
        if (listed[context])
            for (auto *weapon : lists[context])
                if (weapon && weapon->self().sceneNode() == node)
                    return weapon;
    return nullptr;
}

void RetailWeaponManager::unlockAllWeapons() {
    const auto context = playerContext();
    if (!listed[context])
        return;
    for (std::int32_t id = 0; id < 10; ++id)
        if (at(context, id).isLocked())
            at(context, id).unlock();
}

void RetailWeaponManager::lockAllWeapons() {
    const auto context = playerContext();
    previousIndex[context] = -1;
    if (listed[context])
        for (std::size_t id = 1; id < 10; ++id)
            if (auto *weapon = lists[context][id])
                weapon->lock();
    if (ammunition[context])
        ammo.counts()[context].fill(0);
    host.toggleWeaponSelector(false);
}

RetailWeaponNode RetailWeaponManager::setWeapon(RetailWeaponState *value, bool left) {
    if (!value)
        refuse("WeaponManager::setWeapon of a NULL weapon (original NULL dereference).");
    RetailWeaponNode node;
    const char *uid;
    if (left) {
        node = value->isDouble() ? value->nodes().second : nullptr;
        uid = leftWeaponUid;
    } else {
        node = value->self().sceneNode();
        uid = rightWeaponUid;
    }
    if (!player)
        refuse("WeaponManager::setWeapon before setPlayer (original uninitialized player).");
    const auto parent = scene.sceneNodeFromUid(host.characterSceneNode(player), uid);
    if (parent) {
        const auto primary = value->self().sceneNode();
        if (primary || value->weaponType() == 0) {
            scene.removeAll(parent);
            if (value->weaponType() != 0) {
                scene.addChild(parent, node);
                scene.setVisible(parent, true);
                scene.setVisible(primary, true);
            }
        }
    }
    return node;
}

void RetailWeaponManager::swapWeapon() {
    auto *value = getCurrentWeapon();
    setRHWeapon(value);
    if (!value->isDouble())
        if (const auto parent = scene.sceneNodeFromUid(host.playerSceneNode(), leftWeaponUid))
            scene.removeAll(parent);
    if (value->weaponType() == 7)
        value->reloadRocket();
    if (value->isDouble() || value->isTwoHanded() || value->weaponType() == 0)
        setLHWeapon(value);
}

void RetailWeaponManager::swapWeapon(std::int32_t id) {
    currentIndex[playerContext()] = id;
    swapWeapon();
}

bool RetailWeaponManager::isWeaponUsableFromVehicle(std::int32_t type) const {
    // Types outside 0..9 (unsigned) return the manager pointer in r0: nonzero.
    if (static_cast<std::uint32_t>(type) > 9)
        return true;
    return type >= 1 && type <= 6;
}

bool RetailWeaponManager::isWeaponUsable(std::int32_t type) {
    if ((host.playerFlags240() & 1024) && host.playerVehicle())
        return isWeaponUsableFromVehicle(type);
    return true;
}

RetailWeaponState *RetailWeaponManager::nextWeapon(std::int32_t count) {
    const auto context = playerContext();
    auto &current = currentIndex[context];
    auto &previous = previousIndex[context];
    const auto limited = limit[context];
    const auto usable = [&](std::int32_t id) {
        if (id < 0 || id >= 10)
            refuse("Original weapon index outside the 10-entry list.");
        auto *weapon = row(context)[static_cast<std::size_t>(id)];
        return weapon && !weapon->isLocked() && isWeaponUsable(weapon->weaponType());
    };
    if (static_cast<std::uint32_t>(limited) < 10) {
        previous = current;
        current = limited;
    } else if (previous != -1 && usable(previous)) {
        current = previous;
        previous = -1;
    } else {
        std::int32_t attempts = 0;
        while (count > 0 && attempts < 10) {
            if (current < -1 || current >= 10)
                refuse("Original current weapon index outside the 10-entry list.");
            current = (current + 1) % 10;
            if (usable(current))
                --count;
            else
                ++attempts;
        }
    }
    return getCurrentWeapon();
}

void RetailWeaponManager::addWeapon(RetailWeaponState *value) {
    if (!value)
        refuse("WeaponManager::addWeapon of a NULL weapon (original NULL dereference).");
    const auto context = playerContext();
    const auto type = value->weaponType();
    if (type < 0 || type >= 10)
        refuse("Original weapon type outside the 10-entry list.");
    auto &slot = row(context)[static_cast<std::size_t>(type)];
    if (slot)
        slot->setClipSize(addInt32(slot->clipSize(), value->clipSize()));
    else
        slot = value;
}

std::int32_t RetailWeaponManager::unlockWeapon(std::int32_t id) {
    auto *value = getWeaponInList(id);
    if (!value)
        refuse("WeaponManager::unlockWeapon of a NULL entry (original NULL dereference).");
    auto result = value->weaponType();
    std::int32_t reserve, extra;
    RetailWeaponState *other = nullptr;
    if (!value->isLocked()) {
        if (id == 1)
            other = getWeaponInList(2);
        else if (id == 5)
            other = getWeaponInList(6);
    } else {
        value->unlock();
    }
    if (other) {
        if (other->isLocked())
            other->unlock();
        result = other->weaponType();
        reserve = getAmmo(value->ammoType());
        extra = other->clipSize();
    } else {
        reserve = getAmmo(value->ammoType());
        extra = mulInt32(value->clipSize(), 2);
    }
    setAmmo(value->ammoType(), addInt32(extra, reserve));
    return result;
}

RetailWeaponState *RetailWeaponManager::createWeapon(std::int32_t type) {
    RetailWeaponState *value = nullptr;
    if (static_cast<std::uint32_t>(type) <= 9)
        value = objects.createWeapon(weaponMetatypes[static_cast<std::size_t>(type)]);
    if (value)
        if (const auto node = value->self().sceneNode())
            scene.setVisible(node, false);
    objects.addGameObjectOfType(value ? value->self().levelObject() : nullptr);
    return value;
}

std::int32_t RetailWeaponManager::getKeepWeaponsWhenBustedCost(const RetailWeaponShopEntry *shop, std::size_t count) {
    const auto context = playerContext();
    std::int32_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto &entry = shop[i];
        const auto category = entry.code & 0xffffu;
        const auto index = static_cast<std::int32_t>(entry.code) >> 16;
        const auto price10 = mulInt32(entry.price, 10);
        if (category == 163) {
            if (!at(context, index).isLocked()) {
                std::int32_t quantity = 1;
                if (index == 1) {
                    if (!at(context, 2).isLocked())
                        quantity = 2;
                } else if (index == 5) {
                    if (!at(context, 6).isLocked())
                        quantity = 2;
                }
                total = addInt32(total, divInt32(mulInt32(price10, quantity), 100));
            }
        } else if (category == 73 && index == 1) {
            const auto armor = host.playerContextArmor(static_cast<std::int32_t>(playerContext()));
            if (armor > 0)
                total = addInt32(total, divInt32(mulInt32(price10, armor), 20000));
        }
    }
    return total;
}

// ---- CHudManager::switchWeapon --------------------------------------------------------------

void retailHudSwitchWeapon(RetailWeaponManager &manager, RetailWeaponHud &hud) {
    auto *weapon = manager.nextWeapon(1);
    if (!weapon)
        refuse("CHudManager::switchWeapon: nextWeapon returned NULL (original NULL dereference).");
    hud.setWeaponAnim(weapon->weaponType());
    manager.swapWeapon();
    hud.setAmmoWeapon(weapon);
}

void retailHudSwitchWeapon(RetailWeaponManager &manager, RetailWeaponHud &hud, std::int32_t id) {
    auto *weapon = manager.getWeaponInList(id);
    if (!weapon)
        refuse("CHudManager::switchWeapon(int): getWeaponInList returned NULL (original NULL dereference).");
    hud.setWeaponAnim(weapon->weaponType());
    manager.swapWeapon(id);
    hud.setAmmoWeapon(weapon);
}

// ---- PlayerTest ----------------------------------------------------------------------------

void retailPlayerSwitchWeapon(RetailPlayerWeaponState &player, RetailPlayerWeaponHost &host,
                              RetailWeaponManager &manager, bool unarmed) {
    if (player.weaponSwitchLocked)
        return;
    if (unarmed)
        host.hudSwitchWeapon(0);
    else
        host.hudSwitchWeapon();
    manager.getCurrentWeapon();
    host.characterSwitchWeapon();
    if (auto *target = host.target(); target && host.category(target) == 5)
        host.notifyTargeted(target);
    auto *weapon = manager.getCurrentWeapon();
    if (!weapon)
        refuse("PlayerTest::switchWeapon: getWeapon returned NULL (original NULL dereference).");
    weapon->show();
}

// ---- SaveGame weapon blocks ------------------------------------------------------------------

std::int32_t RetailWeaponSaveSource::ammo(std::int32_t type, std::int32_t context) {
    return weaponManager.getAmmo(type, context);
}

RetailSaveWeaponState RetailWeaponSaveSource::weapon(std::int32_t id, std::int32_t context) {
    auto *value = weaponManager.getWeaponInList(id, context);
    if (!value)
        refuse("SaveGame::SampleAndSave of a NULL weapon entry (original NULL dereference).");
    return {value->isLocked(), value->clip(), value->clipSize()};
}

std::int32_t RetailWeaponSaveSource::weaponLimit() { return weaponManager.getWeaponLimitedTo(-1); }

void RetailWeaponSaveTarget::lockAllWeapons() { weaponManager.lockAllWeapons(); }

void RetailWeaponSaveTarget::restoreWeapon(std::int32_t id, std::int32_t context, std::int32_t clip,
                                           std::int32_t clipSize, bool unlock) {
    auto *value = weaponManager.getWeaponInList(id, context);
    if (!value)
        refuse("SaveGame::LoadAndApply of a NULL weapon entry (original NULL dereference).");
    value->setClip(clip);
    value->setClipSize(clipSize);
    if (unlock)
        value->unlock();
}

void RetailWeaponSaveTarget::setAmmo(std::int32_t type, std::int32_t count, std::int32_t context) {
    weaponManager.setAmmo(type, count, context);
}

void RetailWeaponSaveTarget::limitToWeapon(std::int32_t id) { weaponManager.limitToWeapon(id, -1); }
