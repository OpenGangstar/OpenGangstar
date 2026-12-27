// The retail data readers and the small shared rules that the session's world is built from: BRES materials and their modes,
// LOD groups, meshes, particle emitters, the navigation tables, the spawn groups, the script commands and the respawn
// markers. The expected values are the retail files' own content and the original ARM code's results; the origin of each is
// at the statement.
#include "bres_animation.h"
#include "bres_material.h"
#include "bres_mesh.h"
#include "bres_scene.h"
#include "bres_texture.h"
#include "filesystem.h"
#include "game_assets.h"
#include "navigation_loader.h"
#include "retail_animation.h"
#include "retail_material.h"
#include "retail_mission.h"
#include "retail_particles.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "script_program.h"
#include "session_smokes.h"
#include "world_static_batches.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

// A serialized BRES file built word by word; the expected state is what the original postLoadProcess and prepareMaterial
// make of it (ARM listings).
void materialLoader()
{
    namespace fs = std::filesystem;
    struct TemporaryScene {
        fs::path directory;
        bool owned = false;
        ~TemporaryScene() {
            if (!owned) return;
            std::error_code ignored;
            fs::remove(directory / "materials.bdae", ignored);
            fs::remove(directory, ignored);
        }
    } temporary{fs::temp_directory_path() / ("OpenGangstar-scene-data-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    temporary.owned = fs::create_directory(temporary.directory);
    require(temporary.owned, "Could not create material fixture directory.");
    ResourceFileSystem assets(temporary.directory);
    // Independent fixed32-bit BRES fixture: root32, two88-byte effects at156,
    // two64-byte materials at332, colors460/464, then strings. No geometry.
    std::vector<unsigned char> bytes(1536);
    const auto word = [&](size_t offset, uint32_t value) {
        for (unsigned byte = 0; byte < 4; ++byte) bytes.at(offset + byte) = static_cast<unsigned char>(value >> (8 * byte));
    };
    const auto text = [&](size_t offset, std::string_view value) {
        std::copy(value.begin(), value.end(), bytes.begin() + offset);
    };
    text(0, "BRES");
    word(4, 0xfffe); word(8, 32); word(12, static_cast<uint32_t>(bytes.size()));
    word(20, 32); word(24, 32); word(28, 32);
    word(32 + 60, 2); word(32 + 64, 156);
    word(32 + 68, 2); word(32 + 72, 332);
    text(468, "same-effect"); text(480, "first"); text(488, "second");
    word(460, 0x11223344); word(464, 0xaabbccdd);
    for (uint32_t i = 0; i < 2; ++i) {
        const auto effect = 156 + i * 88, material = 332 + i * 64;
        word(effect, 468); // Equal names must not collapse indexed identity.
        word(effect + 20, 460 + i * 4);
        word(effect + 12, 460); word(effect + 28, 464);
        word(effect + 56, 0x3f800000); // Opacity1.0f.
        word(material, 480 + i * 8);
        word(material + 12, 468);
        word(material + 24, i);
        word(material + 36, UINT32_MAX); word(material + 40, UINT32_MAX);
    }
    bytes[156 + 88 + 48] = 1;
    const auto load = [&] {
        std::ofstream output(temporary.directory / "materials.bdae", std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.close();
        require(bool(output), "Could not write serialized material fixture.");
        return loadCityScene(assets, "materials.bdae");
    };
    const auto verify = [](const CityScene& scene) {
        require(scene.materials.size() == 2 && scene.materials.at("first").state.diffuse == 0x11223344 &&
                scene.materials.at("first").mode == CityMaterialMode::solid &&
                scene.materials.at("second").state.diffuse == 0xaabbccdd &&
                scene.materials.at("second").mode == CityMaterialMode::alphaChannel,
                "Material effect indices collapsed distinct records with equal names.");
    };
    verify(load());
    word(332 + 12, 0); word(332 + 64 + 12, 0);
    verify(load()); // Original construction does not guard on the source URL.
    for (const uint32_t invalidIndex : {2u, UINT32_MAX}) {
        word(332 + 64 + 24, invalidIndex);
        bool rejected = false;
        try { load(); } catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "A null target hid an invalid effect index or invented a null-effect fallback.");
    }
    word(332 + 64 + 24, 1);
    // Source image precedence is independent of effect texture availability.
    word(32 + 52, 2); word(32 + 56, 512);
    word(512 + 8, 552); word(532 + 8, 564);
    text(552, "effect.tga"); text(564, "override.tga");
    bytes[156 + 16] = 1;
    word(156 + 20, 600); word(600, 1); word(604, 608);
    word(608, 0); word(628, 0x3f800000); word(632, 0x3f800000);
    word(156 + 72, 1); word(156 + 76, 648); word(648, 0);
    word(156 + 80, 1); word(156 + 84, 580); word(580, 0);
    word(332 + 36, 1);
    require(load().materials.at("first").texture == "override.tga",
            "Source image must override a nonempty effect texture at layer zero.");
    word(600, 0);
    require(load().materials.at("first").texture == "override.tga",
            "Source image must also bind layer zero when the effect texture list is empty.");
    word(332 + 36, UINT32_MAX); word(600, 1);
    require(load().materials.at("first").texture == "effect.tga",
            "An absent source image must preserve the effect's layer-zero texture.");
    word(332 + 36, 2);
    bool rejected = false;
    try { load(); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Out-of-range source image index was accepted.");
    // Independent original postLoadProcess oracle: records -> sampler[2,0] -> images[2,0,1].
    word(32 + 52, 3); word(32 + 56, 900);
    for (uint32_t i = 0; i < 3; ++i) {
        word(900 + i * 20 + 8, 1000 + i * 16);
        text(1000 + i * 16, "tex" + std::to_string(i) + ".tga");
    }
    word(156 + 20, 720); word(720, 2); word(724, 728);
    word(728, 0); word(756, 1);
    word(156 + 72, 2); word(156 + 76, 800); word(800, 2); word(804, 0);
    word(156 + 80, 3); word(156 + 84, 816); word(816, 2); word(820, 0); word(824, 1);
    const auto scalar = [&](size_t offset, float value) {
        uint32_t bits; std::memcpy(&bits, &value, sizeof bits); word(offset, bits);
    };
    for (size_t record : {728u, 756u}) {
        scalar(record + 8, 0); scalar(record + 12, 0); scalar(record + 16, 0);
        scalar(record + 20, 1); scalar(record + 24, 1);
    }
    scalar(728 + 8, 0.25f); scalar(728 + 12, -0.5f);
    scalar(728 + 20, 2); scalar(728 + 24, 3);
    word(332 + 36, UINT32_MAX);
    auto indexed = load().materials.at("first");
    require(indexed.texture == "tex1.tga" && indexed.additionalTextures == std::vector<std::string>{"tex2.tga"},
            "Texture records did not preserve indexed sampler/image-list selection.");
    require(indexed.textureTransforms[0] == CityTextureTransform{2, 0, 0.25f, 0, 3, -0.5f},
            "Original zero-center texture transform lost output-axis scale or translation.");
    word(332 + 36, 0); word(332 + 40, 1);
    indexed = load().materials.at("first");
    require(indexed.mode == CityMaterialMode::reflection && indexed.texture == "tex0.tga" &&
            indexed.additionalTextures[0] == "tex1.tga" && indexed.textureTransforms[0][2] == 0.25f,
            "Reflection overrides lost stage identity or reset the prepared texture matrix.");
    word(332 + 48, 1);
    require(load().materials.at("first").mode == CityMaterialMode::transparentReflection,
            "Original transparent reflection source selector was lost.");
    bytes[156 + 8] = 1; word(156 + 12, 840); word(840, 1); word(844, 848); word(848, 1);
    scalar(156 + 64, 0.25f);
    word(332 + 28, 1);
    indexed = load().materials.at("first");
    require(indexed.mode == CityMaterialMode::lightmap && indexed.additionalTextures[0] == "tex2.tga" &&
            indexed.texture == "tex0.tga" && indexed.textureTransforms[0][0] == 2 &&
            indexed.state.ambient == 0xffffffff && indexed.state.emissive == 0,
            "Late lightmap selection did not override reflection/additive while retaining matrices.");
    const auto reject = [&] {
        bool invalid = false;
        try { load(); } catch (const std::runtime_error&) { invalid = true; }
        require(invalid, "Malformed original material resource chain was accepted.");
    };
    word(332 + 36, UINT32_MAX); reject(); word(332 + 36, 0);
    word(848, 2); reject(); word(848, 1);
    word(804, 3); reject(); word(804, 0);
    word(816, 3); reject(); word(816, 2);
    word(840, 0); reject(); word(840, 1);
    // Original image loops compare SImage+12 with zero: any nonzero word is an
    // animated CImageFileList, which is rejected explicitly (OG-133).
    word(900 + 12, 1); reject();
    word(900 + 12, 2); reject();
    word(900 + 12, 0);
    require(load().materials.at("first").texture == "tex0.tga", "A zero SImage+12 record stopped loading.");
    require(cityImageOwners("tex0.tga") == std::vector<std::string>{"materials.bdae"},
            "Decoded image records did not register their owning BRES.");
    // Original prepareMaterial fixtures, independent literal outputs from ARM:
    // diffuse alpha truncates before late source/additive overrides; ambient,
    // emissive, specular and dirty88 remain genuine prepared state.
    std::fill(bytes.begin(), bytes.end(), 0);
    text(0, "BRES"); word(4, 0xfffe); word(8, 32); word(12, static_cast<uint32_t>(bytes.size()));
    word(20, 32); word(24, 32); word(28, 32);
    word(32 + 60, 1); word(32 + 64, 156); word(32 + 68, 1); word(32 + 72, 244);
    word(156, 320); text(320, "effect"); word(244, 328); text(328, "mat");
    word(156 + 12, 308); word(308, 0xff112233);
    word(156 + 20, 312); word(312, 0x80402010);
    word(156 + 28, 316); word(316, 0xff445566);
    scalar(156 + 56, 0.5f); scalar(156 + 64, 0.25f);
    word(244 + 24, 0); word(244 + 32, 0x87abcdef);
    word(244 + 36, UINT32_MAX); word(244 + 40, UINT32_MAX);
    auto prepared = load().materials.at("mat");
    require(prepared.state.vertexColorControl == 1 && prepared.state.flags == 0x187 &&
            prepared.state.ambient == 0xff112233 && prepared.state.emissive == 0x3f3f3f3f &&
            prepared.state.specular == 0xff445566 && prepared.state.diffuse == 0x40402010 &&
            prepared.state.dirtyFlags == 0xfd && prepared.mode == CityMaterialMode::alphaChannel,
            "Prepared material scalar state differs from original alpha/ambient/emissive/specular/dirty order.");
    for (const uint8_t type : {uint8_t(2), uint8_t(255)}) {
        bytes[156 + 16] = type;
        require(load().materials.at("mat").state.diffuse == 0x40402010,
                "Original diffuse selector compares exactly with1; other values are color-valued.");
    }
    bytes[156 + 16] = 0;
    word(244 + 28, 1);
    prepared = load().materials.at("mat");
    require(prepared.state.diffuse == 0x87abcdef && prepared.mode == CityMaterialMode::additive,
            "Additive must select literal source color without requiring a source image.");
    word(244 + 28, 0); bytes[156 + 16] = 1; word(156 + 20, 340); // Empty authored texture list.
    require(load().materials.at("mat").state.diffuse == 0xffffffff,
            "Textured diffuse must retain original current white rather than interpreting its vector as color.");
    word(32 + 52, 2); word(32 + 56, 360);
    word(360 + 8, 400); text(400, "base.tga"); word(380 + 8, 416); text(416, "refl.tga");
    word(244 + 36, 0); word(244 + 40, 1); word(244 + 28, 1); word(244 + 32, 0x87123456);
    prepared = load().materials.at("mat");
    require(prepared.mode == CityMaterialMode::additive && prepared.state.diffuse == 0x87123456,
            "Additive must follow reflection selection and retain literal source current RGBA.");
    for (bool firstFlag : {false, true}) for (bool secondFlag : {false, true}) for (bool suppress : {false, true}) {
        word(244 + 56, firstFlag); word(244 + 60, secondFlag); word(156 + 68, suppress);
        const auto state = load().materials.at("mat").state;
        const uint32_t expectedFlags = 0x187 | ((!suppress && firstFlag) ? 512 : 0) |
                                               ((!suppress && secondFlag) ? 1024 : 0);
        require(state.flags == expectedFlags && state.dirtyFlags == 0xfd,
                "Effect suppression must follow the source512/1024 flag assignments.");
    }
    auto state = prepared.state;
    state.setFlag(4, false);
    require(!state.usesVertexColors(true), "Lighting-requested material with public flag4 false must use current RGBA.");
    state.setColor(state.diffuse, 1);
    require((state.flags & 4) && !state.usesVertexColors(true),
            "Internal color-material mask4 must not be confused with public vertex-color flag4.");
    state.setFlag(2, false);
    require(state.usesVertexColors(true) && !state.usesVertexColors(false),
            "Actual primary stream presence and flags2 must control selection independently.");
    state.setFlag(2, true); state.setFlag(4, true);
    require(state.usesVertexColors(true) && retailMaterialRgba(0x87123456) ==
            std::array<float, 4>{86.f / 255, 52.f / 255, 18.f / 255, 135.f / 255},
            "Restored vertex flag or literal current RGBA lanes changed.");
}

// The mode of a material and what a mode asks of the second stage.
void materialModes()
{
    using Mode = CityMaterialMode;
    CityMaterialStageState stages;
    for (auto mode : {Mode::reflection, Mode::transparentReflection, Mode::solid, Mode::additive,
                      Mode::alphaChannel, Mode::alphaReference, Mode::textureVertexAlpha}) {
        stages.bind(mode);
        require(stages.alpha == CityStageOneAlpha::textureTimesPrevious, "Fresh stage1 alpha state changed.");
    }
    stages.bind(Mode::lightmap);
    for (auto mode : {Mode::reflection, Mode::transparentReflection, Mode::solid, Mode::alphaChannel,
                      Mode::textureVertexAlpha, Mode::reflection}) {
        stages.bind(mode);
        require(stages.alpha == CityStageOneAlpha::previousSquared, "Unset/reset/one-stage binding lost inherited alpha.");
    }
    const auto transformed = cityTextureTransform(0.5f, {0.25f, -0.5f}, {2, 3});
    const CityTextureTransform original{1.7551651000976562f, -0.9588510990142822f, 0.25f,
                                      1.4382766485214233f, 2.6327476501464844f, -0.5f};
    for (size_t i = 0; i < original.size(); ++i)
        require(std::abs(transformed[i] - original[i]) < 1e-6f, "Texture transform differs from actual original ARM oracle.");
    for (auto mode : {Mode::lightmap, Mode::reflection, Mode::transparentReflection})
        require(cityMaterialModeSupported(mode), "Original two-stage material remains unsupported.");
    CityMaterialSelection selection{false, UINT32_MAX, false, 0, 1, 0};
    require(selectCityMaterialMode(selection) == Mode::solid, "Default retail material was not solid.");
    selection.effectTransparency = 1;
    require(selectCityMaterialMode(selection) == Mode::alphaChannel, "Texture transparency did not select type 14.");
    selection.effectTransparency = 2;
    require(selectCityMaterialMode(selection) == Mode::solid, "Transparency selector must compare exactly with 1.");
    selection.opacity = 0;
    require(selectCityMaterialMode(selection) == Mode::alphaChannel, "Nonunit opacity did not select type 14.");
    selection.reflectionImage = true;
    require(selectCityMaterialMode(selection) == Mode::reflection, "Reflection did not precede ordinary alpha selection.");
    selection.sourceTransparency = 1;
    require(selectCityMaterialMode(selection) == Mode::transparentReflection, "Transparent reflection did not select type 17.");
    selection.additive = true;
    require(selectCityMaterialMode(selection) == Mode::additive, "Additive did not override reflection and transparency.");
    selection.lightmap = 1;
    require(selectCityMaterialMode(selection) == Mode::lightmap, "Late lightmap selection did not override the earlier modes.");
    require(!cityMaterialModeSupported(static_cast<Mode>(UINT32_MAX)), "An unknown material ID was silently supported.");
    for (const uint32_t mode : {14u, 16u, 17u, 26u})
        require(cityParticleMaterialMode(static_cast<Mode>(mode)) == Mode::textureVertexAlpha,
                "Particle preparation did not convert the original transparent mode to type 25.");
    for (const auto mode : {Mode::solid, Mode::additive, Mode::textureVertexAlpha})
        require(cityParticleMaterialMode(mode) == mode, "Particle preparation changed a preserved original material mode.");
    CityMaterial material;
    material.mode = Mode::alphaChannel;
    material.texture = "props_alpha_02.tga";
    material.additionalTextures = {"props_alpha_01.tga"};
    require(citySurfaceMaterialMode(material, true) == Mode::alphaChannel,
            "An additional texture incorrectly selected the layer-0 alpha-reference override.");
    material.texture = "./props_alpha_01.tga";
    require(citySurfaceMaterialMode(material, true) == Mode::alphaReference &&
            citySurfaceMaterialMode(material, false) == Mode::alphaChannel &&
            !cityMaterialTransparent(Mode::alphaReference) && cityMaterialTransparent(Mode::alphaChannel),
            "Placed city alpha-reference selection or transparent pass classification changed.");
    material.texture = "props_alpha.tga"; // the first of the two names of loadCityPart (0x2df236)
    require(citySurfaceMaterialMode(material, true) == Mode::alphaReference &&
            citySurfaceMaterialMode(material, false) == Mode::alphaChannel,
            "The first alpha-reference texture of loadCityPart is not selected.");
}

// The levels are the nodes with a `lod` property in order of their distance (metres, squared centimetres here), whatever
// their order in the file; `lodmax` ends the group.
void lodGroups()
{
    CityNode node{};
    node.userProperties = " lod=0 lodmax = 70;\r\nbillboard=1; label=wood bench; no-value";
    require(node.property("lod") == "0" && node.property("lodmax") == "70" && node.property("billboard") == "1" &&
                node.property("label") == "wood bench" && !node.property("no-value") && !node.property("bill"),
            "BRES node property parsing ignored a key boundary.");
    CityScene model;
    model.nodes.resize(4);
    model.nodes[0].userProperties = "lod=50; lodmax=70;";
    model.nodes[1].userProperties = "lod=0;";
    model.nodes[2].userProperties = "lod=30;";
    const auto group = readCityLodGroup(model);
    require(group.levels.size() == 3 && group.levels[0].node == 1 && group.levels[0].distanceSquared == 0 &&
                group.levels[1].node == 2 && group.levels[1].distanceSquared == 3000.f * 3000 &&
                group.levels[2].node == 0 && group.levels[2].distanceSquared == 5000.f * 5000 &&
                group.maximumSquared == 7000.f * 7000,
            "LOD group levels are not the nodes in order of their distance.");
    model.nodes[0].userProperties = "lod=50;";
    require(!readCityLodGroup(model).maximumSquared, "An LOD group without lodmax has a limit.");
}

void actorMovementCommands()
{
    using Action = CityScriptActorMovement::Action;
    constexpr std::array<uint32_t, 4> opcodes{25, 26, 34, 35};
    constexpr std::array actions{Action::walkTo, Action::runTo, Action::walkPath, Action::runPath};
    const std::vector<uint8_t> names{0, 0, 0, 1, 'P', 0, 0, 0, 1, 'Q'};
    const std::vector<uint8_t> terminated{0, 0, 0, 2, 'P', 0, 0, 0, 0, 2, 'Q', 0};
    auto trailing = names;
    trailing.push_back(0);
    const std::vector<std::vector<uint8_t>> malformed{
        {}, {0, 0, 0}, {0, 0, 0, 2, 'P'}, {0, 0, 0, 1, 'P'},
        {0, 0, 0, 1, 'P', 0, 0, 0, 2, 'Q'},
        {0, 0, 0, 0, 0, 0, 0, 1, 'Q'}, {0, 0, 0, 1, 'P', 0, 0, 0, 0},
        {0, 0, 0, 3, 'P', 0, 'X', 0, 0, 0, 1, 'Q'},
        {0, 0, 0, 1, 'P', 0, 0, 0, 3, 'Q', 0, 'X'}, trailing
    };
    for (size_t i = 0; i < opcodes.size(); ++i) {
        for (const auto& payload : {names, terminated}) {
            const auto cue = decodeCityScriptActorMovement({opcodes[i], payload});
            require(cue.action == actions[i] && cue.actor == "P" && cue.target == "Q",
                    "Actor movement reversed its names, changed string framing, or selected the wrong action.");
        }
        for (const auto& payload : malformed) {
            bool rejected = false;
            try { decodeCityScriptActorMovement({opcodes[i], payload}); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "Actor movement accepted an empty name or malformed payload.");
        }
    }
    for (const uint32_t opcode : {24u, 33u, 36u}) {
        bool rejected = false;
        try { decodeCityScriptActorMovement({opcode, names}); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Actor movement accepted a different original command opcode.");
    }
}

// ProtectNPC fails with the death of its target, ProtectCar with the end of the car's explosion (Vehicle +901).
void protectionRules()
{
    using Target = RetailProtectionTarget;
    require(retailProtectionPasses(Target::character, false, false) && !retailProtectionPasses(Target::character, true, false),
            "NPC protection used the wrong death rule.");
    require(retailProtectionPasses(Target::vehicle, true, false) && !retailProtectionPasses(Target::vehicle, true, true),
            "Vehicle protection used the wrong explosion rule.");
}

// Transformation::Load 0x30785d: the u16 stores and the clear above 59999 (0xea5f).
void transformationTriangles()
{
    require(cityTransformationTriangle(1, 693) == std::array<uint16_t, 2>{1, 693} &&
                cityTransformationTriangle(59999, 7) == std::array<uint16_t, 2>{59999, 7} &&
                cityTransformationTriangle(60000, 7) == std::array<uint16_t, 2>{0, 0} &&
                cityTransformationTriangle(0x10005, 0x10006) == std::array<uint16_t, 2>{5, 6},
            "Transformation::Load u16 stores and the > 59999 clear.");
}

// Quaternion fromAngleAxis 0x27b345: half the angle in single precision, sinf on the axis and cosf in w. The signs and the
// lanes come from two quarter turns whose product turns X to Y to Z.
void angleAxisQuaternion()
{
    const float quarter = 1.57079632679f, root = std::sqrt(0.5f);
    const auto close = [](const RetailSceneQuaternion& a, const RetailSceneQuaternion& b) {
        for (size_t i = 0; i < 4; ++i)
            if (std::abs(a[i] - b[i]) > 1e-6f) return false;
        return true;
    };
    require(close(retailSceneAngleAxisQuaternion(quarter, {0, 0, 1}), {0, 0, root, root}) &&
                close(retailSceneAngleAxisQuaternion(-quarter, {1, 0, 0}), {-root, 0, 0, root}) &&
                close(retailSceneAngleAxisQuaternion(2 * quarter, {0, 1, 0}), {0, 1, 0, 0}) &&
                close(retailSceneAngleAxisQuaternion(0, {0, 1, 0}), {0, 0, 0, 1}),
            "The quaternion of an angle about an axis.");
    CityNode node{};
    node.parent = -1;
    node.scale = {1, 1, 1};
    node.rotation = retailVehicleMultiply(retailSceneAngleAxisQuaternion(quarter, {0, 0, 1}),
                                          retailSceneAngleAxisQuaternion(quarter, {1, 0, 0}));
    // Yaw then pitch: the child's Y axis is turned up by the pitch and the yaw leaves it there; its X axis goes to Y.
    const auto matrix = retailSceneRelative(node);
    const std::array<float, 3> x{matrix[0], matrix[1], matrix[2]};
    require(std::abs(x[0]) < 1e-6f && std::abs(std::abs(x[1]) - 1) < 1e-6f && std::abs(x[2]) < 1e-6f,
            "Yaw and pitch do not turn the node's X axis to Y.");
}

// ScriptManager::update's cinematic bars 0x33f91c..0x33f9a0.
void cinematicBars()
{
    // retailScriptManagerCinematicBarsStep: State1 sets +88 and moves to State2 once over; State3 sets +84 and moves
    // to State0; State2 re-selects +88 over another bar animation; the bars update while not over.
    struct World {
        int32_t state = 1, animation = -1, updates = 0;
        bool over = false;
        std::vector<int32_t> set;
        int32_t cinematicState() { return state; }
        void setManagerState(int32_t s) { state = s; }
        void setBarsAnimation(int32_t a) { animation = a, set.push_back(a); }
        int32_t barsAnimation() { return animation; }
        bool barsAnimationOver() { return over; }
        void updateBars(int32_t) { ++updates; }
    };
    auto world = std::make_unique<World>();
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->state == 1 && world->set == std::vector<int32_t>{7} && world->updates == 1,
            "State1 did not set +88 and update the bars.");
    world->over = true;
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->state == 2 && world->updates == 1, "State1 did not reach State2 once the bars were over.");
    world->animation = 0;
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->animation == 7, "State2 did not re-select +88 over another bar animation.");
    world->state = 3;
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->state == 0 && world->animation == 8, "State3 did not set +84 and reach State0.");
    world->state = 4;
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->state == 5, "State4 did not move to State5.");
    world->state = 6;
    retailScriptManagerCinematicBarsStep(*world, 8, 7, 16);
    require(world->state == 0, "State6 did not move to State0.");
}

// PlayerTest::Respawn 0x3049e5 (0x304ac4..0x304b7a): the first of equal distances, and a later one only when it is strictly
// nearer.
void nearestRespawnTarget()
{
    const auto at = [](std::array<float, 3> position) {
        CityCinematicPlacement target{};
        target.position = position;
        target.playerTeleport = true;
        return target;
    };
    require(!cityNearestRespawnTarget({}, {0, 0, 0}), "Respawn teleported without a metatype-125 object.");
    const std::vector<CityCinematicPlacement> tie{at({300, 0, 0}), at({0, 400, 0}), at({-300, 0, 0}), at({0, 0, 300})};
    require(cityNearestRespawnTarget(tie, {0, 0, 0}) == size_t{0}, "Respawn did not keep the first of equal distances.");
    const std::vector<CityCinematicPlacement> later{at({500, 0, 0}), at({0, 0, 499}), at({0, 499, 0})};
    require(cityNearestRespawnTarget(later, {0, 0, 0}) == size_t{1}, "Respawn did not take a strictly nearer later object.");
    // The z term counts: a marker below the player is farther than a level one at a smaller x/y distance.
    const std::vector<CityCinematicPlacement> height{at({0, 0, -1000}), at({900, 0, 0})};
    require(cityNearestRespawnTarget(height, {0, 0, 0}) == size_t{1}, "Respawn ignored the height difference.");
    std::cout << "PlayerTest::Respawn's nearest metatype-125 object: first wins, later only strictly nearer\n";
}

// Facts of the retail meshes and materials that the readers must keep apart.
void retailScenes(FileSystemBase& assets)
{
    const auto levels = [&](const char* path) { return readCityLodGroup(loadCityScene(assets, path)); };
    const auto bench = levels("bench_wood_00.bdae"), sign = levels("dale_deal_sign.bdae");
    require(bench.levels.size() == 3 && bench.maximumSquared && *bench.maximumSquared < 7100.f * 7100 &&
                *bench.maximumSquared >= 6000.f * 6000,
            "Retail bench LOD thresholds did not decode.");
    require(sign.levels.size() == 3 && sign.maximumSquared == 8000.f * 8000,
            "Retail dealer sign lost its adjacent LOD assignments.");
    const auto mesh = [](const CityScene& scene, const char* name) -> const CityMesh& {
        const auto found = std::find_if(scene.meshes.begin(), scene.meshes.end(), [&](const CityMesh& m) { return m.name == name; });
        require(found != scene.meshes.end(), scene.path + " has no " + name);
        return *found;
    };
    const auto factoryScene = loadCityScene(assets, "s_factory_03.bdae");
    const auto& factory = mesh(factoryScene, "s_factory_05-mesh");
    require(!factory.colors.empty() && factory.secondaryColors.size() == factory.positions.size() &&
                factory.colors.front() == std::array<float, 4>{1, 1, 1, 1} &&
                factory.secondaryColors.front() == std::array<float, 4>{68.f / 255, 56.f / 255, 56.f / 255, 1},
            "Factory mesh lost its distinct secondary BGRA vertex colors.");
    const auto suburbsScene = loadCityScene(assets, "suburbs_low.bdae");
    const auto& suburbs = mesh(suburbsScene, "Object72-mesh");
    require(!suburbs.auxiliaryTexCoords.empty() && suburbs.auxiliaryTexCoords.size() == suburbs.positions.size() &&
                std::abs(suburbs.auxiliaryTexCoords.front()[0] - 6216.0876f) < 0.002f &&
                std::abs(suburbs.auxiliaryTexCoords.front()[1] - 2658.3771f) < 0.002f,
            "Suburbs mesh did not decode the distinct auxiliary texture coordinates.");
    const auto hospital = loadCityScene(assets, "hospital_logo_00.bdae");
    const auto& logo = hospital.materials.at("hospital_logo_00_mat");
    require(logo.mode == CityMaterialMode::alphaChannel && logo.texture == "props_alpha_02.tga" &&
                logo.additionalTextures.empty() &&
                hospital.images == std::vector<std::string>{"props_alpha_02.tga", "props_alpha_01.tga"},
            "Hospital sampler selection confused an unused image-list entry with a bound texture.");
    require(loadCityScene(assets, "p_fire_00.bdae").materials.at("p_fire_00").mode == CityMaterialMode::additive &&
                loadCityScene(assets, "health_crate.bdae").materials.at("props_00").mode == CityMaterialMode::alphaChannel,
            "Retail fire additive precedence or health-crate opacity selection changed.");
    const auto parking = loadCityScene(assets, "light_park_00.bdae");
    require(!parking.meshes.empty() && parking.meshes.front().colors.size() > 1 &&
                parking.meshes.front().colors[1] == std::array<float, 4>{1, 1, 172.f / 255, 1},
            "Retail parking light lost literal primary RGBA color channels.");
}

// The car lights: one alpha track (property 25) of six keys, black at 0 ms and full at 166, on a material whose current
// colour has alpha 0, so its own vertex colours must show.
void retailCarLights(FileSystemBase& assets)
{
    for (const char* path : {"car_light_00.bdae", "car_light_01.bdae"}) {
        const auto effect = loadCityScene(assets, path);
        const auto tracks = readCityColorAnimationTracks(effect);
        require(tracks.size() == 1 && tracks.front().property == 25 && tracks.front().keys.size() == 6 &&
                    tracks.front().keys.back().timeMs == 166,
                std::string(path) + ": retail light opacity keys did not decode.");
        const auto alpha = [&](int32_t ms) {
            return sampleRetailColorTrack(tracks.front(), ms, true, tracks.front().baseWord).color >> 24;
        };
        require(alpha(0) == 0 && alpha(166) == 255 && alpha(49) > 0 && alpha(49) < 255,
                std::string(path) + ": retail light opacity keys did not interpolate.");
        require(effect.materials.size() == 1, std::string(path) + ": one material");
        const auto& material = effect.materials.begin()->second;
        require(material.state.diffuse == 0x00ffffff && material.state.usesVertexColors(true),
                std::string(path) + ": the light must select its authored vertex colours.");
    }
}

// The three vehicle effects: their emitter, its material and the first two birth-rate keys.
void retailVehicleEffects(FileSystemBase& assets)
{
    struct Effect {
        const char *path, *emitter, *texture;
        CityMaterialMode mode;
        size_t colorKeys;
        float directionZ, directionVariation;
    };
    for (const auto& e : {Effect{"p_smoke_00.bdae", "IrrPCloud01-emitter", "smoke.tga", CityMaterialMode::textureVertexAlpha, 101, 1.f, 0.1f},
                          Effect{"p_fire_00.bdae", "p_fire_00-emitter", "fire.tga", CityMaterialMode::additive, 31, 0.5f, 0.25f},
                          Effect{"p_explosion_00.bdae", "dirt02-emitter", "fire.tga", CityMaterialMode::additive, 34, 1.f, 0.3f}}) {
        const std::string path = e.path;
        const auto effect = loadCityScene(assets, e.path);
        require(effect.particleEmitters.size() == 1 && effect.particleEmitters.front().name == e.emitter, path + ": emitter");
        require(effect.materials.size() == 1 && cityParticleMaterialMode(effect.materials.begin()->second.mode) == e.mode &&
                    (effect.images == std::vector<std::string>{e.texture} ||
                     effect.materials.begin()->second.texture == e.texture),
                path + ": prepared particle material");
        require(effect.diffuseColors.size() == e.colorKeys, path + ": colour keys");
        const auto system = cityParticleSystem(effect);
        require(static_cast<bool>(system.diffuseColorTrack), path + ": particle colour track was not bound.");
        const auto late = system.diffuseColorTrack(static_cast<int32_t>(effect.diffuseColors.back().timeMs * 0.95f), 0, 0) >> 24;
        require(late > 0 && late < 255, path + ": particle opacity did not fade with age.");
        const auto& emitter = effect.particleEmitters.front();
        const auto& birthRate = emitter.tracks.at(CityParticleParameter::birthRate);
        require(emitter.direction == std::array<float, 3>{0, 0, e.directionZ} &&
                    emitter.directionVariation == e.directionVariation && emitter.type == 0 && emitter.maxParticles > 0 &&
                    emitter.targetSize >= 200 && emitter.dimensions[0] > 0,
                path + ": emitter parameters");
        require(birthRate.front().timeMs == 0 && birthRate.front().value == 0 && birthRate.at(1).timeMs == 33 &&
                    birthRate.at(1).value > 0,
                path + ": birth-rate track");
        if (path != "p_explosion_00.bdae") continue;
        require(emitter.tracks.size() == 5 && birthRate.at(1).value == 300 && birthRate.at(7).timeMs == 233 &&
                    birthRate.at(7).value == 0,
                "Explosion emission did not match its retail burst.");
        auto burst = system;
        burst.settings.birthRate = 300; // the value of the key at 33 ms
        burst.update(0.1f);
        require(burst.particles().size() == 30 &&
                    std::any_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                        return std::abs(particle.velocity[0]) > 1 && std::abs(particle.velocity[1]) > 1;
                    }) &&
                    std::all_of(burst.particles().begin(), burst.particles().end(), [](const RetailParticle& particle) {
                        const auto& v = particle.velocity;
                        const auto speed = std::hypot(v[0], v[1], v[2]);
                        return v[2] > 0 && speed >= 225 && speed <= 375; // the authored 300 and its variation
                    }),
                "Explosion burst: 30 particles spread about the authored axis at the authored speed.");
        burst.settings.birthRate = 0;
        burst.update(1.3f);
        require(burst.particles().empty(), "Explosion burst persisted beyond its retail lifetime.");
    }
}

// nav_mesh_arrays.bin over the world's height map, and the spawn groups over their points.
void retailWorldTables(FileSystemBase& assets, const CityAssets& city)
{
    const auto heightMap = loadCityScene(assets, "santa_monica_heightmap.bdae");
    require(heightMap.meshes.size() == 1, "Retail heightmap mesh changed.");
    const auto& mesh = heightMap.meshes.front();
    const auto navigation = loadCityNavigation(assets, mesh);
    using Material = CityNavigation::Material;
    require(navigation.materialBuffers.at(static_cast<size_t>(Material::road)) == 1 &&
                navigation.materialBuffers.at(static_cast<size_t>(Material::cliff)) == 3 &&
                navigation.cliffVertexKeys.size() == 14542 && navigation.cliffTriangles.size() == 15156,
            "Retail navigation material or cliff tables changed.");
    size_t cliffVertices = 0, cliffFaces = 0, overlaps = 0, links = 0, boundaries = 0;
    for (size_t key = 1; key < navigation.cliffVertexKeys.size(); key += 2) {
        cliffVertices += navigation.cliffVertexKeys[key] != 0;
        cliffFaces += navigation.cliffVertexKeys[key];
    }
    require(cliffVertices == 3850 && cliffFaces == 15156, "Retail cliff face links changed.");
    const auto corners = [&](CityNavigation::TriangleRef triangle) {
        const auto* const index = mesh.buffers.at(triangle.buffer).indices.data() + triangle.indexOffset;
        require(size_t(triangle.indexOffset) + 3 <= mesh.buffers[triangle.buffer].indices.size(), "A triangle past its buffer.");
        return std::array<uint16_t, 3>{uint16_t(index[0]), uint16_t(index[1]), uint16_t(index[2])};
    };
    for (size_t buffer = 0; buffer < navigation.buffers.size(); ++buffer) {
        for (const auto& row : navigation.buffers[buffer].overlaps) overlaps += row.size();
        for (size_t triangle = 0; triangle < navigation.buffers[buffer].roadFlags.size(); ++triangle)
            for (size_t edge = 0; edge < 3; ++edge) {
                const CityNavigation::TriangleRef source{uint16_t(buffer), uint16_t(triangle * 3)};
                const auto target = navigation.neighbor(source, edge);
                ++(target ? links : boundaries);
                if (!target) continue;
                const auto a = corners(source), b = corners(*target);
                require(std::any_of(a.begin(), a.end(), [&](uint16_t v) { return std::find(b.begin(), b.end(), v) != b.end(); }),
                        "A retail navigation link joins two triangles without a common vertex.");
            }
    }
    require(overlaps == 27472, "Retail navigation overlap table changed.");
    require(links && boundaries && !navigation.neighbor({0, 1}, 0), "Retail navigation edge links or boundary sentinel changed.");
    size_t points = 0;
    for (const auto& district : city.districts)
        for (const auto& point : district.spawnPoints) {
            const auto& group = city.spawnGroups.at(point.group);
            require(group.objectType == point.objectType && group.metatypes.size() == point.values.size() &&
                        std::equal(group.metatypes.begin(), group.metatypes.end(), point.values.begin()),
                    "Retail spawn point did not bind to its authored group.");
            ++points;
        }
    require(points == 3133, "Retail spawn point count changed.");
}

// The commands of the retail scripts through the typed readers.
void retailScriptCommands(FileSystemBase& assets)
{
    const auto program = loadCityScriptProgram(assets);
    std::array<size_t, 4> movements{};
    size_t conditions = 0, attacks = 0, tutorials = 0;
    bool payphoneFight = false, shopTutorial = false;
    for (const auto& script : program)
        for (const auto& command : script)
            switch (command.opcode) {
            case 25: case 26: case 34: case 35:
                ++movements.at(static_cast<size_t>(decodeCityScriptActorMovement(command).action));
                break;
            case 29: {
                const auto attack = decodeCityActorAttack(command);
                require(!attack.attacker.empty() && !attack.target.empty(), "ActorAttack without a name");
                payphoneFight |= attack.attacker == "Loco_00" && attack.target == "Player";
                ++attacks;
                break;
            }
            case 47: case 112:
                shopTutorial |= decodeCityScriptTutorial(command).title == 0x3072;
                ++tutorials;
                break;
            case 69: case 70: case 71: case 73: case 100: case 117: {
                const auto condition = decodeCityMissionCondition(command);
                require(condition && static_cast<uint32_t>(condition->type) == command.opcode &&
                            condition->target.empty() == (command.opcode == 73),
                        "A mission condition lost its type or target.");
                ++conditions;
                break;
            }
            default: require(!decodeCityMissionCondition(command), "A command that is no mission condition decoded as one.");
            }
    // Action order walkTo, runTo, runPath (35, 36 commands), walkPath (34, 12 commands).
    require(movements == std::array<size_t, 4>{264, 161, 36, 12}, "Retail actor destination/path command coverage changed.");
    require(attacks && tutorials && payphoneFight && shopTutorial, "The payphone fight or the weapon shop's tutorial is missing.");
    std::cout << "Retail script commands: 473 movements, " << conditions << " conditions, " << attacks << " attacks, "
              << tutorials << " tutorials\n";
}

// OG-468: PlayerTest::Respawn's candidates in the retail data: GameObjectManager list 2's metatype-125 objects in load order
// (cityparts districts in index order, records in file order).
void respawnTargets(const CityAssets& city)
{
    require(city.metatypes.find("Respawn") == 125, "metatypes.gmap does not give Respawn metatype 125.");
    const auto targets = loadCityRespawnTargets(city);
    struct Expected {
        const char* name;
        std::array<float, 3> position;
        float yaw;
    };
    const std::array<Expected, 8> expected{{
        {"Respawn_00", {-46599, -30971, 682}, 0},  {"Respawn_01", {-25132, -26798, -10}, 40},
        {"Respawn_00", {860, -17404, 116}, 80},    {"Respawn_01", {16004, -39990, 110}, -90},
        {"Respawn_00", {54641, 7874, 67}, 180},    {"Respawn_01", {39531, -21234, -1392}, 0},
        {"Respawn_00", {-28374, -1378, 1358}, 166}, {"Respawn_Prison01", {187409, 8958, 9}, -90},
    }};
    require(targets.size() == expected.size(), "The retail city does not have eight list-2 Respawn objects.");
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        require(target.actor == expected[i].name && target.position == expected[i].position &&
                    target.rotationDegrees == std::array<float, 3>{0, 0, expected[i].yaw} && target.playerTeleport,
                "A retail Respawn object is out of list order or has the wrong pose.");
        // Each sits on the ground: Marker +72 / +76 name a heightmap triangle (cityTransformationTriangle).
        require(target.targetMaterial < 60000, "A retail Respawn object has no heightmap reference.");
    }
    // The prison marker is nearest to the prison; a point between two markers takes the strictly nearer one.
    require(cityNearestRespawnTarget(targets, {187000, 9000, 0}) == size_t{7}, "Respawn did not pick the prison.");
    require(cityNearestRespawnTarget(targets, {0, -17000, 0}) == size_t{2}, "Respawn did not pick suburbs Respawn_00.");
    std::cout << "OG-468: PlayerTest::Respawn's eight list-2 metatype-125 targets load in GameObjectManager order\n";

    // OG-471: a synthetic district (heap fixture, the retail metatypes.gmap catalogue) with metatype-125 records outside
    // list 2, which the retail data has none of: getObjectList(2) (0x304ace) never walks a list-1 object or a SpawnPoint
    // (GameObjectManager::Load links none), and a list-2 object of another metatype fails `cmp #0x7d` (0x304af2).
    const auto synthetic = std::make_unique<CityAssets>();
    synthetic->metatypes = city.metatypes;
    std::vector<unsigned char> bytes;
    const auto word = [](std::vector<unsigned char>& out, int32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<unsigned char>(static_cast<uint32_t>(value) >> shift));
    };
    const auto text = [&](std::vector<unsigned char>& out, const std::string& value) {
        word(out, static_cast<int32_t>(value.size()));
        out.insert(out.end(), value.begin(), value.end());
    };
    // A type-10 marker record: GameObjectBasic (name, objectFields, model, node, pool, position, rotation, scale), then
    // Structs::Marker +72 / +76.
    const auto marker = [&](int32_t type, const std::string& name, int32_t list, std::array<int32_t, 3> position) {
        std::vector<unsigned char> record;
        word(record, type);
        text(record, name);
        for (const auto field : std::array<int32_t, 4>{3, list, 400, -1}) word(record, field);
        text(record, "");
        text(record, "");
        word(record, 0);
        for (const auto coordinate : position) word(record, coordinate);
        for (int i = 0; i < 3; ++i) word(record, 0);
        for (int i = 0; i < 3; ++i) word(record, 100);
        word(record, 0);
        word(record, 0);
        word(bytes, static_cast<int32_t>(record.size()));
        bytes.insert(bytes.end(), record.begin(), record.end());
    };
    word(bytes, 4);
    marker(10, "Respawn_List1", 1, {100, 0, 0});     // metatype 125 in list 1: nearest, never a candidate
    marker(9, "Respawn_SpawnPoint", 2, {50, 0, 0});  // a SpawnPoint: GameObjectManager::Load returns NULL
    marker(10, "Respawn_List2", 2, {9000, 0, 0});    // the one candidate
    marker(10, "Checkpoint_List2", 2, {10, 0, 0});   // list 2, another metatype
    require(city.metatypes.find("Checkpoint_List2") != 125, "The synthetic district's non-Respawn name is metatype 125.");
    synthetic->districts.emplace_back();
    synthetic->districts.back().objectsPath = "og471/synthetic_objects.gmap";
    synthetic->districts.back().objects = std::move(bytes);
    const auto listTwo = loadCityRespawnTargets(*synthetic);
    require(listTwo.size() == 1 && listTwo[0].actor == "Respawn_List2" &&
                listTwo[0].position == std::array<float, 3>{9000, 0, 0},
            "PlayerTest::Respawn's teleport took a metatype-125 object outside GameObjectManager list 2, a SpawnPoint, or "
            "a list-2 object of another metatype.");
    require(cityNearestRespawnTarget(listTwo, {0, 0, 0}) == size_t{0}, "Respawn did not pick the list-2 object.");
    std::cout << "OG-471: a synthetic district's list-1 Respawn, SpawnPoint and other-metatype records are no teleport "
                 "target\n";
}
}

int main(int argc, char** argv)
{
    try {
        materialLoader();
        materialModes();
        lodGroups();
        actorMovementCommands();
        protectionRules();
        transformationTriangles();
        angleAxisQuaternion();
        cinematicBars();
        nearestRespawnTarget();
        std::cout << "Scene data: materials, modes, LOD groups, commands, conditions, bars and respawn choice passed.\n";
        if (argc == 3 && std::string(argv[1]) == "--assets") {
            ResourceFileSystem assets(argv[2]);
            retailScenes(assets);
            retailCarLights(assets);
            retailVehicleEffects(assets);
            retailScriptCommands(assets);
            const auto city = std::make_unique<CityAssets>(loadCityAssets(assets));
            retailWorldTables(assets, *city);
            respawnTargets(*city);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
