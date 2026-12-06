#include "retail_minimap.h"
#include "FileSystemBase.h"
#include "IFileStream.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace {
std::array<float, 2> normalizedMapRight(std::array<float, 2> right)
{
    const auto length = std::hypot(right[0], right[1]);
    if (length <= 0) throw std::runtime_error("Invalid retail minimap camera direction.");
    return {right[0] / length, right[1] / length};
}
}

RetailMinimapAssets loadRetailMinimap(FileSystemBase& assets, RetailMap area)
{
    const char spritePath[] = "huds.bsprite";
    const std::unique_ptr<IFileStream> sheets(assets.openResource(spritePath));
    const auto mapPath = area == RetailMap::city ? "minimap_map.bmp" : "prison_map.bmp";
    const std::unique_ptr<IFileStream> map(assets.openResource(mapPath));
    if (!sheets || !map) throw std::runtime_error("Missing retail minimap assets.");
    const auto sprite = readRetailSprite(*sheets);
    const auto atlas = loadRetailSpriteAtlas(assets, spritePath, sprite, true);
    RetailMinimapAssets result{readTexture(*map), {}};
    for (size_t i = 0; i < sprite.frames.size(); ++i) {
        const auto& frame = sprite.frames[i];
        if (frame.name.compare(0, 8, "MINIMAP_") != 0) continue;
        const auto [left, right, top, bottom] = frame.bounds;
        const auto width = int64_t(right) - left, height = int64_t(bottom) - top;
        if (width <= 0 || height <= 0 || width > 512 || height > 512 ||
            left < -16384 || left > 16384 || top < -16384 || top > 16384)
            throw std::runtime_error("Invalid minimap frame bounds for " + frame.name);
        Image image{static_cast<uint32_t>(width), static_cast<uint32_t>(height),
                    std::vector<uint32_t>(static_cast<size_t>(width * height))};
        paintRetailSpriteDraws(sprite, atlas, composeRetailSpriteFrame(sprite, i, -left, -top), image);
        if (!result.frames.emplace(frame.name, RetailMinimapFrame{frame.bounds, std::move(image)}).second)
            throw std::runtime_error("Duplicate retail minimap frame " + frame.name);
    }
    for (const auto* name : {"MINIMAP_BG", "MINIMAP_PLAYER", "MINIMAP_NORTH", "MINIMAP_CHECKPOINT"})
        if (!result.frames.count(name)) throw std::runtime_error(std::string("Missing retail minimap frame ") + name);
    const auto sequence = std::find_if(sprite.animations.begin(), sprite.animations.end(),
        [](const RetailSpriteFrame& animation) { return animation.name == "ICON_CHECKPOINT"; });
    if (sequence == sprite.animations.end() || !sequence->count)
        throw std::runtime_error("Missing retail minimap checkpoint animation.");
    result.checkpointAnimationId = static_cast<int32_t>(sequence - sprite.animations.begin());
    for (size_t i = sequence->first; i < size_t(sequence->first) + sequence->count; ++i) {
        const auto& entry = sprite.animationFrames[i];
        const auto& frame = sprite.frames[entry.frame].name;
        if (!result.frames.count(frame) || !entry.parameters[0] || (entry.parameters.back() & 15))
            throw std::runtime_error("Unsupported retail minimap checkpoint animation frame.");
        result.checkpointAnimation.push_back({frame, entry.parameters[0]});
    }
    return result;
}

size_t retailMinimapAnimationStep(const std::vector<RetailMinimapStep>& animation, double time)
{
    size_t length = 0;
    for (const auto& step : animation) length += step.duration;
    if (!length || !std::isfinite(time)) throw std::runtime_error("Invalid retail minimap animation time.");
    auto phase = std::fmod(std::max(0., time), length);
    for (size_t i = 0; i < animation.size(); ++i) {
        if (phase < animation[i].duration) return i;
        phase -= animation[i].duration;
    }
    return 0;
}

float retailMinimapScale(float speedKmh)
{
    // MiniMap's constructor sets the thresholds and scale range used by update().
    constexpr float lowSpeed = 30, highSpeed = 100, lowScale = 1.5f, highScale = 2.5f;
    const auto fraction = (std::clamp(speedKmh, lowSpeed, highSpeed) - lowSpeed) / (highSpeed - lowSpeed);
    return lowScale + (highScale - lowScale) * fraction;
}

std::array<float, 2> retailMinimapUv(RetailMap area, float worldX, float worldY)
{
    if (area == RetailMap::city) {
        // Map::setMap uses these bounds for minimap_map.bmp. The origin on Y is inverted.
        return {(worldX + 80000.f) / 160000.f, (80000.f - worldY) / 160000.f};
    }
    // The prison map uses an eastward origin and the same inverted Y convention.
    return {(worldX - 184700.f) / 6000.f, (-worldY - 6000.f) / 6000.f};
}

std::array<float, 2> retailMinimapSample(std::array<float, 2> center, std::array<float, 2> right,
                                       std::array<float, 2> pixels, float zoom, uint32_t width, uint32_t height)
{
    if (!width || !height) throw std::runtime_error("Invalid retail minimap viewport.");
    const auto [x, y] = normalizedMapRight(right);
    return {center[0] + (x * pixels[0] + y * pixels[1]) * zoom / width,
            center[1] + (-y * pixels[0] + x * pixels[1]) * zoom / height};
}

std::array<float, 2> retailMinimapMarkerOffset(std::array<float, 2> center, std::array<float, 2> target,
                                               std::array<float, 2> right, std::array<float, 2> limits,
                                               float zoom, uint32_t width, uint32_t height)
{
    if (zoom <= 0 || limits[0] <= 0 || limits[1] <= 0 || !width || !height)
        throw std::runtime_error("Invalid retail minimap marker viewport.");
    const auto [x, y] = normalizedMapRight(right);
    const auto dx = (target[0] - center[0]) * width / zoom;
    const auto dy = (target[1] - center[1]) * height / zoom;
    const auto horizontal = x * dx - y * dy;
    const auto vertical = y * dx + x * dy;
    const auto shrink = std::max({1.f, std::abs(horizontal) / limits[0], std::abs(vertical) / limits[1]});
    return {horizontal / shrink, vertical / shrink};
}

// ---------------------------------------------------------------- OG-124: the original MiniMap
// Floats follow the retail single-precision operation order. The libm calls (cos, sin, acosf,
// cosf, sinf, sqrt) are host double functions rounded as the retail call returns them.
namespace {
constexpr float pi = 3.14159265f, halfPi = 1.57079633f, quarterPi = 0.785398163f, threeQuarterPi = 2.35619449f;
constexpr double degreesToRadians = 0.017453292519943295; // irr::core::DEGTORAD64

float negate(float value) { return -value; } // the retail sign-bit add of 0x80000000

float libAcos(float value) { return static_cast<float>(std::acos(static_cast<double>(value))); }

// The clamp inlined before acosf: x < -1 picks -1, then x < 1 keeps x, else 1 (NaN gives 1).
float clampCosine(float value)
{
    const float low = value < -1.0f ? -1.0f : value;
    return low < 1.0f ? low : 1.0f;
}

// vector3d<float>::getLength inlined as sqrt(double) of the float squared length.
double length(RetailMinimapVector v)
{
    float square = v.x * v.x + v.y * v.y;
    square = square + v.z * v.z;
    return std::sqrt(static_cast<double>(square));
}

float dot(RetailMinimapVector a, RetailMinimapVector b)
{
    const float sum = a.x * b.x + a.y * b.y;
    return sum + a.z * b.z;
}

RetailMinimapVector cameraDirection(const RetailMinimapScene& scene)
{
    const RetailMinimapVector direction{scene.cameraLookAt.x - scene.cameraPosition.x,
                                        scene.cameraLookAt.y - scene.cameraPosition.y, 0.0f};
    return retailIrrNormalize(direction);
}

RetailHudCommand mapCommand(RetailHudCommand::Op op)
{
    RetailHudCommand command;
    command.op = op;
    return command;
}
}

RetailMinimapVector retailIrrNormalize(RetailMinimapVector v)
{
    float square = v.x * v.x + v.y * v.y;
    square = square + v.z * v.z;
    if (square == 0.0f) return v;
    const float inverse = 1.0f / std::sqrt(square);
    return {v.x * inverse, v.y * inverse, v.z * inverse};
}

RetailMinimapVector retailIrrRotateXYBy(RetailMinimapVector v, double degrees)
{
    const double radians = degrees * degreesToRadians;
    const float cs = static_cast<float>(std::cos(radians)), sn = static_cast<float>(std::sin(radians));
    const float x = v.x - 0.0f, y = v.y - 0.0f;
    const float rx = x * cs - sn * y;
    const float ry = sn * x + cs * y;
    return {rx + 0.0f, ry + 0.0f, v.z};
}

std::array<float, 2> retailIrrRotateBy(std::array<float, 2> v, double degrees)
{
    const auto rotated = retailIrrRotateXYBy({v[0], v[1], 0.0f}, degrees);
    return {rotated.x, rotated.y};
}

std::array<float, 16> retailTextureTransform(float rotation, std::array<float, 2> center,
                                             std::array<float, 2> translate, std::array<float, 2> scale)
{
    const float c = static_cast<float>(std::cos(static_cast<double>(rotation)));
    const float s = static_cast<float>(std::sin(static_cast<double>(rotation)));
    const float ns = negate(s);
    std::array<float, 16> m{};
    m[0] = scale[0] * c;
    m[1] = scale[1] * s;
    m[4] = ns * scale[0];
    m[5] = scale[1] * c;
    m[8] = (c * center[0] + ns * center[1]) * scale[0] + translate[0];
    m[9] = (s * center[0] + c * center[1]) * scale[1] + translate[1];
    m[10] = 1.0f;
    m[15] = 1.0f;
    return m;
}

void RetailMapState::setMap(RetailMap area, uint32_t width, uint32_t height)
{
    if (!width || !height || width > 0x7fffffffu || height > 0x7fffffffu)
        throw std::invalid_argument("Invalid retail map texture size.");
    textureWidth = width;
    textureHeight = height;
    if (area == RetailMap::city) {
        originX = originY = minX = minY = -80000.0f;
        maxX = maxY = 80000.0f;
    } else {
        originX = minX = 184700.0f;
        originY = minY = 6000.0f;
        maxX = 190700.0f;
        maxY = 12000.0f;
    }
    const float textureSize = static_cast<float>(static_cast<int32_t>(width));
    const float extent = maxX - minX;
    pixelsPerUnit = textureSize / extent;
    unitsPerPixel = extent / textureSize;
}

void RetailMapState::draw(RetailHudDrawList& out) const
{
    out.push_back(mapCommand(RetailHudCommand::Op::resetWorldTransform));
    auto textureTransform = mapCommand(RetailHudCommand::Op::setTextureTransform);
    textureTransform.transformed = true;
    textureTransform.transform =
        retailTextureTransform(rotation, {negate(offset[0]), negate(offset[1])}, offset, {scale, scale});
    out.push_back(textureTransform);
    auto image = mapCommand(RetailHudCommand::Op::drawMapImage);
    image.x = pixel[0];
    image.y = pixel[1];
    image.clip = clip;
    image.texture = texture; // 0x328d0c: ldr r1, [r6] (+0)
    out.push_back(image);
    out.push_back(mapCommand(RetailHudCommand::Op::setTextureTransform));
}

RetailMiniMap::RetailMiniMap(const RetailSprite& spriteTables, RetailTargetMarker& targetMarker, int32_t frame,
                             int32_t markerFrame, int32_t targetFrame, int32_t north)
    : element(retailHudVirtualButton(spriteTables, frame, true)), northFrame(north), sprite(&spriteTables)
{
    targetMarker.markerFrame = markerFrame;
    targetMarker.targetFrame = targetFrame;
    const float amount = static_cast<float>(inset);
    auto& region = element.touchRegion;
    region[0] = amount + region[0];
    region[1] = amount + region[1];
    region[2] = region[2] - amount;
    region[3] = region[3] - amount;
}

const RetailSpritePart& RetailMiniMap::part() const
{
    if (element.frame < 0 || size_t(element.frame) >= sprite->frames.size())
        throw std::out_of_range("MiniMap sprite frame is out of range.");
    return sprite->parts.at(sprite->frames[size_t(element.frame)].first);
}

const RetailSpriteModule& RetailMiniMap::module() const { return sprite->modules.at(part().index); }

bool RetailMiniMap::registerForMapTracking(uint64_t object, int32_t icon, bool animate)
{
    if (icon == -1) return false;
    for (const auto& entry : tracked)
        if (entry.object == object) return false;
    Tracked entry{object, {}, animate};
    entry.marker.setAnim(icon);
    tracked.push_back(entry);
    return true;
}

bool RetailMiniMap::deregisterForMapTracking(uint64_t object, int32_t icon)
{
    if (icon == -1) return false;
    for (auto it = tracked.begin(); it != tracked.end(); ++it) {
        if (it->object == object) {
            tracked.erase(it);
            return true;
        }
    }
    return false;
}

void RetailMiniMap::deregisterAllForMapTracking() { tracked.clear(); }

void RetailMiniMap::update(const RetailMinimapFollowed* followedObject)
{
    if (!followedObject || !(element.flags & 1)) return;
    const float speed = followedObject->speed;
    if (speed <= minimumSpeed) scale = minimumScale;
    else if (speed < maximumSpeed)
        scale = minimumScale + (maximumScale - minimumScale) * ((speed - minimumSpeed) / (maximumSpeed - minimumSpeed));
    else scale = maximumScale;
    for (auto& entry : tracked)
        if (entry.animate) entry.marker.update(*sprite);
}

std::array<int32_t, 2> RetailMiniMap::calculateXYOffset(const RetailMapState& map, const RetailMinimapScene& scene,
                                                        RetailMinimapVector position,
                                                        const std::array<int32_t, 4>& clip, bool north,
                                                        bool special) const
{
    const float ratio = map.pixelsPerUnit / scale;
    const auto& framePart = part();
    const auto& frameModule = module();
    const int32_t width = int16_t(frameModule.width), height = int16_t(frameModule.height);
    const auto direction = cameraDirection(scene);
    std::array<int32_t, 2> result{0, 0};
    float angle;
    if (!north) {
        if (!scene.followed) throw std::logic_error("MiniMap::_calculateXYOffset reads a null followed object.");
        const auto& followedPosition = scene.followed->position;
        const RetailMinimapVector offset{position.x - followedPosition.x, position.y - followedPosition.y, 0.0f};
        float square = offset.x * offset.x + offset.y * offset.y;
        square = square + 0.0f;
        const float distanceUnits = static_cast<float>(std::sqrt(static_cast<double>(square)));
        if (distanceUnits == 0.0f)
            return {static_cast<int32_t>(ratio * followedPosition.x), static_cast<int32_t>(ratio * followedPosition.y)};
        const double directionLength = length(direction);
        const double offsetLength = std::sqrt(static_cast<double>(square));
        float cosine = offset.x * direction.x + offset.y * direction.y;
        cosine = cosine + direction.z * 0.0f;
        cosine = cosine / (static_cast<float>(directionLength) * static_cast<float>(offsetLength));
        angle = libAcos(clampCosine(cosine));
        const auto rotated = retailIrrRotateXYBy(direction, 90.0);
        float side = offset.x * rotated.x + offset.y * rotated.y;
        side = side + 0.0f * rotated.z;
        if (side > 0.0f) angle = negate(angle);
        const float distance = ratio * distanceUnits;
        float half = static_cast<float>(clip[2] - clip[0]) * 0.5f;
        float radiusSquare = half * half;
        half = static_cast<float>(clip[3] - clip[1]) * 0.5f;
        half = half * half;
        radiusSquare = radiusSquare + half;
        const int32_t radius = static_cast<int32_t>(std::sqrt(radiusSquare));
        if (distance < static_cast<float>(radius)) {
            const auto point = retailIrrRotateBy({0.0f, distance}, static_cast<double>((angle + pi) * 57.29578f));
            result[0] = width / 2 + static_cast<int32_t>(point[0]);
            result[1] = height / 2 + static_cast<int32_t>(point[1]);
            if (result[0] > inset && result[0] < width - inset && result[1] > inset && result[1] < height - inset)
                return {result[0] + framePart.x, result[1] + framePart.y};
        }
        if (special) return {-1 + framePart.x, -1 + framePart.y};
    } else {
        const float numerator = dot(direction, position);
        const float denominator = static_cast<float>(length(direction)) * static_cast<float>(length(position));
        angle = libAcos(clampCosine(numerator / denominator));
        if (direction.x > 0.0f) angle = negate(angle);
    }
    const float spanX = static_cast<float>(width - inset * 2), spanY = static_cast<float>(height - inset * 2);
    const float edge = static_cast<float>(inset);
    if (angle == 0.0f) {
        result = {width / 2, inset};
    } else if (angle == quarterPi) {
        result = {width - inset, inset};
    } else if (angle == halfPi) {
        result = {width - inset, height / 2};
    } else if (angle == threeQuarterPi) {
        result = {width - inset, height - inset};
    } else if (angle == pi || angle == -pi) {
        result = {width / 2, height - inset};
    } else if (angle == -threeQuarterPi) {
        result = {inset, height - inset};
    } else if (angle == -halfPi) {
        result = {inset, height / 2};
    } else if (angle == -quarterPi) {
        result = {inset, inset};
    } else if (angle > -quarterPi && angle < quarterPi) {
        result = {static_cast<int32_t>(spanX * ((angle + quarterPi) / halfPi) + edge), inset};
    } else if (angle > quarterPi && angle < threeQuarterPi) {
        result = {width - inset, static_cast<int32_t>(spanY * ((angle - quarterPi) / halfPi) + edge)};
    } else if (angle > threeQuarterPi || angle < -threeQuarterPi) {
        if (angle < 0.0f) {
            angle = negate(angle);
            angle = angle - threeQuarterPi;
        } else {
            angle = negate((angle - pi) - quarterPi);
        }
        result = {static_cast<int32_t>(spanX * (angle / halfPi) + edge), height - inset};
    } else {
        angle = negate(angle);
        result = {inset, static_cast<int32_t>(spanY * ((angle - quarterPi) / halfPi) + edge)};
    }
    return {result[0] + framePart.x, result[1] + framePart.y};
}

void RetailMiniMap::draw2d(RetailMapState& map, RetailTargetMarker& targetMarker, const RetailMinimapScene& scene,
                           RetailHudDrawList& out)
{
    if (!scene.followed || !(element.flags & 1)) return;
    const auto& followedPosition = scene.followed->position;
    const float u = (followedPosition.x - map.minX) / (map.maxX - map.minX);
    const float v = (negate(followedPosition.y) - map.minY) / (map.maxY - map.minY);
    const int32_t pixelX = static_cast<int32_t>(u * static_cast<float>(static_cast<int32_t>(map.textureWidth)));
    const float pixelY = v * static_cast<float>(static_cast<int32_t>(map.textureHeight));
    const auto direction = cameraDirection(scene);
    float cosine = direction.x * 0.0f + direction.y;
    cosine = cosine + direction.z * 0.0f;
    cosine = cosine / static_cast<float>(length(direction));
    float rotation = libAcos(clampCosine(cosine));
    if (!(direction.x > 0.0f)) rotation = negate(rotation);
    map.rotation = rotation;
    map.offset = {u, v};
    map.scale = scale;
    const auto& framePart = part();
    const auto& frameModule = module();
    const int32_t width = int16_t(frameModule.width), height = int16_t(frameModule.height);
    const int32_t left = pixelX - (width >> 1);
    const int32_t top = static_cast<int32_t>(pixelY) - (height >> 1);
    const std::array<int32_t, 4> clip{left + inset, top + inset, (width - inset) + left, (height - inset) + top};
    map.pixel = {framePart.x + inset, framePart.y + inset};
    map.clip = clip;
    map.draw(out);
    RetailHudCommand background;
    background.frame = element.frame;
    out.push_back(background);
    const auto northXY = calculateXYOffset(map, scene, {0.0f, 1.0f, 0.0f}, clip, true, false);
    RetailHudCommand compass;
    compass.frame = northFrame;
    compass.x = northXY[0];
    compass.y = northXY[1];
    out.push_back(compass);
    for (auto& entry : tracked) {
        if (!scene.object) throw std::logic_error("MiniMap::draw2d has tracked objects but no object source.");
        const auto object = scene.object(entry.object);
        if (object.category == 13) continue;
        bool special = false;
        if (object.category == 15 && object.itemKind == 3) {
            if (scene.wantedLevel <= 0 || !object.itemUnlocked) continue;
            special = true;
        }
        const auto xy = calculateXYOffset(map, scene, object.position, clip, false, special);
        if (xy[0] <= 0 || xy[1] <= 0) continue;
        entry.marker.x = static_cast<float>(xy[0]);
        entry.marker.y = static_cast<float>(xy[1]);
        entry.marker.z = 0.0f;
        entry.marker.draw(*sprite, out);
    }
    const auto front = retailIrrNormalize(scene.followed->front);
    float heading = dot(direction, front);
    heading = heading / (static_cast<float>(length(direction)) * static_cast<float>(length(front)));
    float angle = libAcos(clampCosine(heading));
    const auto rotated = retailIrrRotateXYBy(direction, 90.0);
    if (dot(rotated, front) > 0.0f) angle = negate(angle);
    targetMarker.angle = angle;
    targetMarker.x = width / 2 + framePart.x;
    targetMarker.y = height / 2 + framePart.y;
    targetMarker.draw(*sprite, out);
}

void retailDisplayOnMinimap(RetailMiniMap* minimap, uint32_t& objectFlags, uint64_t object, int32_t icon,
                            bool visible, bool animate)
{
    if (visible) {
        if (objectFlags & 0x20u) return;
        if (minimap) minimap->registerForMapTracking(object, icon, animate);
        objectFlags |= 0x20u;
    } else {
        objectFlags &= ~0x20u;
        if (minimap) minimap->deregisterForMapTracking(object, icon);
    }
}
