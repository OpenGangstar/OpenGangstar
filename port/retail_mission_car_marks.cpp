#include "retail_mission_car_marks.h"

#include <stdexcept>

void retailMissionCarShowHighlight(RetailMissionCarMarks &marks, const RetailLevelObjectHighlights &tables,
                                   std::int32_t icon, bool sceneNode) {
    if (icon >= 0) {
        // 0x316d16..0x316d2a: both table reads precede every test (RetailLevelObject::showHighlight's checks).
        if (!tables.loaded)
            throw std::runtime_error("LevelObject::showHighlight 0x316d1e: s_highlights / s_highlightsIcons are NULL "
                                     "(LevelObject::loadHighlights 0x316a85 has not run).");
        const auto index = static_cast<std::size_t>(icon);
        if (index >= tables.icons.size() || index >= tables.pools.size())
            throw std::out_of_range("LevelObject::showHighlight 0x316d20: the highlight index is past "
                                    "s_highlightsIcons / s_highlights.");
        marks.icon = tables.icons[index]; // 0x316d22 str +0x2c
        if (marks.highlight || !sceneNode)
            return; // 0x316d2c (+0x14 held) / 0x316d38 (+0x10 NULL)
        // 0x316d3a..0x316dca: SceneNodeManager::grab(s_highlights[icon]) into +0x14 (+48 the pool) under +0x10.
        marks.highlight = true;
        return;
    }
    // 0x316dce: icon < 0 without +0x14 returns; otherwise setVisible(false), removeChild and the pool drop
    // clear it.
    marks.highlight = false;
}

void retailMissionCarDisplayOnMinimap(RetailMissionCarMarks &marks, bool minimap, bool visible) {
    if (visible) {
        if (marks.flags & 0x20u)
            return; // 0x33e986..0x33e98c
        if (minimap && marks.icon != -1)
            marks.tracked = true; // registerForMapTracking 0x329679: an object already listed is not added again
        marks.flags |= 0x20u;     // 0x33e9a0..0x33e9a2
        return;
    }
    marks.flags &= ~0x20u; // 0x33e9a6..0x33e9ac
    if (minimap && marks.icon != -1)
        marks.tracked = false; // deregisterForMapTracking 0x3296f9
}
