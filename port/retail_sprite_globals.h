#pragma once

// OG-284b: ASprite's two paint statics, owned in one place.
//
//   ASprite::s_global_color      .bss 0x4bb778 (irr::video::SColor*, 4 bytes; GOT +0x44f0)
//   ASprite::s_global_transform  .bss 0x4bb734 (irr::core::matrix4, 0x44 bytes: M[16] and the
//                                definitelyIdentityMatrix byte at +0x40; GOT +0x2334)
//
// PaintModule 0x349e15 is their only reader (literals 0x34a008 / 0x34a00c): setTransform(1, s_global_transform)
// (driver vt+0x3c) before and draw2DImage(..., s_global_color, true) (vt+0xc4) for every module. The writers,
// from every GOT +0x2334 / +0x44f0 literal in libsanangeles.so (llvm-objdump --mcpu=arm1136jf-s; the decompiled
// sources agree):
//
//   s_global_transform
//     static initialiser 0x34a184 (via 0x34a21c)  new (&s_global_transform) matrix4: the identity
//     Application::Init 0x2d55c2..0x2d55f6         memcpy 0x41 bytes of a stack matrix4: the identity with
//                                                  M[12] = M[13] = -0.375f (literal 0x2d57dc = 0xbec00000),
//                                                  M[14] = 0 (0x2d57e0) and the +0x40 byte 0 (setTranslation)
//     TargetMarker::draw 0x32be75                  a rotation for its two paints, then matrix4() (identity)
//     Wheel::draw2d 0x32ccf5                       a rotation for its paint (flags & 2), then matrix4()
//   s_global_color
//     HudElement / HitWarning / AnalogStick / AnimatedButton / SlideControl draw2d set it to their colour array
//     around their paints and store NULL after them (0x3288a1, 0x328641, 0x326495, 0x327059, 0x32b42d).
//
// So s_global_color is NULL outside those widgets' own draw2d, and s_global_transform is Application::Init's
// (-0.375, -0.375, 0) translation from Init until the first TargetMarker::draw (enabled) or Wheel::draw2d
// (flags & 2) restores the identity. RetailApplication owns the instance (Application::Init's write); a
// component that paints an ASprite reads it from there (retail_loading_screen's GSLoading::draw).

#include <array>
#include <cstdint>
#include <optional>

struct RetailSpriteGlobals {
    static constexpr std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    // s_global_color: std::nullopt is NULL; otherwise the four SColor corners (ARGB) it points to.
    std::optional<std::array<std::uint32_t, 4>> color;
    // s_global_transform M[0..15] (column-major, irr::core::matrix4) and its +0x40 definitelyIdentityMatrix byte.
    // The default is the static initialiser's matrix4().
    std::array<float, 16> transform = identity;
    bool definitelyIdentity = true;

    // Application::Init 0x2d55c2..0x2d55f6: matrix4 m; m.setTranslation(vector3df(-0.375f, -0.375f, 0));
    // s_global_transform = m (memcpy 0x41 bytes from the stack matrix, +0x40 = 0).
    void applicationInit() {
        transform = identity;
        transform[12] = -0.375f;
        transform[13] = -0.375f;
        transform[14] = 0.0f;
        definitelyIdentity = false;
    }

    // The matrix's values are the identity (definitelyIdentityMatrix aside: Init's flag is 0 for any matrix).
    bool isIdentity() const { return transform == identity; }
};
