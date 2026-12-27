// OG-760: ActorGetOut (39), Script::executeCommand 0x33af0c, for the Player and for another actor. For the Player it calls
// PlayerTest::stopDriving: (6, true) at 0x33c78a, or (7, true) at 0x33bfaa and then finishedStopDriving while the
// blocking commands are skipped. For every other actor it calls Character::getOutOfVehicle.
//
// The recording host is retail_script_vm_test's, so that file is compiled in here with its main renamed.
#define main retailScriptVmTestMain
#include "retail_script_vm.cpp"
#undef main

namespace {
std::vector<std::string> getOutCalls(const std::string& who, bool skipped)
{
    RecordingHost host;
    host.names["Player"] = host.playerObject;
    host.add("Ped");
    RetailScriptVm vm({{cmd(39, {who})}});
    vm.bind(&host);
    vm.setState(0, State::running, RetailScriptVm::anyContext);
    if (skipped) vm.skipBlockingCommands();
    host.log.clear();
    vm.executeRunningScripts(20);
    vm.bind(nullptr);
    std::vector<std::string> calls;
    for (const auto& row : host.log)
        for (const std::string name : {"playerStopDriving", "playerFinishedStopDriving", "getOutOfVehicle"})
            if (row.rfind(name, 0) == 0) calls.push_back(row);
    return calls;
}

void requireCalls(const std::string& who, bool skipped, const std::vector<std::string>& expected)
{
    const auto calls = getOutCalls(who, skipped);
    std::string text = "ActorGetOut " + who + (skipped ? ", skipped:" : ":");
    for (const auto& call : calls) text += " [" + call + "]";
    require(calls == expected, text);
}
} // namespace

int main()
{
    try {
        requireCalls("Player", false, {"playerStopDriving 6 true"});
        requireCalls("Player", true, {"playerStopDriving 7 true", "playerFinishedStopDriving"});
        for (const bool skipped : {false, true}) {
            const auto calls = getOutCalls("Ped", skipped);
            require(calls.size() == 1 && calls[0].rfind("getOutOfVehicle", 0) == 0, "ActorGetOut of another actor");
        }
        std::cout << "ActorGetOut: the Player's two ways out and another actor's.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
