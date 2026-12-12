#include "city_combat_draw.h"

#include "FileSystemBase.h"
#include "retail_actor_deformation.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_game_object_manager.h"
#include "retail_hud.h"
#include "retail_level_object.h"
#include "retail_material.h"
#include "retail_timeline.h"
#include "world_host_boundary.h"
#include "world_session.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
[[noreturn]] void refuse(const std::string& what) { throw std::logic_error("CityRender combat draw: " + what); }
} // namespace

CityVertex cityDriverVertex(const RetailBillboardVertex& source, const std::array<float, 3>& position)
{
    CityVertex vertex{position, source.texture};
    vertex.color = retailMaterialRgba(source.color);
    vertex.normal = source.normal;
    return vertex;
}

void cityAppendActorDrawList(RetailActorDrawList& frame, RetailActorDrawList list)
{
    const auto vertexBase = static_cast<uint32_t>(frame.vertices.size());
    const auto indexBase = static_cast<uint32_t>(frame.indices.size());
    frame.vertices.insert(frame.vertices.end(), list.vertices.begin(), list.vertices.end());
    for (const auto index : list.indices) frame.indices.push_back(vertexBase + index);
    for (auto& surface : list.surfaces) {
        surface.firstIndex += indexBase;
        frame.surfaces.push_back(std::move(surface));
    }
    for (auto registration : list.registrations) {
        registration.vertexBase += vertexBase;
        frame.registrations.push_back(registration);
    }
}

void cityAppendBulletTrace(RetailActorDrawList& list, const RetailBulletTraceDraw& record)
{
    // The checks (type 13, flags 0x85, identity world, the 24-entry bounds) and the S3DVertex draw are the session
    // frame's (retailBulletTraceVertexDraw); the identity world leaves the positions as recorded.
    const auto draw = retailBulletTraceVertexDraw(record);
    const auto vertexBase = static_cast<uint32_t>(list.vertices.size());
    const auto firstIndex = static_cast<uint32_t>(list.indices.size());
    for (const auto& vertex : draw.vertices) list.vertices.push_back(cityDriverVertex(vertex, vertex.position));
    for (const auto index : draw.indices) {
        if (index >= draw.vertices.size())
            throw std::logic_error("BulletTraceManager::render 0x2f09c5: an index past the drawn vertices.");
        list.indices.push_back(vertexBase + index);
    }
    CitySurface surface{firstIndex, static_cast<uint32_t>(draw.indices.size()), "", {1, 1, 1, 0}, 0, UINT32_MAX, false};
    surface.materialMode = CityMaterialMode::additive; // setMaterialType(13): EMT_TRANSPARENT_ADD_COLOR
    surface.material = record.material.state;
    surface.primaryStreamPresent = true; // EVT_STANDARD: the S3DVertex colour stream
    // The manager is a root child at the origin (never moved): its absolute position is the transparent sort origin.
    surface.node = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{0, 0, 0}, 0, 0});
    list.surfaces.push_back(std::move(surface));
    RetailActorDrawList::Registration registration{};
    registration.worldIdentity = true; // setTransform(ETS_WORLD, identity)
    registration.vertexBase = vertexBase;
    registration.sourceFirst = 0;
    registration.sourceEnd = draw.vertices.size();
    registration.transparentList = true; // OnRegisterSceneNode 0x2f035d: pass 6
    list.registrations.push_back(registration);
}

std::vector<CityHitWarningLayer> cityHitWarningLayers(const RetailHudHitWarning& warning)
{
    RetailHudDrawList commands;
    warning.draw2d(commands);
    std::vector<CityHitWarningLayer> layers;
    for (const auto& command : commands) {
        if (command.op != RetailHudCommand::Op::paintFrame || command.x || command.y || command.flags ||
            !command.tinted || command.transformed || command.clip != std::array<int32_t, 4>{0, 0, -1, -1})
            throw std::logic_error("HitWarning::draw2d 0x328640 issued an unexpected HUD command.");
        const auto corner = command.color[0]; // the four s_global_color corners are one ARGB word
        if (std::any_of(command.color.begin(), command.color.end(), [&](uint32_t c) { return c != corner; }) ||
            (corner & 0x00ffffffu) != 0x00ffffffu)
            throw std::logic_error("HitWarning::draw2d 0x328640: a tint other than r = g = b = 255.");
        layers.push_back({command.frame, static_cast<float>(corner >> 24) / 255.f});
    }
    return layers;
}

// ---------------------------------------------------------------- the Weapon scene host
// RetailWeaponHost's scene calls on RetailActorScenes in this object's graph, as RetailWorldWeaponHost makes them on
// the session's (world_host_weapon.cpp): the identities are the RetailActorSceneNode and RetailTimeline addresses.
// Weapon::Load / loadWeaponFlash / drawMuzzleFlash / release reach only these; every other Weapon call is the fight's
// (CityPlayback's MeleeGun, city_view.cpp) and throws here.
class CityCombatDraw::SceneHost final : public RetailWeaponHost {
  public:
    explicit SceneHost(CityCombatDraw& owner) : d(owner) {}

    std::uint32_t realTime() override { return d.now; }
    void playSound(std::int32_t) override { refuse("Weapon sound (the fight's MeleeGun plays none either)."); }
    void recordWeapon(std::int32_t, bool) override { refuse("AchievementManager::recordWeapon (a CityRender Weapon)."); }
    void toggleWeaponSelector(bool) override { refuse("CHudManager::toggleWeaponSelector (a CityRender Weapon)."); }
    void launchRocket(RetailLevelObject*, const RetailWeaponPoint&) override { refuse("Rocket::launch."); }
    void playBulletTrace(const RetailWeaponPoint&, const RetailWeaponPoint&, bool, const RetailWeaponPoint&) override
    {
        refuse("PlayBulletTrace from the draw-side Weapon (CityPlayback's MeleeGun plays them).");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { refuse("Weapon muzzle origin (the fight's)."); }
    void setPhotoTaken() override { refuse("Weapon::photo."); }
    void setVisible(RetailWeaponNode identity, bool visible) override { node(identity).setVisible(visible); }
    void addChild(RetailWeaponNode parent, RetailWeaponNode child) override
    {
        d.graph.addChild(node(parent), RetailActorGraph::reference(held(child, "ISceneNode::addChild").scene));
    }
    void removeAll(RetailWeaponNode identity) override { d.graph.removeAll(node(identity)); }
    void remove(RetailWeaponNode identity) override { d.graph.remove(node(identity)); }
    void updateAbsolutePosition(RetailWeaponNode identity, bool recursive) override
    {
        node(identity).updateAbsolutePosition(recursive);
    }
    void drop(RetailWeaponNode identity) override
    {
        auto& entry = held(identity, "IReferenceCounted::drop");
        if (entry.references <= 0) refuse("IReferenceCounted::drop past the construction reference.");
        --entry.references; // the graph's grab (addChild / addToRoot) keeps the scene alive
    }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode identity, std::string_view uid) override
    {
        return node(identity).findUid(uid);
    }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode identity) override
    {
        auto& self = node(identity);
        if (self.animatorCount() == 0) return std::nullopt; // Weapon.cpp `if (animators.size)`
        return retailFirstAnimatorTimeline(self);
    }
    void setLoop(RetailWeaponTimeline identity, bool loop) override { timeline(identity).setLoop(loop); }
    void jumpToStart(RetailWeaponTimeline identity) override
    {
        auto& t = timeline(identity);
        t.jumpTo(t.startTime());
    }
    void jumpToEnd(RetailWeaponTimeline identity) override
    {
        auto& t = timeline(identity);
        t.jumpTo(t.endTime());
    }
    void setFlashCallback(RetailWeaponTimeline identity, RetailWeaponNode flash) override
    {
        timeline(identity).setCallback(retailWepaonAnimCallback, &node(flash));
    }
    RetailWeaponNode constructFlash(const std::string& name) override
    {
        auto& resource = resources[name];
        if (!resource) resource = RetailActorLoadedResource::load(d.files, name);
        return adopt(retailConstructDefaultFactoryScene(resource, d.animators, name));
    }
    RetailWeaponNode constructSecondary(const std::string& name) override
    {
        return adopt(d.gameFactory.constructScene(name));
    }
    void setMaterialFlag(RetailWeaponNode identity, std::uint32_t flag, bool value) override
    {
        setRetailActorMaterialFlag(node(identity), flag, value);
    }
    void addToRoot(RetailWeaponNode identity) override
    {
        d.graph.addChild(RetailActorGraph::reference(held(identity, "getRootSceneNode()->addChild").scene));
    }

    // The scene this host constructed with root `identity`; NULL for another node.
    RetailActorScene* scene(RetailWeaponNode identity) const
    {
        const auto found = scenes.find(identity);
        return found == scenes.end() ? nullptr : found->second.scene.get();
    }
    void forget(RetailWeaponNode identity) { scenes.erase(identity); }

  private:
    struct Held {
        std::shared_ptr<RetailActorScene> scene;
        std::int32_t references = 1;
    };
    RetailActorSceneNode& node(RetailWeaponNode identity)
    {
        if (!identity) refuse("a NULL scene node (the original dereferences it).");
        return *static_cast<RetailActorSceneNode*>(identity);
    }
    RetailTimeline& timeline(RetailWeaponTimeline identity)
    {
        if (!identity) refuse("a NULL ITimelineController (the original dereferences it).");
        return *static_cast<RetailTimeline*>(identity);
    }
    Held& held(RetailWeaponNode identity, const char* call)
    {
        const auto found = scenes.find(identity);
        if (found == scenes.end()) refuse(std::string(call) + " of a scene this host did not construct.");
        return found->second;
    }
    RetailWeaponNode adopt(std::shared_ptr<RetailActorScene> scene)
    {
        if (!scene) refuse("a NULL construction.");
        RetailWeaponNode identity = &scene->root();
        scenes[identity] = {std::move(scene), 1};
        return identity;
    }

    CityCombatDraw& d;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> resources;
    std::map<RetailWeaponNode, Held> scenes;
};

// ---------------------------------------------------------------- one armed body's Weapon
struct CityCombatDraw::Armed final : RetailWeaponSelf, RetailWeaponObjects {
    std::string name;
    uint32_t metatype = 0;
    uint32_t objectFlags = 0;
    std::shared_ptr<RetailActorScene> gun;
    RetailSceneMatrix gunLocal{}, secondLocal{}; // LevelObject::Load's / the second gun's relative transformations
    std::optional<RetailWeaponState> state;
    std::array<std::optional<uint32_t>, 2> shown{};

    RetailWeaponNode sceneNode() override { return gun ? &gun->root() : nullptr; }
    std::uint32_t flags4() override { return objectFlags; }
    RetailLevelObject* levelObject() override { refuse("Weapon as LevelObject (no CityRender game object)."); }
    RetailWeaponState* createWeapon(std::int32_t) override { refuse("CreateGameObjectFromMetatype."); }
    RetailLevelObject* createRocket() override { refuse("CreateGameObjectFromMetatype(126)."); }
    void addGameObjectOfType(RetailLevelObject*) override { refuse("AddGameObjectOfType."); }
    void destroyWeapon(RetailWeaponState&) override { refuse("delete weapon."); }
};

CityCombatDraw::CityCombatDraw(const Owners& source)
    : files(source.files), animators(source.animators), gameFactory(source.gameFactory), weapons(source.weapons),
      host(std::make_unique<SceneHost>(*this))
{
    retailCreateMaterialRenderers(renderers);
    material = retailBulletTraceMaterial();
    impactResource = RetailActorLoadedResource::load(files, retailBulletImpactPath);
    for (std::size_t i = 0; i < retailBulletImpactCount; ++i) {
        auto scene = retailConstructBulletImpact(impactResource, animators);
        graph.attachActor(scene); // getRootSceneNode()->addChild (vt+0x6c)
        impacts.push_back(std::move(scene));
    }
}

CityCombatDraw::~CityCombatDraw()
{
    for (auto& body : armed)
        if (body->state) body->state->release();
}

RetailEffectPoint CityCombatDraw::cameraAbsolutePosition()
{
    if (!camera) refuse("BulletTraceManager::render 0x2f09c5 before CityRender's camera.");
    return *camera;
}

std::int32_t CityCombatDraw::traceRand48()
{
    refuse("BulletTraceManager::PlayBulletTrace on the draw side (CityPlayback's manager draws lrand48).");
}

std::unique_ptr<CityCombatDraw::Armed> CityCombatDraw::createArmed(const CityArmedHand& hand)
{
    const auto found = weapons.find(hand.metatype);
    if (found == weapons.end()) refuse("missing weapon metatype " + std::to_string(hand.metatype) + ".");
    const auto& definition = found->second;
    const auto& basic = definition.object;
    auto body = std::make_unique<Armed>();
    body->name = hand.name;
    body->metatype = hand.metatype;
    body->objectFlags = static_cast<uint32_t>(basic.objectFields[0]);
    // LevelObject::Load (Weapon::Load 0x330665's first call, CGameFactory) step 3: the scene construction.
    if (basic.model.empty()) refuse("weapon metatype " + std::to_string(hand.metatype) + " has no scene.");
    if (body->objectFlags & 0x200)
        refuse("a pooled weapon scene (LevelObject::Load's findOrCreatePool; no CityRender pool).");
    body->gun = basic.node.empty() ? gameFactory.constructScene(basic.model)
                                   : gameFactory.constructNode(basic.model, basic.node);
    auto& root = body->gun->root();
    // Steps 4 and 5: SetPosition, SetRotation(vector3d), then the scene statements and the root addChild.
    root.setPosition(basic.position);
    root.updateAbsolutePosition(false);
    root.setRotation(retailLevelObjectRotation(basic.rotation));
    retailLevelObjectSceneState(root, basic.scale, body->objectFlags);
    graph.attachActor(body->gun);
    body->gunLocal = root.relative();
    // Weapon::Load's own part: the scalars, loadWeaponFlash, a double weapon's second gun and the timelines.
    body->state.emplace(*body, *host, *body);
    RetailWeaponRecord record;
    record.basic = basic;
    record.ammoType = definition.ammoType;
    record.clipSize = definition.clipSize;
    record.cone = definition.cone;
    record.damage = definition.damage;
    record.dryShootFrequency = definition.dryShootFrequency;
    record.muzzleName = definition.muzzle;
    record.doubleWeapon = definition.doubleWeapon;
    record.twoHanded = definition.twoHanded;
    record.range = definition.range;
    record.shootFrequency = definition.shootFrequency;
    record.weaponType = definition.weaponType;
    body->state->load(basic.model, record);
    // NPC::equipWeapon 0x2fe269 / attachWeaponToHand 0x2fd4bd: the gun (and a double weapon's second gun) visible
    // under its hand node.
    root.setVisible(true);
    if (const auto second = body->state->nodes().second) {
        auto& secondRoot = *static_cast<RetailActorSceneNode*>(second);
        secondRoot.setVisible(true);
        body->secondLocal = secondRoot.relative();
    }
    return body;
}

void CityCombatDraw::update(const std::vector<CityArmedHand>& hands, uint32_t timeMs)
{
    now = timeMs;
    const auto handOf = [&](const Armed& body) -> const CityArmedHand* {
        const auto found = std::find_if(hands.begin(), hands.end(), [&](const CityArmedHand& hand) {
            return hand.name == body.name && hand.metatype == body.metatype;
        });
        return found == hands.end() ? nullptr : &*found;
    };
    for (auto it = armed.begin(); it != armed.end();) {
        if (handOf(**it)) {
            ++it;
            continue;
        }
        // ~Weapon 0x3304f1 (both flashes removed, the second gun dropped) and the gun's removal from its hand.
        auto& body = **it;
        const auto nodes = body.state->nodes();
        body.state->release();
        for (const auto node : {nodes.muzzle, nodes.secondMuzzle, nodes.second}) {
            if (!node) continue;
            if (node == nodes.second) graph.remove(*static_cast<RetailActorSceneNode*>(node));
            host->forget(node);
        }
        graph.remove(body.gun->root());
        it = armed.erase(it);
    }
    for (const auto& hand : hands) {
        auto found = std::find_if(armed.begin(), armed.end(), [&](const std::unique_ptr<Armed>& body) {
            return body->name == hand.name && body->metatype == hand.metatype;
        });
        if (found == armed.end()) {
            armed.push_back(createArmed(hand));
            found = std::prev(armed.end());
        }
        auto& body = **found;
        body.gun->root().setRelativeTransformation(retailSceneMultiply(hand.rightHand, body.gunLocal));
        const auto& nodes = body.state->nodes();
        if (nodes.second)
            static_cast<RetailActorSceneNode*>(nodes.second)
                ->setRelativeTransformation(retailSceneMultiply(hand.leftHand, body.secondLocal));
        for (std::size_t i = 0; i < 2; ++i) {
            const auto& shownMs = hand.muzzleShownMs[i];
            if (!shownMs || shownMs == body.shown[i]) continue;
            body.shown[i] = shownMs;
            const auto flash = i ? nodes.secondMuzzle : nodes.muzzle;
            if (!flash) refuse("a muzzle flash shown on a gun without one (" + body.name + ").");
            body.state->drawMuzzleFlash(flash, i ? nodes.secondTimeline : nodes.timeline);
        }
    }
    graph.animateRoot(timeMs); // the root's OnAnimate: the flash and impact timelines, the absolute positions
}

void CityCombatDraw::appendScene(RetailActorDrawList& frame, RetailActorScene& scene,
                                 const RetailMaterialRendererRegistry& registry)
{
    const auto deformation = scene.deformation();
    cityAppendActorDrawList(frame, retailActorSceneDrawList(scene, deformation.get(), registry));
}

RetailActorDrawList CityCombatDraw::drawList(const std::function<bool()>& renderTraces)
{
    RetailActorDrawList frame;
    // Root registration order: BulletTraceManager() adds its impacts to the root before GS3DStuff::load step 12 adds
    // the manager itself; the Weapons are constructed after the world load.
    for (const auto& impact : impacts) appendScene(frame, *impact, renderers);
    traceDraws.clear();
    pendingMaterial.reset();
    if (renderTraces && renderTraces()) {
        if (traceDraws.size() != 1) refuse("BulletTraceManager::render 0x2f09c5 made other than one draw.");
        cityAppendBulletTrace(frame, traceDraws.front());
    }
    for (const auto& body : armed) {
        // OG-431 review: each muzzle flash is a child of its gun's flash_dummy_gun-node (Weapon::loadWeaponFlash
        // 0x3305c9's addChild), so its gun's draw list already registers it; a flash without that dummy has no parent
        // and is not drawn (the original never adds it to the root).
        appendScene(frame, *body->gun, renderers);
        if (auto* scene = host->scene(body->state->nodes().second)) appendScene(frame, *scene, renderers);
    }
    return frame;
}

std::vector<CitySurface> CityCombatDraw::reservationSurfaces()
{
    RetailActorDrawList frame;
    for (const auto& impact : impacts) {
        impact->root().setVisible(true);
        impact->root().updateAbsolutePosition(true);
        appendScene(frame, *impact, renderers);
        impact->root().setVisible(false);
    }
    RetailBulletTraceDraw trace;
    trace.material = material;
    trace.vertexCount = 3;
    trace.primitiveCount = 1;
    trace.indices = {0, 1, 2};
    cityAppendBulletTrace(frame, trace);
    for (const auto metatype : retailWeaponTypeMetatypes) {
        const auto found = weapons.find(static_cast<uint32_t>(metatype));
        if (found == weapons.end() || found->second.object.model.empty()) continue;
        CityArmedHand hand;
        hand.name = "reservation";
        hand.metatype = static_cast<uint32_t>(metatype);
        hand.rightHand = hand.leftHand = retailSceneIdentity;
        auto body = createArmed(hand);
        const auto& nodes = body->state->nodes();
        body->gun->root().updateAbsolutePosition(true);
        appendScene(frame, *body->gun, renderers);
        for (const auto node : {nodes.second, nodes.muzzle, nodes.secondMuzzle}) {
            auto* scene = host->scene(node);
            if (!scene) continue;
            scene->root().setVisible(true);
            scene->root().updateAbsolutePosition(true);
            appendScene(frame, *scene, renderers);
        }
        body->state->release();
        for (const auto node : {nodes.muzzle, nodes.secondMuzzle, nodes.second}) {
            if (!node) continue;
            if (node == nodes.second) graph.remove(*static_cast<RetailActorSceneNode*>(node));
            host->forget(node);
        }
        graph.remove(body->gun->root());
    }
    return std::move(frame.surfaces);
}

RetailActorScene* CityCombatDraw::gunScene(const std::string& name, bool second) const
{
    for (const auto& body : armed) {
        if (body->name != name) continue;
        return second ? host->scene(body->state->nodes().second) : body->gun.get();
    }
    return nullptr;
}

RetailActorScene* CityCombatDraw::flashScene(const std::string& name, bool second) const
{
    for (const auto& body : armed) {
        if (body->name != name) continue;
        const auto& nodes = body->state->nodes();
        return host->scene(second ? nodes.secondMuzzle : nodes.muzzle);
    }
    return nullptr;
}
