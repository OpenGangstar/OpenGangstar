#pragma once

#include "retail_hud.h"
#include "retail_sprite.h"

#include <functional>
#include <list>
#include <map>

struct RetailMinimapFrame {
    RetailSpriteBounds bounds;
    Image image;
};

struct RetailMinimapStep {
    std::string frame;
    uint8_t duration;
};

struct RetailMinimapAssets {
    Image map;
    std::map<std::string, RetailMinimapFrame> frames;
    std::vector<RetailMinimapStep> checkpointAnimation;
    int32_t checkpointAnimationId = -1;
};

enum class RetailMap { city, prison };

RetailMinimapAssets loadRetailMinimap(FileSystemBase& assets, RetailMap area = RetailMap::city);
float retailMinimapScale(float speedKmh);
size_t retailMinimapAnimationStep(const std::vector<RetailMinimapStep>& animation, double time);
std::array<float, 2> retailMinimapUv(RetailMap area, float worldX, float worldY);
std::array<float, 2> retailMinimapSample(std::array<float, 2> center, std::array<float, 2> right,
                                       std::array<float, 2> pixels, float zoom, uint32_t width, uint32_t height);
std::array<float, 2> retailMinimapMarkerOffset(std::array<float, 2> center, std::array<float, 2> target,
                                               std::array<float, 2> right, std::array<float, 2> limits,
                                               float zoom, uint32_t width, uint32_t height);

// ---------------------------------------------------------------- OG-124: the original MiniMap
// MiniMap.cpp and the Map singleton it drives (Map.cpp), as renderer-independent state that emits
// RetailHudCommands. MINIMAP.md records the original-execution evidence.

struct RetailMinimapVector {
    float x = 0, y = 0, z = 0;
};

// irr::core::vector3d<float>::normalize 0x20a2d1 and rotateXYBy 0x254f81 (about the origin), and
// vector2d<float>::rotateBy 0x329381 (about the origin).
RetailMinimapVector retailIrrNormalize(RetailMinimapVector v);
RetailMinimapVector retailIrrRotateXYBy(RetailMinimapVector v, double degrees);
std::array<float, 2> retailIrrRotateBy(std::array<float, 2> v, double degrees);
// irr::core::CMatrix4<float>::buildTextureTransform 0x28f1c5, column-major M[0..15].
std::array<float, 16> retailTextureTransform(float rotation, std::array<float, 2> center,
                                             std::array<float, 2> translate, std::array<float, 2> scale);

// Map (Map.cpp): the minimap texture and the view MiniMap::draw2d writes before Map::draw.
struct RetailMapState {
    // +0: the texture (OG-407: the video-driver texture identity Map::setMap's driver->getTexture returned, 0 = NULL;
    // the switch-on session's Player context writes it, world_host_player_context.cpp; the switch-off CityRender
    // draws the map from its own upload and leaves it 0).
    uint64_t texture = 0;
    uint32_t textureWidth = 0, textureHeight = 0; // the texture's getSize (vtable +12)
    float rotation = 0, scale = 0;                // +4, +8
    std::array<float, 2> offset{};                // +12: texture-space centre (u, v)
    std::array<int32_t, 2> pixel{};               // +20: draw2DImage destination
    std::array<int32_t, 4> clip{};                // +28: draw2DImage source rectangle
    float minX = 0, minY = 0, maxX = 0, maxY = 0; // +44..+56
    float originX = 0, originY = 0;               // +60, +64
    float pixelsPerUnit = 0, unitsPerPixel = 0;   // +68, +72
    // Map::setMap 0x328b41: type 0 "./minimap_map.bmp" (city), 1 "./prison_map.bmp". Map::Map
    // 0x328c15 calls setMap(1); the texture size is the loaded bitmap's.
    void setMap(RetailMap area, uint32_t width, uint32_t height);
    // Map::draw 0x328c49: setTransform(ETS_WORLD, identity), setTransform(ETS_TEXTURE_0,
    // buildTextureTransform(rotation, -offset, offset, scale)), draw2DImage(texture, pixel, clip,
    // no clip rectangle, 0xffffffff, alpha), setTransform(ETS_TEXTURE_0, identity). OG-407: the image
    // command carries +0 (`texture`); RetailVideoDriver2D::execute draws it (retail_video_rect.h).
    void draw(RetailHudDrawList& out) const;
};

// What MiniMap reads from a tracked LevelObject when it draws.
struct RetailMinimapObject {
    int32_t category = 0;             // LevelObject::s_type[byte +36]
    int32_t itemKind = 0;             // +88, read when the category is 15 (Item)
    bool itemUnlocked = false;        // Item::unlocked 0x2fc12d: +96 >= +92
    RetailMinimapVector position;     // GetPosition (vtable +48)
};

// The followed object (MiniMap +68, set through setFollowedObject).
struct RetailMinimapFollowed {
    RetailMinimapVector position;     // GetPosition (vtable +48)
    RetailMinimapVector front;        // GetFront (vtable +60)
    float speed = 0;                  // GetSpeed (vtable +88)
};

// The inputs draw2d reads outside the MiniMap object.
struct RetailMinimapScene {
    const RetailMinimapFollowed* followed = nullptr; // null: no followed object
    RetailMinimapVector cameraLookAt, cameraPosition; // CameraManager getLookAt / getPosition
    int32_t wantedLevel = 0;                          // WantedLevelManager +8
    std::function<RetailMinimapObject(uint64_t)> object; // tracked object state by id
};

// MiniMap (MiniMap.cpp, 116 bytes): a VirtualButton with the TrackableObject registry.
class RetailMiniMap {
public:
    // MiniMap::MiniMap 0x3295a5: VirtualButton(sprite, frame, type 7, hand), inset 18, scale 1,
    // speeds 30/100, scales 1.5/2.5, TargetMarker::init(sprite, markerFrame, targetFrame) and the
    // touch region shrunk by the inset. CHudManager passes 5, 6, 7, 22.
    RetailMiniMap(const RetailSprite& sprite, RetailTargetMarker& targetMarker, int32_t frame = 5,
                  int32_t markerFrame = 6, int32_t targetFrame = 7, int32_t northFrame = 22);

    struct Tracked {
        uint64_t object;            // the LevelObject
        RetailAnimObject marker;    // AnimObject with SetAnim(LevelObject +44)
        bool animate;               // the registration flag: update() advances the marker
    };
    // registerForMapTracking 0x329679 / deregisterForMapTracking 0x3296f9. icon is the object's +44
    // animation id, read at the call; -1 objects are never added or removed. Returns whether the
    // registry changed.
    bool registerForMapTracking(uint64_t object, int32_t icon, bool animate);
    bool deregisterForMapTracking(uint64_t object, int32_t icon);
    void deregisterAllForMapTracking(); // 0x329565

    // MiniMap::update 0x3294b9: the scale from the followed object's speed, then UpdateFrame on
    // every marker registered with animate. followedObject null: MiniMap +68 is null.
    void update(const RetailMinimapFollowed* followedObject);
    // MiniMap::_calculateXYOffset 0x329901.
    std::array<int32_t, 2> calculateXYOffset(const RetailMapState& map, const RetailMinimapScene& scene,
                                             RetailMinimapVector position, const std::array<int32_t, 4>& clip,
                                             bool north, bool special) const;
    // MiniMap::draw2d 0x32a0f9. It writes the Map and TargetMarker singletons and the markers'
    // positions, as the original does.
    void draw2d(RetailMapState& map, RetailTargetMarker& targetMarker, const RetailMinimapScene& scene,
                RetailHudDrawList& out);

    // VirtualButton base: flags, touch region. OG-478: a VirtualButton of EvVButton::ButtonType 7 (the HUD pause
    // button): MiniMap's vtable 0x4ac4b8 keeps VirtualButton::processTouch 0x32c729 (vt+0x28) and
    // processTouchRelease 0x32c68d (vt+0x2c), which CHudManager::update's routing pass calls, so a release in the
    // region raises EvVirtualButton(Released, 7) through the bound RetailHudInput (RetailHud::bindInput).
    RetailHudVirtualButton element;
    int32_t inset = 18;
    float scale = 1.0f;
    float minimumSpeed = 30.0f, maximumSpeed = 100.0f, minimumScale = 1.5f, maximumScale = 2.5f;
    int32_t northFrame;
    std::list<Tracked> tracked;

private:
    const RetailSpriteModule& module() const;
    const RetailSpritePart& part() const;
    const RetailSprite* sprite;
};

// ScriptManager::displayOnMinimap 0x33e975. objectFlags is LevelObject +4 (0x20: shown);
// minimap is CHudManager +136, possibly null.
void retailDisplayOnMinimap(RetailMiniMap* minimap, uint32_t& objectFlags, uint64_t object, int32_t icon,
                            bool visible, bool animate);
