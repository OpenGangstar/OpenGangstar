// OG-350: Character vehicle transitions (see retail_character_vehicle.h). Each statement keeps the original's
// order of calls and stores (llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so); the oracle trace checks it.
#include "retail_character_vehicle.h"

#include "retail_actor_heading.h"
#include "retail_scene.h"

namespace {
using T = RetailCharacterVehicleTransition;

// quaternion(0, 0, 0, 1).rotationFromTo((0, 0, 1), scene node vt+0x38 absolute words +0x20..+0x28) 0x2f03a1, then
// vt+0x48 SetRotation(q * vt+0x34 GetRotation()) (operator* 0x24eb35): exitVehicle 0x2f606c..0x2f60bc and
// hijacked 0x2f64e6..0x2f653c (vt+0x48 is loaded before GetRotation is called; neither is observable).
void alignToSceneUp(T &t) {
    const auto m = t.sceneAbsolute();
    const auto q = retailSceneRotationFromTo({0.f, 0.f, 1.f}, {m[8], m[9], m[10]});
    t.setRotation(retailActorQuaternionMultiply(q, t.getRotation()));
}
} // namespace

// ---------------------------------------------------------------- Vehicle animation selectors
std::int32_t retailVehicleRightThrownAnimation(T &t) { return t.isLowVehicle() ? 33 : 31; }
std::int32_t retailVehicleLeftThrownAnimation(T &t) { return t.isLowVehicle() ? 32 : 30; }
std::int32_t retailVehicleRightThrowAnimation(T &t) { return t.isLowVehicle() ? 29 : 27; }
std::int32_t retailVehicleLeftThrowAnimation(T &t) { return t.isLowVehicle() ? 28 : 26; }
// The eject selectors call isLowVehicle and ignore it (the clip is fixed).
std::int32_t retailVehicleRightEjectAnimation(T &t) { return static_cast<void>(t.isLowVehicle()), 8; }
std::int32_t retailVehicleLeftEjectAnimation(T &t) { return static_cast<void>(t.isLowVehicle()), 7; }
std::int32_t retailVehicleRightExitAnimation(T &t) { return t.isLowVehicle() ? 16 : 14; }
std::int32_t retailVehicleLeftExitAnimation(T &t) { return t.isLowVehicle() ? 15 : 13; }
std::int32_t retailVehicleRightCloseDoorFromInsideAnimation(T &t) { return t.isLowVehicle() ? 4 : 2; }
std::int32_t retailVehicleLeftCloseDoorFromInsideAnimation(T &t) { return t.isLowVehicle() ? 3 : 1; }
std::int32_t retailVehicleRightEnterAnimation(T &t) { return t.isLowVehicle() ? 12 : 10; }
std::int32_t retailVehicleLeftEnterAnimation(T &t) { return t.isLowVehicle() ? 11 : 9; }

// ---------------------------------------------------------------- 0x2f1921
void retailCharacterCloseVehicleDoorFromInside(T &t, bool left) {
    if (!t.hasVehicle()) // 0x2f192c
        return;
    if (left) {
        if (t.isDoorOpened(true)) { // 0x2f1936
            t.setAnimation(t.self(), retailVehicleLeftCloseDoorFromInsideAnimation(t), 1.0f, false, false, false);
            t.closeDoor(true); // 0x2f195c
        }
    } else if (t.isDoorOpened(false)) { // 0x2f1966
        // 0x2f197a: rootMotion / directional are `left` (0).
        t.setAnimation(t.self(), retailVehicleRightCloseDoorFromInsideAnimation(t), 1.0f, false, left, left);
        t.closeDoor(false); // 0x2f198c
    }
}

// ---------------------------------------------------------------- 0x2f3805
void retailCharacterPositionAtDoor(T &t, bool left) {
    if (!t.hasVehicle()) // 0x2f3820
        return;
    // 0x2f384a / 0x2f38e6: door dummy +0x140 (right) / +0x13c (left) vt+0x38, copied (memcpy 0x41).
    const auto m = t.doorAbsolute(left);
    const float x = m[12]; // [sp + 0x34]
    const float y = m[13]; // [sp + 0x38]
    // GOT +0x33c8 quaternion::operator=(CMatrix4), GOT +0x4130 set(0, 0, 0x40490fdb), GOT +0x4964 operator*.
    const auto rotation = retailActorQuaternionMultiply(retailSceneYawQuaternion(3.14159274f),
                                                        retailActorQuaternionFromMatrix(m));
    t.sceneSetRotation(rotation); // 0x2f38aa sceneNode vt+0xac
    // 0x2f38b4..0x2f38d4: y / 100 first, then x / 100 (`__aeabi_fdiv` 0x42c80000); angle 0.
    const float by = y / 100.0f;
    const float bx = x / 100.0f;
    t.setBodyXForm(bx, by, 0.0f);
}

// ---------------------------------------------------------------- 0x2f390d
void retailCharacterGetInVehicle(T &t, bool left) {
    if (!t.hasVehicle() || (t.flags240() & 0x10000u)) // 0x2f391c / 0x2f3928
        return;
    t.flags240() |= 0x10000u; // 0x2f3936
    t.removeCollisions();     // 0x2f3938
    t.immobilize();           // 0x2f393e
    if (left) {
        retailCharacterPositionAtDoor(t, true); // 0x2f394a
        if (t.driver()) {                       // 0x2f3954 +696
            t.flags240() |= 0x20000u;           // 0x2f3964
        } else {
            // 0x2f39b2: rootMotion 1, directional = the (NULL) driver word.
            t.setAnimation(t.self(), retailVehicleLeftEnterAnimation(t), t.entryAnimationScale(), false, true, false);
            t.setDriver(t.self()); // 0x2f39d2
        }
    } else {
        retailCharacterPositionAtDoor(t, false); // 0x2f396c
        t.setAnimation(t.self(), retailVehicleRightEnterAnimation(t), t.entryAnimationScale(), false, true, left);
        if (t.driver())               // 0x2f399a
            t.flags240() |= 0x40000u; // 0x2f39a8
        else
            t.setDriver(t.self()); // 0x2f39da
    }
}

// ---------------------------------------------------------------- 0x2f4cf9
void retailCharacterThrowOutDriver(T &t, bool left) {
    if (!t.hasVehicle()) // 0x2f4d0e
        return;
    const auto driver = t.driver(); // 0x2f4d16 (kept in r6)
    if (!driver)
        return;
    t.copyVehiclePhysicInfo();             // 0x2f4d30
    const bool driverIsPlayer = t.isPlayer(driver); // 0x2f4d36
    if (driverIsPlayer) {
        t.stop(); // 0x2f4d48 vt+0x70
        t.setAnimation(t.self(), retailVehicleLeftThrowAnimation(t), 1.0f, false, true, false);
        t.stopDriving(driver, 14, true); // 0x2f4d6e PlayerTest (driver - 4)
        return;
    }
    t.positionInVehicle(driver, left); // 0x2f4d78
    t.show(driver);                    // 0x2f4d7e
    if (left) {
        // 0x2f4da0 / 0x2f4dba: directional is the isPlayer result (0).
        t.setAnimation(t.self(), retailVehicleLeftThrowAnimation(t), 1.0f, false, true, driverIsPlayer);
        t.setAnimation(driver, retailVehicleLeftThrownAnimation(t), 1.0f, false, true, driverIsPlayer);
        t.setDriver(nullptr); // 0x2f4dca
    } else {
        t.positionInVehicle(t.self(), false); // 0x2f4dd4
        t.show(t.self());                     // 0x2f4dda
        t.openDoorFromInside(true);           // 0x2f4de4
        t.setAnimation(driver, retailVehicleLeftEjectAnimation(t), 1.0f, false, true, left);
        t.setDriver(t.self()); // 0x2f4e0e
    }
}

// ---------------------------------------------------------------- 0x2f4e19
void retailCharacterEjectFromVehicle(T &t, bool left) {
    if (!t.hasVehicle()) // 0x2f4e24
        return;
    t.copyVehiclePhysicInfo();            // 0x2f4e30
    t.positionInVehicle(t.self(), left);  // 0x2f4e38
    t.show(t.self());                     // 0x2f4e3e
    if (left) {
        t.setAnimation(t.self(), retailVehicleLeftEjectAnimation(t), 1.0f, false, true, false);
        t.openDoor(true); // 0x2f4ea0
    } else {
        t.positionInVehicle(t.self(), true); // 0x2f4e4a
        t.setAnimation(t.self(), retailVehicleRightEjectAnimation(t), 1.0f, false, true, left);
        t.openDoor(false); // 0x2f4e6e
    }
    t.setDriver(nullptr); // 0x2f4e78
}

// ---------------------------------------------------------------- 0x2f4ead
void retailCharacterGetOutOfVehicle(T &t, bool left, bool markExit) {
    if (!t.hasVehicle()) // 0x2f4ebc
        return;
    if (markExit)
        t.setExitMark();          // 0x2f4ec8 strb 1, +0x121
    t.hideHighlight();            // 0x2f4ed2 showHighlight(-1)
    t.flags240() |= 0x10000u;     // 0x2f4ede
    t.immobilize();               // 0x2f4ee2
    t.setExitPending(true);       // 0x2f4eec strb 1, +0x100
    t.flags240() &= 0xfffffbffu;  // 0x2f4ef8
    t.copyVehiclePhysicInfo();    // 0x2f4f02
    t.show(t.self());             // 0x2f4f08
    t.positionInVehicle(t.self(), left); // 0x2f4f10
    if (left) {
        t.setAnimation(t.self(), retailVehicleLeftExitAnimation(t), t.doorAnimationScale(), false, true, false);
        t.openDoorFromInside(true); // 0x2f4f7e
    } else {
        t.setAnimation(t.self(), retailVehicleRightExitAnimation(t), t.doorAnimationScale(), false, true, left);
        t.openDoorFromInside(false); // 0x2f4f3e
    }
    if (t.driver() == t.self()) // 0x2f4f4a / 0x2f4f8a (+188 and +696 re-read)
        t.setDriver(nullptr);   // 0x2f4f92
}

// ---------------------------------------------------------------- 0x2f4fed
void retailCharacterOpenVehicleDoor(T &t, bool left) {
    if (!t.hasVehicle()) // 0x2f4ffa
        return;
    t.immobilize(); // 0x2f4ffc
    if (t.isPlayer(t.driver())) // 0x2f5008 (the +696 word, NULL included)
        t.lockControls();       // 0x2f508c
    if (t.player() == t.self()) // 0x2f5010..0x2f501a GetPlayer() + 4
        t.lockControls();       // 0x2f50be
    if (left) {
        if (t.isDoorClosed(true)) { // 0x2f5056
            retailCharacterPositionAtDoor(t, true);
            t.setAnimation(t.self(), 22, 1.0f, false, false, false); // 0x2f507a
            t.openDoor(true);
        }
    } else if (t.isDoorClosed(false)) { // 0x2f5028
        retailCharacterPositionAtDoor(t, false);
        t.setAnimation(t.self(), 23, 1.0f, false, left, left); // 0x2f50ac
        t.openDoor(false);
    }
    if (const auto driver = t.driver()) {     // 0x2f5038
        t.positionInVehicle(driver, true);    // 0x2f5040
        t.show(t.driver());                   // 0x2f5046 (re-read)
    }
}

// ---------------------------------------------------------------- 0x2f50c9
void retailCharacterEnterVehicle(T &t, bool left, bool getIn, bool waitForDoor) {
    if (t.isDoorClosed(left)) { // 0x2f50d8 (Character +188 read without a test)
        retailCharacterOpenVehicleDoor(t, left);
        if (getIn)
            t.flags240() |= 0x60000u;  // 0x2f5126
        else if (waitForDoor)
            t.flags240() |= 0x100000u; // 0x2f5118
    } else if (getIn) {
        retailCharacterGetInVehicle(t, left); // 0x2f50ec
        t.flags240() |= 0x40000u;             // 0x2f50fa
    }
}

// ---------------------------------------------------------------- 0x2f6001
void retailCharacterExitVehicle(T &t, bool left) {
    if (t.hasVehicle()) {                       // 0x2f6018
        t.flags344() &= 0xfffff7ffu;            // 0x2f602a
        if (t.driver() == t.self())             // 0x2f6030
            t.setDriver(nullptr);               // 0x2f619e
        if (t.immobilized()) {                  // 0x2f6038 byte +0x3ee
            t.mobilize();                       // 0x2f6144
            if (t.isPlayer(t.driver()))         // 0x2f614c (re-read, NULL included)
                t.unlockControls();             // 0x2f615c
        }
    }
    t.flags240() &= 0xfffcfbffu; // 0x2f604e
    t.setAnimation(t.self(), t.specificAnimation(165), 1.0f, true, false, false); // 0x2f6056 / 0x2f606a
    alignToSceneUp(t);
    retailCharacterPositionAtDoor(t, left); // 0x2f60c2
    t.resetCollisions();                    // 0x2f60c8
    t.clearVehicle();                       // 0x2f60d6 vt+0xb8
    t.setExitPending(false);                // 0x2f60de
    if (t.category(t.self()) != 5)          // 0x2f60ec
        return;
    const std::int32_t category428 = t.category428(); // 0x2f6100
    if (category428 == 3) {
        t.removeAi();  // 0x2f61ae
        t.addAi(8);    // 0x2f61b8
    } else if (t.exitMark()) { // 0x2f6108 byte +0x121
        t.addAi(8);            // 0x2f616c
        const auto target = t.target260(); // 0x2f6174
        RetailCharacterVehicleTransition::Object driver = nullptr;
        if (t.category(target) == 3) // 0x2f617c (target dereferenced)
            driver = t.vehicleDriverOf(target); // 0x2f6184 +696
        t.attackTarget(driver ? driver : target); // 0x2f618e / 0x2f6196
    } else if (static_cast<std::uint32_t>(category428) <= 2u) { // 0x2f6110 bhi
        t.raiseNpcEvent(1); // 0x2f6136 EvNPC(16, 1, this), destroyed after
    }
}

// ---------------------------------------------------------------- 0x2f64b9
void retailCharacterHijacked(T &t) {
    t.flags240() &= 0xfffefbffu;                                // 0x2f64d0
    t.setAnimation(t.self(), 164, 1.0f, false, false, false);   // 0x2f64e4
    alignToSceneUp(t);
    if (t.hasVehicle()) {          // 0x2f6540
        t.copyVehiclePhysicInfo(); // 0x2f654c
        t.resetCollisions();       // 0x2f6552
        t.setTargetToVehicle();    // 0x2f6560 vt+0xdc
        t.clearVehicle();          // 0x2f656c vt+0xb8
    }
    if (t.isPlayer(t.self())) // 0x2f6570
        return;
    const std::int32_t roll = t.lrand48() % 2; // 0x2f6580..0x2f65f6 (signed remainder)
    // SoundManager::getInstance precedes the +240 read in both arms (0x2f6596 / 0x2f65dc).
    const std::int32_t behavior = t.driverBehavior();
    const std::int32_t id = roll == 1 ? (behavior != 0 ? 90 : 61) : (behavior != 0 ? 233 : 235);
    t.playSound(id);               // 0x2f65aa..0x2f65c2
    t.flags240() |= 0x40000000u;   // 0x2f65ce
}

// ---------------------------------------------------------------- 0x2f4fa1 (OG-362)
void retailCharacterOpenVehicleDoorFromInside(T &t, bool left) {
    t.positionInVehicle(t.self(), left); // 0x2f4fa8
    t.show(t.self());                    // 0x2f4fae
    if (left) {
        if (t.isDoorClosed(true)) // 0x2f4fbc
            t.openDoor(true);     // 0x2f4fe4
    } else if (t.isDoorClosed(false)) { // 0x2f4fce
        t.openDoor(false);              // 0x2f4fda
    }
}

// ---------------------------------------------------------------- 0x2f2ed9 (OG-362)
void retailCharacterGoToVehicle(RetailCharacterVehicleApproach &t, bool left, bool run, bool, bool) {
    t.setVehicle(); // 0x2f2eec vt+0xb8
    // 0x2f2f0a / 0x2f2f7e: the door's vt+0xb8 first, then 0x2f2f14 / 0x2f2f88 the Vehicle's vt+0x38 GetRight.
    const auto door = t.doorAbsolutePosition(left);
    auto right = t.vehicleRight();
    if (!left)
        for (auto &c : right)
            c = -c; // 0x2f2f92..0x2f2fc0: `adds rN, rN, #0x80000000`
    // 0x2f2f1a..0x2f2f4e: 75 (0x42960000) times each GetRight component, plus the door's.
    const RetailCharacterVehicleApproach::Point target{75.0f * right[0] + door[0], 75.0f * right[1] + door[1],
                                                       75.0f * right[2] + door[2]};
    if (run)
        t.runToLocation(target); // 0x2f2f64 vt+0xd4
    else
        t.walkToLocation(target); // 0x2f2fd0 vt+0xd0
}
