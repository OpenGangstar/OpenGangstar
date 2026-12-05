#include "menu_runtime_map.h"

#include "retail_character.h"
#include "retail_minimap.h"
#include "retail_player_object.h"
#include "retail_sprite.h"

#include "TouchScreenBase.h"
#include "win32_touch.h"

#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
RetailMapVector vector(const RetailActorHeadingPoint &p) { return {p[0], p[1], p[2]}; }
} // namespace

RetailMenuMapWorldHost::RetailMenuMapWorldHost(RetailMenuMapOwners owners) : o(std::move(owners)) {}

RetailPlayerObject &RetailMenuMapWorldHost::player(const char *read) {
    if (auto *p = o.player ? o.player() : nullptr)
        return *p;
    throw std::logic_error(std::string("RetailMenuMapHost::") + read +
                           ": PlayerTest::GetPlayer 0x300dc9 is NULL before GS3DStuff::load step 9 built the Player "
                           "(the original dereferences it).");
}

RetailCharacterVehicle &RetailMenuMapWorldHost::vehicle(const char *read) {
    // initMap / updateMarkers test getVehicle (vt+0x1c) for NULL and call the vehicle only when it is set.
    if (auto seat = player(read).getVehicle())
        return *seat;
    throw std::logic_error(std::string("RetailMenuMapHost::") + read +
                           ": PlayerTest::getVehicle 0x301231 is NULL (the original reads the vehicle only after "
                           "testing it).");
}

// Application::GetScreenDimensions 0x2d483d (initMap 0x2e7180: width into sp+0x48, height into sp+0x4c).
void RetailMenuMapWorldHost::screenDimensions(int32_t &width, int32_t &height) {
    if (!o.screenDimensions)
        throw std::logic_error("RetailMenuMapHost::screenDimensions: Application::GetScreenDimensions 0x2d483d has no "
                               "owner bound.");
    const auto size = o.screenDimensions();
    width = size[0];
    height = size[1];
}

// PlayerTest +4 vt+0x30 LevelObject::GetPosition 0x31684d.
RetailMapVector RetailMenuMapWorldHost::playerPosition() { return vector(player("playerPosition").getPosition()); }

// PlayerTest +4 vt+0x3c LevelObject::GetFront 0x31782d.
RetailMapVector RetailMenuMapWorldHost::playerDirection() { return vector(player("playerDirection").getFront()); }

// PlayerTest vt+0x1c PlayerTest::getVehicle 0x301231.
bool RetailMenuMapWorldHost::playerInVehicle() { return player("playerInVehicle").getVehicle() != nullptr; }

// Vehicle vt+0x30 LevelObject::GetPosition 0x31684d.
RetailMapVector RetailMenuMapWorldHost::vehiclePosition() { return vector(vehicle("vehiclePosition").getPosition()); }

// Vehicle vt+0x3c LevelObject::GetFront 0x31782d.
RetailMapVector RetailMenuMapWorldHost::vehicleDirection() { return vector(vehicle("vehicleDirection").getFront()); }

// MenuManager::updateMap 0x2e6ff2..0x2e70fa: getTouchIDList (vt+0x54), each id's getFirstTouchPoint (vt+0x44)
// and getTouchPoint (vt+0x40), in list order.
std::vector<RetailMenuTouch> RetailMenuMapWorldHost::touches() {
    auto &screen = o.touchScreen;
    const TouchIDList list = screen.getTouchIDList();
    std::vector<RetailMenuTouch> out;
    for (unsigned i = 0; i < list.count; ++i) {
        const long id = list.ids[i];
        const Point2D<short> *first = screen.getFirstTouchPoint(id);
        if (!first)
            throw std::logic_error("RetailMenuMapHost::touches: TouchScreenBase::getFirstTouchPoint 0x34c479 of touch id " +
                                   std::to_string(id) + " is NULL (MenuManager::updateMap dereferences it at 0x2e7022).");
        const Point2D<short> *current = screen.getTouchPoint(id);
        if (!current)
            throw std::logic_error("RetailMenuMapHost::touches: TouchScreenBase::getTouchPoint 0x34c44d of touch id " +
                                   std::to_string(id) + " is NULL (MenuManager::_scrollMap / _zoomMap dereference it).");
        out.push_back({static_cast<int32_t>(id), current->x, current->y, first->x, first->y});
    }
    return out;
}

// MiniMap +0x3c list (0x2e6a40..0x2e6a54): every node's +0x10 flag, in list order.
std::vector<std::pair<int32_t, bool>> RetailMenuMapWorldHost::trackedObjects() {
    std::vector<std::pair<int32_t, bool>> out;
    int32_t index = 0;
    for (const auto &entry : o.minimap.tracked)
        out.emplace_back(index++, entry.animate);
    return out;
}

// AnimObject::UpdateFrame 0x3495b1 on the node's +0xc AnimObject (0x2e6a64..0x2e6a66).
void RetailMenuMapWorldHost::updateTrackedFrame(int32_t object) {
    auto &tracked = o.minimap.tracked;
    if (object < 0 || static_cast<size_t>(object) >= tracked.size())
        throw std::out_of_range("RetailMenuMapHost::updateTrackedFrame: MiniMap +0x3c entry " + std::to_string(object) +
                                " is not in the tracking list.");
    std::next(tracked.begin(), object)->marker.update(o.minimapSprite);
}
