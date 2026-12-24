// OG-676: a retail session that ends after an error left an event receiver, while the Player sits in a car.
//
// The loaded session is the one of retail_world_session_test (its Application rig, og486LoadSession and the OG-661 car
// helpers), so that file is compiled in here with its main renamed.
#define main retailWorldSessionTestMain
#include "world_session.cpp"
#undef main
#include "../error_report.h"

#include <fstream>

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

// OG-678: an error in the destructor of an object that ~RetailWorldSession deletes. The child process loads a session,
// adds a pooled scene whose release throws, and ends the session. SceneNodeManager::tearDown deletes the scene inside
// noexcept destructors, so no try block sees the error. Its text and the step must be on stderr.
struct Og678ThrowingScene final : RetailScenePoolFactory {
    Application &app;
    explicit Og678ThrowingScene(Application &a) : app(a) {}
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        return {new RetailActorScene(RetailActorLoadedResource::load(app.files, name)),
                [](RetailActorScene *) { throw std::logic_error("OG-678: the scene cannot be released"); }};
    }
};
[[noreturn]] void teardownErrorChild(const std::filesystem::path &directory, const std::filesystem::path &logDirectory) {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    startErrorReport(logDirectory / errorLogName, errorDialogPrint); // OG-684, as the game does; the dialog on stderr
    std::vector<unsigned> played;
    auto app = std::make_unique<Application>(directory, std::make_unique<RecordingMedia>(played));
    app->audio.attachRadio(loadRetailRadio(app->files), app->randomizer);
    auto session = std::make_unique<RetailWorldSession>(app->owners());
    app->session = session.get();
    app->hosts.bind(*session);
    session->enterLoading();
    og486LoadSession(*app, *session);
    Og678ThrowingScene factory(*app);
    auto &pools = session->pools();
    // Another name for the glow's file, so that the pool is a new one with this factory.
    const int pool = pools.findOrCreatePool("././collectible_glow.bdae", 1, &factory);
    if (!pools.grab(pool, nullptr, 0, nullptr))
        throw std::runtime_error("OG-678: the pool gave no scene");
    std::cerr << "OG-678: the session ends\n" << std::flush;
    session.reset();
    std::exit(0); // not reached: the destructor reports the error
}
void teardownErrorReported(const std::string &program, const std::string &directory) {
    const auto logDirectory = session_test::freshTestDirectory("opengangstar_teardown_report");
    std::fflush(nullptr);
    std::FILE *pipe = _popen(("\"\"" + program + "\" --teardown-child \"" + directory + "\" \"" +
                              logDirectory.string() + "\" 2>&1\"").c_str(), "r");
    require(pipe != nullptr, "OG-678: the child process started");
    std::string text;
    char buffer[256];
    while (std::fgets(buffer, sizeof buffer, pipe))
        text += buffer;
    const int code = _pclose(pipe);
    require(code == 3 && text.find("OG-678: the session ends") != std::string::npos &&
                text.find("teardown failure in GS3DStuff::tearDown SceneNodeManager::tearDown 0x3221ad: OG-678: the "
                          "scene cannot be released") != std::string::npos,
            "OG-678: ~RetailWorldSession reports the step and the error: exit " + std::to_string(code) + ", " +
                text.substr(text.size() > 600 ? text.size() - 600 : 0));
    // OG-684's log and dialog carry the same reason, and only this one: the abort that follows adds nothing.
    const std::string reason = "Teardown failure in GS3DStuff::tearDown SceneNodeManager::tearDown 0x3221ad: OG-678: the "
                               "scene cannot be released";
    std::ifstream file(logDirectory / errorLogName);
    std::string line, more;
    require(std::getline(file, line) && line.find(reason) != std::string::npos && !std::getline(file, more),
            "OG-678: the error log holds the reason once: " + line + more);
    const auto dialog = text.find("Error dialog: ");
    require(dialog != std::string::npos && text.find(reason, dialog) != std::string::npos &&
                text.find("Error dialog: ", dialog + 1) == std::string::npos,
            "OG-678: the dialog shows the reason once: " + text);
    std::cout << "OG-678: an error in a deleted object's destructor is reported with its teardown step\n";
}
} // namespace

int main(int argc, char **argv) {
    session_test::installTestCleanup();
    try {
        if (argc >= 4 && std::string(argv[1]) == "--teardown-child")
            teardownErrorChild(argv[2], argv[3]);
        if (argc >= 3 && std::string(argv[1]) == "--teardown-report") {
            teardownErrorReported(argv[0], argv[2]);
            return 0;
        }
        if (argc < 3 || std::string(argv[1]) != "--assets")
            throw std::runtime_error("usage: retail_session_event_error_test --assets <retail assets>");
        seatedTeardownAfterError(argv[2]);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
