#pragma once

// OG-230 (cluster K43, HOST_INVENTORY.md): the production RetailMenuMapHost, the callees of MenuManager's
// pause-map code (MenuManager_Map.cpp: initMap 0x2e7165, updateMap 0x2e6fe1, updateMarkers 0x2e6949;
// RetailMenuMapView) outside MenuManager. Each method and its native owner:
//
//   screenDimensions   Application::GetInstance 0x2d528d -> GetScreenDimensions 0x2d483d (initMap 0x2e7180):
//                      the application's screen size, the same callable the world session's mission owners
//                      carry (RetailWorldSessionMissionOwners::screenDimensions)
//   playerPosition     PlayerTest::GetPlayer 0x300dc9, then the +4 LevelObject base vt+0x30
//                      LevelObject::GetPosition 0x31684d (initMap 0x2e71cc..0x2e71de, updateMarkers
//                      0x2e695c..0x2e696a): RetailPlayerObject::getPosition
//   playerDirection    the +4 base vt+0x3c LevelObject::GetFront 0x31782d (initMap 0x2e7212..0x2e721a):
//                      RetailPlayerObject::getFront
//   playerInVehicle    PlayerTest vt+0x1c PlayerTest::getVehicle 0x301231 != NULL (initMap 0x2e71e8,
//                      updateMarkers 0x2e6974): RetailPlayerObject::getVehicle
//   vehiclePosition / vehicleDirection
//                      getVehicle's Vehicle vt+0x30 GetPosition 0x31684d / vt+0x3c GetFront 0x31782d (Vehicle
//                      does not override either): RetailCharacterVehicle::getPosition / getFront of the
//                      Player's seat
//   touches            Application +0x2c TouchScreenBase vt+0x54 getTouchIDList 0x34cbc1, then per id vt+0x44
//                      getFirstTouchPoint 0x34c479 (the origin, 0x2e701a) and vt+0x40 getTouchPoint 0x34c44d
//                      (the position, 0x2e70d8): the application's TouchScreenBase. The Point2D<short> x / y
//                      halfwords are +4 / +6. A NULL point throws (the original dereferences the origin at
//                      0x2e7022 and keeps the position for _scrollMap / _zoomMap).
//   trackedObjects / updateTrackedFrame
//                      Application +0x4c CHudManager +0x88 MiniMap +0x3c std::list (0x2e6a36..0x2e6a54): each
//                      node's +0xc AnimObject and +0x10 flag; AnimObject::UpdateFrame 0x3495b1 on the flagged
//                      ones (0x2e6a66): RetailMiniMap::tracked (the entry's marker and animate flag) and
//                      RetailAnimObject::update (Update 0x349639 is UpdateFrame) over the MiniMap's sprite. An
//                      object is the entry's position in the list.
//
// Front end only: no production state pushes the MenuFX "Map" state yet (MENUS.md), so nothing calls
// RetailMenuMapView in the game; RetailWorldSession or the in-game menu composes this host when it does.

#include "retail_menu.h"

#include <array>
#include <cstdint>
#include <functional>

class RetailCharacterVehicle;
class RetailMiniMap;
class RetailPlayerObject;
class TouchScreenBase;
struct RetailSprite;

struct RetailMenuMapOwners {
    // Application::GetScreenDimensions 0x2d483d: {width, height}.
    std::function<std::array<std::int32_t, 2>()> screenDimensions;
    // PlayerTest::GetPlayer 0x300dc9: PlayerTest::s_player, NULL before GS3DStuff::load step 9.
    std::function<RetailPlayerObject *()> player;
    TouchScreenBase &touchScreen; // Application::GetTouchScreen (Application +0x2c)
    RetailMiniMap &minimap;       // CHudManager (Application +0x4c) +0x88
    // The MiniMap's ASprite (huds.bsprite, CHudManager's sprite): the AnimObject +0 sprite of every marker.
    const RetailSprite &minimapSprite;
};

class RetailMenuMapWorldHost final : public RetailMenuMapHost {
  public:
    explicit RetailMenuMapWorldHost(RetailMenuMapOwners owners);

    void screenDimensions(int32_t &width, int32_t &height) override;
    RetailMapVector playerPosition() override;
    RetailMapVector playerDirection() override;
    bool playerInVehicle() override;
    RetailMapVector vehiclePosition() override;
    RetailMapVector vehicleDirection() override;
    std::vector<RetailMenuTouch> touches() override;
    std::vector<std::pair<int32_t, bool>> trackedObjects() override;
    void updateTrackedFrame(int32_t object) override;

  private:
    RetailPlayerObject &player(const char *read);
    RetailCharacterVehicle &vehicle(const char *read);
    RetailMenuMapOwners o;
};
