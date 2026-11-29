// Generated from port/build/reviews/OG-156/og156_original.trace (original ARM
// world-load execution, og156_world.py (the OG156 mixin) over og157_world.py
// over og155_world.py over og145_world.py: the real NPC::init (OG-145), the
// real Item, Checkpoint, Shop and Path ctor / Load / WarmUp (OG-155), the real
// Vehicle/NPC setupSceneNode, Character::bindAnimation, Vehicle::loadExplosion
// and Vehicle::Init*Sounds / CarSounds::Init (OG-157), and the real
// Transformation, SceneCamera and SpawnPoint ctor / Load with the real
// Transformation::GetRight / GetFront (OG-156); 48,846 lines) by
// `retail_world_load_test --assets <dir> <trace>`: FNV-1a 64 of the complete
// projected original trace (steps 0..13; 65 Vehicle/NPC pool setups with their
// parameter words, 21 Vehicle::Load sound states, 118 NPC::init and their
// states, 546 Item/Checkpoint/Shop/Path states, 1,529 Transformation and 950
// SceneCamera states, 3,025 GetRight/GetFront lines, 3,133 SpawnPoint states,
// 19 spawn groups, the Randomizer seed, the state switch), and of the step
// 11..13 landmark sequence.
const Digest originalDigest{30661, 0x485628f018538c3dull, 48, 0x4ca6cd1cde6a30b5ull};
