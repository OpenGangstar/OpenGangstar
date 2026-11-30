#include "world_host_weapon.h"

#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_player_object.h"
#include "retail_rocket_object.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "retail_weapon_effects.h"
#include "world_host_achievements.h"
#include "world_host_boundary.h"
#include "world_host_hud.h"
#include "world_host_targets.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
[[noreturn]] void refuse(const std::string &what) { throw RetailWeaponError(what); }
} // namespace

// ---------------------------------------------------------------- Character::switchWeapon
void retailCharacterGoFromCombatToIdle(RetailCharacterWeaponSwitch &c) {
    auto &flags = c.flags240();
    flags &= 0xf3ffffffu; // 0x2f27d4
    std::int32_t id;
    switch (c.currentAnimation()) { // +0x7c - 0x32, the 0x28-entry jump table
    case 0x32: id = 0x36; break;
    case 0x37: id = 0x3a; break;
    case 0x3b: id = 0x3f; break;
    case 0x40: {
        // getWeapon (vt+0xd8) then Weapon::getWeaponType 0x330355 (a +0x34 read).
        auto *weapon = c.weapon();
        if (!weapon)
            refuse("Character::goFromCombatToIdle: getWeapon() is NULL (original NULL dereference in getWeaponType).");
        id = weapon->weaponType() == 7 ? 0x42 : 0x47;
        break;
    }
    case 0x49: id = 0x50; break;
    case 0x59: id = 0x60; break;
    default:
        c.setAnimation(c.specificAnimation(0xa5), 1.0f, false, false, false);
        if (flags & 0x400000u) { // 0x2f2804: lsls #9 (bit 22)
            c.ready(1.0f);
            flags &= 0xffbfffffu;
        }
        return;
    }
    c.setAnimation(id, 1.0f, false, false, false);
}

void retailCharacterSwitchWeapon(RetailCharacterWeaponSwitch &c) {
    static constexpr std::array<std::int32_t, 20> combat{0x59, 0x32, 0x37, 0x3b, 0x49, 0x40, 0x60, 0x36, 0x3a, 0x3f,
                                                         0x50, 0x47, 0x42, 0x8f, 0x8c, 0x8d, 0x8e, 0x92, 0x91, 0x8a};
    const auto animation = c.currentAnimation();
    if (std::find(combat.begin(), combat.end(), animation) != combat.end()) {
        c.flags240() |= 0x400000u; // 0x2f290e: 0x80 << 15
        retailCharacterGoFromCombatToIdle(c);
        return;
    }
    if ((c.flags240() & 0xfeu) == 0)
        c.goToIdle();
}

// ---------------------------------------------------------------- RetailWeaponHost
RetailWorldWeaponHost::RetailWorldWeaponHost(const RetailWorldWeaponOwners &owners) : o(owners) {}

RetailWorldWeaponHost::~RetailWorldWeaponHost() = default;

RetailActorScene *RetailWorldWeaponHost::liveScene(const void *identity) const {
    if (!identity)
        return nullptr;
    if (const auto found = scenes.find(identity); found != scenes.end())
        if (const auto scene = found->second.scene.lock())
            return scene.get();
    // A LevelObject +16 identity: the scene of a global-root actor edge (LevelObject::Load's root
    // addChild, the Player's switchContext).
    for (auto *child : o.graph.root().children()) {
        const auto reference = o.graph.retain(*child);
        if (reference.actorScene() == identity)
            return reference.actorScene();
    }
    return nullptr;
}

RetailWorldWeaponHost::Resolved RetailWorldWeaponHost::resolve(const void *identity) const {
    if (auto *scene = liveScene(identity))
        return {scene, &scene->root()};
    if (const auto found = nodes.find(identity); found != nodes.end())
        if (auto *scene = liveScene(found->second))
            for (const auto &node : scene->nodes())
                if (node.get() == identity)
                    return {scene, node.get()};
    return {};
}

RetailActorSceneNode *RetailWorldWeaponHost::liveNode(RetailWeaponNode identity) const {
    return resolve(identity).node;
}

RetailActorSceneNode &RetailWorldWeaponHost::node(RetailWeaponNode identity, const char *call) {
    if (!identity)
        refuse(std::string(call) + " of a NULL scene node (original NULL dereference).");
    auto *found = resolve(identity).node;
    if (!found)
        refuse(std::string(call) + ": the scene node is no live scene or scene node of the world's owners.");
    return *found;
}

std::shared_ptr<RetailActorScene> RetailWorldWeaponHost::constructedScene(RetailWeaponNode identity) const {
    const auto found = scenes.find(identity);
    return found == scenes.end() ? nullptr : found->second.scene.lock();
}

std::int32_t RetailWorldWeaponHost::heldReferences(RetailWeaponNode identity) const {
    const auto found = scenes.find(identity);
    return found == scenes.end() || found->second.scene.expired() ? 0 : found->second.references;
}

RetailTimeline *RetailWorldWeaponHost::liveTimeline(RetailWeaponTimeline identity) const {
    const auto found = timelines.find(identity);
    if (found == timelines.end())
        return nullptr;
    const auto timeline = found->second.lock();
    return timeline.get() == identity ? timeline.get() : nullptr;
}

RetailTimeline &RetailWorldWeaponHost::timeline(RetailWeaponTimeline identity, const char *call) {
    if (!identity)
        refuse(std::string(call) + " of a NULL timeline controller (original NULL dereference).");
    auto *found = liveTimeline(identity);
    if (!found)
        refuse(std::string(call) + ": the timeline controller is not a live animator's of these hosts.");
    return *found;
}

// The live owner of a scene identity: a construction these hosts hold, or the global root's edge.
std::shared_ptr<RetailActorScene> RetailWorldWeaponHost::owner(RetailWeaponNode identity, const char *call) {
    if (auto scene = constructedScene(identity))
        return scene;
    for (auto *child : o.graph.root().children()) {
        const auto reference = o.graph.retain(*child);
        if (reference.actorScene() == identity)
            return nullptr; // a root edge: the graph owns it (no further owner to hand over)
    }
    refuse(std::string(call) + ": the node is not a whole scene these hosts or the global root own.");
}

void RetailWorldWeaponHost::nestedEdge(const char *call, const RetailActorSceneNode &node) const {
    refuse(std::string(call) + " on scene node '" + node.uid() +
           "': a nested scene edge (a parent other than the global root). RetailActorGraph models only "
           "global-root edges (ACTOR_GRAPH.md: external borrowed parents are a separate prerequisite).");
}

std::uint32_t RetailWorldWeaponHost::realTime() { return o.timer.getRealTime(); }

void RetailWorldWeaponHost::playSound(std::int32_t id) { o.sound.playWeaponSound(id); }

void RetailWorldWeaponHost::recordWeapon(std::int32_t type, bool locked) { o.achievements().recordWeapon(type, locked); }

void RetailWorldWeaponHost::toggleWeaponSelector(bool show) { o.hud().toggleWeaponSelector(show); }

void RetailWorldWeaponHost::launchRocket(RetailLevelObject *rocket, const RetailWeaponPoint &direction) {
    if (!rocket)
        refuse("Rocket::launch of a NULL rocket (original NULL dereference).");
    auto *object = dynamic_cast<RetailRocketObject *>(rocket);
    if (!object)
        refuse("Rocket::launch 0x330015: the Weapon's projectile is not a native Rocket.");
    object->launch(direction);
}

void RetailWorldWeaponHost::playBulletTrace(const RetailWeaponPoint &start, const RetailWeaponPoint &target, bool flag,
                                            const RetailWeaponPoint &impact) {
    auto *manager = o.bulletManager();
    if (!manager)
        refuse("GS3DStuff::GetBulletManager 0x2dacd9 is NULL before load step 12 (original NULL dereference).");
    manager->playBulletTrace(start, target, flag, impact);
}

RetailWeaponPoint RetailWorldWeaponHost::muzzleOrigin(RetailWeaponNode muzzle) {
    auto *parent = node(muzzle, "ISceneNode::getParent 0x272a91").parent();
    if (!parent)
        refuse("Weapon muzzle origin: the muzzle flash has no parent (original NULL ->getAbsolutePosition).");
    const auto &absolute = parent->absolute(); // getAbsolutePosition (vt+0xb8): AbsoluteTransformation[12..14]
    return {absolute[12], absolute[13], absolute[14]};
}

void RetailWorldWeaponHost::setPhotoTaken() {
    refuse("Weapon::photo 0x330ecd: CHudManager +0x74 (Background) byte +0x38 is not modelled by RetailHud "
           "(retail_hud.h, K11).");
}

void RetailWorldWeaponHost::setVisible(RetailWeaponNode identity, bool visible) {
    node(identity, "ISceneNode::setVisible 0x27305d").setVisible(visible);
}

void RetailWorldWeaponHost::addChild(RetailWeaponNode parent, RetailWeaponNode child) {
    auto &to = node(parent, "ISceneNode::addChild 0x273479");
    if (&to != &o.graph.root())
        nestedEdge("ISceneNode::addChild 0x273479", to);
    addToRoot(child);
}

void RetailWorldWeaponHost::removeAll(RetailWeaponNode identity) {
    auto &from = node(identity, "ISceneNode::removeAll 0x273b4d");
    if (from.children().empty())
        return; // the Children loop runs zero times; clear()
    nestedEdge("ISceneNode::removeAll 0x273b4d", from);
}

void RetailWorldWeaponHost::remove(RetailWeaponNode identity) {
    auto &self = node(identity, "ISceneNode::remove 0x2728fd");
    auto *parent = self.parent();
    if (!parent)
        return; // `if (Parent)`
    if (parent != &o.graph.root())
        nestedEdge("ISceneNode::remove 0x2728fd", self);
    o.graph.removeChild(&self); // Parent->removeChild(this) 0x2731f5: drops the root's reference
}

void RetailWorldWeaponHost::updateAbsolutePosition(RetailWeaponNode identity, bool recursive) {
    node(identity, "ISceneNode::updateAbsolutePosition 0x273141").updateAbsolutePosition(recursive);
}

void RetailWorldWeaponHost::drop(RetailWeaponNode identity) {
    node(identity, "IReferenceCounted::drop 0x1c5499");
    const auto found = scenes.find(identity);
    if (found == scenes.end() || found->second.references <= 0)
        refuse("IReferenceCounted::drop 0x1c5499 of a reference no native owner of these hosts holds.");
    if (--found->second.references == 0)
        found->second.held.reset(); // the last construction reference: a parentless scene dies here
}

RetailWeaponNode RetailWorldWeaponHost::sceneNodeFromUid(RetailWeaponNode identity, std::string_view uid) {
    if (!identity)
        refuse("ISceneNode::getSceneNodeFromUID 0x273021 of a NULL scene node (original NULL dereference).");
    const auto at = resolve(identity);
    if (!at.node)
        refuse("ISceneNode::getSceneNodeFromUID 0x273021: the scene node is no live scene or scene node of the "
               "world's owners.");
    auto *found = at.node->findUid(uid);
    if (!found)
        return nullptr;
    if (found == &at.scene->root())
        return at.scene; // the scene's ISceneNode keeps the scene identity
    const void *sceneIdentity = at.scene;
    nodes[found] = sceneIdentity;
    return found;
}

std::optional<RetailWeaponTimeline> RetailWorldWeaponHost::firstTimeline(RetailWeaponNode identity) {
    auto &self = node(identity, "ISceneNode::getAnimators 0x272915");
    const auto found = scenes.find(identity);
    const bool constructedHere = found != scenes.end() && !found->second.scene.expired();
    if (self.animatorCount() == 0) {
        // A LevelObject scene's root (LevelObject::Load: CColladaDatabase::constructScene(name, CGameFactory)
        // 0x297ddd, whose constructScene(bool) 0x297d8d adds constructAnimator()'s animator to the root).
        // The native CGameFactory construction (RetailColladaSceneFactory, K01) adds none: when the
        // scene's resource has one, the original list is not empty.
        const auto at = resolve(identity);
        if (!constructedHere && at.scene && &self == &at.scene->root() &&
            o.animators.constructAnimator(at.scene->source().model.path))
            refuse("ISceneNode::getAnimators 0x272915 on the scene '" + at.scene->source().model.path +
                   "': CColladaDatabase::constructScene(bool) 0x297d8d gives its root the resource's animator, which "
                   "the native CGameFactory construction (RetailColladaSceneFactory::constructScene, K01) omits.");
        return std::nullopt; // an empty list
    }
    if (constructedHere && found->second.animator && &found->second.scene.lock()->root() == &self) {
        // constructScene(bool)'s animator is the root's first (it was added at construction).
        auto *timeline = found->second.animator->timeline().get();
        if (timeline)
            timelines[timeline] = found->second.animator->timeline();
        return timeline;
    }
    refuse("ISceneNode::getAnimators 0x272915 on '" + self.uid() +
           "': its first animator is not one these hosts added (RetailActorSceneNode keeps the list private).");
}

void RetailWorldWeaponHost::setLoop(RetailWeaponTimeline identity, bool value) {
    timeline(identity, "ITimelineController::setLoop (vt+0x40)").setLoop(value);
}

void RetailWorldWeaponHost::jumpToStart(RetailWeaponTimeline identity) {
    auto &t = timeline(identity, "ITimelineController::jumpTo (vt+0xc)");
    t.jumpTo(t.startTime()); // jumpTo(+0x10)
}

void RetailWorldWeaponHost::jumpToEnd(RetailWeaponTimeline identity) {
    auto &t = timeline(identity, "ITimelineController::jumpTo (vt+0xc)");
    // jumpTo(+0x14). The end word is written only by RetailTimeline::init, which a clip-backed
    // timeline runs only from setClip (setRange keeps the clip's range): its end is the clip's end.
    std::int32_t end;
    try {
        end = t.currentClipEnd();
    } catch (const std::logic_error &) {
        refuse("Weapon::Load jumpTo(CTimelineController +0x14): a timeline without clip backing has no native "
               "accessor for its end word (retail_timeline.h).");
    }
    t.jumpTo(end);
}

void RetailWorldWeaponHost::setFlashCallback(RetailWeaponTimeline identity, RetailWeaponNode flash) {
    auto &t = timeline(identity, "Weapon::drawMuzzleFlash callback");
    // +0x8 = WepaonAnimCallback 0x330301, +0xc = the flash's ISceneNode.
    t.setCallback(retailWepaonAnimCallback, &node(flash, "Weapon::drawMuzzleFlash callback"));
}

std::shared_ptr<RetailColladaAnimator> RetailWorldWeaponHost::addSceneAnimator(RetailActorScene &scene,
                                                                              const std::string &name) {
    // constructScene(bool) 0x297d8d with true: constructAnimator() const; non-NULL: root vt+0x7c
    // addAnimator, then drop (the root keeps it).
    auto animator = o.animators.constructAnimator(name);
    if (animator)
        scene.root().addAnimator(animator);
    return animator;
}

RetailWeaponNode RetailWorldWeaponHost::adopt(std::shared_ptr<RetailActorScene> scene,
                                              std::shared_ptr<RetailColladaAnimator> animator) {
    const void *identity = scene.get();
    auto &entry = scenes[identity];
    entry.scene = scene;
    entry.held = std::move(scene);
    entry.references = 1; // the construction's reference, the caller's to drop
    entry.animator = std::move(animator);
    for (auto it = nodes.begin(); it != nodes.end();)
        it = it->second == identity || it->first == identity ? nodes.erase(it) : std::next(it);
    return const_cast<void *>(identity);
}

RetailWeaponNode RetailWorldWeaponHost::constructFlash(const std::string &name) {
    if (name.empty() || name.find('\0') != std::string::npos)
        refuse("CColladaDatabase::constructScene(name, true, DefaultFactory) of an empty or embedded-NUL name.");
    // One CResFileManager load per name (NULL for a missing file in the original; the native reader
    // throws instead), then a fresh DefaultFactory construction (constructScene() const 0x296dc1).
    auto &resource = resources[name];
    if (!resource)
        resource = RetailActorLoadedResource::load(o.files, name);
    auto scene = std::make_shared<RetailActorScene>(resource);
    auto animator = addSceneAnimator(*scene, name);
    return adopt(std::move(scene), std::move(animator));
}

RetailWeaponNode RetailWorldWeaponHost::constructSecondary(const std::string &name) {
    auto scene = o.gameFactory.constructScene(name); // CGameFactory's createNode composition
    if (!scene)
        refuse("CColladaDatabase::constructScene(\"" + name + "\", CGameFactory) produced no scene.");
    auto animator = addSceneAnimator(*scene, name);
    return adopt(std::move(scene), std::move(animator));
}

void RetailWorldWeaponHost::setMaterialFlag(RetailWeaponNode identity, std::uint32_t flag, bool value) {
    setRetailActorMaterialFlag(node(identity, "GS3DStuff::SetMaterialFlag 0x2dc0ed"), flag, value);
}

void RetailWorldWeaponHost::addToRoot(RetailWeaponNode identity) {
    auto &self = node(identity, "getRootSceneNode()->addChild");
    if (auto scene = owner(identity, "getRootSceneNode()->addChild"))
        o.graph.attachActor(std::move(scene)); // grab, remove from the old parent, append
    else
        o.graph.addChild(&self); // already a root edge: re-appended at the end
}

// ---------------------------------------------------------------- RetailWeaponManagerHost
RetailWorldWeaponManagerHost::RetailWorldWeaponManagerHost(const RetailWorldWeaponOwners &owners) : o(owners) {}

RetailPlayerObject &RetailWorldWeaponManagerHost::player(const char *call) {
    auto *player = o.player();
    if (!player)
        refuse(std::string(call) + ": PlayerTest::GetPlayer() is NULL before load step 9 (original NULL dereference).");
    return *player;
}

void RetailWorldWeaponManagerHost::toggleWeaponSelector(bool show) { o.hud().toggleWeaponSelector(show); }

std::uint32_t RetailWorldWeaponManagerHost::playerFlags240() {
    return player("PlayerTest +0xf0").movementState().movementFlags;
}

bool RetailWorldWeaponManagerHost::playerVehicle() {
    return player("Character::getVehicle (vt+0xbc)").getVehicle() != nullptr; // PlayerTest::getVehicle 0x301231
}

std::int32_t RetailWorldWeaponManagerHost::playerContextArmor(std::int32_t context) {
    auto &armor = player("PlayerTest +0x1fc").contextArmor;
    if (context < 0 || static_cast<std::size_t>(context) >= armor.size())
        refuse("PlayerTest +0x1fc[context] outside the two contexts (original out-of-bounds read).");
    return armor[static_cast<std::size_t>(context)];
}

RetailWeaponNode RetailWorldWeaponManagerHost::playerSceneNode() {
    return player("PlayerTest::GetPlayer() +16").sceneNode();
}

RetailWeaponNode RetailWorldWeaponManagerHost::characterSceneNode(const void *character) {
    if (!character)
        refuse("WeaponManager::setWeapon: the setPlayer Character is NULL (original NULL dereference).");
    auto &p = player("WeaponManager +36 Character +16");
    if (character != static_cast<const void *>(static_cast<const RetailCharacter *>(&p)))
        refuse("WeaponManager::setWeapon: the setPlayer Character is not the world's Player.");
    return p.sceneNode();
}

// ---------------------------------------------------------------- RetailPlayerWeaponHost
namespace {
// The Player as Character::switchWeapon reaches it: its native Character fields and calls; ready is
// the Player's combat view (K05).
struct PlayerWeaponSwitch final : RetailCharacterWeaponSwitch {
    RetailPlayerObject &player;
    RetailPlayerCombatSource &combat;
    PlayerWeaponSwitch(RetailPlayerObject &p, RetailPlayerCombatSource &c) : player(p), combat(c) {}
    std::int32_t currentAnimation() override { return player.movementState().animation.animation; }
    std::uint32_t &flags240() override { return player.movementState().movementFlags; }
    void setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override {
        player.setAnimation(id, speed, loop, rootMotion, directional);
    }
    std::int32_t specificAnimation(std::int32_t request) override { return player.getSpecificAnimation(request); }
    RetailWeapon *weapon() override { return player.getWeapon(); }
    void ready(float speed) override { retailCharacterReady(combat.playerCombat(player), speed); }
    void goToIdle() override { player.goToIdle(); }
};
} // namespace

RetailWorldPlayerWeaponHost::RetailWorldPlayerWeaponHost(const RetailWorldWeaponOwners &owners) : o(owners) {}

RetailPlayerObject &RetailWorldPlayerWeaponHost::player(const char *call) {
    auto *player = o.player();
    if (!player)
        refuse(std::string(call) + ": PlayerTest::s_player is NULL before load step 9 (original NULL dereference).");
    return *player;
}

void RetailWorldPlayerWeaponHost::hudSwitchWeapon() { o.hud().switchWeapon(); }

void RetailWorldPlayerWeaponHost::hudSwitchWeapon(std::int32_t id) { o.hud().switchWeapon(id); }

void RetailWorldPlayerWeaponHost::characterSwitchWeapon() {
    PlayerWeaponSwitch self(player("Character::switchWeapon 0x2f28ed"), o.playerCombat);
    retailCharacterSwitchWeapon(self);
}

RetailLevelObject *RetailWorldPlayerWeaponHost::target() {
    const auto entity = player("PlayerTest +0x108").target().entity();
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity.get());
    if (!object)
        refuse("PlayerTest +0x108: the Player's target is not a LevelObject.");
    return object;
}

std::int32_t RetailWorldPlayerWeaponHost::category(RetailLevelObject *object) {
    if (!object)
        refuse("LevelObject::s_type[+36] of a NULL object (original NULL dereference).");
    return o.tables.category[object->cachedMetatype()];
}

void RetailWorldPlayerWeaponHost::notifyTargeted(RetailLevelObject *npc) {
    if (!npc)
        refuse("NPC::notifyTargeted 0x2fedad on a NULL NPC (original NULL dereference).");
    auto &p = player("NPC::notifyTargeted(true, GetPlayer())");
    auto *targets = o.playerTargets();
    if (!targets)
        refuse("NPC::notifyTargeted 0x2fedad before the step-9 Player targets.");
    targets->notifyNpcTargeted(*npc, true, p);
}
