#include "retail_wanted.h"

#include <algorithm>

// WantedLevelManager::WantedLevelManager 0x342b09: attach(22), attach(16), attach(19).
void RetailWantedLevelManager::construct(RetailWantedHost& host)
{
    host.attach(retailWantedEvPlayer);
    host.attach(retailWantedEvNpc);
    host.attach(retailWantedEvNpcVehicle);
}

void RetailWantedLevelManager::storeWantedLevel()
{
    savedLevel = level;
    savedPreviousLevel = previousLevel;
    savedCrimeCount = crimeCount;
    savedAssaultCount = assaultCount;
}

void RetailWantedLevelManager::lock(int32_t value)
{
    if (value != -1) previousLevel = value;
    locked = true;
}

void RetailWantedLevelManager::restoreWantedLevel(RetailWantedHost& host)
{
    level = savedLevel;
    previousLevel = savedPreviousLevel;
    crimeCount = savedCrimeCount;
    assaultCount = savedAssaultCount;
    host.meterSetWantedLevel(static_cast<uint32_t>(level));
    processWantedLevel(host);
}

void RetailWantedLevelManager::resetWantedLevel(RetailWantedHost& host)
{
    startEscape = false;
    level = 0;
    crimeCount = 0;
    assaultCount = 0;
    host.meterResetTimer();
    host.meterSetWantedLevel(static_cast<uint32_t>(level));
    processWantedLevel(host);
    previousLevel = 0;
}

void RetailWantedLevelManager::clean(RetailWantedHost& host)
{
    host.detach(retailWantedEvPlayer);
    host.detach(retailWantedEvNpc);
    host.detach(retailWantedEvNpcVehicle);
}

void RetailWantedLevelManager::processWantedLevel(RetailWantedHost& host)
{
    if (locked) {
        level = previousLevel;
        return;
    }
    if (level == previousLevel) return;
    if (level > previousLevel && !tutorialShown && !host.inCinematic() && host.scriptTutorialsArmed()) {
        tutorialShown = true;
        host.showWantedTutorial(0x3080, 0x3081);
    }
    if (level > previousLevel) startEscape = true;
    host.meterSetWantedLevel(static_cast<uint32_t>(level));
    if (level == 0) {
        host.raise(retailWantedEvEscaped);
        assaultCount = 0;
        crimeCount = 0;
    } else {
        host.raise(retailWantedEvLevelChanged);
        switch (level) {
        case 1: crimeCount = 0; assaultCount = 0; break;
        case 2: crimeCount = 3; assaultCount = 1; break;
        case 3: crimeCount = 8; assaultCount = 3; break;
        case 4: crimeCount = 14; assaultCount = 6; break;
        case 5: crimeCount = 20; assaultCount = 10; break;
        default: break;
        }
    }
    host.recordWantedLevel(level);
}

void RetailWantedLevelManager::onEvent(const RetailWantedEvent& event, RetailWantedHost& host)
{
    previousLevel = level;
    switch (event.id) {
    case retailWantedEvNpc:
        if (event.npcCategory != 3) return;
        if (event.word8 == 18) {
            host.copCountMessage(0, ++copCount);
            startEscape = true;
        } else if (event.word8 == 19) {
            host.copCountMessage(1, --copCount);
        }
        break;
    case retailWantedEvNpcVehicle:
        if (event.word8 == 18) {
            host.copCountMessage(2, ++copCount);
            startEscape = true;
        } else if (event.word8 == 19) {
            host.copCountMessage(3, --copCount);
        }
        break;
    case retailWantedEvPlayer:
        escapeElapsedMs = 0.0;
        switch (event.word8) {
        case 0: ++crimeCount; break;
        case 3: case 4: case 5:
            if (level <= 0) level = 1;
            break;
        case 7: ++assaultCount; [[fallthrough]];
        case 6: case 8:
            if (level <= 1) level = 2;
            break;
        default: break;
        }
        break;
    default:
        break;
    }

    if (host.playerContextWord() == 1)
        level = 0;
    else if (crimeCount > 2 && level <= 0)
        level = 1;
    else if (crimeCount > 2 && level < 2)
        level = 2;
    else if ((crimeCount > 7 || assaultCount > 2) && level <= 2)
        level = 3;
    else if ((crimeCount > 13 || assaultCount > 5) && level <= 3)
        level = 4;
    else if ((crimeCount > 19 || assaultCount > 9) && level <= 4)
        level = 5;
    processWantedLevel(host);
}

void RetailWantedLevelManager::update(double elapsedMs, RetailWantedHost& host)
{
    if (copCount > 0) {
        host.meterResetTimer();
        escaping = false;
        blinking = false;
        return;
    }
    if (startEscape) {
        escapeElapsedMs = 0.0;
        escaping = true;
        startEscape = false;
        return;
    }
    if (escaping) {
        if (escapeElapsedMs >= escapeDelayMs) {
            host.meterSetTimer(1);
            escaping = false;
            blinking = true;
            blinkElapsedMs = 0.0;
        } else {
            escapeElapsedMs = escapeElapsedMs + elapsedMs;
        }
        return;
    }
    if (blinking) {
        if (blinkElapsedMs >= blinkDelayMs) {
            host.meterSetTimer(0);
            if (!locked) previousLevel = level;
            if (--level > 0)
                startEscape = true;
            else
                host.raise(retailWantedEvEscaped);
            if (level < 0)
                level = 0;
            else
                host.recordBadgesEscaped(1);
            processWantedLevel(host);
            blinking = false;
        } else {
            blinkElapsedMs = elapsedMs + blinkElapsedMs;
        }
    }
}

void RetailWantedLevelManager::scriptSetWantedLevel(int32_t value, RetailWantedHost& host)
{
    level = std::clamp(value, 0, 5);
    processWantedLevel(host);
}
