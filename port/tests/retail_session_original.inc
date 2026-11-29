// Generated from port/build/reviews/OG-171/stack170/og171_session.trace (original ARM world-load
// execution, og171_world.py: Session171(OG171, Session170) over the copied, unmodified combined
// OG-170 stack; OG-171 removes only the OG-159 ScriptManager::loadGame endpoint, so the original
// loadGame(true) / resetGame(false, -1) run: +121 `deep` lines (projected out), the
// `x159 11 loadGame 1` observation is gone; 51,012 lines). OG-170: og170_world.py
// Session170(OG170, World167) over the unmodified og167_world.py
// (World167(OG167, World159)), og159_world.py and the OG-158 / OG-156 / OG-157 / OG-155 / OG-145
// layers (50,892 lines): in addition to everything World158 runs, the real PlayerTest::_SetTarget
// and Factions::init inside the step-9 PlayerTest ctor (OG-170), the real step-0
// GS3DStuff::loadPerformanceProfile / Structs::PhonePerformanceProfile::Read (OG-167; s_perfConfig
// .bss 0), the real step-7 sky ctor,
// the step-8 glow arguments, ScriptManager getInstance / loadMissions / loadScript (Race, Mission,
// Script, every Structs command Read), Character::loadBloodObjects, BulletTraceManager, TrailMgr /
// Trail, WantedLevelManager (from its first getInstance at step 5), SoundManager (boot ctor,
// allocBuffers), EventManager, CControlManager and its handlers, isInCinematic,
// setTouchScreenInputs, SetDrawAll and getPlaylist) by
// `retail_session_test --assets <dir> <trace>`: FNV-1a 64 of the complete projected trace and of
// the step 11..13 landmark sequence.
const Digest originalDigest{30953, 0xa2adbb3fece2fdd0ull, 41, 0x1df4533a668806d7ull};
