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

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct CityAssets;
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
    // calls of its registrations. `tick` is os::Timer::TickCount for the frame; it must
    // differ between frames for segments to be re-added (original Tick semantics).
    // cullingEnabled = smgr culling byte; nodeVisible = grid node visibility (+0x3e8 byte).
    const RetailBatchFrame& frame(const RetailVisibilityFrustum&, std::uint32_t tick,
                                  bool cullingEnabled = true, bool nodeVisible = true);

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
    void registerAll(std::uint32_t tick);
    std::vector<RetailBatchDraw> render(std::optional<std::uint32_t> data);
};

// SViewFrustum::intersects (bbox pre-test then the 6-plane P test) and the plane test alone.
bool retailBatchFrustumIntersects(const RetailVisibilityFrustum&, const RetailBatchBox&);
bool retailBatchFrustumPlanes(const std::array<std::array<float, 4>, 6>& planes, const RetailBatchBox&);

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
// Reconstruction (not original execution) of the compile draw stream from the
// decoded city: collectAllNodes preorder of the reconstructed world graph, per
// CColladaMeshSceneNode buffer pass 4 (solid) or 6 (transparent), solid entries then
// transparent entries in registration order, render() name filter, raw BDAE vertex
// component arrays and the SMaterial built from CityMaterial. BATCH_GRID.md lists
// each rule and the parts that remain assumptions (reported in `assumptions`).
struct RetailBatchCityStream {
    std::vector<RetailBatchCompileDraw> draws;
    std::vector<std::string> nodeNames;          // per draw.node
    std::vector<std::string> textures;           // id-1 -> image name
    std::uint32_t filteredNodes = 0;             // render() strstr filter (registered, not drawn)
    // OG-138: world-graph index of every CColladaMeshSceneNode the compile drawAll
    // registered (drawn or name-filtered), first registration order. drawAll detaches
    // these nodes after compiling (CleanParents), so the host stops drawing them.
    std::vector<std::uint32_t> registeredNodes;
    std::vector<std::uint32_t> filteredGraphNodes; // registered nodes whose name the filter rejects
    struct Assumptions {
        std::uint32_t materialFromCityMaterial = 0;  // SMaterial words derived from CityMaterial
        std::uint32_t textureMatrices = 0;           // non-identity texture transforms supplied
    } assumptions;
};
RetailBatchCityStream retailBatchCityStream(const CityAssets&, const RetailVisibilityWorld&);
