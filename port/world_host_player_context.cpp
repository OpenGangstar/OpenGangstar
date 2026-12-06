// OG-190 (HOST_INVENTORY.md cluster K04): the production Player host. See world_host_player.h.
#include "world_host_player.h"

#include "FileSystemBase.h"
#include "retail_actor_deformation.h"
#include "retail_actor_physics.h"
#include "retail_actor_resource.h"
#include "retail_scene_pool.h"
#include "retail_session.h"
#include "retail_weapon_manager.h"
#include "world_host_achievements.h"
#include "world_host_boundary.h"
#include "world_host_hud.h"
#include "world_host_script_objects.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace {
// Map::setMap 0x328b41's two driver->getTexture names (.rodata 0x424190 / 0x4241a4).
constexpr const char *cityMapTexture = "./minimap_map.bmp";
constexpr const char *prisonMapTexture = "./prison_map.bmp";

// SetMaterialFiltering's trilinear LOD bias (literal 0x2dc58c = 0xc0400000).
constexpr float trilinearLodBias = -3.0f;

[[noreturn]] void playerAnswers(const char *method) {
    throw std::logic_error(std::string("RetailPlayerHost::") + method +
                           " is answered by RetailPlayerObject itself (RetailPlayerObject::CarHost) and never "
                           "reaches the RetailPlayerObjectHost.");
}
} // namespace

// ---------------------------------------------------------------- RetailWorldPlayerPhysics
void RetailWorldPlayerPhysics::resetPhysicInfo() { actor().heightController().reset(); }

// ---------------------------------------------------------------- RetailWorldPlayerContext
RetailWorldPlayerContext::RetailWorldPlayerContext(const RetailWorldPlayerContextOwners &owners) : o(owners) {}

RetailWorldPlayerContext::~RetailWorldPlayerContext() = default;

RetailPlayerObject &RetailWorldPlayerContext::player() const {
    if (!o.player)
        throw std::logic_error("GS3DStuff::playerTest is NULL (the Player host before PlayerTest(b2World*)).");
    return *o.player;
}

RetailWorldPlayerContext::Construction &RetailWorldPlayerContext::construction(const RetailActorScene &scene) {
    for (auto &record : constructions)
        if (record.scene.get() == &scene)
            return record;
    throw std::logic_error("switchContext scene that CColladaDatabase::constructScene (the Player host) did not build.");
}

std::vector<std::shared_ptr<RetailActorScene>> RetailWorldPlayerContext::scenes() const {
    std::vector<std::shared_ptr<RetailActorScene>> result;
    for (const auto &record : constructions)
        result.push_back(record.scene);
    return result;
}

std::shared_ptr<RetailActorPose> RetailWorldPlayerContext::pose(const RetailActorAnimationBinding &binding) const {
    for (const auto &record : constructions)
        if (record.binding.get() == &binding && record.operations)
            return record.operations->pose();
    return nullptr;
}

std::int32_t RetailWorldPlayerContext::realTime() { return static_cast<std::int32_t>(o.timer.getRealTime()); }

std::unique_ptr<RetailCharacterPhysics> RetailWorldPlayerContext::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return std::make_unique<RetailWorldPlayerPhysics>(o.terrain, o.world, owner);
}

void RetailWorldPlayerContext::freezeRunningScripts(std::int32_t context) {
    o.session.freezeRunningScripts(context, o.context);
}

void RetailWorldPlayerContext::unlockFrozenScripts() { o.session.unlockFrozenScripts(o.context); }

void RetailWorldPlayerContext::resetWantedLevel() { o.session.resetWantedLevel(); }

std::shared_ptr<RetailActorScene> RetailWorldPlayerContext::constructContextScene(const char *filename) {
    if (!filename)
        throw std::logic_error("CColladaDatabase::constructScene(NULL, DefaultFactory) (switchContext of a context "
                               "outside 0..1): the native resource reader has no NULL name.");
    const std::string name(filename);
    if (name.empty() || name.find('\0') != std::string::npos)
        throw std::invalid_argument("CColladaDatabase::constructScene of an empty name.");
    auto &resource = loaded[name]; // one CResFileManager load per name
    if (!resource)
        resource = RetailActorLoadedResource::load(o.files, name);
    for (const auto &node : resource->source()->model.nodes)
        if (!node.particleEmitters.empty())
            throw std::logic_error("CColladaDatabase::constructScene(\"" + name + "\", DefaultFactory): the "
                                   "SInstanceEmitter of SNode '" + node.name + "' is a collada::"
                                   "CParticleSystemSceneNode, which an actor scene has no native node for.");
    std::shared_ptr<RetailActorScene> scene;
    try {
        scene = std::make_shared<RetailActorScene>(resource);
    } catch (const std::exception &e) {
        throw std::runtime_error("CColladaDatabase::constructScene(\"" + name + "\", DefaultFactory): " + e.what());
    }
    // OG-402: PlayerTest::switchContext 0x301cc0 passes CColladaDatabase::DefaultFactory: its createSkin 0x29d061 /
    // createMorph 0x29d27d state is the scene's DefaultFactory deformation composition, which shares the scene's
    // ownership (they die together); CSkinnedMeshSceneNode registration and render read it.
    auto composition = RetailActorDeformationPipeline::create(scene, RetailColladaFactory::defaultFactory);
    auto *raw = scene.get();
    scene.reset();
    std::shared_ptr<RetailActorScene> owned(composition, raw);
    constructions.push_back(Construction{owned, nullptr, nullptr});
    return owned;
}

RetailPlayerContextAnimation RetailWorldPlayerContext::bindContextAnimation(RetailActorScene &scene, const char *bone) {
    auto &record = construction(scene);
    if (record.binding)
        throw std::logic_error("Character::bindAnimation ran twice on one context scene (switchContext binds a new "
                               "scene once).");
    if (!bone)
        throw std::invalid_argument("Character::bindAnimation without a root UID.");
    auto &movement = player().movementState();
    record.operations = std::make_unique<RetailActorAnimationHost>(record.scene, o.graph, o.animation);
    record.binding = std::make_unique<RetailActorAnimationBinding>(o.animation.catalog(), *record.operations,
                                                                   movement.animation, movement.movementFlags, bone);
    // The shadow node identity is an actual RetailActorSceneNode (the scene-operations contract);
    // bindAnimation's root addChild moved its subtree out of the scene's own children.
    auto *shadow = const_cast<RetailActorSceneNode *>(
        static_cast<const RetailActorSceneNode *>(record.binding->shadowInstance()));
    return {record.binding.get(), shadow};
}

void RetailWorldPlayerContext::filterNode(const RetailActorSceneNode &node, bool bilinear, bool trilinear) {
    for (std::size_t i = 0; i < node.materialCount(); ++i) {
        const auto &material = node.materialOwner(i);
        if (!material || material->current().texture.empty())
            continue; // TextureLayer[0].Texture == NULL
        auto &texture = filters[material->current().texture];
        const auto store = [&](std::uint8_t &field, std::uint8_t value, std::uint32_t bit) {
            if (field != value) {
                field = value;
                texture.dirty |= bit;
            }
        };
        if (!bilinear && !trilinear) {
            store(texture.filter25, 0, 0x2);
            store(texture.filter24, 0, 0x1);
            continue;
        }
        if (!bilinear && texture.lodBias != trilinearLodBias) { // __aeabi_fcmpeq
            texture.lodBias = trilinearLodBias;
            texture.dirty |= 0x20;
        }
        store(texture.filter25, 1, 0x2);
        store(texture.filter24, 1, 0x1);
    }
    for (const auto *child : node.children())
        filterNode(*child, bilinear, trilinear);
}

void RetailWorldPlayerContext::setContextMaterialFiltering(RetailActorScene &scene, bool bilinear, bool trilinear) {
    filterNode(scene.root(), bilinear, trilinear);
}

void RetailWorldPlayerContext::setMaterialFiltering(RetailActorSceneNode &node, bool bilinear, bool trilinear) {
    filterNode(node, bilinear, trilinear);
}

void RetailWorldPlayerContext::cullNode(RetailActorSceneNode &node, std::int32_t type) {
    node.setAutomaticCulling(type); // ISceneNode::setAutomaticCulling 0x272a31: +0x120 = type
    for (auto *child : node.children())
        cullNode(*child, type);
}

void RetailWorldPlayerContext::setContextCulling(RetailActorScene &scene, std::int32_t type) {
    cullNode(scene.root(), type);
}

RetailTextureFilterState RetailWorldPlayerContext::textureFilter(const std::string &texture) const {
    const auto found = filters.find(texture);
    return found == filters.end() ? RetailTextureFilterState{} : found->second;
}

void RetailWorldPlayerContext::bindBodyUserData(RetailActorScene &scene) {
    auto &record = construction(scene);
    auto &p = player();
    auto *physics = p.characterPhysics();
    if (!physics || !physics->actor().body())
        throw std::logic_error("Box2DUserInfo rebind: PlayerTest collisionBody (+0xb8) is NULL (original NULL "
                               "dereference).");
    auto *mesh = scene.root().findMesh(); // GS3DStuff::FindAMesh 0x2dc175
    if (!mesh)
        throw std::logic_error("Box2DUserInfo(this, FindAMesh(sceneNode)): the context scene has no mesh node; the "
                               "contact filter dereferences a NULL node.");
    auto binding = std::make_shared<RetailActorCollisionBinding>(physics->actor().ownerState(),
                                                                 p.movementState().animation, record.scene,
                                                                 scene.root(), *mesh);
    physics->actor().rebindLiveMetadata(std::move(binding));
}

void RetailWorldPlayerContext::hudSwitchWeapon(std::int32_t id) { retailHudSwitchWeapon(o.weapons, o.hud.weaponHud(), id); }

void RetailWorldPlayerContext::hudShowCash(bool show) { o.hud.showCash(show); }

void RetailWorldPlayerContext::updateContextSky(bool jail) {
    auto *sky = o.session.skyBoxNode();
    if (!sky)
        throw std::logic_error("PlayerTest::switchContext sky block: GS3DStuff::getSkyBox() is NULL before load step "
                               "7 (original NULL dereference at 0x301bf2).");
    retailSwitchContextSky(*sky, o.session.skyBoxTexture(), jail);
}

void RetailWorldPlayerContext::setMap(std::int32_t type) {
    const bool known = type == 0 || type == 1;
    if (known) {
        // `if (+0) driver->removeTexture(+0)` (vt+0x7c, CNullDriver::removeTexture 0x2c071d), then
        // +0 = driver->getTexture(name) (vt+0x54); the bounds follow in RetailMapState::setMap.
        if (mapTextureWord)
            o.driver.removeTexture(mapTextureWord);
        mapTextureWord = o.driver.getTexture(type == 0 ? cityMapTexture : prisonMapTexture);
    }
    // 0x328b88: (+0)->getSize()->Width for the scale words, whatever the type.
    const auto *texture = o.driver.texture(mapTextureWord);
    if (!texture)
        throw std::logic_error("Map::setMap(" + std::to_string(type) +
                               "): the Map texture (+0) is NULL (original NULL dereference at 0x328b8a).");
    if (known) {
        o.map.setMap(type == 0 ? RetailMap::city : RetailMap::prison, texture->image.width, texture->image.height);
        return;
    }
    const float textureSize = static_cast<float>(static_cast<std::int32_t>(texture->image.width));
    const float extent = o.map.maxX - o.map.minX;
    o.map.pixelsPerUnit = textureSize / extent;
    o.map.unitsPerPixel = extent / textureSize;
}

void RetailWorldPlayerContext::retroEffect(bool enabled) { o.hud.retroEffect(enabled); }

// ---------------------------------------------------------------- RetailWorldPlayerRespawn (OG-275)
void RetailWorldPlayerRespawn::respawn() {
    auto *player = o.world.player();
    if (!player)
        throw RetailPlayerNullDereference("PlayerTest::Respawn 0x3049e5 on PlayerTest::GetPlayer 0x300dc9 = NULL "
                                          "(SaveGame::LoadAndApply block 4 before world-load step 9).");
    player->respawn(*this);
}

RetailGameObjectManagerLists *RetailWorldPlayerRespawn::gameObjectLists() { return o.world.gameObjectLists(); }

RetailPlayerTeleportTarget RetailWorldPlayerRespawn::teleportTarget(RetailLevelObject &destination) {
    const auto handle = RetailWorldScriptGame::handle(&destination);
    RetailPlayerTeleportTarget target;
    const auto rotation = o.objects.rotation(handle);  // vt+0x34
    target.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
    const auto position = o.objects.position(handle);  // vt+0x30
    target.position = {position.x, position.y, position.z};
    target.material = o.objects.materialId(handle);    // vt+0x28
    target.triangle = o.objects.triangleId(handle);    // vt+0x2c
    return target;
}

RetailPlayerWeaponHost &RetailWorldPlayerRespawn::playerWeapons() { return o.weapons; }

// ---------------------------------------------------------------- RetailWorldPlayerCombat (OG-275)
namespace {
[[noreturn]] void playerCombatRefuse(const std::string &what) { throw RetailCombatError("Player combat view: " + what); }
} // namespace

class RetailWorldPlayerCombat::Self final : public RetailCharacterCombat {
  public:
    Self(RetailPlayerObject &p, RetailWorldPlayerCombatOwners &owners) : player(p), o(owners) {}
    RetailPlayerObject &player;

    std::uint32_t &combatFlags240() override { return player.movementState().movementFlags; }
    std::int32_t combatAnimation() override { return player.currentAnimationId(); }
    std::int32_t &combatNextAnimation() override { return player.nextAnimationWord(); }
    std::int32_t &combatPunchIndex() override { return player.punchIndexWord(); }
    std::int32_t &combatPunchLast() override { return player.punchLastWord(); }
    std::int32_t &combatKickIndex() override { return player.kickIndexWord(); }
    std::int32_t &combatAccuracy() override { return player.accuracyWord(); }
    float combatHeight156() override { return player.height156Value(); }
    RetailCombatObject combatSelf() override { return &player; }
    RetailCombatObject combatTarget() override {
        const auto entity = player.target().entity();
        if (!entity)
            return nullptr;
        auto *object = dynamic_cast<RetailLevelObject *>(entity.get());
        if (!object)
            playerCombatRefuse("the Character +260 target is not a LevelObject.");
        return object;
    }
    std::int32_t combatCategory() override { return player.levelCategory(); }
    std::int32_t combatCategory428() override { return player.npcCategory428(); }
    std::int32_t combatFaction() override {
        playerCombatRefuse("NPC +424 faction read on the Player (the combat code reads it for category 5 only).");
    }
    std::uint32_t combatFlags356() override {
        playerCombatRefuse("NPC +356 flags read on the Player (the combat code reads it for category 5 only).");
    }
    bool combatSetAnimation(std::int32_t id, float speed, bool loop, bool root, bool directional) override {
        return player.setAnimation(id, speed, loop, root, directional); // vt+0xa0 0x2f1d91
    }
    // OG-276: vt+0xa4 PlayerTest::shoot 0x303b6d (thunk 0x303b59): Character::shoot 0x2f55d1 on this + 4
    // (the OG-143 retailCharacterShoot over this view); when it shot, EventManager::raise(EvPlayer(22, 2))
    // on Application +0x38 (the Character host's EvPlayer row, constructed and destroyed on the stack);
    // returns 1. Otherwise returns 0.
    bool combatShoot(float speed, bool pressed) override {
        if (!retailCharacterShoot({*this, o.host, o.character, o.globals}, speed, pressed))
            return false;
        o.events.raisePlayerEvent(2);
        return true;
    }
    RetailCombatWeapon *combatWeaponOrNull() override {
        auto *state = player.currentWeapon(); // PlayerTest::getWeapon 0x301745
        if (!state)
            return nullptr;
        auto *object = dynamic_cast<RetailWeaponObject *>(state->self().levelObject());
        if (!object)
            playerCombatRefuse("the current WeaponManager weapon is not a canonical Weapon object (no combat view).");
        return &object->combat();
    }
    RetailCombatPoint combatPosition() override { return player.getPosition(); }
    RetailCombatPoint combatFront() override { return player.getFront(); }
    RetailCombatPoint combatRight() override { return player.getRight(); }
    RetailActorHeadingQuaternion combatRotation() override { return scene().root().rotation(); }
    void combatSetRotation(const RetailActorHeadingQuaternion &q) override { scene().root().setRotation(q); }
    std::int32_t combatSpecificAnimation(std::int32_t id) override { return player.getSpecificAnimation(id); }
    bool combatIsPlayer() override { return player.isPlayer(); }
    bool combatIsDead() override { return player.isDead(); }
    void combatGoToIdle() override { player.goToIdle(); }
    void combatRunToLocation(const RetailCombatPoint &p) override { player.runToLocation(p); }
    void combatRemoveCollisions() override { player.removeCollisions(); }
    void combatResetCollisions() override { player.resetCollisions(); }
    void combatHide() override { player.hide(); }
    void combatSetNpcHitByCar(bool value) override { player.setNpcHitByCar(value); }
    void combatShadowSetVisible(bool value) override {
        if (!player.shadowNode())
            playerCombatRefuse("the Character shadow node (+176) is NULL (original NULL dereference).");
        player.shadowNode()->setVisible(value);
    }
    void combatHijacked() override { transition("Character::hijacked 0x2f64b9"); }
    // OG-326: the K07 Player body of Character::positionInVehicle 0x2f4a79 (RetailWorldPlayerScript).
    void combatPositionInVehicle(bool left) override { o.script.positionInVehicle(left); }
    void combatExitVehicle(bool) override { transition("Character::exitVehicle 0x2f6001"); }
    void combatGetInVehicle(bool) override { transition("Character::getInVehicle 0x2f390d"); }
    void combatCloseVehicleDoorFromInside(bool) override {
        transition("Character::closeVehicleDoorFromInside 0x2f1921");
    }
    void combatThrowOutDriver(bool) override { transition("Character::throwOutDriver 0x2f4cf9"); }
    RetailCombatSeatVehicle &combatVehicle() override {
        // Character +188: the Player's object word (RetailPlayer::vehicle, OG-255), dereferenced.
        const auto word = player.carState().vehicle;
        if (!word)
            playerCombatRefuse("Character +188 (the Player's vehicle) is NULL (original NULL dereference).");
        auto view = o.frame.vehicleObject(word);
        auto *seat = dynamic_cast<RetailCombatSeatVehicle *>(view.get());
        if (!seat)
            playerCombatRefuse("the K20 seat of object word " + std::to_string(word.id()) + " has no combat seat view.");
        seatView = std::move(view);
        return *seat;
    }

  private:
    RetailActorScene &scene() {
        if (!player.sceneNode())
            playerCombatRefuse("turnTowardTarget without a scene node (original NULL dereference).");
        return *player.sceneNode();
    }
    // OG-326: every caller of these is NPC code in the original (Character::switchMoveAnimation 0x2f661d via
    // NPC::switchAnim 0x2fd99a, Character::enterVehicle 0x2f50c9 via NPC::Update); none is virtual or
    // address-taken, so the original never runs them on the Player. OG-368 rechecked this before building a Player
    // RetailCharacterVehicleTransition and found no path for one: every address word is only in .dynsym / .symtab,
    // no .rel.dyn entry names them, and PlayerTest's Character vtable (address point 0x4aaf6c, offset-to-top -4 at
    // 0x4aaf64) ends at slot 0xe0 Character::goToVehicle 0x2f2ed9 without any of them.
    [[noreturn]] void transition(const char *original) {
        playerCombatRefuse(std::string(original) +
                           " on the Player has no native owner: the original reaches it only from NPC code "
                           "(NPC::switchAnim 0x2fd99a / NPC::Update 0x30071a; not virtual, so PlayerTest's Character "
                           "vtable 0x4aaf64 holds no override), and the Player's car transitions are RetailPlayer's.");
    }
    RetailWorldPlayerCombatOwners &o;
    std::shared_ptr<RetailCharacterVehicle> seatView; // keeps the returned seat alive
};

RetailWorldPlayerCombat::RetailWorldPlayerCombat(const RetailWorldPlayerCombatOwners &owners) : o(owners) {}

RetailWorldPlayerCombat::~RetailWorldPlayerCombat() = default;

RetailCharacterCombatContext RetailWorldPlayerCombat::playerCombat(RetailTargetEntity &entity) {
    auto *player = dynamic_cast<RetailPlayerObject *>(&entity);
    if (!player)
        playerCombatRefuse("RetailPlayerCombatSource::playerCombat of an entity that is not the canonical Player.");
    if (!self || &self->player != player)
        self = std::make_unique<Self>(*player, o);
    return {*self, o.host, o.character, o.globals};
}

// ---------------------------------------------------------------- RetailWorldPlayerHud (K11)
bool RetailWorldPlayerHud::isNearShop() { return hud.isNearShop(); }       // CHudManager::isNearShop 0x323a45
void RetailWorldPlayerHud::nearShop() { hud.nearShop(); }                  // 0x323a75
void RetailWorldPlayerHud::notNearShop() { hud.notNearShop(); }            // 0x323a5d
void RetailWorldPlayerHud::switchWeapon() { hud.switchWeapon(); }          // 0x3238ad
void RetailWorldPlayerHud::walking() { hud.walking(); }                    // 0x323b01
RetailWeaponHud &RetailWorldPlayerHud::weaponHud() { return hud; }
void RetailWorldPlayerHud::showCash(bool show) { hud.showCash(show); }     // 0x3237e1
void RetailWorldPlayerHud::retroEffect(bool enabled) { hud.retroEffect(enabled); } // 0x3235fd

// ---------------------------------------------------------------- RetailWorldPlayerHost
RetailWorldPlayerHost::RetailWorldPlayerHost(RetailWorldPlayerContext &context, RetailPlayerTargetHost &targetHost,
                                             RetailWorldAchievements &achievementPart,
                                             const RetailWorldPlayerParts &otherParts)
    : k04(context), targets(targetHost), achievements(achievementPart), parts(otherParts) {}

// ---- K04
std::int32_t RetailWorldPlayerHost::realTime() { return k04.realTime(); }
RetailPlayerTargetHost &RetailWorldPlayerHost::targetWorld() { return targets; }
std::unique_ptr<RetailCharacterPhysics> RetailWorldPlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    return k04.createPhysicAttributes(owner);
}
void RetailWorldPlayerHost::freezeRunningScripts(std::int32_t context) { k04.freezeRunningScripts(context); }
void RetailWorldPlayerHost::unlockFrozenScripts() { k04.unlockFrozenScripts(); }
void RetailWorldPlayerHost::resetWantedLevel() { k04.resetWantedLevel(); }
std::shared_ptr<RetailActorScene> RetailWorldPlayerHost::constructContextScene(const char *filename) {
    return k04.constructContextScene(filename);
}
RetailPlayerContextAnimation RetailWorldPlayerHost::bindContextAnimation(RetailActorScene &scene, const char *bone) {
    return k04.bindContextAnimation(scene, bone);
}
void RetailWorldPlayerHost::setContextMaterialFiltering(RetailActorScene &scene, bool bilinear, bool trilinear) {
    k04.setContextMaterialFiltering(scene, bilinear, trilinear);
}
void RetailWorldPlayerHost::setContextCulling(RetailActorScene &scene, std::int32_t type) {
    k04.setContextCulling(scene, type);
}
void RetailWorldPlayerHost::bindBodyUserData(RetailActorScene &scene) { k04.bindBodyUserData(scene); }
void RetailWorldPlayerHost::hudSwitchWeapon(std::int32_t id) { k04.hudSwitchWeapon(id); }
void RetailWorldPlayerHost::hudShowCash(bool show) { k04.hudShowCash(show); }
void RetailWorldPlayerHost::updateContextSky(bool jail) { k04.updateContextSky(jail); }
void RetailWorldPlayerHost::setMap(std::int32_t type) { k04.setMap(type); }
void RetailWorldPlayerHost::retroEffect(bool enabled) { k04.retroEffect(enabled); }
// ---- K13: AchievementManager::recordDamage 0x345881
void RetailWorldPlayerHost::recordDamage(std::int32_t amount) { achievements.recordDamage(amount); }
// ---- K05
void RetailWorldPlayerHost::processWantedLevel() { parts.frame.processWantedLevel(); }
void RetailWorldPlayerHost::controlsUpdate() { parts.frame.controlsUpdate(); }
RetailActorHeadingPoint RetailWorldPlayerHost::cameraPosition() { return parts.frame.cameraPosition(); }
bool RetailWorldPlayerHost::updateAnimation(float elapsed) { return parts.frame.updateAnimation(elapsed); }
RetailActorHeadingPoint RetailWorldPlayerHost::rootBonePosition() { return parts.frame.rootBonePosition(); }
void RetailWorldPlayerHost::raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord vehicle) {
    parts.frame.raiseNpcVehicleEvent(id, vehicle);
}
bool RetailWorldPlayerHost::vehicleIsDead(RetailPlayerObjectWord vehicle) { return parts.frame.vehicleIsDead(vehicle); }
bool RetailWorldPlayerHost::moveTo(RetailPlayerObjectWord vehicle) { return parts.frame.moveTo(vehicle); }
void RetailWorldPlayerHost::onObjectKilled(RetailLevelObject *target) { parts.frame.onObjectKilled(target); }
bool RetailWorldPlayerHost::orientTowards(const RetailActorHeadingPoint &direction) {
    return parts.frame.orientTowards(direction);
}
void RetailWorldPlayerHost::vehicleStop(RetailPlayerObjectWord vehicle) { parts.frame.vehicleStop(vehicle); }
std::shared_ptr<RetailCharacterVehicle> RetailWorldPlayerHost::vehicleObject(RetailPlayerObjectWord vehicle) {
    return parts.frame.vehicleObject(vehicle);
}
RetailPlayerObjectWord RetailWorldPlayerHost::vehicleWord(const RetailCharacterVehicle *vehicle) {
    return parts.frame.vehicleWord(vehicle);
}
void RetailWorldPlayerHost::ready(float speed) { parts.frame.ready(speed); }
void RetailWorldPlayerHost::exitSniping(bool changeCamera) { parts.frame.exitSniping(changeCamera); }
void RetailWorldPlayerHost::vehicleApplyDamage(RetailPlayerObjectWord vehicle, std::int32_t amount,
                                               RetailLevelObject *source, bool bypassArmor) {
    parts.frame.vehicleApplyDamage(vehicle, amount, source, bypassArmor);
}
void RetailWorldPlayerHost::retypeUsedVehicle(RetailPlayerObjectWord vehicle) { parts.frame.retypeUsedVehicle(vehicle); }
void RetailWorldPlayerHost::releaseRentedVehicle(RetailPlayerObjectWord previous) {
    parts.frame.releaseRentedVehicle(previous);
}
void RetailWorldPlayerHost::sampleAndSave() { parts.frame.sampleAndSave(); }
bool RetailWorldPlayerHost::switchCombatAnimation() { return parts.frame.switchCombatAnimation(); }
// ---- K11
bool RetailWorldPlayerHost::hudIsNearShop() { return parts.hud.isNearShop(); }
void RetailWorldPlayerHost::hudNearShop() { parts.hud.nearShop(); }
void RetailWorldPlayerHost::hudNotNearShop() { parts.hud.notNearShop(); }
void RetailWorldPlayerHost::switchHudWeapon() { parts.hud.switchWeapon(); }
void RetailWorldPlayerHost::hudWalking() { parts.hud.walking(); }
// ---- K12
void RetailWorldPlayerHost::playSound(std::int32_t sound, bool loop) { parts.sound.playSound(sound, loop); }
void RetailWorldPlayerHost::stopSound(std::int32_t sound) { parts.sound.stopSound(sound); }
// ---- K06
void RetailWorldPlayerHost::setDoorVehicle(RetailPlayerObjectWord vehicle) { parts.vehicle.setDoorVehicle(vehicle); }
void RetailWorldPlayerHost::clearDoorVehicle() { parts.vehicle.clearDoorVehicle(); }
void RetailWorldPlayerHost::moveToDoor(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) {
    parts.vehicle.moveToDoor(vehicle, door);
}
void RetailWorldPlayerHost::syncBodyToPosition() { parts.vehicle.syncBodyToPosition(); }
void RetailWorldPlayerHost::faceAwayFromVehicleRight(RetailPlayerObjectWord vehicle) {
    parts.vehicle.faceAwayFromVehicleRight(vehicle);
}
void RetailWorldPlayerHost::rotateSceneToVehicle(RetailPlayerObjectWord vehicle) { parts.vehicle.rotateSceneToVehicle(vehicle); }
void RetailWorldPlayerHost::copyVehiclePhysicInfo(RetailPlayerObjectWord vehicle) {
    parts.vehicle.copyVehiclePhysicInfo(vehicle);
}
std::int32_t RetailWorldPlayerHost::metatype(RetailPlayerObjectWord object) { return parts.vehicle.metatype(object); }
void RetailWorldPlayerHost::immobilize(RetailPlayerObjectWord vehicle) { parts.vehicle.immobilize(vehicle); }
void RetailWorldPlayerHost::mobilize(RetailPlayerObjectWord vehicle) { parts.vehicle.mobilize(vehicle); }
void RetailWorldPlayerHost::openDoor(RetailPlayerObjectWord vehicle, bool left) { parts.vehicle.openDoor(vehicle, left); }
void RetailWorldPlayerHost::openDoorFromInside(RetailPlayerObjectWord vehicle, bool left) {
    parts.vehicle.openDoorFromInside(vehicle, left);
}
void RetailWorldPlayerHost::closeDoor(RetailPlayerObjectWord vehicle, bool left) { parts.vehicle.closeDoor(vehicle, left); }
RetailPlayerDoor RetailWorldPlayerHost::nearestDoor(RetailPlayerObjectWord vehicle) {
    return parts.vehicle.nearestDoor(vehicle);
}
void RetailWorldPlayerHost::setDriverToPlayer(RetailPlayerObjectWord vehicle) { parts.vehicle.setDriverToPlayer(vehicle); }
void RetailWorldPlayerHost::vehicleStartDriving(RetailPlayerObjectWord vehicle) {
    parts.vehicle.vehicleStartDriving(vehicle);
}
void RetailWorldPlayerHost::vehicleStopDriving(RetailPlayerObjectWord vehicle) { parts.vehicle.vehicleStopDriving(vehicle); }
float RetailWorldPlayerHost::vehicleSpeed(RetailPlayerObjectWord vehicle) { return parts.vehicle.vehicleSpeed(vehicle); }
// ---- K07
RetailPlayerVehicleFields RetailWorldPlayerHost::vehicleFields(RetailPlayerObjectWord vehicle) {
    return parts.script.vehicleFields(vehicle);
}
bool RetailWorldPlayerHost::isInCinematic() { return parts.script.isInCinematic(); }
bool RetailWorldPlayerHost::areBlockingCommandsSkipped() { return parts.script.areBlockingCommandsSkipped(); }
void RetailWorldPlayerHost::playerDrives(RetailPlayerObjectWord vehicle) { parts.script.playerDrives(vehicle); }
void RetailWorldPlayerHost::lockControls() { parts.script.lockControls(); }
void RetailWorldPlayerHost::unlockControls() { parts.script.unlockControls(); }
void RetailWorldPlayerHost::enterCar(bool changeCamera) { parts.script.enterCar(changeCamera); }
void RetailWorldPlayerHost::exitCar(bool restoreCamera) { parts.script.exitCar(restoreCamera); }
void RetailWorldPlayerHost::cameraFollowPlayer() { parts.script.cameraFollowPlayer(); }
void RetailWorldPlayerHost::cameraGoBehind(RetailPlayerObjectWord vehicle) { parts.script.cameraGoBehind(vehicle); }
void RetailWorldPlayerHost::cameraGoToSide(bool left) { parts.script.cameraGoToSide(left); }
void RetailWorldPlayerHost::setTouchScreenInputs(bool enabled) { parts.script.setTouchScreenInputs(enabled); }
void RetailWorldPlayerHost::raisePlayerEvent(std::int32_t id) { parts.script.raisePlayerEvent(id); }
void RetailWorldPlayerHost::setAnimation(RetailPlayerObjectWord actor, std::int32_t id, float speed,
                                         bool loop, bool force, bool mirror) {
    parts.script.setAnimation(actor, id, speed, loop, force, mirror);
}
void RetailWorldPlayerHost::positionInVehicle(bool left) { parts.script.positionInVehicle(left); }
void RetailWorldPlayerHost::justStoleCar(RetailPlayerObjectWord vehicle) { parts.script.justStoleCar(vehicle); }
std::uint32_t RetailWorldPlayerHost::lrand48() { return parts.script.lrand48(); }
void RetailWorldPlayerHost::initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                                                 const std::array<float, 3> &position) {
    parts.script.initPhysicAttributes(material, triangle, position);
}
// ---- answered by RetailPlayerObject::CarHost
bool RetailWorldPlayerHost::isCurrentAnimation(std::int32_t) { playerAnswers("isCurrentAnimation"); }
std::int32_t RetailWorldPlayerHost::specificAnimation(std::int32_t) { playerAnswers("specificAnimation"); }
void RetailWorldPlayerHost::setAnim(std::int32_t, bool, bool, bool, float) { playerAnswers("setAnim"); }
void RetailWorldPlayerHost::removeCollisions() { playerAnswers("removeCollisions"); }
void RetailWorldPlayerHost::resetCollisions() { playerAnswers("resetCollisions"); }
void RetailWorldPlayerHost::alignRotationToSceneUp() { playerAnswers("alignRotationToSceneUp"); }
void RetailWorldPlayerHost::setTarget(bool) { playerAnswers("setTarget"); }
std::int32_t RetailWorldPlayerHost::ambientSound() { playerAnswers("ambientSound"); }
void RetailWorldPlayerHost::showWeapon(bool) { playerAnswers("showWeapon"); }
bool RetailWorldPlayerHost::weaponUsableFromVehicle() { playerAnswers("weaponUsableFromVehicle"); }
void RetailWorldPlayerHost::hideMesh() { playerAnswers("hideMesh"); }
void RetailWorldPlayerHost::showMesh() { playerAnswers("showMesh"); }
void RetailWorldPlayerHost::setVehicle(RetailPlayerObjectWord) { playerAnswers("setVehicle"); }
void RetailWorldPlayerHost::storeFacingFromFront() { playerAnswers("storeFacingFromFront"); }
void RetailWorldPlayerHost::setCameraOffset(const std::array<float, 3> &) { playerAnswers("setCameraOffset"); }
void RetailWorldPlayerHost::setSceneRotation(const std::array<float, 4> &) { playerAnswers("setSceneRotation"); }
void RetailWorldPlayerHost::setPosition(const std::array<float, 3> &) { playerAnswers("setPosition"); }
std::array<float, 3> RetailWorldPlayerHost::position() { playerAnswers("position"); }
