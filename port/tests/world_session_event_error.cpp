// OG-676: a retail session that ends after an error left an event receiver, while the Player sits in a car.
//
// The loaded session is the one of retail_world_session_test (its Application rig, og486LoadSession and the OG-661 car
// helpers), so that file is compiled in here with its main renamed.
#define main retailWorldSessionTestMain
#include "world_session.cpp"
#undef main

namespace {
// First in group 22, ahead of every AI controller: it throws on one value and, once armed, checks the group at the
// EvPlayer(10) that PlayerTest::stopDriving 0x304701 raises, before the dispatch reaches the receivers behind it.
struct Og676Receiver final : RetailEventReceiver {
    static constexpr std::int32_t failing = 676;
    std::set<const RetailEventReceiver *> controllers; // the AIManager's, recorded before the session ends
    bool armed = false;
    int exits = 0;
    static std::int32_t group(const RetailEventManager &events) {
        for (std::int32_t i = 0; i < events.groupCount(); ++i)
            if (events.groupEventId(i) == 22)
                return i;
        throw std::runtime_error("OG-676: no EvPlayer group");
    }
    void attachFirst(RetailEventManager &events) {
        events.refresh();
        const auto others = events.receivers(group(events));
        for (auto *other : others)
            events.detachNow(22, other);
        events.attachNow(22, this);
        for (auto *other : others)
            events.attachNow(22, other);
    }
    void onEvent(const RetailEvent &event, RetailEventManager &events) override {
        const auto *player = dynamic_cast<const RetailAiEvent *>(&event);
        if (!player)
            return;
        if (player->value() == failing)
            throw std::runtime_error("OG-676: the receiver's own error");
        if (!armed || player->value() != 10)
            return;
        ++exits;
        std::size_t dead = 0;
        for (const auto *receiver : events.receivers(group(events)))
            dead += controllers.count(receiver);
        if (dead) { // the dispatch would call them next
            std::cerr << "OG-676: EvPlayer(10) in GameObjectManager::Clear is about to reach " << dead
                      << " AI controllers that AIManager::clean deleted (dispatch depth " << events.dispatchDepth() << ")\n"
                      << std::flush;
            std::_Exit(1);
        }
    }
};

void seatedTeardownAfterError(const std::filesystem::path &directory) {
    std::vector<unsigned> played;
    auto app = std::make_unique<Application>(directory, std::make_unique<RecordingMedia>(played));
    app->audio.attachRadio(loadRetailRadio(app->files), app->randomizer);
    auto session = std::make_unique<RetailWorldSession>(app->owners());
    app->session = session.get();
    app->hosts.bind(*session);
    session->enterLoading();
    og486LoadSession(*app, *session);
    session->host().setCinematicState(0); // as retailSeatedTeardown: getVehicle answers the car outside a cinematic
    auto &events = session->host().events();
    Og676Receiver receiver;
    receiver.attachFirst(events);
    og661Seat(*session, *og661Cars(*session, 1)[0]);
    // SpawnPoint::spawn's steps for an NPC: SpawnGameObject, OnSpawn, AIManager::addAI(npc, 0) (0x306966).
    auto &npc = dynamic_cast<RetailNpc &>(session->loader().manager()->spawnGameObject(54));
    npc.onSpawn();
    app->ai.manager().addAI(app->ai.npc(npc), 0);

    const auto error = rejection([&] { events.raise(RetailAiEvent(22, Og676Receiver::failing, nullptr)); });
    require(error == "OG-676: the receiver's own error", "OG-676: the original error reaches the caller: " + error);
    // ApplicationWorld::quit's refresh, then ~RetailWorldSession: AIManager::clean, GameObjectManager::Clear.
    events.refresh();
    for (const auto &c : app->ai.manager().npcControllers())
        receiver.controllers.insert(c.get());
    for (const auto &c : app->ai.manager().vehicleControllers())
        receiver.controllers.insert(c.get());
    std::size_t attached = 0;
    for (const auto *r : events.receivers(Og676Receiver::group(events)))
        attached += receiver.controllers.count(r);
    require(attached > 0, "OG-676: the loaded session has AI controllers in the EvPlayer group");
    receiver.armed = true;
    session.reset();
    app->session = nullptr;
    require(receiver.exits == 1, "OG-676: the seated Player's car raised EvPlayer(10) in Clear");
    std::cout << "OG-676: a session with " << attached
              << " attached AI controllers ended after a receiver's error, with the Player in a car\n";
}
} // namespace

int main(int argc, char **argv) {
    session_test::installTestCleanup();
    try {
        if (argc < 3 || std::string(argv[1]) != "--assets")
            throw std::runtime_error("usage: retail_session_event_error_test --assets <retail assets>");
        seatedTeardownAfterError(argv[2]);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
