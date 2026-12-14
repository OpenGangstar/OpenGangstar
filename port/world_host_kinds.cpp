#include "world_host_kinds.h"

#include "retail_actor_scene.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_mission_lifecycle.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "retail_weapon_manager.h"
#include "world_host_achievements.h"
#include "world_host_hud.h"
#include "world_host_sound.h"
#include "world_host_spawn.h"
#include "world_host_wanted.h"
#include "world_session.h"

#include <stdexcept>
#include <string>
#include <utility>

// ---------------------------------------------------------------- the session binding
bool RetailWorldKindsSessionBinding::inCinematic() { return session().host().inCinematic(); }

// ScriptManager +0x4e (+78) through the session's K29 RetailWorldScriptManagerHost (OG-254; OG-398: the
// application's word).
bool RetailWorldKindsSessionBinding::scriptTutorialsArmed() { return session().scriptManagerHost().tutorialsEnabled(); }

RetailMission *RetailWorldKindsSessionBinding::mission() { return session().host().mission(); }

RetailMissionHost &RetailWorldKindsSessionBinding::missionHost() { return session().missionHost(); }

// WantedLevelManager::getInstance 0x2dba05 (the first call constructs the session's manager) +8.
std::int32_t RetailWorldKindsSessionBinding::wantedLevel() {
    return static_cast<std::int32_t>(session().host().wantedInstance().level);
}

RetailPlayerObject *RetailWorldKindsSessionBinding::player() { return session().player().get(); }

RetailWorldAchievements &RetailWorldKindsSessionBinding::achievements() { return session().achievements(); }

RetailWantedLevelManager &RetailWorldKindsSessionBinding::wantedManager() { return session().host().wantedInstance(); }

// _processWantedLevel 0x342e05 on the session's manager with its K32 wanted host.
void RetailWorldKindsSessionBinding::processWantedLevel() { session().host().processWantedLevel(); }

RetailWeaponManager *RetailWorldKindsSessionBinding::weaponManager() { return session().weaponManager(); }

RetailWorldHud &RetailWorldKindsSessionBinding::hud() { return session().hud(); }

RetailWorldSound &RetailWorldKindsSessionBinding::sound() { return session().sound(); }

// ---------------------------------------------------------------- PlayerTest +0x140's Shop
// The Shop PlayerTest::Update 0x304ec9 reads through closestShop (RetailPlayerShop): Shop::getRadius
// (Checkpoint +0x54), LevelObject vt+0x30 GetPosition and Shop::trigger 0x305e29 of one canonical Shop.
class RetailWorldKindsHost::ShopView final : public RetailPlayerShop {
  public:
    explicit ShopView(RetailShopObject &shop) : identity(&shop), lease(shop.weak_from_this()) {
        if (lease.expired())
            throw std::logic_error("PlayerTest::setClosestShop of a Shop that is not a canonical LevelObject owned "
                                   "by one std::shared_ptr.");
    }
    bool live(const RetailShopObject &shop) const {
        const auto object = lease.lock();
        return object && object.get() == static_cast<const RetailLevelObject *>(&shop);
    }
    std::int32_t radius() override { return shop().radius(); }
    RetailActorHeadingPoint position() override { return shop().getPosition(); }
    void trigger(bool on) override { shop().trigger(on); }

  private:
    RetailShopObject &shop() {
        if (lease.expired())
            throw std::logic_error("PlayerTest +0x140 closestShop after the Shop was destroyed (the original reads "
                                   "the freed Shop).");
        return *identity;
    }
    RetailShopObject *identity;
    std::weak_ptr<RetailLevelObject> lease;
};

// ---------------------------------------------------------------- RetailWorldKindsHost
RetailWorldKindsHost::RetailWorldKindsHost(RetailWorldKindsOwners owners)
    : o(owners), billboards(o.files, o.animators) {}

RetailWorldKindsHost::~RetailWorldKindsHost() = default;

RetailPlayerObject &RetailWorldKindsHost::player(const char *read) {
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    if (auto *p = o.session.player())
        return *p;
    throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player (PlayerTest::GetPlayer "
                                               "is NULL; the original dereferences it).");
}

RetailVehicle &RetailWorldKindsHost::vehicle(const char *read) {
    // Shop::trigger / Update read GetPlayer()->getVehicle() (vt+0x1c, PlayerTest::getVehicle 0x301231) and
    // dereference it after the NULL test the caller made.
    const auto seat = player(read).getVehicle();
    if (!seat)
        throw std::logic_error(std::string(read) + ": PlayerTest::getVehicle 0x301231 is NULL (the original "
                                                   "dereferences it).");
    return o.seats.vehicle(*seat); // K20
}

RetailWorldKindsHost::ShopView &RetailWorldKindsHost::shopView(RetailShopObject &shop) {
    const auto found = viewOf.find(&shop);
    if (found != viewOf.end() && found->second->live(shop))
        return *found->second;
    views.push_back(std::make_unique<ShopView>(shop));
    return *(viewOf[&shop] = views.back().get());
}

const RetailPlayerShop *RetailWorldKindsHost::playerShop(const RetailShopObject &shop) const {
    const auto found = viewOf.find(&shop);
    return found != viewOf.end() && found->second->live(shop) ? found->second : nullptr;
}

// CameraManager::getInstance 0x332539, getCamera 0x331dd5 (+8), camera vt+0xb0 (ISceneNode::getPosition).
std::array<float, 3> RetailWorldKindsHost::cameraPosition() { return o.camera.node.position; }

// Application::GetInstance()->hudManager (+0x4c) ->minimap (+0x88).
RetailMiniMap *RetailWorldKindsHost::minimap() { return &o.minimap; }

// Checkpoint::grabSceneNode 0x2f7646..0x2f766c.
void RetailWorldKindsHost::loopCheckpointAnimation(RetailActorScene &scene) {
    auto &root = scene.root();
    if (!root.animatorCount())
        return; // 0x2f764e: an empty list skips both calls.
    // (*begin())->setAnimationClip(0) (vt+0x30, ISceneNodeAnimator::setAnimationClip 0x288219: timeline +8
    // vt+0x10 setClip(0)), then getTimelineCtrl (vt+0x44, +8)->setLoop(true) (vt+0x40). Neither checks +8.
    auto *timeline = retailFirstAnimatorTimeline(root);
    if (!timeline)
        throw std::runtime_error("Checkpoint::grabSceneNode: ISceneNodeAnimator::setAnimationClip 0x288219 of an "
                                 "animator without a timeline controller (the original dereferences NULL).");
    timeline->setClip(0);
    timeline->setLoop(true);
}

bool RetailWorldKindsHost::tutorialsEnabled() { return o.session.scriptTutorialsArmed(); }

// ScriptManager::getMission 0x33d08d (+0x3c), Mission::failureCount 0x335ca5 (+0xec).
std::int32_t RetailWorldKindsHost::missionFailureCount() {
    const auto *mission = o.session.mission();
    if (!mission)
        throw std::logic_error("Checkpoint::enable: ScriptManager::getMission 0x33d08d is NULL before loadMissions "
                               "(Mission::failureCount 0x335ca5 dereferences it).");
    return mission->failureCount();
}

bool RetailWorldKindsHost::inCinematic() { return o.session.inCinematic(); }

// MenuManager::setTutorialIds 0x2e3e8d: the in-game tutorial owner (K38 / K42).
void RetailWorldKindsHost::setTutorialIds(std::int32_t title, std::int32_t text) { o.tutorial.setTutorialIds(title, text); }

std::int32_t RetailWorldKindsHost::menuDepth() { return o.menu.getDepth(); }

void RetailWorldKindsHost::menuPopAll() { o.menu.popAll(false); }

void RetailWorldKindsHost::menuPushTutorial() { o.menu.push("Tutorial", true); }

// Shop::Update 0x305f86..0x305f94: GetPlayer() +0x140 == this.
bool RetailWorldKindsHost::playerClosestShopIs(const RetailShopObject &shop) {
    auto &p = player("Shop::Update PlayerTest +0x140");
    const auto *view = playerShop(shop);
    return view && p.closestShop == view;
}

// PlayerTest +4 vt+0x30 (LevelObject::GetPosition 0x31684d).
std::array<float, 3> RetailWorldKindsHost::playerPosition() { return player("Shop::Update GetPosition").getPosition(); }

// PlayerTest::setClosestShop 0x301091 (RetailPlayerObject::setClosestShop: the previous Shop's trigger(false)).
void RetailWorldKindsHost::setClosestShop(RetailShopObject &shop) {
    player("PlayerTest::setClosestShop").setClosestShop(&shopView(shop));
}

// PlayerTest +0xf0: Character +0xec, the movement flags word.
std::uint32_t RetailWorldKindsHost::playerFlags() { return player("Shop::Update PlayerTest +0xf0").flags240(); }

// PlayerTest +4 vt+0xbc: the non-virtual thunk 0x30121c to PlayerTest::getVehicle 0x301231.
bool RetailWorldKindsHost::playerDriving() { return player("Shop::Update vt+0xbc").getVehicle() != nullptr; }

// PlayerTest vt+0x1c: PlayerTest::getVehicle 0x301231.
bool RetailWorldKindsHost::playerHasVehicle() { return player("Shop vt+0x1c getVehicle").getVehicle() != nullptr; }

std::array<float, 3> RetailWorldKindsHost::vehiclePosition() {
    return vehicle("Shop::Update vehicle GetPosition").getPosition(); // vt+0x30 LevelObject::GetPosition
}

// Vehicle::getHealth 0x307b69: +0x398 (Vehicle::Load: Car +0x80).
std::int32_t RetailWorldKindsHost::vehicleHealth() { return vehicle("Vehicle::getHealth").tuning().health; }

// Vehicle::getMaxHealth 0x307b61: +0x394 (Vehicle::Load: Car +0x9c).
std::int32_t RetailWorldKindsHost::vehicleMaxHealth() { return vehicle("Vehicle::getMaxHealth").tuning().maxHealth; }

// Vehicle +0xc0 (Vehicle::Load 0x31005e: Car +0x5c).
std::int32_t RetailWorldKindsHost::vehicleRepairPrice() { return vehicle("Vehicle +0xc0").tuning().repairPrice; }

// PlayerTest::isRichAsCroesus 0x300de5: the +0x1a0 byte.
bool RetailWorldKindsHost::richAsCroesus() {
    return player("PlayerTest::isRichAsCroesus").weaponState().richAsCroesus;
}

std::int32_t RetailWorldKindsHost::playerCash() { return player("Shop::trigger PlayerTest +0x1a4").weaponState().cash; }

// MenuManager::setRepairCost 0x2e3eb5: `str r1, [r0, #0x50]`.
void RetailWorldKindsHost::setRepairCost(std::int32_t cost) { o.menu.repairCost = cost; }

void RetailWorldKindsHost::pushCarRentalMenu() { o.menus.pushCarRentalMenu(); }
void RetailWorldKindsHost::pushWeaponShopMenu() { o.menus.pushWeaponShopMenu(); }
void RetailWorldKindsHost::pushCarRepairMenu() { o.menus.pushCarRepairMenu(); }

void RetailWorldKindsHost::recordShopCarRental(std::int32_t id) { o.session.achievements().recordShopCarRental(id); }
void RetailWorldKindsHost::recordShopWeapon(std::int32_t id) { o.session.achievements().recordShopWeapon(id); }

// ScriptManager::message 0x33e8c1: `if (mission (+0x3c)) Mission::message(id)`.
void RetailWorldKindsHost::scriptMessage(std::int32_t id) {
    if (auto *mission = o.session.mission())
        mission->message(o.session.missionHost(), id);
}

std::int32_t RetailWorldKindsHost::wantedLevel() { return o.session.wantedLevel(); }

// Item::setupSceneNode 0x2fc2e5: s_nodePoolMinimumSize[byte +0x24] (0x2fc312) and Item::s_billboardFactory.
void RetailWorldKindsHost::setupItemSceneNode(RetailItem &item, int, RetailActorScene &scene, int count,
                                              void **parameters) {
    retailItemSetupSceneNode(scene, o.tables.minimum[item.cachedMetatype()], o.pools, billboards, count, parameters);
}

// Item::animate(true, true, true) 0x2fcb9d over the Item's sceneNode (+0x10), which Item::grabSceneNode passes.
void retailItemAnimate(RetailActorScene &main) {
    auto &root = main.root();
    if (!root.animatorCount())
        return; // 0x2fcbb4
    auto *timeline = retailFirstAnimatorTimeline(root); // (*begin()) vt+0x44 getTimelineCtrl
    if (!timeline)
        return; // 0x2fcbc4
    timeline->setLoop(true);                // vt+0x40 setLoop(loop)
    timeline->jumpTo(timeline->startTime()); // vt+0xc jumpTo(controller +0x10)
}
void RetailWorldKindsHost::animateItem(RetailItem &, RetailActorScene &main) { retailItemAnimate(main); }

// Item::grabSceneNode 0x2fcc2c..0x2fcca4.
void retailItemPlaceBillboard(RetailActorScene &billboard, const void *glowNode, RetailActorScene &main) {
    // Item +0x64 attachedNode: Item::setupSceneNode's getSceneNodeFromUID result, NULL when the badge lookup
    // failed (the original then calls through it).
    if (!glowNode)
        throw std::runtime_error("Item::grabSceneNode 0x2fcc2e: the glow node (+0x64) is NULL (the original "
                                 "dereferences it).");
    const auto &glow = *static_cast<const RetailActorSceneNode *>(glowNode);
    auto &node = billboard.root(); // CustomBillboardSceneNode's CSceneNode (+0x64)
    node.setScale(glow.scale());   // vt+0xa4 setScale(glow vt+0xa0 getScale)
    const auto &root = main.root().position(); // vt+0xb0 getPosition
    const auto &offset = glow.position();
    node.setPosition({root[0] + offset[0], root[1] + offset[1], root[2] + offset[2]}); // vt+0xb4
    node.updateAbsolutePosition(false);                                                // vt+0xd0
}
void RetailWorldKindsHost::placeItemBillboard(RetailItem &, RetailActorScene &billboard, const void *glowNode,
                                              RetailActorScene &main) {
    retailItemPlaceBillboard(billboard, glowNode, main);
}

// Item::show 0x2fc586..0x2fc594: billboard +0x64 vt+0x50, ISceneNode::setVisible 0x27305d (true).
void retailItemShowBillboard(RetailGameBillboardFactory &billboards, RetailActorScene &billboard) {
    auto &state = billboards.billboard(billboard);
    state.setVisible(true);
    billboard.root().setVisible(state.visible());
}
void RetailWorldKindsHost::showItemBillboard(RetailItem &, RetailActorScene &billboard) {
    retailItemShowBillboard(billboards, billboard);
}

// ---------------------------------------------------------------- Item::pickup's steps (OG-348)
// PlayerTest +4 vt+0x50 / vt+0x4c (Item::isUsable 0x2fc4b6 / 0x2fc4c6): the Character virtual getters.
std::int32_t RetailWorldKindsHost::playerGetHealth() { return player("Item::isUsable vt+0x50 getHealth").getHealth(); }
std::int32_t RetailWorldKindsHost::playerGetMaxHealth() {
    return player("Item::isUsable vt+0x4c getMaxHealth").getMaxHealth();
}

// Item::add 0x2fcaf2..0x2fcb0a: `ldr [player, #0xe0]`, `ldr [player, #0xdc]`, `str [player, #0xe0]`.
std::int32_t RetailWorldKindsHost::playerHealthWord() { return player("Item::add PlayerTest +0xe0").healthField(); }
std::int32_t RetailWorldKindsHost::playerMaxHealthWord() { return player("Item::add PlayerTest +0xdc").maxHealthField(); }
void RetailWorldKindsHost::setPlayerHealthWord(std::int32_t value) { player("Item::add PlayerTest +0xe0").setHealth(value); }

// PlayerTest +0x1fc + 4 * (+0x1ac) (Item::isUsable 0x2fc4f0, Item::add 0x2fcac2).
std::int32_t &RetailWorldKindsHost::contextArmor(const char *read) {
    auto &p = player(read);
    const auto context = p.context();
    if (context < 0 || static_cast<std::size_t>(context) >= p.contextArmor.size())
        throw std::logic_error(std::string(read) + ": PlayerTest context " + std::to_string(context) +
                               " outside the two +0x1fc armor words (the original indexes it unchecked).");
    return p.contextArmor[static_cast<std::size_t>(context)];
}
std::int32_t RetailWorldKindsHost::playerContextArmor() { return contextArmor("Item PlayerTest +0x1fc[context]"); }
void RetailWorldKindsHost::setPlayerContextArmor(std::int32_t value) {
    contextArmor("Item::add PlayerTest +0x1fc[context]") = value;
}

// PlayerTest::addCash 0x301389 (Item::add 0x2fcaac): the K30 body (RetailWorldMissionHost::addCash).
void RetailWorldKindsHost::addCash(std::int32_t amount, std::int32_t durationMs) {
    o.session.missionHost().addCash(amount, durationMs);
}

// WantedLevelManager::getInstance 0x2dba05 +8 store (Item::add 0x2fca76) and _processWantedLevel 0x342e05.
void RetailWorldKindsHost::setWantedLevel(std::int32_t value) { o.session.wantedManager().level = value; }
void RetailWorldKindsHost::processWantedLevel() { o.session.processWantedLevel(); }

// AchievementManager::s_achievementManager (Item::add).
void RetailWorldKindsHost::recordDroppedCash(std::int32_t amount) {
    o.session.achievements().state().recordDroppedCash(amount);
}
void RetailWorldKindsHost::recordArmor(std::int32_t itemId) { o.session.achievements().state().recordArmor(itemId); }
void RetailWorldKindsHost::recordHealthPack(std::int32_t itemId) {
    o.session.achievements().state().recordHealthPack(itemId);
}
void RetailWorldKindsHost::recordBadgesEscaped(std::int32_t count) {
    o.session.achievements().state().recordBadgesEscaped(count);
}

// Application::GetInstance 0x2d528d +0x50 (Item::addWeapon 0x2fc94a, Item::addAmmo 0x2fc918).
RetailWeaponManager &RetailWorldKindsHost::weapons(const char *read) {
    if (auto *manager = o.session.weaponManager())
        return *manager;
    throw std::logic_error(std::string(read) + " before the session built the WeaponManager (Application +0x50).");
}
RetailWeaponState *RetailWorldKindsHost::getWeaponInList(std::int32_t id) {
    return weapons("WeaponManager::getWeaponInList").getWeaponInList(id, RetailWeaponAmmo::anyContext);
}
bool RetailWorldKindsHost::weaponIsLocked(RetailWeaponState &weapon) { return weapon.isLocked(); }
void RetailWorldKindsHost::weaponUnlock(RetailWeaponState &weapon) { weapon.unlock(); }
std::int32_t RetailWorldKindsHost::getWeaponLimitedTo() {
    return weapons("WeaponManager::getWeaponLimitedTo").getWeaponLimitedTo(RetailWeaponAmmo::anyContext);
}
RetailWeaponState *RetailWorldKindsHost::getCurrentWeapon() {
    return weapons("WeaponManager::getCurrentWeapon").getCurrentWeapon();
}
std::int32_t RetailWorldKindsHost::weaponType(RetailWeaponState &weapon) { return weapon.weaponType(); }
std::int32_t RetailWorldKindsHost::getAmmo(std::int32_t type) {
    return weapons("WeaponManager::getAmmo").getAmmo(type, RetailWeaponAmmo::anyContext);
}
void RetailWorldKindsHost::setAmmo(std::int32_t type, std::int32_t count) {
    weapons("WeaponManager::setAmmo").setAmmo(type, count, RetailWeaponAmmo::anyContext);
}

// Application +0x4c CHudManager::switchWeapon(int) 0x323d19 (Item::addWeapon 0x2fc9c4 / 0x2fca04).
void RetailWorldKindsHost::hudSwitchWeapon(std::int32_t type) { o.session.hud().switchWeapon(type); }

// Item::playPickupSound 0x2fcf12..0x2fcf38: SoundManager +0x8c = 1; playEx(id, NULL, false, 1.0f, 0, true, 1.0f,
// NULL); +0x8c = 0.
void RetailWorldKindsHost::playSound(std::int32_t id) { o.session.sound().playBracketed(id, false); }
