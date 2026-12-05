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
//
// OG-263: the whole LevelObject / Vehicle flag sequence of those surfaces (city_view.h
// cityLevelObjectSurfaceFlags): LevelObject 2 / 4 / 16 true (0x3170d2..0x3170ea,
// 0x316c8e..0x316ca2, 0x316d54..0x316d68), the vehicle shadow 0x400 false, 0x200 false, 4 true
// (setupSceneNode 0x309c06..0x309c1c, non-pooled Load 0x3102ca..0x3102e0), car_body-node 0x200
// true (enableBackfaceCulling 0x308054 from grabSceneNode 0x310864 / Load 0x3103a2), and the
// pooled re-grab history of the Vehicle::grabSceneNode children (cityVehicleEffectChildFlags).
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

bool sameState(const RetailMaterialState& a, const RetailMaterialState& b)
{
    return a.flags == b.flags && a.dirtyFlags == b.dirtyFlags && a.vertexColorControl == b.vertexColorControl &&
           a.ambient == b.ambient && a.emissive == b.emissive && a.specular == b.specular && a.diffuse == b.diffuse;
}

RetailMaterialState applied(RetailMaterialState state, const CityLevelObjectSurface& surface)
{
    cityLevelObjectSurfaceFlags(state, surface);
    return state;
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

    // LevelObject::Load / grabSceneNode / showHighlight: SetMaterialFlag 2, 4, 16 (each true), in order.
    RetailMaterialState level;
    cityLevelObjectMaterialFlags(level);
    RetailMaterialState manual;
    manual.setFlag(2, true);
    manual.setFlag(4, true);
    manual.setFlag(16, true);
    require(sameState(level, manual), "LevelObject flags are not SetMaterialFlag(2), (4), (16) true.");
    // A decoded material with lighting and colour material off: flags 2 / 4 select the primary
    // colour stream (setupArrays' colour-material rule, RetailMaterialState::usesVertexColors).
    RetailMaterialState unlit;
    unlit.setFlag(4, false);
    require(!unlit.usesVertexColors(true), "Lighting on and colour material off still selects vertex colours.");
    cityLevelObjectMaterialFlags(unlit);
    require((unlit.flags & 2u) && (unlit.vertexColorControl & 1u) && unlit.usesVertexColors(true) &&
                retailMaterialFogEnabled(unlit),
            "LevelObject flags 2 / 4 / 16 did not set lighting, colour material and fog.");

    // The vehicle shadow flags: 0x400 false, 0x200 false (dirty mask 4), 4 true.
    RetailMaterialState shadow;
    cityVehicleShadowMaterialFlags(shadow);
    require(!(shadow.flags & 0x400u) && !(shadow.flags & 0x200u) && (shadow.vertexColorControl & 1u) &&
                !retailMaterialFogEnabled(shadow) && (shadow.dirtyFlags & 4u),
            "Vehicle shadow flags are not 0x400 / 0x200 false and 4 true.");

    const RetailMaterialState fresh;
    // Character / NPC / marker / highlight: LevelObject flags, the Character shadow included
    // (Character::bindAnimation 0x2f24f8 fogs it too).
    require(sameState(applied(fresh, {false, true, false, false}), level), "A LevelObject surface lacks 2 / 4 / 16.");
    require(sameState(applied(fresh, {false, true, true, false}), level), "A Character shadow surface.");
    require(cityLevelObjectFogged({false, true, true, false}), "A Character shadow is unfogged.");
    // Pooled vehicle: body = LevelObject; car_body-node adds 0x200 true; shadow = shadow flags only.
    require(sameState(applied(fresh, {true, true, false, false}), level), "A pooled vehicle body surface.");
    auto body = level;
    body.setFlag(0x200, true);
    require(sameState(applied(fresh, {true, true, false, true}), body), "A pooled car_body-node surface lacks 0x200.");
    require(sameState(applied(fresh, {true, true, true, false}), shadow), "A pooled vehicle shadow surface.");
    require(!cityLevelObjectFogged({true, true, true, false}), "A pooled vehicle shadow is fogged.");
    // Non-pooled Vehicle::Load: LevelObject::Load over the whole scene, then the shadow flags.
    auto loadedShadow = level;
    cityVehicleShadowMaterialFlags(loadedShadow);
    require(sameState(applied(fresh, {true, false, true, false}), loadedShadow), "A non-pooled vehicle shadow surface.");
    require(cityLevelObjectFogged({true, false, true, false}), "A non-pooled vehicle shadow is unfogged (0x3170ea).");
    require(!(loadedShadow.flags & 0x200u) && (loadedShadow.flags & 2u), "Non-pooled shadow flag order.");
    require(sameState(applied(fresh, {true, false, false, true}), body), "A non-pooled car_body-node surface.");
    bool rejected = false;
    try {
        applied(fresh, {true, true, true, true});
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "A surface under both shadow-node and car_body-node was accepted.");
    // A decoded material with back-face culling (0x200) off: only the car_body-node subtree gets
    // enableBackfaceCulling(true)'s 0x200 (dirty mask 4); the rest of the vehicle body keeps it off.
    RetailMaterialState unculled;
    unculled.setFlag(0x200, false);
    unculled.dirtyFlags = 0;
    for (const bool pooled : {true, false}) {
        const auto carBody = applied(unculled, {true, pooled, false, true});
        require((carBody.flags & 0x200u) && (carBody.dirtyFlags & 4u),
                "A car_body-node surface did not get enableBackfaceCulling(true)'s 0x200.");
        require(!(applied(unculled, {true, pooled, false, false}).flags & 0x200u),
                "A vehicle body surface outside car_body-node got 0x200.");
    }

    // LevelObject::Load step 3 on the district vehicle record: node name -> constructNode,
    // flags4 & 0x200 -> pool, otherwise constructScene; the first record of the name wins.
    CityAssets records;
    const auto record = [](const std::string& name, const std::string& node, int32_t flags4) {
        CityVehicleDefinition vehicle{};
        vehicle.name = name;
        vehicle.model = "car.bdae";
        vehicle.node = node;
        vehicle.objectFields = {flags4, 0, 0, 0};
        return vehicle;
    };
    records.districts.emplace_back();
    records.districts.back().vehicles = {record("pooled", "", 0x203), record("loaded", "", 0x3),
                                         record("node", "car-node", 0x203)};
    records.districts.emplace_back();
    records.districts.back().vehicles = {record("loaded", "", 0x200)};
    require(cityVehicleScenePooled(records, "pooled"), "A model-only flags4 & 0x200 vehicle record is not pooled.");
    require(!cityVehicleScenePooled(records, "loaded"), "A flags4 without 0x200 vehicle record is pooled (or not the first record).");
    require(!cityVehicleScenePooled(records, "node"), "A node-named vehicle record is pooled.");
    bool missing = false;
    try {
        cityVehicleScenePooled(records, "absent");
    } catch (const std::runtime_error&) {
        missing = true;
    }
    require(missing, "A placed vehicle without a district record did not throw.");

    // Pool history. The first grab: Vehicle::grabSceneNode's flags only, no fog.
    using Child = CityVehicleEffectChild;
    auto smoke = fresh;
    cityVehicleEffectChildFlags(smoke, Child::smoke, {});
    require(!(smoke.flags & 2u) && !retailMaterialFogEnabled(smoke), "First-grab smoke: 2 false, unfogged.");
    auto fire = fresh;
    cityVehicleEffectChildFlags(fire, Child::fire, {});
    require(sameState(fire, fresh), "First-grab fire changed a flag (only SetMaterialType 13).");
    auto light = fresh;
    cityVehicleEffectChildFlags(light, Child::carLight, {});
    require(!(light.flags & 0x200u) && !(light.flags & 2u) && !retailMaterialFogEnabled(light),
            "First-grab car light: _resetLights 0x200 / 2 false, unfogged.");
    auto siren = fresh;
    cityVehicleEffectChildFlags(siren, Child::siren, {});
    require(!(siren.flags & 2u) && !retailMaterialFogEnabled(siren), "First-grab siren: 2 false, unfogged.");
    // A re-grab of the vehicle scene that still carries the child: 2 / 4 / 16 true reach it.
    for (const auto child : {Child::smoke, Child::fire, Child::carLight, Child::siren}) {
        auto left = fresh;
        cityVehicleEffectChildFlags(left, child, {false});
        auto expectedLeft = fresh;
        cityVehicleGrabChildFlags(expectedLeft, child);
        cityLevelObjectMaterialFlags(expectedLeft);
        require(sameState(left, expectedLeft) && retailMaterialFogEnabled(left) && (left.flags & 2u),
                "A child left under a re-grabbed vehicle scene is not fogged / lit.");
        auto again = fresh;
        cityVehicleEffectChildFlags(again, child, {true});
        auto expectedAgain = expectedLeft;
        cityVehicleGrabChildFlags(expectedAgain, child);
        require(sameState(again, expectedAgain) && retailMaterialFogEnabled(again) && (again.vertexColorControl & 1u),
                "A re-grabbed child lost the recursion's 4 / 16 or missed its grab flags.");
        // No producer clears flag 16 on these children: the fog persists over later grabs.
        auto later = fresh;
        cityVehicleEffectChildFlags(later, child, {true, false, true});
        require(retailMaterialFogEnabled(later), "Fog of a re-grabbed child did not persist.");
    }
    std::cout << "fog producer contracts hold\n";
}

// The flag sequence a prepared vehicle surface received, found by comparing it with the decoded
// material under each candidate placement.
enum class VehicleClass { body, carBody, shadow };

VehicleClass classify(const RetailMaterialState& decoded, const RetailMaterialState& prepared, bool pooled,
                      const std::string& what)
{
    const bool asBody = sameState(applied(decoded, {true, pooled, false, false}), prepared);
    const bool asCarBody = sameState(applied(decoded, {true, pooled, false, true}), prepared);
    const bool asShadow = sameState(applied(decoded, {true, pooled, true, false}), prepared);
    require(asBody || asCarBody || asShadow, what + ": a vehicle surface matches no LevelObject / Vehicle flag sequence.");
    require(!(asShadow && (asBody || asCarBody)), what + ": a vehicle surface is ambiguous between shadow and body.");
    return asShadow ? VehicleClass::shadow : asCarBody && !asBody ? VehicleClass::carBody : VehicleClass::body;
}

void actualAssets(const std::string& directory)
{
    ResourceFileSystem files(directory);
    const auto city = loadCityAssets(files);
    CityAnimationLibraries libraries(files);
    const auto opening = loadCityOpening(files, city, RetailLanguage::english, libraries);
    const auto draw = prepareCityView(city, opening);

    // The placed actors follow the districts, in opening.actors order (prepareCityView).
    size_t next = draw.districtSurfaceCount;
    size_t actorSurfaces = 0, vehicleShadowSurfaces = 0, characterSurfaces = 0, carBodySurfaces = 0;
    size_t pooledVehicles = 0, loadedVehicles = 0, wordsChanged = 0, colourStreamChanged = 0;
    for (size_t i = 0; i < opening.actors.size(); ++i) {
        const auto& actor = opening.actors[i];
        const auto model = prepareCityActorModel(city, actor, false); // decoded materials, no LevelObject flags
        const bool vehicle = actor.vehicleHealth.has_value();
        const bool pooled = vehicle ? cityVehicleScenePooled(city, actor.name) : true;
        if (vehicle) ++(pooled ? pooledVehicles : loadedVehicles);
        for (size_t k = 0; k < model.surfaces.size(); ++k) {
            const auto& surface = draw.surfaces.at(next + k);
            const auto& decoded = model.surfaces[k];
            require(surface.indexCount == decoded.indexCount && surface.texture == decoded.texture,
                    "Opening actor surface ranges are not in actor order: " + actor.name);
            const bool fog = fogged(surface);
            // Beyond flag 16: the surfaces whose material words or colour-stream choice the other flags change.
            auto fogOnly = *decoded.material;
            fogOnly.setFlag(16, fog);
            if (!sameState(fogOnly, *surface.material)) ++wordsChanged;
            if (decoded.material->usesVertexColors(surface.primaryStreamPresent) !=
                surface.material->usesVertexColors(surface.primaryStreamPresent)) ++colourStreamChanged;
            if (!vehicle) {
                require(sameState(applied(*decoded.material, {false, true, false, false}), *surface.material),
                        actor.name + ": a Character surface is not its decoded material with LevelObject flags 2 / 4 / 16.");
                require(fog, "A Character surface is unfogged: " + actor.name);
                continue;
            }
            const auto kind = classify(*decoded.material, *surface.material, pooled, actor.name);
            // The shadow-node's first render child (layer 1) of a vehicle is in the shadow subtree.
            if (surface.node && surface.node->renderingLayer == 1)
                require(kind == VehicleClass::shadow, "A vehicle layer-1 surface is not a shadow surface: " + actor.name);
            if (kind == VehicleClass::shadow) {
                ++vehicleShadowSurfaces;
                require(fog == !pooled, "A vehicle shadow surface has the wrong fog state: " + actor.name);
            } else {
                require(fog, "A vehicle body surface is unfogged: " + actor.name);
                if (kind == VehicleClass::carBody) ++carBodySurfaces;
            }
        }
        if (!vehicle) characterSurfaces += model.surfaces.size();
        actorSurfaces += model.surfaces.size();
        next += model.surfaces.size();
    }
    require(actorSurfaces > 0, "The retail opening placed no actors.");
    require(vehicleShadowSurfaces > 0, "The retail opening has no vehicle shadow surface.");
    // Markers (checkpoints and the vehicle highlight) follow; then the vehicle light effects.
    const size_t lightsBegin = draw.vehicleLights.empty() ? draw.surfaces.size() : draw.vehicleLights.front().firstSurface;
    require(!draw.checkpointFirstSurface || *draw.checkpointFirstSurface == next,
            "The first marker does not follow the placed actors.");
    size_t markerSurfaces = 0;
    for (size_t i = next; i < lightsBegin; ++i, ++markerSurfaces) {
        const auto& material = *draw.surfaces[i].material;
        require(fogged(draw.surfaces[i]) && (material.flags & 2u) && (material.vertexColorControl & 1u),
                "A checkpoint / highlight marker surface lacks LevelObject flags 2 / 4 / 16.");
    }
    require(markerSurfaces > 0, "The retail opening prepared no marker surfaces.");
    size_t lightSurfaces = 0;
    for (const auto& light : draw.vehicleLights)
        for (size_t i = light.firstSurface; i < light.firstSurface + light.surfaceCount; ++i, ++lightSurfaces) {
            const auto& material = *draw.surfaces[i].material;
            require(!fogged(draw.surfaces[i]), "A vehicle light effect surface is fogged.");
            require(!(material.flags & 0x200u) && !(material.flags & 2u),
                    "A vehicle light effect surface lacks _resetLights' 0x200 / 2 false.");
        }
    if (opening.vehicleActor && !draw.vehicleLights.empty())
        require(cityVehicleScenePooled(city, opening.actors.at(*opening.vehicleActor).name),
                "The opening vehicle carries car_light children but its scene is not pooled.");

    // Ambient NPCs (NPC::grabSceneNode 0x2fd949).
    CitySpawnPool pool(city.spawnGroups);
    CityDrawData ambient;
    const auto meshes = appendCitySpawnMeshes(ambient, city, pool, files, libraries);
    size_t spawnSurfaces = 0;
    for (const auto& mesh : meshes)
        for (size_t i = mesh.firstSurface; i < mesh.firstSurface + mesh.surfaceCount; ++i, ++spawnSurfaces)
            require(fogged(ambient.surfaces[i]) && (ambient.surfaces[i].material->vertexColorControl & 1u),
                    "An ambient NPC surface lacks LevelObject flags.");
    require(spawnSurfaces > 0, "No ambient NPC surfaces.");

    // Vehicle effects: the pool scenes get the first grab's child flags; s_explosion loadExplosion's.
    for (const char* path : {"p_smoke_00.bdae", "p_fire_00.bdae", "p_explosion_00.bdae"}) {
        auto scene = loadCityScene(files, path);
        require(scene.materials.size() == 1, std::string("Effect scene material count: ") + path);
        auto& state = scene.materials.begin()->second.state;
        require(!retailMaterialFogEnabled(state), std::string("Decoded effect material already fogged: ") + path);
        const std::string name(path);
        if (name == "p_explosion_00.bdae") {
            cityLoadExplosionMaterialFlags(state);
            require(retailMaterialFogEnabled(state), "s_explosion is not fogged.");
        } else {
            const auto child = name == "p_smoke_00.bdae" ? CityVehicleEffectChild::smoke : CityVehicleEffectChild::fire;
            auto first = state;
            cityVehicleEffectChildFlags(first, child, {});
            require(!retailMaterialFogEnabled(first), "A first-grab pool effect is fogged: " + name);
            auto regrabbed = state;
            cityVehicleEffectChildFlags(regrabbed, child, {true});
            require(retailMaterialFogEnabled(regrabbed), "A re-grabbed pool effect is unfogged: " + name);
        }
    }
    std::cout << "retail opening: " << actorSurfaces << " actor surfaces (" << characterSurfaces
              << " non-vehicle with 2/4/16; " << vehicleShadowSurfaces << " vehicle shadow, " << carBodySurfaces
              << " car_body-node with 0x200; vehicles " << pooledVehicles << " pooled, " << loadedVehicles
              << " non-pooled; " << wordsChanged << " with material words beyond flag 16 changed, "
              << colourStreamChanged << " with the colour-stream choice changed), " << markerSurfaces << " marker surfaces with 2/4/16, " << lightSurfaces
              << " vehicle light surfaces with _resetLights flags, " << spawnSurfaces
              << " ambient NPC surfaces with 2/4/16; p_smoke_00 / p_fire_00 first grab unfogged, re-grab fogged; "
                 "p_explosion_00 fogged\n";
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
