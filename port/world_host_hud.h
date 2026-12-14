#pragma once

// OG-189 (cluster K11, HOST_INVENTORY.md): the CHudManager part of the production world hosts. The
// world hosts reach the HUD manager as Application::GetInstance()->GetHudManager() (Application
// +0x4c). RetailWorldHud is that object for the world: it binds the native RetailHud (retail_hud.h,
// OG-123/121/124 and OG-189), the bIsInCutscene word CHudManager::show clears, the Player read
// CDrivingHud::show makes, and the WeaponManager (Application +0x50) CHudManager::switchWeapon reads.
//
// It is a part in the HOST_INVENTORY.md sense: the facade owners of the interfaces these methods
// belong to forward to it. The K11 methods and their implementation here:
//
//   RetailCharacterCombatHost::hitWarning(i)      hitWarning(i)            (K18 facade)
//   RetailPlayerHost::switchHudWeapon()           switchWeapon()           (K07 facade; the original
//                                                 call is CHudManager::switchWeapon() 0x3238ac at
//                                                 PlayerTest::updateCarInteraction 0x304304)
//   RetailPlayerObjectHost::hudIsNearShop / hudNearShop / hudNotNearShop
//                                                 isNearShop / nearShop / notNearShop (K05 facade)
//   RetailVehicleRadioHost::hudShow               show()                   (K12 facade)
//   RetailWeaponHost::toggleWeaponSelector        toggleWeaponSelector     (K14 facade)
//   RetailWeaponManagerHost::toggleWeaponSelector toggleWeaponSelector     (K14 facade)
//   RetailWeaponHud::setWeaponAnim / setAmmoWeapon  this class (RetailWeaponHud's only implementation)
//   RetailPlayerWeaponHost::hudSwitchWeapon() / (int)  switchWeapon() / switchWeapon(int) (K14 facade)
//
// The other HUD callees the world hosts reach have their implementation here too: K04's
// hudSwitchWeapon(int) / hudShowCash / retroEffect (PlayerTest::switchContext 0x301a75, reached by the
// load at step 9), hudWalking (K04 / K07 / K44: CHudManager::walking 0x323b00), driving, hide /
// isVisible (K30 / K40), toggleRadio (K40), isWeaponVisible (K29), nearCar / notNearCar.
//
// Application ownership (vulkan.cpp, OG-151): the application owns one RetailHud (CHudManager is
// application-lifetime: Application::Init) and one RetailWorldHud over it. vulkan.cpp CityRender
// keeps its own duplicates of RetailHud members until OG-151 replaces them (HUD.md "OG-189"):
// CityRender::wantedMeter is RetailHud::wanted, hudMessage is RetailHud::message172, retailMinimap /
// retailMap / retailTargetMarker are RetailHud::minimap() / map() / targetMarker(), hudVisible is
// RetailHud::isVisible() (show / hide through RetailWorldHud), scriptInCutscene is the bIsInCutscene
// word borrowed here.

#include "retail_hud.h"
#include "retail_weapon_manager.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Ammo::draw2d 0x325f95's reads of an Ammo +0x38 `weapon` (RetailHud::Frame::weapon): Weapon::getAmmoType 0x330359,
// WeaponManager::getAmmo(type, -1) 0x331409 and Weapon::getClip 0x330361; nullopt for a NULL weapon. getAmmo runs only
// for ammo types other than -1 and 6 (Ammo::draw2d stops before the reserve for those). OG-497: shared by
// RetailWorldHud::ammoWeapon and CityRender's walking HUD Ammo.
// `manager` gives Application +0x50 when getAmmo is reached.
std::optional<RetailHudWeaponAmmo> retailHudAmmoWeapon(const RetailWeaponState *weapon,
                                                       const std::function<RetailWeaponManager &()> &manager);

class RetailAnalogStick;
class RetailAudio;
class RetailMenuManager;
class RetailStringManager;
class RetailDrivingControlHandler;
class RetailEventManager;
class TouchScreenBase;
class RetailSlideControl;
class RetailWheel;
class RetailPlayerHost;
class RetailPlayerObject;

// The two control objects the IHud transitions reach outside the HUD component table:
//   * CHudManager +36 AnalogStick::switchMode 0x326341 (CHudManager::walking 0x323b00: Mode2,
//     driving 0x323b34: Mode0), after the old IHud's hide and before the new one's show;
//   * CControlManager +8 (CDrivingControlHandler) for CDrivingHud flag bit 23: CDrivingHud::show
//     0x3230ad stores drivingHandler +16 = true, CDrivingHud::hide 0x323301 calls
//     CDrivingControlHandler::disableAccelerometer 0x32d945.
class RetailWorldHudControls {
  public:
    virtual ~RetailWorldHudControls() = default;
    virtual void analogStickMode(std::int32_t mode) = 0; // 0 horizontal (driving), 2 both axes (walking)
    virtual void enableAccelerometer() = 0;
    virtual void disableAccelerometer() = 0;
    // OG-277: the HudElement part of the CHudManager control components CHudManager::blink 0x323705
    // reaches outside the HUD table: +0x24 AnalogStick, +0x28 Wheel, +0x50 / +0x54 SlideControl.
    // nullptr: this binding holds no such object (RetailWorldHud::blink then throws naming it).
    virtual RetailHudElement *controlElement(std::uint16_t) { return nullptr; }
};

// The production binding over the native retail_controls objects (retail_controls.h RetailAnalogStick and
// RetailDrivingControlHandler).
class RetailWorldHudControlBinding final : public RetailWorldHudControls {
  public:
    // OG-277: CHudManager +0x24 AnalogStick(sprite, 0, 1), +0x28 Wheel(sprite, 115), +0x50
    // SlideControl(sprite, 100, 101, 1) and +0x54 SlideControl(sprite, 102, 103, 0).
    RetailWorldHudControlBinding(RetailAnalogStick &stick, RetailWheel &wheel, RetailSlideControl &slide80,
                                 RetailSlideControl &slide84, RetailDrivingControlHandler &handler)
        : stick(stick), wheel(wheel), slide80(slide80), slide84(slide84), handler(handler) {}
    void analogStickMode(std::int32_t mode) override;
    void enableAccelerometer() override;
    void disableAccelerometer() override;
    RetailHudElement *controlElement(std::uint16_t slot) override;

  private:
    RetailAnalogStick &stick;
    RetailWheel &wheel;
    RetailSlideControl &slide80, &slide84;
    RetailDrivingControlHandler &handler;
};

// OG-141: the production RetailHudInput the CHudManager touch components (RetailHud::bindInput) call:
//   touchInitiatedIn / touchIn      Application +0x2c TouchScreenBase vt+0x38 / vt+0x3c (the original,
//                                   Win32-patched TouchScreenBase, through retail_controls RetailControlHudScreen)
//   swipeDirection / clearTouchPoint  TouchScreenBase::getSwipeDirection (vt+0x50) / clearTouchPoint 0x34c3b9
//   raiseVirtualButton              Application +0x38 EventManager::raise 0x35494d of EvVirtualButton
//                                   (RetailVirtualButtonEvent), resolved per call: the native EventManager is the
//                                   world session host's (an empty resolver throws)
//   soundFlags / radioStation / lastRadioStation / nextRadioStation
//                                   SoundManager (RetailAudio) +0x38 / +0x34, lastRadioStation 0x353a35 /
//                                   nextRadioStation 0x353a55
//   formatAmount (OG-141b)          Application +0x44 StringManager::formatAmount 0x34b3c5 (retail_text.h
//                                   RetailStringManager, bindStrings; unbound throws). OG-407: the world session
//                                   binds the application's (RetailWorldSessionOwners::strings)
//   touchIds (OG-141b)              TouchScreenBase vt+0x54 getTouchIDList (RetailControlHudScreen)
class RetailWorldHudInput final : public RetailHudInput {
  public:
    RetailWorldHudInput(TouchScreenBase &screen, std::function<RetailEventManager &()> events, RetailAudio &audio)
        : screen(screen), events(std::move(events)), audio(audio) {}
    void bindStrings(const RetailStringManager *value) { strings = value; }
    std::int32_t touchInitiatedIn(const std::array<float, 4> &region) override;
    std::int32_t touchIn(const std::array<float, 4> &region) override;
    std::int32_t swipeDirection(std::int32_t id) override;
    void clearTouchPoint(std::int32_t id) override;
    void raiseVirtualButton(std::int32_t action, std::int32_t buttonType) override;
    std::uint32_t soundFlags() override;
    std::int32_t radioStation() override;
    void lastRadioStation() override;
    void nextRadioStation() override;
    std::string formatAmount(std::int32_t amount, bool html, bool currency) override;
    std::vector<std::int32_t> touchIds() override;

  private:
    TouchScreenBase &screen;
    std::function<RetailEventManager &()> events;
    RetailAudio &audio;
    const RetailStringManager *strings = nullptr;
};

// OG-141b: the MenuManager reads of CHudManager::update 0x324399's driving-HUD menu rule.
class RetailWorldHudMenu {
  public:
    virtual ~RetailWorldHudMenu() = default;
    virtual std::int32_t depth() = 0;                    // MenuManager::getDepth 0x2e465d
    virtual bool isCurrentState(const char *name) = 0;   // MenuManager::isCurrentState 0x2e4239
};

// The production binding over the application RetailMenuManager. isCurrentState 0x2e4239 compares
// MenuFX::GetState(name) with MenuFX::GetCurrentState() (pointers): retailMenuIsCurrentState over the host's
// MenuManager +0xbc MenuFX stack (RetailMenuHost::menuFXStack).
class RetailWorldHudMenuBinding final : public RetailWorldHudMenu {
  public:
    explicit RetailWorldHudMenuBinding(RetailMenuManager &menu) : menu(menu) {}
    std::int32_t depth() override;
    bool isCurrentState(const char *name) override;

  private:
    RetailMenuManager &menu;
};

// The read CDrivingHud::show 0x3230ad makes for flag bit 4 (the radio button +128):
// PlayerTest::GetPlayer() (0x300dc8), its vt+0x1c getVehicle and, for a vehicle, LevelObject::GetMetatype
// 0x316a50. nullopt: no vehicle. With no Player the original dereferences NULL: implementations throw
// RetailPlayerNullDereference (retail_player.h).
class RetailWorldHudPlayer {
  public:
    virtual ~RetailWorldHudPlayer() = default;
    virtual std::optional<std::int32_t> vehicleMetatype() = 0;
    // OG-277 CHudManager::sniping 0x323ad4: PlayerTest::GetPlayer(), vt+0x20 getWeapon, then
    // Weapon::getWeaponType 0x330355. A read without a Player binding throws (default).
    virtual std::int32_t weaponType();
};

// The session's Player (GS3DStuff::playerTest, RetailWorldSession::player()): the Character vehicle
// (+0xbc, the RetailPlayer name store RetailPlayerObject::getVehicle resolves) and its metatype through
// RetailPlayerHost::metatype (LevelObject::GetMetatype 0x316a51).
class RetailWorldHudSessionPlayer final : public RetailWorldHudPlayer {
  public:
    RetailWorldHudSessionPlayer(const std::shared_ptr<RetailPlayerObject> &player, RetailPlayerHost &host)
        : player(player), host([&host]() -> RetailPlayerHost & { return host; }) {}
    // OG-239: the Player's host resolved at the read. The world session builds its HUD before the
    // step-9 Player host (RetailWorldPlayerHost borrows this HUD's K11 adapter), so it passes the
    // host's lookup; the read happens only with a Player, after step 9.
    RetailWorldHudSessionPlayer(const std::shared_ptr<RetailPlayerObject> &player,
                                std::function<RetailPlayerHost &()> host)
        : player(player), host(std::move(host)) {}
    std::optional<std::int32_t> vehicleMetatype() override;
    std::int32_t weaponType() override; // PlayerTest::getWeapon 0x301745 (NULL player / weapon throw)

  private:
    const std::shared_ptr<RetailPlayerObject> &player;
    std::function<RetailPlayerHost &()> host;
};

// OG-398: CHudManager (Application +0x4c) as Preferences reaches it: the +0x18 steering / +0x1c throttle words
// (Preferences::SampleAndSave 0x34395a / 0x34396a) and CHudManager::setSteeringMode 0x2ebd29 / setThrottleMode
// 0x2ebc9d (Preferences::LoadAndApply blocks 0 / 1). RetailWorldHud is it with a world; RetailApplicationHud
// (retail_application.h) is the application's RetailHud without one.
class RetailHudModes {
  public:
    virtual ~RetailHudModes() = default;
    virtual std::int32_t steeringMode() const = 0;
    virtual std::int32_t throttleMode() const = 0;
    virtual void setSteeringMode(std::int32_t mode) = 0;
    virtual void setThrottleMode(std::int32_t mode) = 0;
};

class RetailWorldHud final : public RetailWeaponHud, public RetailHudModes {
  public:
    // `inCutscene` is the bIsInCutscene byte (0x4b67b0; vulkan.cpp CityRender::scriptInCutscene).
    RetailWorldHud(RetailHud &hud, bool &inCutscene, RetailWorldHudPlayer &player, RetailWorldHudControls &controls);

    // Application +0x50. The original creates it in Application::Init, before any HUD call; the
    // native RetailWorldSession builds it at step 9 (world_session.h), so the application binds it
    // then. switchWeapon before that throws (no WeaponManager exists to read).
    void bindWeaponManager(RetailWeaponManager *manager) { weapons = manager; }
    // OG-141b: MenuManager::getInstance for CHudManager::update's driving-HUD menu rule (nullptr unbinds; the rule
    // then throws when it runs).
    void bindMenu(RetailWorldHudMenu *value) { menuReads = value; }

    // OG-141b CHudManager::update(double) 0x324399 (the CHudManager IUpdatable): RetailHud::updateManager (radio
    // +0x54 bit 0, then, unlocked, the resetElements routing pass with the control objects of
    // RetailWorldHudControls::controlElement), then, while the active IHud is the driving one and visible, the menu
    // rule: getDepth() == 0 sets bits 0x1000000 | 0x10; otherwise a second getDepth() != 0 and
    // !isCurrentState("BlockingTutorial") clear them. A change of bit 24 runs the driving IHud's hide (vt+4) and
    // show (vt+0) with their bit-23 accelerometer and bit-4 Player reads.
    void update(double elapsedMs);
    void lock() { retail.lock(); }                    // CHudManager::lock 0x3235e5
    void unlock() { retail.unlock(); }                // CHudManager::unlock 0x3235ed
    bool isLocked() const { return retail.isLocked(); } // CHudManager::isLocked 0x3235f5

    // ---- CHudManager
    void show();                       // 0x3235b0: bIsInCutscene = false; activeHud->show()
    void hide();                       // 0x323d68
    void walking();                    // 0x323b00 (CHudManager::walking reshows through show())
    void driving();                    // 0x323b34
    bool isVisible() const { return retail.isVisible(); } // 0x3235d4
    bool isNearShop() const { return retail.isNearShop(); } // 0x323a44
    void nearShop() { retail.nearShop(); }                  // 0x323a74
    void notNearShop() { retail.notNearShop(); }            // 0x323a5c
    void nearCar() { retail.nearCar(); }                    // 0x323aa4
    void notNearCar() { retail.notNearCar(); }              // 0x323a8c
    void toggleWeaponSelector(bool show) { retail.toggleWeaponSelector(show); } // 0x3236e8
    bool isWeaponVisible() const { return retail.isWeaponVisible(); }          // 0x323634
    // CHudManager::switchWeapon() 0x3238ac / switchWeapon(int) 0x323d18: retailHudSwitchWeapon
    // (retail_weapon_manager.h) over the bound WeaponManager and this RetailWeaponHud.
    void switchWeapon();
    void switchWeapon(std::int32_t id);
    void showCash(bool show) { retail.showCash(show); }          // 0x3237e0
    void retroEffect(bool enabled) { retail.retroEffect(enabled); } // 0x3235fc
    void toggleRadio(bool enabled) { retail.toggleRadio(enabled); } // toggleRadioCB 0x3237bc
    // Character::shoot's store into CHudManager component168 timers[index] (HitWarning +0x38).
    void hitWarning(std::int32_t index) { retail.hitWarning.hit(index); }
    // OG-242: the CHudManager +152 SpyGauge calls (RetailHud's RetailSpyGaugeHud; the mission conditions
    // and the Script VM bind RetailHud itself, RetailMissionConditions::bindSpyGauge /
    // RetailMissionHooks::spyGauge).
    void showSpyGauge(bool show) { retail.showSpyGauge(show); }      // 0x323840
    void useSpyBGInSpyGauge() { retail.useSpyBGInSpyGauge(); }        // 0x323810
    void useDriveBadBGInSpyGauge() { retail.useDriveBadBGInSpyGauge(); } // 0x323820
    void useDriveWellBGInSpyGauge() { retail.useDriveWellBGInSpyGauge(); } // 0x323830
    // ---- OG-277
    // CHudManager::sniping 0x323abd: CDrivingHud::hide's accelerometer call when the driving HUD is the
    // one hidden, then RetailHud::sniping over the Player's weapon type (RetailWorldHudPlayer::weaponType).
    void sniping();
    // CHudManager::blink 0x323705: element > 6 (unsigned) returns; else HudElement::blink 0x328819 (true,
    // force) of 0: +0x24; 1: +0x54, +0x28; 2: +0x50, +0x34, +0x3c, +0x38, +0x40; 3: +0x4c; 4: +0x44 (force);
    // 5: +0x48 (force); 6: +0xb8, +0xbc. The control objects (+0x24, +0x28, +0x50, +0x54) come from
    // RetailWorldHudControls::controlElement; a missing one throws before any blink.
    void blink(std::int32_t element);
    // CHudManager +0x18 / +0x1c (Preferences::SampleAndSave 0x34395a / 0x34396a).
    std::int32_t steeringMode() const override { return retail.steeringMode(); }
    std::int32_t throttleMode() const override { return retail.throttleMode(); }
    // CHudManager::setThrottleMode 0x2ebc9d: RetailHud::storeThrottleMode, then the drivingHud reshow.
    void setThrottleMode(std::int32_t mode) override;
    // CHudManager::setSteeringMode 0x2ebd29: RetailHud::storeSteeringMode, its setThrottleMode call (the
    // whole of it, reshow included), then the drivingHud reshow.
    void setSteeringMode(std::int32_t mode) override;
    // Weapon::photo 0x330ef2: `strb 1, [(Application +0x4c) +0x74, #0x38]` (Background photoTaken).
    void setPhotoTaken() { retail.background.photoTaken = true; }
    // CControlManager::enterCar 0x32d3ca / 0x32d42c and CDrivingControlHandler::onEvent 0x32dd5a.
    void setRadioToggle(bool toggled) { retail.setRadioToggle(toggled); }
    bool radioToggleToggled() const { return retail.radioToggleToggled(); }

    // ---- RetailWeaponHud (the two calls CHudManager::switchWeapon makes)
    void setWeaponAnim(std::int32_t type) override { retail.weaponSelector.setWeaponAnim(type); } // +184 0x326fa0
    void setAmmoWeapon(RetailWeaponState *weapon) override { retail.ammo.setWeapon(weapon); }     // +156 0x325ed4

    // Ammo::draw2d 0x325f95's reads of Ammo +0x38 for RetailHud::Frame::weapon: Weapon::getAmmoType
    // 0x330359, WeaponManager::getAmmo(type, -1) 0x331409 and Weapon::getClip 0x330361. nullopt
    // while Ammo +0x38 is NULL. Ammo::draw2d reads the reserve only for ammo types other than -1 and
    // 6, so getAmmo runs only for those (WeaponManager unbound: throws).
    std::optional<RetailHudWeaponAmmo> ammoWeapon() const;

    RetailHud &hud() { return retail; }
    const RetailHud &hud() const { return retail; }

  private:
    std::optional<std::int32_t> showVehicleMetatype();
    void drivingShown();  // CDrivingHud::show's bit-23 store, after RetailHud::show / driving
    void drivingHidden(); // CDrivingHud::hide's bit-23 call, for the driving HUD about to hide
    void reshowDriving(); // drivingHud vt+8 isVisible, then vt+4 hide and vt+0 show
    RetailWeaponManager &manager() const;

    RetailHud &retail;
    bool &cutscene;
    RetailWorldHudPlayer &player;
    RetailWorldHudControls &controls;
    RetailWeaponManager *weapons = nullptr;
    RetailWorldHudMenu *menuReads = nullptr;
};
