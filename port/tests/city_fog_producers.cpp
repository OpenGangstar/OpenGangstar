// OG-238: the material flag 16 (GL_FOG) producers of the city_view surfaces and the vehicle
// effect particles (FOG.md "Producers", city_view.h cityLevelObjectFogged /
// cityLoadExplosionMaterialFlags). Synthetic contracts always run; --assets <dir> checks the
// retail opening's prepared surfaces and the three vehicle effect scenes.
//
// Original evidence (libsanangeles.so, llvm-objdump --mcpu=arm1136jf-s): the only direct calls
// with flag 0x10 to GS3DStuff::SetMaterialFlag 0x2dc0ed, ISceneNode::setMaterialFlag 0x273d95 or
// SMaterial::setFlag 0x20fb1d are loadCityPart 0x2df27c, Character::bindAnimation 0x2f24f8,
// showBloodPuddle 0x2f2d10, showBloodSplash 0x2f3178, PlayerTest::switchContext 0x301d10,
// LevelObject::grabSceneNode 0x316ca2, LevelObject::showHighlight 0x316d68, LevelObject::Load
// 0x3170ea, Explosion::loadExplosion 0x32f698, Weapon::loadWeaponFlash 0x3305fa, Weapon::Load
// 0x3307aa and Trail::CreateMeshSceneNode 0x348e6e (off). SceneNodeManager::findOrCreatePool
// 0x32268d and Pool::extend 0x3225bd make no SetMaterialFlag call.
#include "city_view.h"
#include "filesystem.h"
#include "retail_fog.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

bool fogged(const CitySurface& surface)
{
    require(surface.material.has_value(), "A city_view surface lacks its resolved material state.");
    return retailMaterialFogEnabled(*surface.material);
}

// The prepared state equals the decoded state given SMaterial::setFlag(16, fog).
void requireOnlyFogChanged(const RetailMaterialState& decoded, const RetailMaterialState& prepared, bool fog,
                           const std::string& what)
{
    auto expected = decoded;
    if (fog) expected.setFlag(16, true);
    require(expected.flags == prepared.flags && expected.dirtyFlags == prepared.dirtyFlags &&
                expected.vertexColorControl == prepared.vertexColorControl && expected.ambient == prepared.ambient &&
                expected.emissive == prepared.emissive && expected.specular == prepared.specular &&
                expected.diffuse == prepared.diffuse,
            what + ": the prepared material differs from the decoded one by more than flag 16.");
}

void synthetic()
{
    RetailMaterialState state; // SMaterial ctor 0x20e7ed: flags40 0x387, fog clear.
    require(!retailMaterialFogEnabled(state), "The SMaterial default enables fog.");
    cityLoadExplosionMaterialFlags(state);
    require(retailMaterialFogEnabled(state), "Explosion::loadExplosion's flag 16 is missing.");
    require(!(state.flags & 2u), "Explosion::loadExplosion's flag 2 false is missing.");
    require((state.dirtyFlags & 1u) != 0, "SMaterial::setFlag(16) did not dirty mask 1.");
    RetailMaterialState expected;
    expected.setFlag(2, false);
    expected.setFlag(16, true);
    require(expected.flags == state.flags && expected.dirtyFlags == state.dirtyFlags,
            "Explosion::loadExplosion's flags are not SetMaterialFlag(2, false) then (16, true).");

    require(cityLevelObjectFogged(false, false), "A LevelObject (Character / marker) surface is unfogged.");
    require(cityLevelObjectFogged(false, true), "A Character shadow is unfogged (bindAnimation 0x2f24f8 sets 16).");
    require(cityLevelObjectFogged(true, false), "A Vehicle body surface is unfogged.");
    require(!cityLevelObjectFogged(true, true), "A Vehicle shadow (moved to the device root) is fogged.");
    std::cout << "fog producer contracts hold\n";
}

void actualAssets(const std::string& directory)
{
    ResourceFileSystem files(directory);
    const auto city = loadCityAssets(files);
    const auto opening = loadCityOpening(files, city);
    const auto draw = prepareCityView(city, opening);

    // The placed actors follow the districts, in opening.actors order (prepareCityView).
    size_t next = draw.districtSurfaceCount;
    size_t actorSurfaces = 0, vehicleShadowSurfaces = 0, characterSurfaces = 0;
    for (size_t i = 0; i < opening.actors.size(); ++i) {
        const auto& actor = opening.actors[i];
        const auto model = prepareCityActorModel(city, actor, false); // decoded materials, no LevelObject flags
        const bool vehicle = actor.vehicleHealth.has_value();
        size_t unfogged = 0;
        for (size_t k = 0; k < model.surfaces.size(); ++k) {
            const auto& surface = draw.surfaces.at(next + k);
            const auto& decoded = model.surfaces[k];
            require(surface.indexCount == decoded.indexCount && surface.texture == decoded.texture,
                    "Opening actor surface ranges are not in actor order: " + actor.name);
            const bool fog = fogged(surface);
            requireOnlyFogChanged(*decoded.material, *surface.material, fog, actor.name);
            if (!fog) {
                ++unfogged;
                require(vehicle, "A Character surface is unfogged: " + actor.name);
            }
            // The shadow-node's first render child (layer 1) of a vehicle is in the moved subtree.
            if (vehicle && surface.node && surface.node->renderingLayer == 1)
                require(!fog, "A vehicle shadow surface is fogged: " + actor.name);
        }
        if (vehicle) vehicleShadowSurfaces += unfogged;
        else characterSurfaces += model.surfaces.size();
        actorSurfaces += model.surfaces.size();
        next += model.surfaces.size();
    }
    require(actorSurfaces > 0, "The retail opening placed no actors.");
    // Markers (checkpoints and the vehicle highlight) follow; then the vehicle light effects.
    const size_t lightsBegin = draw.vehicleLights.empty() ? draw.surfaces.size() : draw.vehicleLights.front().firstSurface;
    require(!draw.checkpointFirstSurface || *draw.checkpointFirstSurface == next,
            "The first marker does not follow the placed actors.");
    size_t markerSurfaces = 0;
    for (size_t i = next; i < lightsBegin; ++i, ++markerSurfaces)
        require(fogged(draw.surfaces[i]), "A checkpoint / highlight marker surface is unfogged.");
    require(markerSurfaces > 0, "The retail opening prepared no marker surfaces.");
    size_t lightSurfaces = 0;
    for (const auto& light : draw.vehicleLights)
        for (size_t i = light.firstSurface; i < light.firstSurface + light.surfaceCount; ++i, ++lightSurfaces)
            require(!fogged(draw.surfaces[i]), "A vehicle light effect surface is fogged.");

    // Ambient NPCs (NPC::grabSceneNode 0x2fd949).
    CitySpawnPool pool(city.spawnGroups);
    CityDrawData ambient;
    const auto meshes = appendCitySpawnMeshes(ambient, city, pool, files);
    size_t spawnSurfaces = 0;
    for (const auto& mesh : meshes)
        for (size_t i = mesh.firstSurface; i < mesh.firstSurface + mesh.surfaceCount; ++i, ++spawnSurfaces)
            require(fogged(ambient.surfaces[i]), "An ambient NPC surface is unfogged.");
    require(spawnSurfaces > 0, "No ambient NPC surfaces.");

    // Vehicle effects: the pool scenes keep the decoded material; s_explosion gets loadExplosion's flags.
    for (const char* path : {"p_smoke_00.bdae", "p_fire_00.bdae", "p_explosion_00.bdae"}) {
        auto scene = loadCityScene(files, path);
        require(scene.materials.size() == 1, std::string("Effect scene material count: ") + path);
        auto& state = scene.materials.begin()->second.state;
        require(!retailMaterialFogEnabled(state), std::string("Decoded effect material already fogged: ") + path);
        if (std::string(path) == "p_explosion_00.bdae") {
            cityLoadExplosionMaterialFlags(state);
            require(retailMaterialFogEnabled(state), "s_explosion is not fogged.");
        }
    }
    std::cout << "retail opening: " << actorSurfaces << " actor surfaces (" << characterSurfaces
              << " non-vehicle, all fogged; " << vehicleShadowSurfaces << " vehicle shadow unfogged), "
              << markerSurfaces << " marker surfaces fogged, " << lightSurfaces << " vehicle light surfaces unfogged, "
              << spawnSurfaces << " ambient NPC surfaces fogged; p_smoke_00 / p_fire_00 unfogged, p_explosion_00 fogged\n";
}

} // namespace

int main(int argc, char** argv)
{
    try {
        synthetic();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
