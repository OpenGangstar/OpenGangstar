#version 450
// OG-752: a corner of a 2D draw (session_ui_renderer.cpp), in pixels of the picture from its top left corner.
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 tint;
layout(location = 3) in uint style;
layout(location = 0) out vec2 fragmentTexel;
layout(location = 1) out vec4 fragmentTint;
layout(location = 2) flat out uint fragmentStyle;
layout(push_constant) uniform Picture { vec2 scale; } picture; // 2 / its size

void main()
{
    gl_Position = vec4(position * picture.scale - 1.0, 0.0, 1.0);
    fragmentTexel = texel;
    fragmentTint = tint;
    fragmentStyle = style;
}
