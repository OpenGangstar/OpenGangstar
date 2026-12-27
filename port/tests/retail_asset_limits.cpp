// OG-760: the port stops on asset contents that the original handles and the port does not: animation track classes,
// forces and texture animations of particles, material types, textures with mip levels, and so on. Those stops are
// allowed only because the game's data holds none of these contents. This test runs every file of the data through the
// loaders that hold the stops, so host_inventory_evidence.tsv can rest on it.
//
//   retail_asset_limits_test <extracted game data directory>
#include "bres_animation.h"
#include "bres_scene.h"
#include "bres_texture.h"
#include "filesystem.h"
#include "navigation_loader.h"
#include "game_assets.h"
#include "retail_achievements.h"
#include "retail_actor_deformation.h"
#include "retail_actor_scene.h"
#include "retail_actor_scene_draw.h"
#include "retail_collada_animator.h"
#include "retail_material.h"
#include "retail_height.h"
#include "retail_material_renderer.h"
#include "retail_random_position.h"
#include "retail_scene.h"
#include "retail_sprite.h"
#include "retail_text.h"
#include "texture.h"
#include "world_session.h"

#include <Box2D.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
int failures = 0;

void fail(const std::string &what) {
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

void expect(const std::set<std::string> &found, const std::set<std::string> &expected, const std::string &what) {
    if (found == expected)
        return;
    std::string text = what + ": found {";
    for (const auto &name : found)
        text += ' ' + name;
    text += " }, expected {";
    for (const auto &name : expected)
        text += ' ' + name;
    fail(text + " }");
}

bool powerOfTwo(std::uint32_t value) { return value && !(value & (value - 1)); }

// The city parts: their nodes name meshes of other files, so they are no actor scenes. The city graph loads them.
const std::set<std::string> cityParts{"beverly_hills.bdae", "downtown.bdae",     "harbor.bdae",
                                      "hollywood.bdae",     "prison.bdae",       "santa_monica.bdae",
                                      "santa_monica_lite.bdae", "suburbs.bdae"};

void scenes(FileSystemBase &assets, const std::vector<std::string> &files) {
    RetailMaterialRendererRegistry registry;
    retailCreateMaterialRenderers(registry);
    RetailColladaAnimatorDatabase animators(assets);
    RetailVehicleSceneBindings bindings(animators);
    RetailColladaSceneFactory game(assets, animators, RetailColladaSceneFactory::Kind::gameFactory);
    RetailColladaSceneFactory car(assets, animators, RetailColladaSceneFactory::Kind::carFactory, &bindings);
    std::set<std::string> lights, forces, refused;
    std::size_t drawn = 0, tracks = 0;
    for (const auto &file : files) {
        try {
            tracks += loadCityAnimationLibrary(assets, file).tracks.size();
        } catch (const std::exception &error) {
            fail(file + ": animation library: " + error.what());
        }
        const auto model = loadCityScene(assets, file);
        for (const auto &channel : model.animationChannels)
            if (channel && (channel->type & 0x100))
                fail(file + ": a texture transform track.");
        for (const auto *factory : {&game, &car}) {
            // CCarFactory builds the vehicles alone (Vehicle::loadModelNode).
            if (factory == &car && file.rfind("car_", 0) != 0)
                continue;
            std::shared_ptr<RetailActorScene> scene;
            try {
                scene = const_cast<RetailColladaSceneFactory *>(factory)->constructScene(file);
            } catch (const std::exception &error) {
                refused.insert(file);
                if (!cityParts.count(file))
                    fail(file + ": " + error.what());
                continue;
            }
            bool lit = false, forced = false;
            for (const auto &node : model.nodes)
                for (const auto &instance : node.instances) {
                    lit = lit || (instance.kind == 4 && model.findLight(instance.target));
                    forced = forced || instance.kind == 10;
                }
            if (lit)
                lights.insert(file);
            if (forced)
                forces.insert(file);
            if (lit || forced)
                continue; // checked below: the session draws neither
            try {
                scene->setBillboardCamera([] { return RetailActorBillboardCamera{{0.f, -1000.f, 200.f}, {0.f, 0.f, 0.f}}; });
                scene->root().onAnimate(0);
                scene->root().onAnimate(40);
                // Every material type, mesh buffer and skin of the scene. The particles are drawn for a camera.
                const std::optional<RetailSceneMatrix> camera(retailSceneIdentity);
                const auto composition = scene->deformation();
                drawn += retailActorSceneDrawList(*scene, composition.get(), registry, camera).surfaces.size();
            } catch (const std::exception &error) {
                fail(file + ": animate and draw: " + error.what());
            }
        }
    }
    expect(refused, cityParts, "scenes that are no actor scenes");
    // The light of blood_puddle never registers (ACTOR_SCENE.md "Lights have no effect"), and no code or data names the
    // two p_sand scenes (PARTICLES.md "OG-732").
    expect(lights, {"blood_puddle.bdae"}, "actor scenes with a light");
    expect(forces, {"p_sand_00.bdae", "p_sand_01.bdae"}, "scenes with a particle force");
    std::cout << files.size() << " scenes, " << tracks << " animation tracks, " << drawn << " surfaces\n";
}

void textures(FileSystemBase &assets, const std::vector<std::string> &scenes, const std::vector<std::string> &images) {
    std::set<std::string> seen;
    for (const auto &path : scenes)
        for (const auto &image : loadCityScene(assets, path).images) {
            if (image.empty() || !seen.insert(image).second)
                continue;
            const auto loaded = loadCityBresTexture(assets, path, image, true);
            if (!loaded.stageEnabled())
                continue;
            try {
                retailLoadedTextureParameters(static_cast<std::uint32_t>(1 + loaded.image.mipLevels.size()),
                                              loaded.compressedFile);
            } catch (const std::exception &error) {
                fail(path + " image " + image + ": " + error.what());
            }
        }
    // Every picture of the 2D driver (CCommonGLTexture::getImageData 0x2cee04 rescales another size).
    std::set<std::string> odd;
    for (const auto &path : images) {
        const std::unique_ptr<IFileStream> file(assets.openResource(path.c_str()));
        const auto image = readTexture(*file, true);
        if (!powerOfTwo(image.width) || !powerOfTwo(image.height))
            odd.insert(path + "=" + std::to_string(image.width) + "x" + std::to_string(image.height));
    }
    // The original programs' home screen icon; no code of the game opens it.
    expect(odd, {"icon.png=57x57"}, "pictures whose sides are not powers of two");
    std::cout << seen.size() << " images of scenes, " << images.size() << " picture files\n";
}

// The menu copies strings into fixed buffers of its functions' stack frames and lists achievements and stats in arrays
// of its widgets. The port stops where the original would write past them.
void menuTables(FileSystemBase &assets) {
    const auto catalogue = readRetailAchievements(assets);
    std::map<std::int32_t, std::size_t> categories;
    for (const auto &achievement : catalogue.achievements)
        if (++categories[achievement.category] > 24) // Widgets::Achievements::SetCategory 0x2ee67d
            fail("achievement category " + std::to_string(achievement.category) + " has more than 24 entries.");
    if (catalogue.stats.size() > 64) // Widgets::Statistics::Show
        fail("more than 64 stats.");
    RetailStringManager text(assets);
    std::size_t longest = 0;
    for (unsigned pack = 0; pack < retailStringPackCount; ++pack) {
        text.loadPack(pack);
        text.switchPack(pack);
        const auto fits = [&](std::int32_t id, std::size_t markup, std::size_t buffer, const std::string &what) {
            const char *string = text.getString(id);
            if (!string || std::strlen(string) + markup >= buffer)
                fail(what + " " + std::to_string(id) + " of language " + std::to_string(pack) + " does not fit.");
            else
                longest = std::max(longest, std::strlen(string));
        };
        for (std::int32_t line = 0; line < 280; ++line) // Widgets::About::UpdateLocalization 0x2ed459
            fits(0xb000 + line, 0, 0x200, "about line");
        // Widgets::Achievements::UpdateLocalization: <font color="#FFFF99">, </font>
        for (const auto &achievement : catalogue.achievements)
            fits(achievement.textId2, 29, 0x200, "achievement description");
    }
    std::cout << catalogue.achievements.size() << " achievements, " << catalogue.stats.size()
              << " stats, longest text " << longest << '\n';
}

void sprites(FileSystemBase &assets, const std::vector<std::string> &files) {
    for (const auto &path : files) {
        const std::unique_ptr<IFileStream> file(assets.openResource(path.c_str()));
        const auto sprite = readRetailSprite(*file);
        try {
            for (std::size_t frame = 0; frame < sprite.frames.size(); ++frame)
                for (const auto &image : retailSpritePaintFrameImages(sprite, static_cast<std::int32_t>(frame), 0, 0, 0,
                                                                      false, {0, 0, -1, -1}))
                    if (image.clip != image.dest)
                        fail(path + ": frame " + std::to_string(frame) + " has a module with a negative side.");
        } catch (const std::exception &error) {
            fail(path + ": " + error.what());
        }
    }
    std::cout << files.size() << " sprites\n";
}
// PhysicAttributes::GetNextRandomPos 0x31cf75 in mode 1 (cars) over the city's navigation: every cursor (triangle and
// stored edge) that a walk can reach from the road and intersection triangles, for every lrand48 result. A triangle
// without a permitted edge takes edge 0. Where edge 0 has no neighbor, the original goes on with buffer 0xffff and reads
// far past its arrays; no walk that starts on a road comes there. offRoad() walks from every other triangle.
void carWalk(FileSystemBase &assets) {
    const auto scene = loadCityScene(assets, "santa_monica_heightmap.bdae");
    const auto navigation = loadCityNavigation(assets, scene.meshes.at(0));
    using Ref = CityNavigation::TriangleRef;
    struct Cursor {
        std::uint16_t buffer, offset, edge;
        bool operator<(const Cursor &o) const {
            return std::tie(buffer, offset, edge) < std::tie(o.buffer, o.offset, o.edge);
        }
    };
    const auto road = navigation.materialBuffers[0], crossing = navigation.materialBuffers[4];
    std::set<Cursor> seen;
    std::map<Cursor, Cursor> from;
    std::vector<Cursor> work;
    std::set<std::string> dead;
    std::size_t starts = 0;
    const auto describe = [](Ref t) { return std::to_string(t.buffer) + ":" + std::to_string(t.indexOffset); };
    // The part after the cursor's triangle is known. `edge` is the edge it holds until then.
    const auto choose = [&](Ref at, std::uint16_t edge, std::uint16_t previous) {
        const auto flags = navigation.buffers[at.buffer].roadFlags[at.indexOffset / 3];
        for (std::size_t start = 0; start < 3; ++start) {
            int chosen = -1;
            for (std::size_t n = 0; n < 3; ++n) {
                const auto e = (start + n) % 3;
                const auto target = navigation.neighbor(at, e);
                if (!target || (target->buffer != road && target->buffer != crossing))
                    continue;
                if (target->indexOffset == previous) {
                    chosen = static_cast<int>(e);
                    continue;
                }
                if ((flags & 3) == e + 1 || ((flags >> 2) & 3) == e + 1)
                    continue;
                chosen = static_cast<int>(e);
                break;
            }
            if (chosen < 0)
                chosen = 0;
            Cursor next{at.buffer, at.indexOffset, static_cast<std::uint16_t>(chosen)};
            if (((flags >> 4) & 3) == chosen + 1) {
                const auto target = navigation.neighbor(at, static_cast<std::size_t>(chosen));
                if (!target) {
                    dead.insert(describe(at) + " (hop)");
                    continue;
                }
                next = {target->buffer, target->indexOffset, edge};
                for (std::size_t e = 0; e < 3; ++e) {
                    const auto back = navigation.neighbor(*target, e);
                    if (back && back->indexOffset == at.indexOffset && back->buffer == at.buffer) {
                        next.edge = static_cast<std::uint16_t>((e + 1) % 3);
                        break;
                    }
                }
            }
            if (seen.insert(next).second)
                work.push_back(next);
        }
    };
    for (std::size_t b = 0; b < navigation.buffers.size(); ++b)
        for (std::size_t t = 0; (b == road || b == crossing) && t < navigation.buffers[b].roadFlags.size(); ++t, ++starts)
            for (std::uint16_t edge = 0; edge < 3; ++edge)
                choose({static_cast<std::uint16_t>(b), static_cast<std::uint16_t>(t * 3)}, edge, UINT16_MAX);
    while (!work.empty()) {
        const auto at = work.back();
        work.pop_back();
        const auto target = navigation.neighbor({at.buffer, at.offset}, at.edge);
        if (!target) {
            dead.insert(describe({at.buffer, at.offset}) + " edge " + std::to_string(at.edge));
            continue;
        }
        choose(*target, at.edge, at.offset);
    }
    std::cout << starts << " road triangles, " << seen.size() << " cursors of cars\n";
    expect(dead, {}, "cursors of cars whose edge has no neighbor");
}

struct SeededRandom final : RetailRandomPositionSource {
    std::uint32_t state = 760;
    std::int32_t lrand48() override {
        state = state * 1664525u + 1013904223u;
        return static_cast<std::int32_t>(state >> 1);
    }
};

// GetNextRandomPos over the port's own code from every triangle of the city, for walkers and for cars: a car that was
// pushed off the road starts its walk there. No walk stops. The city has places 316 m and more from every sidewalk, where
// GetRandomDestination 0x31aa5d finds no triangle; the asked points of the walk are there too.
void offRoad(FileSystemBase &assets) {
    const auto scene = loadCityScene(assets, "santa_monica_heightmap.bdae");
    const RetailHeightSceneBinding binding(scene);
    const auto &node = binding.globalHeightmap();
    const auto navigation = loadCityNavigation(assets, *node.mesh);
    const RetailHeightTerrain terrain(node, navigation);
    SeededRandom random;
    RetailRandomPosition walk(terrain, random);
    const auto centre = [&](std::size_t b, std::size_t i) {
        RetailHeightPoint p{};
        for (std::size_t c = 0; c < 3; ++c)
            for (std::size_t k = 0; k < 3; ++k)
                p[k] += (node.mesh->positions[node.mesh->buffers[b].indices[i + c]][k] + node.absoluteTranslationCm[k]) / 3.f;
        return p;
    };
    const auto sidewalk = navigation.materialBuffers[1];
    std::vector<RetailHeightPoint> walks;
    for (std::size_t i = 0; i < node.mesh->buffers[sidewalk].indices.size(); i += 3)
        walks.push_back(centre(sidewalk, i));
    std::set<std::string> stops;
    std::size_t restarted = 0, remote = 0, remoteRoads = 0;
    float outermost = 0;
    for (std::size_t b = 0; b < node.mesh->buffers.size(); ++b)
        for (std::size_t i = 0; i < node.mesh->buffers[b].indices.size(); i += 3) {
            const auto at = centre(b, i);
            float nearest = 1e30f;
            for (const auto &p : walks) {
                const float x = p[0] - at[0], y = p[1] - at[1], z = p[2] - at[2];
                nearest = std::min(nearest, x * x + y * y + z * z);
            }
            if (nearest >= 1e9f) {
                ++remote;
                remoteRoads += b == navigation.materialBuffers[0] || b == navigation.materialBuffers[4];
            }
            for (const auto index : {0, 1, 2})
                for (const auto k : {0, 1})
                    outermost = std::max(outermost,
                                         std::abs(node.mesh->positions[node.mesh->buffers[b].indices[i + index]][k] +
                                                  node.absoluteTranslationCm[k]));
            for (const int mode : {0, 1})
                for (int again = 0; again < 3; ++again) {
                    RetailHeightState state;
                    state.triangle = {static_cast<std::uint16_t>(b), static_cast<std::uint16_t>(i)};
                    try {
                        auto point = at;
                        for (int step = 0; step < 12; ++step) {
                            const auto before = state.randomEdge;
                            const bool dead = before.edge != UINT16_MAX && !navigation.neighbor(before.triangle, before.edge);
                            restarted += dead;
                            if (dead && mode == 0)
                                stops.insert("a walker's edge without a neighbor");
                            point = walk.next(state, mode, point);
                        }
                    } catch (const std::exception &error) {
                        stops.insert(std::to_string(b) + ":" + std::to_string(i) + " " + error.what());
                    }
                }
        }
    std::cout << restarted << " walks of cars started again; " << remote << " triangles far from a sidewalk, " << remoteRoads
              << " of them roads; outermost ground " << outermost / 100.f << " m\n";
    expect(stops, {}, "walks that stop");
    if (!restarted)
        fail("no walk that starts off the road comes to an edge without a neighbor.");
    if (!remote)
        fail("no place 316 m from every sidewalk.");
    // An actor's circle (0.5 m) made on the ground lies in the b2World (RetailActorPhysics::initializeBody).
    if (!(outermost / 100.f < 1999.f))
        fail("ground outside the b2World.");
}

// PhysicAttributes::UpdateEdgesCollisions 0x31e99d at the middle, the corners and the edges of every triangle of the
// city, for a resting actor (velocity only drops cliffs) with the one slot of a character and with a vehicle's slots.
// A thirteenth cliff body, which the original creates and loses, and a cliff outside the b2World, whose shape the original
// leaves without a proxy, are deviations of the controller (retail_height.h, OG-760). The city needs neither.
void cliffs(FileSystemBase &assets) {
    const auto scene = loadCityScene(assets, "santa_monica_heightmap.bdae");
    const RetailHeightSceneBinding binding(scene);
    const auto &node = binding.globalHeightmap();
    const auto navigation = loadCityNavigation(assets, *node.mesh);
    RetailHeightTerrain terrain(node, navigation);
    b2AABB bounds; // PhysicAttributes::InitWorld 0x31a951
    bounds.lowerBound.Set(-2000.0f, -2000.0f);
    bounds.upperBound.Set(2000.0f, 2000.0f);
    b2World world(bounds, b2Vec2(0.0f, 0.0f), true);
    std::set<std::string> stops;
    std::size_t most = 0, triangles = 0;
    for (const std::size_t slots : {std::size_t{1}, std::size_t{5}}) {
        RetailHeightController height(terrain, world, slots);
        for (std::uint16_t b = 0; b < node.mesh->buffers.size(); ++b)
            for (std::size_t i = 0; i + 2 < node.mesh->buffers[b].indices.size(); i += 3, ++triangles) {
                const auto &indices = node.mesh->buffers[b].indices;
                for (int at = 0; at < 7; ++at) {
                    // The middle, then near each corner, then near the middle of each edge.
                    std::array<float, 3> w{1 / 3.f, 1 / 3.f, 1 / 3.f};
                    if (at >= 1)
                        w = at < 4 ? std::array<float, 3>{0.001f, 0.001f, 0.001f} : std::array<float, 3>{0.4995f, 0.4995f, 0.4995f};
                    if (at >= 1 && at < 4)
                        w[at - 1] = 0.998f;
                    if (at >= 4)
                        w[at - 4] = 0.001f;
                    RetailHeightPoint point{};
                    for (std::size_t c = 0; c < 3; ++c)
                        for (std::size_t k = 0; k < 3; ++k)
                            point[k] += w[c] * (node.mesh->positions[indices[i + c]][k] + node.absoluteTranslationCm[k] );
                    try {
                        height.init(b, static_cast<std::uint16_t>(i), point);
                        most = std::max(most, height.bodies(0).size());
                        for (auto *body : height.bodies(0))
                            if (!body->GetShapeList())
                                stops.insert(std::to_string(b) + ":" + std::to_string(i) + " a cliff outside the world");
                    } catch (const std::exception &error) {
                        stops.insert(std::to_string(b) + ":" + std::to_string(i) + " " + error.what());
                    }
                }
            }
    }
    std::cout << triangles / 2 << " triangles of the city, at most " << most << " cliff bodies\n";
    expect(stops, {}, "triangles whose cliffs the height controller refuses or leaves without a shape");
    if (most > RetailHeightController::trackedCliffBodies)
        fail("a triangle with more than 12 cliffs.");
}

} // namespace

int wmain(int argc, wchar_t **argv) try {
    if (argc != 2)
        throw std::invalid_argument("retail_asset_limits_test <extracted game data directory>");
    const std::filesystem::path root(argv[1]);
    ResourceFileSystem assets(root);
    std::vector<std::string> bdae, sprite, picture;
    for (const auto &entry : std::filesystem::directory_iterator(root)) {
        const auto name = entry.path().filename().string();
        const auto extension = entry.path().extension();
        if (extension == L".bdae")
            bdae.push_back(name);
        else if (extension == L".bsprite")
            sprite.push_back(name);
        else if (extension == L".tga" || extension == L".bmp" || extension == L".png")
            picture.push_back(name);
    }
    for (auto *list : {&bdae, &sprite, &picture}) {
        std::sort(list->begin(), list->end());
        if (list->empty())
            throw std::runtime_error("The folder does not hold the game data.");
    }
    scenes(assets, bdae);
    textures(assets, bdae, picture);
    sprites(assets, sprite);
    menuTables(assets);
    // PlayerTest::Respawn's teleport targets are Transformations (loadCityRespawnTargets stops on another kind).
    std::cout << loadCityRespawnTargets(loadCityAssets(assets)).size() << " respawn targets\n";
    carWalk(assets);
    offRoad(assets);
    cliffs(assets);
    return failures ? 1 : 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
