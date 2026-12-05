#include "world_host_sound.h"

#include "world_host_hud.h"

// OG-199 (K12): see world_host_sound.h. Every body here is the original statement sequence over the
// one RetailAudio (SoundManager); nothing is buffered or duplicated.

std::int32_t RetailWorldSound::playBracketed(std::int32_t id, bool loop) {
    // e.g. Weapon::playDrySound 0x330a05: getInstance; strb 1, [sm, #0x8c]; playEx(id, NULL, loop,
    // 1.0f, 0, true, 1.0f, NULL) 0x352b69; strb 0, [sm, #0x8c]. playEx returns 1 whether or not flag 2
    // let it reach nativePlaySoundBig (RetailAudio::play is that gate and the bus gain).
    auto &sm = o.audio;
    sm.setUnknown140(true);
    sm.play(static_cast<unsigned>(id), loop, 1.0f);
    sm.setUnknown140(false);
    return 1;
}

// ---- facade rows
void RetailWorldSound::characterPlaySound(std::int32_t id) { playBracketed(id, false); }
void RetailWorldSound::combatPlaySound(std::int32_t id) { playBracketed(id, false); }
void RetailWorldSound::rocketPlaySound(std::int32_t id) { playBracketed(id, false); }
void RetailWorldSound::rocketObjectPlaySound(std::int32_t id) { playBracketed(id, false); }
void RetailWorldSound::weaponPlaySound(std::int32_t id) { playBracketed(id, false); }
void RetailWorldSound::aiCombatPlaySound(std::int32_t id) { playBracketed(id, false); }

bool RetailWorldSound::vehicleIsSoundPlaying(std::int32_t id) { return o.audio.isSoundPlaying(id); } // 0x352c3d
std::int32_t RetailWorldSound::vehiclePlaySound(std::int32_t id, bool loop, bool) { return playBracketed(id, loop); }

void RetailWorldSound::vehicleStopSoundChannel(std::int32_t id, std::int32_t, std::int32_t) {
    // SoundManager::stop(id, channel, fade) 0x353375: flag 2, nativeStopSoundBig(id); channel and fade
    // are not read on Android.
    o.audio.stop(static_cast<unsigned>(id));
}

void RetailWorldSound::vehicleSetSoundSourcePosition(std::int32_t id, std::int32_t channel,
                                                     const RetailVehiclePoint &position) {
    o.audio.setSourcePos(id, channel, position); // 0x35294d (Vehicle::_processAIFlags 0x312642, siren 241)
}

void RetailWorldSound::setListener(const RetailCameraVector &position, const RetailCameraVector &lookAt,
                                   const RetailCameraVector &up) {
    o.audio.setListenerPos(position, lookAt, up); // CameraManager::update 0x3327d4 -> 0x352841
}

// ---- RetailWorldWeaponSound
void RetailWorldSound::playWeaponSound(std::int32_t id) { playBracketed(id, false); }

// ---- RetailVehicleSceneSound
CarSoundCallbacks &RetailWorldSound::carSoundCallbacks() { return o.audio.carSoundCallbacks(); }
void RetailWorldSound::stop(std::int32_t id, std::int32_t, std::int32_t) { o.audio.stop(static_cast<unsigned>(id)); }
std::int32_t RetailWorldSound::radioStationIndex() { return o.audio.radioStationIndex(); } // +0x34
void RetailWorldSound::stopRadio() { o.audio.stopRadio(); }                                // 0x353389

// ---- RetailPlayerSoundPart
void RetailWorldSound::playSound(std::int32_t sound, bool loop) { playBracketed(sound, loop); }
void RetailWorldSound::stopSound(std::int32_t sound) { o.audio.stop(static_cast<unsigned>(sound)); } // stop(s, -1, 0)

// ---- RetailWorldMissionSound
void RetailWorldSound::stop(std::int32_t sound) { o.audio.stop(static_cast<unsigned>(sound)); } // stop(s, -1, 0)
void RetailWorldSound::playPriorityAudio(std::int32_t sound) {
    // 0x3537cd: getInstance()->beginCutscene() 0x3533b9; playEx(sound, NULL, false, 1.0f, 0, true, 1.0f,
    // soundEndCallback) (the callback is ignored by the Android playEx). No +0x8c bracket.
    o.audio.playPriority(static_cast<unsigned>(sound), false);
}
void RetailWorldSound::play(std::int32_t sound, bool loop) { playBracketed(sound, loop); }
void RetailWorldSound::unloadAllSounds() {
    // nativeUnloadAllSounds 0x2d232d: CallStaticVoidMethod(GLMediaPlayer.unloadAllSounds), whose
    // unloadSoundBig(i) releases every MediaPlayer (MISSIONS.md "nativeUnloadAllSounds (OG-149)"): a
    // released player is an erased media voice, RetailAudio::stopAll (nativeStopAllSounds; its flag-2
    // gate is always set: init sets it, unInit 0x352785 is empty).
    o.audio.stopAll();
}

// ---- RetailWorldAiSound
void RetailWorldSound::playCombatSfx(std::int32_t id) { playBracketed(id, false); } // NPC::triggerCombatSFX

// ---- RetailNpcSoundPart
void RetailWorldSound::playSound(std::int32_t id) { playBracketed(id, false); } // RetailCharacterHost::playSound

// ---- RetailVehicleRadioHost rows
void RetailWorldSound::radioHudHide() { o.hud().hide(); }
void RetailWorldSound::radioHudShow() { o.hud().show(); }
bool RetailWorldSound::radioInCinematic() { return o.inCinematic(); }
void RetailWorldSound::radioUpdateCarSounds(RetailVehicle &vehicle) {
    // Vehicle::UpdateCarSounds 0x30822d reads the vehicle's +468 engine pitch speed and +368 gear.
    const auto state = vehicle.state();
    o.vehicleScene().updateCarSounds(vehicle, state.enginePitchSpeed, state.gear);
}

void RetailWorldVehicleRadioHost::hudHide() { sound.radioHudHide(); }
void RetailWorldVehicleRadioHost::hudShow() { sound.radioHudShow(); }
bool RetailWorldVehicleRadioHost::inCinematic() { return sound.radioInCinematic(); }
void RetailWorldVehicleRadioHost::updateCarSounds() { sound.radioUpdateCarSounds(vehicle); }
