// OG-760: the places where the original reads or writes memory that is not its own and plays on (or crashes), and where
// the port goes on with a defined result instead of a stop. NPC.md "OG-760" lists them. Each writes one line to the log
// the first time.
#include "filesystem.h"
#include "retail_height.h"
#include "retail_hud.h"
#include "retail_random_position.h"
#include "retail_save.h"
#include "retail_sprite.h"
#include "session_test_support.h"

#include <Box2D.h>
#include <windows.h>

#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Point = RetailHeightPoint;
using Ref = CityNavigation::TriangleRef;

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
b2AABB bounds() {
    b2AABB b;
    b.lowerBound.Set(-2000, -2000);
    b.upperBound.Set(2000, 2000);
    return b;
}
// What std::cerr takes while it lives.
class Log {
  public:
    Log() : old(std::cerr.rdbuf(text.rdbuf())) {}
    ~Log() { std::cerr.rdbuf(old); }
    std::size_t count(const std::string &what) const {
        const auto all = text.str();
        std::size_t n = 0;
        for (auto at = all.find(what); at != std::string::npos; at = all.find(what, at + 1))
            ++n;
        return n;
    }

  private:
    std::ostringstream text;
    std::streambuf *old;
};
struct Random final : RetailRandomPositionSource {
    std::vector<std::int32_t> values;
    std::size_t consumed = 0;
    std::int32_t lrand48() override { return values.at(consumed++); }
};
// Eight buffers of two triangles that form the square (0, 0)..(100, 100): 0 = (0,0) (100,0) (0,100), 3 = the other half.
struct Walk {
    CityMesh mesh;
    CityNavigation nav;
    Walk() {
        mesh.positions = {{0, 0, 0}, {100, 0, 0}, {0, 100, 0}, {100, 100, 0}};
        mesh.buffers.resize(8);
        nav.buffers.resize(8);
        nav.materialBuffers = {0, 1, 2, 3, 4, 5, 6, 7};
        nav.cliffVertexKeys.resize(8);
        for (std::size_t b = 0; b < 8; ++b) {
            mesh.buffers[b].indices = {0, 1, 2, 1, 3, 2};
            nav.buffers[b].roadFlags.resize(2);
            nav.buffers[b].overlaps.resize(2);
            for (std::size_t e = 0; e < 8; ++e)
                nav.buffers[b].neighbors[e].assign(2, e < 6 ? UINT16_MAX : 0);
        }
    }
    void link(Ref from, std::size_t edge, Ref to) {
        nav.buffers[from.buffer].neighbors[edge][from.indexOffset / 3] = to.indexOffset;
        nav.buffers[from.buffer].neighbors[edge + 3][from.indexOffset / 3] = to.buffer;
    }
};

// A car that stands on a triangle without any neighbor takes edge 0. The next call finds nothing behind it.
void storedEdge() {
    Walk f;
    RetailHeightTerrain terrain(f.mesh, f.nav);
    Random random;
    random.values = {0, 1, 2};
    RetailRandomPosition query(terrain, random);
    RetailHeightState state;
    state.triangle = {3, 0};
    Log log;
    const auto first = query.next(state, 1, {10, 10, 0});
    require(first == Point{50, 0, 0} && state.randomEdge.edge == 0 && log.count("Deviation") == 0,
            "stored edge: the first walk takes edge 0");
    state.randomEdge.laneOrdinal = 1;
    require(query.next(state, 1, {10, 10, 0}) == first && random.consumed == 2, "stored edge: one roll, the same point");
    require(state.randomEdge.edge == 0 && state.randomEdge.triangle.buffer == 3 &&
                state.randomEdge.triangle.indexOffset == 0,
            "stored edge: the cursor is the selected triangle");
    require(log.count("GetNextRandomPos 0x31cf74, stored edge") == 1, "stored edge: one line in the log");
    // The car was moved to a road: the walk goes on there, past the dead edge.
    f.link({0, 0}, 1, {0, 3});
    f.link({0, 3}, 2, {0, 0});
    state.triangle = {0, 0};
    require(query.next(state, 1, {60, 60, 0}) == Point{50, 50, 0} && state.randomEdge.edge == 1 &&
                state.randomEdge.triangle.buffer == 0,
            "stored edge: the walk starts again under the car");
    // The triangle before the dead edge is forgotten: it does not turn the car away from a neighbor of the same index.
    f.link({0, 0}, 0, {0, 3});
    f.link({0, 0}, 1, {4, 0});
    state.randomEdge.edge = 0;
    state.randomEdge.triangle = {3, 3};
    random.values.push_back(0);
    query.next(state, 1, {60, 60, 0});
    require(state.randomEdge.edge == 0, "stored edge: the old triangle is forgotten");
    require(log.count("Deviation") == 1, "stored edge: a second time writes nothing");
}

// The chosen edge is the one a car hops over (flag bits 4 and 5), with nothing on the other side.
void hop() {
    Walk f;
    f.nav.buffers[3].roadFlags[0] = 1 << 4;
    RetailHeightTerrain terrain(f.mesh, f.nav);
    Random random;
    random.values = {0};
    RetailRandomPosition query(terrain, random);
    RetailHeightState state;
    state.triangle = {3, 0};
    Log log;
    require(query.next(state, 1, {10, 10, 0}) == Point{50, 0, 0} && state.randomEdge.edge == 0 &&
                state.randomEdge.triangle.buffer == 3 && state.randomEdge.triangle.indexOffset == 0,
            "hop: the car stays on its side with the chosen edge");
    // The same after a step over edge 1 of a road.
    f.link({0, 0}, 1, {3, 0});
    state.randomEdge.edge = 1;
    state.randomEdge.triangle = {0, 0};
    random.values.push_back(0);
    query.next(state, 1, {10, 10, 0});
    require(state.randomEdge.edge == 0 && state.randomEdge.triangle.buffer == 3, "hop: the chosen edge, not the old one");
    require(log.count("GetNextRandomPos 0x31cf74, hop") == 1, "hop: one line in the log");
}

// GetRandomDestination 0x31aa5c from 316 m and more: a walker sets out for (0, 0, 0), as in the original, and a caller that
// needs the triangle gets the nearest one.
void farFromSidewalks() {
    Walk f;
    RetailHeightTerrain terrain(f.mesh, f.nav);
    Random random;
    random.values = {0, 0, 0, 0};
    RetailRandomPosition query(terrain, random);
    RetailHeightState state;
    state.triangle = {3, 3};
    Log log;
    require(query.next(state, 0, {40000, 0, 0}) == Point{} && random.consumed == 2, "far: the walker's point");
    require(state.randomEdge.edge == UINT16_MAX && state.randomEdge.triangle.buffer == 1 &&
                state.randomEdge.triangle.indexOffset == 3,
            "far: the cursor keeps its index offset");
    require(log.count("Deviation") == 0, "far: the walker's point is the original's");
    std::uint16_t offset = 77;
    require(query.randomDestination(1, offset, {40000, 0, 0}, 0, 0)[0] > 66 && offset == 3, "far: the nearest triangle");
    require(log.count("GetRandomDestination 0x31aa5c") == 1, "far: one line in the log");
    offset = 77;
    query.randomDestination(1, offset, {31000, 0, 0}, 0, 0);
    require(offset == 3 && log.count("Deviation") == 1, "far: within reach as before");
}

void pool() {
    Walk f;
    RetailHeightTerrain terrain(f.mesh, f.nav);
    b2World world(bounds(), b2Vec2(0, 0), true);
    std::vector<std::unique_ptr<RetailHeightController>> actors;
    Log log;
    std::set<int> groups;
    for (int i = 0; i < 60; ++i) {
        actors.push_back(std::make_unique<RetailHeightController>(terrain, world));
        require(groups.insert(actors.back()->groupIndex()).second, "pool: every actor has its own group");
        require(log.count("s_PoolID") == (i < 50 ? 0u : 1u), "pool: one line, at the fifty-first");
    }
    require(*groups.begin() == 1 && *groups.rbegin() == 60, "pool: groups 1 to 60");
    for (const int freed : {54, 7}) { // a place past 50 is given back as any other
        actors[freed].reset();
        actors[freed] = std::make_unique<RetailHeightController>(terrain, world);
        require(actors[freed]->groupIndex() == freed + 1, "pool: a free place is used again");
    }
}

// Cliff faces of buffer 0 that all stand on the edge (0,0,0)-(0,0,100) and run to x = -100 - 20 i.
struct Cliffs {
    CityMesh mesh;
    CityNavigation nav;
    explicit Cliffs(std::uint16_t count) {
        mesh.positions = {{0, 0, 0}, {0, 0, 100}};
        mesh.buffers.resize(1);
        for (std::uint16_t i = 0; i < count; ++i) {
            mesh.positions.push_back({-100.f - 20.f * i, 0, 0});
            for (const int v : {0, i + 2, 1})
                mesh.buffers[0].indices.push_back(static_cast<std::uint16_t>(v));
            nav.cliffTriangles.push_back(static_cast<std::uint16_t>(i * 3));
        }
        nav.buffers.resize(1);
        nav.buffers[0].roadFlags.resize(count);
        nav.buffers[0].overlaps.resize(count);
        for (std::size_t e = 0; e < 8; ++e)
            nav.buffers[0].neighbors[e].assign(count, e < 6 ? UINT16_MAX : 0);
        nav.materialBuffers.fill(0);
        nav.cliffVertexKeys.resize(mesh.positions.size() * 2);
        nav.cliffVertexKeys[1] = count;
    }
};

void cliffBodies() {
    Log log;
    for (const std::uint16_t count : {std::uint16_t(12), std::uint16_t(15)}) {
        Cliffs f(count);
        RetailHeightTerrain terrain(f.mesh, f.nav);
        b2World world(bounds(), b2Vec2(0, 0), true);
        {
            RetailHeightController height(terrain, world);
            for (int again = 0; again < 3; ++again) {
                height.initializeSelected(0, {0, 0}, {0, 10, 0});
                require(height.bodies(0).size() == count && world.GetBodyCount() == 1 + count &&
                            world.GetProxyCount() == count,
                        "cliffs: every body collides, none is left behind");
            }
            height.initializeSelected(0, {0, 0}, {0, -10, 0});
            require(height.bodies(0).empty() && world.GetBodyCount() == 1, "cliffs: all go with the slot");
            height.initializeSelected(0, {0, 0}, {0, 10, 0});
        }
        require(world.GetBodyCount() == 1, "cliffs: all go with the actor");
        require(log.count("thirteenth body") == (count > 12 ? 1u : 0u), "cliffs: one line in the log");
    }
}

void cliffOutsideWorld() {
    Cliffs f(1);
    for (auto &p : f.mesh.positions)
        p[0] += 220000;
    RetailHeightTerrain terrain(f.mesh, f.nav);
    b2World world(bounds(), b2Vec2(0, 0), true);
    RetailHeightController height(terrain, world);
    Log log;
    for (int again = 0; again < 2; ++again) {
        height.initializeSelected(0, {0, 0}, {220000, 10, 0});
        require(height.bodies(0).size() == 1 && !height.bodies(0)[0]->GetShapeList() && world.GetProxyCount() == 0,
                "a cliff outside the world: a body that nothing can touch");
    }
    require(log.count("cliff outside the world") == 1, "a cliff outside the world: one line in the log");
    height.reset();
    require(world.GetBodyCount() == 1, "a cliff outside the world: the body goes with the slot");
}

// Ammo::drawNumber 0x325edc paints the first five characters of a longer number (0x325f18). No deviation.
void ammoDigits() {
    RetailSprite sprite;
    sprite.frames.resize(64);
    RetailHudAmmo ammo(38);
    ammo.show();
    const auto reserve = [&](std::int32_t value) {
        RetailHudDrawList out;
        ammo.draw2d(sprite, RetailHudWeaponAmmo{1, value, 3}, out);
        std::vector<std::int32_t> frames;
        for (std::size_t i = 1; out.at(i).frame != ammo.separatorFrame; ++i)
            frames.push_back(out[i].frame);
        return frames;
    };
    require(reserve(12345).size() == 5 && reserve(1234567) == reserve(12345) && reserve(99999) != reserve(12345),
            "ammo: the first five digits");
}

// OG-765: SaveGame::SampleAndSave 0x34486a and Preferences::SampleAndSave 0x343906 return false for a file that cannot be
// opened, and the game goes on. The old file stays.
struct Preferences final : RetailPreferencesSource {
    std::int32_t steering = 1;
    std::int32_t steeringMode() override { return steering; }
    std::int32_t throttleMode() override { return 0; }
    std::int32_t languagePack() override { return 0; }
    std::uint8_t scriptFlag4e() override { return 0; }
    float effectsVolume() override { return 1; }
    float musicVolume() override { return 1; }
    std::int32_t orientation() override { return 0; }
};
struct Game final : RetailSaveSource {
    std::int32_t money = 1;
    bool gameLoaded() override { return true; }
    std::int32_t scriptCount() override { return 0; }
    std::optional<std::int32_t> savedScript(std::int32_t) override { return std::nullopt; }
    std::int32_t cash() override { return money; }
    std::int32_t ammo(std::int32_t, std::int32_t) override { return 0; }
    RetailSaveWeaponState weapon(std::int32_t, std::int32_t) override { return {}; }
    std::int32_t contextArmor(std::int32_t) override { return 0; }
    SavePosition position() override { return {}; }
    bool flag(RetailSaveFlag) override { return false; }
    std::int32_t statCount() override { return 0; }
    std::int32_t stat(std::int32_t) override { return 0; }
    std::int32_t achievementCount() override { return 0; }
    bool achievementCompleted(std::int32_t) override { return false; }
    std::int32_t context() override { return 0; }
    std::int32_t weaponLimit() override { return -1; }
    std::uint8_t playerFlag383() override { return 0; }
};
void heldSave() {
    const auto root = session_test::freshTestDirectory("og765_held_save");
    std::filesystem::create_directories(root / "assets");
    const auto saves = root / "saves";
    const ResourceFileSystem files(root / "assets", saves);
    Preferences preferences;
    Game game;
    const auto read = [&](const char *name) {
        std::ifstream in(saves / name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    sampleAndSaveRetailPreferences(files, preferences);
    require(sampleAndSaveRetailGame(files, game), "a save that can be written");
    const auto oldGame = read("Gangstar2.sav"), oldPreferences = read("Gangstar2.preferences");
    require(!oldGame.empty() && !oldPreferences.empty(), "both files are there");
    game.money = 2;
    preferences.steering = 0;
    for (const char *name : {"Gangstar2.sav", "Gangstar2.preferences"})
        require(SetFileAttributesW((saves / name).c_str(), FILE_ATTRIBUTE_READONLY) != 0, "read only");
    Log log;
    for (int again = 0; again < 2; ++again) {
        require(!sampleAndSaveRetailGame(files, game), "a save that cannot be written: false");
        sampleAndSaveRetailPreferences(files, preferences);
    }
    require(log.count("Gangstar2.sav was not saved") == 1 && log.count("Gangstar2.preferences was not saved") == 1,
            "a save that cannot be written: one line in the log for each file");
    require(read("Gangstar2.sav") == oldGame && read("Gangstar2.preferences") == oldPreferences,
            "a save that cannot be written: the old files stay");
    for (const char *name : {"Gangstar2.sav", "Gangstar2.preferences"})
        require(SetFileAttributesW((saves / name).c_str(), FILE_ATTRIBUTE_NORMAL) != 0, "writable");
    require(sampleAndSaveRetailGame(files, game) && read("Gangstar2.sav") != oldGame, "the next save is written again");
}
} // namespace

int main() try {
    session_test::installTestCleanup();
    storedEdge();
    hop();
    farFromSidewalks();
    pool();
    cliffBodies();
    cliffOutsideWorld();
    ammoDigits();
    heldSave();
    std::cout << "The deviations of OG-760 and OG-765 passed.\n";
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
