#pragma once

// The automated runs of the program over the world session (--continue-smoke-test and the others).

#include "game_assets.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

// OG-468: PlayerTest::Respawn's choice among the metatype-125 objects of GameObjectManager list 2 (0x304ac4..0x304b7a,
// loadCityRespawnTargets): first to last, the squared distance (dx * dx + dy * dy) + dz * dz from the player's
// GetPosition in floats; the first object is taken, a later one only when strictly nearer (__aeabi_fcmplt, so a NaN
// never replaces). Returns its index, or nothing for an empty list (no teleportTo call).
std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position);
