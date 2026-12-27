#pragma once

#include "retail_height.h"

// The original function uses the application's shared libc lrand48 stream.
// Supply that genuine stream, including its seed/state and consumption by other
// systems. No per-actor/private default stream is created by this component.
class RetailRandomPositionSource {
  public:
    virtual ~RetailRandomPositionSource() = default;
    virtual std::int32_t lrand48() = 0;
};

class RetailRandomPosition {
  public:
    // Borrow the existing immutable decoded navigation and live global-heightmap
    // node. Terrain, scene and random source outlive this serial query object.
    RetailRandomPosition(const RetailHeightTerrain&, RetailRandomPositionSource&);
    RetailHeightPoint next(RetailHeightController&, std::size_t slot, int mode,
                           RetailHeightPoint position);
    // Original scalar/state leaf for explicit native state bindings and isolated
    // tests. Production height controllers use the overload above, preserving
    // one actual PhysicInfo-equivalent state per slot.
    RetailHeightPoint next(RetailHeightState&, int mode, RetailHeightPoint position);
    // PhysicAttributes::GetRandomDestination(material, triangle&, position, minimum, maximum)
    // 0x31aa5d (static): one shared lrand48 roll, then the scan of `material`'s navigation buffer
    // for a triangle centre between minimum and maximum of `position` (else the nearest to their
    // mean). `offset` is output only (the index offset of the chosen triangle); the original never
    // reads its input value. When every triangle is out of the original's reach (316 m for the range 0, 0) the best one is
    // taken all the same, and one line goes to the log (OG-760, a deliberate deviation). Callers: GetNextRandomPos 0x31cf75 (next() above), the no-door exit of
    // CDrivingControlHandler::onEvent 0x32e248 (K25) and the side missions' addCheckpoint.
    RetailHeightPoint randomDestination(std::uint16_t material, std::uint16_t& offset,
                                        const RetailHeightPoint& position, float minimum, float maximum);

  private:
    const RetailHeightTerrain& terrain;
    RetailRandomPositionSource& random;
    std::array<std::vector<float>, 2> costs;
    std::uint32_t roll();
    struct Scan {
        std::uint16_t offset = 0;
        RetailHeightPoint point{};
        bool inReach = false; // the original's score below 1e9
    };
    Scan scanDestination(std::uint16_t material, const RetailHeightPoint& position, float minimum, float maximum);
    CityNavigation::TriangleRef neighbor(CityNavigation::TriangleRef, std::size_t edge) const;
    std::uint8_t wrongWay(CityNavigation::TriangleRef) const;
    RetailHeightPoint vertex(CityNavigation::TriangleRef, std::size_t corner) const;
    RetailHeightPoint center(CityNavigation::TriangleRef) const;
};
