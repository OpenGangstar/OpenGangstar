// OG-116 original GameObjectManager loading. Synthetic checks always run.
// With `<extracted retail dir> <og116_original.trace>` the native manager loads
// every retail level object file (Load and LoadSpawnPoints) and every valid
// metatype payload, and its trace is compared line by line with the original
// ARM execution captured by port/build/reviews/OG-116/og116_gom.py.
// `--dump <dir> <out>` writes the native trace instead.
#include "retail_game_object_manager.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_scene.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<unsigned char>;
using Lines = std::vector<std::string>;

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> bool rejected(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

std::string hex(const std::string &value) {
    static const char digits[] = "0123456789abcdef";
    std::string out = "s:";
    for (unsigned char c : value) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}
std::string hexName(const char *value) { return value ? hex(value) : "null"; }
std::string bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, 4);
    char text[16];
    std::snprintf(text, sizeof text, "%08x", word);
    return text;
}
std::string hexWord(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%x", value);
    return text;
}

std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "game-object.bdae";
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

// Pool construction is entered through extend, which reads the device timer
// first; plain Load constructions are logged, pool fills are not.
struct Timer final : RetailScenePoolTimer {
    bool *inPool;
    std::uint32_t now = 1000;
    explicit Timer(bool *p) : inPool(p) {}
    std::uint32_t getRealTime() override {
        *inPool = true;
        return now += 10;
    }
};

struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    Lines *trace;
    bool *inPool;
    Factory(Lines *t, bool *p) : trace(t), inPool(p) {}
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        if (!*inPool)
            trace->push_back("scene " + hex(name));
        return std::make_shared<RetailActorScene>(source);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &scene, const std::string &node) override {
        trace->push_back("node " + hex(scene) + " " + hex(node));
        return std::make_shared<RetailActorScene>(source);
    }
};

struct Hosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { throw std::logic_error("No Player during loading."); }
    RetailLevelObjectLock &lock() override { throw std::logic_error("No Lock during loading."); }
    void removeChild(RetailActorScene &, RetailActorScene &) override {
        throw std::logic_error("No highlight edge during loading.");
    }
};

// Captured derived object: the genuine base LevelObject plus its kind. Its
// creator runs only the base Load that every derived Load begins with; the
// unported derived tail is not executed (the original probe captures it too).
class CapturedObject : public RetailLevelObject {
  public:
    CapturedObject(RetailLevelObjectWorld &w, Lines *t, int n, std::string k)
        : RetailLevelObject(w), trace(t), ordinal(n), kind(std::move(k)) {}
    void warmUp() override {
        trace->push_back("warm " + std::to_string(ordinal));
        warmMetatype = cachedMetatype();
    }
    Lines *trace;
    int ordinal;
    std::string kind;
    int warmMetatype = -1;
};

// Camera is the FIRST base, as in the original (LevelObject base at +28).
struct CameraPart {
    virtual ~CameraPart() = default;
    std::array<float, 7> camera{};
};
class CapturedSceneCamera final : public CameraPart, public CapturedObject {
  public:
    using CapturedObject::CapturedObject;
};

std::string basicTokens(const CityGameObjectBasic &b) {
    std::ostringstream out;
    out << b.objectType << ' ' << hex(b.name) << ' ' << hexWord(static_cast<std::uint32_t>(b.objectFields[0]))
        << ' ' << b.objectFields[1] << ' ' << b.objectFields[2] << ' ' << b.objectFields[3] << ' ' << hex(b.model)
        << ' ' << hex(b.node) << ' ' << b.poolSize;
    for (float v : b.position)
        out << ' ' << bits(v);
    for (float v : b.rotation)
        out << ' ' << bits(v);
    for (float v : b.scale)
        out << ' ' << bits(v);
    return out.str();
}

struct Tail {
    std::ostringstream out;
    Tail &i(std::int32_t v) {
        out << ' ' << v;
        return *this;
    }
    Tail &s(const std::string &v) {
        out << ' ' << hex(v);
        return *this;
    }
    Tail &f(float v) {
        out << ' ' << bits(v);
        return *this;
    }
    Tail &b(bool v) {
        out << ' ' << (v ? 1 : 0);
        return *this;
    }
};

struct Creators final : RetailGameObjectFactory {
    Lines *trace;
    Factory &factory;
    bool *inPool;
    int next = 0;
    std::vector<RetailLevelObject *> byOrdinal; // Raw identities; the manager owns.
    std::vector<std::string> kinds;
    std::vector<std::string> spawnNames; // SpawnPoint side-effect owner stand-in.
    Creators(Lines *t, Factory &f, bool *p) : trace(t), factory(f), inPool(p) {}

    int begin(const std::string &kind, std::int32_t tag, const CityGameObjectBasic &basic, Tail &tail) {
        const int n = next++;
        trace->push_back("create " + std::to_string(n) + " " + kind + " tag=" + std::to_string(tag));
        trace->push_back("data " + std::to_string(n) + " " + kind + " " + basicTokens(basic) + " |" + tail.out.str());
        return n;
    }
    template <class Object>
    std::shared_ptr<RetailLevelObject> make(RetailLevelObjectWorld &world, const std::string &kind,
                                            std::int32_t tag, CityGameObjectBasic basic, Tail &tail) {
        const int n = begin(kind, tag, basic, tail);
        auto object = std::make_shared<Object>(world, trace, n, kind);
        *inPool = false;
        object->load(std::move(basic), factory); // Base LevelObject::Load0x316fed.
        *inPool = false;
        byOrdinal.push_back(object.get());
        kinds.push_back(kind);
        return object;
    }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &w, RetailVehicleRecord r) override {
        Tail t;
        t.i(r.unknown72).i(r.unknown76).i(r.unknown80).s(r.unknown84).i(r.unknown88).i(r.unknown92).i(r.unknown96)
            .i(r.unknown100).i(r.unknown104).s(r.unknown108).f(r.unknown112).s(r.unknown116).f(r.unknown120)
            .i(r.unknown124).i(r.unknown128).s(r.unknown132);
        for (auto v : r.unknown136)
            t.i(v);
        t.s(r.unknown172).i(r.unknown176);
        for (auto v : r.unknown180)
            t.f(v);
        for (auto v : r.unknown212)
            t.i(v);
        return make<CapturedObject>(w, "Vehicle", 3, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &w, RetailWeaponRecord r) override {
        Tail t;
        t.i(r.ammoType).i(r.clipSize).i(r.cone).i(r.damage).i(r.dryShootFrequency).s(r.muzzleName).b(r.doubleWeapon)
            .b(r.twoHanded).i(r.range).i(r.shootFrequency).i(r.weaponType);
        return make<CapturedObject>(w, "Weapon", 4, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &w, RetailNpcRecord r) override {
        Tail t;
        for (auto v : r.unknown72)
            t.i(v);
        return make<CapturedObject>(w, "NPC", 5, std::move(r.basic), t);
    }
    static void checkpointTail(Tail &t, const RetailCheckpointRecord &r) {
        t.i(r.marker.unknown72).i(r.marker.unknown76).i(r.unknown80).i(r.unknown84).i(r.unknown88).b(r.unknown92);
    }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        Tail t;
        checkpointTail(t, r);
        return make<CapturedObject>(w, "Checkpoint", 6, std::move(r.marker.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &w, RetailCheckpointRecord r) override {
        Tail t;
        checkpointTail(t, r);
        return make<CapturedObject>(w, "Shop", 13, std::move(r.marker.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &w,
                                                         RetailSceneCameraRecord r) override {
        Tail t;
        t.b(r.unknown72).f(r.unknown76).f(r.unknown80).f(r.unknown84);
        for (auto v : r.unknown88)
            t.i(v);
        return make<CapturedSceneCamera>(w, "SceneCamera", 7, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &w, RetailMarkerRecord r) override {
        Tail t;
        t.i(r.unknown72).i(r.unknown76);
        return make<CapturedObject>(w, "Transformation", 10, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &w, RetailRocketRecord r) override {
        Tail t;
        for (auto v : r.unknown72)
            t.i(v);
        return make<CapturedObject>(w, "Rocket", 12, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &w, RetailPathRecord r) override {
        Tail t;
        t.i(static_cast<std::int32_t>(r.values.size()));
        for (auto v : r.values)
            t.i(v);
        return make<CapturedObject>(w, "Path", 14, std::move(r.basic), t);
    }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &w, RetailItemRecord r) override {
        Tail t;
        t.i(r.marker.unknown72).i(r.marker.unknown76).i(r.unknown80).i(r.unknown84).i(r.unknown88);
        return make<CapturedObject>(w, "Item", 15, std::move(r.marker.basic), t);
    }
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord r) override {
        Tail t;
        t.i(r.unknown72).i(static_cast<std::int32_t>(r.values.size()));
        for (auto v : r.values)
            t.i(v);
        t.i(r.unknown84).i(r.unknown88);
        begin("SpawnPoint", 9, r.basic, t);
        byOrdinal.push_back(nullptr);
        kinds.push_back("SpawnPoint");
        spawnNames.push_back(r.basic.name);
    }
};

struct World {
    Lines trace;
    bool inPool = false;
    RetailActorGraph graph;
    Timer timer{&inPool};
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    const CityMetatypeCatalog &metatypes;
    Factory factory{&trace, &inPool};
    Hosts hosts;
    Creators creators{&trace, factory, &inPool};
    RetailGameObjectManager manager{{tables, metatypes, pools, graph, hosts, hosts, factory, creators}};
    explicit World(const CityMetatypeCatalog &m) : metatypes(m) { tables.setup(); }

    // Ordinal of an object the manager itself constructed (basic LevelObject).
    int identify(RetailLevelObject &object) {
        if (auto *captured = dynamic_cast<CapturedObject *>(&object))
            return captured->ordinal;
        const auto found = std::find(creators.byOrdinal.begin(), creators.byOrdinal.end(), &object);
        if (found != creators.byOrdinal.end())
            return static_cast<int>(found - creators.byOrdinal.begin());
        creators.byOrdinal.push_back(&object);
        creators.kinds.push_back("LevelObject");
        return creators.next++;
    }
    std::string objectLine(int n) {
        auto *object = creators.byOrdinal[static_cast<std::size_t>(n)];
        return "object " + std::to_string(n) + " " + creators.kinds[static_cast<std::size_t>(n)] +
               " name=" + hexName(object->name()) + " flags=" + hexWord(object->flags()) +
               " sel=" + std::to_string(object->listSelector()) +
               " meta=" + std::to_string(object->cachedMetatype());
    }
    void final() {
        for (std::size_t n = 0; n < creators.byOrdinal.size(); ++n)
            if (creators.byOrdinal[n])
                trace.push_back(objectLine(static_cast<int>(n)));
        for (int sel = 0; sel < 3; ++sel) {
            std::string line = "list" + std::to_string(sel);
            for (auto *e = manager.lists().first(sel); e; e = e->next())
                line += " " + std::to_string(identify(dynamic_cast<RetailLevelObject &>(*e)));
            trace.push_back(line);
        }
        std::string counts = "counts";
        for (int i = 0; i < 17; ++i)
            counts += " " + std::to_string(manager.lists().typeCount(i));
        trace.push_back(counts);
        for (int i = 0; i < 256; ++i) {
            const auto c = tables.category[static_cast<std::size_t>(i)];
            const auto p = tables.poolId[static_cast<std::size_t>(i)];
            const auto m = tables.minimum[static_cast<std::size_t>(i)];
            if (c != -1 || p != 255 || m != 0)
                trace.push_back("table " + std::to_string(i) + " cat=" + std::to_string(c) + " pool=" +
                                std::to_string(p) + " min=" + std::to_string(m));
        }
        for (std::size_t i = 0; i < pools.poolCount(); ++i)
            trace.push_back("poolsummary " + std::to_string(i) + " " + hex(pools.pool(i).name()) +
                            " min=" + std::to_string(pools.pool(i).minimum()));
    }
};

Bytes readFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "Cannot read " + path.string());
    return Bytes((std::istreambuf_iterator<char>(file)), {});
}

// Consumption pass: the original Load/LoadSpawnPoints framing driven around
// the public loadGameObject on a separate manager, recording each record's
// typed-read end (Tell after LoadGameObject) against its frame end.
Lines consumption(const CityMetatypeCatalog &metatypes, const std::string &name, const Bytes &bytes, bool spawn) {
    World world(metatypes);
    CityDataStream stream(name, bytes);
    Lines out;
    const auto count = stream.readInt();
    for (std::int32_t i = 0; i < count; ++i) {
        const auto size = stream.readInt();
        const auto end = static_cast<std::int64_t>(stream.tell()) + size;
        const auto peek = stream.peek4();
        std::string after = "skip";
        if ((peek == 9) == spawn) {
            world.manager.loadGameObject(stream);
            after = std::to_string(stream.tell());
        }
        out.push_back("rec " + std::to_string(i) + " size=" + std::to_string(size) + " peek=" +
                      std::to_string(peek) + " after=" + after + " end=" + std::to_string(end));
        if (static_cast<std::int64_t>(stream.tell()) != end)
            stream.seek(end);
    }
    return out;
}

Lines nativeTrace(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    const auto metatypes = loadCityMetatypeCatalog(files);
    std::vector<std::string> names;
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        if (name.size() > 14 && name.compare(name.size() - 14, 14, "_gameplay.gmap") == 0)
            names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    require(names.size() == 10, "All ten retail level object files present");
    Lines out;
    for (const bool spawn : {false, true}) {
        for (const auto &name : names) {
            const auto bytes = readFile(directory / name);
            World world(metatypes);
            world.trace.push_back(std::string("level ") + (spawn ? "spawn " : "load ") + hex(name));
            world.trace.push_back("resstream " + hex(name) + " " + std::to_string(bytes.size()));
            if (spawn)
                world.manager.loadSpawnPoints(name, bytes);
            else
                world.manager.load(name, bytes);
            world.final();
            const auto recs = consumption(metatypes, name, bytes, spawn);
            out.insert(out.end(), world.trace.begin(), world.trace.end());
            out.insert(out.end(), recs.begin(), recs.end());
        }
    }
    World world(metatypes);
    world.trace.push_back("level metatypes " + hex("metatypes.gmap"));
    for (std::size_t index = 0; index < metatypes.records.size(); ++index) {
        const auto tag = metatypes.records[index].type;
        if (tag == -1) {
            // Invalid slots (retail 52, 53, 127) are truncated or carry an
            // invalid length; the original basic-fallback read was not executed.
            require(rejected([&] { world.manager.createGameObjectFromMetatype(static_cast<std::int32_t>(index)); }),
                    "Invalid metatype slot payload rejects");
            continue;
        }
        const auto i = std::to_string(index);
        world.trace.push_back("wrapper " + i + " tag=" + std::to_string(tag));
        world.inPool = false;
        RetailLevelObject *object = nullptr;
        bool spawnRejected = false;
        try {
            object = &world.manager.createGameObjectFromMetatype(static_cast<std::int32_t>(index));
        } catch (const std::runtime_error &) {
            spawnRejected = tag == 9;
            if (!spawnRejected)
                throw;
        }
        world.inPool = false;
        if (spawnRejected) {
            world.trace.push_back("result " + i + " null");
            continue;
        }
        const int n = world.identify(*object);
        if (auto *captured = dynamic_cast<CapturedObject *>(object))
            require(captured->warmMetatype != static_cast<int>(index) || object->cachedMetatype() == index,
                    "WarmUp ran before the byte36 overwrite");
        world.trace.push_back("result " + i + " " + std::to_string(n) + " meta=" +
                              std::to_string(object->cachedMetatype()));
        world.trace.push_back(world.objectLine(n));
    }
    world.final();
    out.insert(out.end(), world.trace.begin(), world.trace.end());
    return out;
}

// Original trace projected to what native observes: per level block, rec lines
// move after the block; GOM::Add entries ("add"), base-LevelObject internal
// ctor/WarmUp markers ("base-") and captured findOrCreatePool requests ("pool ")
// are dropped (placement, order, pool tables and pool state are compared by
// the final list/table/poolsummary lines instead).
Lines project(const Lines &original) {
    Lines out, recs;
    const auto flush = [&] {
        out.insert(out.end(), recs.begin(), recs.end());
        recs.clear();
    };
    for (const auto &line : original) {
        if (line.rfind("level ", 0) == 0)
            flush();
        if (line.rfind("add ", 0) == 0 || line.rfind("base-", 0) == 0 || line.rfind("pool ", 0) == 0)
            continue;
        if (line.rfind("rec ", 0) == 0)
            recs.push_back(line);
        else
            out.push_back(line);
    }
    flush();
    return out;
}

void retail(const std::filesystem::path &directory, const std::filesystem::path &tracePath) {
    std::ifstream input(tracePath);
    require(bool(input), "Original trace input");
    Lines original;
    for (std::string line; std::getline(input, line);)
        if (!line.empty())
            original.push_back(line);
    std::size_t adds = 0, creates = 0, recs = 0;
    for (const auto &line : original) {
        adds += line.rfind("add ", 0) == 0;
        creates += line.rfind("create ", 0) == 0 || line.rfind("base-create ", 0) == 0;
        recs += line.rfind("rec ", 0) == 0;
    }
    const auto expected = project(original);
    const auto actual = nativeTrace(directory);
    for (std::size_t i = 0; i < std::min(expected.size(), actual.size()); ++i)
        if (expected[i] != actual[i])
            throw std::runtime_error("Trace line " + std::to_string(i) + " differs:\n original: " + expected[i] +
                                     "\n native:   " + actual[i]);
    require(expected.size() == actual.size(), "Trace lengths differ: original " + std::to_string(expected.size()) +
                                                  " native " + std::to_string(actual.size()));
    std::cout << actual.size() << " projected trace lines match the original (" << creates << " creations, "
              << recs << " framed records, " << adds << " original Add calls)\n";
}

// ---------------------------------------------------------------- synthetic
struct Writer {
    Bytes out;
    Writer &i(std::int32_t v) {
        for (int s = 24; s >= 0; s -= 8)
            out.push_back(static_cast<unsigned char>(static_cast<std::uint32_t>(v) >> s));
        return *this;
    }
    Writer &s(const std::string &v) {
        i(static_cast<std::int32_t>(v.size()));
        out.insert(out.end(), v.begin(), v.end());
        return *this;
    }
    Writer &b(bool v) {
        out.push_back(v ? 1 : 0);
        return *this;
    }
    Writer &basic(std::int32_t tag, const std::string &name, std::uint32_t flags, std::int32_t list,
                  const std::string &scene = "", const std::string &node = "") {
        i(tag).s(name).i(static_cast<std::int32_t>(flags)).i(list).i(0x77).i(-1).s(scene).s(node).i(3);
        for (int k = 0; k < 9; ++k)
            i(k < 6 ? 10 * k : 100);
        return *this;
    }
};

CityMetatypeCatalog syntheticCatalogue() {
    CityMetatypeCatalog c;
    const auto add = [&](Bytes encoded, std::int32_t type, const std::string &name) {
        CityMetatypeRecord r;
        r.type = type;
        r.name = name;
        r.sourceNameLength = static_cast<std::uint32_t>(name.size());
        r.encoded = std::move(encoded);
        c.records.push_back(std::move(r));
    };
    add(Writer().basic(0, "basic", 3, 1, "a.bdae").out, 0, "basic");          // 0
    add(Writer().basic(5, "npc", 0x200, 0, "n.bdae").i(1).i(2).i(3).i(4).i(5).i(6).i(7).i(8).i(9).i(10).i(11).out,
        5, "npc");                                                               // 1
    add(Writer().basic(9, "spawn", 0, 0).i(1).i(2).i(7).i(8).i(11).i(0).out, 9, "spawn"); // 2
    add(Writer().i(-1).out, -1, "");                                             // 3 invalid slot
    add(Writer().basic(7, "cam", 3, 1).b(true).i(65536).i(-32768).i(131072).i(1).i(2).i(3).out, 7, "cam"); // 4
    add(Writer().basic(-2, "neg", 1, 0).i(0x55).out, -2, "neg");                 // 5 basic fallback + tail
    return c;
}

// OG-475: RetailGameObjectManager::setDestroying hears of every object right before its D2, while it is whole (its
// derived type intact, still owned by a shared_ptr), on each path: RemoveAndDestroy (destroy()), the teardown's list
// Clear and the objects in no list. The world is on the heap.
void destroyingObserver(const CityMetatypeCatalog &catalogue) {
    struct Heard {
        std::string kind;
        std::weak_ptr<RetailLevelObject> object;
        bool whole = false;
    };
    auto heard = std::make_shared<std::vector<Heard>>();
    auto world = std::make_unique<World>(catalogue);
    world->manager.setDestroying([heard](RetailLevelObject &object) {
        auto *captured = dynamic_cast<CapturedObject *>(&object);
        auto weak = object.weak_from_this();
        heard->push_back({captured ? captured->kind : std::string("?"), weak, captured && !weak.expired()});
    });
    auto *destroyed = world->manager.createFromMetatype(1);
    world->manager.lists().add(*destroyed, 0);
    world->manager.lists().removeAndDestroy(destroyed);
    require(heard->size() == 1 && heard->front().kind == "NPC" && heard->front().whole &&
                heard->front().object.expired(),
            "RemoveAndDestroy: the observer ran once, on the whole object, before its D2");
    auto *linked = world->manager.createFromMetatype(1);
    world->manager.lists().add(*linked, 0);
    world->manager.createFromMetatype(1); // in no list
    world.reset();
    require(heard->size() == 3, "teardown: the observer heard the linked and the unlinked object");
    for (const auto &entry : *heard)
        require(entry.kind == "NPC" && entry.whole && entry.object.expired(),
                "teardown: each object was whole when heard and gone afterwards");
    std::cout << "GameObjectManager::setDestroying hears every D2 (RemoveAndDestroy, Clear, unlinked)\n";
}

// OG-486: RetailGameObjectManager::setDestroyGuard is asked before any unlink or destruction, on RemoveAndDestroy and
// on each list's Clear preflight; a throw leaves the object owned and linked, its category count unchanged and no D2
// run (the observer hears nothing). The objects in no list (the destructor) are not asked. The world is on the heap.
void destroyGuard(const CityMetatypeCatalog &catalogue) {
    auto world = std::make_unique<World>(catalogue);
    auto asked = std::make_shared<std::vector<RetailLevelObject *>>();
    auto heard = std::make_shared<std::size_t>(0);
    auto refuse = std::make_shared<RetailLevelObject *>(nullptr);
    world->manager.setDestroyGuard([asked, refuse](RetailLevelObject &object) {
        asked->push_back(&object);
        if (&object == *refuse)
            throw std::logic_error("refused");
    });
    world->manager.setDestroying([heard](RetailLevelObject &) { ++*heard; });
    auto *held = dynamic_cast<RetailLevelObject *>(world->manager.createFromMetatype(1));
    world->manager.lists().add(*held, 0);
    auto *free = dynamic_cast<RetailLevelObject *>(world->manager.createFromMetatype(1));
    world->manager.lists().add(*free, 0);
    *refuse = held;
    const auto count = world->manager.lists().typeCount(held->levelCategory());
    require(rejected([&] { world->manager.lists().removeAndDestroy(held); }) && world->manager.owns(*held) &&
                held->objectList() && world->manager.lists().typeCount(held->levelCategory()) == count &&
                *heard == 0 && asked->size() == 1 && asked->back() == held,
            "setDestroyGuard: a refused RemoveAndDestroy changes nothing and runs no D2");
    require(rejected([&] { world->manager.lists().clearLists(); }) && world->manager.owns(*held) &&
                world->manager.owns(*free) && *heard == 0,
            "setDestroyGuard: a refusal in Clear's preflight destroys nothing (every object is asked first)");
    *refuse = nullptr;
    world->manager.lists().removeAndDestroy(free);
    require(*heard == 1 && !world->manager.owns(*free) && asked->back() == free,
            "setDestroyGuard: an accepted RemoveAndDestroy is asked, then destroyed");
    world->manager.createFromMetatype(1); // in no list: the destructor's D2, not asked
    const auto askedBefore = asked->size();
    world.reset();
    require(asked->size() == askedBefore + 1 && *heard == 3,
            "setDestroyGuard: the teardown's Clear asks the linked object; the object in no list is only heard");
    std::cout << "GameObjectManager::setDestroyGuard refuses before any change (RemoveAndDestroy, Clear)\n";
}

void synthetic() {
    const auto catalogue = syntheticCatalogue();
    {
        World world(catalogue);
        auto &npc = world.manager.createGameObjectFromMetatype(1);
        auto *captured = dynamic_cast<CapturedObject *>(&npc);
        require(captured && captured->kind == "NPC", "NPC creator dispatch");
        require(captured->warmMetatype == 1 && npc.cachedMetatype() == 1, "Name lookup then byte36 index");
        require(world.pools.poolCount() == 1 && world.pools.pool(0).minimum() == 3, "Pooled Load request");
        require(world.manager.owns(npc) && !npc.linked() && npc.objectList() == &world.manager.lists().getObjectList(0),
                "Wrapper preselects only; it never adds");
        // SceneCamera: the manager receives and WarmUps the LevelObject base.
        auto &camera = world.manager.createGameObjectFromMetatype(4);
        auto *full = dynamic_cast<CapturedSceneCamera *>(&camera);
        require(full && static_cast<void *>(full) != static_cast<void *>(&camera) &&
                    static_cast<RetailLevelObject *>(full) == &camera,
                "SceneCamera adjusted LevelObject base");
        // Basic fallback for a negative tag; partial read leaves a tail.
        auto &negative = world.manager.createGameObjectFromMetatype(5);
        require(!dynamic_cast<CapturedObject *>(&negative) && negative.cachedMetatype() == 5 &&
                    std::string(negative.name()) == "neg",
                "Signed unknown tag constructs a basic LevelObject");
        auto &basic = world.manager.createGameObjectFromMetatype(0);
        require(world.trace.back() == "scene " + hex("a.bdae") && basic.sceneNode(), "Basic LevelObject Load scene");
        const auto owned = world.manager.ownedCount();
        require(rejected([&] { world.manager.createGameObjectFromMetatype(2); }) &&
                    world.creators.spawnNames.size() == 1 && world.manager.ownedCount() == owned,
                "SpawnPoint payload: side effect, then the checked NULL+36 rejection");
        require(rejected([&] { world.manager.createGameObjectFromMetatype(3); }), "Invalid slot payload is truncated");
        require(rejected([&] { world.manager.createGameObjectFromMetatype(6); }) &&
                    rejected([&] { world.manager.createGameObjectFromMetatype(-1); }),
                "Index outside the catalogue");
        // Lifetime: respawn creation path and genuine destruction.
        auto *made = world.manager.createFromMetatype(1);
        world.manager.lists().add(*made, 0);
        const auto before = world.manager.ownedCount();
        world.manager.lists().removeAndDestroy(made);
        require(world.manager.ownedCount() == before - 1, "Destroy releases the manager's sole owner");
    }
    {
        World world(catalogue);
        Writer file;
        Writer a, b, c, d, e;
        a.basic(10, "trans", 1, 1).i(5).i(6);                     // bit0 -> own selector1
        b.basic(9, "spawn", 3, 0).i(0).i(1).i(4).i(16).i(0);      // skipped by Load
        c.basic(6, "check", 0, 1).i(1).i(2).i(3).i(4).i(5).b(true); // flags 0 -> list2
        c.out.push_back(0xAB);                                    // extra framed tail byte
        d.basic(0, "basic", 2, 5);                                // bit1, selector5 -> list2
        e.basic(13, "shop", 3, 0).i(1).i(2).i(3).i(4).i(5).b(false);
        file.i(5);
        for (auto *r : {&a, &b, &c, &d, &e})
            file.i(static_cast<std::int32_t>(r->out.size())).out.insert(file.out.end(), r->out.begin(), r->out.end());
        file.out.push_back(0);
        file.out.push_back(0);
        world.manager.load("synthetic.gmap", file.out);
        auto &lists = world.manager.lists();
        const auto ordinals = [&](int sel) {
            std::vector<int> v;
            for (auto *x = lists.first(sel); x; x = x->next())
                v.push_back(world.identify(dynamic_cast<RetailLevelObject &>(*x)));
            return v;
        };
        require(world.creators.spawnNames.empty(), "Load skips SpawnPoint records");
        require(ordinals(0) == std::vector<int>{2} && ordinals(1) == std::vector<int>{0} &&
                    ordinals(2) == std::vector<int>{1, 3},
                "Load list placement by flags bit0/bit1 and selector");
        World spawn(catalogue);
        spawn.manager.loadSpawnPoints("synthetic.gmap", file.out);
        require(spawn.creators.spawnNames == std::vector<std::string>{"spawn"} && spawn.manager.ownedCount() == 0,
                "LoadSpawnPoints loads only SpawnPoint records");
        Writer bad;
        bad.i(1).i(8).basic(14, "path", 0, 0).i(-1);
        require(rejected([&] { World(catalogue).manager.load("bad.gmap", bad.out); }), "Negative value count");
    }
    destroyingObserver(catalogue);
    destroyGuard(catalogue);
    std::cout << "Synthetic GameObjectManager loading checks passed\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        synthetic();
        if (argc == 4 && std::string(argv[1]) == "--dump") {
            const auto lines = nativeTrace(argv[2]);
            std::ofstream out(argv[3]);
            for (const auto &line : lines)
                out << line << '\n';
            std::cout << lines.size() << " native trace lines written\n";
        } else if (argc == 3) {
            retail(argv[1], argv[2]);
        }
        std::cout << "GameObjectManager loading checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
