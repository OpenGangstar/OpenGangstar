#include "menu_runtime_map.h"
#include "menu_runtime_fx.h" // retailMenuAchievement
#include "retail_achievements.h"

#include "retail_character.h"
#include "retail_minimap.h"
#include "retail_player_object.h"
#include "retail_sprite.h"
#include "retail_libgcc.h"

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

// ---------------------------------------------------------------- OG-478: the in-game pause map

RetailMenuInGameMap::RetailMenuInGameMap(RetailMenuInGameMapOwners owners)
    : o(std::move(owners)), host(o.world) {}

template <class Step> void RetailMenuInGameMap::run(Step step) {
    // Map +0x0 getSize, +0x4 rotation, +0x8 scale, +0xc / +0x10 offset, +0x14 / +0x18 pixel, +0x1c..+0x28 clip,
    // +0x2c..+0x38 bounds; TargetMarker +0xc angle, +0x10 / +0x14 position, +0x18 enabled.
    RetailMenuMapState map;
    map.textureWidth = static_cast<int32_t>(o.map.textureWidth);
    map.textureHeight = static_cast<int32_t>(o.map.textureHeight);
    map.rotation = o.map.rotation;
    map.scale = o.map.scale;
    map.offsetX = o.map.offset[0];
    map.offsetY = o.map.offset[1];
    map.viewX = o.map.pixel[0];
    map.viewY = o.map.pixel[1];
    map.source = o.map.clip;
    map.worldMinX = o.map.minX;
    map.worldMinY = o.map.minY;
    map.worldMaxX = o.map.maxX;
    map.worldMaxY = o.map.maxY;
    RetailMapMarker marker{o.targetMarker.angle, o.targetMarker.x, o.targetMarker.y, o.targetMarker.enabled};
    RetailMenuMapView view(host, map, marker);
    view.view = o.fields;
    step(view);
    o.fields = view.view;
    o.map.rotation = map.rotation;
    o.map.scale = map.scale;
    o.map.offset = {map.offsetX, map.offsetY};
    o.map.pixel = {map.viewX, map.viewY};
    o.map.clip = map.source;
    o.targetMarker.angle = marker.heading;
    o.targetMarker.x = marker.x;
    o.targetMarker.y = marker.y;
    o.targetMarker.enabled = marker.visible;
}

void RetailMenuInGameMap::initMap() { run([](RetailMenuMapView &view) { view.initMap(); }); }
void RetailMenuInGameMap::updateMap() { run([](RetailMenuMapView &view) { view.updateMap(); }); }
void RetailMenuInGameMap::updateMarkers() { run([](RetailMenuMapView &view) { view.updateMarkers(); }); }
void RetailMenuInGameMap::cleanupMap() { o.targetMarker.enabled = true; }

void retailMenuDrawMap(const RetailMenuMap &fields, const RetailMapState &map, RetailMiniMap &minimap,
                       const RetailTargetMarker &targetMarker, const RetailSprite &sprite, int32_t wantedLevel,
                       const std::function<RetailMinimapObject(uint64_t)> &object, RetailHudDrawList &out) {
    RetailMenuMapState scaled;
    scaled.textureWidth = static_cast<int32_t>(map.textureWidth);
    scaled.textureHeight = static_cast<int32_t>(map.textureHeight);
    scaled.scale = map.scale;
    const auto size = retailMapScaledSize(scaled); // Map::getScaledSize 0x2e6565
    for (auto &entry : minimap.tracked) {
        if (!object) throw std::logic_error("MenuManager::_drawMap 0x2e6ab1 has tracked objects but no object source.");
        const auto value = object(entry.object);
        if (value.category == 13 && !value.itemUnlocked) continue;                                // Shop::unlocked
        if (value.category == 15 && value.itemKind == 3 && (wantedLevel <= 0 || !value.itemUnlocked)) continue;
        const int32_t x = retailF2iz(static_cast<float>(size[0]) *
                                     ((value.position.x - map.minX) / (map.maxX - map.minX)));
        const float yFraction = static_cast<float>(size[1]) * ((-value.position.y - map.minY) / (map.maxY - map.minY));
        if (x < fields.left) continue;
        const int32_t y = retailF2iz(yFraction);
        if (y < fields.top || x > fields.right || y > fields.bottom) continue;
        entry.marker.x = static_cast<float>(fields.screenOffset - fields.left + x);
        entry.marker.y = static_cast<float>(y - fields.top);
        entry.marker.z = 0.0f;
        entry.marker.draw(sprite, out);
    }
    targetMarker.draw(sprite, out);
}

RetailMenuInGameBinding::RetailMenuInGameBinding(RetailMenuInGameOwners owners, RetailMenuInGameMap &map)
    : o(std::move(owners)), map(map) {}

int32_t RetailMenuInGameBinding::missionState() {
    if (!o.missionState) throw std::logic_error("RetailMenuInGameHost::missionState: Mission::getState 0x335c99 is unbound.");
    return o.missionState();
}

int32_t RetailMenuInGameBinding::lastObjectiveText() {
    if (!o.lastObjectiveText)
        throw std::logic_error("RetailMenuInGameHost::lastObjectiveText: Mission::getLastObjectiveText 0x335c35 is unbound.");
    return o.lastObjectiveText();
}

std::vector<uint32_t> RetailMenuInGameBinding::availableMissionScripts() {
    if (!o.availableMissionScripts)
        throw std::logic_error("RetailMenuInGameHost::availableMissionScripts: ScriptManager::getAvailableMissionScripts "
                               "0x33fc01 is unbound.");
    return o.availableMissionScripts();
}

std::optional<RetailMenuMissionRecord> RetailMenuInGameBinding::scriptMission(uint32_t script) {
    if (!o.scriptMission)
        throw std::logic_error("RetailMenuInGameHost::scriptMission: Mission::mission 0x335c19 is unbound.");
    return o.scriptMission(script);
}

int32_t RetailMenuInGameBinding::achievementCount() {
    if (!o.achievements)
        throw std::logic_error("RetailMenuInGameHost::achievementCount: AchievementManager is unbound.");
    const auto count = o.achievements().achievementCount();
    if (count > 0x7fffffffu) throw std::length_error("AchievementManager::s_achievementCount exceeds an int.");
    return static_cast<int32_t>(count);
}

RetailMenuAchievement RetailMenuInGameBinding::achievement(int32_t id) {
    if (!o.achievements)
        throw std::logic_error("RetailMenuInGameHost::achievement: AchievementManager is unbound.");
    return retailMenuAchievement(o.achievements(), id);
}

int32_t RetailMenuInGameBinding::statCount() {
    if (!o.achievements)
        throw std::logic_error("RetailMenuInGameHost::statCount: AchievementManager is unbound.");
    return retailMenuStatCount(o.achievements());
}

RetailMenuStat RetailMenuInGameBinding::stat(int32_t id) {
    if (!o.achievements)
        throw std::logic_error("RetailMenuInGameHost::stat: AchievementManager is unbound.");
    return retailMenuStat(o.achievements(), id);
}

void RetailMenuInGameBinding::startMissionScript(uint32_t script) {
    if (!o.startMissionScript)
        throw std::logic_error("RetailMenuInGameHost::startMissionScript: Widgets::Mission::OnEvent 0x2ed215's start "
                               "(PlayerTest::teleportTo 0x304895, ScriptManager::missionSkipFadeOut) is unbound.");
    o.startMissionScript(script);
}

void RetailMenuInGameBinding::finishReviveAnims() {
    if (!o.finishReviveAnims)
        throw std::logic_error("RetailMenuInGameHost::finishReviveAnims: ScriptManager::finishReviveAnims 0x33d0f1 is "
                               "unbound.");
    o.finishReviveAnims();
}

void RetailMenuInGameBinding::quitToMainMenu() {
    if (!o.quitToMainMenu)
        throw std::logic_error("RetailMenuInGameHost::quitToMainMenu: Menus::Map::Update's quit is unbound.");
    o.quitToMainMenu();
}

// OG-481: the world rows of Menus::ServiceCorruption and the Menus::OptionGameSettings cheats; an unbound row throws.
namespace {
template <typename F> const F &bound(const F &owner, const char *row) {
    if (!owner) throw std::logic_error(std::string("RetailMenuInGameHost::") + row + " is unbound.");
    return owner;
}
} // namespace

int32_t RetailMenuInGameBinding::wantedLevel() { return bound(o.world.wantedLevel, "wantedLevel (WantedLevelManager +8)")(); }
void RetailMenuInGameBinding::setWantedLevel(int32_t level) {
    bound(o.world.setWantedLevel, "setWantedLevel (WantedLevelManager +8 store)")(level);
}
void RetailMenuInGameBinding::processWantedLevel() {
    bound(o.world.processWantedLevel, "processWantedLevel (WantedLevelManager::_processWantedLevel 0x342e05)")();
}
int32_t RetailMenuInGameBinding::playerCash() { return bound(o.world.playerCash, "playerCash (PlayerTest +0x1a4)")(); }
void RetailMenuInGameBinding::subPlayerCash(int32_t amount) {
    bound(o.world.subPlayerCash, "subPlayerCash (PlayerTest::subCash 0x30189d)")(amount);
}
bool RetailMenuInGameBinding::playerDamageDisabled() {
    return bound(o.world.playerDamageDisabled, "playerDamageDisabled (PlayerTest +0x17e)")();
}
void RetailMenuInGameBinding::setPlayerDamageDisabled(bool value) {
    bound(o.world.setPlayerDamageDisabled, "setPlayerDamageDisabled (PlayerTest +0x17e store)")(value);
}
bool RetailMenuInGameBinding::ammoUnlimited() {
    return bound(o.world.ammoUnlimited, "ammoUnlimited (WeaponManager::areAmmoUnlimited 0x331131)")();
}
void RetailMenuInGameBinding::setAmmoUnlimited(bool value) {
    bound(o.world.setAmmoUnlimited, "setAmmoUnlimited (WeaponManager::unlimitedAmmo 0x331129)")(value);
}
bool RetailMenuInGameBinding::richAsCroesus() {
    return bound(o.world.richAsCroesus, "richAsCroesus (PlayerTest::isRichAsCroesus 0x300de5)")();
}
void RetailMenuInGameBinding::setRichAsCroesus(bool value) {
    bound(o.world.setRichAsCroesus, "setRichAsCroesus (PlayerTest::richAsCroesus 0x300ddd)")(value);
}
void RetailMenuInGameBinding::unlockAllWeapons() {
    bound(o.world.unlockAllWeapons, "unlockAllWeapons (WeaponManager::unlockAllWeapons 0x331451)")();
}
void RetailMenuInGameBinding::lockAllWeapons() {
    bound(o.world.lockAllWeapons, "lockAllWeapons (WeaponManager::lockAllWeapons 0x3319a1)")();
}
void RetailMenuInGameBinding::reachRunningCommand(int32_t command) {
    bound(o.world.reachRunningCommand, "reachRunningCommand (ScriptManager::reachRunningCommand 0x33d271)")(command);
}
void RetailMenuInGameBinding::rewindRunningScripts() {
    bound(o.world.rewindRunningScripts, "rewindRunningScripts (ScriptManager::rewindRunningScripts 0x33ec05)")();
}
void RetailMenuInGameBinding::resetGame(bool skipAutomaticScripts, int32_t scriptId) {
    bound(o.world.resetGame, "resetGame (ScriptManager::resetGame 0x33ed95)")(skipAutomaticScripts, scriptId);
}
// OG-483: the shop rows.
int32_t RetailMenuInGameBinding::weaponLimitedTo() {
    return bound(o.world.weaponLimitedTo, "weaponLimitedTo (WeaponManager::getWeaponLimitedTo 0x3311d1)")();
}
int32_t RetailMenuInGameBinding::playerContext() {
    return bound(o.world.playerContext, "playerContext (PlayerTest +0x1ac)")();
}
int32_t RetailMenuInGameBinding::playerArmor() {
    return bound(o.world.playerArmor, "playerArmor (PlayerTest +0x1fc[+0x1ac])")();
}
void RetailMenuInGameBinding::setPlayerArmor(int32_t value) {
    bound(o.world.setPlayerArmor, "setPlayerArmor (PlayerTest +0x1fc[+0x1ac] store)")(value);
}
int32_t RetailMenuInGameBinding::playerHealth() {
    return bound(o.world.playerHealth, "playerHealth (Character::getHealth 0x2f1475)")();
}
int32_t RetailMenuInGameBinding::playerMaxHealth() {
    return bound(o.world.playerMaxHealth, "playerMaxHealth (Character::getMaxHealth 0x2f146d)")();
}
void RetailMenuInGameBinding::setPlayerHealth(int32_t value) {
    bound(o.world.setPlayerHealth, "setPlayerHealth (PlayerTest +0xe0 store)")(value);
}
void RetailMenuInGameBinding::unlockAndSwitchWeapon(int32_t index) {
    bound(o.world.unlockAndSwitchWeapon,
          "unlockAndSwitchWeapon (WeaponManager::unlockWeapon 0x331665, CHudManager::switchWeapon 0x323d19)")(index);
}
void RetailMenuInGameBinding::rentVehicle(int32_t metatype) {
    bound(o.world.rentVehicle, "rentVehicle (Menus::ServiceCarRental::Update 0x2eb12d)")(metatype);
}
void RetailMenuInGameBinding::popApplicationState() {
    bound(o.world.popApplicationState, "popApplicationState (StateMachine::popState 0x2d63f9)")();
}
