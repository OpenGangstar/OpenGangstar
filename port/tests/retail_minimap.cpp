// OG-124 MiniMap tests. Every expectation in retail_minimap_original.inc is a trace of the original
// libsanangeles.so MiniMap/Map code executed under unicorn (port/build/reviews/OG-124/og124_oracle.py,
// MINIMAP.md). The sprite-driven checks need the retail huds.bsprite (--assets).
#include "retail_minimap.h"
#include "retail_hud_test_input.h"
#include "filesystem.h"
#include "IFileStream.h"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using U3 = std::array<uint32_t, 3>;
struct Cmd {
    int op;
    int32_t frame, x, y, flags;
    std::array<int32_t, 4> clip;
    bool transformed;
    std::array<uint32_t, 16> transform;
};
struct CtorCase {
    int map;
    uint32_t flags;
    std::array<uint32_t, 4> region;
    int32_t frame, inset;
    uint32_t scale;
    std::array<uint32_t, 4> speeds;
    int32_t north;
    std::array<uint32_t, 6> bounds;
    uint32_t ppu, upp;
    int32_t markerFrame, targetFrame, markerSprite;
};
struct Marker {
    int32_t object, flag, anim, sprite;
    uint32_t frame;
    int32_t loop;
    uint32_t speed, step;
    U3 position;
};
struct RegistryStep {
    int op; // 0 register, 1 deregister, 2 deregister all, 3 set the object's icon
    int32_t object, value, added, deletes;
    std::vector<Marker> nodes;
};
struct DisplayNode {
    int32_t object, flag, anim;
};
struct DisplayStep {
    int32_t object, visible, flag, present;
    std::array<uint32_t, 3> flags;
    std::vector<DisplayNode> nodes;
};
struct UpdateStep {
    uint32_t speed, scale;
    std::vector<uint32_t> frames;
    int32_t events;
};
struct UpdateCase {
    int32_t followed, visible;
    std::vector<std::array<int32_t, 2>> nodes;
    std::vector<UpdateStep> steps;
};
struct OffsetCase {
    uint32_t scale;
    U3 look, position;
    std::array<int32_t, 4> rect;
    int32_t north, special;
    U3 target;
    std::array<int32_t, 2> xy;
};
struct DrawObject {
    U3 position;
    int32_t icon, flag, category, kind, unlocked;
};
struct DrawCase {
    int32_t map;
    U3 position, front;
    uint32_t speed;
    U3 look, cameraPosition;
    int32_t wanted, followed, visible, updates;
    std::vector<DrawObject> objects;
    uint32_t scale, rotation, mapScale;
    std::array<uint32_t, 2> offset;
    std::array<int32_t, 2> pixel;
    std::array<int32_t, 4> clip;
    uint32_t markerAngle;
    std::array<int32_t, 2> markerFrames;
    int32_t markerX, markerY;
    std::vector<Cmd> draws;
};
#include "retail_minimap_original.inc"

// The oracle's followed object for the _calculateXYOffset sweep: (1234.5, -2210.25, 7).
constexpr U3 offsetFollowed{0x449a5000u, 0xc50a2400u, 0x40e00000u};

uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
float fromBits(uint32_t value)
{
    float out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}
RetailMinimapVector vec(const U3& v) { return {fromBits(v[0]), fromBits(v[1]), fromBits(v[2])}; }

size_t checks = 0;

void expect(bool ok, const std::string& what)
{
    if (!ok) throw std::runtime_error(what);
}
template <class A, class B>
void expectEqual(const std::string& where, const A& actual, const B& expected)
{
    if (!(actual == expected)) {
        std::ostringstream s;
        s << where << ": expected " << expected << ", got " << actual;
        throw std::runtime_error(s.str());
    }
}

RetailHudCommand toCommand(const Cmd& c)
{
    RetailHudCommand out;
    out.op = RetailHudCommand::Op(c.op);
    out.frame = c.frame;
    out.x = c.x;
    out.y = c.y;
    out.flags = c.flags;
    out.clip = c.clip;
    out.transformed = c.transformed;
    for (size_t i = 0; i < 16; ++i) out.transform[i] = fromBits(c.transform[i]);
    return out;
}

std::string describe(const RetailHudCommand& c)
{
    std::ostringstream s;
    s << "{op " << int(c.op) << " frame " << c.frame << " @" << c.x << "," << c.y << " flags " << c.flags;
    s << " clip " << c.clip[0] << "," << c.clip[1] << "," << c.clip[2] << "," << c.clip[3];
    if (c.transformed) {
        s << " transform";
        for (const auto v : c.transform) s << " " << std::hex << bits(v) << std::dec;
    }
    return s.str() + "}";
}

void expectDraws(const std::string& where, const RetailHudDrawList& actual, const std::vector<Cmd>& expected)
{
    std::vector<RetailHudCommand> want;
    for (const auto& c : expected) want.push_back(toCommand(c));
    if (actual == want) return;
    std::ostringstream s;
    s << where << ": draw list differs\n  expected:";
    for (const auto& c : want) s << "\n    " << describe(c);
    s << "\n  actual:";
    for (const auto& c : actual) s << "\n    " << describe(c);
    throw std::runtime_error(s.str());
}

RetailMapState mapFor(int area)
{
    RetailMapState map;
    if (area == 0) map.setMap(RetailMap::city, 1024, 1024);
    else map.setMap(RetailMap::prison, 512, 512);
    return map;
}

// ---------------------------------------------------------------- sprite-free
void displayOnMinimap(const RetailSprite& sprite)
{
    RetailTargetMarker marker;
    RetailMiniMap minimap(sprite, marker);
    const std::array<int32_t, 3> icons{6, 11, -1};
    std::array<uint32_t, 3> flags{};
    for (size_t i = 0; i < originalDisplay.size(); ++i) {
        const auto& s = originalDisplay[i];
        const auto where = "display " + std::to_string(i);
        retailDisplayOnMinimap(s.present ? &minimap : nullptr, flags[size_t(s.object)], uint64_t(s.object),
                               icons[size_t(s.object)], s.visible != 0, s.flag != 0);
        for (size_t k = 0; k < 3; ++k) expectEqual(where + " flags", flags[k], s.flags[k]);
        expectEqual(where + " count", minimap.tracked.size(), s.nodes.size());
        auto it = minimap.tracked.begin();
        for (const auto& n : s.nodes) {
            expectEqual(where + " object", it->object, uint64_t(n.object));
            expectEqual(where + " flag", int32_t(it->animate), n.flag);
            expectEqual(where + " anim", it->marker.animation, n.anim);
            ++it;
        }
        ++checks;
    }
}

void ctor(const RetailSprite& sprite)
{
    for (const auto& c : originalCtorCases) {
        const auto where = "ctor map " + std::to_string(c.map);
        RetailTargetMarker marker;
        marker.markerFrame = marker.targetFrame = -1;
        RetailMiniMap minimap(sprite, marker);
        expectEqual(where + " flags", minimap.element.flags, c.flags);
        for (size_t i = 0; i < 4; ++i) expectEqual(where + " region", bits(minimap.element.touchRegion[i]), c.region[i]);
        expectEqual(where + " frame", minimap.element.frame, c.frame);
        expectEqual(where + " inset", minimap.inset, c.inset);
        expectEqual(where + " scale", bits(minimap.scale), c.scale);
        expectEqual(where + " min speed", bits(minimap.minimumSpeed), c.speeds[0]);
        expectEqual(where + " max speed", bits(minimap.maximumSpeed), c.speeds[1]);
        expectEqual(where + " min scale", bits(minimap.minimumScale), c.speeds[2]);
        expectEqual(where + " max scale", bits(minimap.maximumScale), c.speeds[3]);
        expectEqual(where + " north", minimap.northFrame, c.north);
        expectEqual(where + " marker frames", marker.markerFrame * 1000 + marker.targetFrame,
                    c.markerFrame * 1000 + c.targetFrame);
        expectEqual(where + " marker sprite", c.markerSprite, 1);
        const auto map = mapFor(c.map);
        const std::array<float, 6> bounds{map.minX, map.minY, map.maxX, map.maxY, map.originX, map.originY};
        for (size_t i = 0; i < 6; ++i) expectEqual(where + " bounds", bits(bounds[i]), c.bounds[i]);
        expectEqual(where + " pixels per unit", bits(map.pixelsPerUnit), c.ppu);
        expectEqual(where + " units per pixel", bits(map.unitsPerPixel), c.upp);
        ++checks;
    }
}

void registry(const RetailSprite& sprite)
{
    RetailTargetMarker marker;
    RetailMiniMap minimap(sprite, marker);
    std::array<int32_t, 6> icons{3, 5, -1, 3, 0, 9};
    for (size_t i = 0; i < originalRegistry.size(); ++i) {
        const auto& s = originalRegistry[i];
        const auto where = "registry " + std::to_string(i);
        bool changed = false;
        size_t before = minimap.tracked.size();
        if (s.op == 0) changed = minimap.registerForMapTracking(uint64_t(s.object), icons[size_t(s.object)], s.value != 0);
        else if (s.op == 1) changed = minimap.deregisterForMapTracking(uint64_t(s.object), icons[size_t(s.object)]);
        else if (s.op == 2) minimap.deregisterAllForMapTracking();
        else icons[size_t(s.object)] = s.value;
        if (s.op == 0) expectEqual(where + " added", int32_t(changed), s.added);
        if (s.op == 1) expectEqual(where + " deleted", int32_t(changed) * 2, s.deletes);
        if (s.op == 2) expectEqual(where + " deleted all", int32_t(before) * 2, s.deletes);
        expectEqual(where + " count", minimap.tracked.size(), s.nodes.size());
        auto it = minimap.tracked.begin();
        for (const auto& n : s.nodes) {
            expectEqual(where + " object", it->object, uint64_t(n.object));
            expectEqual(where + " flag", int32_t(it->animate), n.flag);
            const auto& m = it->marker;
            expectEqual(where + " anim", m.animation, n.anim);
            expectEqual(where + " frame", bits(m.frame), n.frame);
            expectEqual(where + " loop", m.frameLimit, n.loop);
            expectEqual(where + " speed", bits(m.speed), n.speed);
            expectEqual(where + " step", bits(m.frameStep), n.step);
            expectEqual(where + " position", bits(m.x) == n.position[0] && bits(m.y) == n.position[1] &&
                                                 bits(m.z) == n.position[2], true);
            ++it;
        }
        ++checks;
    }
}

void update(const RetailSprite& sprite)
{
    for (size_t c = 0; c < originalUpdates.size(); ++c) {
        const auto& u = originalUpdates[c];
        RetailTargetMarker marker;
        RetailMiniMap minimap(sprite, marker);
        if (u.visible) minimap.element.flags |= 1;
        const std::array<int32_t, 3> icons{6, 11, 32};
        const std::array<bool, 3> animate{true, false, true};
        for (size_t i = 0; i < 3; ++i) minimap.registerForMapTracking(i, icons[i], animate[i]);
        auto it = minimap.tracked.begin();
        for (const auto& n : u.nodes) {
            expectEqual("update nodes", it->marker.animation * 10 + int32_t(it->animate), n[0] * 10 + n[1]);
            ++it;
        }
        RetailMinimapFollowed followed;
        for (size_t k = 0; k < u.steps.size(); ++k) {
            const auto& s = u.steps[k];
            const auto where = "update " + std::to_string(c) + " step " + std::to_string(k);
            followed.speed = fromBits(s.speed);
            minimap.update(u.followed ? &followed : nullptr);
            expectEqual(where + " scale", bits(minimap.scale), s.scale);
            expectEqual(where + " events", s.events, 0);
            size_t i = 0;
            for (const auto& entry : minimap.tracked) expectEqual(where + " frame", bits(entry.marker.frame), s.frames[i++]);
            ++checks;
        }
    }
}

void offsets(const RetailSprite& sprite)
{
    RetailTargetMarker marker;
    RetailMiniMap minimap(sprite, marker);
    const auto map = mapFor(0);
    RetailMinimapFollowed followed;
    followed.position = vec(offsetFollowed);
    for (size_t i = 0; i < originalOffsets.size(); ++i) {
        const auto& o = originalOffsets[i];
        minimap.scale = fromBits(o.scale);
        RetailMinimapScene scene;
        scene.followed = &followed;
        scene.cameraLookAt = vec(o.look);
        scene.cameraPosition = vec(o.position);
        const auto xy = minimap.calculateXYOffset(map, scene, vec(o.target), o.rect, o.north != 0, o.special != 0);
        if (xy != o.xy) {
            std::ostringstream s;
            s << "offset " << i << " (north " << o.north << " special " << o.special << "): expected " << o.xy[0]
              << "," << o.xy[1] << ", got " << xy[0] << "," << xy[1];
            throw std::runtime_error(s.str());
        }
        ++checks;
    }
}

void draws(const RetailSprite& sprite)
{
    for (size_t c = 0; c < originalDraws.size(); ++c) {
        const auto& d = originalDraws[c];
        const auto where = "draw2d " + std::to_string(c);
        RetailTargetMarker marker;
        RetailMiniMap minimap(sprite, marker);
        if (d.visible) minimap.element.flags |= 1;
        auto map = mapFor(d.map);
        RetailMinimapFollowed followed{vec(d.position), vec(d.front), fromBits(d.speed)};
        std::map<uint64_t, RetailMinimapObject> objects;
        for (size_t i = 0; i < d.objects.size(); ++i) {
            const auto& o = d.objects[i];
            objects[i] = {o.category, o.kind, o.unlocked != 0, vec(o.position)};
            minimap.registerForMapTracking(i, o.icon, o.flag != 0);
        }
        RetailMinimapScene scene;
        scene.followed = d.followed ? &followed : nullptr;
        scene.cameraLookAt = vec(d.look);
        scene.cameraPosition = vec(d.cameraPosition);
        scene.wantedLevel = d.wanted;
        scene.object = [&](uint64_t id) { return objects.at(id); };
        for (int32_t k = 0; k < d.updates; ++k) minimap.update(scene.followed);
        expectEqual(where + " scale", bits(minimap.scale), d.scale);
        RetailHudDrawList out;
        minimap.draw2d(map, marker, scene, out);
        expectDraws(where, out, d.draws);
        if (!out.empty()) {
            expectEqual(where + " map rotation", bits(map.rotation), d.rotation);
            expectEqual(where + " map scale", bits(map.scale), d.mapScale);
            expectEqual(where + " map offset", bits(map.offset[0]) == d.offset[0] && bits(map.offset[1]) == d.offset[1], true);
            expectEqual(where + " map pixel", map.pixel == d.pixel, true);
            expectEqual(where + " map clip", map.clip == d.clip, true);
            expectEqual(where + " marker angle", bits(marker.angle), d.markerAngle);
            expectEqual(where + " marker xy", marker.x * 1000 + marker.y, d.markerX * 1000 + d.markerY);
        }
        expectEqual(where + " marker frames", marker.markerFrame * 1000 + marker.targetFrame,
                    d.markerFrames[0] * 1000 + d.markerFrames[1]);
        ++checks;
    }
}

// RetailHud integration: CHudManager registers the MiniMap first among the drawables and the
// updatables; its draw2d output takes the MiniMap slot.
void hudIntegration(const RetailSprite& sprite)
{
    const auto& d = originalDraws[5]; // a visible MiniMap with six tracked objects
    RetailHud hud(sprite);
    // OG-141b: Cash::draw2d 0x327be9 now paints through StringManager::formatAmount (the oracle rig's input).
    RetailHudOracleInput input;
    hud.bindInput(&input);
    hud.map() = mapFor(d.map);
    RetailMinimapFollowed followed{vec(d.position), vec(d.front), fromBits(d.speed)};
    std::map<uint64_t, RetailMinimapObject> objects;
    for (size_t i = 0; i < d.objects.size(); ++i) {
        const auto& o = d.objects[i];
        objects[i] = {o.category, o.kind, o.unlocked != 0, vec(o.position)};
        hud.minimap().registerForMapTracking(i, o.icon, o.flag != 0);
    }
    RetailMinimapScene scene;
    scene.followed = &followed;
    scene.cameraLookAt = vec(d.look);
    scene.cameraPosition = vec(d.cameraPosition);
    scene.wantedLevel = d.wanted;
    scene.object = [&](uint64_t id) { return objects.at(id); };
    RetailHud::Frame frame;
    frame.minimap = &scene;
    hud.show();
    expect(hud.componentVisible(hudMinimap), "MiniMap is not shown by the walking HUD (bit 7).");
    std::vector<RetailHudText> texts;
    for (int32_t k = 0; k < d.updates; ++k) hud.update(frame, texts);
    const auto out = hud.draw(frame);
    RetailHudDrawList minimapOnly;
    for (const auto& c : out) {
        expect(!(c.op == RetailHudCommand::Op::external && c.component == hudMinimap), "MiniMap is still external.");
    }
    // The MiniMap is the first drawable: its commands open the list.
    expect(out.size() >= d.draws.size(), "HUD draw list is shorter than the MiniMap output.");
    minimapOnly.assign(out.begin(), out.begin() + std::ptrdiff_t(d.draws.size()));
    expectDraws("hud minimap", minimapOnly, d.draws);
    hud.hide();
    expect(!hud.componentVisible(hudMinimap), "CHudManager::hide left the MiniMap visible.");
    const auto hidden = hud.draw(frame);
    for (const auto& c : hidden)
        expect(c.op != RetailHudCommand::Op::drawMapImage, "A hidden MiniMap drew the map.");
    checks += 3;
}

RetailSprite loadSprite(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file) throw std::runtime_error("Missing huds.bsprite");
    return readRetailSprite(*file);
}

// Sprite-free math: the texture transform and Irrlicht helpers against values from the draw traces.
// OG-478: MiniMap is a VirtualButton of EvVButton::ButtonType 7 (the HUD pause button). Its vtable 0x4ac4b8 keeps
// VirtualButton::processTouch 0x32c729 (vt+0x28) and processTouchRelease 0x32c68d (vt+0x2c): CHudManager::update's
// routing pass raises EvVirtualButton through the RetailHudInput RetailHud::bindInput binds.
void pauseButton(const RetailSprite& sprite)
{
    struct Events final : RetailHudOracleInput {
        std::vector<std::pair<int32_t, int32_t>> raised;
        void raiseVirtualButton(int32_t action, int32_t type) override { raised.emplace_back(action, type); }
    } input;
    RetailHud hud(sprite);
    auto& button = hud.minimap().element;
    expectEqual("MiniMap button type", button.buttonType, 7);
    expect(button.input == nullptr, "MiniMap has an input before RetailHud::bindInput.");
    hud.bindInput(&input);
    expect(button.input == &input, "RetailHud::bindInput does not bind the MiniMap.");
    // Hidden: VirtualButton::processTouch / processTouchRelease return at once.
    button.hide();
    button.processTouch(0);
    expect(input.raised.empty() && !button.isUsed(), "A hidden MiniMap raised a button event.");
    button.show();
    button.processTouch(0);
    button.processTouch(0);
    button.wasInRegionLastFrame = true;
    button.processTouchRelease();
    button.processTouchRelease(); // not used any more: nothing
    using Raised = std::vector<std::pair<int32_t, int32_t>>;
    expect(input.raised == Raised{{retailHudButtonPressed, 7}, {retailHudButtonHeld, 7}, {retailHudButtonReleased, 7}},
           "MiniMap press / hold / release did not raise Pressed, Held, Released of type 7.");
    expect(!button.isUsed(), "processTouchRelease left the MiniMap used.");
    input.raised.clear();
    button.processTouch(0);
    button.wasInRegionLastFrame = false;
    button.processTouchRelease();
    expect(input.raised == Raised{{retailHudButtonPressed, 7}, {retailHudButtonCanceled, 7}},
           "A release outside the MiniMap region did not raise Canceled.");
    hud.bindInput(nullptr);
    bool threw = false;
    try {
        button.processTouch(0);
    } catch (const std::logic_error& error) {
        threw = std::string(error.what()).find("VirtualButton::processTouch 0x32c729") != std::string::npos;
    }
    expect(threw, "An unbound MiniMap touch did not throw naming VirtualButton::processTouch 0x32c729.");
    ++checks;
}

void math()
{
    const auto identity = retailTextureTransform(0.0f, {0, 0}, {0, 0}, {1, 1});
    expect(identity == std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
           "buildTextureTransform(0, 0, 0, 1) is not the identity.");
    const auto n = retailIrrNormalize({0, 0, 0});
    expect(n.x == 0 && n.y == 0 && n.z == 0, "normalize changed a zero vector.");
    // The first draw case: rotation -0, offset (0.5, 0.5), scale 1.5.
    const auto& first = originalDraws[0];
    const auto m = retailTextureTransform(fromBits(first.rotation), {-0.5f, -0.5f}, {0.5f, 0.5f}, {1.5f, 1.5f});
    for (size_t i = 0; i < 16; ++i) expectEqual("texture transform", bits(m[i]), first.draws[1].transform[i]);
    checks += 3;
    // OG-407 review: Map::draw 0x328c49's image is drawn from Map +0 (0x328d0c ldr r1, [r6]): the drawMapImage
    // command carries RetailMapState::texture, and the draw lists compare it (a different texture is a different draw).
    auto map = mapFor(0);
    map.texture = 0x1234;
    RetailHudDrawList out;
    map.draw(out);
    expect(out.size() == 4 && out[2].op == RetailHudCommand::Op::drawMapImage && out[2].texture == 0x1234,
           "Map::draw's image does not carry Map +0.");
    for (const size_t i : {size_t(0), size_t(1), size_t(3)})
        expect(out[i].texture == 0, "Map::draw's transform commands carry a texture.");
    auto other = out[2];
    other.texture = 0x1235;
    expect(other != out[2], "Two Map::draw images over different textures compare equal.");
    map.texture = 0;
    RetailHudDrawList none;
    map.draw(none);
    expect(none[2].texture == 0, "Map::draw's image over a NULL Map +0 carries a texture.");
    checks += 4;
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        math();
        std::cout << "MiniMap math checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            const auto sprite = loadSprite(assets);
            for (const auto& [name, test] : std::vector<std::pair<const char*, void (*)(const RetailSprite&)>>{
                     {"ctor", ctor}, {"registry", registry}, {"display", displayOnMinimap}, {"update", update},
                     {"offsets", offsets}, {"draw2d", draws}, {"hud", hudIntegration},
                     {"pause button", pauseButton}}) {
                try {
                    test(sprite);
                } catch (const std::exception& error) {
                    throw std::runtime_error(std::string(name) + ": " + error.what());
                }
            }
            std::cout << "Original MiniMap checks passed (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
