// OG-746: the camera commands of the retail scripts as RetailScriptVm gives them to CameraManager.
//
// Script::executeCommand 0x33b5a4, CamSet (12): setSceneCamera(findObject(argument1)), enterMode(3, 0, argument2 /
// 1000.0f, or 0 while the blocking commands are skipped), touch inputs off. 0x33b552, CamDefault (13): setSceneCamera(0),
// then mode 0 on the Player over argument1 / 1000.0f, or mode 2 on the enabled car they sit in over 0.1 s, touch inputs
// on. tests/cinematic_cameras.cpp plays the same commands through RetailCameraManager; here the interpreter runs each one.
//
// The recording host is retail_script_vm_test's, so that file is compiled in here with its main renamed.
#define main retailScriptVmTestMain
#include "retail_script_vm.cpp"
#undef main

namespace {
// What one command, alone in its script, asks of the camera owner.
std::vector<std::string> cameraCalls(const RetailScriptCommand& command, bool skipped, bool seated)
{
    RecordingHost host;
    const Object car = host.add("car");
    if (seated) {
        host.vehicles[host.playerObject] = car;
        host.enabled.insert(car);
    }
    if (command.opcode == 12) host.add(command.text(1));
    RetailScriptVm vm({{command}});
    vm.bind(&host);
    vm.setState(0, RetailScriptVm::State::running, RetailScriptVm::anyContext);
    if (skipped) vm.skipBlockingCommands();
    host.log.clear();
    vm.executeRunningScripts(20);
    vm.bind(nullptr);
    std::vector<std::string> calls;
    for (const auto& row : host.log)
        for (const std::string name : {"setSceneCamera ", "cameraEnterMode ", "setTouchScreenInputs "})
            if (row.rfind(name, 0) == 0) calls.push_back(row);
    return calls;
}

std::string seconds(int32_t milliseconds)
{
    std::ostringstream out;
    out << milliseconds / 1000.0f;
    return out.str();
}
} // namespace

int main(int argc, char** argv)
{
    try {
        require(argc == 3 && std::string(argv[1]) == "--assets", "usage: retail_script_vm_cameras_test --assets <root>");
        ResourceFileSystem files(argv[2]);
        const auto scripts = decodeRetailScriptProgram(loadCityScriptProgram(files));
        size_t sets = 0, defaults = 0, timed = 0;
        for (size_t script = 0; script < scripts.size(); ++script)
            for (size_t i = 0; i < scripts[script].size(); ++i) {
                const auto& command = scripts[script][i];
                if (command.opcode != 12 && command.opcode != 13) continue;
                const bool set = command.opcode == 12;
                for (const bool skipped : {false, true})
                    for (const bool seated : {false, true}) {
                        const auto time = command.number(set ? 2 : 1);
                        const std::vector<std::string> expected = set
                            ? std::vector<std::string>{"setSceneCamera " + command.text(1),
                                                       "cameraEnterMode 3 0 " + seconds(skipped ? 0 : time) + " 0",
                                                       "setTouchScreenInputs false"}
                            : std::vector<std::string>{"setSceneCamera 0",
                                                       seated ? std::string("cameraEnterMode 2 car 0.1 0")
                                                              : "cameraEnterMode 0 Player " + seconds(time) + " 0",
                                                       "setTouchScreenInputs true"};
                        const auto calls = cameraCalls(command, skipped, seated);
                        if (calls == expected) continue;
                        std::string message = "script " + std::to_string(script) + " command " + std::to_string(i) + ":";
                        for (const auto& row : calls) message += "\n  VM:       " + row;
                        for (const auto& row : expected) message += "\n  original: " + row;
                        throw std::runtime_error(message);
                    }
                ++(set ? sets : defaults);
                timed += command.number(set ? 2 : 1) > 0;
            }
        require(sets > 0 && defaults > 0 && timed > 0, "the retail scripts have no timed camera commands");
        std::cout << sets << " CamSets and " << defaults << " CamDefaults, " << timed << " with a transition: the VM asks for each\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
