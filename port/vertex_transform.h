#pragma once

// The vector and matrix arithmetic of the vertex builders (row-vector axes and an origin), in namespace
// vertexTransform.

#include "world_static_batches.h"

#include <array>
#include <cmath>

namespace vertexTransform {

using Vec3 = std::array<float, 3>;
using Transform = std::array<Vec3, 4>;

inline Vec3 add(const Vec3& a, const Vec3& b)
{
    return {a[0]+b[0], a[1]+b[1], a[2]+b[2]};
}

inline Vec3 scale(const Vec3& v, float s)
{
    return {v[0]*s, v[1]*s, v[2]*s};
}

inline float dot(const Vec3& a, const Vec3& b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

inline Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}

inline Vec3 direction(const Transform& transform, const Vec3& vector)
{
    return add(add(scale(transform[0], vector[0]), scale(transform[1], vector[1])),
               scale(transform[2], vector[2]));
}

inline void setReflectionNormal(CityVertex& vertex, const Vec3& normal, float available)
{
    vertex.reflectionNormal = {normal[0], normal[1], normal[2], available};
}

inline Vec3 point(const Transform& transform, const Vec3& vector)
{
    return add(direction(transform, vector), transform[3]);
}

inline Transform normalTransform(const Transform& transform)
{
    const auto x = cross(transform[1], transform[2]);
    const auto determinant = dot(transform[0], x);
    if (std::abs(determinant) < 1e-12f) return {};
    const auto inverse = 1.f / determinant;
    return {scale(x, inverse), scale(cross(transform[2], transform[0]), inverse),
            scale(cross(transform[0], transform[1]), inverse), {}};
}

inline Transform affine(const std::array<float, 16>& matrix)
{
    return {{{matrix[0], matrix[1], matrix[2]}, {matrix[4], matrix[5], matrix[6]},
             {matrix[8], matrix[9], matrix[10]}, {matrix[12], matrix[13], matrix[14]}}};
}

} // namespace vertexTransform
