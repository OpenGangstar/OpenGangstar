#version 450
// OG-752: a fragment of a 2D draw: the texel (or 1) times the corner colours times `multiply` plus `add`. The textures lie in
// one storage buffer and are filtered here: a sampler's weights have as few as 4 bits (subTexelPrecisionBits), these are
// the ones of the CPU reference (session_ui_reference.cpp, retail_sprite_globals.h) on every device.
layout(location = 0) in vec2 fragmentTexel;
layout(location = 1) in vec4 fragmentTint;
layout(location = 2) flat in uint fragmentStyle;
layout(location = 0) out vec4 color;

const uint textured = 1u, linear = 2u, repeated = 4u, bgra = 8u, premultiplied = 16u;
struct Style {
    vec4 multiply;
    vec4 add;
    uvec4 texels; // first word, width, height, the flags above
};
layout(std430, set = 0, binding = 0) readonly buffer Texels { uint words[]; } heap;
layout(std430, set = 0, binding = 1) readonly buffer Styles { Style styles[]; } table;

int wrapped(float index, uint size, bool repeats)
{
    if (repeats) index -= float(size) * floor(index / float(size));
    return clamp(int(index), 0, int(size) - 1);
}

vec4 texelAt(uvec4 texels, float x, float y)
{
    bool repeats = (texels.w & repeated) != 0u;
    uint word = heap.words[texels.x + uint(wrapped(y, texels.z, repeats)) * texels.y + uint(wrapped(x, texels.y, repeats))];
    vec4 value = unpackUnorm4x8(word);
    return (texels.w & bgra) != 0u ? value.bgra : value;
}

void main()
{
    Style style = table.styles[fragmentStyle];
    vec4 value = vec4(1.0);
    if ((style.texels.w & textured) != 0u) {
        if ((style.texels.w & linear) != 0u) {
            vec2 at = fragmentTexel - 0.5;
            vec2 first = floor(at);
            vec2 weight = at - first;
            value = mix(mix(texelAt(style.texels, first.x, first.y), texelAt(style.texels, first.x + 1.0, first.y), weight.x),
                        mix(texelAt(style.texels, first.x, first.y + 1.0), texelAt(style.texels, first.x + 1.0, first.y + 1.0),
                            weight.x), weight.y);
        } else {
            // On the border of two texels the second one, however the coordinate was rounded.
            vec2 at = floor(fragmentTexel + 1.0 / 1024.0);
            value = texelAt(style.texels, at.x, at.y);
        }
    }
    value = clamp(value * fragmentTint * style.multiply + style.add, 0.0, 1.0);
    if ((style.texels.w & premultiplied) != 0u) value.rgb *= value.a;
    color = value;
}
