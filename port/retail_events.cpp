#include "retail_events.h"
#include "retail_actor_graph.h"
#include "retail_game_object_manager.h"
#include "retail_mission.h"

#include <string>
#include <utility>

namespace {
// The GameObjectManager only runs its LoadGameObject typed read here: the checkpoint creator
// receives the record the original Structs::Checkpoint::Read produced and stops the creation
// before any object is constructed. No other kind is dispatched to.
struct CapturedCheckpoint {
    RetailCheckpointRecord record;
};

struct IndexCreators final : RetailGameObjectFactory, RetailLevelObjectFactory, RetailScenePoolTimer,
                             RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    [[noreturn]] static void none() { throw std::logic_error("The script object index creates no game objects."); }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld&, RetailVehicleRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld&, RetailWeaponRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld&, RetailNpcRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld&, RetailCheckpointRecord r) override
    {
        throw CapturedCheckpoint{std::move(r)};
    }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld&, RetailCheckpointRecord r) override
    {
        throw CapturedCheckpoint{std::move(r)};
    }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld&, RetailSceneCameraRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld&, RetailMarkerRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld&, RetailRocketRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld&, RetailPathRecord) override { none(); }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld&, RetailItemRecord) override { none(); }
    void createSpawnPoint(RetailLevelObjectWorld&, RetailSpawnPointRecord) override { none(); }
    std::shared_ptr<RetailActorScene> constructScene(const std::string&) override { none(); }
    std::shared_ptr<RetailActorScene> constructNode(const std::string&, const std::string&) override { none(); }
    std::uint32_t getRealTime() override { none(); }
    RetailCharacterTarget& player() override { none(); }
    RetailLevelObjectLock& lock() override { none(); }
    void removeChild(RetailActorScene&, RetailActorScene&) override { none(); }
};
}

RetailScriptObjectIndex buildRetailScriptObjectIndex(const CityAssets& city, const CityMetatypeCatalog& metatypes)
{
    IndexCreators creators;
    RetailActorGraph graph;
    RetailScenePoolManager pools(graph, creators);
    RetailLevelObjectTables tables;
    tables.setup();
    RetailGameObjectManager manager({tables, metatypes, pools, graph, creators, creators, creators, creators});
    RetailScriptObjectIndex index;
    index.category.fill(-1);
    for (const auto& district : city.districts) {
        // GameObjectManager::Load 0x315d41 framing: count, then size-prefixed records.
        CityDataStream stream(district.objectsPath, district.objects);
        const auto count = stream.readInt();
        for (int32_t i = 0; i < count; ++i) {
            const auto size = stream.readInt();
            const auto start = stream.tell();
            const auto end = static_cast<int64_t>(start) + size;
            const auto tag = stream.peek4();
            if (tag != 9) {
                const auto basic = stream.readGameObjectBasic();
                RetailScriptObjectRecord record;
                record.tag = tag;
                record.metatype = metatypes.find(basic.name);
                record.position = basic.position;
                // OG-293: LevelObject::Load 0x316fed stores GameObjectBasic::flags (the first word) into +4.
                record.flags = static_cast<uint32_t>(basic.objectFields[0]);
                if (tag == 6 || tag == 13) {
                    stream.seek(static_cast<int64_t>(start));
                    try {
                        manager.loadGameObject(stream);
                        throw std::logic_error("Checkpoint record was not captured.");
                    } catch (const CapturedCheckpoint& captured) {
                        // Checkpoint::Load 0x2f7601 (Shop::Load 0x305d81 repeats the radius store).
                        const auto& r = captured.record;
                        record.checkpoint = RetailScriptCheckpointFields{r.unknown88, r.unknown84, r.unknown80,
                                                                         r.unknown92};
                    }
                }
                // LevelObject::Load: if (s_type[objectType] == -1) s_type[objectType] = data.type.
                if (record.metatype >= 0 && record.metatype < 256 && index.category[record.metatype] == -1)
                    index.category[record.metatype] = basic.objectType;
                index.objects.emplace(basic.name, std::move(record));
            }
            stream.seek(end);
        }
    }
    return index;
}

namespace {
[[noreturn]] void overflow(const char* function, const char* field)
{
    throw RetailEventError(std::string("EventManager::") + function + " writes past " + field +
                           " (retail aliases the following count field).");
}
}

bool RetailEventManager::attach(int32_t eventId, RetailEventReceiver* receiver)
{
    if (attachesUsed >= capacity) overflow("attach", "pendingAttaches[200]");
    attachLives.push_back(receiver ? receiver->life : nullptr);
    attaches[attachesUsed] = {eventId, receiver};
    ++attachesUsed;
    return true;
}

bool RetailEventManager::detach(int32_t eventId, RetailEventReceiver* receiver)
{
    if (detachesUsed >= capacity) overflow("detach", "pendingDetaches[200]");
    detaches[detachesUsed] = {eventId, receiver};
    ++detachesUsed;
    return true;
}

void RetailEventManager::raiseAsync(std::unique_ptr<const RetailEvent> event)
{
    if (queuedUsed >= capacity) overflow("raiseAsync", "queuedEvents[200]");
    queued[queuedUsed] = std::move(event);
    ++queuedUsed;
}

bool RetailEventManager::attachNow(int32_t eventId, RetailEventReceiver* receiver)
{
    int32_t index = -1;
    for (int32_t i = 0; i < groupsUsed; ++i) {
        if (groups[i].eventId == eventId) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        if (groupsUsed >= capacity) overflow("_attach", "groups[200]");
        auto& group = groups[groupsUsed];
        group.eventId = eventId;
        group.receivers[0] = receiver;
        group.count = 1;
        ++groupsUsed;
        return true;
    }
    auto& group = groups[index];
    for (int32_t j = 0; j < group.count; ++j)
        if (group.receivers[j] == receiver) return false;
    if (group.count < 0 || group.count >= capacity) overflow("_attach", "ListenerGroup::receivers[200]");
    group.receivers[group.count] = receiver;
    ++group.count;
    return true;
}

bool RetailEventManager::detachNow(int32_t eventId, RetailEventReceiver* receiver)
{
    int32_t index = -1;
    for (int32_t i = 0; i < groupsUsed; ++i) {
        if (groups[i].eventId == eventId) {
            index = i;
            break;
        }
    }
    if (index < 0) return false;
    auto& group = groups[index];
    for (int32_t j = 0; j < group.count; ++j) {
        if (group.receivers[j] != receiver) continue;
        for (int32_t k = j; k < group.count - 1; ++k) group.receivers[k] = group.receivers[k + 1];
        // Retail clears the slot at the old count (one past the last live receiver).
        if (group.count >= capacity) overflow("_detach", "ListenerGroup::receivers[200]");
        group.receivers[group.count] = nullptr;
        --group.count;
        if (group.count == 0) {
            for (int32_t k = index; k < groupsUsed - 1; ++k) groups[k] = groups[k + 1];
            // Retail resets the slot at the old group count, not the vacated last slot.
            if (groupsUsed >= capacity) overflow("_detach", "groups[200]");
            groups[groupsUsed].eventId = -1;
            groups[groupsUsed].count = 0;
            --groupsUsed;
        }
        return true;
    }
    return false;
}

void RetailEventManager::refresh()
{
    if (depth > 0) return;
    for (int32_t i = 0; i < detachesUsed; ++i) detachNow(detaches[i].eventId, detaches[i].receiver);
    detachesUsed = 0;
    for (int32_t i = 0; i < attachesUsed; ++i) {
        // A receiver created and destroyed since the last refresh: its destructor's detach has run above and found
        // nothing. The original attaches the freed pointer here, and the next raise calls through it.
        if (attaches[i].receiver && attachLives[static_cast<size_t>(i)].expired()) continue;
        attachNow(attaches[i].eventId, attaches[i].receiver);
    }
    attachesUsed = 0;
    attachLives.clear();
}

void RetailEventManager::raise(const RetailEvent& event)
{
    refresh();
    // 0x354962 / 0x3549c6: +4 is raised by 1 and lowered by 1. The original cannot leave a receiver early; natively one
    // can throw, and a depth left raised would make every later refresh do nothing (OG-676).
    struct Dispatching {
        int32_t& depth;
        explicit Dispatching(int32_t& d) : depth(d) { ++depth; }
        ~Dispatching() { --depth; }
        Dispatching(const Dispatching&) = delete;
        Dispatching& operator=(const Dispatching&) = delete;
    } dispatching(depth);
    for (int32_t i = 0; i < groupsUsed; ++i) {
        if (groups[i].eventId != event.eventId()) continue;
        for (int32_t j = 0; j < groups[i].count; ++j) groups[i].receivers[j]->onEvent(event, *this);
        break;
    }
}

void RetailEventManager::update(double)
{
    if (queuedUsed <= 0) return;
    // queued[0] is raised and deleted; the count is not decremented.
    const auto event = std::move(queued[0]);
    if (event) raise(*event);
    throw RetailEventError("EventManager::update 0x003549e1 never dequeues: retail raises the deleted "
                           "queued[0] again while queuedCount is positive.");
}

int32_t RetailEventManager::groupEventId(int32_t group) const
{
    if (group < 0 || group >= groupsUsed) throw RetailEventError("Invalid EventManager group index.");
    return groups[group].eventId;
}

std::vector<RetailEventReceiver*> RetailEventManager::receivers(int32_t group) const
{
    if (group < 0 || group >= groupsUsed) throw RetailEventError("Invalid EventManager group index.");
    const auto& g = groups[group];
    return {g.receivers.begin(), g.receivers.begin() + g.count};
}
