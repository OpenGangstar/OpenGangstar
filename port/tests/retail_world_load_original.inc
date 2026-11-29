// Generated from port/build/reviews/OG-157/og157_original.trace (original ARM
// world-load execution, og157_world.py over og155_world.py over
// og145_world.py, 42,668 lines: the real NPC::init (OG-145), the real Item,
// Checkpoint, Shop and Path ctor / Load / WarmUp (OG-155), and the real
// Vehicle/NPC setupSceneNode, Character::bindAnimation, Vehicle::loadExplosion
// and Vehicle::Init*Sounds / CarSounds::Init (OG-157)) by
// `retail_world_load_test --assets <dir> <trace>`: FNV-1a 64 of the complete
// projected original trace (steps 0..13, 65 Vehicle/NPC pool setups with their
// parameter words, 21 Vehicle::Load sound states, all 118 NPC::init and their
// states, the 546 Item/Checkpoint/Shop/Path states, the state switch), and of
// the step 11..13 landmark sequence.
const Digest originalDigest{24483, 0xd622b6525443014eull, 48, 0x4ca6cd1cde6a30b5ull};
