#pragma once

// Native port of the retail EventManager (scripting/EventManager.cpp in
// libsanangeles.so, every function `matched` in functions.tsv). Listener groups,
// the deferred attach/detach queues and the asynchronous event queue keep the
// original fixed capacities and the original ordering rules. Array writes that
// the original makes past a fixed array (and that alias the following count
// field) throw RetailEventError instead. SCRIPT_VM.md (EventManager) has the
// evidence.

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

struct CityAssets;
struct CityMetatypeCatalog;
struct RetailScriptObjectIndex;

// OG-115 Script VM level-object facts (retail_mission.h RetailScriptObjectIndex), decoded from
// every district object file of `city` with the OG-116 framing and the original
// Structs::Checkpoint::Read reader that GameObjectManager::LoadGameObject runs (tags 6 and 13).
// Category follows LevelObject::Load 0x316fed: s_type[metatype] takes the first record type.
// Checkpoint fields follow Checkpoint::Load 0x2f7601. Lives in opengangstar_physics.
RetailScriptObjectIndex buildRetailScriptObjectIndex(const CityAssets& city, const CityMetatypeCatalog& metatypes);

class RetailEventError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// IEvent: vtable slot +8 is getEventID().
class RetailEvent {
public:
    explicit RetailEvent(int32_t id) : id(id) {}
    virtual ~RetailEvent() = default;
    virtual int32_t eventId() const { return id; }

protected:
    int32_t id;
};

class RetailEventManager;

// IEventReceiver: vtable slot +8 is onEvent(const IEvent*, const EventManager*).
class RetailEventReceiver {
public:
    RetailEventReceiver() = default;
    RetailEventReceiver(const RetailEventReceiver&) = delete;
    RetailEventReceiver& operator=(const RetailEventReceiver&) = delete;
    virtual ~RetailEventReceiver() = default;
    virtual void onEvent(const RetailEvent& event, RetailEventManager& manager) = 0;

private:
    friend class RetailEventManager;
    std::shared_ptr<const bool> life = std::make_shared<const bool>(true); // port state: ends with the receiver
};

class RetailEventManager {
public:
    static constexpr int32_t capacity = 200; // EventManager::Capacity

    // attach 0x00354861 / detach 0x0035488d: append to the pending queues. Always true.
    bool attach(int32_t eventId, RetailEventReceiver* receiver);
    bool detach(int32_t eventId, RetailEventReceiver* receiver);
    // raiseAsync 0x003548b9: append to the event queue; the manager owns the event.
    // Retail has no direct caller.
    void raiseAsync(std::unique_ptr<const RetailEvent> event);
    // refresh 0x003548d9: no-op while dispatching; else apply every pending detach,
    // then every pending attach, in queue order. Port: a pending attach whose receiver
    // was destroyed since is dropped (the original attaches the freed pointer).
    void refresh();
    // raise 0x0035494d: refresh, then call onEvent on every receiver of the first
    // group whose event id equals event.eventId() (read once per group visited). An
    // exception of a receiver (or of eventId) leaves through it unchanged, with
    // dispatchDepth lowered again.
    void raise(const RetailEvent& event);
    // update 0x003549e1: raises and deletes queued[0] while the count is positive.
    // Retail never decrements the count, so its second pass re-raises the deleted
    // event. The port raises and frees the first event once, then throws.
    void update(double elapsed);

    // _attach 0x00354665 / _detach 0x00354725 (normally reached only from refresh).
    bool attachNow(int32_t eventId, RetailEventReceiver* receiver);
    bool detachNow(int32_t eventId, RetailEventReceiver* receiver);

    // Field views (EventManager layout: dispatchDepth +4, groups +8 with stride 808,
    // groupCount +0x27748, queue +0x2774c, queued count +0x27a6c, pending attaches
    // +0x27a70 / count +0x280b0, pending detaches +0x280b4 / count +0x286f4).
    int32_t dispatchDepth() const { return depth; }
    int32_t groupCount() const { return groupsUsed; }
    int32_t groupEventId(int32_t group) const;
    std::vector<RetailEventReceiver*> receivers(int32_t group) const;
    int32_t pendingAttachCount() const { return attachesUsed; }
    int32_t pendingDetachCount() const { return detachesUsed; }
    int32_t queuedCount() const { return queuedUsed; }

private:
    struct ListenerGroup {
        std::array<RetailEventReceiver*, capacity> receivers{};
        int32_t count = 0;
        int32_t eventId = 0;
    };
    struct Registration {
        int32_t eventId = 0;
        RetailEventReceiver* receiver = nullptr;
    };

    int32_t depth = 0;
    std::array<ListenerGroup, capacity> groups{};
    int32_t groupsUsed = 0;
    std::array<std::unique_ptr<const RetailEvent>, capacity> queued{};
    int32_t queuedUsed = 0;
    std::array<Registration, capacity> attaches{};
    int32_t attachesUsed = 0;
    std::vector<std::weak_ptr<const bool>> attachLives; // of each pending attach's receiver (port state)
    std::array<Registration, capacity> detaches{};
    int32_t detachesUsed = 0;
};
