#include "retail_sky.h"

namespace {
constexpr std::uint32_t color(std::uint32_t a, std::uint32_t r, std::uint32_t g, std::uint32_t b)
{
    return a << 24 | r << 16 | g << 8 | b;
}

// Literal SColor(a, r, g, b) band colors c0 (top) .. c3 (bottom).
constexpr std::array<std::uint32_t, 4> constructorColors{
    color(150, 255, 235, 50), color(255, 255, 242, 160), color(255, 255, 255, 255), color(255, 225, 184, 140)};
constexpr std::array<std::uint32_t, 4> enabledColors{
    color(255, 55, 82, 95), color(255, 115, 153, 177), color(255, 150, 210, 220), color(255, 255, 255, 255)};
constexpr std::array<std::uint32_t, 4> disabledColors{
    color(150, 255, 235, 50), color(255, 255, 242, 160), color(255, 255, 255, 255), color(255, 255, 255, 255)};

constexpr float edge = 4560.f, bottom = -783.75f;
// The eight ring corners in vertex order: (+,+) (+,-) (+,-) (-,-) (-,-) (-,+) (-,+) (+,+).
constexpr std::array<std::array<float, 2>, 8> ring{{{edge, edge}, {edge, -edge}, {edge, -edge}, {-edge, -edge},
                                                    {-edge, -edge}, {-edge, edge}, {-edge, edge}, {edge, edge}}};
constexpr std::array<std::array<float, 2>, 4> floorCorners{{{edge, edge}, {edge, -edge}, {-edge, -edge}, {-edge, edge}}};
}

RetailBillboardPoint retailSunOffset(const RetailBillboardPoint& anchor)
{
    auto position = retailSceneNormalizeVector(anchor);
    for (auto& component : position) component *= retailSunDistance;
    return position;
}

RetailSceneMatrix retailSkyBoxRelative()
{
    CityNode node{};
    node.translation = {0, 0, 0};
    node.rotation = retailSceneEulerQuaternion(retailSkyBoxRotationX, 0, 0);
    node.scale = {1, 1, 1};
    return retailSceneMultiply(retailSceneIdentity, retailSceneRelative(node));
}

RetailSceneMatrix retailCameraChildAbsolute(const RetailSceneMatrix& camera, const RetailBillboardPoint& position)
{
    CityNode node{};
    node.translation = position;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    return retailSceneMultiply(camera, retailSceneRelative(node));
}

void RetailSkyBox::writeVertices(float middle, float upper)
{
    // Rows of eight: bottom (c3), middle (c2), upper (c1) with UVs; upper again and top (c0)
    // with zero UVs; then the four bottom floor corners (c3).
    const std::array<float, 5> heights{bottom, middle, upper, upper, edge};
    const std::array<std::uint32_t, 5> bands{bandColors[3], bandColors[2], bandColors[1], bandColors[1], bandColors[0]};
    const std::array<float, 3> firstV{0.25f, 0.125f, 0.f};
    for (size_t row = 0; row < heights.size(); ++row)
        for (size_t i = 0; i < 8; ++i) {
            auto& vertex = skyVertices[row * 8 + i];
            vertex.position = {ring[i][0], heights[row], ring[i][1]};
            vertex.normal = {0, 1, 0};
            vertex.color = bands[row];
            vertex.texture = {0, 0};
            if (row < 3) vertex.texture = {float(i & 1), firstV[row] + 0.25f * float(i / 2)};
        }
    for (size_t i = 0; i < floorCorners.size(); ++i) {
        auto& vertex = skyVertices[40 + i];
        vertex.position = {floorCorners[i][0], bottom, floorCorners[i][1]};
        vertex.normal = {0, 1, 0};
        vertex.color = bandColors[3];
        vertex.texture = {0, 0};
    }
}

RetailSkyBox::RetailSkyBox(std::uint64_t texture, RetailSkyTextureState& textureState, std::uint64_t sunTexture,
                           const RetailBillboardPoint& anchorPosition)
{
    // Default S3DVertex fields are zero; vertices 44 and 45 are never written (their color
    // word is the allocator's, unreferenced by the 84 indices). Box reset to (0,0,0).
    skyMaterial.setType(retailSkyBoxMaterialType);
    skyMaterial.state.setFlag(4, false);
    skyMaterial.state.setFlag(2, false);
    skyMaterial.state.setFlag(256, false);
    skyMaterial.state.setFlag(16, false);
    const auto touch = [&] {
        if (textureState.parameter38 != 1) { textureState.parameter38 = 1; textureState.dirty |= 4; }
        if (textureState.parameter39 != 1) { textureState.parameter39 = 1; textureState.dirty |= 8; }
    };
    touch();
    skyMaterial.setTexture(0, texture);
    touch();

    bandColors = constructorColors;
    writeVertices(261.25f, 1306.25f);

    size_t index = 0;
    for (std::uint16_t base : {0, 8, 24})
        for (std::uint16_t i = 0; i < 8; i += 2) {
            const std::uint16_t next = std::uint16_t((i + 1) % 8);
            for (std::uint16_t value : {std::uint16_t(base + i), std::uint16_t(base + i + 8), std::uint16_t(base + next),
                                        std::uint16_t(base + next), std::uint16_t(base + i + 8), std::uint16_t(base + next + 8)})
                skyIndices[index++] = value;
        }
    for (std::uint16_t value : {32, 35, 33, 35, 32, 37, 40, 41, 43, 41, 42, 43})
        skyIndices[index++] = value;

    auto& sunMaterial = sunBillboard.material();
    sunMaterial.setTexture(0, sunTexture);
    sunMaterial.setType(13);
    sunMaterial.state.setFlag(4, true);
    sunMaterial.state.setFlag(2, false);
    sunMaterial.state.setFlag(128, false);
    sunMaterial.state.setFlag(256, false);
    sunMaterial.state.setFlag(512, false);
    sunBillboard.setSize({1024.f, 1024.f});
    sunRelativePosition = retailSunOffset(anchorPosition);
}

void RetailSkyBox::setSkyColor(bool enabled)
{
    bandColors = enabled ? enabledColors : disabledColors;
    writeVertices(783.75f, 2090.f);
}

RetailSkyBox::RenderResult RetailSkyBox::render(const RenderInput& in)
{
    RenderResult result;
    if (!in.cameraAndDriver) return result;
    result.ran = true;
    result.world = in.absolute;
    for (size_t i = 0; i < 3; ++i) result.world[12 + i] = in.cameraPosition[i];
    sunRelativePosition = retailSunOffset(in.anchorPosition);
    // setPosition marks the node dirty, so updateAbsolutePosition(false) recomputes
    // parent * relative; the hidden sun has no children.
    sunAbsoluteMatrix = retailCameraChildAbsolute(in.cameraAbsolute, sunRelativePosition);
    RetailIrrBillboard::RenderInput sun;
    sun.position = {sunAbsoluteMatrix[12], sunAbsoluteMatrix[13], sunAbsoluteMatrix[14]};
    sun.cameraPosition = in.cameraPosition;
    sun.cameraTarget = in.cameraTarget;
    sun.cameraUp = in.cameraUp;
    sun.draw = false;
    sunBillboard.render(sun, true);
    return result;
}

RetailSunGlow retailCreateSunGlow(std::uint64_t glowTexture, const RetailBillboardPoint& anchorPosition)
{
    RetailSunGlow glow;
    auto& material = glow.billboard.material();
    material.setTexture(0, glowTexture);
    material.setType(13);
    material.state.setFlag(2, false);
    material.state.setFlag(128, false);
    material.state.setFlag(256, false);
    material.state.setFlag(512, false);
    glow.billboard.setSize({2048.f, 2048.f});
    glow.position = retailSunOffset(anchorPosition);
    return glow;
}

bool retailSwitchContextSky(RetailSkyBox& sky, std::uint64_t loadedTexture, bool jail)
{
    const std::uint64_t texture = jail ? 0 : loadedTexture;
    if (sky.material().textures[0] == texture)
        return false;
    sky.setSkyColor(jail);
    sky.setMaterialTexture(0, texture);
    return true;
}
