// OG-752: session_ui_renderer.h against session_ui_reference.h: generated 2D lists are drawn by Vulkan without a window,
// layer after layer, and each layer is compared with the CPU reference over the same picture (sessionUiCheck). Lists with one
// fault each show that the comparison sees it.
#include "session_ui_reference.h"
#include "session_ui_renderer.h"
#include "vulkan_recovery.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct NoDevice : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void require(bool condition, const std::string& what)
{
    if (!condition) throw std::runtime_error(what);
}

struct Gpu {
    HMODULE loader = nullptr;
    PFN_vkGetInstanceProcAddr get = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;

    template <class Function> Function load(const char* name) const { return reinterpret_cast<Function>(get(instance, name)); }
#define VK(name) load<PFN_##name>(#name)
    Gpu()
    {
        loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!loader) throw NoDevice("no Vulkan loader");
        get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        if (VK(vkCreateInstance)(&info, nullptr, &instance) != VK_SUCCESS) throw NoDevice("no Vulkan instance");
        std::uint32_t count = 0;
        VK(vkEnumeratePhysicalDevices)(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> all(count);
        if (count) VK(vkEnumeratePhysicalDevices)(instance, &count, all.data());
        std::uint32_t family = 0;
        for (auto candidate : all) {
            std::uint32_t families = 0;
            VK(vkGetPhysicalDeviceQueueFamilyProperties)(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> list(families);
            VK(vkGetPhysicalDeviceQueueFamilyProperties)(candidate, &families, list.data());
            for (family = 0; family < families && !(list[family].queueFlags & VK_QUEUE_GRAPHICS_BIT); ++family) {}
            if (family == families) continue;
            gpu = candidate;
            break;
        }
        if (!gpu) throw NoDevice("no Vulkan graphics device");
        VkPhysicalDeviceProperties properties{};
        VK(vkGetPhysicalDeviceProperties)(gpu, &properties);
        std::cout << "Device: " << properties.deviceName << '\n';
        const float priority = 1;
        VkDeviceQueueCreateInfo queues{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queues.queueFamilyIndex = family;
        queues.queueCount = 1;
        queues.pQueuePriorities = &priority;
        VkDeviceCreateInfo made{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        made.queueCreateInfoCount = 1;
        made.pQueueCreateInfos = &queues;
        checkVulkan(VK(vkCreateDevice)(gpu, &made, nullptr, &device), "vkCreateDevice");
        VK(vkGetDeviceQueue)(device, family, 0, &queue);
        VkCommandPoolCreateInfo pools{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pools.queueFamilyIndex = family;
        checkVulkan(VK(vkCreateCommandPool)(device, &pools, nullptr, &pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = pool;
        allocation.commandBufferCount = 1;
        checkVulkan(VK(vkAllocateCommandBuffers)(device, &allocation, &command), "vkAllocateCommandBuffers");
    }
    ~Gpu()
    {
        if (device) {
            VK(vkDestroyCommandPool)(device, pool, nullptr);
            VK(vkDestroyDevice)(device, nullptr);
        }
        if (instance) VK(vkDestroyInstance)(instance, nullptr);
        if (loader) FreeLibrary(loader);
    }
    void begin() const
    {
        checkVulkan(VK(vkResetCommandPool)(device, pool, 0), "vkResetCommandPool");
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checkVulkan(VK(vkBeginCommandBuffer)(command, &info), "vkBeginCommandBuffer");
    }
    void end(bool submits) const
    {
        checkVulkan(VK(vkEndCommandBuffer)(command), "vkEndCommandBuffer");
        if (!submits) return;
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount = 1;
        info.pCommandBuffers = &command;
        checkVulkan(VK(vkQueueSubmit)(queue, 1, &info, VK_NULL_HANDLE), "vkQueueSubmit");
        checkVulkan(VK(vkQueueWaitIdle)(queue), "vkQueueWaitIdle");
    }
};

// ---------------------------------------------------------------- comparison
struct Tally {
    std::uint64_t layers = 0, drawn = 0, one = 0, two = 0, more = 0, undecided = 0, otherSide = 0;
    unsigned most = 0;
};
std::map<std::string, Tally> tallies;
int failures = 0;

// `drawn` on the device, each layer held against the reference's picture of the same layer of `wanted`. Returns how many pixels
// are wrong.
std::uint64_t check(const Gpu& gpu, SessionUiRenderer& renderer, const SessionUiDraws& drawn, const SessionUiDraws& wanted,
                    const std::function<void(const char*, const SessionUiDifference&, const Image&)>& found)
{
    renderer.prepare(drawn);
    gpu.begin();
    renderer.record(gpu.command, drawn, SessionUiRenderer::Readback::layers);
    gpu.end(true);
    renderer.finished(true);
    require(renderer.snapshots() == drawn.layers().size() + 1, "one picture a layer and the one before them");
    require(drawn.layers().size() == wanted.layers().size(), "the lists have the same layers");
    const auto clear = *drawn.clear() | 0xff000000u;
    auto before = renderer.snapshot(0);
    require(std::all_of(before.bgra.begin(), before.bgra.end(), [&](auto pixel) { return pixel == clear; }), "the clear colour");
    std::uint64_t wrong = 0;
    for (std::size_t i = 0; i < wanted.layers().size(); ++i) {
        auto after = renderer.snapshot(i + 1);
        const auto difference = sessionUiCheck(wanted, wanted.layers()[i].firstOp, wanted.layerEnd(i), before, after);
        found(wanted.layers()[i].name, difference, after);
        wrong += difference.wrong;
        before = std::move(after);
    }
    return wrong;
}

void compare(const Gpu& gpu, SessionUiRenderer& renderer, const SessionUiDraws& draws)
{
    check(gpu, renderer, draws, draws, [](const char* name, const SessionUiDifference& found, const Image& after) {
        auto& tally = tallies[name];
        ++tally.layers;
        tally.drawn += found.changed;
        tally.one += found.one;
        tally.two += found.two;
        tally.more += found.more;
        tally.undecided += found.undecided;
        tally.otherSide += found.otherSide;
        tally.most = std::max(tally.most, found.most);
        if (found.wrong && ++failures <= 20)
            std::cerr << "FAIL: " << name << ": " << found.wrong << " pixels wrong by up to " << found.wrongBy << ", first at "
                      << found.wrongAt % after.width << ',' << found.wrongAt / after.width << " of " << after.width << 'x'
                      << after.height << ": " << std::hex << after.bgra[found.wrongAt] << " instead of "
                      << found.reference.bgra[found.wrongAt] << std::dec << '\n';
    });
}

// ---------------------------------------------------------------- generated lists
struct Generator {
    std::mt19937 random;
    std::vector<Image> textures;

    explicit Generator(unsigned seed) : random(seed) { renew(); }
    int below(int limit) { return int(random() % unsigned(limit)); }
    float between(float low, float high) { return low + (high - low) * float(random() % 65536) / 65536.f; }
    Image noise(std::uint32_t width, std::uint32_t height)
    {
        Image image{width, height, std::vector<std::uint32_t>(std::size_t(width) * height)};
        for (auto& texel : image.bgra) {
            texel = std::uint32_t(random());
            if (below(4) == 0) texel &= 0x00ffffffu;
            else if (below(3) == 0) texel |= 0xff000000u;
        }
        return image;
    }
    void renew()
    {
        textures.clear();
        for (int i = 0; i < 6; ++i) textures.push_back(noise(1u << (1 + below(8)), 1u << (1 + below(8))));
    }
    const Image& texture() { return textures[std::size_t(below(int(textures.size())))]; }

    std::array<float, 16> world(bool turned, float width, float height)
    {
        auto m = RetailSpriteGlobals::identity;
        if (turned) { // TargetMarker::draw and Wheel::draw2d: about a point of the screen
            const float angle = between(-3.2f, 3.2f), x = between(0, width), y = between(0, height);
            m[0] = m[5] = std::cos(angle);
            m[1] = std::sin(angle);
            m[4] = -m[1];
            m[12] = x - m[0] * x - m[4] * y;
            m[13] = y - m[1] * x - m[5] * y;
        } else if (below(2)) {
            m[12] = m[13] = -0.375f; // Application::Init
        }
        return m;
    }
    // A quad as the driver's 2D draws make them.
    void quad(SessionUiDraws& draws, bool turned, bool shaded)
    {
        const RetailDriver2DScreen screen = below(4) ? RetailDriver2DScreen{569, 320} : RetailDriver2DScreen{};
        const int width = screen.width ? screen.width : int(draws.width()), height = screen.height ? screen.height : int(draws.height());
        const int x = below(width + 40) - 20, y = below(height + 40) - 20;
        std::array<std::int32_t, 4> dest{x, y, x + 1 + below(width / 2 + 1), y + 1 + below(height / 2 + 1)};
        if (below(8) == 0) std::swap(dest[0], dest[2]);
        const bool textured = below(5) != 0;
        const auto& image = texture();
        std::array<std::int32_t, 4> source{below(int(image.width)), below(int(image.height)), 0, 0};
        source[2] = source[0] + (below(3) ? std::abs(dest[2] - dest[0]) : 1 + below(int(image.width)));
        source[3] = source[1] + (below(3) ? std::abs(dest[3] - dest[1]) : 1 + below(int(image.height)));
        if (below(4) == 0) std::swap(source[0], source[2]);
        std::array<std::uint32_t, 4> colors;
        colors.fill(below(2) ? 0xffffffffu : std::uint32_t(random()));
        if (shaded)
            for (auto& color : colors) color = std::uint32_t(random());
        auto matrix = RetailSpriteGlobals::identity;
        if (textured && below(5) == 0) { // Map::draw's: a turn about the texture's centre
            const float angle = between(-3.2f, 3.2f);
            matrix[0] = matrix[5] = std::cos(angle);
            matrix[1] = std::sin(angle);
            matrix[4] = -matrix[1];
            matrix[8] = .5f - matrix[0] * .5f - matrix[4] * .5f;
            matrix[9] = .5f - matrix[1] * .5f - matrix[5] * .5f;
        }
        using Material = RetailDriver2DQuad::Material;
        const auto material = below(6) == 0 ? Material::solid : below(5) == 0 ? Material::additive : Material::alpha;
        retailDriver2DDrawQuad(textured ? &image : nullptr,
                               retailDriver2DQuad(dest, source, int(image.width), int(image.height), false, colors), material,
                               world(turned, float(width), float(height)), 0, draws, "test", matrix, screen);
    }
    SessionUiDraws::Fill fill(bool textured, bool transformed)
    {
        SessionUiDraws::Fill out;
        for (auto& channel : out.multiply) channel = float(below(256)) / 255.f;
        if (textured) {
            const auto& image = texture();
            out.texture = SessionUiTexture{image.bgra.data(), image.width, image.height, image.identity.value(), false, false,
                                           below(2) == 0, nullptr};
            if (transformed)
                for (auto& channel : out.add) channel = float(below(511) - 255) / 255.f;
        }
        return out;
    }
    // Corner `number` of a strip whose triangles do not overlap: from left to right, in turn above and below the middle.
    // `uv` is a shape's bitmap matrix, from the picture to texels (fill_style_bitmap's).
    SessionUiDraws::Point corner(const SessionUiDraws& draws, int number, int count, const std::array<float, 6>& uv)
    {
        const float width = float(draws.width()) + 40, height = float(draws.height()) + 40, step = width / float(count);
        const float x = step * (float(number) + between(.1f, .9f)) - 20;
        const float y = height * (number % 2 ? between(.55f, 1) : between(0, .45f)) - 20;
        return {x, y, uv[0] * x + uv[1] * y + uv[2], uv[3] * x + uv[4] * y + uv[5]};
    }
    void triangles(SessionUiDraws& draws, bool textured, bool mask = false)
    {
        static constexpr std::array<SessionUiDraws::Blend, 4> blends{{{0x302, 0x303}, {0x306, 0x303}, {1, 0x301}, {0x306, 1}}};
        const auto kind = std::size_t(below(6));
        auto style = mask ? SessionUiDraws::Fill{} : fill(textured, below(2) == 0);
        style.premultiply = !mask && textured && kind >= 1 && kind < 4;
        draws.beginTriangles(std::move(style), kind < 4 ? blends[kind] : blends[0], mask);
        const std::array<float, 6> uv{between(-3, 3), between(-3, 3), between(-99, 99), between(-3, 3), between(-3, 3), between(-99, 99)};
        const int count = 3 + below(6);
        auto a = corner(draws, 0, count, uv), b = corner(draws, 1, count, uv);
        for (int i = 2; i < count; ++i) { // shared edges are drawn once
            const auto c = corner(draws, i, count, uv);
            draws.triangle(a, b, c);
            a = b;
            b = c;
        }
    }
    void glyph(SessionUiDraws& draws)
    { // render_handler::draw_bitmap: a bitmap at its own size or scaled, on any place
        const auto& image = texture();
        auto style = fill(true, false);
        style.texture->texels = image.bgra.data();
        style.texture->width = image.width;
        style.texture->height = image.height;
        style.texture->identity = image.identity.value();
        const float scale = below(2) ? 1.f : between(.3f, 3), w = float(image.width), h = float(image.height);
        const float x = below(2) ? float(below(int(draws.width()))) : between(0, float(draws.width()));
        const float y = below(2) ? float(below(int(draws.height()))) : between(0, float(draws.height()));
        draws.beginTriangles(std::move(style), {});
        const SessionUiDraws::Point a{x, y, 0, 0}, b{x + w * scale, y, w, 0}, c{x, y + h * scale, 0, h},
            d{x + w * scale, y + h * scale, w, h};
        draws.triangle(a, b, c);
        draws.triangle(b, d, c);
    }

    SessionUiDraws list(std::uint32_t width, std::uint32_t height)
    {
        SessionUiDraws draws;
        draws.begin(width, height, std::uint32_t(random()));
        for (int i = 0; i < 4; ++i) {
            draws.layer("aligned quads");
            quad(draws, false, false);
            draws.layer("turned quads");
            quad(draws, true, false);
            draws.layer("shaded quads");
            quad(draws, below(2) == 0, true);
            draws.layer("plain triangles");
            triangles(draws, false);
            draws.layer("bitmap triangles");
            triangles(draws, true);
            draws.layer("glyphs");
            glyph(draws);
        }
        draws.layer("masks");
        triangles(draws, false, true);
        draws.maskWritten();
        triangles(draws, true);
        triangles(draws, false, true);
        triangles(draws, false, true);
        draws.maskWritten();
        glyph(draws);
        draws.endMask();
        triangles(draws, false);
        draws.endMask();
        draws.layer("images");
        const auto& image = texture();
        draws.image(image, 0, 0, float(width), float(height), between(0, 1), true);
        draws.image(texture(), float(width) / 4, 0, float(width) * 3 / 4, float(height), 1, below(2) == 0);
        draws.layer("rectangles");
        draws.fillRectangle(below(int(width)), below(int(height)), int(width), int(height) + 5, std::uint32_t(random()));
        return draws;
    }
};

// ---------------------------------------------------------------- faults that the comparison has to see
struct Change {
    std::function<void(RetailDriver2DQuad&)> quad;
    std::function<void(SessionUiDraws::Triangles&)> triangles;
    std::function<void(SessionUiDraws::Point&)> point;
    std::optional<std::size_t> leftOut; // this op is not drawn
    std::optional<std::size_t> later;   // this one changes places with the next
    bool openMasks = false;             // the masks are written and limit nothing
};

SessionUiDraws changed(const SessionUiDraws& from, const Change& change)
{
    SessionUiDraws out;
    out.begin(from.width(), from.height(), from.clear());
    std::size_t layer = 0;
    for (std::size_t place = 0; place < from.ops().size(); ++place) {
        for (; layer < from.layers().size() && from.layers()[layer].firstOp <= place; ++layer) out.layer(from.layers()[layer].name);
        auto i = place;
        if (change.later && (i == *change.later || i == *change.later + 1)) i = 2 * *change.later + 1 - i;
        if (change.leftOut == i) continue;
        const auto& op = from.ops()[i];
        if (op.kind == SessionUiDraws::Op::quad) {
            auto quad = from.quads()[op.index];
            if (change.quad) change.quad(quad);
            out.add(quad);
            continue;
        }
        if (op.kind == SessionUiDraws::Op::endMask) {
            if (change.openMasks) continue;
            while (out.masks() <= op.index) out.maskWritten();
            out.endMask();
            continue;
        }
        auto draw = from.triangleDraws()[op.index];
        if (change.openMasks && draw.writesMask) continue;
        while (!change.openMasks && out.masks() < draw.masks) out.maskWritten();
        if (change.triangles) change.triangles(draw);
        out.beginTriangles(draw.fill, draw.blend, draw.writesMask);
        for (auto at = draw.first; at < draw.first + draw.count; at += 3) {
            std::array<SessionUiDraws::Point, 3> p{from.points()[at], from.points()[at + 1], from.points()[at + 2]};
            if (change.point)
                for (auto& point : p) change.point(point);
            out.triangle(p[0], p[1], p[2]);
        }
    }
    return out;
}

// How far a blended byte lies from the exact value, beyond the half step of its own rounding: what RetailRoundingSteps allows.
void blendRounding(const Gpu& gpu, SessionUiRenderer& renderer)
{
    renderer.resize({640, 480}, VK_FORMAT_B8G8R8A8_UNORM);
    std::mt19937 random(5);
    Image picture{640, 480, std::vector<std::uint32_t>(640 * 480)};
    for (auto& texel : picture.bgra) texel = std::uint32_t(random());
    double most = 0;
    bool within = true;
    constexpr float share = 0.7f; // of the texels' colour and alpha: no whole bytes
    for (const std::uint32_t clear : {0xff000000u, 0xff305070u, 0xffffffffu}) {
        SessionUiDraws draws;
        draws.begin(640, 480, clear);
        draws.layer("blended");
        SessionUiDraws::Fill fill;
        fill.texture = SessionUiTexture{picture.bgra.data(), 640, 480, picture.identity.value(), true, false, false, nullptr};
        fill.multiply = {share, share, share, share};
        draws.beginTriangles(std::move(fill), {});
        draws.triangle({0, 0, 0, 0}, {1280, 0, 1280, 0}, {0, 960, 0, 960});
        renderer.prepare(draws);
        gpu.begin();
        renderer.record(gpu.command, draws, SessionUiRenderer::Readback::picture);
        gpu.end(true);
        renderer.finished(true);
        const auto drawn = renderer.snapshot(renderer.snapshots() - 1);
        for (std::size_t i = 0; i < picture.bgra.size(); ++i)
            for (const unsigned shift : {0u, 8u, 16u}) {
                const auto byte = [shift](std::uint32_t pixel) { return double((pixel >> shift) & 255u); };
                const double alpha = double(picture.bgra[i] >> 24) / 255 * share;
                const double exact = byte(picture.bgra[i]) * share * alpha + byte(clear) * (1 - alpha);
                const double off = std::abs(byte(drawn.bgra[i]) - exact) - 0.5;
                most = std::max(most, off);
                within &= off <= RetailRoundingSteps::blended(1 - alpha);
            }
    }
    std::cout << "A blended byte is up to " << most << " steps further off than its rounding.\n";
    require(within, "the device blends as exactly as RetailRoundingSteps supposes");
}

// One picture with every kind of draw as the game makes them, and the same with one fault each: the device draws the faulty
// list, and the comparison with the right one has to call pixels wrong.
void faults(const Gpu& gpu, SessionUiRenderer& renderer)
{
    renderer.resize({854, 480}, VK_FORMAT_B8G8R8A8_UNORM);
    Image picture{64, 64, std::vector<std::uint32_t>(64 * 64)}, glyph{16, 16, std::vector<std::uint32_t>(16 * 16)};
    for (std::uint32_t y = 0; y < 64; ++y)
        for (std::uint32_t x = 0; x < 64; ++x) { // slopes like those of a painted picture, and some outlines
            const std::uint32_t line = x / 7 % 2 != y / 9 % 2 ? 24 : 0;
            picture.bgra[y * 64 + x] = (128 + x) << 24 | (40 + 3 * x) << 16 | (30 + 2 * y + line) << 8 | (200 - x - y - line);
        }
    for (std::uint32_t y = 0; y < 16; ++y)
        for (std::uint32_t x = 0; x < 16; ++x) glyph.bgra[y * 16 + x] = (x + y / 4 > 6 && x + y / 4 < 12 && y > 2 ? 200u : 0u) << 24 | 0x40a0e0u;
    constexpr RetailDriver2DScreen screen{569, 320};
    SessionUiDraws right;
    right.begin(854, 480, 0xff305070u);
    using Material = RetailDriver2DQuad::Material;
    const auto quad = [&](const Image* texture, std::array<std::int32_t, 4> dest, Material material, std::uint32_t color, float angle) {
        auto world = RetailSpriteGlobals::identity;
        if (angle != 0) {
            const float x = float(dest[0] + dest[2]) / 2, y = float(dest[1] + dest[3]) / 2;
            world[0] = world[5] = std::cos(angle);
            world[1] = std::sin(angle);
            world[4] = -world[1];
            world[12] = x - world[0] * x - world[4] * y;
            world[13] = y - world[1] * x - world[5] * y;
        }
        retailDriver2DDrawQuad(texture, retailDriver2DQuad(dest, {0, 0, 64, 64}, 64, 64, false, {color, color, color, color}),
                               material, world, 0, right, "test", RetailSpriteGlobals::identity, screen);
    };
    right.layer("quads");
    quad(&picture, {20, 20, 84, 84}, Material::alpha, 0xffffffffu, 0);
    quad(&picture, {50, 50, 114, 114}, Material::alpha, 0xc0ffffffu, 0);
    right.layer("turned");
    quad(&picture, {150, 30, 214, 94}, Material::alpha, 0xffffffffu, 0.4f);
    right.layer("additive");
    quad(&picture, {250, 30, 314, 94}, Material::additive, 0xffffffffu, 0);
    right.layer("rectangle");
    quad(nullptr, {350, 30, 420, 94}, Material::alpha, 0x80204060u, 0);
    right.layer("shape");
    const auto fan = [&](const Image& image, bool linear, std::array<float, 4> at, float texels, SessionUiDraws::Blend blend, bool premultiply) {
        SessionUiDraws::Fill fill;
        fill.texture = SessionUiTexture{image.bgra.data(), image.width, image.height, image.identity.value(), false, linear, false, nullptr};
        fill.premultiply = premultiply;
        right.beginTriangles(std::move(fill), blend);
        right.triangle({at[0], at[1], 0, 0}, {at[2], at[1], texels, 0}, {at[0], at[3], 0, texels});
        right.triangle({at[2], at[1], texels, 0}, {at[2], at[3], texels, texels}, {at[0], at[3], 0, texels});
    };
    fan(picture, true, {40, 200, 140, 300}, 64, {}, false);
    right.layer("glyph");
    fan(glyph, false, {200.25f, 200.5f, 224.25f, 224.5f}, 16, {}, false);
    right.layer("blend");
    fan(picture, true, {300, 200, 400, 300}, 64, {1, 0x301}, true);
    right.layer("masked");
    right.beginTriangles({}, {}, true);
    right.triangle({500, 200, 0, 0}, {600, 200, 0, 0}, {500, 300, 0, 0});
    right.maskWritten();
    fan(picture, true, {480, 180, 640, 340}, 64, {}, false);
    right.endMask();

    std::map<std::string, std::uint64_t> wrong;
    const auto see = [&](const char* fault, const char* layer, const Change& change) {
        wrong.clear();
        check(gpu, renderer, changed(right, change), right,
              [&](const char* name, const SessionUiDifference& found, const Image&) { wrong[name] = found.wrong; });
        std::cout << "fault \"" << fault << "\" in " << layer << ": " << wrong[layer] << " pixels wrong\n";
        if (change.quad || change.triangles || change.point || change.leftOut || change.later || change.openMasks) {
            if (wrong[layer] < 10) {
                ++failures;
                std::cerr << "FAIL: the comparison does not see the fault \"" << fault << "\" in " << layer << '\n';
            }
        } else {
            for (const auto& [name, pixels] : wrong) failures += pixels != 0;
        }
    };
    const auto quads = [](auto edit) { Change c; c.quad = edit; return c; };
    const auto shapes = [](auto edit) { Change c; c.triangles = edit; return c; };
    const auto points = [](auto edit) { Change c; c.point = edit; return c; };
    see("none", "quads", {});
    for (const char* layer : {"quads", "turned", "additive", "rectangle"}) {
        see("blended as another material", layer, quads([](RetailDriver2DQuad& q) {
            q.material = q.material == Material::additive ? Material::alpha : Material::additive;
        }));
        see("not blended", layer, quads([](RetailDriver2DQuad& q) { q.material = Material::solid; }));
        see("half a pixel to the right", layer, quads([](RetailDriver2DQuad& q) { q.world[12] += .5f * 569 / 854; }));
        see("half a pixel down", layer, quads([](RetailDriver2DQuad& q) { q.world[13] += .5f * 320 / 480; }));
        see("cut one unit too narrow", layer, quads([](RetailDriver2DQuad& q) { // a clip that keeps the texel of each pixel
            for (const std::size_t i : {0, 1}) {
                q.corners[i].x -= 1;
                q.corners[i].u -= 1.f / 64;
            }
        }));
        see("4 of 255 darker", layer, quads([](RetailDriver2DQuad& q) {
            for (auto& corner : q.corners) corner.color -= 0x04040404u;
        }));
    }
    for (const char* layer : {"quads", "turned", "additive"})
        see("half a texel off", layer, quads([](RetailDriver2DQuad& q) {
            for (auto& corner : q.corners) corner.u += .5f / 64;
        }));
    for (const char* layer : {"shape", "blend", "glyph"}) {
        see("the other filter", layer, shapes([](SessionUiDraws::Triangles& t) {
            if (t.fill.texture) t.fill.texture->linear = !t.fill.texture->linear;
        }));
        see("half a pixel to the right", layer, points([](SessionUiDraws::Point& p) { p.x += .5f; }));
        see("another blend", layer, shapes([](SessionUiDraws::Triangles& t) { t.blend.destination = 1; }));
    }
    see("red and blue exchanged", "shape", shapes([](SessionUiDraws::Triangles& t) {
        if (t.fill.texture) t.fill.texture->bgra = true;
    }));
    see("not premultiplied", "blend", shapes([](SessionUiDraws::Triangles& t) { t.fill.premultiply = false; }));
    Change change;
    change.later = 0;
    see("the wrong order", "quads", change);
    change = {};
    change.openMasks = true;
    see("no mask", "masked", change);
    for (std::size_t i = 0; i < right.layers().size(); ++i) {
        change = {};
        change.leftOut = right.layerEnd(i) - (std::strcmp(right.layers()[i].name, "masked") == 0 ? 2 : 1);
        see("a draw left out", right.layers()[i].name, change);
    }
}

void run(bool quick)
{
    const Gpu gpu;
    SessionUiRenderer renderer;
    const SessionUiRenderer::Device device{gpu.get, gpu.instance, gpu.gpu, gpu.device};
    renderer.create(device);
    constexpr std::array<VkExtent2D, 5> sizes{{{854, 480}, {569, 320}, {640, 360}, {1000, 700}, {1, 1}}};
    constexpr std::array<VkFormat, 4> formats{VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM,
                                              VK_FORMAT_R8G8B8A8_SRGB};
    Generator generator(752);
    for (int i = 0; i < (quick ? 12 : 60); ++i) {
        renderer.resize(sizes[std::size_t(i) % sizes.size()], formats[std::size_t(i / 5) % formats.size()]);
        if (i % 3 == 0) generator.renew();
        compare(gpu, renderer, generator.list(renderer.extent().width, renderer.extent().height));
    }

    // A frame that is recorded and never submitted (no swapchain image): its textures are uploaded with the next one.
    renderer.resize({320, 200}, VK_FORMAT_B8G8R8A8_UNORM);
    generator.renew();
    const auto draws = generator.list(320, 200);
    renderer.prepare(draws);
    gpu.begin();
    renderer.record(gpu.command, draws);
    gpu.end(false);
    renderer.finished(false);
    compare(gpu, renderer, draws);

    blendRounding(gpu, renderer);
    faults(gpu, renderer);
    renderer.resize({320, 200}, VK_FORMAT_B8G8R8A8_UNORM);

    // An empty list keeps the picture; a list without layers has no more snapshots than the first.
    SessionUiDraws empty;
    empty.begin(320, 200, 0xff102030u);
    compare(gpu, renderer, empty);

    // The textures' heap: many textures push the old ones out, and one frame with more than it holds makes it grow.
    const auto old = renderer.statistics();
    for (int frame = 0; frame < (quick ? 6 : 20); ++frame) {
        std::vector<Image> images;
        const int count = frame == 5 ? 6 : 2;
        for (int i = 0; i < count; ++i) images.push_back(generator.noise(1024, 1024));
        SessionUiDraws many;
        many.begin(320, 200, 0);
        for (const auto& image : images) {
            many.layer("many textures");
            many.image(image, float(generator.below(300)), 0, 320, 200, 1, true);
        }
        compare(gpu, renderer, many);
    }
    const auto full = renderer.statistics();
    std::cout << "Texture heap: " << old.textureBytes << " then " << full.textureBytes << " bytes, " << full.uploads
              << " uploads, " << full.evictions << " evictions.\n";
    require(full.evictions > old.evictions && full.textureBytes > old.textureBytes, "the heap evicts and grows");
    require(full.textureBytes <= (64u << 20), "the heap does not grow without end");

    // A lost device: everything goes and comes again.
    renderer.destroy();
    require(renderer.statistics().objects == 0 && renderer.statistics().memory == 0, "no Vulkan object is left");
    renderer.create(device);
    renderer.resize({320, 200}, VK_FORMAT_B8G8R8A8_UNORM);
    compare(gpu, renderer, draws);
    renderer.destroy();
    require(renderer.statistics().objects == 0 && renderer.statistics().memory == 0, "no Vulkan object is left");

    std::cout << "layer: layers, pixels it changed, 1 step off, 2, more, most; undecided pixels, of them decided the other way\n";
    for (const auto& [name, tally] : tallies) {
        std::cout << name << ": " << tally.layers << ", " << tally.drawn << ", " << tally.one << ", " << tally.two << ", "
                  << tally.more << ", " << tally.most << "; " << tally.undecided << ", " << tally.otherSide << '\n';
    }
}
} // namespace

int main(int argc, char** argv)
{
    try {
        bool quick = false;
        for (int i = 1; i < argc; ++i) quick |= std::strcmp(argv[i], "--quick") == 0;
        run(quick);
    } catch (const NoDevice& missing) {
        std::cout << "OG-752 skip: " << missing.what() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    if (failures) std::cerr << failures << " failures\n";
    return failures != 0;
}
