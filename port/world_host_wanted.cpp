#include "world_host_wanted.h"

#include "retail_achievements.h"
#include "retail_hud.h"
#include "retail_vehicle.h"
#include "world_host_achievements.h"
#include "world_host_hud.h"
#include "world_host_script_manager.h"
#include "world_session.h"

#include <cstdio>
#include <stdexcept>
#include <string>

// RetailDriveWellVehicleOf<RetailVehicle> reads and stores the genuine RetailVehicle fields.
template class RetailWorldDriveWellVehicles<RetailVehicle>;

// .rodata 0x4329e0, 0x4329f8, 0x432a10, 0x432a28 (WantedLevelManager::onEvent 0x343141).
const char *const retailWantedCopCountFormats[4] = {"%i cops: +1 foot cop\n", "%i cops: -1 foot cop\n",
                                                    "%i cops: +1 cop car\n", "%i cops: -1 cop car\n"};

// ---------------------------------------------------------------- the session binding
RetailEventManager &RetailWorldWantedSessionBinding::events() { return session().host().events(); }
RetailEventReceiver &RetailWorldWantedSessionBinding::wantedReceiver() { return session().host().wantedReceiver(); }
bool RetailWorldWantedSessionBinding::inCinematic() { return session().host().inCinematic(); }
bool RetailWorldWantedSessionBinding::scriptTutorialsArmed() { return session().scriptManagerHost().tutorialsEnabled(); }
std::int32_t RetailWorldWantedSessionBinding::playerContext() { return session().boundary().playerContext(); }

// ---------------------------------------------------------------- RetailWorldWantedHost
// _processWantedLevel 0x342e05 / update 0x342fc9 raise a stack EvWantedLevelChanged (23) or
// EvWantedEscaped (24) through Application::GetInstance() +0x38.
void RetailWorldWantedHost::raise(std::int32_t eventId) { o.session.events().raise(RetailEvent(eventId)); }

// WantedLevelManager::WantedLevelManager 0x342b09 attaches its IEventReceiver (+4) for 22 / 16 / 19;
// clean 0x342ad5 detaches it.
void RetailWorldWantedHost::attach(std::int32_t eventId) { o.session.events().attach(eventId, &o.session.wantedReceiver()); }
void RetailWorldWantedHost::detach(std::int32_t eventId) { o.session.events().detach(eventId, &o.session.wantedReceiver()); }

// Application::GetInstance() +0x4c (CHudManager) +164 (WantedMeter).
RetailHudWantedMeter &RetailWorldWantedHost::meter() { return o.hud.hud().wanted; }
void RetailWorldWantedHost::meterSetWantedLevel(std::uint32_t level) { meter().setWantedLevel(level); }
void RetailWorldWantedHost::meterResetTimer() { meter().resetTimer(); }
void RetailWorldWantedHost::meterSetTimer(std::uint32_t timer) { meter().timer = timer; } // WantedMeter +80

bool RetailWorldWantedHost::inCinematic() { return o.session.inCinematic(); }

// ScriptManager::getInstance()->+0x4e byte (WantedLevelManager::_processWantedLevel 0x342e05): the K29
// owner's (OG-254), through the session binding.
bool RetailWorldWantedHost::scriptTutorialsArmed() { return o.session.scriptTutorialsArmed(); }

// _processWantedLevel 0x342e05: MenuManager::getInstance()->setTutorialIds(0x3080, 0x3081), then
// StateMachine::getInstance()->pushState<GSBlockingTutorial>().
void RetailWorldWantedHost::showWantedTutorial(std::int32_t titleId, std::int32_t textId)
{
    o.tutorial.setTutorialIds(titleId, textId);
    o.tutorial.pushBlockingTutorial();
}

std::int32_t RetailWorldWantedHost::playerContextWord() { return o.session.playerContext(); }

void RetailWorldWantedHost::recordWantedLevel(std::int32_t level) { o.achievements.state().recordWantedLevel(level); }
void RetailWorldWantedHost::recordBadgesEscaped(std::int32_t count) { o.achievements.state().recordBadgesEscaped(count); }

void RetailWorldWantedHost::copCountMessage(std::int32_t kind, std::int32_t count)
{
    if (kind < 0 || kind >= 4)
        throw std::logic_error("WantedLevelManager::onEvent printf kind " + std::to_string(kind) + " out of range.");
    const char *const format = retailWantedCopCountFormats[kind];
    if (o.print) return o.print(format, count);
    std::printf(format, count);
}
