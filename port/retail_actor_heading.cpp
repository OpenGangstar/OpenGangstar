#include "retail_actor_heading.h"

#include "retail_scene.h"

#include <cmath>

namespace {
using Point = RetailActorHeadingPoint;
using Quaternion = RetailActorHeadingQuaternion;

float dot(const Point& a, const Point& b) {
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
}

} // namespace

Quaternion retailActorQuaternionMultiply(const Quaternion& a, const Quaternion& b) {
    // Original operator*0x24eb35's reversed cross orientation and f32 order.
    // Do not replace with a conventional quaternion library's a*b convention.
    const float w = ((b[3] * a[3] - b[0] * a[0]) - b[1] * a[1]) - b[2] * a[2];
    const float x = ((b[3] * a[0] + a[3] * b[0]) + b[1] * a[2]) - a[1] * b[2];
    const float y = ((b[3] * a[1] + a[3] * b[1]) + b[2] * a[0]) - a[2] * b[0];
    const float z = ((b[3] * a[2] + a[3] * b[2]) + b[0] * a[1]) - a[0] * b[1];
    return {x, y, z, w}; // Original turnSceneNode does not normalize the product.
}

Quaternion retailActorQuaternionFromMatrix(const std::array<float, 16>& m) {
    // Original irr::core::quaternion::operator=(const matrix4&)0x1c8db1: literal
    // diagonal sum order, sqrtf, 0.5*scale and 0.5/scale, then normalize0x1c8d11.
    Quaternion q{};
    const float diagonal = (m[0] + m[5]) + m[10];
    if (diagonal > 0.f) {
        const float scale = std::sqrt(diagonal + 1.f);
        q[3] = scale * .5f;
        const float s = .5f / scale;
        q[0] = (m[9] - m[6]) * s;
        q[1] = (m[2] - m[8]) * s;
        q[2] = (m[4] - m[1]) * s;
    } else if (m[0] > m[5] && m[0] > m[10]) {
        const float scale = std::sqrt(((m[0] + 1.f) - m[5]) - m[10]);
        q[0] = scale * .5f;
        const float s = .5f / scale;
        q[1] = (m[1] + m[4]) * s;
        q[2] = (m[8] + m[2]) * s;
        q[3] = (m[9] - m[6]) * s;
    } else if (m[5] > m[10]) {
        const float scale = std::sqrt(((m[5] + 1.f) - m[0]) - m[10]);
        q[1] = scale * .5f;
        const float s = .5f / scale;
        q[0] = (m[1] + m[4]) * s;
        q[2] = (m[6] + m[9]) * s;
        q[3] = (m[2] - m[8]) * s;
    } else {
        const float scale = std::sqrt(((m[10] + 1.f) - m[0]) - m[5]);
        q[2] = scale * .5f;
        const float s = .5f / scale;
        q[0] = (m[2] + m[8]) * s;
        q[1] = (m[6] + m[9]) * s;
        q[3] = (m[4] - m[1]) * s;
    }
    return retailSceneNormalizeQuaternion(q);
}

void retailActorTurnTowardPoint(RetailActorHeadingHost& scene, const Point& point) {
    const auto position = scene.getPosition();
    const float x = point[0] - position[0];
    const float y = point[1] - position[1];
    const auto direction = retailSceneNormalizeVector({x, y, 0});
    // Original constant-axis dot emits a sign-bit negation for its Y term.
    const float cosine = ((-direction[0]) * 0.f + (-direction[1])) + direction[2] * 0.f;
    const auto rotation = cosine <= -1.f ? retailSceneAngleAxisQuaternion(3.14159265358979323846f, {0, 0, 1})
                                       : retailSceneRotationFromTo({0, -1, 0}, {-x, y, 0});
    scene.setRotation(retailSceneNormalizeQuaternion(rotation));
}

bool retailActorTurnTowardDirection(RetailActorHeadingHost& scene, Point direction, float step) {
    const auto right = scene.getRight();
    const float sign = dot(right, direction) > 0.f ? 1.f : -1.f;
    const auto rotation = scene.getRotation();
    const float angle = (sign * step) * -0.017453292519943295f;
    scene.setRotation(retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion(angle)));
    return dot(scene.getFront(), direction) < -.99f;
}
