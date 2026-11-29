#pragma once

// OG-121: the original WantedLevelManager (WantedLevelManager.cpp, 80-byte singleton) as a
// renderer-independent component. Every member is the original field at the same offset; the
// callees outside WantedLevelManager.cpp are the RetailWantedHost calls. WANTED.md records the
// original-execution evidence and the production binding.

#include <cstdint>

// IEvent ids the manager receives (attached in the constructor) and raises.
enum RetailWantedEventId : int32_t {
    retailWantedEvNpc = 16,            // EvNPC: +8 state, +12 NPC (category +428)
    retailWantedEvNpcVehicle = 19,     // EvNPCVehicle: +8 type
    retailWantedEvPlayer = 22,         // EvPlayer: +8 state
    retailWantedEvLevelChanged = 23,   // EvWantedLevelChanged
    retailWantedEvEscaped = 24,        // EvWantedEscaped
};

// What onEvent reads from the delivered event: getEventID(), the +8 word (EvNPC/EvPlayer state,
// EvNPCVehicle type) and, for EvNPC only, the NPC's category (+428 of the NPC at event +12).
struct RetailWantedEvent {
    int32_t id = 0;
    int32_t word8 = 0;
    int32_t npcCategory = 0;
};

// The original callees outside WantedLevelManager.cpp, all required, no defaults.
class RetailWantedHost {
public:
    virtual ~RetailWantedHost() = default;
    // EventManager::raise 0x35494d with EvWantedLevelChanged (23) or EvWantedEscaped (24).
    virtual void raise(int32_t eventId) = 0;
    // EventManager::attach 0x354a01 / detach of this manager (constructor and clean()).
    virtual void attach(int32_t eventId) = 0;
    virtual void detach(int32_t eventId) = 0;
    // CHudManager +164 WantedMeter: setWantedLevel(unsigned) (stores only values <= 5),
    // resetTimer() (+80 = 0) and the direct +80 timer stores of update().
    virtual void meterSetWantedLevel(uint32_t level) = 0;
    virtual void meterResetTimer() = 0;
    virtual void meterSetTimer(uint32_t timer) = 0;
    // ScriptManager::isInCinematic 0x33d04d and ScriptManager +78 (tutorials armed).
    virtual bool inCinematic() = 0;
    virtual bool scriptTutorialsArmed() = 0;
    // MenuManager::setTutorialIds(0x3080, 0x3081) 0x2e3e8d, then
    // StateMachine::getInstance()->pushState<GSBlockingTutorial>().
    virtual void showWantedTutorial(int32_t titleId, int32_t textId) = 0;
    // PlayerTest::GetPlayer() +428 (the context word; 1 clears the level).
    virtual int32_t playerContextWord() = 0;
    // AchievementManager::recordWantedLevel 0x345989 and recordBadgesEscaped 0x345a59.
    virtual void recordWantedLevel(int32_t level) = 0;
    virtual void recordBadgesEscaped(int32_t count) = 0;
    // printf of "%i cops: +1 foot cop\n" (0), "-1 foot cop" (1), "+1 cop car" (2), "-1 cop car" (3).
    virtual void copCountMessage(int32_t kind, int32_t count) = 0;
};

class RetailWantedLevelManager {
public:
    RetailWantedLevelManager() = default;                     // field initialisers of 0x342b09
    void construct(RetailWantedHost& host);                   // the constructor's attach(22/16/19)
    void onEvent(const RetailWantedEvent& event, RetailWantedHost& host); // 0x343141
    void update(double elapsedMs, RetailWantedHost& host);    // 0x342fc9
    void processWantedLevel(RetailWantedHost& host);          // _processWantedLevel 0x342e05
    void storeWantedLevel();                                  // 0x342a5d
    void lock(int32_t level);                                 // 0x342a71
    void unlock() { locked = false; }                         // 0x342a81
    void restoreWantedLevel(RetailWantedHost& host);          // 0x342f4d
    void resetWantedLevel(RetailWantedHost& host);            // 0x342f7d
    void clean(RetailWantedHost& host);                       // 0x342ad5
    // Script opcodes 96 SetWantedLevel, 97 RaiseWantedLevel, 98 DropWantedLevel (Script.cpp): the
    // clamped 0..5 store of +8 followed by _processWantedLevel. The caller applies Raise only when
    // +8 < value and Drop only when +8 > value; Set always applies.
    void scriptSetWantedLevel(int32_t value, RetailWantedHost& host);

    // SpawnPoint::spawn 0x3067d5 cop limit: `s_spawnedCops < WantedLevelManager+8`.
    int32_t copLimit() const { return level; }

    // Original fields (byte offset in the retail object; 0 and 4 are the two vtable pointers).
    int32_t level = 0;              // +8  (unknown8) the wanted level
    int32_t previousLevel = 0;      // +12 (lockedLevel) level before the last change, or the lock level
    int32_t crimeCount = 0;         // +16 (unknown16) EvPlayer state-0 count; level table on change
    int32_t assaultCount = 0;       // +20 (unknown20) EvPlayer state-7 count; level table on change
    int32_t savedLevel = 0, savedPreviousLevel = 0, savedCrimeCount = 0, savedAssaultCount = 0; // +24..+36
    double escapeDelayMs = 10000.0; // +40 (unknown40) no-contact time before the stars blink
    double blinkDelayMs = 5000.0;   // +48 (unknown48) blink time before a star drops
    double escapeElapsedMs = 0.0;   // +56 (unknown56)
    double blinkElapsedMs = 0.0;    // +64 (unknown64)
    int32_t copCount = 0;           // +72 (unknown72) cops pursuing (EvNPC/EvNPCVehicle 18 and 19)
    bool startEscape = false;       // +76 (unknown76) restart the no-contact timer next update
    bool escaping = false;          // +77 (unknown77) the no-contact timer runs
    bool blinking = false;          // +78 (unknown78) the stars blink; a star drops at the end
    bool locked = false;            // +79
    // WantedLevelManager::s_bTutoWantedLevel (static; one manager exists, SaveGame block 7).
    bool tutorialShown = false;
};
