#pragma once

// OG-581: --achievement-smoke-test, the quit-to-menu smoke over a save in which one more kill completes two achievements
// (STATE_MACHINE.md "A completed achievement").
#include "application_input_smoke.h"

class ResourceFileSystem;
class RetailStringManager;

void writeSessionAchievementSave(ResourceFileSystem& assets);
// One kill with the player's own gun, and the two popups.
void runSessionAchievementSmoke(const SessionInputSmoke& game, RetailStringManager& strings);
// The next Continue: both achievements are kept, and no popup comes.
void checkSessionAchievementsKept(const SessionInputSmoke& game);
