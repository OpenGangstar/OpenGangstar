// OG-155 canonical Item / Checkpoint / Shop / Path. The lifecycle cases replay
// ORIGINAL ARM execution (port/build/reviews/OG-155/og155_cases.py:
// Checkpoint::Update / enable / show / hide / grabSceneNode, Shop::Update and D0,
// Item::Update / lock / hide / show / grabSceneNode / dropSceneNode and D0,
// Checkpoint D0, and the base disable / OnSpawn / OnDespawn through the derived
// vtables). Each case reaches its starting state through the native Load /
// lock / grabSceneNode, runs the native function, and compares the projected
// host-call tokens and the after-state. The world-load comparison of every
// retail object is retail_world_load_test (OG-155 section of WORLD_LOAD.md).
#include "retail_level_object_kinds.h"

#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_minimap.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Row {
    std::vector<std::int32_t> in, tokens, after;
};
const std::vector<Row> originalCases{
#include "retail_level_object_kinds_original.inc"
};

int checks = 0;
void require(bool value, const std::string &what) {
    if (!value)
        throw std::runtime_error("FAILED: " + what);
    ++checks;
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "kind.bdae";
    CityMaterial value;
    m.materialCatalog = {{"material", value}};
    CityMesh mesh;
    mesh.name = "body";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
    m.meshes.push_back(mesh);
    CityNode node{};
    node.name = "body-node";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    node.geometry.push_back({"", "body", {{"", "", 0}}});
    node.instances.push_back({3, 0, "", "body", false});
    m.nodes.push_back(node);
    m.visualScenes.push_back({"visual", "visual", 0, 1});
    return result;
}

using Tokens = std::vector<std::int32_t>; // flattened {length, code, args...}
namespace tok {
enum Token : std::int32_t {
    camera = 1, loopCheckpointAnimation = 2, wanted = 3, animateItem = 5, placeItemBillboard = 6,
    showItemBillboard = 7, minimapCall = 8, tutorials = 11, failureCount = 12, inCinematic = 13,
    setTutorialIds = 14, menuDepth = 15, menuPopAll = 16, menuPushTutorial = 17, setClosestShop = 18,
    playerClosestShop = 19, playerPosition = 20
};
} // namespace tok

struct Timer final : RetailScenePoolTimer {
    std::function<void()> onRead;
    std::uint32_t now = 1000;
    std::uint32_t getRealTime() override {
        if (onRead)
            onRead();
        return now += 10;
    }
};
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode is not reached by the kind cases.");
    }
};
struct Lock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override { throw std::logic_error("Lock::setTarget"); }
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct TargetHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    Lock lockOwner;
    std::unique_ptr<RetailCharacterTarget> playerTarget;
    RetailCharacterTarget &player() override {
        if (!playerTarget)
            throw std::runtime_error("No Player");
        return *playerTarget;
    }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override { throw std::logic_error("removeChild"); }
};
struct Lifetime final : RetailGameObjectLifetime {
    std::vector<std::shared_ptr<RetailLevelObject>> owned;
    void preflightDestroy(RetailGameObjectListEntity &e) override { dynamic_cast<RetailLevelObject &>(e).preflightDestroy(); }
    void destroy(RetailGameObjectListEntity &e) noexcept override {
        auto *target = &dynamic_cast<RetailLevelObject &>(e);
        for (auto it = owned.begin(); it != owned.end(); ++it)
            if (it->get() == target) {
                owned.erase(it);
                return;
            }
        std::terminate();
    }
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override { throw std::logic_error("createFromMetatype"); }
};

RetailSprite minimapSprite() {
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 23; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    return sprite;
}

const int glowIdentity = 0; // the glow dummy node identity Item::setupSceneNode records

struct KindsHost final : RetailLevelObjectKindsHost {
    Tokens tokens;
    bool recording = false;
    RetailSprite sprite = minimapSprite();
    RetailTargetMarker marker;
    RetailMiniMap map{sprite, marker};
    bool hasMinimap = true;
    std::int32_t wantedValue = 0, failures = 0, depth = 0, px = 0;
    bool tutorialsValue = false, cinematic = false, closest = false;
    int setups = 0;
    void t(std::initializer_list<std::int32_t> v) {
        if (!recording)
            return;
        tokens.push_back(static_cast<std::int32_t>(v.size()));
        tokens.insert(tokens.end(), v);
    }
    std::array<float, 3> cameraPosition() override {
        t({tok::camera});
        return {0, 0, 0};
    }
    // A reached MiniMap call (the original deregister / register / displayOnMinimap).
    RetailMiniMap *minimap() override {
        if (!hasMinimap)
            return nullptr;
        t({tok::minimapCall});
        return &map;
    }
    void loopCheckpointAnimation(RetailActorScene &) override { t({tok::loopCheckpointAnimation}); }
    bool tutorialsEnabled() override {
        t({tok::tutorials});
        return tutorialsValue;
    }
    std::int32_t missionFailureCount() override {
        t({tok::failureCount});
        return failures;
    }
    bool inCinematic() override {
        t({tok::inCinematic});
        return cinematic;
    }
    void setTutorialIds(std::int32_t a, std::int32_t b) override { t({tok::setTutorialIds, a, b}); }
    std::int32_t menuDepth() override {
        t({tok::menuDepth});
        return depth;
    }
    void menuPopAll() override { t({tok::menuPopAll}); }
    void menuPushTutorial() override { t({tok::menuPushTutorial}); }
    bool playerClosestShopIs(const RetailShopObject &) override {
        t({tok::playerClosestShop});
        return closest;
    }
    std::array<float, 3> playerPosition() override {
        t({tok::playerPosition});
        return {float(px), 0, 0};
    }
    void setClosestShop(RetailShopObject &) override { t({tok::setClosestShop}); }
    std::uint32_t playerFlags() override { throw std::logic_error("playerFlags"); }
    bool playerDriving() override { throw std::logic_error("playerDriving"); }
    bool playerHasVehicle() override { throw std::logic_error("playerHasVehicle"); }
    std::array<float, 3> vehiclePosition() override { throw std::logic_error("vehiclePosition"); }
    std::int32_t vehicleHealth() override { throw std::logic_error("vehicleHealth"); }
    std::int32_t vehicleMaxHealth() override { throw std::logic_error("vehicleMaxHealth"); }
    std::int32_t vehicleRepairPrice() override { throw std::logic_error("vehicleRepairPrice"); }
    bool richAsCroesus() override { throw std::logic_error("richAsCroesus"); }
    std::int32_t playerCash() override { throw std::logic_error("playerCash"); }
    void setRepairCost(std::int32_t) override { throw std::logic_error("setRepairCost"); }
    void pushCarRentalMenu() override { throw std::logic_error("pushCarRentalMenu"); }
    void pushWeaponShopMenu() override { throw std::logic_error("pushWeaponShopMenu"); }
    void pushCarRepairMenu() override { throw std::logic_error("pushCarRepairMenu"); }
    void recordShopCarRental(std::int32_t) override { throw std::logic_error("recordShopCarRental"); }
    void recordShopWeapon(std::int32_t) override { throw std::logic_error("recordShopWeapon"); }
    void scriptMessage(std::int32_t) override { throw std::logic_error("scriptMessage"); }
    std::int32_t wantedLevel() override {
        t({tok::wanted});
        return wantedValue;
    }
    void setupItemSceneNode(RetailItem &, int, RetailActorScene &, int count, void **parameters) override {
        if (count < 2 || !parameters)
            throw std::logic_error("Item pool parameters");
        ++setups;
        parameters[0] = const_cast<int *>(&glowIdentity);
        parameters[1] = reinterpret_cast<void *>(static_cast<std::intptr_t>(1)); // billboard pool 1
    }
    void animateItem(RetailItem &, RetailActorScene &) override { t({tok::animateItem}); }
    void placeItemBillboard(RetailItem &, RetailActorScene &, const void *glow, RetailActorScene &) override {
        if (glow != &glowIdentity)
            throw std::logic_error("Item glow node identity");
        t({tok::placeItemBillboard});
    }
    void showItemBillboard(RetailItem &, RetailActorScene &) override { t({tok::showItemBillboard}); }
    RetailItemPickupHost *pickup = nullptr; // OG-348 cases only
    RetailItemPickupHost &itemPickup() override {
        if (!pickup)
            throw std::logic_error("itemPickup");
        return *pickup;
    }
};

CityMetatypeCatalog catalogue() {
    CityMetatypeCatalog result;
    result.records.resize(40);
    for (std::size_t i = 0; i < result.records.size(); ++i) {
        char name[8];
        std::snprintf(name, sizeof name, "K%02zu", i);
        result.records[i].type = 0;
        result.records[i].name = name;
        result.records[i].sourceNameLength = 3;
    }
    return result;
}

struct Rig {
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes = catalogue();
    Factory factory;
    TargetHosts targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    RetailLevelObjectKindsGlobals globals;
    KindsHost host;
    RetailLevelObjectKindsWorld kinds{level, factory, globals, host};
    std::shared_ptr<RetailLevelObject> playerOwner = std::make_shared<RetailLevelObject>(level);
    Rig() {
        tables.setup();
        require(pools.findOrCreatePool("main.bdae", 0, &factory) == 0 &&
                    pools.findOrCreatePool("billboard.bdae", 0, &factory) == 1,
                "Fixture pools 0 (main) and 1 (billboard)");
        targets.playerTarget = std::make_unique<RetailCharacterTarget>(*playerOwner);
    }
    ~Rig() {
        // Objects first (~Shop reaches the MiniMap and the pools); a linked object leaves
        // its list through the manager's destroy path.
        for (auto *o : std::vector<RetailLevelObject *>([&] {
                 std::vector<RetailLevelObject *> v;
                 for (auto &p : lifetime.owned)
                     if (p->linked())
                         v.push_back(p.get());
                 return v;
             }()))
            gom.removeAndDestroy(o);
        lifetime.owned.clear();
    }
    template <class T> T &make() {
        auto object = std::make_shared<T>(kinds);
        auto &ref = *object;
        lifetime.owned.push_back(std::move(object));
        return ref;
    }
    std::int32_t list(RetailLevelObject &o) {
        if (!o.linked())
            return -1;
        for (int i = 0; i < 3; ++i)
            if (o.objectList() == &gom.getObjectList(i))
                return i;
        return -2;
    }
};

CityGameObjectBasic basic(std::int32_t meta, std::uint32_t flags, std::int32_t icon, float x) {
    char name[8];
    std::snprintf(name, sizeof name, "K%02d", meta);
    CityGameObjectBasic b{};
    b.objectType = 5; // s_type of the fixture metatype (category 5, as og155_cases.py)
    b.name = name;
    b.objectFields = {static_cast<std::int32_t>(flags), 2, 0, icon};
    b.poolSize = 0;
    b.position = {x, 0, 0};
    b.rotation = {0, 0, 0};
    b.scale = {1, 1, 1};
    return b;
}

std::string text(const std::vector<std::int32_t> &v) {
    std::string out;
    for (auto x : v)
        out += std::to_string(x) + " ";
    return out;
}

// One ORIGINAL case: inputs as og155_cases.py `inputs`.
void replay(const Row &row, std::size_t index) {
    const auto &p = row.in;
    const int kind = p[0], op = p[1];
    const auto flags = static_cast<std::uint32_t>(p[2]);
    const bool pooled = p[3], scene = p[4];
    const std::int32_t x = p[6], type = p[7], u92 = p[8], u96 = p[9], wanted = p[10], icon = p[11], meta = p[12];
    Rig rig;
    auto &h = rig.host;
    h.closest = p[13];
    h.px = p[14];
    h.tutorialsValue = p[16];
    h.failures = p[17];
    rig.globals.tutoCallContact = p[18];
    h.cinematic = p[19];
    h.depth = p[20];
    const std::int32_t elapsed = p[21];
    h.hasMinimap = p[22];
    RetailLevelObject *object = nullptr;
    RetailCheckpointObject *checkpoint = nullptr;
    RetailShopObject *shop = nullptr;
    RetailItem *item = nullptr;
    if (kind == 1 || kind == 2) {
        RetailCheckpointRecord record;
        record.marker.basic = basic(meta, flags, icon, float(x));
        record.unknown80 = -1;
        record.unknown84 = -1;
        record.unknown88 = p[15];
        record.unknown92 = false;
        if (kind == 1) {
            checkpoint = &rig.make<RetailCheckpointObject>();
            checkpoint->load(std::move(record));
        } else {
            shop = &rig.make<RetailShopObject>();
            checkpoint = shop;
            shop->load(std::move(record));
        }
        object = checkpoint;
    } else {
        RetailItemRecord record;
        record.marker.basic = basic(meta, flags, icon, float(x));
        record.unknown80 = type;
        record.unknown84 = 0;
        record.unknown88 = u92;
        item = &rig.make<RetailItem>();
        object = item;
        // +96: Load gives +92 (unlock) or +92 - 1 (itemType 3 at wanted level 0); lock() gives 0.
        h.wantedValue = (type == 3 && u96 == u92 - 1) ? 0 : 1;
        item->load(std::move(record));
        if (u96 == 0)
            item->lock();
        require(std::int32_t(item->unlockTimer()) == u96, "case " + std::to_string(index) + " Item +96 setup");
    }
    rig.tables.category[static_cast<std::size_t>(meta)] = 5;
    rig.tables.poolId[static_cast<std::size_t>(meta)] = pooled ? 0 : RetailLevelObjectTables::noPool;
    if (scene)
        object->grabSceneNode(0, nullptr);
    h.wantedValue = wanted;
    h.tokens.clear();
    h.recording = true;
    rig.timer.onRead = nullptr;
    if (op == 1)
        checkpoint->update(elapsed);
    else if (op == 2)
        checkpoint->enable();
    else if (op == 3)
        shop->update(elapsed);
    else if (op == 5)
        item->update(elapsed);
    else if (op == 8)
        object->disable();
    else if (op == 9)
        object->onSpawn();
    else if (op == 10)
        object->onDespawn();
    else if (op == 4 || op == 6 || op == 7)
        rig.lifetime.owned.clear(); // D0: the sole owner releases the object
    else
        throw std::logic_error("unknown case operation");
    h.recording = false;
    std::vector<std::int32_t> after;
    const auto used = [&](int pool) { return rig.pools.pool(static_cast<std::size_t>(pool)).used(); };
    if (op == 4 || op == 6 || op == 7) {
        after = {used(0), used(1), static_cast<std::int32_t>(h.map.tracked.size())};
    } else {
        after = {static_cast<std::int32_t>(object->flags()), object->sceneNode() != nullptr, rig.list(*object),
                 used(0), used(1), static_cast<std::int32_t>(h.map.tracked.size()), rig.globals.tutoCallContact};
        if (item)
            after.insert(after.end(), {static_cast<std::int32_t>(item->unlockTimer()), item->billboard() != nullptr,
                                       item->billboardPool(), item->glowNode() != nullptr});
        if (shop)
            after.push_back(shop->triggered());
    }
    const auto where = "case " + std::to_string(index) + " (kind " + std::to_string(kind) + " op " +
                       std::to_string(op) + ")";
    require(h.tokens == row.tokens, where + " calls: native " + text(h.tokens) + "original " + text(row.tokens));
    require(after == row.after, where + " after-state: native " + text(after) + "original " + text(row.after));
}

void synthetic() {
    Rig rig;
    // ---- constructors (Transformation 0x3079ed, Checkpoint 0x2f76bd, Shop 0x305d55, Item 0x2fc3e5, Path 0x300c8d)
    auto &cp = rig.make<RetailCheckpointObject>();
    require(cp.getPosition() == RetailActorHeadingPoint{0, 0, 0} &&
                cp.getRotation() == RetailSceneQuaternion{0, 0, 0, 1} && !cp.materialID() && !cp.triangleID(),
            "Transformation ctor: zero position, identity rotation, +0x50/+0x52 unset");
    require(cp.radius() == 0 && cp.checkpointFields().minimumWanted == -1 && cp.checkpointFields().maximumWanted == -1 &&
                !cp.checkpointFields().stopsPlayer,
            "Checkpoint ctor");
    auto &shop = rig.make<RetailShopObject>();
    require(!shop.triggered() && !shop.id(), "Shop ctor: triggerActive false, id unset");
    auto &item = rig.make<RetailItem>();
    require(item.itemType() == -1 && item.unlockDelay() == 0 && item.unlockTimer() == 0xffffffffu &&
                item.amount() == 0 && item.billboardPool() == -1 && item.id() == -1 && !item.billboard() &&
                !item.glowNode() && item.unlocked(),
            "Item ctor");
    auto &path = rig.make<RetailPath>();
    require(path.pathRotation() == RetailSceneQuaternion{0, 0, 0, 1} && !path.waypoints() &&
                rejected([&] { path.getSize(); }),
            "Path ctor: waypointCount unset until Load");
    // OG-156: GetRight / GetFront are the stored rotation times (-1,0,0) / (0,-1,0) (bits are
    // compared over every retail Transformation by retail_world_load_assets).
    require(cp.getRight() == RetailActorHeadingPoint{-1, 0, 0} && cp.getFront() == RetailActorHeadingPoint{0, -1, 0},
            "GetRight/GetFront of the identity rotation");
    require(rejected([&] { cp.grabSceneNode(0, nullptr); }), "Transformation::grabSceneNode without a scene");

    // ---- Transformation::Load: u16 stores, matID > 59999 clears both; Euler rotation stored, not applied.
    {
        RetailCheckpointRecord r;
        r.marker.basic = basic(9, 0x200, 46, 5.f);
        r.marker.basic.rotation = {0, 0, 90};
        r.marker.unknown72 = 60000;
        r.marker.unknown76 = 7;
        r.unknown80 = 1;
        r.unknown84 = 2;
        r.unknown88 = 1400;
        r.unknown92 = true;
        cp.load(std::move(r));
        const auto q = retailSceneEulerQuaternion(0, 0, 90 * 0.017453292f);
        require(cp.materialID() == 0 && cp.triangleID() == 0 && cp.getRotation() == q &&
                    cp.getPosition() == RetailActorHeadingPoint{5, 0, 0},
                "Transformation::Load matID > 59999 and stored transform");
        require(cp.radius() == 1400 && cp.checkpointFields().minimumWanted == 2 &&
                    cp.checkpointFields().maximumWanted == 1 && cp.checkpointFields().stopsPlayer,
                "Checkpoint::Load through retailCheckpointLoad");
    }
    // ---- Shop::Load: radius, MiniMap registration (icon +44, no animate), id counters.
    {
        RetailCheckpointRecord r;
        r.marker.basic = basic(31, 0x201, 45, 0.f);
        r.unknown88 = 300;
        shop.load(std::move(r));
        auto &other = rig.make<RetailShopObject>();
        RetailCheckpointRecord w;
        w.marker.basic = basic(33, 0x201, 49, 0.f);
        w.unknown88 = 300;
        other.load(std::move(w));
        auto &repair = rig.make<RetailShopObject>();
        RetailCheckpointRecord q;
        q.marker.basic = basic(32, 0x201, -1, 0.f);
        repair.load(std::move(q));
        require(shop.id() == 0 && other.id() == 0 && !repair.id() && rig.globals.numShopRental == 1 &&
                    rig.globals.numShopWeapon == 1 && rig.host.map.tracked.size() == 2 &&
                    rig.host.map.tracked.front().object == retailMinimapObjectId(shop) &&
                    !rig.host.map.tracked.front().animate && rig.host.map.tracked.front().marker.animation == 45,
                "Shop::Load registers icon 45 without animation and counts rentals / weapon shops");
        // ~Shop deregisters before the base destructor (repair has icon -1: no registry change).
        rig.lifetime.owned.erase(rig.lifetime.owned.end() - 2);
        require(rig.host.map.tracked.size() == 1 && rig.host.map.tracked.front().object == retailMinimapObjectId(shop),
                "Shop D2 deregisters");
    }
    // ---- Item::Load: fields, unlock, name deleted, counters; itemType 3 at wanted 0 locks.
    {
        RetailItemRecord r;
        r.marker.basic = basic(6, 0x209, -1, 1.f);
        r.unknown80 = 1;
        r.unknown84 = 200;
        r.unknown88 = 60000;
        item.load(std::move(r));
        require(item.itemType() == 1 && item.unlockDelay() == 60000 && item.unlockTimer() == 60000 &&
                    item.amount() == 200 && item.id() == 0 && !item.name() && item.cachedMetatype() == 6 &&
                    rig.globals.numArmorVest == 1,
                "Item::Load armor vest");
        auto &badge = rig.make<RetailItem>();
        RetailItemRecord b;
        b.marker.basic = basic(69, 0x209, 44, 1.f);
        b.unknown80 = 3;
        b.unknown84 = 1;
        b.unknown88 = 30000;
        rig.host.wantedValue = 0;
        badge.load(std::move(b));
        require(badge.unlockTimer() == 29999 && badge.id() == -1 && !badge.unlocked(),
                "Item::Load badge at wanted level 0: lock, +96 = +92 - 1");
    }
    // ---- Item::WarmUp manages its pool with count 2; the setup host fills the parameters.
    {
        rig.tables.poolId[6] = 0;
        item.warmUp();
        require(rig.host.setups == 0, "manage of an empty pool sets nothing up");
    }
    // ---- Path::Load: LevelObject::Load (not Transformation::Load), count / 3 triples.
    {
        RetailPathRecord r;
        r.basic = basic(14, 0, -1, 7.f);
        r.values = {1, 2, 3, -4, 5, -6, 9};
        path.load(std::move(r));
        RetailNpcPathPoint point{};
        require(path.getSize() == 2 && path.getWaypoint(1, point) && point == RetailNpcPathPoint{-4, 5, -6} &&
                    !path.getWaypoint(2, point) && !path.materialID() &&
                    path.getPosition() == RetailActorHeadingPoint{7, 0, 0},
                "Path::Load converts whole triples; Transformation fields stay unset");
    }
    std::cout << "Synthetic kind checks passed\n";
}

// ---------------------------------------------------------------- OG-348 Item::pickup steps
// tests/retail_item_pickup_original.inc (port/build/reviews/OG-348/og348_oracle.py): the ORIGINAL Item::isUsable,
// Item::add, Item::addWeapon, Item::addAmmo and Item::playPickupSound under unicorn with recording endpoints.
// The same model here: raw Player / WantedLevelManager words are state (the rows hold their final values), every
// call the original makes is a recorded event.
const char *const pickupRows[] = {
#include "retail_item_pickup_original.inc"
};

struct PickupHost final : RetailItemPickupHost {
    struct Weapon {
        bool present = false, locked = false;
        std::int32_t type = 0;
    };
    std::int32_t context = 0, health = 0, maximum = 0, getHealthValue = 0, getMaxHealthValue = 0, current = 0,
                 limit = -1;
    std::array<std::int32_t, 2> armor{};
    std::array<Weapon, 10> weapons{};
    std::array<unsigned char, 10> identity{}; // the Weapon* handles (identity only; never dereferenced)
    std::array<std::int32_t, 6> ammo{};
    std::int32_t *wanted = nullptr;
    std::string events;

    void ev(const std::string &text) { events += " | " + text; }
    RetailWeaponState *handle(std::size_t i) { return reinterpret_cast<RetailWeaponState *>(&identity[i]); }
    std::size_t index(RetailWeaponState &w) {
        const auto i = static_cast<std::size_t>(reinterpret_cast<unsigned char *>(&w) - identity.data());
        require(i < weapons.size() && weapons[i].present, "Item passed back a Weapon the manager returned");
        return i;
    }
    std::int32_t playerGetHealth() override { return ev("getHealth"), getHealthValue; }
    std::int32_t playerGetMaxHealth() override { return ev("getMaxHealth"), getMaxHealthValue; }
    std::int32_t playerHealthWord() override { return health; }
    std::int32_t playerMaxHealthWord() override { return maximum; }
    void setPlayerHealthWord(std::int32_t v) override { health = v; }
    std::int32_t playerContextArmor() override { return armor.at(static_cast<std::size_t>(context)); }
    void setPlayerContextArmor(std::int32_t v) override { armor.at(static_cast<std::size_t>(context)) = v; }
    void addCash(std::int32_t a, std::int32_t d) override { ev("addCash " + std::to_string(a) + " " + std::to_string(d)); }
    void setWantedLevel(std::int32_t v) override { *wanted = v; }
    void processWantedLevel() override { ev("processWantedLevel " + std::to_string(*wanted)); }
    void recordDroppedCash(std::int32_t a) override { ev("recordDroppedCash " + std::to_string(a)); }
    void recordArmor(std::int32_t id) override { ev("recordArmor " + std::to_string(id)); }
    void recordHealthPack(std::int32_t id) override { ev("recordHealthPack " + std::to_string(id)); }
    void recordBadgesEscaped(std::int32_t n) override { ev("recordBadgesEscaped " + std::to_string(n)); }
    RetailWeaponState *getWeaponInList(std::int32_t id) override {
        ev("getWeaponInList " + std::to_string(id));
        const auto i = static_cast<std::size_t>(id);
        return weapons.at(i).present ? handle(i) : nullptr;
    }
    bool weaponIsLocked(RetailWeaponState &w) override {
        const auto i = index(w);
        ev("isLocked " + std::to_string(i));
        return weapons[i].locked;
    }
    void weaponUnlock(RetailWeaponState &w) override {
        const auto i = index(w);
        ev("unlock " + std::to_string(i));
        weapons[i].locked = false;
    }
    std::int32_t getWeaponLimitedTo() override { return ev("getWeaponLimitedTo"), limit; }
    RetailWeaponState *getCurrentWeapon() override {
        ev("getCurrentWeapon");
        const auto i = static_cast<std::size_t>(current);
        return weapons.at(i).present ? handle(i) : nullptr;
    }
    std::int32_t weaponType(RetailWeaponState &w) override {
        const auto i = index(w);
        ev("getWeaponType " + std::to_string(i));
        return weapons[i].type;
    }
    std::int32_t getAmmo(std::int32_t t) override {
        ev("getAmmo " + std::to_string(t));
        return ammo.at(static_cast<std::size_t>(t));
    }
    void setAmmo(std::int32_t t, std::int32_t n) override {
        ev("setAmmo " + std::to_string(t) + " " + std::to_string(n));
        ammo.at(static_cast<std::size_t>(t)) = n;
    }
    void hudSwitchWeapon(std::int32_t t) override { ev("switchWeapon " + std::to_string(t)); }
    void playSound(std::int32_t id) override { ev("playSound " + std::to_string(id)); }
};

void pickupCase(const std::string &line, std::size_t index) {
    const auto arrow = line.find(" -> ");
    require(arrow != std::string::npos, "pickup row format");
    std::vector<std::int64_t> in;
    {
        std::istringstream stream(line.substr(0, arrow));
        std::int64_t v;
        while (stream >> v)
            in.push_back(v);
    }
    require(in.size() == 52, "pickup row inputs");
    const auto at = [&](std::size_t i) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(in[i])); };
    const int fn = at(0);
    const std::int32_t type = at(3), amount = at(4), id = at(5);
    Rig rig;
    PickupHost p;
    rig.host.pickup = &p;
    p.wanted = &rig.host.wantedValue;
    p.context = at(6);
    p.armor = {at(7), at(8)};
    p.health = at(9);
    p.maximum = at(10);
    p.getHealthValue = at(11);
    p.getMaxHealthValue = at(12);
    rig.host.wantedValue = at(13);
    p.current = at(14);
    p.limit = at(15);
    for (std::size_t i = 0; i < 10; ++i)
        p.weapons[i] = {at(16 + 3 * i) != 0, at(17 + 3 * i) != 0, at(18 + 3 * i)};
    for (std::size_t i = 0; i < 6; ++i)
        p.ammo[i] = at(46 + i);
    // The Item through Item::Load: itemType = unknown80, +104 = (short)unknown84, id from the vest / crate counter.
    rig.globals.numArmorVest = rig.globals.numHealthCrate = id;
    auto &item = rig.make<RetailItem>();
    RetailItemRecord record;
    record.marker.basic = basic(6, 0x209, -1, 0.f);
    record.unknown80 = type;
    record.unknown84 = amount;
    record.unknown88 = 100;
    item.load(std::move(record));
    rig.host.wantedValue = at(13);
    require(item.amount() == static_cast<std::int16_t>(amount), "pickup Item amount");

    std::int32_t result = 0;
    switch (fn) {
    case 0: result = item.isUsable() ? 1 : 0; break;
    case 1: item.add(); break;
    case 2: item.addWeapon(at(1)); break;
    case 3: item.addAmmo(at(1), at(2)); break;
    case 4: item.playPickupSound(); break;
    default: require(false, "pickup row fn");
    }
    std::uint32_t mask = 0;
    for (std::size_t i = 0; i < 10; ++i)
        if (p.weapons[i].present && !p.weapons[i].locked)
            mask |= 1u << i;
    std::string out = std::to_string(result) + " " + std::to_string(p.armor[0]) + " " + std::to_string(p.armor[1]) +
                      " " + std::to_string(p.health) + " " + std::to_string(rig.host.wantedValue) + " " +
                      std::to_string(mask);
    for (auto a : p.ammo)
        out += " " + std::to_string(a);
    out += p.events;
    const auto expected = line.substr(arrow + 4);
    if (out != expected)
        throw std::runtime_error("FAILED: Item pickup row " + std::to_string(index) + ": " + line.substr(0, arrow) +
                                 "\n  native   " + out + "\n  original " + expected);
    ++checks;
}

void pickupRowsCheck() {
    for (std::size_t i = 0; i < std::size(pickupRows); ++i)
        pickupCase(pickupRows[i], i);
    std::cout << std::size(pickupRows) << " original Item pickup step rows match (OG-348)\n";

    // NULL Weapons the original dereferences: the native step throws instead.
    Rig rig;
    PickupHost p;
    rig.host.pickup = &p;
    p.wanted = &rig.host.wantedValue;
    auto &item = rig.make<RetailItem>();
    p.weapons[0] = {true, false, 0};
    require(rejected([&] { item.addWeapon(3); }), "Item::addWeapon of a NULL getWeaponInList throws");
    p.weapons[3] = {true, true, 3};
    p.current = 4;
    require(rejected([&] { item.addWeapon(3); }), "Item::addWeapon with a NULL getCurrentWeapon throws");
    require(!p.weapons[3].locked, "the unlock before the NULL current weapon happened (original order)");
    // Without a pickup host: itemType -1 plays nothing and asks no callee; isUsable reaches the host.
    rig.host.pickup = nullptr;
    require(!rejected([&] { item.playPickupSound(); }), "Item::playPickupSound of itemType -1 makes no call");
    require(rejected([&] { item.isUsable(); }), "Item::isUsable without the K27 itemPickup host throws");
}
} // namespace

int main() {
    try {
        synthetic();
        pickupRowsCheck();
        for (std::size_t i = 0; i < originalCases.size(); ++i)
            replay(originalCases[i], i);
        std::cout << originalCases.size() << " original lifecycle cases match (" << checks << " checks)\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
