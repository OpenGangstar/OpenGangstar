// OG-431: CityRender's armed-combat draw (city_combat_draw.h). Synthetic: the BulletTraceManager trace surface (the
// shared RetailBulletTraceSceneHost recording and retailBulletTraceVertexDraw), the HitWarning layers. --assets: the
// NPC Weapon scenes in the hand node (LevelObject::Load + Weapon::Load), the muzzle flash visibility window
// (drawMuzzleFlash 0x330311, WepaonAnimCallback 0x3302fd), the trace and impact scenes in the draw list.

#include "game_assets.h"
#include "city_combat_draw.h"
#include "filesystem.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_hud.h"
#include "retail_level_object.h"
#include "retail_material.h"
#include "retail_random48.h"
#include "retail_scene.h"
#include "retail_timeline.h"
#include "world_session.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

template <typename F> bool rejects(F&& f)
{
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

bool near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) <= tolerance; }

bool nearMatrix(const RetailSceneMatrix& a, const RetailSceneMatrix& b, float tolerance = 1e-3f)
{
    for (size_t i = 0; i < 16; ++i)
        if (!near(a[i], b[i], tolerance)) return false;
    return true;
}

// The shared impact / driver body over a recorded draw, with no impact scene (the synthetic traces end unseen).
struct RecordingHost final : RetailBulletTraceSceneHost {
    RetailRandom48 random;
    RetailBillboardMaterial material = retailBulletTraceMaterial();
    std::optional<RetailBillboardMaterial> pending;
    std::vector<RetailBulletTraceDraw> draws;
    std::int32_t traceRand48() override { return static_cast<std::int32_t>(random.lrand48()); }
    RetailEffectPoint cameraAbsolutePosition() override { return {0, 500, 300}; }
    RetailActorScene& bulletImpact(std::size_t) override { throw std::logic_error("no impact scene"); }
    const RetailBillboardMaterial& bulletTraceMaterial() override { return material; }
    std::optional<RetailBillboardMaterial>& driverMaterial() override { return pending; }
    void recordBulletTraceDraw(const RetailBulletTraceDraw& draw) override { draws.push_back(draw); }
};

void traceSurface()
{
    RecordingHost host;
    RetailBulletTraceManager manager(host);
    manager.playBulletTrace({0, 0, 126.5f}, {0, -1000, 100}, true, {0, -1000, 100});
    require(manager.active() == 1, "PlayBulletTrace did not start a trace.");
    require(rejects([&] { host.drawTriangles({}, {}, 0, 0); }), "A draw before setMaterial was accepted.");
    manager.render();
    require(host.draws.size() == 1 && host.draws[0].vertexCount == 3 && host.draws[0].primitiveCount == 1 &&
                host.draws[0].world == retailSceneIdentity && host.draws[0].material.type == 13 &&
                host.draws[0].material.state.flags == 0x85u,
            "render 0x2f09c5 did not record one type-13 identity-world triangle.");
    RetailActorDrawList list;
    list.vertices.resize(5); // a preceding scene's vertices: the trace indices are rebased past them
    cityAppendBulletTrace(list, host.draws[0]);
    require(list.vertices.size() == 8 && list.indices == std::vector<uint32_t>{5, 6, 7} && list.surfaces.size() == 1 &&
                list.registrations.size() == 1,
            "The trace surface is not one triangle of three vertices.");
    for (size_t i = 0; i < 3; ++i) {
        const auto& source = manager.vertices()[i];
        const auto& drawn = list.vertices[5 + i];
        require(drawn.position == source.position, "A trace vertex moved (identity world).");
        require(drawn.color == retailMaterialRgba(source.color), "A trace vertex colour is not its S3DVertex colour.");
    }
    require(manager.vertices()[0].color == 0xffaaaaaau && manager.vertices()[1].color == 0xffaaaaaau &&
                manager.vertices()[2].color == 0xff007777u,
            "The trace colours are not the ctor's (0xffaaaaaa head and side, 0xff007777 tail).");
    // head, head + 3 * normalize(cross(camera - head, tail - head)), tail.
    const auto& head = list.vertices[5].position;
    const auto& side = list.vertices[6].position;
    const float length = std::sqrt((side[0] - head[0]) * (side[0] - head[0]) + (side[1] - head[1]) * (side[1] - head[1]) +
                                   (side[2] - head[2]) * (side[2] - head[2]));
    require(near(length, 3.0f), "The trace side is not 3 units wide.");
    const auto& surface = list.surfaces[0];
    require(surface.materialMode == CityMaterialMode::additive && surface.texture.empty() && surface.material &&
                surface.material->flags == 0x85u && surface.primaryStreamPresent && surface.firstIndex == 0 &&
                surface.indexCount == 3 && surface.node && surface.node->origin == std::array<float, 3>{0, 0, 0},
            "The trace surface is not the additive, untextured, origin-sorted SMaterial draw.");
    require(list.registrations[0].transparentList && list.registrations[0].worldIdentity &&
                list.registrations[0].vertexBase == 5,
            "The trace does not join the transparent list (pass 6) with an identity world.");
    auto wrong = host.draws[0];
    wrong.material.setType(0);
    require(rejects([&] { cityAppendBulletTrace(list, wrong); }), "A non-type-13 trace material was accepted.");
    wrong = host.draws[0];
    wrong.world[12] = 1;
    require(rejects([&] { cityAppendBulletTrace(list, wrong); }), "A non-identity trace world was accepted.");
    std::cout << "BulletTraceManager::render: the CityRender trace surface matches the recorded draw.\n";
}

void hitWarningLayers()
{
    RetailHudHitWarning warning(116);
    require(cityHitWarningLayers(warning).empty(), "An idle HitWarning painted a layer.");
    warning.hit(2); // Character::shoot's side 2
    auto layers = cityHitWarningLayers(warning);
    require(layers.size() == 1 && layers[0].frame == 118 && layers[0].alpha == 1.f,
            "Side 2 does not paint frame 118 at full alpha.");
    warning.update(100); // (int)(100 * 0.51f) = 50
    layers = cityHitWarningLayers(warning);
    require(layers.size() == 1 && near(layers[0].alpha, 205.f / 255.f), "The timer alpha is not the timer's low byte.");
    warning.hit(0);
    warning.hit(3);
    layers = cityHitWarningLayers(warning);
    require(layers.size() == 3 && layers[0].frame == 116 && layers[1].frame == 118 && layers[2].frame == 119 &&
                layers[0].alpha == 1.f && layers[2].alpha == 1.f,
            "The live timers do not paint in timer order (116 + side).");
    warning.update(600);
    require(cityHitWarningLayers(warning).empty(), "An expired timer still paints.");
    std::cout << "HitWarning::draw2d: the CityRender layers are frames 116 + side with the timer alpha.\n";
}

RetailSceneMatrix placement(float x, float y, float z, float yawDegrees)
{
    const float c = std::cos(yawDegrees * 0.017453292f), s = std::sin(yawDegrees * 0.017453292f);
    return {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, x, y, z, 1};
}

// The CityRender trace host as CityPlayback's CityBulletTraces binds it: PlayBulletTrace's lrand48 is the playback's,
// everything else the draw's.
struct PlaybackTraces final : RetailBulletTraceHost {
    RetailBulletTraceHost& view;
    RetailRandom48 random;
    explicit PlaybackTraces(RetailBulletTraceHost& target) : view(target) {}
    std::int32_t traceRand48() override { return static_cast<std::int32_t>(random.lrand48()); }
    void impactSetVisible(std::size_t i, bool v) override { view.impactSetVisible(i, v); }
    void impactSetPosition(std::size_t i, const RetailEffectPoint& p) override { view.impactSetPosition(i, p); }
    void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion& q) override { view.impactSetRotation(i, q); }
    void impactUpdateAbsolutePosition(std::size_t i, bool r) override { view.impactUpdateAbsolutePosition(i, r); }
    bool impactRestartTimeline(std::size_t i) override { return view.impactRestartTimeline(i); }
    RetailEffectPoint cameraAbsolutePosition() override { return view.cameraAbsolutePosition(); }
    void setMaterialAndIdentity() override { view.setMaterialAndIdentity(); }
    void drawTriangles(const std::array<RetailBulletTraceVertex, 24>& v, const std::array<std::uint16_t, 24>& i,
                       std::uint32_t vc, std::uint32_t pc) override
    {
        view.drawTriangles(v, i, vc, pc);
    }
};

void actualAssets(const std::filesystem::path& directory)
{
    ResourceFileSystem files(directory);
    const auto city = loadCityAssets(files);
    RetailColladaAnimatorDatabase animators(files);
    RetailColladaSceneFactory game(files, animators, RetailColladaSceneFactory::Kind::gameFactory);
    CityCombatDraw draw({files, animators, game, city.weaponMetatypes});
    const auto reserved = draw.reservationSurfaces();
    require(!reserved.empty() && draw.armedCount() == 0, "The reservation drew nothing or kept a Weapon.");
    std::cout << "Combat reservation surfaces: " << reserved.size() << ".\n";

    // The Beretta (metatype 8) in Loco_00's right hand.
    const auto& beretta = city.weaponMetatypes.at(8);
    CityArmedHand hand;
    hand.name = "Loco_00";
    hand.metatype = 8;
    hand.rightHand = placement(100, 200, 120, 90);
    hand.leftHand = placement(60, 200, 120, 90);
    draw.setCameraPosition({0, 500, 300});
    draw.update({hand}, 1000);
    require(draw.armedCount() == 1, "The armed body has no Weapon.");
    auto* gun = draw.gunScene("Loco_00");
    auto* flash = draw.flashScene("Loco_00");
    require(gun && flash && !draw.gunScene("Loco_00", true), "The Beretta has no gun or flash scene (or a second gun).");
    // LevelObject::Load's relative transformation, under the hand node (NPC::attachWeaponToHand's addChild).
    auto reference = game.constructScene(beretta.object.model);
    auto& referenceRoot = reference->root();
    referenceRoot.setPosition(beretta.object.position);
    referenceRoot.setRotation(retailLevelObjectRotation(beretta.object.rotation));
    referenceRoot.setScale(beretta.object.scale);
    const auto local = referenceRoot.relative();
    require(nearMatrix(gun->root().absolute(), retailSceneMultiply(hand.rightHand, local)),
            "The gun root is not the hand weapon node times its LevelObject::Load transformation.");
    require(gun->root().visible(), "NPC::attachWeaponToHand left the gun hidden.");
    auto* dummy = gun->root().findUid("flash_dummy_gun-node");
    require(dummy && flash->root().parent() == dummy, "The flash does not hang from flash_dummy_gun-node.");
    require(!flash->root().locallyVisible(), "Weapon::loadWeaponFlash left the flash visible.");
    std::cout << "Beretta: record position (" << beretta.object.position[0] << ", " << beretta.object.position[1] << ", "
              << beretta.object.position[2] << "), rotation (" << beretta.object.rotation[0] << ", "
              << beretta.object.rotation[1] << ", " << beretta.object.rotation[2] << "), scale ("
              << beretta.object.scale[0] << "); muzzle at (" << dummy->absolute()[12] << ", " << dummy->absolute()[13]
              << ", " << dummy->absolute()[14] << ").\n";
    const auto idle = draw.drawList({}).surfaces.size();
    require(idle > 0, "The gun draws nothing.");

    // The flash visibility window: shown at the shot, hidden by WepaonAnimCallback at its timeline's end.
    hand.muzzleShownMs[0] = 1016;
    draw.update({hand}, 1016);
    require(flash->root().locallyVisible(), "drawMuzzleFlash did not show the flash.");
    // A visible node's OnAnimate updates its absolute transformation under its parent (the hidden one keeps its last).
    require(nearMatrix(flash->root().absolute(), retailSceneMultiply(dummy->absolute(), flash->root().relative())),
            "The flash absolute is not its dummy's times its relative.");
    auto* timeline = retailFirstAnimatorTimeline(flash->root());
    require(timeline && !timeline->getLoop(), "The flash timeline is not the non-looping restart.");
    const auto shown = draw.drawList({}).surfaces.size();
    // OG-431 review: the flash hangs from flash_dummy_gun-node, so it is drawn once, through the gun's scene.
    require(shown - idle == retailActorSceneDrawList(*flash, nullptr, draw.registry()).surfaces.size(),
            "The visible flash is not drawn exactly once.");
    require(shown > idle, "The visible flash draws nothing.");
    uint32_t now = 1016;
    while (flash->root().locallyVisible() && now < 1016 + 5000) draw.update({hand}, now += 16);
    const auto window = now - 1016;
    require(!flash->root().locallyVisible() && window <= uint32_t(timeline->endTime() - timeline->startTime()) + 32,
            "WepaonAnimCallback did not hide the flash at the timeline end.");
    require(draw.drawList({}).surfaces.size() == idle, "The hidden flash still draws.");
    draw.update({hand}, now += 16); // the same muzzleShownMs: no new drawMuzzleFlash
    require(!flash->root().locallyVisible(), "A repeated flash time restarted the flash.");
    std::cout << "Muzzle flash window: " << window << " ms (timeline " << timeline->startTime() << ".."
              << timeline->endTime() << ").\n";

    // A bullet trace through the draw's host: its surface between the impacts and the guns; the impact at its end.
    PlaybackTraces traces(draw);
    RetailBulletTraceManager manager(traces);
    manager.playBulletTrace({100, 200, 126}, {100, -800, 100}, false, {100, -800, 100});
    const auto withTrace = draw.drawList([&] {
        manager.render();
        return true;
    });
    const auto trace = std::find_if(withTrace.surfaces.begin(), withTrace.surfaces.end(), [](const CitySurface& s) {
        return s.materialMode == CityMaterialMode::additive && s.texture.empty() && s.indexCount == 3;
    });
    require(withTrace.surfaces.size() == idle + 1 && trace != withTrace.surfaces.end() &&
                withTrace.registrations.at(size_t(trace - withTrace.surfaces.begin())).transparentList,
            "The trace is not one transparent surface in the draw list.");
    bool impactShown = false;
    for (int frame = 0; frame < 200 && manager.active() > 0; ++frame) {
        manager.onAnimate();
        draw.update({hand}, now += 16);
        for (size_t i = 0; i < retailBulletImpactCount; ++i) impactShown |= draw.impactScene(i).root().visible();
    }
    require(manager.active() == 0 && impactShown, "The completed trace did not show its impact scene.");

    // The body leaves (defeated, or the fight ended): ~Weapon and the gun's removal.
    draw.update({}, now += 16);
    require(draw.armedCount() == 0 && !draw.gunScene("Loco_00"), "The departed body kept its Weapon.");
    std::cout << "City combat draw: the Beretta scenes, the flash window, the trace and the impact pass.\n";
}
} // namespace

int main(int argc, char** argv)
{
    try {
        traceSurface();
        hitWarningLayers();
        if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
        std::cout << "City combat draw checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
