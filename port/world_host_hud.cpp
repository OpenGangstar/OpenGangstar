#include "world_host_hud.h"

#include "retail_controls.h"
#include "retail_player.h"
#include "retail_player_object.h"

#include <stdexcept>

// ---------------------------------------------------------------- the session Player read
std::optional<std::int32_t> RetailWorldHudSessionPlayer::vehicleMetatype()
{
    // PlayerTest::GetPlayer() then vt+0x1c (getVehicle) on it: NULL faults in the original.
    if (!player)
        throw RetailPlayerNullDereference("CDrivingHud::show 0x323142: PlayerTest::GetPlayer() is NULL (getVehicle vt+0x1c).");
    // PlayerTest::getVehicle 0x301231 is the Character vehicle (+0xbc), the RetailPlayer name store.
    const auto &vehicle = player->carState().vehicle;
    if (!vehicle) return std::nullopt;
    return host().metatype(*vehicle); // LevelObject::GetMetatype 0x316a51
}

// ---------------------------------------------------------------- the control objects
void RetailWorldHudControlBinding::analogStickMode(std::int32_t mode)
{
    if (mode != RetailAnalogStick::horizontalMode && mode != RetailAnalogStick::bothAxes)
        throw std::invalid_argument("CHudManager passes AnalogStick::Mode0 or Mode2 only.");
    stick.switchMode(static_cast<RetailAnalogStick::Mode>(mode));
}

void RetailWorldHudControlBinding::enableAccelerometer()
{
    handler.accelerometer = true; // CControlManager +8 drivingHandler +16
}

void RetailWorldHudControlBinding::disableAccelerometer()
{
    handler.disableAccelerometer();
}

// ---------------------------------------------------------------- CHudManager
RetailWorldHud::RetailWorldHud(RetailHud &hud, bool &inCutscene, RetailWorldHudPlayer &playerRead,
                               RetailWorldHudControls &controlObjects)
    : retail(hud), cutscene(inCutscene), player(playerRead), controls(controlObjects)
{
}

void RetailWorldHud::drivingShown()
{
    if (retail.drivingActive() && retail.isVisible() && (retail.drivingFlags() & (1u << 23)))
        controls.enableAccelerometer();
}

void RetailWorldHud::drivingHidden()
{
    if (retail.drivingActive() && (retail.drivingFlags() & (1u << 23))) controls.disableAccelerometer();
}

std::optional<std::int32_t> RetailWorldHud::showVehicleMetatype()
{
    // CDrivingHud::show 0x3230ad reaches the Player only for flag bit 4 (0x323142); CWalkingHud::show
    // reads nothing outside the HUD.
    if (!retail.drivingActive() || !(retail.activeFlags() & 16u)) return std::nullopt;
    return player.vehicleMetatype();
}

void RetailWorldHud::show()
{
    cutscene = false; // bIsInCutscene (0x3235b2..0x3235be)
    retail.show(showVehicleMetatype());
    drivingShown();
}

void RetailWorldHud::hide()
{
    drivingHidden();
    retail.hide();
}

void RetailWorldHud::walking()
{
    // CHudManager::walking 0x323b00: the old IHud's hide (CDrivingHud::hide's bit-23 call), the
    // switch, AnalogStick::switchMode(Mode2), then CWalkingHud::show when the HUD was visible.
    drivingHidden();
    retail.walking();
    controls.analogStickMode(RetailAnalogStick::bothAxes);
}

void RetailWorldHud::driving()
{
    // CHudManager::driving 0x323b34: wasVisible = activeHud->isVisible(); activeHud->hide();
    // activeHud = drivingHud; ...; if (wasVisible) drivingHud->show(). The Player read belongs to
    // that show, so it is made only when the HUD was visible and the driving flags ask for it.
    drivingHidden();
    std::optional<std::int32_t> metatype;
    if (retail.isVisible() && (retail.drivingFlags() & 16u)) metatype = player.vehicleMetatype();
    retail.driving(metatype);
    controls.analogStickMode(RetailAnalogStick::horizontalMode);
    drivingShown();
}

RetailWeaponManager &RetailWorldHud::manager() const
{
    if (!weapons)
        throw std::logic_error("CHudManager::switchWeapon / Ammo::draw2d: Application +0x50 WeaponManager is not bound "
                               "(the world session creates it at step 9).");
    return *weapons;
}

void RetailWorldHud::switchWeapon()
{
    retailHudSwitchWeapon(manager(), *this);
}

void RetailWorldHud::switchWeapon(std::int32_t id)
{
    retailHudSwitchWeapon(manager(), *this, id);
}

std::optional<RetailHudWeaponAmmo> RetailWorldHud::ammoWeapon() const
{
    const RetailWeaponState *weapon = retail.ammo.weapon;
    if (!weapon) return std::nullopt;
    RetailHudWeaponAmmo out;
    out.ammoType = weapon->ammoType();
    if (out.ammoType == -1 || out.ammoType == 6) return out; // Ammo::draw2d stops after the transform
    out.reserve = manager().getAmmo(out.ammoType, RetailWeaponAmmo::anyContext);
    out.clip = weapon->clip();
    return out;
}
