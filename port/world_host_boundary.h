#pragma once

// OG-191 (cluster K02, HOST_INVENTORY.md): the production RetailSessionBoundary and the
// BulletTraceManager's RetailBulletTraceHost. RetailWorldSession owns one RetailWorldSessionBoundary
// and hands it to its RetailSessionHost. Every method runs on a native owner, ported from the
// original (WORLD_LOAD.md "Production session boundary (OG-191, cluster K02)"):
//
//   texture                CTextureManager::getTexture 0x2b8665 (CNullDriver::getTexture 0x2bf629
//                          forwards to it) on the application's RetailVideoDriverTextures
//   sunPosition            step 4's city->getSceneNodeFromUID("sun_dummy-node")->getPosition()
//                          over the session's decoded city parts
//   attachSkyBox           root addChild, setRotation(quaternion::set(-pi/2, 0, 0)), drop
//   addSunGlowBillboard    smgr->addBillboardSceneNode(NULL, ...) (a root child)
//   attachSunGlow          the active camera's addChild (the glow leaves the root)
//   createTrailMesh        Trail::CreateMeshSceneNode 0x348cfd's scene-node statements
//   applyFog               CCommonGLDriver::setFog 0x2c54d1 (CNullDriver::setFog 0x2bf7a5, then the GL
//                          fog calls) on the application's RetailVideoDriverFog
//   applyOrientation       CCommonGLDriver::setOrientation3D 0x2c4625 / setOrthoOrientation 0x2c460d
//   playerContext          PlayerTest::GetPlayer 0x300dc9 (PlayerTest::s_player) +428: the session's
//                          context word, only once step 9 built the Player
//   createBulletImpacts    BulletTraceManager() 0x2f0f89: the SMaterial and the eight
//                          CColladaDatabase::constructScene("./beretta_flash.bdae", true, &DefaultFactory)
//                          0x297e45 scenes (with constructScene(bool) 0x297d8d's animator), setVisible(false),
//                          root addChild
//   bulletTraceHost        the impact scenes, lrand48, render (the driver calls are recorded for the
//                          renderer: RetailBulletTraceDraw)
//   attachBulletManager    root addChild(manager), drop
//   bulletManagerSceneNode the manager's own ISceneNode side (RetailBulletTraceSceneNode, OG-338):
//                          the +0x120 AutomaticCulling word the ISceneNode ctor 0x274215 stores (1,
//                          EAC_BOX; BulletTraceManager() 0x2f0f89 keeps it), and the scene manager's
//                          registerNodeForRendering (OG-343): CCustomSceneManager 0x2d7b99 ->
//                          CSceneManager 0x2196fd on sceneManager(), the native RetailSceneManager
//                          (retail_scene_manager.h), whose drawAll 0x2d87a9 renders the entry
//                          through BulletTraceManager::render 0x2f09c5 (bulletManagerRenderNode)
//   sceneManager           the scene manager's render lists, isCulled and drawAll; its active camera
//                          is the CameraManager node (addCameraSceneNode makes it active). OG-377: its
//                          OnRegisterSceneNode 0x256fbd stores the ViewArea (cameraViewFrustum) and
//                          registers ESNRP_CAMERA; its render 0x256324 sets the driver's PROJECTION
//                          and VIEW transforms (driver().transforms)
//
//   root children          OG-366: every root child above (and the step-3 city node, the step-4 city lights, the
//                          step-5 camera) is a RetailSceneRootChild in RetailActorGraph's root Children list, the
//                          root's one ordered list (updateScene's walk, collectAllNodes, OnRegisterSceneNode)
//
// The other clusters' callees are constructor dependencies (RetailWorldSessionOwners):
//   scriptGameWorld  K28 RetailScriptGameWorld (ScriptManager::loadGame / resetGame callees)
//   missionHost      K30 RetailMissionHost (Mission::idle callees)
//   wantedWorld      K32 RetailWantedHost (WantedLevelManager's meter / tutorial / achievement callees)
//
// decodePreloadSound (SoundManager::_getSoundData 0x352f4d) throws: its CSoundDataPool / CSoundDecoderMSWAV
// owners are not ported, and the retail Res.array has no 0x100000 (mem_) entry, so allocBuffers never
// calls it (AUDIO.md).
//
// OG-151: vulkan.cpp CityRender::sky / skyTextureState / sunGlow / sunAnchor duplicate the state this
// boundary and RetailSessionHost own; the renderer reads skyBoxNode(), sunGlowNode(), trailMeshes(),
// the driver state and takeBulletTraceDraws() instead.

#include "game_assets.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_billboard.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_deformation.h"
#include "retail_mission_lifecycle.h"
#include "retail_particles.h"
#include "retail_random48.h"
#include "retail_scene.h"
#include "retail_scene_manager.h"
#include "retail_script_vm.h"
#include "retail_session.h"
#include "retail_sky.h"
#include "retail_trail.h"
#include "retail_virtual_timer.h"
#include "retail_visibility.h"
#include "retail_wanted.h"
#include "retail_weapon_effects.h"
#include "texture.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class FileSystemBase;
class RetailPlayerObject;
class RetailWorldVisibilityHost;

// ---------------------------------------------------------------- the video driver's textures
// CTextureManager (CNullDriver +8). getTexture(name) 0x2b8665: fileSystem->getAbsolutePath(name)
// (vt+0x20), findTexture 0x2b852d of that name; when absent, createAndOpenFile (vt+0); no file logs
// "Could not open file of texture" and returns NULL; otherwise loadTextureFromFile(file, name, false)
// (vt+0, 0x2b7d31), the file's drop, and addTexture 0x2b8279 + drop of a loaded texture. Natively the
// name is the one the resource file system opens (retailOpenPath: one leading "./" removed), the
// texture is the decoded readTexture Image, and its identity (the ITexture pointer) is its index + 1.
// OG-535: a stream readTexture rejects is NULL ("Could not load texture <name>: <decoder message>" on stderr), as
// getTexture 0x2b8758; a loaded name joins the process's texture load order (recordCityTextureLoad), so the session's
// SMaterial words for it come from RetailTextureIdentities like every other texture's.
// Application lifetime (the video driver); the session borrows it.
class RetailVideoDriverTextures {
  public:
    explicit RetailVideoDriverTextures(FileSystemBase &files) : files(files) {}
    RetailVideoDriverTextures(const RetailVideoDriverTextures &) = delete;
    RetailVideoDriverTextures &operator=(const RetailVideoDriverTextures &) = delete;

    std::uint64_t getTexture(const char *path); // 0 = NULL
    struct Texture {
        std::string name; // the absolute (opened) name findTexture compares
        Image image;
    };
    // CNullDriver::removeTexture 0x2c071d (IVideoDriver vt+0x7c) = CTextureManager::removeTexture
    // 0x2b7ee9 on +8: NULL or a texture not in the manager's array returns; otherwise the manager's
    // reference is dropped (IReferenceCounted::drop: the manager holds the only one natively, so the
    // texture is released) and the entry erased, so a later getTexture of its name loads it anew.
    // Identities are never reused: a removed identity reads NULL.
    void removeTexture(std::uint64_t identity);
    // NULL for 0, an identity this driver never returned, or a removed one.
    const Texture *texture(std::uint64_t identity) const;
    std::size_t size() const { return loaded.size(); }

  private:
    FileSystemBase &files;
    std::vector<std::unique_ptr<Texture>> loaded;
    std::map<std::string, std::uint64_t> byName;
};

// ---------------------------------------------------------------- the session's texture identities
// OG-535: the one owner of the session's texture identities, the words every SMaterial texture layer holds in the
// session (city mesh registrations, actor CMaterials, the sun glow's billboard, setTexture stores). The original's
// words are ITexture pointers: CTextureManager::getTexture 0x2b8665 runs findTexture 0x2b852d (one ITexture per name);
// for a new name it opens the file (no file: "Could not open file of texture", NULL, nothing added),
// loadTextureFromFile 0x2b7d31 decodes it (no image: "Could not load texture", NULL, nothing added) and addTexture
// 0x2b8279 keeps it. CResFileManager::updateExternalResources 0x2adb90 runs it for a BRES's whole image table, in record
// order, when the BRES loads (getFileDir(bres) + "/" + name through driver vt+0x58, then name through vt+0x54).
// SMaterial::operator< 0x29ef81 / updateHashValue compare and hash those pointers.
//
// The pointer values are heap addresses the port cannot reproduce; the stand-in is retailBatchCityTextureIdentity's
// numbering (0x0A000000 + 0x40 * k): the compile stream's table first (OG-144's stand-in, BATCH_GRID.md: the load step 4
// compile's own first-use order), then every other name in the order the process loaded it (cityTextureLoads: the BRES
// image tables at their loads, the video driver's getTexture loads), numbered when this owner first reads the load
// order after a load. A name whose file does not open or decode (loadCityBresTexture's rule over the image's owning BRES,
// as the renderer loads it) is NULL. A name nothing loaded through cityTextureLoads (a resource built in memory) is
// numbered when it is first asked for, its resource's whole image table first (numberImageTable).
//
// OG-583: the compile stream's table applies the same NULL rule (retailBatchCompileTextureIdentity): a compile name
// whose BRES load got NULL (cityBresTextureLoaded false) takes no slot and is in the stream's nullTextures, which
// bindCompileStream takes as NULL names. A BRES image's open-or-decode result is the one its first BRES load recorded
// (cityBresTextureLoaded); loadCityBresTexture runs only for a name no BRES load named.
//
// Port gap (documented): the names are the image names, not the absolute paths findTexture compares (as the renderer's
// texture map).
//
// OG-535: OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1 (DIAGNOSTIC ONLY, unset in every normal run) restores OG-515's
// numbering (firstSort()): the load order is not read (a resource's image table is numbered when its first material
// reaches a sort, a name when it is first asked for), every name has an identity whether or not it opens, and the sun
// glow's billboard words are the raw video driver identities. It exists to show what OG-535 moves (HUD.md "OG-535").
// retailOg535FirstSortIdentities reads it (retail_batch_grid.h since OG-583, so the compile stream reads it too).

class RetailTextureIdentities {
  public:
    RetailTextureIdentities(FileSystemBase &files, const RetailVideoDriverTextures &driver);
    RetailTextureIdentities(const RetailTextureIdentities &) = delete;
    RetailTextureIdentities &operator=(const RetailTextureIdentities &) = delete;

    // Load step 4: the compile stream whose table comes first. The stream outlives this owner (the session's).
    void bindCompileStream(const RetailBatchCityStream &stream);
    bool bound() const { return stream != nullptr; }
    // The identity of `name` (0 for the empty name or a texture that does not open or decode).
    std::uint32_t texture(const std::string &name);
    // The identity of a video driver texture (RetailVideoDriverTextures identity; 0 is NULL): its record's name's.
    std::uint32_t driverTexture(std::uint64_t identity);
    // The identity of a setTexture store (a RetailVideoDriverTextures::Texture record, as RetailVehicleHost::texture
    // returns it; NULL is 0). A word that is not a driver record throws.
    std::uint32_t storedTexture(const void *word);
    // updateExternalResources 0x2adb90 over a resource the load order has not numbered: its image table in record order
    // (once per resource; the resource is held so an address is never reused).
    void numberImageTable(const std::shared_ptr<const RetailActorSceneSource> &source);
    // The names past the compile stream's table, by identity (0x0A000000 + 0x40 * (stream size + i) is name i).
    const std::vector<std::string> &extensionNames() const { return extension; }
    // OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES (retailOg535FirstSortIdentities), read when the owner is made.
    bool firstSort() const { return firstSortNumbering; }

  private:
    FileSystemBase &files;
    const RetailVideoDriverTextures &driver;
    const bool firstSortNumbering = retailOg535FirstSortIdentities();
    const RetailBatchCityStream *stream = nullptr;
    std::vector<std::string> extension; // retailBatchCityTextureIdentity's extension
    std::set<std::string> nullNames;    // names whose file did not open or decode
    std::size_t loadsRead = 0;          // cityTextureLoads read so far
    std::map<const RetailActorSceneSource *, std::shared_ptr<const RetailActorSceneSource>> numberedSources;
    void readLoads();
    bool known(const std::string &name) const;
    std::uint32_t number(const std::string &name);
    bool opens(const std::string &name) const;
    const RetailBatchCityStream &compileStream() const;
};

// ---------------------------------------------------------------- the video driver's fog
// CCommonGLDriver::setFog 0x2c54d1. First CNullDriver::setFog 0x2bf7a5 stores the arguments (FogColor
// +0x110, FogType +0x114 (bool: linear), FogStart +0x104, FogEnd +0x108, FogDensity +0x10c, PixelFog
// +0x115, RangeFog +0x116). Then the GL calls: linear: glFogf(GL_FOG_MODE, GL_LINEAR), glFogf(
// GL_FOG_START, start), glFogf(GL_FOG_END, end); otherwise glFogf(GL_FOG_MODE, GL_EXP), glFogf(
// GL_FOG_DENSITY, density); glHint(GL_FOG_HINT, pixelFog ? GL_NICEST : GL_FASTEST); glFogfv(
// GL_FOG_COLOR, {byte0, byte1, byte2, byte3} * (1 / 255.f)) of the SColor word (GL reads byte 0 as red,
// SKY.md). rangeFog reaches no GL call. The GL values the call does not set keep the GL context's
// state (initially the OpenGL ES 1.1 defaults: GL_EXP, start 0, end 1, density 1, GL_DONT_CARE, 0000).
struct RetailVideoDriverFog {
    static constexpr std::uint32_t glExp = 0x800, glLinear = 0x2601;
    static constexpr std::uint32_t glDontCare = 0x1100, glFastest = 0x1101, glNicest = 0x1102;
    // ---- CNullDriver fields
    std::uint32_t color = 0xffffffffu; // CNullDriver ctor fields are not read by the port: set() writes all
    bool linear = false;
    float start = 0, end = 0, density = 0;
    bool pixelFog = false, rangeFog = false;
    bool set = false; // setFog ran at least once
    // ---- GL fog state after the calls
    std::uint32_t glMode = glExp;
    float glStart = 0, glEnd = 1, glDensity = 1;
    std::uint32_t glHint = glDontCare;
    std::array<float, 4> glColor{0, 0, 0, 0};

    void setFog(std::uint32_t color, bool linear, float start, float end, float density, bool pixelFog,
                bool rangeFog);
};

// CCommonGLDriver +0x4c0 (setOrientation3D 0x2c4625, vt+0x1a4) and +0x4bc (setOrthoOrientation
// 0x2c460d, vt+0x19c): plain stores. OG-382: the initial values are the driver ctor's. The CCommonGLDriver ctor
// COpenGLESDriver calls (C2 0x2ca884, `bl` at 0x2d0786) stores r10 = 0 (0x2ca926) to both: +0x4bc at 0x2ca9ec,
// +0x4c0 at 0x2ca9f2 (C1 0x2ca388 does the same at 0x2ca510 / 0x2ca516). Application::InitWin32's
// SetCurrentOrientation(0) then stores 0 again.
struct RetailVideoDriverOrientation {
    std::int32_t orientation3D = 0, ortho = 0;
};

// OG-377: CCommonGLDriver::setDepthRange 0x2c50d9 (vt+0x1c8): the driver's flush (vt+0x1d8, CCommonGLDriver::flush
// 0x2c5fa1: submit the +0x4d8 CBatchBuffer of batched draws, when it holds any), then glDepthRangef(zNear, zFar).
// The flush only orders earlier batched draws before the depth change; the native draw records keep submission
// order, so the GL depth range is the state kept here (OpenGL ES 1.1 initial value: 0, 1). `calls` counts them.
struct RetailVideoDriverDepthRange {
    float zNear = 0.f, zFar = 1.f;
    std::uint32_t calls = 0;
};

// OG-377: CNullDriver / CCommonGLDriver::setTransform 0x2c7688 (vt+0x3c) matrices, by E_TRANSFORMATION_STATE
// (ETS_VIEW 0, ETS_WORLD 1, ETS_PROJECTION 2): each call copies the CMatrix4 (memcpy 0x41: the 16 words and the
// definitelyIdentity byte) into the driver's matrix slot and marks the matrix dirty for the next draw. Unset until the
// first call (the CCommonGLDriver ctor's matrices are not read by any ported draw). `calls` lists the states in call
// order since the last sceneDrawAllHost().
struct RetailVideoDriverTransforms {
    static constexpr std::int32_t view = 0, world = 1, projection = 2;
    std::array<std::optional<RetailSceneMatrix>, 3> matrices;
    std::vector<std::int32_t> calls;
    void setTransform(std::int32_t state, const RetailSceneMatrix &matrix);
};

// OG-381: CCommonGLDriver +0x4d8, the driver's dynamic CBatchBuffer, and CCommonGLDriver::flush 0x2c5fa1 (vt+0x1d8)
// outside a compile (+0x544 NULL: endCompile 0x2c5391 clears it). flush returns at once when the buffer holds no
// indices (0x2c5fba vt+0x3c); otherwise it draws the buffer with option 0x80 cleared (0x2c6040..0x2c6096) and rewinds
// it. Only drawVertexPrimitiveList 0x2c90f5's batch branch (0x2c9144: option 0x80 set, fewer vertices than +0x4e0, a
// batchable primitive type, 16-bit indices) appends to it. The callers: setDepthRange 0x2c50d9 and setOption(0x80,
// false) 0x2c5a6c. `flushes` counts the calls; `heldIndices` is what the batch branch appended since the last
// flush. No ported draw takes the batch branch (the batch grid's render clears 0x80 first; BulletTraceManager::render's
// drawVertexPrimitiveList is recorded as a direct draw, OG-338), so nothing appends; a flush over appended indices
// throws (the submission has no native consumer).
struct RetailVideoDriverDynamicBatch {
    std::uint32_t heldIndices = 0;
    std::uint32_t flushes = 0;
    void flush();
};

// OG-381: one IBatchSceneNode::renderBatch 0x2b7825 submission on the application's driver: setMaterial (vt+0x44,
// the batch buffer's SMaterial) and drawMeshBuffer (vt+0xe4, the batch's CBatchBuffer with the index list renderBatch
// left in it), under the world transform the node's render set (setTransform(ETS_WORLD, +0x24)) and with option 0x80
// cleared. `batch` indexes the session grid's batches(); `rebuilt` is updateIndices 0x2b73b1 having run.
struct RetailVideoDriverBatchDraw {
    std::uint32_t batch = 0;
    RetailBatchMaterial material;
    std::vector<std::uint16_t> indices;
    bool rebuilt = false;
};

// OG-391: one render's S3DVertex submission on the application's driver, recorded as the call's arguments: the world
// transform the render set before it (setTransform(ETS_WORLD, ...)), setMaterial (vt+0x44) with the node's SMaterial and
// drawVertexPrimitiveList (vt+0xa8, CCommonGLDriver 0x2c90f5) with EVT_STANDARD (0), EPT_TRIANGLES (6) and 16-bit
// indices (0), vertexStart 0. The driver's own branch (the 0x2c9144 CBatchBuffer append while option 0x80 is set, or
// the GL draw) is not run: these are driver records, like the batch grid's and the bullet traces'.
struct RetailVideoDriverVertexDraw {
    enum class Source : std::uint8_t {
        sunGlow, // CBillboardSceneNode::render 0x252759 (0x252ce0: 4 vertices, 2 primitives)
        skyBox,  // CustomSkyBoxSceneNode::render 0x2f9591 (0x2f96ba: 46 vertices, 28 primitives)
        // OG-431: BulletTraceManager::render 0x2f09c5 (0x2f0c44: 3 vertices and 1 primitive per active trace), made by
        // retailBulletTraceVertexDraw; never in the driver's vertex draw list (RetailBulletTraceDraw is).
        bulletTrace,
        // OG-651: a Trail's CMeshSceneNode::render 0x25a551 (drawMeshBuffer, vt+0xe4: the trail's 2N vertices and its
        // used indices), made by retailTrailVertexDraw.
        trail,
    };
    Source source = Source::sunGlow;
    RetailSceneMatrix world = retailSceneIdentity;
    RetailBillboardMaterial material;
    std::vector<RetailBillboardVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::uint32_t primitiveCount = 0;
};

// OG-397: one CColladaMeshSceneNode::render 0x2a2f5d submission on the application's driver (retailColladaMeshRender,
// the one owner), recorded as the calls' arguments: setTransform(ETS_WORLD, +0x24) (vt+0x3c, also in `transforms`),
// setMaterial (vt+0x44) with CMaterial::get(+0x160[data - 1]) and drawMeshBuffer (vt+0xe4) with getMeshBuffer(data - 1).
// CCommonGLDriver::drawMeshBuffer itself (its vertex / index stream submission) is not run: these are driver records,
// like the batch grid's and the OG-391 vertex draws.
struct RetailVideoDriverMeshDraw {
    enum class Source : std::uint8_t {
        cityMesh,  // a city graph mesh node (RetailWorldSessionBoundary::cityMeshRenderNode)
        actorMesh, // an actor scene's 'daem' node (retailActorSceneNodeRender)
        // OG-402: an actor scene's 'daes' skin node (CSkinnedMeshSceneNode::render 0x2b26c9, retailSkinnedMeshRender):
        // the same setTransform / setMaterial / drawMeshBuffer driver calls; the buffer is the skin's CMeshBufferProxy
        // (skinBuffer), world the identity unless skinning is disabled with no process buffers (+0x24 or +0x24 * bind).
        actorSkin,
        // OG-663: an actor scene's 'daep' node (collada::CParticleSystemSceneNode::render 0x2ab179): setTransform(
        // ETS_WORLD, identity), setMaterial(getMaterial(0)) and one drawVertexPrimitiveList (vt+0xa8, 0x2ab2a0) of the
        // vertices and indices below; no mesh buffer.
        actorParticles,
    };
    Source source = Source::cityMesh;
    std::uint32_t node = 0;                             // cityMesh: the K23 identity
    const RetailActorSceneNode *actor = nullptr;        // actorMesh: the node (borrowed)
    const CityMesh *mesh = nullptr;                     // the mesh whose buffer `buffer` is drawn (borrowed; particles: NULL)
    std::size_t buffer = 0;                             // data - 1
    RetailSceneMatrix world = retailSceneIdentity;      // the setTransform(ETS_WORLD) matrix
    const RetailBatchMaterial *material = nullptr;      // cityMesh: the CMaterial's SMaterial image (borrowed)
    const RetailActorMaterial *actorMaterial = nullptr; // actorMesh / actorSkin: the node's CMaterial (borrowed)
    // actorSkin: the drawn CMeshBufferProxy's current process streams at the call (retained storage; a persistent
    // buffer is rewritten by the next preparation, so the taker consumes it within the frame). `mesh` is its geometry.
    std::optional<RetailDeformationView> skinBuffer;
    // actorParticles: getRenderData's quads at the call (the render model's buffer is rewritten by the next render).
    std::vector<RetailParticleVertex> particleVertices;
    std::vector<std::uint16_t> particleIndices;
};

// OG-286b: the recorded driver calls in the order they were made, across the separate record lists, so that a frame
// consumer submits them in the original's order: a draw names its list (batchDraws, vertexDraws, meshDraws, or the
// boundary's bullet trace draws) and its index there since that list's last take; a setDepthRange (CCommonGLDriver::
// setDepthRange 0x2c50d9: the flush, then glDepthRangef) carries its values; CCameraSceneNode::render 0x256324's
// setTransform(ETS_PROJECTION) / setTransform(ETS_VIEW) (CCommonGLDriver::setTransform 0x2c7688) carry the matrix.
struct RetailVideoDriverCall {
    enum class Kind : std::uint8_t { batchDraw, vertexDraw, meshDraw, bulletTraceDraw, depthRange, projection, view };
    Kind kind = Kind::batchDraw;
    std::uint32_t index = 0;
    float zNear = 0.f, zFar = 1.f;
    RetailSceneMatrix matrix = retailSceneIdentity; // projection / view
};

// The application's video-driver state the session boundary uses (RetailVideoDriverOptions, the
// option word, is K01's and separate).
struct RetailVideoDriverState {
    explicit RetailVideoDriverState(FileSystemBase &files) : textures(files) {}
    RetailVideoDriverTextures textures;
    RetailVideoDriverFog fog;
    RetailVideoDriverOrientation orientation;
    RetailVideoDriverDepthRange depthRange; // OG-377
    RetailVideoDriverTransforms transforms; // OG-377
    RetailVideoDriverDynamicBatch dynamicBatch; // OG-381
    // OG-381: the batch grid's draws since the last take (drawn by session_frame_renderer.cpp's switch-on 3D frame, OG-286b).
    std::vector<RetailVideoDriverBatchDraw> batchDraws;
    // OG-391: the sun glow's, the sky box's and (OG-651) the trails' draws since the last take (drawn by the switch-on 3D
    // frame, OG-286b; the switch-off CityRender poses the same RetailSkyBox / RetailIrrBillboard renders itself).
    std::vector<RetailVideoDriverVertexDraw> vertexDraws;
    // OG-397: the CColladaMeshSceneNode renders' draws since the last take (the switch-on 3D frame draws the city ones
    // and stops on an actor one, OG-286b; the switch-off CityRender draws the same meshes through city_view /
    // retailActorSceneDrawList).
    // The records borrow the session's nodes, meshes and materials: a taker takes them within the frame that drew them
    // (an actor scene may be destroyed before the next one), and ~RetailWorldSessionBoundary drops untaken ones.
    std::vector<RetailVideoDriverMeshDraw> meshDraws;
    // OG-286b: the call order of the records above (and of the bullet trace draws) since the last takeDriverCalls().
    std::vector<RetailVideoDriverCall> callOrder;
};

// ---------------------------------------------------------------- scene nodes the boundary owns
// Trail::CreateMeshSceneNode 0x348cfd's node: new CMeshBuffer (the trail's 2N vertices and its index
// pattern, both RetailTrail's), new SMesh + addMeshBuffer, smgr->addMeshSceneNode(mesh, NULL, -1,
// (0,0,0), (0,0,0), (1,1,1)) (a root child: vt+0x94 getRootSceneNode, vt+0x6c addChild), setName(
// "TrailMesh"), setMaterialType(25), setMaterialFlag(256, false), (128, true), (16, false), (2, false),
// setAutomaticCulling(EAC_OFF), setVisible(false), setMaterialTexture(0, getTexture("./trail.tga")).
// The node's visibility is RetailTrail::visible() (Trail's own setVisible calls).
struct RetailTrailMeshNode {
    const RetailTrail *trail = nullptr;
    std::string name;
    RetailBillboardMaterial material; // the mesh node's one material
    std::uint32_t automaticCulling = 0; // setAutomaticCulling(EAC_OFF) (0x348e80)
    // OG-373: +0x24 after a visible OnAnimate (ISceneNode::OnAnimate 0x273335's updateAbsolutePosition 0x273141):
    // the root's absolute matrix times the identity relative (addMeshSceneNode's (0,0,0), (0,0,0), (1,1,1); nothing
    // moves the node), so every recompute stores the same value. Unset until then.
    std::optional<RetailSceneMatrix> absolute;
};
inline constexpr const char *retailTrailTexturePath = "./trail.tga";
// The node statements over the texture `trailTexture` (the getTexture result, 0 = NULL).
RetailTrailMeshNode retailTrailCreateMeshSceneNode(const RetailTrail &, std::uint64_t trailTexture);
// OG-651: the node's CMeshSceneNode::render 0x25a551 submission under the world transform `world` (its +0x24):
// setMaterial (vt+0x44) with the node's one material and drawMeshBuffer (vt+0xe4) of the trail's mesh buffer: all 2N
// S3DVertex vertices, the used indices (RetailTrail::indexCount), EPT_TRIANGLES, 16-bit. Shared body: it needs the node
// only, no session. Throws for a node without a trail, for an SMaterial other than CreateMeshSceneNode's (type 25, flags
// 0x285: depth tested LEQUAL, depth mask off, GL_BACK faces culled, no fog, no lighting) and for an index past the mesh.
RetailVideoDriverVertexDraw retailTrailVertexDraw(const RetailTrailMeshNode &, const RetailSceneMatrix &world);

// OG-431: retailBulletTraceMaterial, retailBulletImpactPath / Count, retailWepaonAnimCallback, RetailBulletTraceDraw and
// the impact / driver body (RetailBulletTraceSceneHost) are retail_weapon_effects.h's, shared with CityRender.

// OG-431: BulletTraceManager::render 0x2f09c5's recorded drawVertexPrimitiveList (vt+0xa8: EVT_STANDARD, EPT_TRIANGLES,
// EIT_16BIT) as the S3DVertex draw both renderers submit: the first vertexCount vertices, 3 * primitiveCount indices,
// the recorded SMaterial and world (Source::bulletTrace). Throws for a material other than the ctor's type-13
// trans_add with flags 0x85 (the one pipeline state both frames have for it), a world other than setTransform(
// ETS_WORLD, identity) and counts past the manager's 24 vertices / indices.
struct RetailVideoDriverVertexDraw;
RetailVideoDriverVertexDraw retailBulletTraceVertexDraw(const RetailBulletTraceDraw &);

// The scene-manager root's children the boundary adds (actor scenes go to RetailActorGraph). OG-366: each is a
// RetailSceneRootChild registered into RetailActorGraph's root Children list, the root's one ordered list.
enum class RetailSessionRootChild : std::uint8_t {
    skyBox,           // load step 7: CustomSkyBoxSceneNode (ctor 0x2f96e9), root addChild 0x2e0034
    sunGlowBillboard, // load step 8: addBillboardSceneNode(NULL, ...) 0x2e00a8, until the camera's addChild 0x2e019e
    trailMesh,        // load step 12: Trail::CreateMeshSceneNode 0x348cfd's CMeshSceneNode
    bulletManager,    // load step 12: root addChild(BulletTraceManager) 0x2e03a0
    cityNode,         // load step 3: GS3DStuff::loadCityPart 0x2df1f5's addEmptySceneNode(NULL, -1) 0x2df2c8
    cityLight,        // load step 4: the city's ESNT_LIGHT nodes, root addChild 0x2dfd50 (getSceneNodesFromType order)
    camera,           // load step 5: CameraManager::getInstance 0x2dfee6, addCameraSceneNode 0x218a45 (NULL -> root)
    cityBillboard,    // load step 4: OctTreeAABB::BuildRootNodes 0x2dbbc9's billboard roots, root addChild 0x2dbda8
    // OG-381: load step 4: CCustomSceneManager::compileBatch 0x2d94c5's CBatchGridSceneNode (+0x3d8), root addChild
    // 0x2d957e
    batchGrid,
};

// ---------------------------------------------------------------- the boundary
struct RetailWorldSessionBoundaryOwners {
    FileSystemBase &files;               // CResFileManager (the impact scenes)
    RetailVideoDriverState &driver;      // the application video driver
    RetailCameraManager &camera;         // the active camera (CameraManager +0x8 node)
    RetailRandom48 &random;              // lrand48
    RetailActorGraph &graph;             // the scene manager root
    RetailColladaAnimatorDatabase &animators; // constructAnimator() const of the DefaultFactory database
    const std::unique_ptr<CityAssets> &city;  // GS3DStuff::city (steps 3 / 4)
    const std::shared_ptr<RetailPlayerObject> &playerTest; // PlayerTest::s_player (step 9)
    std::int32_t &playerContext;         // PlayerTest +428
    // ---- other clusters
    RetailScriptGameWorld &scriptGameWorld; // K28
    RetailMissionHost &missionHost;         // K30
    RetailWantedHost &wantedWorld;          // K32
    // ---- OG-377: CCustomSceneManager::drawAll 0x2d87a9's application owners (empty / unset: that row throws)
    // CNullDriver::setOption 0x2bf775 on the application's option word (RetailVideoDriverOptions::setNullDriverOption).
    // OG-381: CCommonGLDriver::setOption 0x2c5a51's tail (the 0x80 flush) is the boundary's (driverSetOption).
    std::function<void(std::uint32_t, bool)> setDriverOption;
    // sWindowWidth 0x4b538c (drawAll's list sort gate, 0x2d88dc / 0x2d89f6).
    std::optional<std::int32_t> windowWidth;
    // Application::GetScreenDimensions 0x2d483d: the CameraManager camera's aspect (+0x16c) as the session reads it
    // (RetailWorldSession::viewFrustum before OG-377; SCENE_MANAGER.md "drawAll on the session").
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
    // ---- OG-381: the batch grid's OnRegisterSceneNode / render
    // The video driver's material renderers (CNullDriver +0x48, getMaterialRenderer vt+0x154): the scene manager's
    // pass-3 registrations with a material (CSceneManager::registerNodeForRendering 0x2197e4).
    const RetailMaterialRendererRegistry *materialRenderers = nullptr;
    // CNullDriver::getOption 0x2bf761 (vt+0x1d0) on the application's option word ((word & option) != 0).
    std::function<bool(std::uint32_t)> driverOption;
    // irr::os::Timer::TickCount 0x4b6154 (the device's RetailVirtualTimer::tickCount).
    std::function<std::uint32_t()> tickCount;
    // ---- OG-387: CCustomSceneManager +0x3ac (getRenderableNodeList 0x2d6de9) after load step 4's clear
    // GS3DStuff::updateVisibility 0x2dd7e1's renderable list (RetailVisibilityPass::frame().renderables: the pass
    // stores used = 0 at 0x2dd818, then AddRenderables 0x2dc20d pushes); NULL before load step 6's pass exists (the
    // list is then the empty one load step 4 left).
    std::function<const std::vector<RetailVisibilityEntry> *()> renderableNodes;
    // The K23 host that numbered those entries (its NodeClass / actorNode / trailNode resolve an identity).
    std::function<const RetailWorldVisibilityHost *()> visibilityNodes;
};

class RetailWorldSessionBoundary final : public RetailSessionBoundary {
  public:
    explicit RetailWorldSessionBoundary(const RetailWorldSessionBoundaryOwners &);
    ~RetailWorldSessionBoundary() override;
    RetailWorldSessionBoundary(const RetailWorldSessionBoundary &) = delete;
    RetailWorldSessionBoundary &operator=(const RetailWorldSessionBoundary &) = delete;

    // ---- steps 7 / 8
    std::uint64_t texture(const char *path) override { return o.driver.textures.getTexture(path); }
    RetailBillboardPoint sunPosition() override;
    void attachSkyBox(RetailSkyBox &) override;
    void addSunGlowBillboard() override;
    void attachSunGlow(RetailSunGlow &) override;
    // ---- step 11
    RetailScriptGameWorld &scriptGameWorld() override { return o.scriptGameWorld; }
    RetailMissionHost &missionHost() override { return o.missionHost; }
    std::int32_t playerContext() override;
    // ---- step 12
    void createTrailMesh(const RetailTrail &) override;
    void applyFog(const RetailSessionFog &) override;
    void applyOrientation(std::int32_t orientation3D, std::int32_t ortho) override;
    RetailWantedHost &wantedWorld() override { return o.wantedWorld; }
    // ---- step 13
    void decodePreloadSound(int id) override;
    // ---- step 12: BulletTraceManager
    void createBulletImpacts() override;
    RetailBulletTraceHost &bulletTraceHost() override;
    void attachBulletManager(RetailBulletTraceManager &) override;
    // The ISceneNode side BulletTraceManager::OnRegisterSceneNode 0x2f035d reaches (OG-338).
    RetailBulletTraceSceneNode &bulletManagerSceneNode();
    // OG-343: the manager as the scene manager's registered node (render 0x2f09c5 through drawAll).
    RetailSceneRenderNode &bulletManagerRenderNode();
    // The scene-manager root walk's calls on the manager root child: OnAnimate 0x2f064d (vt+0x14,
    // CSceneManager::update 0x219b08's root OnAnimate) and OnRegisterSceneNode 0x2f035d (vt+0x10,
    // CCustomSceneManager::OnRegisterSceneNode 0x2d7a59). Before attachBulletManager they throw.
    void bulletManagerOnAnimate();
    void bulletManagerOnRegisterSceneNode();
    // OG-343: the scene manager's render lists (CCustomSceneManager registerNodeForRendering / isCulled /
    // drawAll), the active camera set to the CameraManager node.
    RetailSceneManager &sceneManager() { return scene; }
    const RetailSceneManager &sceneManager() const { return scene; }
    // OG-377: drawAll's calls outside the lists: the application's driver (setDepthRange into driver().depthRange,
    // setOption through the owners' setDriverOption, sWindowWidth from the owners), the manager's own
    // OnRegisterSceneNode (registerSceneNodes, below); drawStencilShadow stays a strict stop (no ported node registers
    // a shadow entry).
    RetailSceneDrawAllHost &sceneDrawAllHost();
    // OG-377: CCameraSceneNode::OnRegisterSceneNode 0x256fbd on the CameraManager camera (drawAll 0x2d8832 calls it on
    // the active camera): +0x12c visible (nothing hides the CameraManager camera); getAbsolutePosition (vt+0xb8: the
    // stored +0x24, cameraAbsolute()); the up-vector adjustment, buildCameraLookAtMatrixLH into +0x1fc, the driver's
    // Orientation3DViewTransform (getOrientation3D), +0x23c = 0, setTransformState(ETS_VIEW) over the kept projection
    // (OG-382: cameraProjection()'s +0x284, not rebuilt here), recalculateViewArea
    // 0x256e3d (cameraPosition = getAbsolutePosition, setFrom, recalculateBoundingBox): the ViewArea
    // cameraViewFrustum() keeps; when the manager's active camera is this one, registerNodeForRendering(this, NULL,
    // NULL, ESNRP_CAMERA); then ISceneNode::OnRegisterSceneNode 0x272870 (`bx lr`: no child walk in this engine).
    void cameraOnRegisterSceneNode();
    // OG-369 / OG-377: the CameraManager camera's ViewArea (+0x178, getViewFrustum vt+0x150) as its last
    // OnRegisterSceneNode stored it. Unset before the first one, and RetailWorldSession::viewFrustum throws there.
    // The original then holds, before load step 5, the SViewFrustum ctor 0x25662c's value (planes (0, 1, 0, -0), box
    // (-1,-1,-1)..(1,1,1)) with cameraPosition.Y never written (the CCameraSceneNode ctor 0x257270 does not call
    // recalculateViewArea); from load step 5, the one onChangedSceneManager 0x257169's recalculateViewArea 0x256e3d
    // stored (OG-382 review: the camera at (0, 0, 0), the step-5 projection over the ViewArea's ctor ETS_VIEW), which
    // is not modelled: no ported reader runs between load step 5 and the first drawAll.
    const std::optional<RetailVisibilityFrustum> &cameraViewFrustum() const { return cameraFrustum; }
    // The camera's ESNRP_CAMERA entry: CCameraSceneNode::render 0x256324 (getVideoDriver; setTransform(
    // ETS_PROJECTION, +0x284), setTransform(ETS_VIEW, +0x1fc)) into driver().transforms.
    RetailSceneRenderNode &cameraRenderNode();
    // OG-382: the CameraManager camera's projection state. `aspect` is +0x16c as CCameraSceneNode::
    // onChangedSceneManager 0x257169 stored it when load step 5's addCameraSceneNode put the camera under the
    // session's scene manager: the driver's getCurrentRenderTargetSize (vt+0xf4, CCommonGLDriver 0x2c45f5: the screen
    // size +0x7c while no render target is bound, Application::GetScreenDimensions' value), width / height as floats.
    // `matrix` is +0x284 as the last recalculateProjectionMatrix 0x25696d left it, and `orientation3D` the
    // getOrientation3D (+0x4c0) that call passed to Orientation3DProjectionTransform 0x2bfe71. The recalculations:
    // onChangedSceneManager's (vt+0x164), then every setNearValue / setFarValue / setFOV of the node
    // (RetailCameraNode::recalculateProjectionMatrix, installed by addCameraNode). CameraManager's ctor setters run in
    // the same getInstance on the values RetailCameraNode starts with, so they leave the same matrix. OnRegisterSceneNode
    // and render read `matrix` as it is: a later screen-size or orientation change does not reach it until the next
    // recalculation. Unset before load step 5.
    struct CameraProjection {
        float aspect = 0.f;
        std::int32_t orientation3D = 0;
        RetailSceneMatrix matrix{};
        std::uint32_t recalculations = 0;
    };
    const std::optional<CameraProjection> &cameraProjection() const { return projection; }
    // OG-358: CCustomSceneManager::update 0x2d7179 on sceneManager() (Application::_Draw 0x2d4fe1's vt+0xc8 call at
    // 0x2d5054). `timer` is the device's virtual timer (os::Timer::getTime 0x1e088c). OG-366: the root's OnAnimate
    // (ISceneNode::OnAnimate 0x273335) is RetailActorGraph::animateRoot over the root's one Children list: the actor
    // scenes and this boundary's root children in addChild order, each child's own OnAnimate (SCENE_MANAGER.md
    // "The root's Children"). The first child whose OnAnimate is not ported throws (the city node, from step 3).
    void updateScene(float timeMs, bool dontAnimate, RetailVirtualTimer &timer);
    // ---- OG-366: the root children GS3DStuff::load adds outside the actor scenes (registered in load order)
    // Step 3, the first GS3DStuff::loadCityVisual: loadCityPart 0x2df1f5's addEmptySceneNode(NULL, -1) 0x2df2c8 (a
    // CEmptySceneNode, root child) that `city` holds; later parts are its children (0x2df2a0). OG-373: `scene` is the
    // session's live city scene nodes (RetailCityScene, retail_visibility.h), whose OnAnimate the root walk runs.
    void addCityNode(RetailCityScene &scene);
    // Step 4 (0x2dfce2), after RetailCityScene::buildWorld: each ESNT_LIGHT node of the city (getSceneNodesFromType
    // 0x272f8d order) is reparented to the root (addChild 0x2dfd50, CleanParents of its old parent); OG-373: then
    // OctTreeAABB(city, 20)'s BuildRootNodes 0x2dbbc9 moves every billboard root to the root (addChild 0x2dbda8, in its
    // preorder); setBatchRoot(city) 0x2dfde4; then CSceneManager::collectAllNodes 0x2dfdf4 over the root's Children
    // (RetailActorGraph::collectAllNodes). `visibility` is GS3DStuff::updateVisibility's host (K23), which owns the
    // billboard subtrees' visibility from then on.
    void buildCityRoot(RetailCityScene &scene, const RetailVisibilityHost &visibility);
    // OG-373: after load step 4's compileBatch (RetailCityScene::detachCompiled): when its CleanParents 0x2d7efd
    // climbs emptied the city node, the node's remove() (vt+0x78) took it out of the root's Children list (the
    // root's drop deletes it: GS3DStuff::city dangles). Returns whether it did.
    bool releaseCompiledCity();
    // OG-400: load step 4's compileBatch 0x2d94c5 drawAll (CCustomSceneManager::drawAll 0x2d87a9 with +0x3ea set) on
    // the session's scene manager, for the entries that land outside the compile: the prologue's +0x230 = (0, 0, 0)
    // (0x2d881c..0x2d8820; +0x22c, the active camera, is NULL until load step 5's first CameraManager::getInstance
    // 0x2dfee6, whose addCameraSceneNode 0x218a45 is the only setActiveCamera, vt+0xb0 at 0x218a9a), then
    // CCustomSceneManager::OnRegisterSceneNode 0x2d7a59's walk of the collectAllNodes snapshot (+0x3ac): each step-4
    // light's CLightSceneNode::OnRegisterSceneNode 0x259335 (doLightRecalc, then pass 1, which 0x2d7b99 passes to
    // CSceneManager::registerNodeForRendering 0x2196fd while compiling: an SDistanceNodeEntry against +0x230 on
    // +0x174, which no drawAll clears, and Stats[0]). The snapshot's city part nodes and billboard roots are
    // RetailBatchGrid's compile (BATCH_GRID.md); any other entry throws. After buildCityRoot, before
    // clearRenderableList.
    void compileDrawAllRegisterLights();
    // Step 5: the first CameraManager::getInstance 0x2dfee6 constructs the manager, whose addCameraSceneNode
    // (vt+0x44, parent NULL) 0x218a45 makes the camera a root child (0x218aa8). Later calls add nothing.
    void addCameraNode();
    // OG-381: load step 4's compileBatch 0x2d94c5 (first use, +0x3d8 NULL): new CBatchMesh(true), new
    // CBatchGridSceneNode({16, 16}, 2, -1, mesh) (no parent), +0x3d8 = it, the root's addChild (vt+0x6c, 0x2d957e: a
    // root child after the billboard roots), setVisible(+0x3e8: the CCustomSceneManager ctor's 1, 0x2d7374),
    // setAutomaticCulling(2) 0x2d9592, then the compile (`grid`: the session's RetailBatchGrid, built from the same
    // stream). The node's +0x24 is the ISceneNode ctor's recomposed identity relative until its first OnAnimate.
    // collectAllNodes ran before it (load step 4), so the snapshot does not list it: drawAll reaches it through
    // CCustomSceneManager::OnRegisterSceneNode's +0x3d8 visit (registerSceneNodes).
    void attachBatchGrid(RetailBatchGrid &grid);
    // The compiled grid node's own words (state view).
    struct BatchGridNode {
        RetailBatchGrid *grid = nullptr;
        bool visible = true;                  // +0x130 / +0x12c (setVisible)
        std::int32_t automaticCulling = 2;    // +0x120 (setAutomaticCulling(2))
        RetailSceneMatrix absolute = retailSceneIdentity; // +0x24 (AbsoluteTransformation)
    };
    const std::optional<BatchGridNode> &batchGridNode() const { return gridNode; }
    // The grid node as the scene manager's registered node (CBatchGridSceneNode / IBatchSceneNode render 0x2b7975).
    RetailSceneRenderNode &batchGridRenderNode();
    // The batch draws recorded since the last take (driver().batchDraws).
    std::vector<RetailVideoDriverBatchDraw> takeBatchDraws();
    // OG-387: GS3DStuff::load step 4 after compileBatch: toggleCullBatch 0x2dfe0a (+0x3e9 ^= 1; nothing reads the byte)
    // and getRenderableNodeList()->used = 0 (0x2dfe10..0x2dfe18): the collectAllNodes snapshot (+0x3ac) the compile
    // drawAll walked is emptied. From then on +0x3ac is GS3DStuff::updateVisibility's renderable list (the owners'
    // renderableNodes), the only list CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 walks: neither the manager nor
    // GS3DStuff collects again (collectAllNodes() has no caller after 0x2dfdf4 on the game's manager).
    void clearRenderableList();
    bool renderableListCleared() const { return renderableCleared; }
    bool cullBatchToggled() const { return cullBatch; } // +0x3e9 (the CCustomSceneManager ctor's 0, toggled once)
    // OG-387: one registerNodeForRendering 0x2d7b99 call made inside CCustomSceneManager::OnRegisterSceneNode 0x2d7a59
    // (the batch grid, then each renderable entry's vt+0x10), in call order: the registering node, its identity (the
    // renderable entry's K23 identity; 0 for the grid and the bullet manager), pass, data, the SMaterial (a copy;
    // unset for NULL) and the result (1 listed, 0 rejected).
    // OG-390: an actor node's registrations (RenderNode::actor) name the registering actor node and its CMaterial's
    // SMaterial (CMaterial::get 0x2a2625: the node's material) instead of a copied SMaterial image.
    // OG-391: the visible sun glow's (RenderNode::sunGlow: its SMaterial image) and the city lights'
    // (RenderNode::cityLight: NULL material, pass 1).
    // OG-399: a city graph CColladaMeshSceneNode's (RenderNode::cityMesh: its K23 identity, data i + 1, the SMaterial
    // image copied into `material`, and `cityMaterial` the node's own image the scene manager entry points at).
    // OG-651: a visible Trail's CMeshSceneNode (RenderNode::trail: NULL material, data 0, pass 6 or 4).
    enum class RenderNode : std::uint8_t {
        batchGrid, bulletManager, skyBox, actor, sunGlow, cityLight, cityMesh, trail
    };
    struct Registration {
        RenderNode node = RenderNode::batchGrid;
        std::uint32_t identity = 0;
        std::int32_t pass = 0;
        std::uintptr_t data = 0;
        std::optional<RetailBatchMaterial> material;
        std::uint32_t accepted = 0;
        const RetailActorSceneNode *actor = nullptr;            // RenderNode::actor
        const RetailActorMaterial *actorMaterial = nullptr;     // RenderNode::actor
        const RetailBatchMaterial *cityMaterial = nullptr;      // RenderNode::cityMesh
    };
    // OG-399: a city graph CColladaMeshSceneNode (a 'daem' mesh node, or an 'emty' one: getType 0x2a27b1's database-path
    // filter; both keep CColladaMeshSceneNode's vtable) as CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 reads and
    // writes it. Created at the node's first registration with the values it holds from construction and the load
    // (nothing between the load and that registration writes them: no city CMaterial is changed after load step 4, and
    // notifyMaterialChanged only sets +0x155 again), kept for the session:
    //   +0x155 / +0x174: the ctor's 1 (0x2a2c38; prepareMaterial 0x2a2d0e's vt+0x9c again) and an empty pass array;
    //   +0x120: 2 (EAC_FRUSTUM_BOX). The ISceneNode ctor stores 1 (0x274250 / 0x274338) and constructNode's geometry
    //     branch 0x296b8c sets nothing, but loadCityPart 0x2df1f5 ends each part with GS3DStuff::SetCulling 0x2dc079
    //     (node, 2) (0x2df28c), which setAutomaticCulling 0x272a31's every node of the part, recursively over
    //     getChildren (0x2dc084..0x2dc09e), AddXRef's references included (0x2df25e runs first);
    //   +0x160 (+0x168 = getMeshBufferCount, prepareMaterial 0x2a2d26): per mesh buffer i the CMaterial of the buffer's
    //     library material, as the SMaterial words CMaterial::get 0x2a2625 answers (retailCityMeshMaterialWords over
    //     resolveCityMaterial: the decode, loadCityPart's flags, SetMaterialTypeCondition's type). One image per
    //     (node, buffer): the root library's sharing of one CMaterial between nodes is not modelled (operator<
    //     compares the words; only its hash cache, recomputed from the same words, would be shared).
    // The mesh buffers' byte 9 (shared by every node over one mesh) is `cityMeshBufferByte9`.
    struct CityMeshNode {
        std::uint32_t node = 0;                     // the K23 identity (exported graph index)
        const CityMesh *mesh = nullptr;             // +0x14c
        RetailActorMaterialPasses passes;           // +0x155 / +0x174 / +0x158 / +0x15c
        std::int32_t automaticCulling = 2;          // +0x120 (loadCityPart's SetCulling(EAC_FRUSTUM_BOX))
        std::vector<RetailBatchMaterial> materials; // +0x160[i]
    };
    // NULL before the city node `node`'s first registration.
    const CityMeshNode *cityMeshNode(std::uint32_t node) const;
    RetailSceneRenderNode *cityMeshRenderNode(std::uint32_t node) const;
    // Byte 9 of each mesh buffer of `mesh` as 0x2a2a09 wrote it (nullopt: not written yet; the CColladaMeshBuffer ctor
    // does not initialise it). Empty before a registration reached the mesh.
    std::vector<std::optional<std::uint8_t>> cityMeshBufferByte9(const CityMesh &mesh) const;
    // The last registerSceneNodes' registrations (cleared when it starts).
    const std::vector<Registration> &registrations() const { return registered; }
    // OG-387: the step-7 CustomSkyBoxSceneNode as the scene manager's ESNRP_SKY_BOX node (render 0x2f9591).
    RetailSceneRenderNode &skyBoxRenderNode();
    // OG-391: load step 8's sun glow (irr::scene::CBillboardSceneNode, the camera's child) as the scene manager's node:
    // its ISceneNode subobject (this + 4), which OnRegisterSceneNode 0x2521f1 registers (pass 3) and drawAll renders
    // (CBillboardSceneNode::render 0x252759).
    RetailSceneRenderNode &sunGlowRenderNode();
    // OG-396: load step 4's city light `i` as the scene manager's node (its pass-1 SDistanceNodeEntry, +0x174): vt+0x38
    // the light's +0x24 translation, vt+0x30 getBoundingBox 0x258c55 its BBox (RetailCityScene::lightState). Throws
    // before load step 4.
    RetailSceneRenderNode &cityLightRenderNode(std::size_t i);
    // OG-391: the SMaterial image the glow's registration passes (the node's +0x168 SMaterial, ISceneNode-relative;
    // rebuilt from the glow's RetailBillboardMaterial at each registration). Unset before the first one.
    const std::optional<RetailBatchMaterial> &sunGlowMaterial() const { return glowMaterial; }
    // OG-651: trailMeshes()[i]'s CMeshSceneNode as the scene manager's node. Throws past the created trail meshes.
    RetailSceneRenderNode &trailRenderNode(std::size_t i);
    // OG-391: the S3DVertex draws (sun glow, sky box, OG-651: trails) recorded since the last take
    // (driver().vertexDraws).
    std::vector<RetailVideoDriverVertexDraw> takeVertexDraws();
    // OG-397: the CColladaMeshSceneNode::render 0x2a2f5d draws (city and actor mesh nodes) recorded since the last take
    // (driver().meshDraws).
    std::vector<RetailVideoDriverMeshDraw> takeMeshDraws();
    // OG-286b: the driver call order since the last take (driver().callOrder). A consumer takes it in the same frame
    // as every record list it indexes.
    std::vector<RetailVideoDriverCall> takeDriverCalls();
    // OG-286b: the names of the texture identities past the compile stream's table (identity 0x0A000000 + 0x40 *
    // (stream size + i) is name i; OG-535: RetailTextureIdentities::extensionNames, empty before the first identity).
    const std::vector<std::string> &cityTextureExtensionNames() const { return textures.extensionNames(); }
    // OG-515: the SMaterial word image of an actor CMaterial's SMaterial (retailActorMaterialWords) for the session's
    // drawAll sorts (RetailSceneDrawAllHost::actorMaterialWords). OG-535: its texture words are the session's texture
    // identities (RetailTextureIdentities, the one owner): one identity per texture name (an actor image named as a city
    // image is the city's identity, as findTexture 0x2b852d), the resource's image table numbered at its load (or, for a
    // resource built in memory, at its first sort: numberImageTable), NULL for an image that does not open or decode; a
    // layer SMaterial::setTexture wrote (Vehicle::repair's driver textures, RetailVideoDriverTextures records) is that
    // record's identity (storedTexture), layer 0 included (OG-599: CMaterial::get re-binds layer 0 only from an effect
    // image, which the supplied data never has; retailActorMaterialWords). The original's sort order follows heap
    // addresses the port cannot reproduce (HUD.md "OG-515", "OG-535").
    RetailBatchMaterial actorMaterialWords(const RetailActorMaterial &material);
    // OG-390: an actor node as the session's scene manager's node (its entries point here; created at the node's
    // registration and kept while a scene manager list names it: registerSceneNodes drops the others first). NULL
    // when it has none.
    RetailSceneRenderNode *actorRenderNode(const RetailActorSceneNode &) const;
    // OG-390: the +0x3ac part of CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 (0x2d7a6e..0x2d7a94): each entry's
    // vt+0x10 in order, the trailing city->lightCount() entries as the step-4 lights. registerSceneNodes runs it over
    // the lent renderable list (renderableNodes); a rig lends its own list here (the identities must be the visibility
    // host's). Registrations are recorded only inside registerSceneNodes.
    void registerRenderables(const std::vector<RetailVisibilityEntry> &list);

    // ---- state views (OG-151's renderer)
    struct SkyBoxNode {
        const RetailSkyBox *sky = nullptr;
        RetailSceneMatrix relative = retailSceneIdentity; // after setRotation; the root is the identity
        // OG-373: +0x24 after an OnAnimate (updateAbsolutePosition 0x273141: the root's absolute matrix times
        // `relative`). Unset until then.
        std::optional<RetailSceneMatrix> absolute;
    };
    struct SunGlowNode {
        bool created = false;       // addBillboardSceneNode ran
        const RetailSunGlow *glow = nullptr; // attachSunGlow's values
        bool cameraChild = false;   // the active camera's addChild ran
        // OG-373: +0x24 after the camera's OnAnimate visited it (retailCameraChildAbsolute of the camera's stored
        // absolute matrix and the glow position). Unset until then.
        std::optional<RetailSceneMatrix> absolute;
    };
    const std::optional<SkyBoxNode> &skyBoxNode() const { return sky; }
    const SunGlowNode &sunGlowNode() const { return glow; }
    const std::vector<RetailTrailMeshNode> &trailMeshes() const { return trails; }
    const RetailBulletTraceManager *bulletManager() const { return bullets; }
    const RetailBillboardMaterial *bulletMaterial() const { return material ? &*material : nullptr; }
    const std::vector<std::shared_ptr<RetailActorScene>> &bulletImpacts() const { return impacts; }
    // This boundary's root children in the root's Children order (a view of RetailActorGraph's root list: the
    // actor scenes between them are skipped; a reparented or removed child is gone); the index is into
    // trailMeshes() for trailMesh, into the step-4 light order for cityLight, and 0 otherwise.
    std::vector<std::pair<RetailSessionRootChild, std::size_t>> rootChildren() const;
    // CCustomSceneManager +0x3ec (setBatchRoot 0x2d6dd9 at load step 4): the root compileBatch compiles. OG-381 review:
    // the node OnRegisterSceneNode 0x2d7a59 visits first is +0x3d8, compileBatch's grid node (batchGridNode()).
    bool batchRootSet() const { return batchRoot; }
    // OG-373: the CameraManager camera's +0x24 (AbsoluteTransformation) as its last OnAnimate in the root walk stored
    // it (ISceneNode::OnAnimate 0x273335 -> updateAbsolutePosition 0x273141); unset before the first one.
    // CustomBillboardSceneNode::OnAnimate 0x2f800d reads its translation (getAbsolutePosition vt+0xb8).
    const std::optional<RetailSceneMatrix> &cameraAbsolute() const { return cameraStored; }
    // The render calls recorded since the last take (BulletTraceManager::render runs once per frame
    // in which it is registered).
    std::vector<RetailBulletTraceDraw> takeBulletTraceDraws();
    const std::vector<RetailBulletTraceDraw> &bulletTraceDraws() const { return draws; }
    const RetailVideoDriverState &driver() const { return o.driver; }
    // The step-4 sun node the city search found (NULL before the first sunPosition).
    const CityNode *sunNode() const { return sun; }

  private:
    struct BulletHost;
    struct BulletSceneNode;
    struct ActiveCamera;
    struct SceneDrawAllHost;
    struct CameraRenderNode;
    struct BatchGridSceneNode;
    struct RootChild;
    // CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 on the +0x3d8 node (OG-381).
    void batchGridOnRegisterSceneNode();
    // CCommonGLDriver::setOption 0x2c5a51 (vt+0x1d4) through the owners' option word.
    void driverSetOption(std::uint32_t option, bool value, const char *caller);
    RetailActorScene &impact(std::size_t i);
    // The CameraManager camera's getAbsolutePosition (vt+0xb8): cameraAbsolute()'s translation; `caller` names the
    // original reading it in the strict stop before load step 5.
    RetailBatchVector cameraAbsolutePosition(const char *caller) const;
    RootChild &addRootChild(RetailSessionRootChild kind, std::size_t index); // root addChild (vt+0x6c)
    void animateSceneRoot(std::uint32_t timeMs); // the root's ISceneNode::OnAnimate 0x273335 (updateScene)
    // CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 (drawAll's vt+0x188).
    void registerSceneNodes();
    // OG-382: CCameraSceneNode::recalculateProjectionMatrix 0x25696d (vt+0x164) on the CameraManager camera: the
    // node's FOV / near / far and the stored aspect, under the driver's getOrientation3D now (cameraProjection()).
    void recalculateCameraProjection();
    RetailBulletTraceManager &attachedBulletManager(const char *callee);
    RetailWorldSessionBoundaryOwners o;
    RetailSceneManager scene;
    std::optional<SkyBoxNode> sky;
    SunGlowNode glow;
    const CityNode *sun = nullptr;
    std::vector<RetailTrailMeshNode> trails;
    std::optional<RetailBillboardMaterial> material;
    std::vector<std::shared_ptr<RetailActorScene>> impacts;
    std::shared_ptr<RetailActorLoadedResource> impactResource;           // one CResFileManager load
    RetailBulletTraceManager *bullets = nullptr;
    // OG-366: the root children this boundary owns, registered in RetailActorGraph's root Children list (that
    // list holds their order; this keeps their lifetime).
    std::vector<std::unique_ptr<RootChild>> rootNodes;
    RootChild *cityNode = nullptr, *cameraNode = nullptr, *sunGlowChild = nullptr;
    bool batchRoot = false;
    // OG-373: the session's live city scene nodes (addCityNode) and the K23 visibility host (buildCityRoot).
    RetailCityScene *city = nullptr;
    const RetailVisibilityHost *cityVisibility = nullptr;
    std::optional<RetailSceneMatrix> cameraStored; // the camera's +0x24 (cameraAbsolute)
    std::optional<CameraProjection> projection;      // OG-382: the camera's +0x16c / +0x284 (cameraProjection)
    std::vector<RetailBulletTraceDraw> draws;
    std::optional<RetailBillboardMaterial> pendingMaterial; // the driver's current material (setMaterial)
    std::unique_ptr<BulletHost> bulletHost;
    std::unique_ptr<BulletSceneNode> bulletNode;
    std::unique_ptr<ActiveCamera> camera;
    std::unique_ptr<SceneDrawAllHost> drawAllHost;
    std::unique_ptr<CameraRenderNode> cameraRender;
    std::optional<RetailVisibilityFrustum> cameraFrustum; // the camera's ViewArea (cameraViewFrustum)
    std::optional<BatchGridNode> gridNode;                 // CCustomSceneManager +0x3d8 (OG-381)
    std::unique_ptr<BatchGridSceneNode> gridRender;
    // ---- OG-387
    struct SkyBoxRenderNode;
    // One renderable entry's vt+0x10 (CCustomSceneManager::OnRegisterSceneNode 0x2d7a8a), entry `i` of `count`.
    void registerRenderable(const RetailVisibilityEntry &entry, std::size_t i, std::size_t count);
    // CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495 (`identity`: its renderable entry's).
    void skyBoxOnRegisterSceneNode(std::uint32_t identity);
    // registerNodeForRendering 0x2d7b99 on the session's manager, recorded in `registered`.
    std::uint32_t registerNode(RenderNode kind, std::uint32_t identity, RetailSceneRenderNode &node,
                               RetailBatchMaterial *material, void *data, std::int32_t pass);
    bool renderableCleared = false; // getRenderableNodeList()->used = 0 ran (load step 4, 0x2dfe18)
    bool cullBatch = false;         // +0x3e9 (toggleCullBatch 0x2d6dc9)
    bool registering = false;       // inside registerSceneNodes (the registrations it records)
    std::vector<Registration> registered;
    std::unique_ptr<SkyBoxRenderNode> skyRender;
    // ---- OG-390
    struct ActorRegistrationHost;
    // An actor node's vt+0x10 through retailActorOnRegisterSceneNode (the one actor registration owner), onto the
    // session's scene manager; `identity` is its renderable entry's (0 for a collectAllNodes snapshot entry).
    void actorOnRegisterSceneNode(RetailActorSceneNode &node, std::uint32_t identity);
    RetailSceneRenderNode &actorRender(RetailActorSceneNode &node);
    // The actor nodes' RetailSceneRenderNodes: the scene manager's entries point at them, so each lives while a list
    // names it (a stopped drawAll keeps its entries until one completes, SCENE_MANAGER.md "Stale entries").
    // pruneActorRenders (OG-390 review) drops the unlisted ones before each registerSceneNodes walk.
    void pruneActorRenders();
    std::map<const RetailActorSceneNode *, std::unique_ptr<RetailSceneRenderNode>> actorRenders;
    // OG-397: the application driver as the actor render nodes' renderer (retailActorSceneNodeRender: render 0x2a2f5d's
    // setTransform / setMaterial / drawMeshBuffer into driver().meshDraws).
    struct ActorMeshDriver;
    std::unique_ptr<ActorMeshDriver> actorDriver;
    // ---- OG-391
    struct SunGlowRenderNode;
    // The session's sky box and sun glow as the renders write them (attachSkyBox / attachSunGlow; the views above are
    // the same objects).
    RetailSkyBox *skyOwner = nullptr;
    RetailSunGlow *glowOwner = nullptr;
    std::unique_ptr<SunGlowRenderNode> glowRender;
    std::optional<RetailBatchMaterial> glowMaterial; // the registration's SMaterial image (sunGlowMaterial)
    // CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 on the sun glow, renderable entry `i` (`identity`).
    void sunGlowOnRegisterSceneNode(std::uint32_t identity, std::size_t i);
    // CLightSceneNode::OnRegisterSceneNode 0x259335 on load step 4's city light `light` (renderable entry `i` of `count`,
    // `identity` its K23 identity; 0 for a collectAllNodes snapshot entry).
    void cityLightOnRegisterSceneNode(std::size_t light, std::uint32_t identity, std::size_t i, std::size_t count);
    // ---- OG-396
    struct CityLightRenderNode;
    // The step-4 lights as the scene manager's nodes (buildCityRoot; the +0x174 entries point here), light order.
    std::vector<std::unique_ptr<CityLightRenderNode>> lightRenders;
    // ---- OG-651
    struct TrailRenderNode;
    // The trail meshes' nodes as the scene manager's (createTrailMesh; its entries point here), trailMeshes() order.
    std::vector<std::unique_ptr<TrailRenderNode>> trailRenders;
    // CMeshSceneNode::OnRegisterSceneNode 0x259c31 on trailMeshes()[index] (`identity`: its renderable entry's; 0 for a
    // collectAllNodes snapshot entry).
    void trailOnRegisterSceneNode(std::size_t index, std::uint32_t identity);
    // ---- OG-399
    struct CityMeshRenderNode;
    struct CityMeshRegistration;
    // CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 (retailColladaMeshOnRegisterSceneNode, the one owner) on the
    // city graph mesh node `node` (renderable entry `i` of `count`), onto the session's scene manager.
    void cityMeshOnRegisterSceneNode(std::uint32_t node, std::size_t i, std::size_t count);
    // The city mesh nodes registered so far (their scene manager entries point at the render nodes), by identity.
    std::map<std::uint32_t, std::unique_ptr<CityMeshNode>> cityMeshes;
    std::map<std::uint32_t, std::unique_ptr<CityMeshRenderNode>> cityMeshRenders;
    std::map<const CityMesh *, std::vector<std::optional<std::uint8_t>>> cityByte9;
    // OG-535: the session's texture identities (every SMaterial texture word the session builds).
    RetailTextureIdentities textures;
    // The identity owner once load step 4's compile stream (its table's first block) exists; `what` names the caller.
    RetailTextureIdentities &textureIdentities(const std::string &what);
};
