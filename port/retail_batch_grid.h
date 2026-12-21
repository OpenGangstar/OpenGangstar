#pragma once

// OG-137: renderer-independent port of the original static city batch path.
//   CCustomSceneManager::compileBatch                          0x2d94c5
//   CBatchGridSceneNode<SBoundedSegment> ctor/compile/build    0x2d93a1 / 0x2d9301 / 0x2d90c5
//   CBatchGridSceneNode::getRange / OnRegisterSceneNode        0x2d8f11 / 0x2da2e1
//   CBatchGridSceneNode::makeFrustumLocal/addVisibleCells/Cell 0x2d6e65 / 0x2da021 / 0x2d9e81
//   CBatchSceneNode::compile / addVisibleSegment               0x2d764d / 0x2da261
//   IBatchSceneNode::compile/registerBatches/render/renderBatch/updateIndices
//                                                              0x2b746d / 0x2d6ccd / 0x2b7975 / 0x2b7825 / 0x2b73b1
//   CBatchMesh::addBatch/addSegment/sort/updateBoundingBox     0x2d7991 / 0x2d8759 / 0x2d99fd / 0x2d7c35
//   CBatchMeshBase::sort / quantizeComponents                  0x2b6a11 / 0x2b67c5
//   CBatchBuffer append/copy/commitMaterialChanges/quantize    0x2b5881 / 0x2b5051 / 0x2b492d / 0x2b5f81
//   CCommonGLDriver begin/endCompile, flush, setCurrentMaterial, setTransform,
//   drawMeshBuffer, drawVertexPrimitiveList (compile branch)   0x2c53e9 / 0x2c5391 / 0x2c5fa1 / 0x2c7ff1 /
//                                                              0x2c7689 / 0x2c58f1 / 0x2c90f5
//   SMaterial::matches / updateHashValue                       0x2b6485 / 0x20e879
//   CSceneManager::isCulled(node) EAC_FRUSTUM_BOX, SViewFrustum::intersects 0x219d2d / 0x2178cd
// BATCH_GRID.md documents the evidence, the original-execution comparison and the
// boundary between the ported code and the compile draw stream the host supplies.

#include "retail_material.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct CityAssets;
struct CityMaterial;
struct RetailVisibilityWorld;
struct RetailVisibilityFrustum;

using RetailBatchVector = std::array<float, 3>;
struct RetailBatchBox {
    RetailBatchVector minimum{-1.f, -1.f, -1.f};
    RetailBatchVector maximum{1.f, 1.f, 1.f};
};

// irr::core::CMatrix4<float>: 16 floats (Irrlicht M[16]) plus definitelyIdentity (+0x40).
struct RetailBatchMatrix {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool identity = true;
};

// irr::video::SMaterial (0x5c bytes). Pointer fields are replaced by host identities:
// texture 0 is NULL; a texture's ITexture+0x38 flags word comes from textureFlags().
// All other words are the original bit patterns (floats as their binary32 bits). The
// hash hashes texture identities as pointer values; retailBatchCityStream uses
// 0x0A000000 + 0x40*k (k = index into RetailBatchCityStream::textures).
struct RetailBatchMaterial {
    std::uint32_t word0 = 1;            // +0x00 (hash cache in bits 1..31)
    std::uint32_t type = 0;             // +0x04 E_MATERIAL_TYPE
    std::array<std::uint32_t, 4> texture{};                         // +0x08 + 8i
    std::array<std::optional<RetailBatchMatrix>, 4> textureMatrix{}; // +0x0c + 8i (NULL = absent)
    std::uint32_t flags = 0x387;        // +0x28
    std::uint32_t word2c = 3;           // +0x2c
    std::uint32_t ambient = 0xffffffff, emissive = 0, specular = 0xffffffff; // +0x30..+0x38
    std::uint32_t word3c = 0, word40 = 0x3f800000;                  // +0x3c, +0x40 (floats)
    std::array<std::uint32_t, 4> words44{};                         // +0x44..+0x50 (floats)
    std::uint32_t diffuse = 0xffffffff; // +0x54
    std::uint32_t dirty = 0xfc;         // +0x58 (hash dirty mask in bits 0..2)
};
// SMaterial::updateHashValue (mutates word0/dirty exactly like the const original) and matches.
void retailBatchUpdateHash(RetailBatchMaterial&);
bool retailBatchMaterialMatches(RetailBatchMaterial& a, RetailBatchMaterial& b);

// COpenGLESDriver::createMaterialRenderers order 0..26: renderer->vtbl[0x10]() vertex
// component mask and vtbl[0xc] isTransparent(). Unknown types throw.
std::uint32_t retailBatchRendererMask(std::uint32_t materialType);
bool retailBatchRendererTransparent(std::uint32_t materialType);

// irr::video::S3DVertexComponentArrays component: {type, pointer, stride}. `offset` is a
// byte offset into the owning source buffer; nullopt is a NULL pointer.
// Types: 6 float, 2 signed short, 0 unsigned char (ARM char), 1 SColor.
struct RetailBatchComponent {
    std::uint32_t type = 6;
    std::optional<std::uint32_t> offset;
    std::uint32_t stride = 0;
};
struct RetailBatchVertexArrays {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    RetailBatchComponent position, normal, color0;
    std::array<RetailBatchComponent, 2> tex{};
    std::array<RetailBatchVector, 2> texScale{}, texBias{};
    RetailBatchVector positionScale{}, positionBias{};
};

// One CColladaMeshSceneNode::render(data) call during the compile drawAll: the node's
// AbsoluteTransformation, the SMaterial it passes to setMaterial and the
// CColladaMeshBuffer it passes to drawMeshBuffer (vertex type 3, 16-bit indices).
struct RetailBatchCompileDraw {
    std::uint32_t node = 0;            // host identity (reported back in segment sources)
    std::uint32_t buffer = 0;          // mesh buffer index within the node
    RetailBatchMatrix world;
    RetailBatchMaterial material;
    RetailBatchVertexArrays vertices;
    std::shared_ptr<const std::vector<std::uint16_t>> indices; // full SMeshBuffer index list
    std::uint32_t vertexStart = 0, vertexEnd = 0;  // getVertexIndexStart / End (first, last+1)
    std::uint32_t primitiveType = 6;   // E_PRIMITIVE_TYPE (6 triangle list)
    std::uint32_t indexType = 0;       // 0 = 16 bit
    bool dynamicSegment = false;       // IMeshBuffer byte +8 (CColladaMeshBuffer ctor: 0)
    RetailBatchBox bufferBounds;       // getBoundingBox(), used only when dynamicSegment
};

// Compiled CBatchBuffer: interleaved vertices (pos f3, [normal], [color u32], [tex]...).
struct RetailBatchBuffer {
    RetailBatchMaterial material;
    std::uint32_t componentMask = 1;   // +0xfc
    std::uint32_t stride = 12;         // +0x74
    // Components of the CURRENT layout (after quantizeComponents: normal type 0/2,
    // tex type 2 with scale/bias), offsets relative to the vertex start.
    RetailBatchComponent position, normal, color0;
    std::array<RetailBatchComponent, 2> tex{};
    std::array<RetailBatchVector, 2> texScale{}, texBias{};
    std::vector<std::uint8_t> vertices;
    std::vector<std::uint16_t> indices;
    // Bytes the original leaves uninitialised (stale dynamic-buffer slots, the
    // quantized normal slot). Comparison digests zero these bytes.
    std::vector<std::uint8_t> undefinedMask;
    RetailBatchBox bounds;             // CBatchBuffer +0x100 (setBoundingBox by updateBoundingBox)
    std::uint32_t vertexCount() const { return stride ? std::uint32_t(vertices.size() / stride) : 0; }
};

struct RetailBatchSegment {
    std::uint16_t vertexStart = 0, vertexEnd = 0;
    std::uint32_t indexStart = 0, indexEnd = 0;
    std::optional<std::uint32_t> dynamicSource;  // +0xc (index into the draw stream)
    RetailBatchBox bounds;                       // *(+0x10)
    std::uint32_t lastVisibleTick = 0;           // +0x14
    bool enabled = true;                         // +0x18
    std::uint32_t sourceDraw = 0;                // host: draw-stream index that produced it
};

struct RetailBatch {
    RetailBatchBuffer buffer;
    std::vector<std::uint16_t> retainedIndices;  // SBatch+4 copy (retain = true)
    std::uint16_t firstSegment = 0, endSegment = 0, staticSegments = 0;
    RetailBatchBox staticBounds;
    std::uint32_t originalIndex = 0;             // position before CBatchMeshBase::sort
};

// One registerNodeForRendering call from REGISTER, and the driver work of the
// matching render(data) call: one setTransform(world = node absolute) then, per
// batch with visible segments, setMaterial(buffer material) + drawMeshBuffer(buffer)
// whose index list is the concatenation of the visible segments' retained ranges.
struct RetailBatchDraw {
    std::uint32_t batch = 0;
    std::vector<std::uint16_t> indices;
    bool rebuilt = false;                        // updateIndices ran this frame
};
struct RetailBatchRegistration {
    bool opaqueGroup = false;                    // data NULL, material NULL (batches [0, opaque))
    std::uint32_t batch = 0;                     // data = batch+1, material = buffer material
    std::uint32_t pass = 3;                      // ESNRP pass argument
    std::vector<RetailBatchDraw> draws;          // what render(data) submits
};
struct RetailBatchFrame {
    bool nodeCulled = false;                     // smgr->isCulled(grid node)
    std::array<std::uint32_t, 2> rangeMin{}, rangeMax{};
    std::vector<std::uint32_t> testedCells, passedCells; // cell index x*dimY+y
    std::vector<std::vector<std::uint32_t>> visibleSegments; // per batch, ADD order
    std::vector<RetailBatchRegistration> registrations;
};

// OG-381: what CBatchGridSceneNode<SBoundedSegment>::OnRegisterSceneNode 0x2da2e1 calls outside the node: its own
// ISceneNode words and its SceneManager (+0x118, the game's CCustomSceneManager: vtable 0x4a71d0, address point
// +0x10).
class RetailBatchGridSceneHost {
  public:
    virtual ~RetailBatchGridSceneHost() = default;
    virtual bool isVisible() = 0;        // vt+0x48 ISceneNode::isVisible 0x272881 (+0x12c) (0x2da2fa)
    virtual bool isCullingEnabled() = 0; // SceneManager vt+0xd4 CSceneManager::isCullingEnabled 0x2178bd (0x2da33e)
    virtual bool isCulled() = 0;         // SceneManager vt+0x174 CSceneManager::isCulled(this) 0x219d2d (0x2da350)
    virtual void disableCulling() = 0;   // SceneManager vt+0xd0 0x2178b1 (0x2da384)
    virtual void enableCulling() = 0;    // SceneManager vt+0xcc 0x2178a5 (0x2da436)
    // SceneManager vt+0xac getActiveCamera, then the camera's vt+0x150 getViewFrustum (0x2da392..0x2da398).
    virtual const RetailVisibilityFrustum& viewFrustum() = 0;
    virtual std::uint32_t tickCount() = 0; // irr::os::Timer::TickCount 0x4b6154 (GOT slot 0x4b4610)
    // SceneManager vt+0xbc registerNodeForRendering(this, material, (void*)data, pass) (0x2da45c, 0x2d6d42).
    virtual void registerNodeForRendering(RetailBatchMaterial* material, std::uint32_t data, std::int32_t pass) = 0;
};

class RetailBatchGrid {
  public:
    // compileBatch with a fresh CBatchMesh(true) + CBatchGridSceneNode({16,16}, 2, -1, mesh):
    // driver beginCompile(0x500000, 0xa0000), the draw stream in drawAll order, endCompile,
    // sort, updateBoundingBox, segment boxes, grid extents/build, quantizeComponents(false,false).
    explicit RetailBatchGrid(const std::vector<RetailBatchCompileDraw>& stream,
                             std::vector<std::uint32_t> textureFlags = {});

    const std::vector<RetailBatch>& batches() const { return batchList; }
    const std::vector<RetailBatchSegment>& segments() const { return segmentList; }
    std::uint32_t opaqueBatchCount() const { return opaque; }        // node+0x158
    std::uint32_t maxIndexCount() const { return maxIndices; }       // node+0x154
    const RetailBatchBox& bounds() const { return meshBounds; }      // mesh+0x3c
    std::array<std::uint32_t, 2> dimensions() const { return {dimX, dimY}; }
    std::array<float, 2> origin() const { return gridOrigin; }
    std::array<float, 2> extent() const { return gridExtent; }
    // cells[x * dimY + y]: SegmentId {batch, local segment} in build push order.
    const std::vector<std::vector<std::array<std::uint32_t, 2>>>& cells() const { return cellList; }
    // drawMeshBuffer calls that drawVertexPrimitiveList rejected (not batchable: dropped).
    const std::vector<std::uint32_t>& droppedDraws() const { return dropped; }
    // getRange (exposed for comparison).
    void range(const RetailBatchBox&, std::array<std::uint32_t, 2>& lo, std::array<std::uint32_t, 2>& hi) const;

    // One CCustomSceneManager::OnRegisterSceneNode batch-grid visit plus the render
    // calls of its registrations, for a caller without a scene manager (the switch-off CityRender and the
    // OG-137 fixtures). `tick` is os::Timer::TickCount for the frame; it must
    // differ between frames for segments to be re-added (original Tick semantics).
    // cullingEnabled = smgr culling byte; nodeVisible = grid node visibility (+0x3e8 byte).
    // With culling enabled this is onRegisterSceneNode below over a host whose isCulled is EAC_FRUSTUM_BOX on the
    // mesh box (SViewFrustum::intersects) and whose registrations are collected, then renderBatches per registration.
    const RetailBatchFrame& frame(const RetailVisibilityFrustum&, std::uint32_t tick,
                                  bool cullingEnabled = true, bool nodeVisible = true);

    // OG-381: CBatchGridSceneNode<SBoundedSegment>::OnRegisterSceneNode 0x2da2e1 alone, against a scene manager:
    //   isVisible (0x2da2fa) and the cell array (+0x19c) set, else return;
    //   every record count = 0 (getMeshBufferCount, 0x2da31c);
    //   culling disabled: CBatchSceneNode::OnRegisterSceneNode 0x2d95cd (0x2da374), which throws here (the session's
    //     drawAll always runs with culling enabled: load step 4 re-enables it, and this function restores it);
    //   isCulled(this): ISceneNode::OnRegisterSceneNode 0x272870 (`bx lr`), return;
    //   disableCulling; the active camera's ViewArea; getRange of its box 0x2d8f11; mode 2 (the +0x150 jump table):
    //     addVisibleCells<SFrustumBoxIntersector> 0x2da021 / addVisibleSegment 0x2da261;
    //   opaque-group byte (+0x15c, set for compileBatch's node): the opaque records' tick and dirty bit, one
    //     registerNodeForRendering(this, NULL, NULL, 3) when any opaque segment is visible (0x2da45c);
    //   registerBatches 0x2d6ccd(opaque, count): per visible transparent batch, registerNodeForRendering(this,
    //     getMeshBuffer(b)->getMaterial(), b + 1, 3), then its tick and dirty bit;
    //   enableCulling.
    // lastFrame() holds what it selected and registered (no draws: those are renderBatches').
    void onRegisterSceneNode(RetailBatchGridSceneHost& host);
    // IBatchSceneNode::render 0x2b7975's batch part: data != 0 renderBatch 0x2b7825(data - 1), else every opaque batch
    // in order. Each batch with visible segments yields one draw (setMaterial(buffer material) + drawMeshBuffer); the
    // index list is rebuilt from the retained copy (updateIndices 0x2b73b1) only when its record is dirty. A batch
    // without visible segments stores previous = 0 and draws nothing.
    std::vector<RetailBatchDraw> renderBatches(std::optional<std::uint32_t> data);
    const RetailBatchFrame& lastFrame() const { return current; }
    // The SMaterial getMeshBuffer(b)->getMaterial() returns (registerBatches' material pointer and renderBatch's
    // setMaterial). SMaterial::operator< / matches update its hash words, as the original's do.
    RetailBatchMaterial& bufferMaterial(std::uint32_t batch) { return batchList.at(batch).buffer.material; }

  private:
    struct Record { std::uint32_t count = 0, previous = 0, tick = 0; bool dirty = true; std::uint32_t offset = 0; };
    std::vector<RetailBatch> batchList;
    std::vector<RetailBatchSegment> segmentList;
    std::vector<Record> records;
    std::vector<std::uint32_t> words;
    std::vector<std::vector<std::uint16_t>> drawnIndices; // per batch buffer index list (persists)
    std::uint32_t opaque = 0, maxIndices = 0;
    RetailBatchBox meshBounds;
    std::uint32_t dimX = 16, dimY = 16, axis0 = 0, axis1 = 1, axis2 = 2;
    std::array<float, 2> gridOrigin{}, gridExtent{};
    std::vector<std::vector<std::array<std::uint32_t, 2>>> cellList;
    std::vector<std::uint32_t> dropped;
    RetailBatchFrame current;
    void add(std::uint32_t batch, std::uint32_t segment, std::uint32_t tick);
    bool addTested(std::uint32_t batch, std::uint32_t segment, std::uint32_t tick, const RetailVisibilityFrustum&);
    // getRange of the frustum box, makeFrustumLocal and the cell / segment intersectors (culling enabled, mode 2).
    void addVisibleCells(const RetailVisibilityFrustum& f, std::uint32_t tick);
};

// SViewFrustum::intersects (bbox pre-test then the 6-plane P test) and the plane test alone.
bool retailBatchFrustumIntersects(const RetailVisibilityFrustum&, const RetailBatchBox&);
bool retailBatchFrustumPlanes(const std::array<std::array<float, 4>, 6>& planes, const RetailBatchBox&);
// OG-381: SViewFrustum::intersects3 0x219cc1 (CSceneManager::isCulled's EAC 8 test): the same box pre-test, then
// intersectsWithoutBoxTest3 0x2174d1: the P test on planes 2, 3 and 0 only (VF_LEFT, VF_RIGHT, VF_FAR; +0x2c, +0x3c,
// +0xc), in that order.
bool retailBatchFrustumIntersects3(const RetailVisibilityFrustum&, const RetailBatchBox&);

// FNV-1a 64 over the raw vertex bytes. Undefined bytes (undefinedMask) hold the values a
// zero-initialised dynamic buffer/allocation would hold: stale bytes of earlier batches in
// the reused dynamic buffer, zero in fresh quantize allocations.
std::uint64_t retailBatchVertexDigest(const RetailBatchBuffer&);
std::uint64_t retailBatchIndexDigest(const std::vector<std::uint16_t>&);
// FNV-1a 64 of one frame's culling result and registrations (node culled, cell range,
// passed cells, per-batch visible segments in ADD order, every registration and the
// batch, index count and index digest of each draw it submits). OG-137's frame fixtures
// and OG-138's production draw-list digest use this function.
std::uint64_t retailBatchFrameDigest(const RetailBatchFrame&);

// ---------------------------------------------------------------------------
// OG-144: CSceneManager::drawAll render-list sorts. CCustomSceneManager::drawAll
// (0x2d87a9) heapsorts its solid list (SDefaultNodeEntry, 0x29f32d) and its transparent
// list (STransparentNodeEntry, 0x29f149) only when sWindowWidth > 800 (sWindowWidth is the
// GL surface width that nativeInit/nativeResize store); otherwise both lists keep
// registration order. Both sorts run once per drawAll (bytes +0x1bd / +0x1d1).
constexpr std::int32_t retailDrawAllSortMinimumWidth = 800;     // sorts when width > 800
bool retailDrawAllSorts(std::int32_t windowWidth);
// SMaterial::operator!= 0x20e969 and operator< 0x29ef81 (both run updateHashValue on both
// operands first, as the const originals do). Texture identities stand in for ITexture*.
bool retailBatchMaterialNotEqual(RetailBatchMaterial& a, RetailBatchMaterial& b);
bool retailBatchMaterialLess(RetailBatchMaterial& a, RetailBatchMaterial& b);
// STransparentNodeEntry: ctor 0x217331 and operator< 0x29f005.
struct RetailTransparentEntry {
    std::uint32_t id = 0;                    // host identity (node/data)
    float distance = 0;                      // +0x08
    std::int32_t layer = 0;                  // +0x0c getRenderingLayer
    RetailBatchMaterial* material = nullptr; // +0x10
};
// ((dx*dx + dy*dy) + dz*dz) + getCameraOffset(), d = absolute translation - camera position.
float retailTransparentDistance(const RetailBatchVector& nodePosition, const RetailBatchVector& cameraPosition,
                                float cameraOffset);
bool retailTransparentEntryLess(const RetailTransparentEntry& a, const RetailTransparentEntry& b);
// SDefaultNodeEntry {node, data, material} and operator< 0x29f205: materials (when both are
// set and differ) by SMaterial::operator<, else node->getRenderVertexCount(data).
struct RetailSolidEntry {
    std::uint32_t id = 0;
    std::int32_t renderVertexCount = 0;      // CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd
    RetailBatchMaterial* material = nullptr;
};
bool retailSolidEntryLess(const RetailSolidEntry& a, const RetailSolidEntry& b);
// irr::core::heapsort / heapsink (0x29f149 / 0x29f085 and 0x29f32d / 0x29f26d): not stable.
// The template is the one algorithm both instantiations share (heapsink over a 1-based virtual
// array); `less` is the element's operator<. OG-343's scene manager sorts its lists with it.
template <class T, class Less> void retailIrrHeapsort(std::vector<T>& v, Less less) {
    const auto heapsink = [&less](T* array, int element, int max) {
        while ((element << 1) < max) {
            int j = element << 1;
            if (j + 1 < max && less(array[j], array[j + 1])) j = j + 1;
            if (less(array[element], array[j])) {
                std::swap(array[j], array[element]);
                element = j;
            } else {
                return;
            }
        }
    };
    const int size = static_cast<int>(v.size());
    if (size - 1 < 0) return;
    T* virtualArray = v.data() - 1;
    const int virtualSize = size + 2;
    for (int i = (size - 1) / 2; i >= 0; --i) heapsink(virtualArray, i + 1, virtualSize - 1);
    for (int i = size - 1; i >= 0; --i) {
        std::swap(v[0], v[i]);
        heapsink(virtualArray, 1, i + 1);
    }
}
void retailHeapsort(std::vector<RetailTransparentEntry>&);
void retailHeapsort(std::vector<RetailSolidEntry>&);

// ---------------------------------------------------------------------------
// The compile draw stream of the decoded city (BATCH_GRID.md). OG-144 compared it with the
// original load-step-4 traversal (collectAllNodes, the compile drawAll and every node's own
// getType/OnRegisterSceneNode/render) executed over real scene-graph objects that the
// original factories built from the retail resources:
// - collectAllNodes skips getType 'emty'. CColladaMeshSceneNode::getType returns 'emty' when
//   the mesh's database path contains a render() filter string, so those nodes are never
//   collected or registered (the world graph already types them 'emty').
// - OnRegisterSceneNode tests ISceneNode+0x12c, the hierarchical visibility. Every billboard
//   root is hidden at compile time (CustomBillboardSceneNode ctor setParent(NULL), AddXRef,
//   BuildRootNodes), so no node of a billboard subtree is compiled; those subtrees stay
//   attached and are drawn per frame through the visibility pass.
// - CMaterial::get 0x2a2625 changes no word: its effect library image (+0x18) is always NULL
//   with the supplied data, so it returns at 0x2a2630 (OG-585). Layer 0 and SMaterial dirty bit 1
//   (+0x58 |= 2) of a textured material come from prepareMaterial's SMaterial::setTexture(0,
//   SImage+0x10) over the ctor's NULL word (0x2a0984 / 0x2a0d26; bit 1 at 0x21d7fe only when the
//   word changes, so a NULL image sets none).
// - Absent vertex components keep the CColladaMeshBuffer types (texcoord 1: 6, colour: 1);
//   the second texcoord set has a zero scale/bias.
// - windowWidth > 800 applies the drawAll heapsorts (camera position (0,0,0): no camera
//   exists at load step 4) before the solid then transparent render order.
struct RetailBatchCityStream {
    std::vector<RetailBatchCompileDraw> draws;
    std::vector<std::string> nodeNames;          // per draw.node
    std::vector<std::uint32_t> nodeGraph;        // OG-144: world-graph index per draw.node
    std::vector<std::string> textures;           // id-1 -> image name
    // OG-583: the names the compile bound whose getTexture was NULL at their BRES load (cityBresTextureLoaded false),
    // in first-use order: their SMaterial words are NULL (0) and they take no slot in `textures`.
    std::vector<std::string> nullTextures;
    std::uint32_t filteredNodes = 0;             // mesh buffers of 'emty' (database-path filtered) nodes
    // World-graph index of every CColladaMeshSceneNode the compile drawAll registered, in
    // first registration order. drawAll detaches and releases each of them after rendering
    // it (the registration grab, the drop loop and CleanParents; OG-144 executed this), so
    // the host stops drawing them.
    std::vector<std::uint32_t> registeredNodes;
    // Mesh nodes that collectAllNodes skipped ('emty' type: database-path filter). They stay
    // attached and render() never draws them.
    std::vector<std::uint32_t> filteredGraphNodes;
    // Mesh nodes inside billboard subtrees: not compiled, drawn per frame (BILLBOARD.md).
    std::vector<std::uint32_t> billboardMeshNodes;
    struct Assumptions {
        std::uint32_t materialFromCityMaterial = 0;  // SMaterial words derived from CityMaterial
        std::uint32_t textureMatrices = 0;           // non-identity texture transforms supplied
        std::uint32_t textureIdentityOrder = 0;      // sorted compile: texture ids stand in for ITexture*
    } assumptions;
};
// OG-237: GS3DStuff::loadCityPart 0x2df1f5 ends each city part, after AddXRef, with
// GS3DStuff::SetMaterialFlag(node, 2, true), (4, true), (16, true) (0x2df262..0x2df27c);
// SetMaterialFlag 0x2dc0ed recurses into every child, so every material of the part (district
// meshes, AddXRef libraries, billboard meshes) receives the three SMaterial::setFlag calls, in
// that order. Flag 16 is GL_FOG (FOG.md). retailBatchCityStream applies it to each compile draw's
// material; the billboard mesh surfaces CityStaticBatches resolves take it from here too.
void retailLoadCityPartMaterialFlags(RetailMaterialState&);
// OG-399: the one SMaterial word image of a city CColladaMeshSceneNode's CMaterial (CMaterial::get 0x2a2625 once the
// load's material passes ran): the decoded CityMaterial (resolveCityMaterial of the node's mesh buffer: prepareMaterial
// 0x2a2cb1 binds one CMaterial per mesh buffer, mesh vt+0 at 0x2a2d26, by the buffer's library material UID), with
// loadCityPart's SetMaterialFlag 2 / 4 / 16, SetMaterialTypeCondition 0x2dc41d's type (dirty bit 0 when it changes),
// the layer textures as identities from `texture` (dirty bit 1 for a textured layer 0: prepareMaterial's
// setTexture(0, SImage+0x10) over the ctor's NULL, 0x21d7fe; CMaterial::get changes nothing, OG-585) and the
// non-identity texture matrices (`textureMatrices` counts them when not NULL). The compile's draws
// (retailBatchCityStream) and the session's city mesh registrations (world_host_boundary.cpp) both use it.
RetailBatchMaterial retailCityMeshMaterialWords(const CityMaterial&,
                                                const std::function<std::uint32_t(const std::string&)>& texture,
                                                std::uint32_t* textureMatrices = nullptr);
// OG-399: the texture identity standing for an ITexture* (BATCH_GRID.md: SMaterial::operator< compares the pointers):
// the compile stream's 0x0A000000 + 0x40 * k for its texture k, and the same numbering continued past the stream's
// table for a texture the compile never bound (`extension`, the caller's table, grows in first-use order).
std::uint32_t retailBatchCityTextureIdentity(const RetailBatchCityStream&, std::vector<std::string>& extension,
                                             const std::string& name);
// OG-535: OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1 (DIAGNOSTIC ONLY, unset in every normal run) restores OG-515's
// texture numbering: every name has an identity whether or not it opens (RetailTextureIdentities, world_host_boundary.h,
// and, since OG-583, the compile stream's table), no load order, and the sun glow's raw driver words (HUD.md "OG-535").
// OG-583 moved it here from world_host_boundary.h so the compile stream reads the same switch.
inline bool retailOg535FirstSortIdentities() {
    static const bool on = [] {
        char *value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES") != 0 || !value)
            return false;
        const bool set = std::string(value) == "1";
        std::free(value);
        return set;
    }();
    return on;
}
// OG-583: the compile stream's texture identity for `name`, the ITexture* its SMaterial holds when the load step 4
// compile renders it. CResFileManager::updateExternalResources 0x2adb90 got that pointer from getTexture when the
// image's BRES loaded and stored it in the image record, NULL included (0x2adc6e); prepareMaterial's
// SMaterial::setTexture(0, SImage+0x10) (0x2a0984 / 0x2a0d26) puts that pointer in layer 0, and for NULL over the
// ctor's NULL word it is a no-op (0x21d7fa / 0x21d7fc), so a NULL texture stays NULL (no dirty bit 1). CMaterial::get
// 0x2a2625 copies nothing: the effect +0x18 is always NULL with the supplied data (returns at 0x2a2630). getTexture
// 0x2b8665 adds nothing for a NULL result (0x2b8766 no file, 0x2b8758 no image), so a NULL texture takes no
// ITexture. `loaded` is that getTexture result (cityBresTextureLoaded): false gives 0 and the name joins
// stream.nullTextures; otherwise the name keeps or takes the next slot of stream.textures
// (0x0A000000 + 0x40 * k, OG-144's first-use stand-in for the pointer order). std::nullopt (no BRES load named the
// image: a CityAssets built in memory) is numbered, as before OG-583: no getTexture result exists to apply. Under
// retailOg535FirstSortIdentities every name is numbered.
std::uint32_t retailBatchCompileTextureIdentity(RetailBatchCityStream& stream, const std::string& name,
                                                const std::function<std::optional<bool>(const std::string&)>& loaded);

// windowWidth is sWindowWidth at load step 4 (the GL surface width; OG-508: retail_device_screen.h, 854 at the
// default).
RetailBatchCityStream retailBatchCityStream(const CityAssets&, const RetailVisibilityWorld&, std::int32_t windowWidth);
