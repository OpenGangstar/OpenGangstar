#pragma once

// OG-199 (HOST_INVENTORY.md cluster K12): the production SoundManager / CSound / CarSounds / radio
// part of the world hosts. The original reaches one SoundManager (SoundManager::getInstance 0x2d40cd,
// application lifetime); natively that object is the application's RetailAudio (retail_audio.h), and
// RetailWorldSound is the world session's single K12 host over it: it holds no audio state of its own
// (every word it reads or writes is RetailAudio's), so each K12 interface below is a view of that one
// SoundManager. The session takes the RetailAudio as an owner input (RetailWorldSessionOwners::audio)
// and composes one RetailWorldSound (RetailWorldSession::sound()).
//
// The 30 K12 rows and their implementation (AUDIO.md "OG-199"):
//
//   RetailAiCombatSfxHost::playSound / RetailWorldAiSound::playCombatSfx (NPC::triggerCombatSFX)
//   RetailCharacterHost::playSound / RetailNpcSoundPart::playSound
//   RetailCharacterCombatHost::combatPlaySound
//   RetailRocketHost::playSound / RetailRocketObjectHost::playSound
//   RetailWeaponHost::playSound / RetailWorldWeaponSound::playWeaponSound
//                            the caller bracket SoundManager +0x8c = true; playEx(id, NULL, false, 1.0f,
//                            0, true, 1.0f, NULL) 0x352b69; +0x8c = false (playBracketed). playEx gates
//                            on flag 2 and calls nativePlaySoundBig(id, 1.0f * bus, false): RetailAudio::play
//   RetailPlayerHost::playSound / stopSound (RetailPlayerSoundPart)
//                            the same bracket with the caller's loop / SoundManager::stop(id, -1, 0)
//                            0x353375 (flag 2, nativeStopSoundBig): RetailAudio::stop
//   RetailVehicleHost::isSoundPlaying       SoundManager::isSoundPlaying(int) 0x352c3d
//   RetailVehicleHost::stopSoundChannel     SoundManager::stop(id, channel, fade) 0x353375 (channel and
//                                           fade unused on Android)
//   RetailVehicleHost::setSoundSourcePosition  SoundManager::setSourcePos 0x35294d (the CSound slot's
//                                           vt+0x18 SetPosition 0x350905, an Android `bx lr`)
//   RetailCameraHost::setListener           SoundManager::setListenerPos 0x352841 (a `bx lr` on Android)
//   RetailVehicleRadioHost::hudHide / inCinematic / updateCarSounds  RetailWorldVehicleRadioHost:
//                            CHudManager::hide 0x323d68 (the session's K11 RetailWorldHud),
//                            ScriptManager::isInCinematic 0x33d04d (the session's ScriptManager),
//                            Vehicle::UpdateCarSounds 0x30822d of that vehicle (the session's K08 part);
//                            hudShow is the K11 row (CHudManager::show 0x3235b0) of the same host
//   CarSoundCallbacks::isSoundPlaying / play / stop / setPitch / setVolume
//                            SoundManager::isSoundPlayingCallback 0x35397d / playSoundCallback 0x353901 /
//                            stopSoundCallback 0x3538c9 / setPitchCallback 0x35384d / setVolumeCallback
//                            0x35387d: RetailAudio::carSoundCallbacks() (what Vehicle::
//                            RegisterCarSoundsCallbacks 0x3083a5 installs; carSoundCallbacks() below)
//   RetailSoundSlotHost (10 CSound / pool rows)  RetailAudio's own slot host (retail_audio.cpp
//                            RetailAudio::SlotHost): playerVolume is nativeSetVolumeBig; the CSound
//                            virtuals and the CStaticSoundsPool / CStreamingPool calls need a CSound,
//                            and the Android SoundManager has none (init 0x352775 only sets flag 2 and
//                            builds no pool; _getReadySound 0x353095 has no caller): they throw.
//
// The other K12 callees the world hosts reach are here too: K08's carSoundCallbacks / stop / radio
// pair (RetailVehicleSceneSound: SoundManager +0x34 and stopRadio 0x353389) and K30's Mission.cpp
// sound calls (RetailWorldMissionSound: stop, playPriorityAudio 0x3537cd, the bracketed playEx and
// nativeUnloadAllSounds 0x2d232d).

#include "retail_ai.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_radio.h"
#include "retail_vehicle.h"
#include "world_host_ai.h"
#include "world_host_mission.h"
#include "world_host_npc.h"
#include "world_host_player.h"
#include "world_host_vehicle_scene.h"
#include "world_host_weapon.h"

#include <array>
#include <cstdint>
#include <functional>

class RetailWorldHud;

// The session parts the K12 radio host reaches (resolved per call: they exist only once the session
// does). All outlive the host.
struct RetailWorldSoundOwners {
    RetailAudio &audio;                                    // SoundManager::getInstance (the application's)
    std::function<RetailWorldHud &()> hud;                 // K11 CHudManager (Application +0x4c)
    std::function<bool()> inCinematic;                     // ScriptManager::isInCinematic 0x33d04d
    std::function<RetailWorldVehicleScene &()> vehicleScene; // K08: Vehicle::UpdateCarSounds 0x30822d
};

class RetailWorldSound final : public RetailWorldWeaponSound,
                               public RetailVehicleSceneSound,
                               public RetailPlayerSoundPart,
                               public RetailWorldMissionSound,
                               public RetailWorldAiSound,
                               public RetailNpcSoundPart {
  public:
    explicit RetailWorldSound(const RetailWorldSoundOwners &owners) : o(owners) {}
    RetailWorldSound(const RetailWorldSound &) = delete;
    RetailWorldSound &operator=(const RetailWorldSound &) = delete;

    RetailAudio &audio() { return o.audio; }
    const RetailWorldSoundOwners &owners() const { return o; }

    // SoundManager +0x8c = true; playEx(id, NULL, loop, 1.0f, 0, true, 1.0f, NULL) 0x352b69;
    // +0x8c = false. playEx returns true (1).
    std::int32_t playBracketed(std::int32_t id, bool loop);

    // ---- the K12 rows of other clusters' facades (the facade owners forward to these)
    void characterPlaySound(std::int32_t id);           // RetailCharacterHost::playSound (K17)
    void combatPlaySound(std::int32_t id);              // RetailCharacterCombatHost::combatPlaySound (K18)
    void rocketPlaySound(std::int32_t id);              // RetailRocketHost::playSound (K16)
    void rocketObjectPlaySound(std::int32_t id);       // RetailRocketObjectHost::playSound(rocket, id) (K16)
    void weaponPlaySound(std::int32_t id);              // RetailWeaponHost::playSound (K14)
    void aiCombatPlaySound(std::int32_t id);            // RetailAiCombatSfxHost::playSound (K21)
    bool vehicleIsSoundPlaying(std::int32_t id);        // RetailVehicleHost::isSoundPlaying (K08)
    // RetailVehicleHost::playSound: the bracketed playEx(id, NULL, loop, 1.0f, 0, flag, 1.0f, NULL) (the
    // Android playEx does not read `flag`); returns playEx's 1 (the channel Vehicle::playSiren keeps).
    std::int32_t vehiclePlaySound(std::int32_t id, bool loop, bool flag);
    void vehicleStopSoundChannel(std::int32_t id, std::int32_t channel, std::int32_t fadeMs);
    void vehicleSetSoundSourcePosition(std::int32_t id, std::int32_t channel, const RetailVehiclePoint &);
    void setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                     const RetailCameraVector &up);    // RetailCameraHost::setListener (K24)
    // The RetailVehicleRadioHost rows (RetailWorldVehicleRadioHost forwards to these).
    void radioHudHide();                                // Application::GetHudManager()->hide() 0x323d68
    void radioHudShow();                                // CHudManager::show 0x3235b0 (the K11 row)
    bool radioInCinematic();                            // ScriptManager::isInCinematic 0x33d04d
    void radioUpdateCarSounds(RetailVehicle &);         // Vehicle::UpdateCarSounds 0x30822d (+468, +368)

    // ---- RetailWorldWeaponSound (K14)
    void playWeaponSound(std::int32_t id) override;
    // ---- RetailVehicleSceneSound (K08)
    CarSoundCallbacks &carSoundCallbacks() override;   // RetailAudio's SoundManager callbacks
    void stop(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) override; // SoundManager::stop
    std::int32_t radioStationIndex() override;         // SoundManager +0x34
    void stopRadio() override;                         // SoundManager::stopRadio 0x353389
    // ---- RetailPlayerSoundPart (K04)
    void playSound(std::int32_t sound, bool loop) override;
    void stopSound(std::int32_t sound) override;
    // ---- RetailWorldMissionSound (K30)
    void stop(std::int32_t sound) override;            // SoundManager::stop(sound, -1, 0)
    void playPriorityAudio(std::int32_t sound) override; // playPriorityAudio(sound, false) 0x3537cd
    void play(std::int32_t sound, bool loop) override; // the bracketed playEx
    void unloadAllSounds() override;                   // nativeUnloadAllSounds 0x2d232d
    // ---- RetailWorldAiSound (K21)
    void playCombatSfx(std::int32_t id) override;
    // ---- RetailNpcSoundPart (K17 NPC host)
    void playSound(std::int32_t id) override;

  private:
    RetailWorldSoundOwners o;
};

// RetailVehicleRadioHost of one vehicle (Vehicle::onCameraEnter 0x30a379 / _cleanupSounds 0x3090e9 as
// RetailVehicleRadio runs them) over the session's parts. hudShow is the K11 row of this host.
class RetailWorldVehicleRadioHost final : public RetailVehicleRadioHost {
  public:
    RetailWorldVehicleRadioHost(RetailWorldSound &sound, RetailVehicle &vehicle) : sound(sound), vehicle(vehicle) {}
    void hudHide() override;         // Application::GetHudManager()->hide() 0x323d68
    void hudShow() override;         // CHudManager::show 0x3235b0 (K11)
    bool inCinematic() override;     // ScriptManager::isInCinematic 0x33d04d
    // Vehicle::UpdateCarSounds 0x30822d of this vehicle (its engine pitch speed +468 and gear +368).
    void updateCarSounds() override;

  private:
    RetailWorldSound &sound;
    RetailVehicle &vehicle;
};
