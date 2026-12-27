#include "retail_material.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void write(const RetailMaterialState& state)
{
    std::cout << state.vertexColorControl << ' ' << state.flags << ' ' << state.ambient << ' '
              << state.emissive << ' ' << state.specular << ' ' << state.diffuse << ' ' << state.dirtyFlags;
}

void fixtures()
{
    RetailMaterialState state;
    require(state.vertexColorControl == 1 && state.flags == 0x387 && state.dirtyFlags == 0xfc &&
            state.ambient == 0xffffffff && state.diffuse == 0xffffffff &&
            state.specular == 0xffffffff && state.emissive == 0, "Original material constructor scalars");
    state.dirtyFlags = 0;
    state.setColor(0x87654321, 0);
    require(state.diffuse == 0x87654321 && state.dirtyFlags == 8, "Current color has its own dirty bit");
    state.setFlag(4, false);
    require(state.vertexColorControl == 0 && !(state.flags & 4) && state.dirtyFlags == 9,
            "Public flag4 changes word0 and derived tracking; it is not stored flag4");
    require(!state.usesVertexColors(true), "Requested lighting with public vertex colors disabled selects constant");
    state.setFlag(2, false);
    require(state.usesVertexColors(true) && !state.usesVertexColors(false),
            "Lighting-disabled selector still requires an actual stream");
    const auto rgba = retailMaterialRgba(0x87654321);
    require(rgba == std::array<float, 4>{33.f / 255, 67.f / 255, 101.f / 255, 135.f / 255},
            "Literal GL RGBA bytes, without a red/blue packed-color swap");
    state.setAlpha(0x123, 1);
    require(state.diffuse == 0x87654321, "SetAlpha selectors1/2/3 have no mutation");
    state.setAlpha(0x123, 0);
    require(state.diffuse == 0x23654321, "Original alpha uses its low byte and preserves RGB");
}

void corpus(bool dump)
{
    const std::uint32_t flags[]{0, 1, 2, 4, 6, 16, 32, 512, 1024, 0x80000000u, 0xffffffffu};
    const std::uint32_t dirty[]{0, 0x81, 0xffffffff};
    const std::uint32_t selectors[]{0, 1, 2, 3, 4, 0xffffffff};
    size_t count = 0;
    const auto run = [&](RetailMaterialState state, unsigned operation, std::uint32_t argument,
                         std::uint32_t value) {
        const auto before = state;
        if (operation == 0) state.setFlag(argument, value != 0);
        else if (operation == 1) state.setColor(value, argument);
        else state.setAlpha(value, argument);
        if (dump) {
            std::cout << "material "; write(before);
            std::cout << ' ' << operation << ' ' << argument << ' ' << value << ' '; write(state);
            std::cout << ' ' << state.usesVertexColors(false) << ' ' << state.usesVertexColors(true) << '\n';
        }
        ++count;
    };
    for (unsigned profile = 0; profile < 32; ++profile) {
        RetailMaterialState state;
        state.vertexColorControl = 0xa0 | (profile & 1);
        state.flags = 0x380 | ((profile & 2) ? 2 : 0) | ((profile & 4) ? 4 : 0);
        state.ambient = 0x87654321;
        state.diffuse = (profile & 8) ? state.ambient : 0x12345678;
        state.emissive = (profile & 16) ? 0xffffffff : 0;
        for (const auto bits : dirty) {
            state.dirtyFlags = bits;
            for (const auto flag : flags)
                for (unsigned value = 0; value < 2; ++value) run(state, 0, flag, value);
            for (const auto selector : selectors) {
                for (const auto color : {0u, 0xffffffffu, 0x87654321u, 0x12345678u})
                    run(state, 1, selector, color);
                for (const auto alpha : {0u, 0x87u, 0x123u, 0xffffffffu})
                    run(state, 2, selector, alpha);
            }
        }
    }
    require(count == 6720, "Every original branch corpus entry emitted");
    std::cout << count << " material flag/color/alpha mutation cases\n";
}
}

// OG-754: port/build/reviews/OG-754/arm/og754_cull.py ran the original setBasicRenderStates 0x2c6661 over every change between
// these flag words: neither off, 0x200 GL_BACK, 0x400 GL_FRONT, 0x600 GL_FRONT_AND_BACK.
void culling()
{
    RetailMaterialState material;
    if (!material.cullsBackFaces()) throw std::runtime_error("the SMaterial constructor's flags 0x387 cull back faces");
    material.setFlag(0x200, false);
    if (material.cullsBackFaces()) throw std::runtime_error("without flag 0x200 a material is drawn from both sides");
    for (const std::uint32_t flags : {0x400u, 0x600u}) {
        material.flags = flags;
        bool refused = false;
        try { (void)material.cullsBackFaces(); } catch (const std::logic_error&) { refused = true; }
        if (!refused) throw std::runtime_error("front-face culling is not drawn silently");
    }
}

// OG-754 review: the pipeline of setBasicRenderStates' flags.
void pipelineVariants()
{
    const auto variant = [](std::uint32_t flags, bool blended) {
        RetailMaterialState material;
        material.flags = flags;
        try { return static_cast<int>(material.pipelineVariant(blended)); } catch (const std::logic_error&) { return -1; }
    };
    const auto expect = [&](std::uint32_t flags, bool blended, int wanted) {
        if (variant(flags, blended) != wanted)
            throw std::runtime_error("the pipeline of the flags " + std::to_string(flags) + (blended ? " (blended)" : " (opaque)"));
    };
    for (const bool blended : {false, true}) {
        expect(0x387, blended, 1);  // the constructor's
        expect(0x397, blended, 1);
        expect(0x197, blended, 0);
        expect(0x317, blended, 3);  // no depth test
        expect(0x5, blended, 2);    // nor a mask, which changes nothing without the test
        expect(0x196, blended, -1); // flat
        expect(0x597, blended, -1); // culls front faces
        expect(0x297, blended, blended ? 1 : -1); // no depth mask
    }
}

// OG-758: the glTexParameteri values the original sends (port/build/reviews/OG-758/arm/og758_sampler.py runs its own code).
void textureParameters()
{
    const auto parameters = retailLoadedTextureParameters(1, true);
    require(retailTextureFilter(parameters.minFilter) == 0x2601 && retailTextureFilter(parameters.magFilter) == 0x2601,
            "A loaded texture is filtered with GL_LINEAR both ways, without mipmaps");
    require(retailTextureWrap(parameters.wrapS) == 0x2901 && retailTextureWrap(parameters.wrapT) == 0x2901,
            "A loaded texture repeats");
    const std::uint32_t filters[]{0x2600, 0x2601, 0x2700, 0x2701, 0x2702, 0x2703}, wraps[]{0x2901, 0x812f, 0x812f, 0x812f, 0x2901};
    for (std::uint8_t i = 0; i < 6; ++i) require(retailTextureFilter(i) == filters[i], "The filter table 0x412f6c");
    for (std::uint8_t i = 0; i < 5; ++i) require(retailTextureWrap(i) == wraps[i], "The wrap table 0x412f84 (1: the sky's GL_CLAMP_TO_EDGE)");
    const auto throws = [](auto call) { try { call(); } catch (const std::logic_error&) { return true; } return false; };
    require(throws([] { retailTextureFilter(6); }) && throws([] { retailTextureWrap(5); }), "Indices outside the tables");
    require(throws([] { retailLoadedTextureParameters(9, true); }) && throws([] { retailLoadedTextureParameters(0, true); }),
            "A file with mip levels, which the original uploads incompletely, is refused");
    require(throws([] { retailLoadedTextureParameters(1, false); }), "A BMP, PNG or TGA file, which gets mipmaps in the original, is refused");
}

int main(int argc, char** argv)
{
    try {
        textureParameters();
        fixtures();
        culling();
        pipelineVariants();
        corpus(argc > 1 && std::string_view(argv[1]) == "--oracle-dump");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
