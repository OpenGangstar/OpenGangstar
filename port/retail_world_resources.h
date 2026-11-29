#pragma once

// OG-159: the two GS3DStuff::load step-11 resource loaders that had no native owner.
//
//   LevelObject::loadHighlights(const char*) 0x316a85 (LevelObject.cpp): ResStream(path, 1),
//     big-endian DataStream; count = ReadInt; s_highlights = new int[count]; for each:
//     name = ReadAndAllocateString, s_highlights[i] = SceneNodeManager::findOrCreatePool(name, 6,
//     CGameFactory::getInstance()), delete[] name; then icons = ReadInt; s_highlightsIcons =
//     new int[icons]; each ReadInt. Trailing bytes are not read (the stream is closed).
//   Character::loadBloodObjects(const char*, const char*) 0x2f18b5 (Character.cpp): when
//     b_isBloodOn, s_bloodpuddle = findOrCreatePool(puddle, 8, CGameFactory::getInstance()) and
//     s_bloodsplash = findOrCreatePool(particle, 8, CGameFactory::getInstance()).
//
// Both compose the ported SceneNodeManager (RetailScenePoolManager) and write the original
// statics' owners. See WORLD_LOAD.md ("OG-159").

#include "FileSystemBase.h"
#include "retail_character.h"
#include "retail_scene_pool.h"

#include <cstdint>
#include <vector>

// LevelObject::s_highlights / s_highlightsIcons (.bss NULL until loadHighlights).
struct RetailLevelObjectHighlights {
    std::vector<std::int32_t> pools; // s_highlights[i]: the pool id of highlight i
    std::vector<std::int32_t> icons; // s_highlightsIcons[i]
    bool loaded = false;
};

// LevelObject::loadHighlights 0x316a85. A missing resource throws (checked: the original stream
// behaviour for it is not claimed); a negative count reads nothing, like the original loops
// (whose new[] of a negative count is not claimed either: it throws, checked).
void retailLoadHighlights(FileSystemBase &files, const char *path, RetailScenePoolManager &pools,
                          RetailScenePoolFactory &gameFactory, RetailLevelObjectHighlights &out);

// Character::loadBloodObjects 0x2f18b5 over the Character statics' owners
// (RetailCharacterGlobals::bloodOn / bloodPuddlePool, RetailCharacterCombatGlobals::bloodSplashPool).
void retailLoadBloodObjects(const char *puddle, const char *particle, RetailScenePoolManager &pools,
                            RetailScenePoolFactory &gameFactory, RetailCharacterGlobals &character,
                            RetailCharacterCombatGlobals &combat);
