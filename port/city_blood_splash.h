#pragma once

// OG-668: Character::m_bloodSplash of CityRender's path (COMBAT.md "OG-668").

#include "retail_character.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>

// OG-668: Character::m_bloodSplash and the ISceneNode calls Character::showBloodSplash 0x2f30d5 (retail_character.cpp
// retailCharacterShowBloodSplash) makes on it. One per application: every Character's hit shows and moves the same scene.
// Its four callers are Character::shoot 0x2f55d1, kick 0x2f6fb9, punch 0x2f710d and PlayerTest::snipe 0x30577d; a car, a
// fire or an explosion shows none.
class CityBloodSplash {
public:
    virtual ~CityBloodSplash() = default;
    RetailCharacterCombatGlobals globals; // s_bloodsplash (the pool), m_bloodSplash, s_fistsCombatSequence
    virtual void* grab(std::int32_t pool) = 0; // SceneNodeManager::grab(s_bloodsplash, 0, 0, 0)
    virtual void setMaterialFlag(void* node, std::uint32_t flag, bool value) = 0;
    virtual void addToRoot(void* node) = 0;
    virtual void setVisible(void* node, bool visible) = 0;
    virtual void setPosition(void* node, const std::array<float, 3>& position) = 0;
    virtual void updateAbsolutePosition(void* node, bool recursive) = 0;
    virtual bool restartTimeline(void* node) = 0;
};

// The calls recorded for a CityPlayback without a renderer (tests, a detachedCopy): nothing is drawn from it.
class CityBloodSplashRecord final : public CityBloodSplash {
public:
    std::map<std::uint32_t, bool> materialFlags;
    bool inRoot = false, visible = false;
    std::array<float, 3> position{};
    std::optional<std::array<float, 3>> absolutePosition;
    std::uint32_t grabs = 0, restarts = 0;
    void* grab(std::int32_t pool) override;
    void setMaterialFlag(void* node, std::uint32_t flag, bool value) override;
    void addToRoot(void* node) override;
    void setVisible(void* node, bool value) override;
    void setPosition(void* node, const std::array<float, 3>& value) override;
    void updateAbsolutePosition(void* node, bool recursive) override;
    bool restartTimeline(void* node) override;
};
