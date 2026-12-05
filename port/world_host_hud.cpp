#include "world_host_hud.h"

#include "TouchScreenBase.h"
#include "retail_audio.h"
#include "retail_controls.h"
#include "retail_player.h"
#include "menu_runtime_fx.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_text.h"
#include "retail_weapon.h"

#include <stdexcept>
#include <string>

// ---------------------------------------------------------------- the session Player read
std::optional<std::int32_t> RetailWorldHudSessionPlayer::vehicleMetatype()
{
    // PlayerTest::GetPlayer() then vt+0x1c (getVehicle) on it: NULL faults in the original.
    if (!player)
        throw RetailPlayerNullDereference("CDrivingHud::show 0x323142: PlayerTest::GetPlayer() is NULL (getVehicle vt+0x1c).");
    // PlayerTest::getVehicle 0x301231 is the Character vehicle (+0xbc), the RetailPlayer object word (OG-255).
    const auto vehicle = player->carState().vehicle;
    if (!vehicle) return std::nullopt;
    return host().metatype(vehicle); // LevelObject::GetMetatype 0x316a51
}

std::int32_t RetailWorldHudPlayer::weaponType()
{
    throw std::logic_error("CHudManager::sniping 0x323ad4: PlayerTest::GetPlayer() vt+0x20 getWeapon and "
                           "Weapon::getWeaponType 0x330355 have no Player read in this RetailWorldHudPlayer.");
}

std::int32_t RetailWorldHudSessionPlayer::weaponType()
{
    if (!player)
        throw RetailPlayerNullDereference("CHudManager::sniping 0x323ad4: PlayerTest::GetPlayer() is NULL (getWeapon vt+0x20).");
    const RetailWeapon *weapon = player->getWeapon(); // PlayerTest::getWeapon 0x301745
    if (!weapon)
        throw RetailPlayerNullDereference("CHudManager::sniping 0x323ade: Weapon::getWeaponType 0x330355 of a NULL "
                                          "PlayerTest::getWeapon() (WeaponManager::getCurrentWeapon).");
    return weapon->weaponType(); // Weapon +0x34
}

// ---------------------------------------------------------------- OG-141 the touch components' input
std::int32_t RetailWorldHudInput::touchInitiatedIn(const std::array<float, 4> &region)
{
    return RetailControlHudScreen(screen).touchInitiatedIn(region);
}

std::int32_t RetailWorldHudInput::touchIn(const std::array<float, 4> &region)
{
    return RetailControlHudScreen(screen).touchIn(region);
}

std::int32_t RetailWorldHudInput::swipeDirection(std::int32_t id) { return screen.getSwipeDirection(id); }

void RetailWorldHudInput::clearTouchPoint(std::int32_t id) { screen.clearTouchPoint(id); }

void RetailWorldHudInput::raiseVirtualButton(std::int32_t action, std::int32_t buttonType)
{
    if (!events)
        throw std::logic_error("EventManager::raise 0x35494d (EvVirtualButton): Application +0x38 EventManager has no "
                               "resolver in this RetailWorldHudInput.");
    events().raise(RetailVirtualButtonEvent(action, buttonType));
}

std::uint32_t RetailWorldHudInput::soundFlags() { return audio.managerFlags(); }
std::int32_t RetailWorldHudInput::radioStation() { return audio.radioStationIndex(); }
void RetailWorldHudInput::lastRadioStation() { audio.lastRadioStation(); }
void RetailWorldHudInput::nextRadioStation() { audio.nextRadioStation(); }

std::string RetailWorldHudInput::formatAmount(std::int32_t amount, bool html, bool currency)
{
    if (!strings)
        throw std::logic_error("StringManager::formatAmount 0x34b3c5 (Cash::drawCash 0x327a71): Application +0x44 "
                               "StringManager is not bound to this RetailWorldHudInput (bindStrings).");
    return strings->formatAmount(amount, html, currency);
}

std::vector<std::int32_t> RetailWorldHudInput::touchIds() { return RetailControlHudScreen(screen).touchIds(); }

// ---------------------------------------------------------------- OG-141b the menu reads
std::int32_t RetailWorldHudMenuBinding::depth() { return menu.getDepth(); }

// MenuManager::isCurrentState 0x2e4239: MenuFX::GetState(name) == GetCurrentState() (menu_runtime_fx.h).
bool RetailWorldHudMenuBinding::isCurrentState(const char *name) {
    return retailMenuIsCurrentState(menu.renderFx().menuFXStack(), name);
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

RetailHudElement *RetailWorldHudControlBinding::controlElement(std::uint16_t slot)
{
    switch (slot) {
    case hudAnalogStick: return &stick;
    case hudWheel: return &wheel;
    case hudSlide80: return &slide80;
    case hudSlide84: return &slide84;
    default: return nullptr;
    }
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

// ---------------------------------------------------------------- OG-277
void RetailWorldHud::sniping()
{
    // CDrivingHud::hide (activeHud vt+4 when the driving HUD is active) makes the accelerometer call.
    drivingHidden();
    retail.sniping([this]() { return player.weaponType(); });
}

void RetailWorldHud::blink(std::int32_t element)
{
    if (static_cast<std::uint32_t>(element) > 6)
        return; // `cmp r1, #6; bhi`
    struct Target {
        std::uint16_t slot;
        bool force;
    };
    static const std::vector<Target> targets[7] = {
        {{hudAnalogStick, false}},
        {{hudSlide84, false}, {hudWheel, false}},
        {{hudSlide80, false}, {hudButton52, false}, {hudButton60, false}, {hudButton56, false}, {hudButton64, false}},
        {{hudAttack, false}},
        {{hudEnterCar, true}},
        {{hudEnterShop, true}},
        {{hudWeaponSelector, false}, {hudWeaponSelectorExtra, false}},
    };
    // Resolve every component first: a control object this binding lacks throws before any blink.
    std::vector<std::pair<RetailHudElement *, bool>> elements;
    for (const auto &target : targets[element]) {
        RetailHudElement *component = retail.component(target.slot);
        if (!component) component = controls.controlElement(target.slot);
        if (!component)
            throw std::logic_error("CHudManager::blink(" + std::to_string(element) +
                                   ") 0x323705: HudElement::blink 0x328819 of CHudManager +" +
                                   std::to_string(target.slot) + " (" + retailHudComponent(target.slot).className +
                                   "): the HUD control binding holds no such object.");
        elements.emplace_back(component, target.force);
    }
    for (const auto &[component, force] : elements)
        component->blink(true, force);
}

void RetailWorldHud::reshowDriving()
{
    // drivingHud vt+8 isVisible; vt+4 CDrivingHud::hide 0x323301; vt+0 CDrivingHud::show 0x3230ad (its flag-4
    // Player read and its flag-23 accelerometer store).
    if (!retail.drivingHudVisible()) return;
    drivingHidden();
    retail.hideDrivingHud();
    std::optional<std::int32_t> metatype;
    if (retail.drivingFlags() & 16u) metatype = player.vehicleMetatype();
    retail.showDrivingHud(metatype);
    drivingShown();
}

void RetailWorldHud::setThrottleMode(std::int32_t mode)
{
    retail.storeThrottleMode(mode);
    reshowDriving();
}

void RetailWorldHud::setSteeringMode(std::int32_t mode)
{
    if (const auto throttle = retail.storeSteeringMode(mode)) setThrottleMode(*throttle); // GOT 0x4b4344
    reshowDriving();
}

// ---------------------------------------------------------------- OG-141b CHudManager::update
void RetailWorldHud::update(double elapsedMs)
{
    retail.updateManager(elapsedMs, [this](std::uint16_t slot) { return controls.controlElement(slot); });
    // 0x324578: activeHud == drivingHud, then activeHud vt+8 isVisible.
    if (!retail.drivingActive() || !retail.isVisible()) return;
    if (!menuReads)
        throw std::logic_error("CHudManager::update 0x324592: MenuManager::getInstance (getDepth 0x2e465d / "
                               "isCurrentState 0x2e4239) is not bound to this RetailWorldHud (bindMenu).");
    const std::uint32_t before = retail.drivingFlags(); // `ldr r4, [+0xc, #8]`
    // retailDrivingHudMenuFlags is the flag edit; the original reads getDepth a second time before
    // isCurrentState("BlockingTutorial") (0x324616), and a second 0 leaves the flags.
    RetailDrivingMenuFlags edit{before, false};
    const std::int32_t depth = menuReads->depth();
    if (depth == 0) edit = retailDrivingHudMenuFlags(before, 0, false);
    else if (menuReads->depth() != 0)
        edit = retailDrivingHudMenuFlags(before, depth, menuReads->isCurrentState("BlockingTutorial"));
    retail.setDrivingFlags(edit.flags);
    if (!edit.reshow) return;
    // activeHud vt+4 (CDrivingHud::hide 0x323301), then vt+0 (CDrivingHud::show 0x3230ad).
    drivingHidden();
    retail.hideDrivingHud();
    std::optional<std::int32_t> metatype;
    if (retail.drivingFlags() & 16u) metatype = player.vehicleMetatype();
    retail.showDrivingHud(metatype);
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
