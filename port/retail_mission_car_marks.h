#pragma once

// OG-306: the LevelObject words Script::executeCommand's WaitKilled (opcode 87, 0x33a526) writes on a
// target that production holds without a RetailLevelObject (the CityPlayback mission car).
//
// WaitKilled, llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so:
//   0x33a526..0x33a52e target cached at Script +0x44 (findObject 0x33ed19 at 0x33c778 on the first call);
//   0x33a538..0x33a544 metatype category 3 (a Vehicle) -> 0x33be14: done needs Vehicle +901 too;
//   0x33a54a..0x33a556 isDead (vt+0x54) and the +901 gate -> done (0x33a568);
//   0x33a558..0x33a564 not done and !ScriptManager::areBlockingCommandsSkipped -> 0x33bfb8:
//     showHighlight(target, 0) 0x316d09 (0x33bfbe), displayOnMinimap(target, true, true) 0x33e975
//     (0x33bfca), setScriptObjectAction 2 and 4, return 0 (blocking). Every frame of the wait.
//   done (0x33a568): showHighlight(target, -1) (0x33a570), displayOnMinimap(target, false, true)
//     (0x33a57e), unsetScriptObjectAction 2 and 4, return 1.
// WaitKilled does not call Vehicle::tagForKill 0x30a8f5: Vehicle +344 bit 25 and +4 bit 4 are not written.

#include "retail_world_resources.h"

#include <cstdint>

struct RetailMissionCarMarks {
    std::int32_t icon = -1;   // LevelObject +44: the MiniMap AnimObject id (LevelObject ctor 0x3167a5: -1)
    bool highlight = false;   // LevelObject +20 != NULL: the highlight node is held
    std::uint32_t flags = 0;  // LevelObject +4; only bit 0x20 (shown on the MiniMap) is written here
    bool tracked = false;     // listed in MiniMap's TrackableObject registry (CHudManager +0x88)
};

// LevelObject::showHighlight 0x316d09 (the same steps as RetailLevelObject::showHighlight):
// icon >= 0: 0x316d16..0x316d2a reads s_highlightsIcons[icon] into +44 and s_highlights[icon] (the pool)
//   before any test; tables NULL (loadHighlights 0x316a85 has not run) or an index past them throws.
//   Then 0x316d2c / 0x316d38: nothing more while +20 is held or without a scene node (+16). Otherwise the
//   highlight node is grabbed from that pool and attached under +16; that node half is held as +20 state
//   (`highlight`). `sceneNode` is whether the object has its +16 scene node.
// icon < 0: without +20 nothing; otherwise the node is hidden and returned to its pool (+20 cleared).
void retailMissionCarShowHighlight(RetailMissionCarMarks &marks, const RetailLevelObjectHighlights &tables,
                                   std::int32_t icon, bool sceneNode);

// ScriptManager::displayOnMinimap(object, visible, animate) 0x33e975 (retailDisplayOnMinimap's steps), with
// the MiniMap registry as `tracked`. `minimap` is CHudManager +0x88 != NULL.
// visible: +4 bit 0x20 already set -> return (0x33e98c); MiniMap::registerForMapTracking 0x329679 (an
//   object whose +44 (read at 0x329688) is -1 is not added); +4 |= 0x20.
// hidden: +4 &= ~0x20; MiniMap::deregisterForMapTracking 0x3296f9 (+44 == -1, 0x3296fa..0x329700: nothing removed).
void retailMissionCarDisplayOnMinimap(RetailMissionCarMarks &marks, bool minimap, bool visible);
