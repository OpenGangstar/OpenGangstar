#pragma once

// OG-607: the K25 body of the car button's no-door exit, CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee
// (both doors' canGoToPoint false), as one function over a narrow host. The world session
// (RetailWorldControlsFoot::exitVehicleToSidewalk, world_host_controls_foot.cpp) and CityRender both run
// these statements; each answers the host methods from its own state. Every method of the base throws
// "unbound host" naming its callee: a host that does not answer a statement is refused, never skipped.
//
// The statements (llvm-objdump --mcpu=arm1136jf-s on libsanangeles.so, in order):
//   0x32e20c  p = PlayerTest::GetPlayer()
//   0x32e216  p->stopDriving(MovingOut (7), true)                                  stopDriving
//   0x32e220  material = *MATERIAL_TYPE_SIDEWALK (GOT 0x970; ldrh at 0x32e226)       sidewalkMaterial
//   0x32e22e  position = (handler +8) vt+0x30 GetPosition                           vehiclePosition
//   0x32e248  destination = PhysicAttributes::GetRandomDestination(material, triangle,
//             position, 0, 0) 0x31aa5d (triangle: output only)                     randomDestination
//   0x32e256  (p +4) vt+0x40 SetPosition(destination)                               setPosition
//   0x32e258..0x32e2aa  q = quaternion(0, 0, 0, 1).rotationFromTo((0, 0, 1), (p +0x14) vt+0x38
//             getAbsoluteTransformation words +0x20..+0x28); (p +4) vt+0x48 SetRotation(q * vt+0x34
//             GetRotation())                                                        alignRotationToSceneUp
//   0x32e2ae  triangle read back (ldrh)
//   0x32e2bc  (p +4) vt+0x30 GetPosition                                            playerPosition
//   0x32e2c6  (p +0x1c)->Init(material, triangle, that position) 0x3200f9           initPhysicAttributes
//   0x32e2d2  destination.Z = (p +0x1c)->GetHeight(destination, 0, false) 0x31ff49  physicHeight
//   0x32e2e0  (p +4) vt+0x40 SetPosition(destination)                               setPosition
//   0x32e2e8  p->_SetTarget(NULL, true) 0x301261                                    clearTarget
//   0x32e2ee  (p +4)->goToIdle() 0x2f1cfd                                           goToIdle

#include <array>
#include <cstdint>

using RetailSidewalkExitPoint = std::array<float, 3>;

class RetailCarButtonSidewalkExitHost {
  public:
    virtual ~RetailCarButtonSidewalkExitHost() = default;
    // PlayerTest::stopDriving(state, left) 0x304701 on GetPlayer() (0x32e216: 7, true).
    virtual void stopDriving(std::int32_t state, bool left);
    // PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970), read after stopDriving.
    virtual std::uint16_t sidewalkMaterial();
    // CDrivingControlHandler +8 vt+0x30 GetPosition (the Vehicle the handler drives), read after stopDriving.
    virtual RetailSidewalkExitPoint vehiclePosition();
    // PhysicAttributes::GetRandomDestination(material, triangle&, position, minimum, maximum) 0x31aa5d.
    virtual RetailSidewalkExitPoint randomDestination(std::uint16_t material, std::uint16_t &triangle,
                                                      const RetailSidewalkExitPoint &position, float minimum,
                                                      float maximum);
    // (GetPlayer() +4) vt+0x40 SetPosition.
    virtual void setPosition(const RetailSidewalkExitPoint &position);
    // 0x32e258..0x32e2aa: SetRotation(rotationFromTo((0, 0, 1), the scene node's absolute Z axis) * GetRotation()).
    virtual void alignRotationToSceneUp();
    // (GetPlayer() +4) vt+0x30 GetPosition.
    virtual RetailSidewalkExitPoint playerPosition();
    // (GetPlayer() +0x1c) PhysicAttributes::Init(material, triangle, position) 0x3200f9.
    virtual void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                                      const RetailSidewalkExitPoint &position);
    // (GetPlayer() +0x1c) PhysicAttributes::GetHeight(position, 0, false) 0x31ff49.
    virtual float physicHeight(const RetailSidewalkExitPoint &position);
    // PlayerTest::_SetTarget(NULL, true) 0x301261.
    virtual void clearTarget();
    // Character::goToIdle 0x2f1cfd on GetPlayer() +4.
    virtual void goToIdle();
};

// CDrivingControlHandler::onEvent 0x32e20c..0x32e2ee: the statements above, in order, on `host`.
void retailCarButtonExitToSidewalk(RetailCarButtonSidewalkExitHost &host);
