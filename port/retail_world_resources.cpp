#include "retail_world_resources.h"

#include "metatype_loader.h"
#include "retail_world_load.h"

#include <stdexcept>
#include <string>

void retailLoadHighlights(FileSystemBase &files, const char *path, RetailScenePoolManager &pools,
                          RetailScenePoolFactory &gameFactory, RetailLevelObjectHighlights &out) {
    // ResStream(path, 1) + DataStream(stream, BigEndian).
    CityDataStream stream(path, retailReadResource(files, path));
    const std::int32_t count = stream.readInt();
    if (count < 0)
        throw std::runtime_error("LevelObject::loadHighlights: negative highlight count (original new[] of it).");
    out.pools.assign(static_cast<std::size_t>(count), 0); // new int[count]
    for (std::int32_t i = 0; i < count; ++i) {
        const std::string name = stream.readString(); // ReadAndAllocateString, delete[] after use
        out.pools[static_cast<std::size_t>(i)] = pools.findOrCreatePool(name, 6, &gameFactory);
    }
    const std::int32_t icons = stream.readInt();
    if (icons < 0)
        throw std::runtime_error("LevelObject::loadHighlights: negative icon count (original new[] of it).");
    out.icons.assign(static_cast<std::size_t>(icons), 0);
    for (std::int32_t i = 0; i < icons; ++i)
        out.icons[static_cast<std::size_t>(i)] = stream.readInt();
    out.loaded = true;
}

void retailLoadBloodObjects(const char *puddle, const char *particle, RetailScenePoolManager &pools,
                            RetailScenePoolFactory &gameFactory, RetailCharacterGlobals &character,
                            RetailCharacterCombatGlobals &combat) {
    if (!character.bloodOn)
        return;
    character.bloodPuddlePool = pools.findOrCreatePool(puddle, 8, &gameFactory);
    combat.bloodSplashPool = pools.findOrCreatePool(particle, 8, &gameFactory);
}
