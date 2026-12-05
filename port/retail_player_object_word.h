#pragma once

// OG-255: a PlayerTest object word, the LevelObject pointer the original Player holds: Character +188
// (the Vehicle, getVehicle 0x301231 `ldr r0, [r4, #0xc0]` on PlayerTest), +312 (nearVehicle),
// +316 (lastUsedVehicle, setLastUsedVehicle 0x301ebd `str r5, [r4, #0x13c]`), +368 (moveToTarget,
// onTargetReached 0x3017b1 -> justStoleCar 0x301759 `ldr r1, [r5, #0x170]`), the Vehicle +0x2b8 driver
// and GS3DStuff::s_vehicle. The original compares the pointers (setVehicle 0x301f1e `cmp r3, r6`) and
// never reads a LevelObject name through them, so the native word is an identity, not a name:
// SpawnGameObject 0x315a15 deletes the name of every object it spawns, and a spawned (traffic) Vehicle
// is held exactly like a placed one.
//
// The word is issued by the host that owns the objects (the production Player's
// RetailPlayerObjectWords, retail_player_object.h: one word per shared-ownership identity of a
// GameObjectManager LevelObject; a test host's own objects). The empty word is the original NULL.

#include <cstdint>

class RetailPlayerObjectWord {
  public:
    constexpr RetailPlayerObjectWord() = default;
    constexpr explicit RetailPlayerObjectWord(std::uint64_t identity) : value(identity) {}

    constexpr std::uint64_t id() const { return value; }
    constexpr explicit operator bool() const { return value != 0; }
    void reset() { value = 0; } // the original `= 0` store

    friend constexpr bool operator==(RetailPlayerObjectWord a, RetailPlayerObjectWord b) { return a.value == b.value; }
    friend constexpr bool operator!=(RetailPlayerObjectWord a, RetailPlayerObjectWord b) { return a.value != b.value; }

  private:
    std::uint64_t value = 0;
};
