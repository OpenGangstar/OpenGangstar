#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texCoord;
layout(location = 2) in vec4 vertexColor;
layout(location = 3) in vec3 vertexNormal;
layout(location = 4) in vec2 secondaryTexCoord;
layout(location = 5) in vec4 rawReflectionNormal;
layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec2 uv;
layout(location = 2) out vec4 tint;
layout(location = 3) out vec3 worldNormal;
layout(location = 4) out vec2 auxiliaryUv;
layout(location = 5) out vec2 reflectionUv;
// OG-237: the GL ES 1.1 linear fog factor (section 3.8), evaluated per vertex as the original's
// GL_FOG_HINT GL_FASTEST permits (CCommonGLDriver::setFog 0x2c54d1, port/FOG.md). The start and
// end are the GL state retailWorldLoadGlFog computes, passed as specialization constants.
layout(location = 6) out float fogFactor;
layout(constant_id = 0) const float fogStart = 0.0;
layout(constant_id = 1) const float fogEnd = 1.0;
layout(push_constant) uniform Camera {
    vec4 x;
    vec4 y;
    vec4 z;
    vec4 w;
    layout(offset = 96) vec4 reflectionViewX;
    vec4 reflectionViewY;
} camera;

void main()
{
    vec4 world = vec4(position, 1.0);
    gl_Position = vec4(dot(camera.x, world), dot(camera.y, world), dot(camera.z, world), dot(camera.w, world));
    worldPosition = position;
    // The camera's w row is the unit view axis with -dot(eye, axis) (cityCameraMatrix), so w is
    // the eye-space depth |z_e|, the distance GL ES fog uses without range fog.
    fogFactor = clamp((fogEnd - abs(gl_Position.w)) / (fogEnd - fogStart), 0.0, 1.0);
    uv = texCoord;
    tint = vertexColor;
    worldNormal = vertexNormal;
    auxiliaryUv = secondaryTexCoord;
    // Original softTexGen mode2: raw view*world linear normal, normalize=false.
    reflectionUv = rawReflectionNormal.w != 0.0 ? vec2(
        dot(camera.reflectionViewX.xyz, rawReflectionNormal.xyz),
        dot(camera.reflectionViewY.xyz, rawReflectionNormal.xyz)) * 0.5 + 0.5 : secondaryTexCoord;
}
