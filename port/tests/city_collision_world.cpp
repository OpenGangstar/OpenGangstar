// city_collision_test (OG-448 split): collision and walls, ground, navigation, spawning, scenes, materials, particles.
#include "bres_texture.h"
#include "city_collision_fixture.h"
#include "retail_vehicle.h" // OG-659: retailVehicleMultiply

namespace city_collision {
void walkAndSlide()
{
    CityOpening world;
    world.runSpeed = 140;
    CityActor player{};
    player.name = "Player";
    player.position = {-150, 0, 0};
    world.actors.push_back(player);
    auto terrain = flatTerrain();
    terrain.walls = {
        {{{0, -2000, 0}, {0, 2000, 0}, {0, 2000, 200}}},
        {{{0, -2000, 0}, {0, 2000, 200}, {0, -2000, 200}}}
    };

    CityPlayback playback;
    for (int i = 0; i < 100; ++i) playback.walk(world, terrain, {-1, 0}, 20, {0, -1, 0});
    const auto atWall = playback.player->position;
    require(atWall[0] <= -28 && atWall[0] > -32, "Player crossed or stopped too far from a wall.");

    for (int i = 0; i < 20; ++i) playback.walk(world, terrain, {-1, 1}, 20, {0, -1, 0});
    require(playback.player->position[0] <= -28 && playback.player->position[1] < -30,
            "Player could not slide along a wall.");

    for (auto& wall : terrain.walls)
        for (auto& vertex : wall) vertex[2] -= 250;
    for (int i = 0; i < 40; ++i) playback.walk(world, terrain, {-1, 0}, 20, {0, -1, 0});
    require(playback.player->position[0] > 0, "Obstacle below the deck blocked movement.");
}

void simulateParticles()
{
    // The simulation is the original irr::ps port (retail_particles_test compares it with original
    // execution); this checks the city billboard adapter over one retail-shaped particle.
    RetailParticleSettings settings;
    settings.maxParticles = 2;
    settings.birthRate = 10;
    settings.life = 1;
    settings.targetSize = 20;
    settings.speed = 10;
    settings.direction = {0, 0, 0.5f};
    RetailParticleSystem system(settings);
    const CityParticleFrame origin{{0, 0, 50}};
    const auto world = cityParticleWorld(origin);
    system.worldMatrix = &world;
    system.update(0.05f);
    require(system.particles().empty(), "Fractional particle birth was rounded up.");
    system.update(0.1f);
    require(system.particles().size() == 1, "Original fractional birth accumulation changed.");
    const auto particles = cityParticles(system);
    require(particles.size() == 1, "City particle view lost the live particle.");
    // OG-160: getRenderData quads expanded through their indices {0, 1, 2, 0, 2, 3}; the view
    // matrix's first two columns span the billboard (Irrlicht CMatrix4 element order).
    constexpr std::array<float, 16> view{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<RetailParticleVertex> source;
    std::vector<uint16_t> indices;
    system.renderData(view, 0xff102030u, source, indices);
    std::array<CityVertex, 6> quad{};
    require(poseCityParticles(system, view, 0xff102030u, quad.data()) == 6 && indices.size() == 6,
            "Particle billboard did not expand to two triangles.");
    for (size_t i = 0; i < quad.size(); ++i)
        require(quad[i].position == source[indices[i]].position && quad[i].uv == source[indices[i]].uv &&
                quad[i].normal == source[indices[i]].normal &&
                quad[i].color == retailMaterialRgba(source[indices[i]].color),
                "Particle billboard vertex did not come from the original render data.");
    require(quad[0].color == retailMaterialRgba(0xff102030u), "Untracked particle lost the material color.");
    system.update(0.4f);
    require(system.particles().size() == 2, "Particle limit was exceeded.");
    system.settings.birthRate = 0;
    system.update(2.f);
    require(system.particles().empty(), "Expired particles were not removed.");
}

void verifyIndexedMaterialLoader()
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
    } temporary{fs::temp_directory_path() / ("OpenGangstar-materials-" +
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

void verifyMaterialModes()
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
    CitySurface near{}, far{};
    near.node = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{2, 0, 0}});
    far.node = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{3, 0, 0}});
    require(cityTransparentSurfaceBefore(far, near, {}) && !cityTransparentSurfaceBefore(near, far, {}),
            "Transparent node ordering must use descending squared origin distance.");
    near.node->cameraOffset = 6;
    require(cityTransparentSurfaceBefore(near, far, {}), "Transparent sorting lost the original camera-offset bias.");
    far.node->renderingLayer = 1;
    require(cityTransparentSurfaceBefore(far, near, {}), "Rendering layer must precede transparent distance.");
    near.node = far.node;
    near.materialMode = Mode::alphaChannel;
    far.materialMode = Mode::additive;
    require(cityTransparentSurfaceBefore(near, far, {}), "Equal-distance material ties lost the original mode-hash prefix.");
    near.materialMode = Mode::textureVertexAlpha;
    require(cityTransparentSurfaceBefore(near, far, {}) && !cityTransparentSurfaceBefore(far, near, {}),
            "Native material identity ordering must remain strict for mode prefixes separated by INT32_MIN.");
    std::vector<CitySurface> ties;
    for (const auto mode : {Mode::solid, Mode::lightmap, Mode::reflection, Mode::additive, Mode::alphaChannel,
                            Mode::alphaReference, Mode::transparentReflection, Mode::textureVertexAlpha})
        for (const auto* texture : {"a.tga", "b.tga"}) {
            auto surface = near;
            surface.materialMode = mode;
            surface.texture = texture;
            ties.push_back(std::move(surface));
        }
    const auto before = [](const auto& a, const auto& b) { return cityTransparentSurfaceBefore(a, b, {}); };
    for (const auto& a : ties) {
        require(!before(a, a), "Transparent material tie ordering must be irreflexive.");
        for (const auto& b : ties) {
            require(!before(a, b) || !before(b, a), "Transparent material tie ordering must be antisymmetric.");
            for (const auto& c : ties)
                require(!before(a, b) || !before(b, c) || before(a, c),
                        "Transparent material tie ordering must be transitive.");
        }
    }
}

void checkSpawnRules()
{
    const CitySpawnGroup car{3, {7, 9, 38}}, civilian{5, {7, 9, 48}};
    const CitySpawnGroup parked{11, {7, 9}}, prisoner{16, {7, 9}};
    CitySpawnPool pool({{1, car}, {2, civilian}, {3, parked}, {4, prisoner}});
    require(pool.capacity() == 11 && !pool.acquire(255), "Retail spawn pool allocated an unexpected metatype.");
    const auto firstCop = pool.acquire(38);
    const auto secondCop = pool.acquire(38);
    const auto thirdCop = pool.acquire(38);
    require(firstCop && secondCop && thirdCop && !pool.acquire(38) && pool.spawnedCops() == 3,
            "Retail police pool must contain three instances per present police metatype.");
    require(pool.release(*secondCop) && !pool.release(*secondCop) && pool.spawnedCops() == 2 &&
            pool.acquire(38) == secondCop && pool.spawnedCops() == 3,
            "Releasing a police instance did not return its slot and update the global count.");
    const auto alternate = pool.acquire(161);
    require(alternate && pool.spawnedCops() == 4 &&
            pool.release(*alternate) && pool.release(*firstCop) &&
            pool.release(*secondCop) && pool.release(*thirdCop) && pool.spawnedCops() == 0,
            "Retail pool lost the reserved alternate officer or active police count.");
    // OG-537: GameObjectManager::spawnNPCInVehicle's new FatCop (acquireNew: no pool object, s_spawnedCops unchanged), drawn
    // in an idle FatCop slot, and its SpawnPoint::releaseSpawnObject 0x306569 (the pool holds one more FatCop;
    // s_spawnedCops - 1 only when non-zero; nothing with all 256 pool entries taken).
    {
        CitySpawnPool crew({{1, car}, {2, civilian}, {3, parked}, {4, prisoner}}); // a fresh pool
        const auto crewSlot = crew.addSlots(48, 1);
        require(crewSlot == 11 && crew.capacity() == 12 && crew.pooled(48) == 3, "OG-537: the crew slot is not slot 11.");
        const auto policeCar = crew.acquire(38);
        const auto crewNpc = crew.acquireNew(48);
        require(policeCar && crewNpc && *crewNpc == 5 && crew.spawnedCops() == 1 && crew.pooled(48) == 3,
                "OG-537: spawnNPCInVehicle's new FatCop took a pool object or counted in s_spawnedCops.");
        require(crew.release(*crewNpc) && crew.pooled(48) == 4 && crew.spawnedCops() == 0,
                "OG-537: the crew's releaseSpawnObject did not join the pool and decrement s_spawnedCops.");
        require(crew.release(*policeCar) && crew.spawnedCops() == 0 && crew.pooled(38) == 3,
                "OG-537: releaseSpawnObject decremented a zero s_spawnedCops.");
        std::vector<size_t> officers;
        for (int i = 0; i < 4; ++i)
            if (const auto officer = crew.acquire(48)) officers.push_back(*officer);
        require(officers == std::vector<size_t>{5, 6, 7, 11} && crew.spawnedCops() == 4 && crew.pooled(48) == 0 &&
                    !crew.acquire(48) && !crew.acquireNew(48) && crew.meshShortfalls() == 0,
                "OG-537: the pool's fourth FatCop (the released crew) was not drawn in the crew slot.");
        for (const auto officer : officers) require(crew.release(officer), "OG-537: an officer was not released.");
        require(crew.spawnedCops() == 0 && crew.pooled(48) == 4, "OG-537: the officers did not return to the pool.");
        const auto seated = crew.acquireNew(48);
        for (int i = 0; i < 3; ++i) require(bool(crew.acquire(48)), "OG-537: a pooled FatCop was not drawn.");
        require(seated && crew.pooled(48) == 1 && !crew.acquire(48) && crew.meshShortfalls() == 1,
                "OG-537: a pooled FatCop without an idle slot to draw it was not counted.");
        for (size_t slot = 5; slot < 8; ++slot) crew.release(slot);
        crew.release(11);
        require(crew.pooled(48) == 5 && crew.spawnedCops() == 0, "OG-537: the FatCops did not return to the pool.");
        // The pool holds 13 objects (11 + the two released new FatCops); new objects fill its 256 entries.
        for (int i = 0; i < 256 - 13; ++i) {
            const auto made = crew.acquireNew(7);
            require(made && crew.release(*made), "OG-537: a new object was not drawn and released.");
        }
        require(crew.pooled(7) == 1 + 256 - 13, "OG-537: released new objects did not fill the pool.");
        const auto spare = crew.acquireNew(7);
        require(spare && crew.release(*spare) && crew.pooled(7) == 1 + 256 - 13,
                "OG-537: releaseSpawnObject joined a full pool (all 256 entries taken).");
    }
    CitySpawnTimer timer(car, 0);
    std::vector<int> calls;
    unsigned draw = 0;
    const auto random = [&]() {
        calls.push_back(-1);
        return draw++;
    };
    const auto spawn = [&](size_t, uint8_t metatype) { calls.push_back(metatype); };
    timer.advance(500, car, true, pool, 0, false, random, spawn);
    require(timer.remainingMs() == 0 && calls.empty(), "Spawn ran on the frame the timer expired.");
    timer.advance(16, car, true, pool, 0, false, random, spawn);
    require(calls == std::vector<int>{-1, 7, -1} && timer.remainingMs() == 2001,
            "Spawn attempt and respawn delay used the wrong random order.");
    calls.clear();
    timer.advance(3000, car, false, pool, 0, false, random, spawn);
    timer.advance(16, car, false, pool, 0, false, random, spawn);
    require(calls == std::vector<int>{-1} && timer.remainingMs() == 502,
            "Blocked spawn did not use the retry delay.");
    require(!pool.acquire(7), "Duplicate authored candidates created extra civilian slots.");
    CitySpawnTimer policeTimer(car, 0);
    const auto oddDraw = [] { return 1u; };
    calls.clear();
    policeTimer.advance(500, car, true, pool, 1, false, oddDraw, spawn);
    policeTimer.advance(16, car, true, pool, 1, false, oddDraw, spawn);
    require(calls == std::vector<int>{38} && pool.spawnedCops() == 1,
            "Spawn timer did not reserve the substituted police vehicle.");
    calls.clear();
    const auto evenDraw = [] { return 2u; };
    policeTimer.advance(3000, car, true, pool, 1, false, evenDraw, spawn);
    policeTimer.advance(16, car, true, pool, 1, false, evenDraw, spawn);
    require(calls.empty() && policeTimer.remainingMs() == 2002 && pool.spawnedCops() == 1,
            "A police spawn above the global cap changed the pool or respawn delay.");

    require(car.chooseForSpawn(1, 0, 1, false) == 38 &&
            civilian.chooseForSpawn(1, 0, 1, false) == 48 &&
            civilian.chooseForSpawn(1, 0, 1, true) == 161 &&
            parked.chooseForSpawn(1, 0, 1, false) == 9 &&
            prisoner.chooseForSpawn(1, 0, 1, false) == 9,
            "Wanted-level spawn substitution failed.");
    require(!car.chooseForSpawn(2, 1, 1, false) && !civilian.chooseForSpawn(2, 0, 0, true) &&
            car.chooseForSpawn(0, 0, 1, false) == 7,
            "Police cap or even-draw spawn selection changed.");
    require(car.spawnDelayMs(false, 500) == 500 && parked.spawnDelayMs(true, 1999) == 3999 &&
            civilian.spawnDelayMs(false, 999) == 1999 && prisoner.spawnDelayMs(true, 3000) == 5000,
            "Retail spawn delay bounds or modulo changed.");

    const std::array<float, 3> eye{10, 20, 30}, target{13, 24, 30};
    const auto moving = car.spawnCenters(eye, target, 55, 100.f);
    const auto walking = car.spawnCenters(eye, target, 55, 99.f);
    const auto parkedCenters = parked.spawnCenters(eye, target, 55, 100.f);
    const auto civilianCenters = civilian.spawnCenters(eye, target, 55, 100.f);
    require(std::abs(moving[0][0] - 2433.4f) < 0.01f && std::abs(moving[1][1] - 3940.f) < 0.01f &&
            std::abs(walking[0][0] - 1833.4f) < 0.01f && moving[0][2] == 55 && moving[1][2] == 55,
            "Retail moving-car spawn centers or speed threshold changed.");
    require(parkedCenters[0][0] == 1510.f && parkedCenters[1][1] == 3220.f &&
            civilianCenters[0][0] == 610.f && civilianCenters[1][1] == 1380.f &&
            civilian.spawnCenters(eye, eye, 55, std::nullopt)[0] == std::array<float, 3>{10, 20, 55},
            "Retail parked-car or civilian spawn centers changed.");

    CitySpawnPoint point{};
    CitySpawnContext context{{2500, 0, 0}, {3200, 0, 0}, {2, 2, 1, 0}};
    require(parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Spawn radius boundaries or moving vehicle gate changed.");
    context.traffic = CitySpawnTraffic{0, {0, -3000, 0}, {0, -1, 0}, 0};
    require(car.canSpawn(point, context), "Eligible moving vehicle was rejected.");
    context.traffic->actorSpeed = 30;
    require(!car.canSpawn(point, context), "A spawn separating from the faster actor was accepted.");
    context.traffic->roadFlags = 0x80;
    require(car.canSpawn(point, context), "The road speed bits did not affect the traffic check.");
    point.rotation[2] = 180;
    require(!car.canSpawn(point, context), "The spawn point's heading was ignored.");
    point.rotation[2] = 0;
    context.activeCounts[2] = 2;
    require(!parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Spawn class and global population caps were not enforced.");
    context.activeCounts[2] = 1;
    context.nearbyObjects = {
        CitySpawnNeighbor{{1, 0, 0}, 6, 1},
        CitySpawnNeighbor{{1, 0, 0}, 3, 0},
        CitySpawnNeighbor{{1000, 0, 0}, 5, 1}
    };
    require(parked.canSpawn(point, context) && car.canSpawn(point, context),
            "Checkpoint, inactive object, or radius boundary blocked spawning.");
    context.nearbyObjects.back().position = {999, 0, 5000};
    require(!parked.canSpawn(point, context) && !car.canSpawn(point, context),
            "Active object in the horizontal radius did not block vehicle spawning.");
    context.outerCenter = {3000, 0, 0};
    context.innerCenter = {2000, 0, 299};
    require(civilian.canSpawn(point, context), "Civilian spawn radius or clearance changed.");
    context.innerCenter[2] = 300;
    require(!civilian.canSpawn(point, context), "Spawn height cutoff is exclusive.");
}

// OG-659: every kind of placement faces as the original's SetRotation of the same authored degrees does.
namespace {
RetailSceneMatrix originalSceneMatrix(const std::array<float, 3>& degrees)
{
    constexpr float radians = 0.017453292f;
    CityNode node{};
    node.parent = -1;
    node.scale = {1, 1, 1};
    node.rotation = retailSceneEulerQuaternion(degrees[0] * radians, degrees[1] * radians, degrees[2] * radians);
    return retailSceneRelative(node);
}
std::array<float, 3> originalFront(const std::array<float, 3>& degrees) // LevelObject::GetFront 0x31782d
{
    const auto m = originalSceneMatrix(degrees);
    return {-m[4], -m[5], -m[6]};
}
void requireFacing(float poseYaw, const std::array<float, 3>& front, const char* kind, float authored)
{
    const float yaw = poseYaw * 0.017453292f;
    if (std::abs(std::sin(yaw) - front[0]) > 1e-4f || std::abs(-std::cos(yaw) - front[1]) > 1e-4f)
        throw std::runtime_error(std::string("OG-659: a ") + kind + " authored at yaw " + std::to_string(authored) +
                                 " faces (" + std::to_string(std::sin(yaw)) + ", " + std::to_string(-std::cos(yaw)) +
                                 "), the original (" + std::to_string(front[0]) + ", " + std::to_string(front[1]) + ").");
}
} // namespace

void checkAuthoredYaw()
{
    const auto terrain = flatTerrain();
    CitySpawnMesh mesh{0, 0, 0, std::make_shared<CityActor>(CityActor{"Spawn", {}, {}, {}, {1, 1, 1}}), {}, {}, {}, {}};
    for (const float t : {30.f, 90.f, -90.f, 135.f, -175.f, 0.f, 180.f}) {
        const std::array<float, 3> authored{0, 0, t};
        const auto front = originalFront(authored);
        // The ARM's result (OG-646 review, emu.out): (-sin t, -cos t).
        require(std::abs(front[0] + std::sin(t * 0.017453292f)) < 1e-5f &&
                    std::abs(front[1] + std::cos(t * 0.017453292f)) < 1e-5f && std::abs(front[2]) < 1e-6f,
                "OG-659: retailSceneRelative does not face an authored yaw to (-sin t, -cos t).");
        require(poseAuthoredYaw(authoredPoseYaw(t)) == t, "OG-659: the conversion is not its own inverse.");

        // SpawnPoint objects: a parked car (11), traffic (3), a pedestrian (5); the pose, and the drawn root's -Y axis.
        for (const auto& [type, kind] : {std::pair{11, "parked car"}, {3, "traffic car"}, {5, "pedestrian"}}) {
            CitySpawnPoint point{};
            point.objectType = type;
            point.position = {200, 300, 40};
            point.rotation = authored;
            const auto pose = citySpawnPointPose(point, terrain);
            require(pose && pose->position == std::array<float, 3>{200, 300, 0} && pose->groundTriangle,
                    "OG-659: a SpawnPoint's pose is not on its ground.");
            requireFacing(pose->yaw, front, kind, t);
            const auto root = citySpawnRootMatrix(mesh, pose->position, authoredPoseRotation(point.rotation));
            require(std::abs(-root[4] - front[0]) < 1e-4f && std::abs(-root[5] - front[1]) < 1e-4f,
                    "OG-659: a SpawnPoint object is not drawn facing as the original.");
        }

        // Traffic: canSpawn's closing speed uses the point's own front. An actor on the side the car drives to across
        // the X axis accepts it, one on the other side does not; a mirrored front swaps the two.
        if (std::abs(front[0]) > 0.05f) {
            const CitySpawnGroup traffic{3, {7}};
            CitySpawnPoint point{};
            point.rotation = authored;
            CitySpawnContext context{{2500, 0, 0}, {3200, 0, 0}, {2, 2, 1, 0}};
            const float ahead = front[0] > 0 ? 3000.f : -3000.f;
            context.traffic = CitySpawnTraffic{0, {ahead, 0, 0}, {0, -1, 0}, 0};
            require(traffic.canSpawn(point, context), "OG-659: canSpawn refused a traffic car that drives to the actor.");
            context.traffic->actorPosition = {-ahead, 0, 0};
            require(!traffic.canSpawn(point, context), "OG-659: canSpawn accepted a traffic car that drives away.");
        }

        // Mission actors: a script's NPC, a staged car, the placed Player.
        {
            auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
            auto playback = std::make_unique<CityPlayback>();
            playback->spawnFightOpponent(*opening, terrain, {0, "Loco_00", {100, 0, 0}, authored, true}, false);
            requireFacing(playback->locoOpponents.at("Loco_00").pose.yaw, front, "mission NPC", t);
            CityMissionCinematic scene;
            scene.placements.push_back({0, "Car", {0, 0, 0}, authored, true});
            const auto staged = cityStagedVehiclePose(scene, "Car", terrain, 0);
            require(staged.has_value(), "OG-659: no staged car.");
            requireFacing(staged->yaw, front, "staged mission car", t);
            opening->actors.back().rotationDegrees = authored; // the Player
            auto walker = std::make_unique<CityPlayback>();
            walker->walk(*opening, terrain, {0, 0}, 16, {0, -1, 0});
            requireFacing(walker->player->yaw, front, "placed Player", t);
            // Sniper D / an FPS drag to the right (a positive angle): GetRotation() * quaternion(0, 0, angle) is the
            // authored yaw plus the angle, and turns the front to the player's right (front x up).
            walker->rotatePlayer(*opening, 10 * 0.017453292f);
            const auto turned = originalFront({0, 0, t + 10});
            require(turned[0] * front[1] - turned[1] * front[0] > 0.1f, "OG-659: a positive aim angle is not to the right.");
            requireFacing(walker->player->yaw, turned, "Player aiming 10 degrees to the right", t);
        }

        // A marker teleport (PlayerTest::teleportTo 0x304895): the pose and the stored facing are the same direction.
        {
            CityCinematicPlacement target{0, "Player", {0, 0, 0}, authored, true};
            target.playerTeleport = true;
            auto playback = std::make_unique<CityPlayback>();
            playback->setTeleportedPlayerRotation(cityTeleportTarget(target).rotation);
            requireFacing(playback->player->yaw, front, "teleported Player", t);
            playback->storeTeleportedPlayerFacing();
            require(std::abs(playback->playerFacing[0] - front[0]) < 1e-4f &&
                        std::abs(playback->playerFacing[1] - front[1]) < 1e-4f,
                    "OG-659: teleportTo's stored facing is not GetFront of the marker's rotation.");
        }

        // A checkpoint's drawn model: the vertex 100 cm along the model's front.
        {
            CityCheckpoint checkpoint{};
            checkpoint.position = {10, 20, 30};
            checkpoint.rotationDegrees = authored;
            checkpoint.scale = {1, 1, 1};
            checkpoint.animation = CityAnimationClip{"marker", 1000, {}};
            auto& node = checkpoint.model.nodes.emplace_back();
            node.parent = -1;
            node.rotation = {0, 0, 0, 1};
            node.scale = {1, 1, 1};
            std::array<CityVertex, 1> vertices{};
            poseCityCheckpoint(checkpoint, {CityCheckpointMesh{0, 0, {{0, -100, 0}}, {}, nullptr}}, 0, vertices.data());
            require(std::abs(vertices[0].position[0] - (10 + 100 * front[0])) < 1e-2f &&
                        std::abs(vertices[0].position[1] - (20 + 100 * front[1])) < 1e-2f,
                    "OG-659: a checkpoint model is not drawn facing as the original.");
        }
    }

    // The five records with an X or Y tilt: the drawn root is the original scene matrix, element by element.
    for (const std::array<float, 3>& authored : {std::array<float, 3>{-1, 1, 144}, {-1, 1, 149}, {-180, 25, 175},
                                                 {159, 0, -85}, {30, -20, 50}}) {
        const auto original = originalSceneMatrix(authored);
        const auto drawn = citySpawnRootMatrix(mesh, {0, 0, 0}, authoredPoseRotation(authored));
        for (size_t i = 0; i < 12; ++i)
            require(std::abs(original[i] - drawn[i]) < 1e-4f, "OG-659: a tilted authored rotation is not drawn as the original.");
        const auto front = originalFront(authored);
        const float length = std::hypot(front[0], front[1]);
        requireFacing(authoredPoseHeading(authored), {front[0] / length, front[1] / length, 0}, "tilted character", authored[2]);
        const auto opening = std::make_unique<CityOpening>(meleeTestOpening(0));
        auto playback = std::make_unique<CityPlayback>();
        playback->spawnFightOpponent(*opening, terrain, {0, "Loco_00", {100, 0, 0}, authored, true}, false);
        requireFacing(playback->locoOpponents.at("Loco_00").pose.yaw, {front[0] / length, front[1] / length, 0},
                      "mission NPC at a tilted marker", authored[2]);
    }

    // chassisTilt against Vehicle::stepPhysic 0x3116dd: root = yaw * pitch(forwardAngle, X) * roll(-rightAngle, Y), the
    // angles positive with the front / right wheels higher. A car authored at yaw 135 stands on a 1 in 10 slope that rises
    // to its front, then to its right.
    for (const bool side : {false, true}) {
        constexpr float grade = 0.1f;
        const std::array<float, 3> authored{0, 0, 135};
        const auto m = originalSceneMatrix(authored);
        const std::array<float, 2> front{-m[4], -m[5]}, right{-m[0], -m[1]}, up = side ? right : front;
        CityActor car{};
        car.rotationDegrees = authored;
        car.scale = {1, 1, 1};
        car.suspension = CityVehicleSuspension{10, 100, 1, 10, 10};
        CityTerrain slope = flatTerrain();
        for (auto& triangle : slope.ground)
            for (auto& vertex : triangle) vertex[2] = grade * (vertex[0] * up[0] + vertex[1] * up[1]);
        std::vector<CityWheelRange> wheels;
        for (const bool isFront : {true, false})
            for (const bool left : {true, false}) {
                const float along = isFront ? 150.f : -150.f, across = left ? -80.f : 80.f;
                wheels.push_back({0, 0, {along * front[0] + across * right[0], along * front[1] + across * right[1], 0}, 40,
                                  isFront, left});
            }
        CityVehiclePose pose{{0, 0, 0}, authoredPoseYaw(authored[2])};
        updateCityVehicleSuspension(car, pose, wheels, slope, 16);
        const float angle = std::atan(grade);
        const auto yaw = retailSceneAngleAxisQuaternion(authored[2] * 0.017453292f, {0, 0, 1});
        const auto pitch = retailSceneAngleAxisQuaternion(side ? 0.f : angle, {1, 0, 0});
        const auto roll = retailSceneAngleAxisQuaternion(side ? -angle : 0.f, {0, 1, 0});
        CityNode node{};
        node.parent = -1;
        node.scale = {1, 1, 1};
        node.rotation = retailVehicleMultiply(retailVehicleMultiply(yaw, pitch), roll);
        const auto original = retailSceneRelative(node);
        const auto drawn = citySpawnRootMatrix(mesh, {0, 0, 0}, {pose.chassisTilt[0], pose.chassisTilt[1], pose.yaw});
        for (size_t i = 0; i < 12; ++i)
            require(std::abs(original[i] - drawn[i]) < 1e-3f, "OG-659: chassisTilt is not Vehicle::stepPhysic's root rotation.");
        require(std::abs((side ? drawn[2] : drawn[6]) + std::sin(angle)) < 1e-3f, "OG-659: the slope fixture does not tilt the car.");
    }
    std::cout << "OG-659: parked cars, traffic, pedestrians, mission actors, teleports, checkpoints and tilts face as "
                 "the original's SetRotation.\n";
}

void checkSpawnScheduler()
{
    CityAssets city;
    city.spawnGroups.emplace(1, CitySpawnGroup{3, {7, 38}});
    city.districts.resize(1);
    auto& point = city.districts.front().spawnPoints.emplace_back();
    point.group = 1;
    CityNavigation navigation;
    navigation.buffers.resize(1);
    navigation.buffers.front().roadFlags = {0x80};
    const auto draw = [] { return 1u; };
    CitySpawnScheduler scheduler(city, navigation, draw);
    const CityBounds excluded{{1, 1, 1}, {2, 2, 2}}, included{{0, 0, 0}, {2, 2, 2}};
    const CityCameraPose camera{{0, -6000, 0}, {0, -5999, 0}};
    CitySpawnContext context{};
    context.traffic = CitySpawnTraffic{0, {0, -3000, 0}, {0, -1, 0}, 30};
    std::vector<size_t> slots;
    const auto spawn = [&](size_t slot, uint8_t model, const CitySpawnPoint& location) {
        require(model == 38 && location.group == 1, "Spawn used the wrong point or wanted-level metatype.");
        slots.push_back(slot);
        return slots.size() > 1;
    };
    scheduler.advance(5000, excluded, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    scheduler.advance(501, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.empty(), "Spawn timer advanced outside the visibility query or on the expiry tick.");
    scheduler.advance(16, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.size() == 1, "Moving spawn did not use the authored road flag.");
    scheduler.advance(2001, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    scheduler.advance(16, included, camera, 0, std::nullopt, context, 1, false, draw, spawn);
    require(slots.size() == 2 && slots[0] == slots[1] && scheduler.release(slots.back()),
            "A rejected spawn did not return the slot or police capacity.");
}

// OG-470: SpawnPoint::UpdateSpawnCenters 0x307101's inputs at the top of GS3DStuff::update (CitySpawnCenters::capture)
// and GS3DStuff::checkForDespawn 0x2dd0c1's distance test over those centres (CitySpawnCenters::despawns). The
// renderer captures them before the frame's player, vehicle and camera updates and despawns there (vulkan.cpp
// captureCitySpawnFrame); canSpawn reads the same centres later in the frame.
void checkSpawnFrameCenters()
{
    const auto camera = std::make_unique<CityCameraPose>(CityCameraPose{{0, 0, 0}, {0, 100, 0}});
    const auto player = std::make_unique<CityPlayerPose>(CityPlayerPose{{10, 20, 55}, 0});
    const auto car = std::make_unique<CityVehiclePose>();
    car->position = {0, 0, 70};
    car->yaw = 0;
    car->speed = -150; // reversing: UpdateSpawnCenters reads GetSpeed, which has no sign
    car->occupied = true;

    // Seated: the car's z and speed (>= 100: the cars' 1000 cm lead).
    const auto seated = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *player, car.get()));
    require(seated->camera.eye == camera->eye && seated->camera.target == camera->target && seated->height == 70 &&
                seated->vehicleSpeed == std::optional<float>{150.f},
            "UpdateSpawnCenters' inputs are not the seated car's z and speed.");
    // The car outer centre is (0, 3900 + 1000, 70); a car despawns at 32397042 cm^2 (5691.84 cm) and beyond.
    require(!seated->despawns(3, {0, 4900 + 5691, 70}) && seated->despawns(3, {0, 4900 + 5692, 70}) &&
                seated->despawns(3, {0, 4900 - 5692, 70}) && !seated->despawns(3, {4000, 4900, 70 + 4000}),
            "checkForDespawn's car distance or the moving car's lead changed.");
    // The civilian outer centre has no lead: (0, 1700, 70); a pedestrian despawns at 9000000 cm^2 (3000 cm).
    require(!seated->despawns(5, {0, 1700 + 2999, 70}) && seated->despawns(5, {0, 1700 + 3000, 70}) &&
                seated->despawns(5, {0, 1700, 70 + 3000}),
            "checkForDespawn's civilian distance changed.");

    // On foot (the car empty, or none): the player's z, no speed, no lead.
    car->occupied = false;
    const auto walking = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *player, car.get()));
    const auto none = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *player, nullptr));
    require(walking->height == 55 && !walking->vehicleSpeed && none->height == 55 && !none->vehicleSpeed,
            "UpdateSpawnCenters' inputs on foot are not the player's z.");
    require(!walking->despawns(3, {0, 3900 + 5691, 55}) && walking->despawns(3, {0, 3900 + 5692, 55}),
            "The car outer centre on foot has a lead.");
    // A slow seated car (below 100) has no lead either.
    car->occupied = true;
    car->speed = 99;
    const auto slow = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *player, car.get()));
    require(slow->vehicleSpeed == std::optional<float>{99.f} && walking->despawns(3, {0, 3900 + 5692, 55}) &&
                !slow->despawns(3, {0, 3900 + 5691, 70}) && slow->despawns(3, {0, 3900 + 5692, 70}),
            "A car below 100 got the cars' lead.");
    // The centres are the captured camera's: a later camera move does not move them.
    camera->eye = {100000, 0, 0};
    camera->target = {100000, 100, 0};
    require(!seated->despawns(3, {0, 4900 + 5691, 70}), "CitySpawnCenters did not keep the captured camera.");
    // OG-473: outerCenter is the centre despawns tests (the released production car reads the car centre from it).
    const auto carCenter = seated->outerCenter(3), civilianCenter = seated->outerCenter(5);
    require(carCenter == std::array<float, 3>{0, 4900, 70} && civilianCenter == std::array<float, 3>{0, 1700, 70} &&
                walking->outerCenter(3) == std::array<float, 3>{0, 3900, 55},
            "CitySpawnCenters::outerCenter is not s_outterCenterCar / s_outterCenterCiv.");
}

// OG-477: GS3DStuff::update's list-0 pass over the SpawnPoint slots (walkCitySpawnObjects) and checkForDespawn's keeps for
// a SpawnPoint object (CitySpawnCenters::checkForDespawn).
void checkSpawnListZeroWalk()
{
    struct Slot { bool occupied, despawns, visible; int32_t type; };
    auto slots = std::make_unique<std::vector<Slot>>(std::vector<Slot>{
        {true, false, true, 5},  // 0: kept pedestrian: its Update right after its own check
        {false, false, true, 5}, // 1: empty
        {true, true, true, 5},   // 2: despawned pedestrian: no Update
        {true, false, true, 3},  // 3: kept car: s_vehicles, no Update in the walk
        {true, false, false, 5}, // 4: hidden node: no Update (vt+0x48)
        {true, false, false, 3}, // 5: hidden car: not in s_vehicles either
        {true, true, true, 3},   // 6: despawned car
        {true, false, true, 5},  // 7: kept pedestrian
    });
    auto calls = std::make_unique<std::vector<std::string>>();
    CitySpawnWalkHooks hooks;
    hooks.occupied = [&](size_t slot) { return (*slots)[slot].occupied; };
    hooks.despawn = [&](size_t slot) { calls->push_back("check" + std::to_string(slot)); return (*slots)[slot].despawns; };
    hooks.nodeVisible = [&](size_t slot) { return (*slots)[slot].visible; };
    hooks.objectType = [&](size_t slot) { return (*slots)[slot].type; };
    hooks.update = [&](size_t slot) { calls->push_back("update" + std::to_string(slot)); };
    const auto vehicles = walkCitySpawnObjects(slots->size(), hooks);
    const std::vector<std::string> expected{"check0", "update0", "check2", "check3", "check4", "check5", "check6",
                                            "check7", "update7"};
    require(*calls == expected, "The list-0 walk did not update each kept visible pedestrian right after its own check, "
                                "in slot order, or updated a despawned, hidden or vehicle object.");
    require(vehicles == std::vector<size_t>{3}, "s_vehicles is not the kept visible cars in walk order.");
    // checkForDespawn: a live player car is kept anywhere; a dead one despawns by distance like any car.
    const auto camera = std::make_unique<CityCameraPose>(CityCameraPose{{0, 0, 0}, {0, 100, 0}});
    const auto player = std::make_unique<CityPlayerPose>(CityPlayerPose{{0, 0, 0}, 0});
    const auto centers = std::make_unique<CitySpawnCenters>(CitySpawnCenters::capture(*camera, *player, nullptr));
    const auto car = centers->outerCenter(3), civilian = centers->outerCenter(5);
    const std::array<float, 3> farCar{car[0], car[1] + 6000, car[2]}, nearCar{car[0], car[1] + 100, car[2]};
    const std::array<float, 3> farWalker{civilian[0], civilian[1] + 3001, civilian[2]};
    require(!centers->checkForDespawn(3, farCar, true, false), "A live player SpawnPoint car was despawned.");
    require(centers->checkForDespawn(3, farCar, true, true), "A dead player SpawnPoint car kept the player-car keep.");
    require(!centers->checkForDespawn(3, nearCar, true, true), "A dead player car within the car centre was despawned.");
    require(centers->checkForDespawn(3, farCar, false, false) && !centers->checkForDespawn(3, nearCar, false, true),
            "A SpawnPoint car's despawn is not the car distance test.");
    require(centers->checkForDespawn(5, farWalker, true, false) && !centers->checkForDespawn(5, civilian, false, false),
            "The player-car keep applied to a pedestrian, or the pedestrian distance test moved.");
    // OG-509: +4 bit 0x800 (a faded wreck, Vehicle::Update 0x313b56) despawns at once (0x2dd10e), within the car centre too;
    // a live player car keeps its keep first (0x2dd264 returns before the 0x800 test).
    require(centers->checkForDespawn(3, nearCar, false, true, 0x800u) && centers->checkForDespawn(3, nearCar, true, true, 0x847u) &&
                !centers->checkForDespawn(3, nearCar, false, true, 0x47u) && !centers->checkForDespawn(3, farCar, true, false, 0x800u),
            "GS3DStuff::checkForDespawn's +4 0x800 test is not 0x2dd10e's.");
    bool threw = false;
    try { centers->checkForDespawn(12, farCar, false, false); } catch (const std::logic_error&) { threw = true; }
    require(threw, "checkForDespawn took a SpawnPoint object of an unmodelled s_type.");
}

// OG-480: list 0 in Add order (walkCityListZero): GameObjectList::Add 0x314b0c appends, so a fight NPC enabled after
// a pedestrian spawned is updated after it, the SpawnPoint objects go in spawn order, not slot order, and equal sequences
// keep the caller's order. The pedestrian walk's elapsed time is the frame time clamped to 0..250 ms.
void checkListZeroAddOrder()
{
    struct Slot { bool occupied, despawns; int32_t type; };
    auto slots = std::make_unique<std::vector<Slot>>(std::vector<Slot>{
        {true, false, 5}, {true, false, 3}, {true, false, 5}, {false, false, 5}, {true, true, 5}});
    auto calls = std::make_unique<std::vector<std::string>>();
    CitySpawnWalkHooks hooks;
    hooks.occupied = [&](size_t slot) { return (*slots)[slot].occupied; };
    hooks.despawn = [&](size_t slot) { calls->push_back("check" + std::to_string(slot)); return (*slots)[slot].despawns; };
    hooks.nodeVisible = [](size_t) { return true; };
    hooks.objectType = [&](size_t slot) { return (*slots)[slot].type; };
    hooks.update = [&](size_t slot) { calls->push_back("update" + std::to_string(slot)); };
    using Kind = CityListZeroObject::Kind;
    auto objects = std::make_unique<std::vector<CityListZeroObject>>(std::vector<CityListZeroObject>{
        {9, Kind::spawnSlot, 0}, {0, Kind::payphoneAttacker, 0}, {5, Kind::fightOpponent, 3}, {2, Kind::spawnSlot, 2},
        {7, Kind::spawnSlot, 1}, {0, Kind::spawnSlot, 3}, {12, Kind::fightOpponent, 1}, {12, Kind::fightOpponent, 0},
        {4, Kind::spawnSlot, 4}});
    const auto vehicles = walkCityListZero(*objects, hooks, [&](const CityListZeroObject& npc) {
        calls->push_back((npc.kind == Kind::payphoneAttacker ? "payphone" : "npc") + std::to_string(npc.index));
    });
    const std::vector<std::string> expected{"payphone0", "check2", "update2", "check4", "npc3", "check1",
                                            "check0", "update0", "npc1", "npc0"};
    require(*calls == expected, "The list-0 walk is not in Add order (NPCs at their Enable's place, SpawnPoint objects "
                                "in spawn order, ties in the caller's order).");
    require(vehicles == std::vector<size_t>{1}, "s_vehicles is not the kept cars in Add order.");
    // walkCitySpawnObjects is the walk in slot order and has no NPC.
    calls->clear();
    walkCitySpawnObjects(slots->size(), hooks);
    require(*calls == std::vector<std::string>{"check0", "update0", "check1", "check2", "update2", "check4"},
            "walkCitySpawnObjects is not the slot-order walk.");
    // The pedestrian walk's elapsed time (GS3DStuff::update's frame time, clamped as presentCity's spawn time).
    require(cityPedestrianWalkElapsedMs(-5) == 0 && cityPedestrianWalkElapsedMs(0) == 0 &&
                cityPedestrianWalkElapsedMs(16.9) == 16 && cityPedestrianWalkElapsedMs(33.34) == 33 &&
                cityPedestrianWalkElapsedMs(249.99) == 249 && cityPedestrianWalkElapsedMs(250) == 250 &&
                cityPedestrianWalkElapsedMs(1000) == 250,
            "The pedestrian walk's elapsed time is not clamp(delta, 0, 250) truncated to ms.");
    // OG-480 review: Vehicle::isDead 0x307b71 is health <= 0, whether or not the car has exploded (the burning window).
    CityVehiclePose burning, exploded, healthy, wrecked;
    burning.health = 0;
    exploded.health = -40;
    exploded.exploded = true;
    healthy.health = 1;
    wrecked.health = 1;
    wrecked.exploded = true;
    require(cityVehicleIsDead(burning) && cityVehicleIsDead(exploded) && !cityVehicleIsDead(healthy) &&
                !cityVehicleIsDead(wrecked),
            "Vehicle::isDead is not health <= 0 (a burning, unexploded car is dead).");
}

// OG-484: the released production car's checkForDespawn at its list-0 place. Its script Enable (LevelObject::enable
// 0x316faa: GameObjectManager::Add appends) put it after the SpawnPoint objects spawned and the NPCs enabled before it, and
// ahead of the later ones; the walk hands it to the caller's non-slot update with its kind (no slot hook).
void checkReleasedCarListZero()
{
    struct Slot { bool occupied; int32_t type; };
    auto slots = std::make_unique<std::vector<Slot>>(std::vector<Slot>{{true, 5}, {true, 3}, {true, 5}});
    auto calls = std::make_unique<std::vector<std::string>>();
    CitySpawnWalkHooks hooks;
    hooks.occupied = [&](size_t slot) { return (*slots)[slot].occupied; };
    hooks.despawn = [&](size_t slot) { calls->push_back("check" + std::to_string(slot)); return false; };
    hooks.nodeVisible = [](size_t) { return true; };
    hooks.objectType = [&](size_t slot) { return (*slots)[slot].type; };
    hooks.update = [&](size_t slot) { calls->push_back("update" + std::to_string(slot)); };
    using Kind = CityListZeroObject::Kind;
    auto objects = std::make_unique<std::vector<CityListZeroObject>>(std::vector<CityListZeroObject>{
        {6, Kind::releasedCar, 0}, {3, Kind::spawnSlot, 0}, {8, Kind::spawnSlot, 1}, {5, Kind::fightOpponent, 2},
        {9, Kind::spawnSlot, 2}});
    const auto update = [&](const CityListZeroObject& object) {
        calls->push_back(object.kind == Kind::releasedCar ? "released" : "npc" + std::to_string(object.index));
    };
    const auto vehicles = walkCityListZero(*objects, hooks, update);
    require(*calls == std::vector<std::string>{"check0", "update0", "npc2", "released", "check1", "check2", "update2"},
            "The released car is not checked at its Enable's list-0 place.");
    require(vehicles == std::vector<size_t>{1}, "The released car went to s_vehicles or moved a kept car.");
    // Without SpawnPoint slots (citySpawnsRun false) the car and the NPCs still walk in Add order.
    calls->clear();
    walkCityListZero({{6, Kind::releasedCar, 0}, {5, Kind::fightOpponent, 2}}, {}, update);
    require(*calls == std::vector<std::string>{"npc2", "released"}, "The slotless walk dropped or reordered the released car.");
}

// OG-473: GSBlockingTutorial's frame timing (CityBlockingTutorialFrame): a press pops the menu (MenuManager::update after
// that frame's StateMachine::update), the next StateMachine::update pops the state (GSBlockingTutorial::update 0x2e0c89)
// and the GS3DStuff::update after that is the first to run again.
void checkBlockingTutorialFrame()
{
    const auto frame = std::make_unique<CityBlockingTutorialFrame>();
    bool shown = false; // the caption (GSBlockingTutorial on the stack)
    // Outside a frame the gate is the caption as it is now.
    require(!frame->blocked(false) && frame->blocked(true) && frame->blockedFrames == 0,
            "The GSBlockingTutorial gate outside a frame is not the live caption.");
    // Frame P: no caption at its start; its ScriptManager::update pushes one: the rest of P is not blocked.
    require(!frame->frameStart(shown), "A frame without a caption popped one.");
    shown = true;
    require(!frame->blocked(shown), "The push frame's own GS3DStuff::update was blocked by the caption it pushed.");
    frame->frameEnd();
    // Frame P + 1: blocked; no press.
    require(!frame->frameStart(shown) && frame->blocked(false) && frame->blockedFrames == 1,
            "A frame under the caption was not blocked at its start.");
    frame->frameEnd();
    // Frame D: blocked; the press pops only the menu.
    require(!frame->frameStart(shown), "The caption popped before its press.");
    frame->press(shown);
    require(frame->menuPopped && frame->blocked(shown), "The press frame is not blocked, or its press popped nothing.");
    frame->frameEnd();
    // Frame D + 1: still blocked at its start (GSBlockingTutorial on top), and its StateMachine::update pops it.
    require(frame->frameStart(shown) && !frame->menuPopped && frame->blocked(false) && frame->blockedFrames == 3,
            "The frame after the press did not pop GSBlockingTutorial, or ran GS3DStuff::update.");
    shown = false;
    frame->frameEnd();
    // Frame D + 2: GS3DStuff::update runs again.
    require(!frame->frameStart(shown) && !frame->blocked(true) && frame->blockedFrames == 3,
            "GS3DStuff::update did not resume two frames after the press.");
    frame->frameEnd();
    // A press with no caption up pops nothing, and clear drops a pending pop.
    frame->press(false);
    require(!frame->menuPopped, "A press without a caption popped a menu.");
    frame->press(true);
    frame->clear();
    require(!frame->frameStart(true), "clear left a pending GSBlockingTutorial pop.");
    // A popped menu whose caption a reset already removed pops nothing more.
    frame->press(true);
    require(!frame->frameStart(false) && !frame->menuPopped, "A popped menu without its caption popped a state.");
}

void checkAmbientPedestrianWalk()
{
    CityNavigation navigation;
    auto& sidewalk = navigation.buffers.emplace_back();
    for (auto& lane : sidewalk.neighbors) lane.assign(2, UINT16_MAX);
    sidewalk.roadFlags = {0, 0};
    sidewalk.overlaps.resize(2);
    sidewalk.neighbors[0] = {3, 0};
    sidewalk.neighbors[3] = {0, 0};
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{0, 0, 0}, {300, 0, 0}, {0, 300, 0}}},
        CityTriangle{{{300, 0, 0}, {300, 300, 0}, {0, 300, 0}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}};
    terrain.indexGround(&navigation);
    CityPlayerPose pose{{100, 100, 0}, 0};
    pose.groundTriangle = 0;
    CityPedestrianWalk walk;
    const auto draw = [] { return 0u; };
    for (int i = 0; i < 6; ++i) walk.advance(terrain, pose, 100, 250, draw);
    require(pose.walking && pose.groundTriangle == 1 && pose.position[0] > 150 && pose.position[2] == 0,
            "Ambient pedestrian did not cross its authored sidewalk edge.");
    terrain.walls = {CityTriangle{{{125, 0, 0}, {125, 300, 0}, {125, 150, 200}}}};
    walk = {};
    pose = CityPlayerPose{{100, 100, 0}, 0};
    pose.groundTriangle = 0;
    walk.advance(terrain, pose, 100, 250, draw);
    require(!pose.walking && pose.position[0] == 100 && !walk.destination,
            "Ambient pedestrian walked into a wall or retained a blocked destination.");
    require(!cityPoliceHasContact(terrain, {100, 100, 0}, {200, 100, 0}) &&
            cityPoliceHasContact(terrain, {100, 100, 0}, {100, 3100, 0}) &&
            !cityPoliceHasContact(terrain, {100, 100, 0}, {100, 3101, 0}),
            "Police contact ignored a wall or crossed the retail alert range.");
    const std::array<float, 3> nearbyTarget{100, 130, 0};
    walk.advance(terrain, pose, 100, 250, draw, &nearbyTarget);
    require(!pose.walking && !walk.destination, "Police on foot continued past a nearby target.");
}

void checkAmbientVehicleDrive()
{
    CityNavigation navigation;
    auto& road = navigation.buffers.emplace_back();
    for (auto& lane : road.neighbors) lane.assign(2, UINT16_MAX);
    road.roadFlags = {0, 0x80};
    road.overlaps.resize(2);
    road.neighbors[0] = {3, 0};
    road.neighbors[3] = {0, 0};
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{0, 0, 0}, {300, 0, 0}, {0, 300, 0}}},
        CityTriangle{{{300, 0, 0}, {300, 300, 0}, {0, 300, 0}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}};
    terrain.indexGround(&navigation);
    require(terrain.vehicleRoadSpeed(0, 30) == 600 && terrain.vehicleRoadSpeed(1, 30) == 1200,
            "Ambient vehicles did not read the retail road speed codes.");
    const CityTerrain::VehicleFootprint footprint{0, 5, {0, 0, 0}};
    CityPlayerPose pose{{100, 100, 0}, 135};
    pose.groundTriangle = 0;
    CityAmbientDrive drive;
    for (int i = 0; i < 6; ++i) drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.groundTriangle == 1 && pose.position[0] > 150 && pose.position[2] == 0,
            "Ambient vehicle did not cross its directed road edge.");

    pose = CityPlayerPose{{100, 100, 0}, 135};
    pose.groundTriangle = 0;
    drive = {};
    road.roadFlags[0] = 1;
    terrain.indexGround(&navigation);
    drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.position[0] == 100 && !drive.destination, "Ambient vehicle took a wrong-way road exit.");

    road.roadFlags[0] = 0;
    terrain.indexGround(&navigation);
    terrain.walls = {CityTriangle{{{125, 0, 0}, {125, 300, 0}, {125, 150, 200}}}};
    drive.advance(terrain, pose, footprint, 10, 250);
    require(pose.position[0] == 100 && drive.destination, "Ambient vehicle drove through a static wall.");

    terrain.walls.clear();
    std::vector<CityTrafficObstacle> obstacles{
        {{100, 100, 0}, 135, footprint, 1},
        {{125, 125, 0}, 135, footprint, 2}
    };
    drive.advance(terrain, pose, footprint, 10, 500, obstacles, 1);
    require(pose.position[0] == 100 && drive.destination, "Ambient car crossed a live obstacle between ticks.");
    obstacles[1].position[2] = 150;
    drive.advance(terrain, pose, footprint, 10, 500, obstacles, 1);
    require(pose.position[0] > 100, "Ambient car did not resume when the obstacle cleared its road level.");
}

void checkNavigationWaypoint()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {4, 2, 6}, {0, 2, 0}, {5, 5, 0}, {7, 7, 0}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {1, 0, 3, 2, 3, 4}}};
    using Navigation = CityNavigation;
    require(Navigation::edgeWaypoint(mesh, {0, 0}, {1, 0}, {10, 20, 30}) ==
                std::array<float, 3>{12, 21, 36},
            "Retail shared-edge midpoint, origin, or clearance changed.");
    require(!Navigation::edgeWaypoint(mesh, {0, 0}, {1, 3}, {}) &&
            !Navigation::edgeWaypoint(mesh, {0, 1}, {1, 0}, {}),
            "An invalid or single-vertex transition produced a waypoint.");
}

void checkNavigationRestrictions()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {4, 2, 6}, {0, 2, 0}, {5, 5, 0}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {1, 0, 3}}};
    CityNavigation navigation;
    navigation.buffers.resize(2);
    for (auto& buffer : navigation.buffers) {
        for (auto& lane : buffer.neighbors) lane = {UINT16_MAX};
        buffer.roadFlags = {0};
    }
    navigation.buffers[0].neighbors[0][0] = 0;
    navigation.buffers[0].neighbors[3][0] = 1;
    using Mode = CityNavigation::RouteMode;
    using Material = CityNavigation::Material;
    navigation.materialBuffers.fill(UINT32_MAX);
    navigation.materialBuffers[static_cast<size_t>(Material::road)] = 1;
    require(navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::vehicle).size() == 2 &&
            navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::pedestrian).empty(),
            "Navigation ignored retail material restrictions.");
    for (const auto flags : {1, 4}) {
        navigation.buffers[0].roadFlags[0] = static_cast<uint8_t>(flags);
        require(navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::vehicle).empty() &&
                navigation.findRoute(mesh, {0, 0}, {1, 0}, Mode::unrestricted).size() == 2,
                "Navigation ignored a retail wrong-way edge code.");
    }
}

void checkNavigationScoring()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {5, 0, 0}};
    mesh.buffers = {{"", {0, 0, 0, 1, 1, 1, 2, 2, 2}}};
    CityNavigation navigation;
    auto& buffer = navigation.buffers.emplace_back();
    for (auto& lane : buffer.neighbors) lane.assign(3, UINT16_MAX);
    buffer.roadFlags.assign(3, 0);
    buffer.neighbors[0] = {3, UINT16_MAX, 3};
    buffer.neighbors[1][0] = 6;
    buffer.neighbors[3] = {0, 0, 0};
    buffer.neighbors[4][0] = 0;
    using Mode = CityNavigation::RouteMode;
    const auto direct = navigation.findRoute(mesh, {0, 0}, {0, 3});
    const auto retail = navigation.findRoute(mesh, {0, 0}, {0, 3}, Mode::vehicle,
                                             std::array<float, 3>{10, 0, 0});
    require(direct.size() == 2 && retail.size() == 3 && retail[1].indexOffset == 6,
            "Retail squared route scoring did not prefer two shorter steps.");

    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {5, 0.25f, 0}, {5, -0.25f, 0}};
    mesh.buffers[0].indices.insert(mesh.buffers[0].indices.end(), {3, 3, 3});
    for (auto& lane : buffer.neighbors) lane.resize(4, UINT16_MAX);
    buffer.roadFlags.resize(4);
    buffer.neighbors[0] = {9, UINT16_MAX, 3, 3};
    buffer.neighbors[1][0] = 6;
    buffer.neighbors[3] = {0, 0, 0, 0};
    const auto tied = navigation.findRoute(mesh, {0, 0}, {0, 3}, Mode::vehicle,
                                           std::array<float, 3>{10, 0.1f, 0});
    require(tied.size() == 3 && tied[1].indexOffset == 9,
            "Retail frontier did not truncate the first candidate's fractional score.");
}

void checkStackedNavigationGround()
{
    CityMesh mesh;
    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0},
                      {0, 0, 40}, {10, 0, 40}, {0, 10, 40}};
    mesh.buffers = {{"", {0, 1, 2}}, {"", {3, 4, 5}}};
    CityNavigation navigation;
    navigation.buffers.resize(2);
    navigation.buffers[0].overlaps = {{{1, 0}}};
    navigation.buffers[1].overlaps = {{{0, 0}}};
    const auto upper = navigation.sampleGround(mesh, {0, 0}, {2, 2, 38}, 4, 50);
    const auto lower = navigation.sampleGround(mesh, {1, 0}, {2, 2, 2}, 4, 50);
    require(upper && upper->height == 40 && upper->triangle.buffer == 1 &&
            lower && lower->height == 0 && lower->triangle.buffer == 0,
            "Stacked navigation ground picked the wrong authored layer.");
    require(!navigation.sampleGround(mesh, {0, 0}, {2, 2, 20}, 10, 10) &&
            !navigation.sampleGround(mesh, {0, 0}, {8, 8, 1}, 50, 50),
            "Navigation ground accepted a height or position outside the query.");
}

void checkIndexedGround()
{
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{-600, -600, 0}, {600, -600, 0}, {-600, 600, 0}}},
        CityTriangle{{{-600, -600, 40}, {600, -600, 40}, {-600, 600, 40}}}
    };
    const auto reference = terrain;
    terrain.indexGround();
    const auto preferred = terrain.groundContact({-550, -550, 20}, 1);
    require(preferred && preferred->triangle == 1 && preferred->height == 40,
            "The active triangle did not win an equal-height-distance tie.");
    for (const float x : {-601.f, -600.f, -512.f, -0.01f, 0.f, 512.f, 600.f, 601.f}) {
        for (const float y : {-601.f, -600.f, -512.f, -0.01f, 0.f, 512.f, 600.f, 601.f}) {
            for (const float z : {1.f, 20.f, 39.f})
                require(terrain.groundHeight({x, y, z}) == reference.groundHeight({x, y, z}),
                        "Indexed ground changed a height, tie, or cell boundary.");
        }
    }
}

void checkGroundLinks()
{
    CityTerrain terrain;
    terrain.ground = {
        CityTriangle{{{50, 50, 0}, {60, 50, 0}, {50, 60, 0}}},
        CityTriangle{{{0, 0, 0}, {10, 0, 0}, {0, 10, 0}}},
        CityTriangle{{{0, 0, 40}, {10, 0, 40}, {0, 10, 40}}}
    };
    terrain.groundNavigation = {{0, 0}, {0, 3}, {0, 6}};
    CityNavigation navigation;
    auto& buffer = navigation.buffers.emplace_back();
    buffer.roadFlags.resize(3);
    buffer.overlaps = {{{0, 6}}, {}, {}};
    for (auto& lane : buffer.neighbors) lane.assign(3, UINT16_MAX);
    terrain.indexGround(&navigation);
    const auto overlap = terrain.groundContact({2, 2, 20}, 0);
    const auto closest = terrain.groundContact({2, 2, 1}, 0);
    require(overlap && overlap->triangle == 2 && closest && closest->triangle == 1,
            "Authored overlaps did not break ties or overrode a closer ground contact.");
    buffer.overlaps.front().clear();
    buffer.neighbors[0][0] = 6;
    buffer.neighbors[3][0] = 0;
    terrain.indexGround(&navigation);
    const auto edge = terrain.groundContact({2, 2, 20}, 0);
    require(edge && edge->triangle == 2, "Authored edge neighbor did not break a ground contact tie.");
}

void checkIndexedWalls()
{
    CityTerrain terrain;
    terrain.walls = {
        CityTriangle{{{-600, 0, 0}, {600, 0, 0}, {600, 0, 100}}},
        CityTriangle{{{-10, 10, 0}, {10, 10, 0}, {10, 10, 100}}},
        CityTriangle{{{2000, 2000, 0}, {2200, 2000, 0}, {2200, 2000, 100}}}
    };
    terrain.indexWalls();
    require(terrain.wallCandidates(-600, -20, 600, 20) == std::vector<size_t>{0, 1},
            "Wall grid omitted, duplicated, or reordered candidates.");
    require(terrain.wallCandidates(-1600, -1600, -1400, -1400) == std::vector<size_t>{} &&
            !terrain.wallCandidates(-1000000, -1000000, 1000000, 1000000),
            "Wall grid did not distinguish empty cells from a linear fallback.");
}

void checkStaticPlane()
{
    // OG-448: one heap opening for every prepareCityView call (each CityOpening{} took 77 KiB of Debug stack).
    const auto noOpening = std::make_unique<CityOpening>();
    CityAssets city;
    auto& scene = city.districts.emplace_back().scene;
    CityMesh mesh;
    mesh.name = "wall";
    mesh.positions = {{0, 0, 0}, {0, 100, 0}, {0, 100, 200}, {0, 0, 200}};
    mesh.buffers = {{"", {0, 1, 2, 0, 2, 3}}};
    // OG-425: the SMesh box GS3DStuff::CreateStaticBodies reads (the decoded BRES mesh's bounds).
    mesh.rawBoundsCm = std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {0, 100, 200}}};
    scene.meshes.push_back(mesh);
    CityNode visual{};
    visual.parent = -1;
    visual.rotation = {0, 0, 0, 1};
    visual.scale = {1, 1, 1};
    visual.geometry = {{"", "wall", {}}};
    scene.nodes.push_back(visual);
    auto proxy = visual;
    proxy.parent = 0;
    proxy.name = "Plane01-node";
    proxy.translation = {100, 200, 0};
    scene.nodes.push_back(proxy);
    const auto draw = prepareCityView(city, *noOpening);
    require(draw.districtSurfaceCount == 1 && draw.terrain.walls.size() == 2 &&
            draw.terrain.walls.front()[1] == std::array<float, 3>{100, 300, 0},
            "A static Plane proxy was drawn or lost its world-space collision quad.");

    auto model = scene;
    city.geometryLibraries.emplace("building", std::move(model));
    visual.translation = {400, 300, 0};
    visual.geometry = {{"building", "wall", {}}, {"building", "wall", {}}};
    scene.nodes = {visual};
    const auto instance = prepareCityView(city, *noOpening);
    require(instance.districtSurfaceCount == 2 && instance.terrain.walls.size() == 2 &&
            instance.terrain.walls.front()[1] == std::array<float, 3>{500, 600, 0},
            "External model Plane was duplicated or lost its composed placement.");
    city.geometryLibraries.at("building").meshes.front().positions =
        {{0, 0, 0}, {100, 0, 0}, {100, 100, 0}, {0, 100, 0}};
    city.geometryLibraries.at("building").meshes.front().rawBoundsCm =
        std::array<std::array<float, 3>, 2>{{{0, 0, 0}, {100, 100, 0}}};
    const auto planar = prepareCityView(city, *noOpening);
    require(planar.terrain.walls.size() == 8 &&
            planar.terrain.walls.front()[0] == std::array<float, 3>{500, 500, -100},
            "Horizontal Plane did not create exactly four perimeter walls.");
}

void checkReflectionMetadata()
{
    // OG-448: one heap opening for every prepareCityView call (each CityOpening{} took 77 KiB of Debug stack).
    const auto noOpening = std::make_unique<CityOpening>();
    CityMesh mesh;
    mesh.name = "reflection";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.normals.assign(3, {0.25f, -0.25f, 1});
    mesh.texCoords.assign(3, {0.75f, 0.75f});
    mesh.auxiliaryTexCoords.assign(3, {0.25f, 0.25f});
    mesh.buffers = {{"material", {0, 1, 2}}};
    CityNode node{};
    node.parent = -1;
    node.translation = {100, 200, 300};
    node.rotation = {0, 0, 0, 1};
    node.scale = {2, 2, 2};
    node.geometry = {{"", "reflection", {}}};
    CityMaterial material;
    material.mode = CityMaterialMode::reflection;
    material.texture = "base.tga";
    material.additionalTextures = {"reflection.tga"};
    material.textureTransforms[1] = {2, 0, 0.25f, 0, 3, -0.5f};
    CityAssets city;
    auto& scene = city.districts.emplace_back().scene;
    scene.meshes = {mesh}; scene.nodes = {node}; scene.materials.emplace("material", material);
    const auto draw = prepareCityView(city, *noOpening);
    require(draw.vertices[0].reflectionNormal == std::array<float, 4>{0.5f, -0.5f, 2, 1} &&
            draw.vertices[0].normal == std::array<float, 3>{0.125f, -0.125f, 0.5f} &&
            draw.vertices[0].auxiliaryUv == std::array<float, 2>{0.25f, 0.25f},
            "Reflection input used inverse-transpose/normalized normals, translation, or UV0 instead of authored UV1.");
    require(draw.surfaces[0].materialMode == CityMaterialMode::reflection &&
            draw.surfaces[0].additionalTextures == material.additionalTextures &&
            draw.surfaces[0].textureTransforms == material.textureTransforms,
            "Resolved material stage resources/transforms were lost during scene assembly.");
    scene.meshes[0].floatNormals = false;
    require(prepareCityView(city, *noOpening).vertices[0].reflectionNormal[3] == 0,
            "Non-float original normal stream incorrectly enabled software reflection texgen.");
    scene.meshes[0].auxiliaryTexCoords.clear();
    bool rejected = false;
    try { prepareCityView(city, *noOpening); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Missing authored UV1 silently invented an original current-coordinate value.");
    scene.meshes[0].floatNormals = true;
    require(prepareCityView(city, *noOpening).vertices[0].reflectionNormal[3] == 1,
            "Valid generated reflection coordinates incorrectly required authored UV1.");
    scene.materials.at("material").mode = CityMaterialMode::lightmap;
    rejected = false;
    try { prepareCityView(city, *noOpening); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Lightmap substituted generated reflection coordinates for missing authored UV1.");

}

void checkNodeProperties()
{
    CityNode node{};
    node.userProperties = " lod=0 lodmax = 70;\r\nbillboard=1; label=wood bench; no-value";
    CityScene model;
    model.nodes.resize(3);
    model.nodes[0].userProperties = "lod=50; lodmax=70;";
    model.nodes[1].userProperties = "lod=0;";
    model.nodes[2].userProperties = "lod=30;";
    const auto lod = readCityLodGroup(model);
    require(lod.select(0) == 1 && lod.select(3000.f * 3000) == 1 &&
            lod.select(3001.f * 3001) == 2 && lod.select(5000.f * 5000) == 2 &&
            lod.select(7000.f * 7000) == 0 && !lod.select(7001.f * 7001),
            "Retail LOD group distance selection changed.");
    require(node.property("lod") == "0" && node.property("lodmax") == "70" &&
            node.property("billboard") == "1" && node.property("label") == "wood bench" && !node.property("no-value") && !node.property("bill"),
            "BRES node property parsing ignored a key boundary.");
}

void checkCityFrustum()
{
    const CityCameraMatrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    const auto frustum = cityFrustum(identity);
    require(cityBoundsVisible({{-2, -2, -2}, {2, 2, 2}}, frustum),
            "Frustum rejected a box enclosing the view.");
    require(cityBoundsVisible({{1, -0.5f, 0}, {2, 0.5f, 1}}, frustum),
            "Frustum rejected a box touching the edge.");
    require(!cityBoundsVisible({{-0.5f, -0.5f, -2}, {0.5f, 0.5f, -0.1f}}, frustum) &&
            !cityBoundsVisible({{-0.5f, -0.5f, 1.1f}, {0.5f, 0.5f, 2}}, frustum) &&
            !cityBoundsVisible({{1.1f, -0.5f, 0}, {2, 0.5f, 1}}, frustum),
            "Frustum accepted a box outside the Vulkan clip planes.");
}

} // namespace city_collision
