#pragma once

// OG-710: the driver word of a Vehicle (+696, 0x2b8) whose NPC has left the car, a deliberate deviation (VEHICLE.md
// "OG-710"). The original writes the word in the Vehicle constructor and Vehicle::setDriver 0x308e49 only. An NPC driver
// who goes back to the SpawnPoint pool (GameObjectManager::despawn 0x316579, NPC::OnDespawn) loses his own +188 and stays
// in the word, and neither Vehicle::OnDespawn 0x310e75, Vehicle::init 0x30fedd nor SpawnPoint::spawn 0x3067d5 clears it.
// A car that is used again without an AI (a parked car: no +344 bit 0x800, so Vehicle::initializeDriver 0x30a8bd does not
// replace the driver) then dereferences the NULL +188 when the Player opens its door (positionInVehicle 0x2f4a79).
//
// The word and the driver's +188 name each other from Vehicle::setDriver on. Here the word goes when that ends for good
// (either of the two is despawned), and the readers that dereference the driver as a man in the car check it. A
// reader that only tests the word (the NPC's target car, the relocation of the last used car) reads it as the original.

class RetailLevelObject;
class RetailVehicle;
class RetailGameObjectManagerLists;

// Vehicle +696 while the driver sits in this Vehicle: the Player (OG-693 keeps his word right), or an NPC whose own +188
// is this Vehicle. NULL for an empty word and for an NPC who sits elsewhere or nowhere. Reads only.
RetailLevelObject *retailVehicleSeatedDriver(const RetailVehicle &);

// Vehicle::setDriver(NULL) 0x308e49 when +696 names a driver who does not sit in this Vehicle. Returns true when it did.
bool retailVehicleReleaseAbsentDriver(RetailVehicle &);

// The despawn of `object` (after its OnDespawn): a Vehicle releases a driver who no longer sits in it, and a Character is
// taken out of every Vehicle of the GameObjectManager lists that names him, and out of `seat`, the Vehicle his +188 named
// before OnDespawn (it can be in the SpawnPoint pool, in no list).
RetailVehicle *retailCharacterSeatVehicle(RetailLevelObject &object); // NULL: not a Character, or +188 is NULL
void retailDespawnReleaseDrivers(RetailLevelObject &object, RetailVehicle *seat, RetailGameObjectManagerLists &);
