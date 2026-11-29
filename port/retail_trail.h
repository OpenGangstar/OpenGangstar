#pragma once

// OG-152: original Trail (Trail.cpp 0x348489..0x348f64) and TrailMgr (TrailMgr.cpp
// 0x348f95..0x349300). See PARTICLES.md for the binding contract.

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// irr::video::S3DVertex as Trail::BuildPoint writes it (36 bytes).
struct RetailTrailVertex {
    std::array<float, 3> position{}, normal{};
    uint32_t color = 0; // SColor: byte 3 is alpha
    std::array<float, 2> uv{};
};

struct RetailTrailPoint {
    std::array<float, 3> position{}, normal{};
    int32_t life = 0; // frames
};

class RetailTrail {
public:
    // Trail::Init 0x348ef1 (CreateMeshSceneNode 0x348cfd builds the index pattern; the scene
    // node is the host's: "TrailMesh", material 25, ./trail.tga, initially hidden).
    void init(int32_t points, int32_t textureRow, int32_t lifeFrames, float width, float minDistance);
    bool update(const std::array<float, 3>& position, const std::array<float, 3>& normal, bool force); // 0x348ba5
    void update();                                // per-frame Trail::Update() 0x3485f1
    void setColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a); // the SColor bytes +0x40..+0x43
    void stop() { stopped = true; }               // Trail+0x4c (VEHICLE.md stopTrails)
    void setSegmentWidth(float value) { width = value; } // 0x348489
    void modifyLife(float factor);                // 0x348491
    void setLastAddedPoint(const std::array<float, 3>& p) { lastAdded = p; } // 0x3484e5
    void cleanUp();                               // 0x3484f5 (node removal is the host's)

    const std::vector<RetailTrailVertex>& vertices() const { return mesh; }
    const std::vector<uint16_t>& indices() const { return pattern; }
    uint32_t indexCount() const { return usedIndices; } // mesh buffer used index count
    bool visible() const { return shown; }              // ISceneNode::setVisible
    int32_t headLife() const { return points.empty() ? 0 : points[0].life; }
    std::vector<uint32_t> stateWords() const;           // evidence view (normals excluded)

private:
    void addPoint(const std::array<float, 3>& position, const std::array<float, 3>& normal, bool hidden);
    void buildPoint(int32_t index, bool hidden);
    int32_t maxLife = 600, textureRow = 0, count = 0, active = 0;
    float width = 25, minDistanceSquared = 0;
    std::array<float, 3> lastAdded{};
    uint32_t color = 0xffffffff;
    bool stopped = false, shown = false;
    std::vector<RetailTrailPoint> points;
    std::vector<RetailTrailVertex> mesh;
    std::vector<uint16_t> pattern;
    uint32_t usedIndices = 0;
};

class RetailTrailManager {
public:
    // TrailMgr::Init 0x349189; GS3DStuff::load uses init(4, 60, 0, 600, 25, 0.15).
    void init(int32_t trails, int32_t points, int32_t textureRow, int32_t lifeFrames, float width, float minDistance);
    RetailTrail* allocTrail();          // 0x349231 (nullptr when every trail is busy)
    void freeTrail(RetailTrail*);       // 0x349051
    void update();                      // 0x3490f9: Trail::Update() on every trail
    void setSegmentWidth(float);        // 0x349121
    void cleanUp();                     // 0x349149
    size_t size() const { return pool.size(); }
    const RetailTrail& trail(size_t i) const { return *pool[i]; }
    bool used(size_t i) const { return inUse[i] != 0; }
    uint32_t index(const RetailTrail*) const;
private:
    std::vector<std::unique_ptr<RetailTrail>> pool;
    std::vector<uint8_t> inUse;
};

// OG-161: GS3DStuff::load 0x2dfb15 `s_TrailMgr = new TrailMgr; s_TrailMgr->Init(4, 60, 0, 600,
// 25.0f, 0.15f)`. GS3DStuff::update 0x2e078d then calls `s_TrailMgr->Update()` once per frame
// (RetailTrailManager::update, after the vehicles step); the vehicle reaches the manager through
// RetailVehicleHost::trailManager (GS3DStuff::GetTrailMgr).
void retailLoadGs3dTrailManager(RetailTrailManager&);
