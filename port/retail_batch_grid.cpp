#include "retail_batch_grid.h"
#include "retail_libgcc.h"

#include "bres_texture.h"
#include "game_assets.h"
#include "retail_material.h"
#include "retail_material_renderer.h"
#include "retail_visibility.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <stdexcept>

namespace {

float bitsFloat(std::uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

// ---------------------------------------------------------------------------
// Renderer of a built-in type: COpenGLESDriver::createMaterialRenderers order (0x2d00e1),
// OG-168 registry records. mask = renderer->vtbl[0x10](), transparent = renderer->vtbl[0xc]().
const RetailMaterialRendererRecord& renderer(std::uint32_t type) {
    if (type >= retailBuiltInMaterialRendererCount)
        throw std::runtime_error("Unsupported batch material renderer " + std::to_string(type));
    return retailMaterialRendererRecord(retailBuiltInMaterialRendererClass(type));
}

// ---------------------------------------------------------------------------
// CMatrix4::isIdentity 0x243bb5 (mutates definitelyIdentity on success).
bool isIdentity(RetailBatchMatrix& matrix) {
    if (matrix.identity) return true;
    constexpr float eps = 0x1.0c6f7ap-20f; // 0x358637bd
    for (const int i : {0, 5, 10, 15}) {
        const float v = matrix.m[i];
        if (!(v + eps >= 1.f) || !(v - eps <= 1.f)) return false;
    }
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            if (row != col && !(std::fabs(matrix.m[row * 4 + col]) <= eps)) return false;
    matrix.identity = true;
    return true;
}

bool fcmpeq(std::uint32_t a, std::uint32_t b) { return bitsFloat(a) == bitsFloat(b); }

// SMaterial::setFlag(4, true) through the shared RetailMaterialState leaf.
void setColorMaterialFlag(RetailBatchMaterial& material) {
    RetailMaterialState state;
    state.vertexColorControl = material.word0;
    state.flags = material.flags;
    state.ambient = material.ambient;
    state.emissive = material.emissive;
    state.specular = material.specular;
    state.diffuse = material.diffuse;
    state.dirtyFlags = material.dirty;
    state.setFlag(4, true);
    material.word0 = state.vertexColorControl;
    material.flags = state.flags;
    material.dirty = state.dirtyFlags;
}

void addInternalPoint(RetailBatchBox& box, const RetailBatchVector& p) {
    for (int a = 0; a < 3; ++a)
        if (p[a] > box.maximum[a]) box.maximum[a] = p[a];
    for (int a = 0; a < 3; ++a)
        if (p[a] < box.minimum[a]) box.minimum[a] = p[a];
}
void addInternalBox(RetailBatchBox& box, const RetailBatchBox& other) {
    addInternalPoint(box, other.maximum);
    addInternalPoint(box, other.minimum);
}

float readFloat(const std::uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
void writeFloat(std::uint8_t* p, float v) { std::memcpy(p, &v, 4); }
std::int16_t readShort(const std::uint8_t* p) { std::int16_t v; std::memcpy(&v, p, 2); return v; }

// Driver-owned dynamic CBatchBuffer during compile (driver+0x4d8).
struct DynamicBuffer {
    RetailBatchMaterial material;
    bool materialSet = false;
    std::uint32_t mask = 1, stride = 12;
    std::uint32_t normalOffset = 12, colorOffset = 0; // colorOffset 0 = NULL color pointer
    std::array<std::uint32_t, 4> texOffset{0, 0, 0, 0};
    std::vector<std::uint8_t> vertices; // capacity bytes
    std::vector<std::uint8_t> defined;
    std::uint32_t vertexWrite = 0;
    std::vector<std::uint16_t> indices;
    std::uint32_t indexWrite = 0;

    std::uint32_t vertexCount() const { return vertexWrite / stride; }
    // commitMaterialChanges(u32) 0x2b48b1.
    void commit(std::uint32_t m) {
        std::uint32_t off = 12;
        if (m & 2) { normalOffset = 12; off = 24; }
        colorOffset = (m & 4) ? off : 0;
        if (m & 4) off += 4;
        for (int i = 0; i < 4; ++i)
            if (m & (0x10u << i)) { texOffset[i] = off; off += 8; }
        stride = off;
        mask = m;
    }
    // commitMaterialChanges() 0x2b492d.
    void commitMaterial() {
        std::uint32_t m = renderer(material.type).vertexAttributeMask;
        if (material.flags & 2) {
            m |= 2;
            if (!(material.flags & 4)) m &= ~4u;
        }
        for (int i = 0; i < 4; ++i)
            if ((m & (0x10u << i)) && material.texture[i] == 0) m &= ~(0x10u << i);
        if (m != mask) commit(m);
    }
};

struct Slot { RetailBatchMatrix matrix; };

} // namespace

// ---------------------------------------------------------------------------
void retailBatchUpdateHash(RetailBatchMaterial& m) {
    const std::uint32_t d = m.dirty;
    if (!(d & 7)) return;
    if (d & 1) {
        const std::uint32_t t = m.type;
        const std::uint32_t top = ((t & 15) * 13 + t) << 28;
        m.word0 = ((m.flags & 0x1e) << 23) | (m.word0 & 0xffffff) | top;
    }
    if (d & 2) {
        std::uint32_t h = 0x7b5;
        for (int i = 0; i < 4; ++i)
            for (int b = 0; b < 4; ++b) h = h * 13 + ((m.texture[i] >> (8 * b)) & 0xff);
        m.word0 = (m.word0 & 0xff000fff) | (((h << 12) >> 20) << 12);
    }
    if (d & 4) {
        std::uint32_t h = 0x7b5;
        const std::uint32_t f = m.flags & ~0x1fu;
        for (int b = 0; b < 4; ++b) h = h * 13 + ((f >> (8 * b)) & 0xff);
        const std::array<std::uint32_t, 10> words{m.word2c, m.ambient, m.emissive, m.specular, m.word3c,
                                                  m.word40, m.words44[0], m.words44[1], m.words44[2], m.words44[3]};
        for (const auto w : words)
            for (int b = 0; b < 4; ++b) h = h * 13 + ((w >> (8 * b)) & 0xff);
        m.word0 = (m.word0 & 0xfffff001) | ((h >> 8) & 0xffe);
    }
    m.dirty = d & ~7u;
}

bool retailBatchMaterialMatches(RetailBatchMaterial& a, RetailBatchMaterial& b) {
    retailBatchUpdateHash(a);
    retailBatchUpdateHash(b);
    if (a.word0 != b.word0 || a.type != b.type || a.ambient != b.ambient || a.emissive != b.emissive ||
        a.specular != b.specular)
        return false;
    if (!fcmpeq(a.word3c, b.word3c) || !fcmpeq(a.word40, b.word40)) return false;
    if (a.flags != b.flags || a.word2c != b.word2c) return false;
    if (!(a.flags & 4) && a.diffuse != b.diffuse) return false;
    for (int i = 0; i < 4; ++i)
        if (!fcmpeq(a.words44[i], b.words44[i])) return false;
    for (int i = 0; i < 4; ++i)
        if (a.texture[i] != b.texture[i]) return false;
    return true;
}

std::uint32_t retailBatchRendererMask(std::uint32_t type) { return renderer(type).vertexAttributeMask; }
bool retailBatchRendererTransparent(std::uint32_t type) { return renderer(type).transparent; }

// ---------------------------------------------------------------------------
// OG-144: drawAll render-list sorts.
bool retailDrawAllSorts(std::int32_t windowWidth) { return windowWidth > retailDrawAllSortMinimumWidth; }

namespace {
bool matrixDiffers(std::optional<RetailBatchMatrix>& a, std::optional<RetailBatchMatrix>& b) {
    // operator!= 0x20ea46: equal when the pointers are equal or either is NULL, or when both
    // carry definitelyIdentity (+0x40); otherwise the 16 floats with fcmpeq.
    if (!a || !b) return false;
    if (a->identity && b->identity) return false;
    for (int i = 0; i < 16; ++i)
        if (!(a->m[i] == b->m[i])) return true;
    return false;
}
std::array<std::uint32_t, 12> wordsFrom28(const RetailBatchMaterial& m) {
    return {m.flags, m.word2c, m.ambient, m.emissive, m.specular, m.word3c, m.word40,
            m.words44[0], m.words44[1], m.words44[2], m.words44[3], m.diffuse};
}
} // namespace

bool retailBatchMaterialNotEqual(RetailBatchMaterial& a, RetailBatchMaterial& b) {
    // SMaterial::operator!= 0x20e969.
    retailBatchUpdateHash(a);
    retailBatchUpdateHash(b);
    if (a.word0 != b.word0 || a.type != b.type || a.ambient != b.ambient || a.diffuse != b.diffuse ||
        a.emissive != b.emissive || a.specular != b.specular)
        return true;
    if (!fcmpeq(a.word3c, b.word3c) || !fcmpeq(a.word40, b.word40)) return true;
    if (a.flags != b.flags || a.word2c != b.word2c) return true;
    for (int i = 0; i < 4; ++i)
        if (!fcmpeq(a.words44[i], b.words44[i])) return true;
    for (int i = 0; i < 4; ++i) {
        if (a.texture[i] != b.texture[i]) return true;
        if (matrixDiffers(a.textureMatrix[i], b.textureMatrix[i])) return true;
    }
    return false;
}

bool retailBatchMaterialLess(RetailBatchMaterial& a, RetailBatchMaterial& b) {
    // SMaterial::operator< 0x29ef81.
    retailBatchUpdateHash(a);
    retailBatchUpdateHash(b);
    const auto signedLess = [](std::uint32_t x, std::uint32_t y, bool& decided) {
        const auto d = static_cast<std::int32_t>(x - y);
        decided = d != 0;
        return d < 0;
    };
    bool decided = false;
    bool less = signedLess(a.word0, b.word0, decided);
    if (decided) return less;
    less = signedLess((a.type << 4) | (a.flags & 0x1f), (b.type << 4) | (b.flags & 0x1f), decided);
    if (decided) return less;
    for (int i = 0; i < 4; ++i)
        if (a.texture[i] < b.texture[i]) return true;   // only "below" decides
    const auto wa = wordsFrom28(a), wb = wordsFrom28(b);
    std::array<std::uint8_t, 0x30> ba{}, bb{};
    std::memcpy(ba.data(), wa.data(), 0x30);
    std::memcpy(bb.data(), wb.data(), 0x30);
    const std::size_t n = (a.flags & 4) ? 0x2c : 0x30;
    // memcmp(+0x28, +0x28, n): 0x30 bytes end at +0x58 (the diffuse word is the last one).
    return std::memcmp(ba.data(), bb.data(), n) < 0;
}

float retailTransparentDistance(const RetailBatchVector& p, const RetailBatchVector& c, float cameraOffset) {
    // STransparentNodeEntry ctor 0x217331 (float32 operations in the original order).
    const float dx = p[0] - c[0], dy = p[1] - c[1], dz = p[2] - c[2];
    const float xy = dx * dx + dy * dy;
    const float xyz = xy + dz * dz;
    return xyz + cameraOffset;
}

bool retailTransparentEntryLess(const RetailTransparentEntry& a, const RetailTransparentEntry& b) {
    // STransparentNodeEntry::operator< 0x29f005.
    if (a.layer > b.layer) return true;
    if (a.layer != b.layer) return false;
    if (a.distance > b.distance) return true;
    if (!a.material || !b.material) return false;
    if (!(a.distance == b.distance)) return false;
    return retailBatchMaterialLess(*a.material, *b.material);
}

bool retailSolidEntryLess(const RetailSolidEntry& a, const RetailSolidEntry& b) {
    // SDefaultNodeEntry::operator< 0x29f205.
    if (!a.material || !b.material) return false;
    if (retailBatchMaterialNotEqual(*b.material, *a.material)) return retailBatchMaterialLess(*a.material, *b.material);
    return a.renderVertexCount < b.renderVertexCount;
}

// irr::core::heapsort 0x29f149 / 0x29f32d (retailIrrHeapsort, retail_batch_grid.h).
void retailHeapsort(std::vector<RetailTransparentEntry>& v) { retailIrrHeapsort(v, retailTransparentEntryLess); }
void retailHeapsort(std::vector<RetailSolidEntry>& v) { retailIrrHeapsort(v, retailSolidEntryLess); }

bool retailBatchFrustumPlanes(const std::array<std::array<float, 4>, 6>& planes, const RetailBatchBox& box) {
    for (const auto& p : planes) {
        const float px = p[0] >= 0.f ? box.minimum[0] : box.maximum[0];
        const float py = p[1] >= 0.f ? box.minimum[1] : box.maximum[1];
        const float pz = p[2] >= 0.f ? box.minimum[2] : box.maximum[2];
        const float d = ((px * p[0] + py * p[1]) + pz * p[2]) + p[3];
        if (d > 0.f) return false;
    }
    return true;
}

bool retailBatchFrustumIntersects(const RetailVisibilityFrustum& f, const RetailBatchBox& box) {
    const auto& fb = f.boundingBox;
    for (int a = 0; a < 3; ++a)
        if (!(fb.minimum[a] <= box.maximum[a])) return false;
    for (int a = 0; a < 3; ++a)
        if (!(fb.maximum[a] >= box.minimum[a])) return false;
    return retailBatchFrustumPlanes(f.planes, box);
}

bool retailBatchFrustumIntersects3(const RetailVisibilityFrustum& f, const RetailBatchBox& box) {
    // SViewFrustum::intersects3 0x219cc1: the box pre-test of intersects 0x2178cd (fcmple, then fcmpge).
    const auto& fb = f.boundingBox;
    for (int a = 0; a < 3; ++a)
        if (!(fb.minimum[a] <= box.maximum[a])) return false;
    for (int a = 0; a < 3; ++a)
        if (!(fb.maximum[a] >= box.minimum[a])) return false;
    // intersectsWithoutBoxTest3 0x2174d1 (GOT +0x2e50): the planes at +0x2c, +0x3c and +0xc.
    for (const std::size_t i : {std::size_t{2}, std::size_t{3}, std::size_t{0}}) {
        const auto& p = f.planes[i];
        const float px = p[0] >= 0.f ? box.minimum[0] : box.maximum[0];
        const float py = p[1] >= 0.f ? box.minimum[1] : box.maximum[1];
        const float pz = p[2] >= 0.f ? box.minimum[2] : box.maximum[2];
        const float d = ((px * p[0] + py * p[1]) + pz * p[2]) + p[3];
        if (d > 0.f) return false;
    }
    return true;
}

std::uint64_t retailBatchVertexDigest(const RetailBatchBuffer& buffer) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < buffer.vertices.size(); ++i) {
        h = (h ^ buffer.vertices[i]) * 0x100000001b3ull;
    }
    return h;
}

std::uint64_t retailBatchIndexDigest(const std::vector<std::uint16_t>& indices) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const auto v : indices) {
        h = (h ^ (v & 0xff)) * 0x100000001b3ull;
        h = (h ^ (v >> 8)) * 0x100000001b3ull;
    }
    return h;
}

// ---------------------------------------------------------------------------
namespace {

// The compile-mode driver: CCommonGLDriver state touched by the compile drawAll.
class CompileDriver {
  public:
    std::vector<RetailBatch>& batches;
    std::vector<RetailBatchSegment>& segments;
    std::vector<std::uint32_t>& dropped;
    const std::vector<std::uint32_t>& textureFlags;
    DynamicBuffer buf;
    std::array<Slot, 7> slots{};
    std::int32_t curBatch = -1;
    std::uint32_t curSegment = 0;
    std::uint32_t maxSegmentSize = 0, maxVertices = 0; // +0x4dc, +0x4e0

    CompileDriver(std::vector<RetailBatch>& b, std::vector<RetailBatchSegment>& s, std::vector<std::uint32_t>& d,
                  const std::vector<std::uint32_t>& flags)
        : batches(b), segments(s), dropped(d), textureFlags(flags) {
        // beginCompile 0x2c53e9 with CBatchListCompileData(0x500000, 0xa0000):
        // allocateDynamicBatch clamps the vertex bytes to 0x2bffd4; setVertexBuffer(keep 0)
        // commits the current mask; setMaxBatchSegmentSize(capacity / 12).
        buf.vertices.assign(0x2bffd4, 0);
        buf.defined.assign(buf.vertices.size(), 0);
        buf.indices.assign(0x50000, 0);
        buf.commit(buf.mask);
        maxSegmentSize = static_cast<std::uint32_t>(buf.vertices.size() / 12);
        maxVertices = maxSegmentSize;
    }

    std::uint32_t textureFlag(std::uint32_t texture) const {
        if (!texture) return 0;
        const auto index = (texture - 0x0A000000u) / 0x40u;
        return index < textureFlags.size() ? textureFlags[index] : 0;
    }

    // flush 0x2c5fa1 (compile branch).
    void flush() {
        if (buf.indexWrite == 0) return;
        if (segmentCount(static_cast<std::uint32_t>(curBatch)) != 0) {
            RetailBatchBuffer copy;
            copy.material = buf.material;
            copy.componentMask = buf.mask;
            copy.stride = buf.stride;
            copy.position = {6, 0u, buf.stride};
            copy.normal = {6, (buf.mask & 2) ? std::optional<std::uint32_t>(12) : std::nullopt, buf.stride};
            copy.color0 = {1, buf.colorOffset ? std::optional<std::uint32_t>(buf.colorOffset) : std::nullopt, buf.stride};
            for (int i = 0; i < 2; ++i)
                copy.tex[i] = {6, (buf.mask & (0x10u << i)) ? std::optional<std::uint32_t>(buf.texOffset[i]) : std::nullopt,
                               buf.stride};
            copy.vertices.assign(buf.vertices.begin(), buf.vertices.begin() + buf.vertexWrite);
            copy.undefinedMask.resize(buf.vertexWrite);
            for (std::uint32_t i = 0; i < buf.vertexWrite; ++i) copy.undefinedMask[i] = buf.defined[i] ? 0 : 1;
            copy.indices.assign(buf.indices.begin(), buf.indices.begin() + buf.indexWrite);
            auto& batch = batches.at(static_cast<std::uint32_t>(curBatch));
            batch.retainedIndices = copy.indices; // SBatch::setBuffer(retain = true)
            batch.buffer = std::move(copy);
            curBatch = -1;
        }
        buf.vertexWrite = 0;
        buf.indexWrite = 0;
    }

    std::uint32_t segmentCount(std::uint32_t batch) const {
        const auto& b = batches.at(batch);
        return std::uint32_t(b.endSegment - b.firstSegment);
    }

    // setTransform 0x2c7689: world slot 1 / texture slots 3..6.
    void setTransform(std::uint32_t state, RetailBatchMatrix& m) {
        slots[state].matrix = m;
        if (state >= 3) {
            const auto tex = buf.material.texture[state - 3];
            slots[state].matrix.identity = isIdentity(m) && !(tex && (textureFlag(tex) & 0x200));
        }
    }

    // setCurrentMaterial 0x2c7ff1 with option 0x80 enabled.
    void setMaterial(RetailBatchMaterial& material) {
        if (!retailBatchMaterialMatches(material, buf.material)) flush();
        buf.material = material;
        buf.materialSet = true;
        buf.commitMaterial();
        std::uint32_t capacity = static_cast<std::uint32_t>(buf.vertices.size()) / buf.stride;
        maxVertices = capacity > maxSegmentSize ? maxSegmentSize : capacity;
        std::uint32_t remaining = buf.mask & 0xf0;
        static RetailBatchMatrix identity;
        for (std::uint32_t i = 0; remaining; ++i) {
            if (i > 3) throw std::runtime_error("Unsupported batch texture unit");
            auto& layerMatrix = material.textureMatrix[i];
            if (layerMatrix) {
                setTransform(3 + i, *layerMatrix);
            } else if (!slots[3 + i].matrix.identity) {
                identity = RetailBatchMatrix{};
                setTransform(3 + i, identity);
            } else {
                const auto tex = material.texture[i];
                if (tex && (textureFlag(tex) & 0x200)) {
                    identity = RetailBatchMatrix{};
                    setTransform(3 + i, identity);
                }
            }
            remaining &= ~(0x10u << i);
        }
    }

    // CBatchBuffer::append(arrays, indices, ...) 0x2b5881: indices then vertices.
    std::uint32_t appendIndices(const std::uint16_t* idx, std::uint32_t vS, std::uint32_t primCount,
                                std::uint32_t pt) {
        const std::uint32_t n = primCount * 3;
        const std::uint32_t w = buf.indexWrite;
        if (n == 0) return w;
        if (w + n > buf.indices.size()) throw std::runtime_error("Batch index buffer overflow");
        const std::uint32_t d = buf.vertexCount() - vS;
        auto* out = buf.indices.data() + w;
        if (pt == 6) {
            for (std::uint32_t k = 0; k < n; ++k) out[k] = static_cast<std::uint16_t>(d + idx[k]);
        } else if (pt == 5) {
            const auto a = static_cast<std::uint16_t>(d + idx[0]);
            auto p = static_cast<std::uint16_t>(d + idx[1]);
            for (std::uint32_t t = 0; t < primCount; ++t) {
                const auto c = static_cast<std::uint16_t>(d + idx[2 + t]);
                out[3 * t] = a; out[3 * t + 1] = p; out[3 * t + 2] = c;
                p = c;
            }
        } else if (pt == 4) {
            auto p0 = static_cast<std::uint16_t>(d + idx[0]);
            auto p1 = static_cast<std::uint16_t>(d + idx[1]);
            for (std::uint32_t t = 0; t < primCount; ++t) {
                const auto c = static_cast<std::uint16_t>(d + idx[2 + t]);
                out[3 * t] = p0; out[3 * t + 1] = p1; out[3 * t + 2] = c;
                p0 = p1; p1 = c;
            }
        }
        buf.indexWrite += n;
        return w;
    }

    void mark(std::uint32_t at, std::uint32_t size) {
        std::fill(buf.defined.begin() + at, buf.defined.begin() + at + size, 1);
    }

    std::uint32_t appendVertices(const RetailBatchVertexArrays& A, std::uint32_t vS, std::uint32_t vE) {
        const std::uint32_t cnt = static_cast<std::uint16_t>(vE - vS);
        const std::uint32_t st = buf.stride;
        const std::uint32_t w = buf.vertexWrite;
        if (std::uint64_t(w) + std::uint64_t(st) * cnt > buf.vertices.size())
            throw std::runtime_error("Batch vertex buffer overflow");
        const auto& src = *A.bytes;
        auto* base = buf.vertices.data() + w;
        const auto at = [&](const RetailBatchComponent& c, std::uint32_t k) {
            const std::uint64_t o = std::uint64_t(*c.offset) + std::uint64_t(c.stride) * (vS + k);
            if (o >= src.size()) throw std::runtime_error("Batch source component out of range");
            return src.data() + o;
        };
        // Position (no NULL check in the original).
        {
            RetailBatchMatrix m = slots[1].matrix;
            const auto& c = A.position;
            if (!c.offset) throw std::runtime_error("Batch position array is NULL");
            if (c.type == 2) {
                const auto& s = A.positionScale;
                const auto& b = A.positionBias;
                if (!m.identity) {
                    const float t13 = ((b[0] * m.m[1] + b[1] * m.m[5]) + b[2] * m.m[9]) + m.m[13];
                    const float t14 = ((b[0] * m.m[2] + b[1] * m.m[6]) + b[2] * m.m[10]) + m.m[14];
                    const float t12 = m.m[12] + ((b[0] * m.m[0] + b[1] * m.m[4]) + b[2] * m.m[8]);
                    m.m[12] = t12; m.m[13] = t13; m.m[14] = t14;
                    for (int r : {0, 1, 2}) m.m[r] *= s[0];
                    for (int r : {4, 5, 6}) m.m[r] *= s[1];
                    for (int r : {8, 9, 10}) m.m[r] *= s[2];
                }
            }
            for (std::uint32_t k = 0; k < cnt; ++k) {
                const auto* p = at(c, k);
                float x, y, z;
                if (c.type == 6) { x = readFloat(p); y = readFloat(p + 4); z = readFloat(p + 8); }
                else if (c.type == 2) { x = float(readShort(p)); y = float(readShort(p + 2)); z = float(readShort(p + 4)); }
                else break;
                std::uint8_t* d = base + k * st;
                if (m.identity) {
                    if (c.type == 2) {
                        x = x * A.positionScale[0] + A.positionBias[0];
                        y = y * A.positionScale[1] + A.positionBias[1];
                        z = z * A.positionScale[2] + A.positionBias[2];
                    }
                    writeFloat(d, x); writeFloat(d + 4, y); writeFloat(d + 8, z);
                } else {
                    writeFloat(d, ((x * m.m[0] + y * m.m[4]) + z * m.m[8]) + m.m[12]);
                    writeFloat(d + 4, ((x * m.m[1] + y * m.m[5]) + z * m.m[9]) + m.m[13]);
                    writeFloat(d + 8, ((x * m.m[2] + y * m.m[6]) + z * m.m[10]) + m.m[14]);
                }
                if (c.type == 6 || c.type == 2) mark(w + k * st, 12);
            }
        }
        // Normal.
        if ((buf.mask & 2) && A.normal.offset) {
            RetailBatchMatrix m = slots[1].matrix;
            const auto& c = A.normal;
            float scale = 0;
            if (c.type == 0) scale = bitsFloat(0x3c010204);
            if (c.type == 2) scale = bitsFloat(0x38000100);
            if (c.type == 0 || c.type == 2) {
                if (m.identity) {
                    m.m[0] = m.m[5] = m.m[10] = scale;
                    m.identity = false;
                } else {
                    for (int r : {0, 1, 2, 4, 5, 6, 8, 9, 10}) m.m[r] *= scale;
                }
            }
            if (c.type == 0 || c.type == 2 || c.type == 6) {
                for (std::uint32_t k = 0; k < cnt; ++k) {
                    const auto* p = at(c, k);
                    float x, y, z;
                    if (c.type == 6) { x = readFloat(p); y = readFloat(p + 4); z = readFloat(p + 8); }
                    else if (c.type == 2) { x = float(readShort(p)); y = float(readShort(p + 2)); z = float(readShort(p + 4)); }
                    else { x = float(p[0]); y = float(p[1]); z = float(p[2]); }
                    std::uint8_t* d = base + k * st + buf.normalOffset;
                    if (m.identity) {
                        writeFloat(d, x); writeFloat(d + 4, y); writeFloat(d + 8, z);
                    } else {
                        writeFloat(d, (x * m.m[0] + y * m.m[4]) + z * m.m[8]);
                        writeFloat(d + 4, (x * m.m[1] + y * m.m[5]) + z * m.m[9]);
                        writeFloat(d + 8, (x * m.m[2] + y * m.m[6]) + z * m.m[10]);
                    }
                    mark(w + k * st + buf.normalOffset, 12);
                }
            }
        }
        // Color.
        if (buf.mask & 4) {
            if (!A.color0.offset || ((buf.material.flags & 2) && !(buf.material.word0 & 1))) {
                setColorMaterialFlag(buf.material);
                if (buf.colorOffset)
                    for (std::uint32_t k = 0; k < cnt; ++k) {
                        std::memcpy(base + k * st + buf.colorOffset, &buf.material.diffuse, 4);
                        mark(w + k * st + buf.colorOffset, 4);
                    }
            } else if (buf.colorOffset) {
                for (std::uint32_t k = 0; k < cnt; ++k) {
                    std::memcpy(base + k * st + buf.colorOffset, at(A.color0, k), 4);
                    mark(w + k * st + buf.colorOffset, 4);
                }
            }
        }
        // Texture coordinates.
        for (std::uint32_t i = 0; i < 4; ++i) {
            if (!(buf.mask & (0x10u << i))) continue;
            if (i >= 2) throw std::runtime_error("Unsupported batch texture unit");
            const auto& c = A.tex[i];
            if (!c.offset) continue;
            RetailBatchMatrix m = slots[3 + i].matrix;
            const auto& s = A.texScale[i];
            const auto& b = A.texBias[i];
            if (c.type == 2 && !m.identity) {
                m.m[8] = (b[0] * m.m[0] + b[1] * m.m[4]) + m.m[8];
                m.m[9] = (b[0] * m.m[1] + b[1] * m.m[5]) + m.m[9];
                m.m[0] *= s[0]; m.m[1] *= s[0]; m.m[4] *= s[1]; m.m[5] *= s[1];
            }
            if (c.type != 2 && c.type != 6) continue;
            for (std::uint32_t k = 0; k < cnt; ++k) {
                const auto* p = at(c, k);
                float u, v;
                if (c.type == 6) { u = readFloat(p); v = readFloat(p + 4); }
                else { u = float(readShort(p)); v = float(readShort(p + 2)); }
                std::uint8_t* d = base + k * st + buf.texOffset[i];
                if (m.identity) {
                    if (c.type == 2) { u = u * s[0] + b[0]; v = v * s[1] + b[1]; }
                    writeFloat(d, u); writeFloat(d + 4, v);
                } else {
                    writeFloat(d, (u * m.m[0] + v * m.m[4]) + m.m[8]);
                    writeFloat(d + 4, (u * m.m[1] + v * m.m[5]) + m.m[9]);
                }
                mark(w + k * st + buf.texOffset[i], 8);
            }
        }
        buf.vertexWrite += st * cnt;
        return w / st;
    }

    // drawMeshBuffer 0x2c58f1 + drawVertexPrimitiveList 0x2c90f5 (compile branch).
    void drawMeshBuffer(const RetailBatchCompileDraw& draw, std::uint32_t drawIndex) {
        const std::uint32_t vS = draw.vertexStart, vE = draw.vertexEnd;
        const std::uint32_t primCount = static_cast<std::uint32_t>(draw.indices->size() / 3);
        const std::uint32_t pt = draw.primitiveType;
        const bool batchable = (vE - vS) < maxVertices && pt != 0 && pt != 10 && pt != 3 && pt != 1 &&
                               draw.indexType == 0;
        if (!batchable) {
            dropped.push_back(drawIndex);
        } else {
            // hasEnoughSpace 0x2c446c, then flush (no recheck).
            const std::uint64_t bytes = std::uint64_t(buf.stride) * (vE - vS);
            const bool space = bytes <= buf.vertices.size() - buf.vertexWrite &&
                               buf.vertexWrite + bytes <= std::uint64_t(buf.stride) * 0xffff &&
                               primCount * 3 <= buf.indices.size() - buf.indexWrite;
            if (!space) flush();
            const std::uint32_t outI = appendIndices(draw.indices->data(), static_cast<std::uint16_t>(vS), primCount, pt);
            const std::uint32_t outV = appendVertices(draw.vertices, static_cast<std::uint16_t>(vS),
                                                      static_cast<std::uint16_t>(vE));
            if (curBatch == -1) {
                // CBatchMesh::addBatch 0x2d7991.
                RetailBatch batch;
                batch.firstSegment = batch.endSegment = static_cast<std::uint16_t>(segments.size());
                batch.originalIndex = static_cast<std::uint32_t>(batches.size());
                batches.push_back(std::move(batch));
                curBatch = static_cast<std::int32_t>(batches.size() - 1);
            }
            // CBatchMesh::addSegment 0x2d8759.
            RetailBatchSegment segment;
            segment.vertexStart = static_cast<std::uint16_t>(outV);
            segment.vertexEnd = static_cast<std::uint16_t>(static_cast<std::uint16_t>(outV) +
                                                           static_cast<std::uint16_t>(vE) - static_cast<std::uint16_t>(vS));
            segment.indexStart = outI;
            segment.indexEnd = outI + primCount * 3;
            segment.sourceDraw = drawIndex;
            segments.push_back(segment);
            auto& batch = batches[static_cast<std::uint32_t>(curBatch)];
            curSegment = static_cast<std::uint32_t>(batch.endSegment - batch.firstSegment);
            ++batch.endSegment;
        }
        // setSegmentCompileInfo(curBatch, curSegment, {mb}): only IMeshBuffer byte +8 acts.
        if (draw.dynamicSegment) {
            auto& seg = segments.at(batches.at(static_cast<std::uint32_t>(curBatch)).firstSegment + curSegment);
            seg.dynamicSource = drawIndex;
            seg.bounds = draw.bufferBounds;
        }
    }
};

// computeBoundingBox<float> over batch positions.
RetailBatchBox segmentBox(const RetailBatchBuffer& buffer, const RetailBatchSegment& seg) {
    RetailBatchBox box;
    const std::uint32_t n = std::uint32_t(seg.vertexEnd - seg.vertexStart);
    if (buffer.vertices.empty() || buffer.position.type != 6) return box;
    if (n == 0) return RetailBatchBox{{0, 0, 0}, {0, 0, 0}};
    const auto point = [&](std::uint32_t k) {
        const auto* p = buffer.vertices.data() + std::size_t(seg.vertexStart + k) * buffer.stride;
        return RetailBatchVector{readFloat(p), readFloat(p + 4), readFloat(p + 8)};
    };
    const auto p0 = point(0);
    box.minimum = p0;
    box.maximum = p0;
    for (std::uint32_t k = 1; k < n; ++k) {
        const auto p = point(k);
        for (int a = 0; a < 3; ++a) {
            if (p[a] < box.minimum[a]) box.minimum[a] = p[a];
            if (box.maximum[a] < p[a]) box.maximum[a] = p[a];
        }
    }
    return box;
}

// CBatchBuffer::quantizeComponents(false, false) 0x2b5f81.
void quantize(RetailBatchBuffer& buffer) {
    const std::uint32_t mask = buffer.componentMask;
    std::uint32_t sz = 12;
    std::optional<std::uint32_t> normal, color;
    std::array<std::optional<std::uint32_t>, 4> tex{};
    if (mask & 2) { normal = sz; sz += 4; }
    if ((mask & 4) && buffer.color0.offset) { color = sz; sz += 4; }
    for (int i = 0; i < 4; ++i)
        if (mask & (0x10u << i)) { tex[i] = sz; sz += 4; }
    const std::uint32_t vc = buffer.vertexCount();
    std::vector<std::uint8_t> out(std::size_t(sz) * vc, 0);
    std::vector<std::uint8_t> undefined(out.size(), 0);
    const auto& in = buffer.vertices;
    for (std::uint32_t k = 0; k < vc; ++k) {
        std::memcpy(out.data() + std::size_t(k) * sz, in.data() + std::size_t(k) * buffer.stride, 12);
        for (int b = 0; b < 12; ++b)
            undefined[std::size_t(k) * sz + b] = buffer.undefinedMask[std::size_t(k) * buffer.stride + b];
        if (normal)
            for (int b = 0; b < 4; ++b) undefined[std::size_t(k) * sz + *normal + b] = 1;
        if (color) {
            std::memcpy(out.data() + std::size_t(k) * sz + *color,
                        in.data() + std::size_t(k) * buffer.stride + *buffer.color0.offset, 4);
            for (int b = 0; b < 4; ++b)
                undefined[std::size_t(k) * sz + *color + b] =
                    buffer.undefinedMask[std::size_t(k) * buffer.stride + *buffer.color0.offset + b];
        }
    }
    std::array<RetailBatchVector, 2> scale{}, bias{};
    for (int i = 0; i < 4; ++i) {
        if (!tex[i]) continue;
        if (i >= 2) throw std::runtime_error("Unsupported batch texture unit");
        const auto srcOffset = *buffer.tex[i].offset;
        const auto uv = [&](std::uint32_t k) {
            const auto* p = in.data() + std::size_t(k) * buffer.stride + srcOffset;
            return std::array<float, 2>{readFloat(p), readFloat(p + 4)};
        };
        std::array<float, 4> rect{0, 0, 0, 0}; // x0, y0, x1, y1
        if (vc) {
            const auto p0 = uv(0);
            rect = {p0[0], p0[1], p0[0], p0[1]};
            for (std::uint32_t k = 1; k < vc; ++k) {
                const auto p = uv(k);
                if (p[0] < rect[0]) rect[0] = p[0];
                if (rect[2] < p[0]) rect[2] = p[0];
                if (p[1] < rect[1]) rect[1] = p[1];
                if (rect[3] < p[1]) rect[3] = p[1];
            }
        }
        bias[i] = {(rect[0] + rect[2]) * 0.5f, (rect[1] + rect[3]) * 0.5f, 0.f};
        scale[i] = {(rect[2] - rect[0]) / 65535.0f, (rect[3] - rect[1]) / 65535.0f, 0.f};
        for (std::uint32_t k = 0; k < vc; ++k) {
            const auto p = uv(k);
            const auto u = static_cast<std::int16_t>(retailF2iz((p[0] - bias[i][0]) / scale[i][0]));
            const auto v = static_cast<std::int16_t>(retailF2iz((p[1] - bias[i][1]) / scale[i][1]));
            std::memcpy(out.data() + std::size_t(k) * sz + *tex[i], &u, 2);
            std::memcpy(out.data() + std::size_t(k) * sz + *tex[i] + 2, &v, 2);
            std::uint8_t any = 0;
            for (int b = 0; b < 8; ++b) any |= buffer.undefinedMask[std::size_t(k) * buffer.stride + srcOffset + b];
            for (int b = 0; b < 4; ++b) undefined[std::size_t(k) * sz + *tex[i] + b] = any;
        }
    }
    buffer.vertices = std::move(out);
    buffer.undefinedMask = std::move(undefined);
    buffer.stride = sz;
    buffer.position = {6, 0u, sz};
    buffer.normal = {0, normal, sz};
    buffer.color0 = {1, color, sz};
    for (int i = 0; i < 2; ++i) {
        buffer.tex[i] = {2, tex[i], sz};
        buffer.texScale[i] = tex[i] ? scale[i] : RetailBatchVector{};
        buffer.texBias[i] = tex[i] ? bias[i] : RetailBatchVector{};
    }
}

} // namespace

// ---------------------------------------------------------------------------
RetailBatchGrid::RetailBatchGrid(const std::vector<RetailBatchCompileDraw>& streamIn,
                                 std::vector<std::uint32_t> textureFlags) {
    std::vector<RetailBatchCompileDraw> stream = streamIn; // materials' hash caches mutate as in the original
    {
        CompileDriver driver(batchList, segmentList, dropped, textureFlags);
        for (std::uint32_t i = 0; i < stream.size(); ++i) {
            auto& draw = stream[i];
            if (!draw.indices || !draw.vertices.bytes) throw std::runtime_error("Incomplete batch compile draw");
            driver.setTransform(1, draw.world);
            driver.setMaterial(draw.material);
            driver.drawMeshBuffer(draw, i);
        }
        driver.flush(); // endCompile
    }
    for (const auto& batch : batchList)
        if (batch.buffer.vertices.empty() && batch.buffer.indices.empty() && batch.endSegment != batch.firstSegment)
            throw std::runtime_error("Batch without a flushed buffer");

    // CBatchMeshBase::sort 0x2b6a11: unstable opaque/transparent partition.
    std::uint32_t n = static_cast<std::uint32_t>(batchList.size());
    for (std::uint32_t i = 0; i < n;) {
        if (retailBatchRendererTransparent(batchList[i].buffer.material.type)) {
            --n;
            std::swap(batchList[i], batchList[n]);
        } else {
            ++i;
        }
    }
    opaque = n;
    // CBatchMesh::sort 0x2d99fd: no dynamic segments -> static count = segment count.
    for (auto& batch : batchList) {
        std::uint16_t staticEnd = 0;
        const std::uint16_t nseg = std::uint16_t(batch.endSegment - batch.firstSegment);
        std::uint16_t f = 0, e = nseg;
        while (f < e) {
            if (!segmentList[batch.firstSegment + f].dynamicSource) { ++f; continue; }
            throw std::runtime_error("Dynamic batch segments are not supported (IMeshBuffer byte 8 set)");
        }
        staticEnd = e;
        batch.staticSegments = staticEnd;
    }
    // CBatchMesh::updateBoundingBox 0x2d7c35.
    bool first = true;
    for (auto& batch : batchList) {
        RetailBatchBox bb;
        bool f = true;
        for (std::uint16_t s = 0; s < batch.staticSegments; ++s) {
            const auto t = segmentBox(batch.buffer, segmentList[batch.firstSegment + s]);
            if (f) { bb = t; f = false; }
            else addInternalBox(bb, t);
        }
        batch.staticBounds = bb;
        batch.buffer.bounds = bb;
        if (first) meshBounds = bb;
        else addInternalBox(meshBounds, bb);
        first = false;
    }
    // IBatchSceneNode::compile records and node+0x154.
    records.assign(batchList.size(), {});
    std::uint32_t offset = 5 * static_cast<std::uint32_t>(batchList.size());
    for (std::uint32_t b = 0; b < batchList.size(); ++b) {
        records[b].offset = offset;
        offset += std::uint32_t(batchList[b].endSegment - batchList[b].firstSegment);
        maxIndices = std::max<std::uint32_t>(maxIndices, static_cast<std::uint32_t>(batchList[b].buffer.indices.size()));
    }
    words.assign(offset, 0);
    // CBatchSceneNode::compile: per-segment boxes (all static segments).
    for (auto& batch : batchList)
        for (std::uint16_t s = batch.firstSegment; s < batch.endSegment; ++s)
            if (!segmentList[s].dynamicSource) segmentList[s].bounds = segmentBox(batch.buffer, segmentList[s]);
    // CBatchGridSceneNode::compile: extents from the mesh box, axes (0,1) for mode 2.
    gridExtent = {meshBounds.maximum[axis0] - meshBounds.minimum[axis0], meshBounds.maximum[axis1] - meshBounds.minimum[axis1]};
    gridOrigin = {meshBounds.minimum[axis0], meshBounds.minimum[axis1]};
    // build 0x2d90c5.
    cellList.assign(std::size_t(dimX) * dimY, {});
    if (!batchList.empty())
        for (std::uint32_t b = 0; b < batchList.size(); ++b) {
            const auto& batch = batchList[b];
            for (std::uint32_t s = 0; s < std::uint32_t(batch.endSegment - batch.firstSegment); ++s) {
                std::array<std::uint32_t, 2> lo, hi;
                range(segmentList[batch.firstSegment + s].bounds, lo, hi);
                for (std::uint32_t x = lo[0]; x < hi[0]; ++x)
                    for (std::uint32_t y = lo[1]; y < hi[1]; ++y)
                        cellList[std::size_t(x) * dimY + y].push_back({b, s});
            }
        }
    // compileBatch: IBatchList::quantizeComponents(false, false) via CBatchMeshBase.
    for (auto& batch : batchList)
        if (batch.staticSegments == batch.endSegment - batch.firstSegment) quantize(batch.buffer);
    drawnIndices.resize(batchList.size());
    for (std::uint32_t b = 0; b < batchList.size(); ++b) drawnIndices[b] = batchList[b].buffer.indices;
}

void RetailBatchGrid::range(const RetailBatchBox& box, std::array<std::uint32_t, 2>& lo,
                            std::array<std::uint32_t, 2>& hi) const {
    const auto clampCell = [](std::int32_t v, std::uint32_t dim) {
        const std::int32_t c = v < 0 ? 0 : v;
        return std::int32_t(dim) <= c ? dim : std::uint32_t(c);
    };
    const float fx = ((box.minimum[axis0] - gridOrigin[0]) * float(dimX)) / gridExtent[0];
    const float ny = (box.minimum[axis1] - gridOrigin[1]) * float(dimY);
    lo[0] = clampCell(retailF2iz(std::floor(fx)), dimX);
    lo[1] = clampCell(retailF2iz(std::floor(ny / gridExtent[1])), dimY);
    const float gx = ((box.maximum[axis0] - gridOrigin[0]) * float(dimX)) / gridExtent[0];
    const float my = (box.maximum[axis1] - gridOrigin[1]) * float(dimY);
    hi[0] = clampCell(retailF2iz(std::ceil(gx)), dimX);
    hi[1] = clampCell(retailF2iz(std::ceil(my / gridExtent[1])), dimY);
}

void RetailBatchGrid::add(std::uint32_t b, std::uint32_t s, std::uint32_t tick) {
    auto& seg = segmentList[batchList[b].firstSegment + s];
    auto& rec = records[b];
    rec.dirty = rec.dirty || seg.lastVisibleTick != rec.tick;
    seg.lastVisibleTick = tick;
    words[rec.offset + rec.count] = s;
    ++rec.count;
    current.visibleSegments[b].push_back(s);
}

bool RetailBatchGrid::addTested(std::uint32_t b, std::uint32_t s, std::uint32_t tick, const RetailVisibilityFrustum& f) {
    auto& seg = segmentList[batchList[b].firstSegment + s];
    if (seg.lastVisibleTick == tick || !seg.enabled) return false;
    if (seg.dynamicSource) throw std::runtime_error("Dynamic batch segments are not supported");
    if (!retailBatchFrustumPlanes(f.planes, seg.bounds)) return false;
    add(b, s, tick);
    return true;
}

std::vector<RetailBatchDraw> RetailBatchGrid::renderBatches(std::optional<std::uint32_t> data) {
    std::vector<RetailBatchDraw> draws;
    const auto one = [&](std::uint32_t b) {
        auto& rec = records[b];
        if (rec.count == 0) { rec.previous = 0; return; }
        RetailBatchDraw draw;
        draw.batch = b;
        if (rec.dirty) {
            // updateIndices 0x2b73b1 from the retained copy.
            auto& out = drawnIndices[b];
            out.clear();
            const auto& batch = batchList[b];
            for (std::uint32_t k = 0; k < rec.count; ++k) {
                const auto& seg = segmentList[batch.firstSegment + words[rec.offset + k]];
                out.insert(out.end(), batch.retainedIndices.begin() + seg.indexStart,
                           batch.retainedIndices.begin() + seg.indexStart + (seg.indexEnd - seg.indexStart) / 3 * 3);
            }
            rec.dirty = false;
            draw.rebuilt = true;
        }
        draw.indices = drawnIndices[b];
        draws.push_back(std::move(draw));
        rec.previous = rec.count;
    };
    if (data) {
        if (*data >= batchList.size())
            throw std::out_of_range("IBatchSceneNode::render 0x2b7975: data " + std::to_string(*data + 1) +
                                    " names no batch of the grid's mesh.");
        one(*data);
    } else {
        for (std::uint32_t b = 0; b < opaque; ++b) one(b);
    }
    return draws;
}

void RetailBatchGrid::addVisibleCells(const RetailVisibilityFrustum& f, std::uint32_t tick) {
    RetailBatchBox fb{f.boundingBox.minimum, f.boundingBox.maximum};
    range(fb, current.rangeMin, current.rangeMax); // getRange 0x2d8f11 of the ViewArea box (+0x6c)
    // makeFrustumLocal 0x2d6e65.
    auto local = f.planes;
    const float sx = gridExtent[0] / float(dimX);
    const float sy = gridExtent[1] / float(dimY);
    for (auto& p : local) {
        p[3] = p[3] + (p[axis0] * gridOrigin[0] + p[axis1] * gridOrigin[1]);
        p[axis0] = p[axis0] * sx;
        p[axis1] = p[axis1] * sy;
    }
    RetailBatchBox cell;
    cell.minimum[axis2] = meshBounds.minimum[axis2];
    cell.maximum[axis2] = meshBounds.maximum[axis2];
    cell.maximum[axis0] = float(current.rangeMin[0]);
    for (std::uint32_t x = current.rangeMin[0]; x < current.rangeMax[0]; ++x) {
        cell.minimum[axis0] = cell.maximum[axis0];
        cell.maximum[axis0] = float(x + 1);
        cell.maximum[axis1] = float(current.rangeMin[1]);
        for (std::uint32_t y = current.rangeMin[1]; y < current.rangeMax[1]; ++y) {
            cell.minimum[axis1] = cell.maximum[axis1];
            cell.maximum[axis1] = float(y + 1);
            const std::uint32_t index = x * dimY + y;
            current.testedCells.push_back(index);
            if (!retailBatchFrustumPlanes(local, cell)) continue;
            current.passedCells.push_back(index);
            for (const auto& id : cellList[index]) addTested(id[0], id[1], tick, f);
        }
    }
}

void RetailBatchGrid::onRegisterSceneNode(RetailBatchGridSceneHost& host) {
    current = {};
    current.visibleSegments.resize(batchList.size());
    // 0x2da2fa vt+0x48 isVisible; 0x2da304 the cell array (+0x19c, allocated by build 0x2d90c5).
    if (!host.isVisible() || cellList.empty()) return;
    for (auto& rec : records) rec.count = 0; // 0x2da31c..0x2da330: the +0x160 records (stride 0x14)
    if (!host.isCullingEnabled())            // 0x2da33e SceneManager vt+0xd4
        throw std::logic_error("CBatchSceneNode<SBoundedSegment>::OnRegisterSceneNode 0x2d95cd (CBatchGridSceneNode::"
                               "OnRegisterSceneNode 0x2da374, scene-manager culling disabled): the universe "
                               "registration is not composed onto a scene manager.");
    if (host.isCulled()) { // 0x2da350 SceneManager vt+0x174 isCulled(this)
        current.nodeCulled = true;
        return; // 0x2da35a ISceneNode::OnRegisterSceneNode 0x272870: bx lr
    }
    host.disableCulling();                                  // 0x2da384 vt+0xd0
    // OG-381 review: a strict stop between here and 0x2da436 (no active camera, no TickCount owner, a pass-3
    // material without a renderer registry) re-enables culling before it propagates. The original never stops here;
    // without the restore every later drawAll of a session that keeps drawing after a recorded stop would report the
    // 0x2d95cd stop above instead, and every other node's isCulled would read culling off.
    struct CullingRestore {
        RetailBatchGridSceneHost& host;
        bool armed = true;
        ~CullingRestore() {
            if (armed) host.enableCulling();
        }
    } restore{host};
    const RetailVisibilityFrustum& f = host.viewFrustum(); // 0x2da392 getActiveCamera, 0x2da398 getViewFrustum
    // 0x2da3be: the grid mode (+0x150) is 2 for compileBatch's node: addVisibleCells<SFrustumBoxIntersector>, whose
    // addVisibleSegment reads TickCount.
    const std::uint32_t tick = host.tickCount();
    addVisibleCells(f, tick);
    // 0x2da3c4: the opaque-group byte (+0x15c). The opaque records (+0x158 of them): a visible one stores the tick
    // (+8) and ORs previous != count into its dirty word (+0xc).
    std::uint32_t sum = 0;
    for (std::uint32_t b = 0; b < opaque; ++b) {
        auto& rec = records[b];
        sum += rec.count;
        if (rec.count) {
            rec.tick = tick;
            rec.dirty = rec.dirty || rec.previous != rec.count;
        }
    }
    if (sum) { // 0x2da446: registerNodeForRendering(this, NULL, NULL, ESNRP_AUTOMATIC)
        RetailBatchRegistration r;
        r.opaqueGroup = true;
        current.registrations.push_back(r);
        host.registerNodeForRendering(nullptr, 0, 3);
    }
    // 0x2da418 IBatchSceneNode::registerBatches 0x2d6ccd(opaque, count).
    for (std::uint32_t b = opaque; b < batchList.size(); ++b) {
        auto& rec = records[b];
        if (!rec.count) continue;
        RetailBatchRegistration r;
        r.batch = b;
        current.registrations.push_back(r);
        host.registerNodeForRendering(&batchList[b].buffer.material, b + 1, 3); // 0x2d6d42
        rec.tick = tick;                                                         // 0x2d6d50
        rec.dirty = rec.dirty || rec.previous != rec.count;                      // 0x2d6d5e
    }
    restore.armed = false;
    host.enableCulling(); // 0x2da436 vt+0xcc
}

const RetailBatchFrame& RetailBatchGrid::frame(const RetailVisibilityFrustum& f, std::uint32_t tick,
                                               bool cullingEnabled, bool nodeVisible) {
    if (!cullingEnabled) {
        current = {};
        current.visibleSegments.resize(batchList.size());
        if (!nodeVisible) return current;
        for (auto& rec : records) rec.count = 0;
        // CBatchSceneNode::OnRegisterSceneNode, culling disabled: universe segments.
        for (std::uint32_t b = 0; b < batchList.size(); ++b)
            for (std::uint32_t s = 0; s < std::uint32_t(batchList[b].endSegment - batchList[b].firstSegment); ++s) {
                auto& seg = segmentList[batchList[b].firstSegment + s];
                if (seg.lastVisibleTick == tick || !seg.enabled) continue;
                add(b, s, tick);
            }
        std::uint32_t sum = 0;
        for (std::uint32_t b = 0; b < opaque; ++b) {
            auto& rec = records[b];
            sum += rec.count;
            if (rec.count) {
                rec.tick = tick;
                rec.dirty = rec.dirty || rec.previous != rec.count;
            }
        }
        if (sum) {
            RetailBatchRegistration r;
            r.opaqueGroup = true;
            current.registrations.push_back(r);
        }
        for (std::uint32_t b = opaque; b < batchList.size(); ++b) {
            auto& rec = records[b];
            if (!rec.count) continue;
            RetailBatchRegistration r;
            r.batch = b;
            current.registrations.push_back(r);
            rec.tick = tick;
            rec.dirty = rec.dirty || rec.previous != rec.count;
        }
    } else {
        // No scene manager: isCulled is CSceneManager::isCulled's EAC_FRUSTUM_BOX (compileBatch's
        // setAutomaticCulling(2) 0x2d9592) on getTransformedBoundingBox (IBatchSceneNode 0x2b7231: the mesh box),
        // the registrations stay in lastFrame() for the caller's lists, and the culling switch is the caller's.
        struct FrameHost final : RetailBatchGridSceneHost {
            const RetailVisibilityFrustum& f;
            std::uint32_t tick;
            bool visible;
            const RetailBatchBox& meshBox;
            FrameHost(const RetailVisibilityFrustum& frustum, std::uint32_t t, bool v, const RetailBatchBox& box)
                : f(frustum), tick(t), visible(v), meshBox(box) {}
            bool isVisible() override { return visible; }
            bool isCullingEnabled() override { return true; }
            bool isCulled() override { return !retailBatchFrustumIntersects(f, meshBox); }
            void disableCulling() override {}
            void enableCulling() override {}
            const RetailVisibilityFrustum& viewFrustum() override { return f; }
            std::uint32_t tickCount() override { return tick; }
            void registerNodeForRendering(RetailBatchMaterial*, std::uint32_t, std::int32_t) override {}
        } host(f, tick, nodeVisible, meshBounds);
        onRegisterSceneNode(host);
    }
    // drawAll renders each registered entry with render(data).
    for (auto& r : current.registrations)
        r.draws = renderBatches(r.opaqueGroup ? std::nullopt : std::optional<std::uint32_t>(r.batch));
    return current;
}

std::uint64_t retailBatchFrameDigest(const RetailBatchFrame& f) {
    const auto fnv = [](std::uint64_t h, std::uint64_t v, int bytes = 4) {
        for (int i = 0; i < bytes; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 0x100000001b3ull;
        return h;
    };
    std::uint64_t h = 0xcbf29ce484222325ull;
    h = fnv(h, f.nodeCulled);
    for (const auto v : {f.rangeMin[0], f.rangeMin[1], f.rangeMax[0], f.rangeMax[1]}) h = fnv(h, v);
    h = fnv(h, f.passedCells.size());
    for (const auto c : f.passedCells) h = fnv(h, c);
    for (const auto& list : f.visibleSegments) {
        h = fnv(h, list.size());
        for (const auto s : list) h = fnv(h, s);
    }
    for (const auto& r : f.registrations) {
        h = fnv(h, r.opaqueGroup);
        h = fnv(h, r.batch);
        h = fnv(h, r.draws.size());
        for (const auto& d : r.draws) {
            h = fnv(h, d.batch);
            h = fnv(h, d.indices.size());
            h = fnv(h, retailBatchIndexDigest(d.indices), 8);
        }
    }
    return h;
}

// ---------------------------------------------------------------------------
// GS3DStuff::SetMaterialTypeCondition 0x2dc41d with EMT_TRANSPARENT_ALPHA_CHANNEL_REF (15):
// loadCityPart and AddXRef assign it to every material whose layer-0 texture is
// props_alpha.tga or props_alpha_01.tga (MATERIAL_MODES.md, city_view
// citySurfaceMaterialMode). The original compares the layer-0 ITexture pointer.
static CityMaterialMode placedCityMaterialType(const CityMaterial& material) {
    const std::string& texture = material.texture;
    const auto slash = texture.find_last_of("/\\");
    const auto name = slash == std::string::npos ? texture : texture.substr(slash + 1);
    if (name == "props_alpha.tga" || name == "props_alpha_01.tga") return CityMaterialMode::alphaReference;
    return material.mode;
}

RetailBatchMaterial retailCityMeshMaterialWords(const CityMaterial& material,
                                                const std::function<std::uint32_t(const std::string&)>& texture,
                                                std::uint32_t* textureMatrices) {
    RetailBatchMaterial m;
    // loadCityPart's SetMaterialFlag 2/4/16 (load step 3, before compileBatch).
    auto state = material.state;
    retailLoadCityPartMaterialFlags(state);
    m.word0 = state.vertexColorControl;
    m.type = static_cast<std::uint32_t>(material.mode);
    m.flags = state.flags;
    m.ambient = state.ambient;
    m.emissive = state.emissive;
    m.specular = state.specular;
    m.diffuse = state.diffuse;
    m.dirty = state.dirtyFlags;
    // GS3DStuff::SetMaterialTypeCondition 0x2dc41d (MATERIAL_MODES.md), applied by loadCityPart,
    // AddXRef and load step 4 before compileBatch: a changed type is stored and dirties bit 0.
    if (const auto placed = static_cast<std::uint32_t>(placedCityMaterialType(material)); placed != m.type) {
        m.type = placed;
        m.dirty |= 1;
    }
    m.texture[0] = texture(material.texture);
    // prepareMaterial's SMaterial::setTexture(0, SImage+0x10) (0x2a0984 / 0x2a0d26) over the
    // ctor's NULL word ORs dirty bit 1 when the image is not NULL (0x21d7fe; equal words skip it,
    // 0x21d7fc). CMaterial::get 0x2a2625 adds nothing: the effect +0x18 is always NULL with the
    // supplied data, so it returns at 0x2a2630 (OG-585).
    if (m.texture[0]) m.dirty |= 2;
    for (std::size_t t = 0; t < material.additionalTextures.size() && t + 1 < 4; ++t)
        m.texture[t + 1] = texture(material.additionalTextures[t]);
    for (int t = 0; t < 2; ++t) {
        const auto& tt = material.textureTransforms[t];
        if (tt == cityIdentityTextureTransform) continue;
        RetailBatchMatrix tm;
        tm.m[0] = tt[0]; tm.m[4] = tt[1]; tm.m[8] = tt[2];
        tm.m[1] = tt[3]; tm.m[5] = tt[4]; tm.m[9] = tt[5];
        tm.identity = false;
        m.textureMatrix[t] = tm;
        if (textureMatrices) ++*textureMatrices;
    }
    return m;
}

std::uint32_t retailBatchCityTextureIdentity(const RetailBatchCityStream& stream, std::vector<std::string>& extension,
                                             const std::string& name) {
    if (name.empty()) return 0;
    const auto at = [](std::size_t k) { return 0x0A000000u + 0x40u * static_cast<std::uint32_t>(k); };
    for (std::size_t k = 0; k < stream.textures.size(); ++k)
        if (stream.textures[k] == name) return at(k);
    for (std::size_t k = 0; k < extension.size(); ++k)
        if (extension[k] == name) return at(stream.textures.size() + k);
    extension.push_back(name);
    return at(stream.textures.size() + extension.size() - 1);
}

std::uint32_t retailBatchCompileTextureIdentity(RetailBatchCityStream& stream, const std::string& name,
                                                const std::function<std::optional<bool>(const std::string&)>& loaded) {
    if (name.empty()) return 0;
    const auto at = [](std::size_t k) { return 0x0A000000u + 0x40u * static_cast<std::uint32_t>(k); };
    for (std::size_t k = 0; k < stream.textures.size(); ++k)
        if (stream.textures[k] == name) return at(k);
    if (std::find(stream.nullTextures.begin(), stream.nullTextures.end(), name) != stream.nullTextures.end()) return 0;
    if (!retailOg535FirstSortIdentities()) {
        // The image record's getTexture result: NULL stays NULL and was never added (no slot).
        const auto result = loaded(name);
        if (result && !*result) {
            stream.nullTextures.push_back(name);
            return 0;
        }
    }
    stream.textures.push_back(name); // addTexture: the next identity
    return at(stream.textures.size() - 1);
}

void retailLoadCityPartMaterialFlags(RetailMaterialState& state) {
    // SMaterial::setFlag through the shared RetailMaterialState leaf, in loadCityPart's order.
    state.setFlag(2, true);
    state.setFlag(4, true);
    state.setFlag(16, true);
}

RetailBatchCityStream retailBatchCityStream(const CityAssets& city, const RetailVisibilityWorld& world,
                                            std::int32_t windowWidth) {
    RetailBatchCityStream out;
    // OG-583: the image records' getTexture results (CTextureManager NULL rule).
    const auto texture = [&](const std::string& name) -> std::uint32_t {
        return retailBatchCompileTextureIdentity(out, name, cityBresTextureLoaded);
    };
    // collectAllNodes 0x219535 from the scene root: the city subtree in preorder, then the
    // billboard roots BuildRootNodes moved under the scene root. Billboard roots are hidden
    // at compile time and ISceneNode+0x12c (tested by OnRegisterSceneNode) is hierarchical,
    // so nothing below a billboard root registers.
    std::vector<bool> billboardRoot(world.graph.size(), false);
    for (const auto b : world.roots.billboardNodes) billboardRoot[b] = true;
    std::vector<std::uint32_t> order;
    std::function<void(std::uint32_t, bool)> walk = [&](std::uint32_t node, bool billboard) {
        if (billboardRoot[node]) billboard = true;
        if (billboard) {
            if (world.meshBindings.at(node).mesh) out.billboardMeshNodes.push_back(node);
        } else {
            order.push_back(node);
        }
        for (const auto child : world.graph[node].children) walk(child, billboard);
    };
    walk(world.cityRoot, false);
    constexpr std::uint32_t emptyType = 0x79746d65; // 'emty'
    struct Pending { std::uint32_t node, buffer; };
    std::vector<Pending> solid, transparent;
    for (const auto node : order) {
        const auto& binding = world.meshBindings.at(node);
        if (!binding.mesh) continue;
        if (world.graph[node].type == emptyType) {
            // CColladaMeshSceneNode::getType 0x2a27b1: 'emty' when the database path contains a
            // render() filter string; collectAllNodes does not collect it.
            out.filteredGraphNodes.push_back(node);
            out.filteredNodes += static_cast<std::uint32_t>(binding.mesh->buffers.size());
            continue;
        }
        for (std::uint32_t i = 0; i < binding.mesh->buffers.size(); ++i) {
            const auto material = resolveCityMaterial(city, *binding.scene, *binding.scene, *binding.geometry,
                                                      *binding.mesh, i);
            (cityMaterialTransparent(placedCityMaterialType(material)) ? transparent : solid).push_back({node, i});
        }
        if (!binding.mesh->buffers.empty()) out.registeredNodes.push_back(node);
    }
    std::vector<RetailBatchCompileDraw> solidDraws, transparentDraws;
    std::vector<std::int32_t> solidVertexCounts; // getRenderVertexCount: the mesh vertex count
    for (const auto* list : {&solid, &transparent})
        for (const auto& entry : *list) {
            const auto& binding = world.meshBindings[entry.node];
            const auto& mesh = *binding.mesh;
            if (!mesh.raw) throw std::runtime_error("City mesh without raw streams " + mesh.name);
            const auto& raw = *mesh.raw;
            const auto material = resolveCityMaterial(city, *binding.scene, *binding.scene, *binding.geometry, mesh,
                                                      entry.buffer);
            RetailBatchCompileDraw draw;
            draw.node = entry.node; // graph index until the node ids are assigned below
            draw.buffer = entry.buffer;
            for (int i = 0; i < 16; ++i) draw.world.m[i] = binding.absolute[i];
            draw.world.identity = false;
            draw.material = retailCityMeshMaterialWords(material, texture, &out.assumptions.textureMatrices);
            ++out.assumptions.materialFromCityMaterial;
            auto& v = draw.vertices;
            v.bytes = std::shared_ptr<const std::vector<std::uint8_t>>(std::shared_ptr<void>(), &binding.scene->bytes);
            // Absent components keep the CColladaMeshBuffer types: colour 1, texcoords 6.
            const auto component = [&](const CityMesh::RawStreams::Stream& s, std::uint32_t absentType) {
                RetailBatchComponent c;
                c.type = s.present ? s.type : absentType;
                c.stride = raw.stride;
                if (s.present) c.offset = raw.data + s.offset;
                return c;
            };
            v.position = component(raw.position, 6);
            v.normal = component(raw.normal, 6);
            v.tex[0] = component(raw.texCoord, 6);
            v.tex[1] = component(raw.auxiliaryTexCoord, 6);
            v.color0 = component(raw.color, 1);
            // Only the first texcoord set carries its quantization transform; the
            // CColladaMeshBuffer leaves the second set's scale and bias zero.
            v.texScale[0] = {raw.texCoord.transform[0], raw.texCoord.transform[1], raw.texCoord.transform[2]};
            v.texBias[0] = {raw.texCoord.transform[3], raw.texCoord.transform[4], raw.texCoord.transform[5]};
            v.texScale[1] = {0, 0, 0};
            v.texBias[1] = {0, 0, 0};
            draw.indices = std::make_shared<const std::vector<std::uint16_t>>(mesh.buffers[entry.buffer].indices);
            draw.vertexStart = static_cast<std::uint32_t>(std::int32_t(raw.bufferRange[entry.buffer][0]));
            draw.vertexEnd = static_cast<std::uint32_t>(std::int32_t(raw.bufferRange[entry.buffer][1]) + 1);
            draw.bufferBounds = {raw.bufferBounds[entry.buffer][0], raw.bufferBounds[entry.buffer][1]};
            if (list == &solid) solidVertexCounts.push_back(static_cast<std::int32_t>(mesh.positions.size()));
            (list == &solid ? solidDraws : transparentDraws).push_back(std::move(draw));
        }
    if (retailDrawAllSorts(windowWidth)) {
        // drawAll heapsorts both lists before rendering them (no camera at load step 4: the
        // camera position words stay (0,0,0)). SMaterial::operator< compares ITexture
        // pointers; texture ids stand in for them.
        ++out.assumptions.textureIdentityOrder;
        std::vector<RetailSolidEntry> s;
        for (std::uint32_t k = 0; k < solidDraws.size(); ++k) {
            auto& d = solidDraws[k];
            s.push_back({k, solidVertexCounts[k], &d.material});
        }
        retailHeapsort(s);
        std::vector<RetailTransparentEntry> t;
        for (std::uint32_t k = 0; k < transparentDraws.size(); ++k) {
            auto& d = transparentDraws[k];
            t.push_back({k, retailTransparentDistance({d.world.m[12], d.world.m[13], d.world.m[14]}, {0, 0, 0}, 0.f), 0,
                         &d.material});
        }
        retailHeapsort(t);
        std::vector<RetailBatchCompileDraw> a, b;
        for (const auto& e : s) a.push_back(solidDraws[e.id]);
        for (const auto& e : t) b.push_back(transparentDraws[e.id]);
        solidDraws = std::move(a);
        transparentDraws = std::move(b);
    }
    std::map<std::uint32_t, std::uint32_t> nodeIds;
    for (auto* list : {&solidDraws, &transparentDraws})
        for (auto& draw : *list) {
            const auto graphNode = draw.node;
            const auto id = nodeIds.emplace(graphNode, static_cast<std::uint32_t>(out.nodeNames.size()));
            if (id.second) {
                out.nodeNames.push_back(world.uids[graphNode]);
                out.nodeGraph.push_back(graphNode);
            }
            draw.node = id.first->second;
            out.draws.push_back(std::move(draw));
        }
    return out;
}
