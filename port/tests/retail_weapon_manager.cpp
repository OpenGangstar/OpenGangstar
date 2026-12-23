// OG-153 original Weapon / WeaponManager. The fixture tests/retail_weapon_manager_original.inc
// holds the numeric inputs and FNV-1a digests that port/build/reviews/OG-153/og153_oracle.py
// recorded while executing the ORIGINAL ARM Weapon.cpp, WeaponManager.cpp, the PlayerTest
// weapon/cash accessors and CHudManager::switchWeapon under unicorn, plus the original
// SaveGame::SampleAndSave / LoadAndApply over a real original WeaponManager (og153_save.py). Every
// case is replayed here through the native code with the same recording endpoints.
// `--assets <dir>` also creates every weapon type through the real GameObjectManager over the
// retail metatype catalogue and compares it with the original Weapon::Load of the same records.
// `--dump-records <dir> <out>` writes those records for the oracle.
#include "retail_weapon_manager.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_scene.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
#include "retail_weapon_manager_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

std::uint32_t bits(float v) {
    std::uint32_t r;
    std::memcpy(&r, &v, 4);
    return r;
}
float real(std::uint32_t v) {
    float r;
    std::memcpy(&r, &v, 4);
    return r;
}
std::uint32_t fnv32(const std::string &text) {
    std::uint32_t h = 0x811c9dc5u;
    for (unsigned char c : text) {
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}
std::uint64_t fnv64(const std::vector<std::uint32_t> &words) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (auto w : words)
        for (int i = 0; i < 4; ++i) {
            h ^= (w >> (8 * i)) & 0xff;
            h *= 0x100000001b3ull;
        }
    return h;
}

enum Op : std::uint32_t {
    SETVIS = 1, TLLOOP, TLJUMP, PLAY, RECORD, TOGGLE, CREATE, ADDTYPE, LAUNCH, TRACE, TIME, PHOTO, CFLASH, CSEC,
    MATFLAG, ADDCHILD = 17, DROP, UPDABS, ROOTADD, REMOVEALL, REMOVE, UID, SETANIM, SETAMMO, CHARSWITCH, NOTIFY,
    VEHICLE, ORIGIN, ANIM, DELETE
};

// Identities in order of first mention (0 is NULL), as the oracle numbers its objects.
struct Ids {
    std::map<const void *, std::uint32_t> map;
    std::uint32_t next = 1;
    std::uint32_t operator()(const void *p) {
        if (!p)
            return 0;
        const auto found = map.find(p);
        if (found != map.end())
            return found->second;
        map.emplace(p, next);
        return next++;
    }
};

struct Token {
    std::vector<std::uint32_t> words;
    explicit Token(std::uint32_t op) { words.push_back(op); }
    Token &operator<<(std::uint32_t v) {
        words.push_back(v);
        return *this;
    }
};

using Point = RetailWeaponPoint;
Point point(const std::int32_t *v) { return {real(v[0]), real(v[1]), real(v[2])}; }
const Point vec0{1.0f, 2.0f, 3.0f};
const Point vec1{-4.5f, 0.25f, 8.0f};

struct FakeSelf;

// One case: the fake world every endpoint records into.
struct World final : RetailWeaponHost, RetailWeaponObjects, RetailWeaponManagerHost, RetailWeaponHud,
                     RetailPlayerWeaponHost {
    struct Node {
        RetailWeaponNode parent = nullptr;
        std::map<int, RetailWeaponNode> uid;
        std::optional<RetailWeaponTimeline> animators;
        Point absolute{};
    };
    struct Timeline {
        std::uint32_t callback = 0;
        RetailWeaponNode data = nullptr;
        bool dataSet = false;
    };
    Ids id;
    std::vector<std::vector<std::uint32_t>> trace;
    std::deque<std::array<char, 16>> identities;
    std::map<RetailWeaponNode, Node> nodes;
    std::vector<RetailWeaponTimeline> timelineOrder;
    std::map<RetailWeaponTimeline, Timeline> timelines;
    std::map<const void *, std::int32_t> categories;
    std::deque<RetailWeaponNode> flashResults;
    RetailWeaponNode secondaryResult = nullptr;
    std::uint32_t now = 0;
    bool photoTaken = false;
    std::function<RetailWeaponState *(std::int32_t)> factory;
    std::deque<std::unique_ptr<FakeSelf>> selves;
    std::deque<std::unique_ptr<RetailWeaponState>> weapons;
    // Player.
    std::int32_t context = 0;
    std::uint32_t flags240 = 0;
    std::uint32_t vehicle = 0;
    std::array<std::int32_t, 2> armor{};
    RetailLevelObject *playerTarget = nullptr;
    RetailWeaponNode playerNode = nullptr;
    void *character = nullptr;
    RetailWeaponAmmo ammo{context};
    RetailWeaponManager *manager = nullptr;
    RetailPlayerWeaponState player;

    void *make() {
        identities.emplace_back();
        return identities.back().data();
    }
    RetailLevelObject *object(std::int32_t category) {
        auto *p = reinterpret_cast<RetailLevelObject *>(make());
        categories[p] = category;
        return p;
    }
    void log(Token &t) { trace.push_back(t.words); }
    RetailWeaponNode node(RetailWeaponNode parent = nullptr, std::map<int, RetailWeaponNode> uid = {},
                          std::optional<RetailWeaponTimeline> animators = std::nullopt, Point absolute = {}) {
        auto *n = make();
        nodes[n] = {parent, std::move(uid), animators, absolute};
        return n;
    }
    RetailWeaponTimeline timeline() {
        auto *t = make();
        timelineOrder.push_back(t);
        timelines[t];
        return t;
    }
    Node &at(RetailWeaponNode n) {
        const auto found = nodes.find(n);
        if (found == nodes.end())
            throw RetailWeaponError("Scene call on an unknown node.");
        return found->second;
    }

    // RetailWeaponHost.
    std::uint32_t realTime() override {
        Token t(TIME);
        log(t);
        return now;
    }
    void playSound(std::int32_t sid) override {
        Token t(PLAY);
        t << static_cast<std::uint32_t>(sid);
        log(t);
    }
    void recordWeapon(std::int32_t type, bool locked) override {
        Token t(RECORD);
        t << static_cast<std::uint32_t>(type) << std::uint32_t{locked};
        log(t);
    }
    void toggleWeaponSelector(bool show) override {
        Token t(TOGGLE);
        t << std::uint32_t{show};
        log(t);
    }
    void launchRocket(RetailLevelObject *rocket, const Point &d) override {
        Token t(LAUNCH);
        t << id(rocket) << bits(d[0]) << bits(d[1]) << bits(d[2]);
        log(t);
    }
    void playBulletTrace(const Point &s, const Point &target, bool flag, const Point &impact) override {
        Token t(TRACE);
        for (float v : s)
            t << bits(v);
        for (float v : target)
            t << bits(v);
        t << std::uint32_t{flag};
        for (float v : impact)
            t << bits(v);
        log(t);
    }
    Point muzzleOrigin(RetailWeaponNode muzzle) override {
        auto &n = at(muzzle);
        if (!n.parent)
            throw RetailWeaponError("Muzzle without parent.");
        Token t(ORIGIN);
        t << id(muzzle);
        log(t);
        return at(n.parent).absolute;
    }
    void setPhotoTaken() override { photoTaken = true; }
    void setVisible(RetailWeaponNode n, bool v) override {
        if (!n)
            throw RetailWeaponError("setVisible on NULL.");
        Token t(SETVIS);
        t << id(n) << std::uint32_t{v};
        log(t);
    }
    void addChild(RetailWeaponNode p, RetailWeaponNode c) override {
        if (!p)
            throw RetailWeaponError("addChild on NULL.");
        Token t(ADDCHILD);
        t << id(p);
        t << id(c);
        log(t);
    }
    void removeAll(RetailWeaponNode n) override {
        if (!n)
            throw RetailWeaponError("removeAll on NULL.");
        Token t(REMOVEALL);
        t << id(n);
        log(t);
    }
    bool removeFails = false, deleteFails = false; // OG-665
    void remove(RetailWeaponNode n) override {
        if (removeFails)
            throw RetailWeaponError("the muzzle flash has no owner");
        Token t(REMOVE);
        t << id(n);
        log(t);
    }
    void updateAbsolutePosition(RetailWeaponNode n, bool v) override {
        Token t(UPDABS);
        t << id(n) << std::uint32_t{v};
        log(t);
    }
    void drop(RetailWeaponNode n) override {
        Token t(DROP);
        t << id(n);
        log(t);
    }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode n, std::string_view uid) override {
        const int code = uid == "l_h_weapon-node" ? 0 : uid == "r_h_weapon-node" ? 1 : uid == "flash_dummy_gun-node" ? 2 : -1;
        require(code >= 0, "unknown uid");
        auto &node = at(n);
        Token t(UID);
        t << id(n) << static_cast<std::uint32_t>(code);
        log(t);
        const auto found = node.uid.find(code);
        return found == node.uid.end() ? nullptr : found->second;
    }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode n) override {
        auto &node = at(n);
        Token t(ANIM);
        t << id(n);
        log(t);
        return node.animators;
    }
    void setLoop(RetailWeaponTimeline tl, bool v) override {
        Token t(TLLOOP);
        t << id(tl) << std::uint32_t{v};
        log(t);
    }
    void jumpToStart(RetailWeaponTimeline tl) override {
        Token t(TLJUMP);
        t << id(tl) << 0u;
        log(t);
    }
    void jumpToEnd(RetailWeaponTimeline tl) override {
        Token t(TLJUMP);
        t << id(tl) << 1u;
        log(t);
    }
    void setFlashCallback(RetailWeaponTimeline tl, RetailWeaponNode n) override {
        auto &state = timelines.at(tl);
        state.callback = 1;
        state.data = n;
        state.dataSet = true;
    }
    RetailWeaponNode constructFlash(const std::string &name) override {
        Token t(CFLASH);
        t << fnv32(name);
        log(t);
        require(!flashResults.empty(), "unexpected flash construction");
        const auto r = flashResults.front();
        flashResults.pop_front();
        return r;
    }
    RetailWeaponNode constructSecondary(const std::string &name) override {
        Token t(CSEC);
        t << fnv32(name);
        log(t);
        return secondaryResult;
    }
    void setMaterialFlag(RetailWeaponNode n, std::uint32_t flag, bool v) override {
        Token t(MATFLAG);
        t << id(n) << flag << std::uint32_t{v};
        log(t);
    }
    void addToRoot(RetailWeaponNode n) override {
        Token t(ROOTADD);
        t << id(n);
        log(t);
    }
    // RetailWeaponObjects.
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        Token t(CREATE);
        t << static_cast<std::uint32_t>(metatype);
        log(t);
        return factory(metatype);
    }
    RetailLevelObject *createRocket() override {
        Token t(CREATE);
        t << 126u;
        log(t);
        return object(12);
    }
    void addGameObjectOfType(RetailLevelObject *o) override {
        if (!o)
            throw RetailWeaponError("AddGameObjectOfType NULL.");
        Token t(ADDTYPE);
        t << static_cast<std::uint32_t>(categories.at(o));
        log(t);
    }
    void destroyWeapon(RetailWeaponState &w) override {
        if (deleteFails)
            throw RetailWeaponError("the weapon has another owner");
        w.release();
        Token t(DELETE);
        t << id(&w);
        log(t);
    }
    // RetailWeaponManagerHost.
    std::uint32_t playerFlags240() override { return flags240; }
    bool playerVehicle() override {
        Token t(VEHICLE);
        log(t);
        return vehicle != 0;
    }
    std::int32_t playerContextArmor(std::int32_t c) override { return armor.at(static_cast<std::size_t>(c)); }
    RetailWeaponNode playerSceneNode() override { return playerNode; }
    RetailWeaponNode characterSceneNode(const void *c) override {
        require(c == character, "unknown character");
        return playerNode;
    }
    // RetailWeaponHud.
    void setWeaponAnim(std::int32_t type) override {
        Token t(SETANIM);
        t << static_cast<std::uint32_t>(type);
        log(t);
    }
    void setAmmoWeapon(RetailWeaponState *w) override {
        Token t(SETAMMO);
        t << id(w);
        log(t);
    }
    // RetailPlayerWeaponHost.
    void hudSwitchWeapon() override { retailHudSwitchWeapon(*manager, *this); }
    void hudSwitchWeapon(std::int32_t which) override { retailHudSwitchWeapon(*manager, *this, which); }
    void characterSwitchWeapon() override {
        Token t(CHARSWITCH);
        log(t);
    }
    RetailLevelObject *target() override { return playerTarget; }
    std::int32_t category(RetailLevelObject *o) override { return categories.at(o); }
    void notifyTargeted(RetailLevelObject *npc) override {
        Token t(NOTIFY);
        t << id(npc) << 1u;
        log(t);
    }

    RetailWeaponState &weapon(const std::int32_t *W);
    std::vector<std::uint32_t> weaponState(RetailWeaponState *w);
    std::uint64_t digest(const std::vector<std::uint32_t> &extra) {
        std::vector<std::uint32_t> flat;
        for (const auto &t : trace) {
            flat.push_back(static_cast<std::uint32_t>(t.size()));
            flat.insert(flat.end(), t.begin(), t.end());
        }
        flat.push_back(0xfeedfaceu);
        flat.insert(flat.end(), extra.begin(), extra.end());
        for (auto tl : timelineOrder) {
            flat.push_back(id(tl));
            const auto &s = timelines.at(tl);
            flat.push_back(s.callback);
            flat.push_back(s.dataSet ? id(s.data) : 0xffffffffu);
        }
        if (std::getenv("OG153_DUMP")) {
            for (auto w : flat)
                std::cerr << w << ' ';
            std::cerr << '\n';
        }
        return fnv64(flat);
    }
};

struct FakeSelf final : RetailWeaponSelf {
    RetailWeaponNode scene = nullptr;
    std::uint32_t flags = 0;
    RetailLevelObject *identity = nullptr;
    RetailWeaponNode sceneNode() override { return scene; }
    std::uint32_t flags4() override { return flags; }
    RetailLevelObject *levelObject() override { return identity; }
};

// Weapon description W, mirrored from og153_oracle.py Sim.weapon.
constexpr std::size_t WLEN = 21;
RetailWeaponState &World::weapon(const std::int32_t *W) {
    selves.push_back(std::make_unique<FakeSelf>());
    auto &self = *selves.back();
    weapons.push_back(std::make_unique<RetailWeaponState>(self, *this, *this));
    auto &w = *weapons.back();
    const auto flags = static_cast<std::uint32_t>(W[9]);
    w.loadScalars({"", W[8], W[1], W[4], W[5], W[7], "", (flags & 1) != 0, (flags & 4) != 0, W[3], W[6], W[0]});
    w.setClip(W[2]);
    w.setFlags(flags);
    w.setLastShot(static_cast<std::uint32_t>(W[10]));
    if (W[11])
        w.setProjectile(object(12));
    auto &n = w.nodes();
    const auto second = W[14] ? node(nullptr, {}, std::nullopt, {4, 5, 6}) : nullptr;
    const auto main = W[18] ? node(nullptr, {}, std::nullopt, {1, 2, 3}) : nullptr;
    if (W[12]) {
        const auto parent = main ? main : node(nullptr, {}, std::nullopt, {1, 2, 3});
        n.muzzle = node(parent);
    }
    n.timeline = W[13] ? timeline() : nullptr;
    n.second = second;
    if (W[15]) {
        const auto parent = second ? second : node(nullptr, {}, std::nullopt, {4, 5, 6});
        n.secondMuzzle = node(parent);
    }
    n.secondTimeline = W[16] ? timeline() : nullptr;
    w.setLocked(W[17] != 0);
    self.scene = main;
    self.flags = static_cast<std::uint32_t>(W[19]);
    self.identity = object(W[20]);
    return w;
}

std::vector<std::uint32_t> World::weaponState(RetailWeaponState *w) {
    if (!w)
        return {0};
    std::vector<std::uint32_t> v;
    v.push_back(id(w));
    const std::int32_t values[] = {w->weaponType(), w->clipSize(), w->clip(), w->range(), w->cone(), w->damage(),
                                   w->shootFrequency(), w->dryShootFrequency(), w->ammoType()};
    for (auto x : values)
        v.push_back(static_cast<std::uint32_t>(x));
    v.push_back(w->flags());
    v.push_back(w->lastShot());
    const auto &n = w->nodes();
    v.push_back(id(w->projectile()));
    v.push_back(id(n.muzzle));
    v.push_back(id(n.timeline.value_or(nullptr)));
    v.push_back(id(n.second));
    v.push_back(id(n.secondMuzzle));
    v.push_back(id(n.secondTimeline.value_or(nullptr)));
    v.push_back(w->isLocked() ? 1u : 0u);
    v.push_back(id(w->self().sceneNode()));
    return v;
}

// ---- Weapon.cpp cases (og153_oracle.run_weapon_case) ----------------------------------------
std::uint64_t weaponCase(std::int32_t kind, const std::int32_t *in) {
    World world;
    auto &w = world.weapon(in);
    const auto *rest = in + WLEN;
    world.now = static_cast<std::uint32_t>(rest[0]);
    std::int32_t ret = 0;
    switch (kind) {
    case 1:
        ret = w.isReady(rest[1] != 0);
        break;
    case 2: {
        auto result = point(rest + 5);
        w.shoot(rest[1] != 0, point(rest + 2), result);
        break;
    }
    case 3:
    case 4: {
        auto result = point(rest + 8);
        if (kind == 3)
            w.shootFromCar(rest[1] != 0, point(rest + 2), point(rest + 5), result);
        else
            w.snipe(rest[1] != 0, point(rest + 2), point(rest + 5), result);
        break;
    }
    case 5:
        w.shootProjectile(point(rest + 2));
        break;
    case 6:
        w.shootProjectileFromCar(point(rest + 2));
        break;
    case 7:
        w.reloadRocket();
        break;
    case 8:
        if (rest[1] == 0)
            w.playShootSound();
        else if (rest[1] == 1)
            w.playReloadSound();
        else
            w.playDrySound();
        break;
    case 9:
        switch (rest[1]) {
        case 0: w.lock(); break;
        case 1: w.unlock(); break;
        case 2: w.show(); break;
        case 3: w.hide(); break;
        case 4: ret = w.isGun(); break;
        case 5: ret = w.isProjectile(); break;
        case 6: ret = w.isDouble(); break;
        case 7: ret = w.isTwoHanded(); break;
        default: ret = w.isLocked(); break;
        }
        break;
    case 10:
        w.photo();
        ret = world.photoTaken;
        break;
    case 11:
        world.destroyWeapon(w);
        break;
    default:
        throw std::runtime_error("unknown weapon case kind");
    }
    auto extra = world.weaponState(&w);
    extra.insert(extra.begin(), static_cast<std::uint32_t>(ret));
    return world.digest(extra);
}

// ---- Weapon::Load cases (og153_oracle.run_load_case) ----------------------------------------
const char *const sceneNames[] = {"./weapon.bdae", "./pistol.bdae"};
std::uint64_t loadCase(const std::int32_t *R, const std::string &sceneName, const std::string &muzzleName,
                       std::function<void(World &, RetailWeaponState &)> after = {}) {
    World world;
    world.selves.push_back(std::make_unique<FakeSelf>());
    auto &self = *world.selves.back();
    world.weapons.push_back(std::make_unique<RetailWeaponState>(self, world, world));
    auto &w = *world.weapons.back();
    w.setFlags(0xa);
    const auto anim = [&](std::int32_t k) -> std::optional<RetailWeaponTimeline> {
        if (k == 0)
            return std::nullopt;
        return k == 1 ? world.timeline() : nullptr;
    };
    RetailWeaponNode flashMain = nullptr, flashSec = nullptr, dummyMain = nullptr, main = nullptr, dummySec = nullptr;
    if (R[15]) {
        const auto a = anim(R[16]);
        flashMain = world.node(nullptr, {}, a);
    }
    if (R[20]) {
        const auto a = anim(R[21]);
        flashSec = world.node(nullptr, {}, a);
    }
    world.flashResults = {flashMain, flashSec};
    if (R[14])
        dummyMain = world.node();
    if (R[12]) {
        const auto a = anim(R[17]);
        main = world.node(nullptr, {{2, dummyMain}}, a);
    }
    if (R[19])
        dummySec = world.node();
    if (R[18]) {
        const auto a = anim(R[22]);
        world.secondaryResult = world.node(nullptr, {{2, dummySec}}, a);
    }
    self.scene = main;
    self.flags = static_cast<std::uint32_t>(R[13]);
    self.identity = world.object(4);
    RetailWeaponRecord record;
    record.weaponType = R[0];
    record.clipSize = R[1];
    record.range = R[2];
    record.cone = R[3];
    record.damage = R[4];
    record.shootFrequency = R[5];
    record.dryShootFrequency = R[6];
    record.ammoType = R[7];
    record.doubleWeapon = R[8] != 0;
    record.twoHanded = R[9] != 0;
    record.muzzleName = muzzleName;
    w.load(sceneName, record);
    if (after)
        after(world, w);
    return world.digest(world.weaponState(&w));
}

// ---- WeaponManager sequences (og153_oracle.run_sequence) ------------------------------------
constexpr std::size_t HEADER = 9;
constexpr std::int32_t metatypeOrder[10] = {50, 8, 41, 0, 128, 155, 42, 123, 130, 11};
const std::map<std::int32_t, int> opArgs{{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 1}, {5, 0}, {6, 0}, {7, 2}, {8, 1}, {9, 1},
                                         {10, 0}, {11, 1}, {12, 1}, {13, 1}, {14, 0}, {15, 0}, {16, 1}, {17, 1}, {18, 0},
                                         {19, 0}, {20, 1}, {21, 1}, {22, 1}, {23, 2}, {24, 1}, {25, 1}, {26, 0}, {27, 2},
                                         {28, 2}, {29, 2}, {30, 2}, {31, 2}, {32, 1}, {33, 0}, {34, 1}, {35, 0}, {36, 1},
                                         {37, 0}, {38, 3}};

struct Sequence {
    World world;
    std::unique_ptr<RetailWeaponManager> manager;
    const std::int32_t *defs;

    Sequence(const std::int32_t *header, const std::int32_t *d) : defs(d) {
        manager = std::make_unique<RetailWeaponManager>(world.ammo, world, world, world);
        world.manager = manager.get();
        world.character = world.make();
        auto hand0 = world.node(), hand1 = world.node();
        world.playerNode = world.node(nullptr, {{0, hand0}, {1, hand1}});
        world.context = header[0];
        world.flags240 = static_cast<std::uint32_t>(header[1]);
        world.vehicle = static_cast<std::uint32_t>(header[2]);
        world.armor = {header[3], header[4]};
        world.player.richAsCroesus = header[5] != 0;
        world.player.weaponSwitchLocked = header[6] != 0;
        if (header[7] >= 0)
            world.playerTarget = world.object(header[7]);
        manager->unlimitedAmmo(header[8] != 0);
        world.factory = [this](std::int32_t m) -> RetailWeaponState * {
            for (int i = 0; i < 10; ++i)
                if (metatypeOrder[i] == m)
                    return &world.weapon(defs + WLEN * static_cast<std::size_t>(i));
            return nullptr;
        };
    }

    std::vector<std::uint32_t> state() {
        auto &m = *manager;
        auto &id = world.id;
        std::vector<std::uint32_t> v;
        std::vector<RetailWeaponState *> seen;
        for (std::int32_t c = 0; c < 2; ++c) {
            v.push_back(m.hasWeaponList(c));
            if (m.hasWeaponList(c))
                for (auto *w : m.weapons(c)) {
                    v.push_back(id(w));
                    if (w && std::find(seen.begin(), seen.end(), w) == seen.end())
                        seen.push_back(w);
                }
        }
        for (std::int32_t c = 0; c < 2; ++c) {
            v.push_back(m.hasAmmunition(c));
            if (m.hasAmmunition(c))
                for (auto x : world.ammo.counts()[static_cast<std::size_t>(c)])
                    v.push_back(static_cast<std::uint32_t>(x));
        }
        for (auto x : {m.current(0), m.current(1), m.previous(0), m.previous(1), m.limitedTo(0), m.limitedTo(1)})
            v.push_back(static_cast<std::uint32_t>(x));
        v.push_back(m.areAmmoUnlimited());
        v.push_back(id(m.getRHWeaponNode()));
        v.push_back(id(m.getLHWeaponNode()));
        v.push_back(id(m.playerCharacter()));
        v.push_back(static_cast<std::uint32_t>(world.player.cash));
        v.push_back(world.player.richAsCroesus);
        v.push_back(world.player.weaponSwitchLocked);
        v.push_back(static_cast<std::uint32_t>(world.context));
        for (auto *w : seen) {
            const auto s = world.weaponState(w);
            v.insert(v.end(), s.begin(), s.end());
        }
        return v;
    }

    RetailWeaponState &current() {
        auto *w = manager->getCurrentWeapon();
        if (!w)
            throw RetailWeaponError("NULL current weapon.");
        return *w;
    }

    std::uint32_t op(std::int32_t code, const std::int32_t *a) {
        auto &m = *manager;
        auto &id = world.id;
        std::int32_t ret = 0;
        switch (code) {
        case 0: m.init(); break;
        case 1: ret = static_cast<std::int32_t>(id(m.createWeapon(a[0]))); break;
        case 2: ret = m.getAmmo(a[0], a[1]); break;
        case 3: m.setAmmo(a[0], a[1], a[2]); break;
        case 4: ret = m.unlockWeapon(a[0]); break;
        case 5: m.lockAllWeapons(); break;
        case 6: m.unlockAllWeapons(); break;
        case 7: m.limitToWeapon(a[0], a[1]); break;
        case 8: ret = m.getWeaponLimitedTo(a[0]); break;
        case 9: ret = static_cast<std::int32_t>(id(m.nextWeapon(a[0]))); break;
        case 10: m.swapWeapon(); break;
        case 11: m.swapWeapon(a[0]); break;
        case 12: ret = m.isWeaponUsable(a[0]); break;
        case 13: ret = m.isWeaponUsableFromVehicle(a[0]); break;
        case 14: ret = m.getKeepWeaponsWhenBustedCost(); break;
        case 15: retailHudSwitchWeapon(m, world); break;
        case 16: retailHudSwitchWeapon(m, world, a[0]); break;
        case 17: retailPlayerSwitchWeapon(world.player, world, m, a[0] != 0); break;
        case 18: retailPlayerLockSwitchWeapon(world.player); break;
        case 19: retailPlayerUnlockSwitchWeapon(world.player); break;
        case 20: current().reload(a[0] != 0, world.ammo); break;
        case 21: {
            auto &w = current();
            Point result = vec1;
            if (a[0])
                ret = w.isReady(false);
            if (ret || !a[0])
                w.shoot(false, vec0, result);
            break;
        }
        case 33: current().shootProjectile(vec1); break;
        case 22: world.context = a[0]; break;
        case 23:
            world.flags240 = static_cast<std::uint32_t>(a[0]);
            world.vehicle = static_cast<std::uint32_t>(a[1]);
            break;
        case 24: m.unlimitedAmmo(a[0] != 0); break;
        case 25: m.addWeapon(&world.weapon(defs + WLEN * static_cast<std::size_t>(a[0]))); break;
        case 26: ret = static_cast<std::int32_t>(id(m.getCurrentWeapon())); break;
        case 27: ret = static_cast<std::int32_t>(id(m.getWeaponInList(a[0], a[1]))); break;
        case 28: m.setLHWeapon(m.getWeaponInList(a[0], a[1])); break;
        case 29: m.setRHWeapon(m.getWeaponInList(a[0], a[1])); break;
        case 30: world.armor.at(static_cast<std::size_t>(a[0])) = a[1]; break;
        case 31: {
            auto *w = m.getWeaponInList(a[0], a[1]);
            if (!w)
                throw RetailWeaponError("NULL weapon.");
            w->reloadRocket();
            break;
        }
        case 32:
            retailPlayerRichAsCroesus(world.player, a[0] != 0);
            ret = retailPlayerIsRichAsCroesus(world.player);
            break;
        case 34: world.now += static_cast<std::uint32_t>(a[0]); break;
        case 35: m.clean(); break;
        case 36: retailPlayerSetCash(world.player, a[0]); break;
        case 37: m.setPlayer(world.character); break;
        case 38: {
            auto *w = m.getWeaponInList(a[0], -1);
            if (!w)
                throw RetailWeaponError("NULL weapon.");
            w->setClip(a[1]);
            w->setClipSize(a[2]);
            break;
        }
        default: throw std::runtime_error("unknown manager op");
        }
        return static_cast<std::uint32_t>(ret);
    }
};

std::uint64_t sequenceCase(const std::int32_t *in, std::size_t length) {
    Sequence s(in, in + HEADER);
    std::vector<std::uint32_t> out;
    std::size_t i = HEADER + WLEN * 10;
    while (i < length) {
        const auto code = in[i];
        const auto n = static_cast<std::size_t>(opArgs.at(code));
        const auto ret = s.op(code, in + i + 1);
        i += 1 + n;
        out.push_back(0xabcd0000u | static_cast<std::uint32_t>(code));
        out.push_back(ret);
        const auto st = s.state();
        out.insert(out.end(), st.begin(), st.end());
    }
    return s.world.digest(out);
}

std::uint64_t loadSynthetic(const std::int32_t *R) {
    return loadCase(R, sceneNames[R[10]], R[11] ? "./flash.bdae" : "");
}

// ---- SaveGame weapon blocks (family 3, og153_save.py) ----------------------------------------
constexpr std::size_t SLEN = 13 + 14 + 80;
struct SaveWorld {
    World world;
    std::unique_ptr<RetailWeaponManager> manager;
    std::vector<std::array<std::int32_t, WLEN>> defs;
    explicit SaveWorld(const std::int32_t *S) {
        world.context = S[1];
        manager = std::make_unique<RetailWeaponManager>(world.ammo, world, world, world);
        world.manager = manager.get();
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 10; ++i) {
                const auto *w = S + 27 + 40 * c + 4 * i;
                defs.push_back({i, w[2], w[1], 64, 68, 72, 4, 2, w[3], 0, 0, 0, 0, 0, 0, 0, 0, w[0], 0, 0, 4});
            }
        std::size_t next = 0;
        world.factory = [this, next](std::int32_t) mutable { return &world.weapon(defs.at(next++).data()); };
        const auto context = world.context;
        world.context = 0;
        manager->init();
        world.context = context;
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < 10; ++i) {
                const auto *w = S + 27 + 40 * c + 4 * i;
                auto *weapon = manager->getWeaponInList(i, c);
                weapon->setLocked(w[0] != 0);
                weapon->setClip(w[1]);
                weapon->setClipSize(w[2]);
            }
            for (int t = 0; t < 7; ++t)
                world.ammo.counts()[static_cast<std::size_t>(c)][static_cast<std::size_t>(t)] = S[13 + 7 * c + t];
            manager->setCurrent(c, S[9 + c]);
            manager->setPrevious(c, S[11 + c]);
            manager->limitToWeapon(S[3 + c], c);
        }
        manager->unlimitedAmmo(S[2] != 0);
        world.trace.clear();
    }
    std::vector<std::uint32_t> readout() {
        std::vector<std::uint32_t> v;
        for (int c = 0; c < 2; ++c) {
            for (auto *w : manager->weapons(c)) {
                v.push_back(w->isLocked());
                v.push_back(static_cast<std::uint32_t>(w->clip()));
                v.push_back(static_cast<std::uint32_t>(w->clipSize()));
            }
            for (auto x : world.ammo.counts()[static_cast<std::size_t>(c)])
                v.push_back(static_cast<std::uint32_t>(x));
        }
        auto &m = *manager;
        for (auto x : {m.current(0), m.current(1), m.previous(0), m.previous(1), m.limitedTo(0), m.limitedTo(1),
                       world.context})
            v.push_back(static_cast<std::uint32_t>(x));
        return v;
    }
};
struct SaveSource final : RetailWeaponSaveSource {
    const std::int32_t *S;
    SaveSource(RetailWeaponManager &m, const std::int32_t *s) : RetailWeaponSaveSource(m), S(s) {}
    bool gameLoaded() override { return S[0] != 0; }
    int32_t scriptCount() override { return 0; }
    std::optional<int32_t> savedScript(int32_t) override { return std::nullopt; }
    int32_t cash() override { return S[5]; }
    int32_t contextArmor(int32_t c) override { return S[6 + c]; }
    SavePosition position() override { return {0, 0, 0}; }
    bool flag(RetailSaveFlag) override { return false; }
    int32_t statCount() override { return 0; }
    int32_t stat(int32_t) override { return 0; }
    int32_t achievementCount() override { return 0; }
    bool achievementCompleted(int32_t) override { return false; }
    int32_t context() override { return S[1]; }
    uint8_t playerFlag383() override { return static_cast<uint8_t>(S[8]); }
};
struct SaveTarget final : RetailWeaponSaveTarget {
    const std::int32_t *S;
    World &world;
    SaveTarget(RetailWeaponManager &m, World &w, const std::int32_t *s) : RetailWeaponSaveTarget(m), S(s), world(w) {}
    bool gameLoaded() override { return S[0] != 0; }
    void resetGame() override {}
    bool findScript(int32_t) override { throw std::logic_error("no script blocks expected"); }
    void completeScript(int32_t, int32_t) override {}
    void setCash(int32_t) override {}
    void respawnAt(const SavePosition &) override {}
    void setFlag(RetailSaveFlag, bool) override {}
    int32_t statCount() override { return 0; }
    void setStat(int32_t, int32_t) override {}
    void completeAchievement(int32_t) override {}
    void switchContext(int32_t c) override {
        if (c == 0 || c == 1)
            world.context = c;
    }
    void setPlayerFlag383() override {}
    void setActiveContextArmor(int32_t) override {}
    bool hasNewCompletedAchievements() override { return false; }
    void popCompletedAchievement() override {}
};
std::uint64_t saveCase(std::int32_t kind, const std::int32_t *in) {
    if (kind == 0) {
        SaveWorld w(in);
        SaveSource source(*w.manager, in);
        const auto bytes = retailSampleAndSave(source);
        std::vector<std::uint32_t> flat{static_cast<std::uint32_t>(bytes ? bytes->size() : 0)};
        if (bytes)
            flat.insert(flat.end(), bytes->begin(), bytes->end());
        return fnv64(flat);
    }
    const auto size = static_cast<std::size_t>(in[0]);
    SaveBytes file(size);
    for (std::size_t i = 0; i < size; ++i)
        file[i] = static_cast<std::uint8_t>(in[1 + i]);
    const auto *P = in + 1 + size;
    SaveWorld w(P);
    SaveTarget target(*w.manager, w.world, P);
    const auto result = retailLoadAndApply(file, target);
    std::vector<std::uint32_t> flat{std::uint32_t{result}};
    for (const auto &t : w.world.trace) {
        flat.push_back(static_cast<std::uint32_t>(t.size()));
        flat.insert(flat.end(), t.begin(), t.end());
    }
    flat.push_back(0xfeedfaceu);
    const auto r = w.readout();
    flat.insert(flat.end(), r.begin(), r.end());
    return fnv64(flat);
}
struct Counts {
    std::map<int, int> passed, refused, failed;
};

void originalCases(Counts &counts) {
    const char *only = std::getenv("OG153_CASE");
    for (const auto &c : originalCasesTable) {
        if (only && std::atoi(only) != &c - originalCasesTable)
            continue;
        const auto *in = originalInputs + c.offset;
        std::uint64_t got = 0;
        bool threw = false;
        try {
            switch (c.family) {
            case 0: got = weaponCase(c.kind, in); break;
            case 1: got = loadSynthetic(in); break;
            case 2: got = sequenceCase(in, c.length); break;
            case 3: got = saveCase(c.kind, in); break;
            default: continue; // save and retail families run elsewhere
            }
        } catch (const std::exception &) {
            threw = true;
        }
        const auto index = &c - originalCasesTable;
        if (c.refused ? threw : (!threw && got == c.digest)) {
            ++(c.refused ? counts.refused : counts.passed)[c.family];
        } else {
            if (counts.failed[c.family]++ < 5)
                std::cerr << "case " << index << " family " << c.family << " kind " << c.kind
                          << (c.refused ? " original refused, native accepted"
                                        : threw ? " native refused" : " differs") << '\n';
        }
    }
    for (const auto &[family, n] : counts.failed)
        std::cerr << "family " << family << ": " << n << " failed, " << counts.passed[family] << " passed\n";
    for (const auto &[family, n] : counts.failed)
        require(n == 0, std::to_string(n) + " original cases of family " + std::to_string(family) +
                            " differ from the native replay.");
}

// ---- Retail creation (family 4): the real GameObjectManager over the retail catalogue ---------
std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "weapon-object.bdae";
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
struct PoolTimer final : RetailScenePoolTimer {
    std::uint32_t now = 1000;
    std::uint32_t getRealTime() override { return now += 10; }
};
struct LevelHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { throw std::logic_error("No Player during weapon creation."); }
    RetailLevelObjectLock &lock() override { throw std::logic_error("No Lock during weapon creation."); }
    void removeChild(RetailActorScene &, RetailActorScene &) override { throw std::logic_error("No highlight."); }
};
struct SceneFactory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    std::function<void(RetailActorScene *)> onScene;
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        auto s = std::make_shared<RetailActorScene>(source);
        if (onScene)
            onScene(s.get());
        return s;
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &a, const std::string &) override {
        return constructScene(a);
    }
};
class PlainObject final : public RetailLevelObject {
  public:
    using RetailLevelObject::RetailLevelObject;
};
struct Creators final : RetailGameObjectFactory {
    SceneFactory &factory;
    World &host;
    RetailWeaponObjects *objects = nullptr;
    std::optional<RetailWeaponRecord> captured;
    Creators(SceneFactory &f, World &h) : factory(f), host(h) {}
    [[noreturn]] static void other() { throw std::logic_error("Not a weapon metatype."); }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &w, RetailWeaponRecord r) override {
        captured = r;
        return retailCreateWeaponObject(w, std::move(r), factory, host, *objects);
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &, RetailNpcRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &, RetailCheckpointRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &, RetailCheckpointRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &, RetailMarkerRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &w, RetailRocketRecord r) override {
        auto object = std::make_shared<PlainObject>(w);
        object->load(std::move(r.basic), factory);
        return object;
    }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &, RetailPathRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &, RetailItemRecord) override { other(); }
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord) override { other(); }
};
struct GomWorld {
    RetailActorGraph graph;
    PoolTimer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    SceneFactory factory;
    LevelHosts hosts;
    Creators creators;
    RetailGameObjectManager manager;
    RetailWeaponGameObjects objects{manager};
    GomWorld(const CityMetatypeCatalog &metatypes, World &host)
        : creators(factory, host),
          manager({tables, metatypes, pools, graph, hosts, hosts, factory, creators, }) {
        tables.setup();
        creators.objects = &objects;
    }
};

struct RetailRun {
    std::uint64_t digest = 0;
    RetailWeaponRecord record;
    bool scene = false;
    std::uint32_t flags4 = 0;
};
// Family 4 inputs: type, metatype index, R[23], fnv32(scene name), fnv32(muzzle name).
RetailRun retailCreate(const CityMetatypeCatalog &metatypes, std::int32_t type, const std::int32_t *R) {
    World world;
    GomWorld gom(metatypes, world);
    RetailWeaponManager manager(world.ammo, gom.objects, world, world);
    const auto tl = [&](bool make) -> std::optional<RetailWeaponTimeline> {
        if (!make)
            return std::nullopt;
        return world.timeline();
    };
    // og153_oracle.run_load_case creation order. Animator kinds 0/1/2 as there.
    const auto anim = [&](std::int32_t present, std::int32_t k) -> std::optional<RetailWeaponTimeline> {
        if (!present || k == 0)
            return std::nullopt;
        return k == 1 ? tl(true) : std::optional<RetailWeaponTimeline>(nullptr);
    };
    RetailWeaponNode flashMain = nullptr, flashSec = nullptr, dummyMain = nullptr, dummySec = nullptr;
    if (R[15]) {
        const auto a = anim(1, R[16]);
        flashMain = world.node(nullptr, {}, a);
    }
    if (R[20]) {
        const auto a = anim(1, R[21]);
        flashSec = world.node(nullptr, {}, a);
    }
    world.flashResults = {flashMain, flashSec};
    if (R[14])
        dummyMain = world.node();
    const auto mainAnimators = anim(R[12], R[17]);
    if (R[19])
        dummySec = world.node();
    if (R[18]) {
        const auto a = anim(1, R[22]);
        world.secondaryResult = world.node(nullptr, {{2, dummySec}}, a);
    }
    gom.factory.onScene = [&](RetailActorScene *scene) {
        world.nodes[scene] = {nullptr, {{2, dummyMain}}, mainAnimators, {}};
    };
    const auto before = gom.manager.lists().typeCount(4);
    auto *weapon = manager.createWeapon(type);
    require(weapon && gom.creators.captured, "Retail weapon creation produced no Weapon.");
    auto *object = dynamic_cast<RetailWeaponObject *>(weapon->self().levelObject());
    require(object && object->name() == nullptr, "Weapon::Load releases the object name.");
    require(gom.manager.lists().typeCount(4) == before + 1, "createWeapon adds one object of category 4.");
    RetailRun run;
    run.record = *gom.creators.captured;
    run.scene = object->sceneNode() != nullptr;
    run.flags4 = object->flags();
    require(object->combat().weaponType() == weapon->weaponType(), "Combat view over the same weapon.");
    run.digest = world.digest(world.weaponState(weapon));
    return run;
}

// OG-665: runs this program again with `argument` and returns its exit code and what it wrote to stderr. The child ends in
// retailTeardownAbort, whose abort() must neither show the CRT's dialog nor start a crash report.
std::pair<int, std::string> teardownChild(const std::string &program, const std::string &argument) {
    std::fflush(nullptr);
    std::FILE *pipe = _popen(("\"\"" + program + "\" " + argument + " 2>&1\"").c_str(), "r");
    if (!pipe)
        throw std::runtime_error("The teardown child process did not start.");
    std::string text;
    char buffer[256];
    while (std::fgets(buffer, sizeof buffer, pipe))
        text += buffer;
    return {_pclose(pipe), text};
}

// OG-665: every weapon the manager creates has the first oracle case's record.
void anyWeapons(World &world) {
    const std::int32_t *defs = originalInputs;
    for (const auto &c : originalCasesTable)
        if (c.family == 2) {
            defs = originalInputs + c.offset + HEADER;
            break;
        }
    world.factory = [&world, defs](std::int32_t) { return &world.weapon(defs); };
}

// OG-665: ~WeaponManager 0x331265 (clean 0x3311e9) and ~Weapon 0x3304f1 where a callee fails. clean() throws the error to
// its caller; a destructor ends the process with the error's text (`argument`: the second run of this program).
[[noreturn]] void teardownChildRun(const std::string &argument) {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    World world;
    if (argument == "--manager-teardown") {
        auto manager = std::make_unique<RetailWeaponManager>(world.ammo, world, world, world);
        anyWeapons(world);
        manager->init();
        world.deleteFails = true;
        manager.reset();
    } else {
        const CityMetatypeCatalog none;
        GomWorld gom(none, world);
        auto weapon = std::make_unique<RetailWeaponObject>(gom.manager.world(), world, gom.objects);
        weapon->state().nodes().muzzle = world.node();
        world.removeFails = true;
        weapon.reset();
    }
    std::exit(0); // not reached: the destructor reports the error
}
void teardownFailures(const std::string &program) {
    const auto reported = [&](const char *argument, const char *where, const char *what) {
        const auto [code, text] = teardownChild(program, argument);
        require(code == 3 && text.find(std::string("teardown failure in ") + where) != std::string::npos &&
                    text.find(what) != std::string::npos,
                std::string(where) + " hides or loses its error: exit " + std::to_string(code) + ", " + text);
    };
    reported("--manager-teardown", "WeaponManager D2 0x331265", "the weapon has another owner");
    reported("--weapon-teardown", "Weapon D2 0x3304f1", "the muzzle flash has no owner");
    World world;
    const CityMetatypeCatalog none;
    GomWorld gom(none, world);
    {
        RetailWeaponObject weapon(gom.manager.world(), world, gom.objects);
        weapon.state().nodes().muzzle = world.node();
        weapon.state().release();
        weapon.state().release();
        require(world.trace.size() == 1, "~Weapon releases its nodes once");
    }
    require(world.trace.size() == 1, "the destructor of a released Weapon does not release it again");
    // WeaponManager::clean fails on one Weapon's node; its error unwinds through ~RetailWeaponManager, whose own clean
    // deletes every Weapon without failing on that one again (the process would end with another error's text).
    std::string error;
    try {
        RetailWeaponManager manager(world.ammo, world, world, world);
        anyWeapons(world);
        manager.init();
        manager.getWeaponInList(3, 0)->nodes().muzzle = world.node();
        world.removeFails = true;
        manager.clean();
    } catch (const RetailWeaponError &e) {
        error = e.what();
    }
    require(error == "the muzzle flash has no owner", "the first error leaves through ~WeaponManager: " + error);
    require(std::count_if(world.trace.begin(), world.trace.end(), [](const auto &t) { return t[0] == DELETE; }) == 20,
            "every Weapon of both contexts is deleted once");
    std::cout << "WeaponManager / Weapon destructors: one release, errors reported\n";
}
// RetailWeaponGameObjects::destroyWeapon (WeaponManager::clean's `delete weapon`) over the real GameObjectManager: the
// failing node release reaches the caller as an exception, before the manager destroys the object.
void destroyWeaponFailure(const CityMetatypeCatalog &metatypes) {
    World world;
    GomWorld gom(metatypes, world);
    world.flashResults = {nullptr, nullptr};
    gom.factory.onScene = [&](RetailActorScene *scene) { world.nodes[scene] = {}; };
    auto *weapon = gom.objects.createWeapon(metatypeOrder[1]);
    weapon->nodes().muzzle = world.node();
    world.removeFails = true;
    std::string error;
    try {
        gom.objects.destroyWeapon(*weapon);
    } catch (const RetailWeaponError &e) {
        error = e.what();
    }
    require(error == "the muzzle flash has no owner", "WeaponManager::clean's delete reports the failing release: " + error);
}

void dumpRecords(const char *directory, const char *out) {
    ResourceFileSystem files(directory);
    const auto metatypes = loadCityMetatypeCatalog(files);
    std::ofstream file(out);
    std::int32_t R[23] = {};
    R[18] = 1; // a second gun node for double weapons
    for (std::int32_t type = 0; type < 10; ++type) {
        const auto run = retailCreate(metatypes, type, R);
        const auto &r = run.record;
        file << type << ' ' << metatypeOrder[type] << ' ' << r.weaponType << ' ' << r.clipSize << ' ' << r.range << ' '
             << r.cone << ' ' << r.damage << ' ' << r.shootFrequency << ' ' << r.dryShootFrequency << ' ' << r.ammoType
             << ' ' << r.doubleWeapon << ' ' << r.twoHanded << ' ' << run.scene << ' ' << run.flags4;
        for (const auto *s : {&r.basic.model, &r.muzzleName}) {
            file << " s:";
            for (unsigned char c : *s)
                file << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
        }
        file << '\n';
    }
}

int retailCases(const char *directory) {
    ResourceFileSystem files(directory);
    const auto metatypes = loadCityMetatypeCatalog(files);
    int n = 0;
    for (const auto &c : originalCasesTable) {
        if (c.family != 4)
            continue;
        const auto *in = originalInputs + c.offset;
        const auto run = retailCreate(metatypes, in[0], in + 2);
        const auto *R = in + 2;
        const auto &r = run.record;
        const std::int32_t decoded[] = {r.weaponType, r.clipSize, r.range, r.cone, r.damage, r.shootFrequency,
                                        r.dryShootFrequency, r.ammoType, r.doubleWeapon, r.twoHanded};
        for (int i = 0; i < 10; ++i)
            require(decoded[i] == R[i], "Retail weapon record differs from the oracle input.");
        require(R[11] == static_cast<std::int32_t>(!r.muzzleName.empty()) &&
                    R[12] == static_cast<std::int32_t>(run.scene) && static_cast<std::uint32_t>(R[13]) == run.flags4 &&
                    static_cast<std::uint32_t>(in[25]) == fnv32(r.basic.model) &&
                    static_cast<std::uint32_t>(in[26]) == fnv32(r.muzzleName),
                "Retail weapon object differs from the oracle input.");
        require(run.digest == c.digest, "Retail weapon type " + std::to_string(in[0]) +
                                            " creation differs from the original Weapon::Load.");
        ++n;
    }
    require(n > 0, "No retail creation cases.");
    return n;
}} // namespace

int main(int argc, char **argv) {
    try {
        if (argc > 3 && std::string(argv[1]) == "--dump-records") {
            dumpRecords(argv[2], argv[3]);
            return 0;
        }
        if (argc > 1 && (std::string(argv[1]) == "--manager-teardown" || std::string(argv[1]) == "--weapon-teardown"))
            teardownChildRun(argv[1]);
        teardownFailures(argv[0]);
        Counts counts;
        originalCases(counts);
        for (const auto &[family, n] : counts.passed)
            std::cout << "family " << family << ": " << n << " original cases matched, "
                      << counts.refused[family] << " refusals matched\n";
        if (argc > 2 && std::string(argv[1]) == "--assets") {
            ResourceFileSystem files(argv[2]);
            destroyWeaponFailure(loadCityMetatypeCatalog(files));
            std::cout << retailCases(argv[2]) << " retail weapon creations matched the original Weapon::Load.\n";
        }
        std::cout << "Original Weapon/WeaponManager checks passed.\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
