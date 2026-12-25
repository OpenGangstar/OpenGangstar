#include "bres_mesh.h"
#include "bres_reader.h"

#include <algorithm>
#include <cmath>
#include <utility>

CityMesh readMesh(const BresReader& bres, uint32_t geometry)
{
    CityMesh result;
    result.name = bres.string(bres.word(geometry));
    const auto mesh = bres.word(geometry + 12);
    bres.checkSpan(mesh, 1, 44);
    std::array<std::array<float, 3>, 2> bounds;
    for (uint32_t side = 0; side < 2; ++side)
        for (uint32_t axis = 0; axis < 3; ++axis)
            bounds[side][axis] = bres.scalar(mesh + 20 + side * 12 + axis * 4);
    result.rawBoundsCm = bounds;
    // City SMesh records store their vertex streams in one interleaved buffer.
    if (bres.word(mesh) != 1) bres.fail();
    const auto vertexCount = bres.word(mesh + 4);
    const auto streams = bres.word(mesh + 8);
    const auto bufferCount = bres.word(mesh + 12);
    const auto bufferTable = bres.word(mesh + 16);
    bres.checkSpan(streams, 1, 32);
    bres.checkSpan(bufferTable, bufferCount, 60);
    if (!vertexCount || vertexCount > 65536 || !bufferCount) bres.fail();

    const auto stride = bres.word(streams);
    const auto streamCount = bres.word(streams + 4);
    const auto offsets = bres.word(streams + 8);
    const auto types = bres.word(streams + 16);
    const auto data = bres.word(streams + 28);
    const auto positionStream = bres.byte(bufferTable + 12);
    if (stride < 12 || stride % 4 || positionStream >= streamCount) bres.fail();
    bres.checkSpan(data, vertexCount, stride);
    bres.checkSpan(offsets, streamCount, 4);
    bres.checkSpan(types, streamCount, 4);
    const auto xyz = bres.word(offsets + positionStream * 4);
    if (xyz > stride - 12 || bres.word(types + positionStream * 4) != 6) bres.fail();
    result.positions.reserve(vertexCount);
    for (uint32_t i = 0; i < vertexCount; ++i) {
        const auto vertex = data + i * stride + xyz;
        result.positions.push_back({bres.scalar(vertex), bres.scalar(vertex + 4), bres.scalar(vertex + 8)});
    }

    const auto normalStream = bres.byte(bufferTable + 13);
    if (normalStream != 255) {
        if (normalStream >= streamCount) bres.fail();
        const auto offset = bres.word(offsets + normalStream * 4);
        const auto type = bres.word(types + normalStream * 4);
        const uint32_t size = type == 0 ? 3 : 12;
        if ((type != 0 && type != 6) || offset > stride || size > stride - offset) bres.fail();
        result.floatNormals = type == 6;
        result.normals.reserve(vertexCount);
        for (uint32_t i = 0; i < vertexCount; ++i) {
            const auto normal = data + i * stride + offset;
            if (type == 0) {
                const auto component = [&](uint32_t at) {
                    const int bits = bres.byte(at);
                    const int value = bits >= 128 ? bits - 256 : bits;
                    return std::max(-1.f, value / 127.f);
                };
                result.normals.push_back({component(normal), component(normal + 1), component(normal + 2)});
            } else {
                result.normals.push_back({bres.scalar(normal), bres.scalar(normal + 4), bres.scalar(normal + 8)});
            }
        }
    }

    const auto readTexCoords = [&](uint8_t texCoordStream, auto& coordinates) {
        if (texCoordStream == 255) return;
        if (texCoordStream >= streamCount) bres.fail();
        const auto offset = bres.word(offsets + texCoordStream * 4);
        const auto type = bres.word(types + texCoordStream * 4);
        const uint32_t size = type == 2 ? 4 : 8;
        if ((type != 2 && type != 6) || offset > stride || size > stride - offset) bres.fail();
        std::array<float, 2> scale{}, bias{};
        if (type == 2) {
            const auto transforms = bres.word(streams + 24);
            bres.checkSpan(transforms, streamCount, 4);
            const auto transform = bres.word(transforms + texCoordStream * 4);
            bres.checkSpan(transform, 1, 24);
            for (uint32_t i = 0; i < 2; ++i) {
                scale[i] = bres.scalar(transform + i * 4);
                bias[i] = bres.scalar(transform + 12 + i * 4);
            }
        }
        coordinates.reserve(vertexCount);
        for (uint32_t i = 0; i < vertexCount; ++i) {
            const auto uv = data + i * stride + offset;
            if (type == 2) {
                const auto signedShort = [&](uint32_t at) {
                    const auto bits = bres.half(at);
                    return bits >= 32768 ? int(bits) - 65536 : int(bits);
                };
                coordinates.push_back({signedShort(uv) * scale[0] + bias[0],
                                       signedShort(uv + 2) * scale[1] + bias[1]});
            } else {
                coordinates.push_back({bres.scalar(uv), bres.scalar(uv + 4)});
            }
        }
    };
    const auto texCoordStream = bres.byte(bufferTable + 16);
    const auto auxiliaryStream = bres.byte(bufferTable + 19);
    readTexCoords(texCoordStream, result.texCoords);
    // CColladaMeshBuffer binds the auxiliary coordinate array from byte 19.
    readTexCoords(auxiliaryStream, result.auxiliaryTexCoords);

    const auto readColors = [&](uint8_t colorStream, auto& colors, bool primary) {
        if (colorStream == 255) return;
        if (colorStream >= streamCount) bres.fail();
        const auto offset = bres.word(offsets + colorStream * 4);
        if (offset > stride - 4 || bres.word(types + colorStream * 4) != 1) bres.fail();
        colors.reserve(vertexCount);
        for (uint32_t i = 0; i < vertexCount; ++i) {
            const auto color = data + i * stride + offset;
            // Original glColorPointer consumes primary bytes as literal RGBA.
            // Keep the separately unproved secondary-color representation intact.
            colors.push_back({bres.byte(color + (primary ? 0 : 2)) / 255.f, bres.byte(color + 1) / 255.f,
                              bres.byte(color + (primary ? 2 : 0)) / 255.f, bres.byte(color + 3) / 255.f});
        }
    };
    // CColladaMeshBuffer binds byte 22 to its color-0 accessor.
    const auto colorStream = bres.byte(bufferTable + 22);
    const auto secondaryColorStream = bres.byte(bufferTable + 23);
    readColors(colorStream, result.colors, true);
    readColors(secondaryColorStream, result.secondaryColors, false);

    {
        CityMesh::RawStreams raw;
        raw.data = data;
        raw.stride = stride;
        const auto stream = [&](uint8_t index) {
            CityMesh::RawStreams::Stream out;
            if (index == 255) return out;
            out.present = true;
            out.offset = bres.word(offsets + index * 4);
            out.type = bres.word(types + index * 4);
            if (out.type == 2) {
                const auto transform = bres.word(bres.word(streams + 24) + index * 4);
                for (uint32_t k = 0; k < 6; ++k) out.transform[k] = bres.scalar(transform + k * 4);
            }
            return out;
        };
        raw.position = stream(positionStream);
        raw.normal = stream(normalStream);
        raw.texCoord = stream(texCoordStream);
        raw.auxiliaryTexCoord = stream(auxiliaryStream);
        raw.color = stream(colorStream);
        raw.secondaryColor = stream(secondaryColorStream);
        for (uint32_t i = 0; i < bufferCount; ++i) {
            const auto buffer = bufferTable + i * 60;
            raw.bufferRange.push_back({static_cast<int16_t>(bres.half(buffer + 32)), static_cast<int16_t>(bres.half(buffer + 34))});
            std::array<std::array<float, 3>, 2> box;
            for (uint32_t side = 0; side < 2; ++side)
                for (uint32_t axis = 0; axis < 3; ++axis)
                    box[side][axis] = bres.scalar(buffer + 36 + side * 12 + axis * 4);
            raw.bufferBounds.push_back(box);
        }
        result.raw = std::move(raw);
    }
    result.buffers.reserve(bufferCount);
    for (uint32_t i = 0; i < bufferCount; ++i) {
        const auto buffer = bufferTable + i * 60;
        const auto indexCount = bres.word(buffer + 24);
        const auto indices = bres.word(buffer + 28);
        if (bres.word(buffer) != 0 || bres.byte(buffer + 12) != positionStream ||
            bres.byte(buffer + 13) != normalStream || bres.byte(buffer + 16) != texCoordStream ||
            bres.byte(buffer + 19) != auxiliaryStream || bres.byte(buffer + 22) != colorStream ||
            bres.byte(buffer + 23) != secondaryColorStream ||
            !indexCount || indexCount % 3 || bres.word(buffer + 8) != indexCount / 3)
            bres.fail();
        bres.checkSpan(indices, indexCount, 2);
        CityMeshBuffer decoded;
        if (const auto material = bres.word(buffer + 4)) decoded.material = bres.string(material);
        decoded.indices.reserve(indexCount);
        for (uint32_t j = 0; j < indexCount; ++j) {
            const auto index = bres.half(indices + j * 2);
            if (index >= vertexCount) bres.fail();
            decoded.indices.push_back(index);
        }
        const auto [first, last] = std::minmax_element(decoded.indices.begin(), decoded.indices.end());
        if (*first != bres.half(buffer + 32) || *last != bres.half(buffer + 34)) bres.fail();
        result.buffers.push_back(std::move(decoded));
    }
    return result;
}

std::vector<CitySkin> readActorSkins(const CityScene& model)
{
    const BresReader bres(model);
    const auto count = bres.word(model.rootOffset + 84);
    const auto table = bres.word(model.rootOffset + 88);
    bres.checkSpan(table, count, 12);
    std::vector<CitySkin> skins;
    for (uint32_t i = 0; i < count; ++i) {
        const auto controller = table + i * 12;
        if (bres.word(controller) != 0) continue;  // SController::Skin
        const auto data = bres.word(controller + 8);
        bres.checkSpan(data, 1, 116);
        CitySkin skin{};
        skin.controllerUid = bres.string(bres.word(controller + 4));
        skin.controllerIndex = i;
        skin.sourceUid = readFragment(bres, bres.word(data));
        skin.meshName = skin.sourceUid;
        // Vehicle skins can target a morph controller rather than a base mesh.
        // Follow the controller to the mesh used for bind-pose geometry.
        for (uint32_t remaining = count; remaining > 0; --remaining) {
            bool found = false;
            for (uint32_t j = 0; j < count; ++j) {
                const auto source = table + j * 12;
                if (bres.word(source) != 1 || bres.string(bres.word(source + 4)) != skin.meshName) continue;
                skin.meshName = readFragment(bres, bres.word(bres.word(source + 8)));
                found = true;
                break;
            }
            if (!found) break;
            if (remaining == 1) bres.fail();
        }
        const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                                       [&](const CityMesh& entry) { return entry.name == skin.meshName; });
        if (mesh == model.meshes.end()) bres.fail();
        for (uint32_t component = 0; component < skin.bindShape.size(); ++component)
            skin.bindShape[component] = bres.scalar(data + 4 + component * 4);

        const auto jointCount = bres.word(data + 68);
        const auto joints = bres.word(data + 72);
        const auto inverseBinds = bres.word(data + 80);
        bres.checkSpan(joints, jointCount, 4);
        bres.checkSpan(inverseBinds, jointCount, 64);
        if (bres.word(data + 76) != jointCount * 16) bres.fail();
        for (uint32_t j = 0; j < jointCount; ++j) {
            const auto name = bres.string(bres.word(joints + j * 4));
            const auto node = std::find_if(model.nodes.begin(), model.nodes.end(),
                                           [&](const CityNode& entry) { return entry.jointName == name; });
            if (node == model.nodes.end()) bres.fail();
            CitySkinJoint joint{static_cast<size_t>(node - model.nodes.begin()), {}};
            joint.scope = name;
            for (uint32_t component = 0; component < joint.inverseBind.size(); ++component)
                joint.inverseBind[component] = bres.scalar(inverseBinds + j * 64 + component * 4);
            skin.joints.push_back(joint);
        }

        const auto boundsCount = bres.word(data + 108);
        const auto bounds = bres.word(data + 112);
        bres.checkSpan(bounds, boundsCount, 24);
        auto& jointBounds = skin.jointBoundsCm.emplace();
        jointBounds.reserve(boundsCount);
        for (uint32_t j = 0; j < boundsCount; ++j) {
            auto& box = jointBounds.emplace_back();
            for (uint32_t side = 0; side < 2; ++side)
                for (uint32_t axis = 0; axis < 3; ++axis)
                    box[side][axis] = bres.scalar(bounds + j * 24 + side * 12 + axis * 4);
        }

        const auto weightCount = bres.word(data + 84);
        const auto weights = bres.word(data + 88);
        const auto vertexCount = bres.word(data + 92);
        const auto counts = bres.word(data + 96);
        const auto indexCount = bres.word(data + 100);
        const auto indices = bres.word(data + 104);
        bres.checkSpan(weights, weightCount, 4);
        bres.checkSpan(counts, vertexCount, 1);
        bres.checkSpan(indices, indexCount, 2);
        if (vertexCount != mesh->positions.size()) bres.fail();
        skin.vertices.reserve(vertexCount);
        uint32_t index = 0;
        for (uint32_t v = 0; v < vertexCount; ++v) {
            const auto influences = bres.byte(counts + v);
            if (influences > (indexCount - index) / 2) bres.fail();
            auto& vertex = skin.vertices.emplace_back();
            float total = 0;
            for (uint32_t k = 0; k < influences; ++k) {
                const auto joint = bres.half(indices + index * 2);
                const auto weightIndex = bres.half(indices + (index + 1) * 2);
                if (joint >= jointCount || weightIndex >= weightCount) bres.fail();
                const auto weight = bres.scalar(weights + weightIndex * 4);
                if (weight < 0 || weight > 1) bres.fail();
                vertex.push_back({joint, weight});
                total += weight;
                index += 2;
            }
            // Original car_limo contains96 authored empty rows. Preserve them
            // without consuming pairs or inventing weights; its CPU zero-total
            // arithmetic is handled by the existing original skinning core.
            if (influences && std::abs(total - 1) > 0.001f) bres.fail();
        }
        if (index != indexCount) bres.fail();
        skins.push_back(std::move(skin));
    }
    return skins;
}

std::vector<CitySkin> loadCityActorSkins(const CityScene& model)
{
    return readActorSkins(model);
}
