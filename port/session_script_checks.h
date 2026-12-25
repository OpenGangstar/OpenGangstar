#pragma once

// OG-748: --session-script-smoke-test <script>[:<case>] --retail-session. The retail session continues from a save that runs
// one script, and the harness brings about what each of its commands waits for: it puts the player or his car on the checkpoint
// (ScriptManager::moveObject), makes him take the car by the car button, deals the damage a target needs, sets the wanted level,
// and taps the dialogs. It never writes a script's state, a command index or a result, so the script goes on by itself or stands.
#include "application_input_smoke.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

class ResourceFileSystem;

struct SessionScriptCheckRequest {
    int32_t script = -1; // -1: none
    // Empty: the script's own way to its end. lost, death, death-in-scene, arrest, arrest-refused and arrest-seated fail once
    // on the way, as does timeout (the mission's timer); crew, leave, seated and traffic do something else on it.
    std::string variant;
    bool started = false; // the game's: the save's script ran when the world was loaded
};
// "<script>[:<case>]"; throws for anything else.
SessionScriptCheckRequest parseSessionScriptCheck(const std::string& text);
// The game data's Gangstar2.sav with the one running script (block 15) in its context (block 12), into the save directory.
void writeSessionScriptSave(ResourceFileSystem& assets, int32_t script);

bool sessionScriptRuns(RetailWorldSession& session, int32_t script);

// `draws(on)`: whether the next frame is drawn; `frameDigest`: the digest of the last drawn frame. Throws when the script
// does not get to its end, or the case does not end as it should.
void runSessionScriptCheck(const SessionInputSmoke& game, const SessionScriptCheckRequest& request,
                           const std::function<void(bool)>& draws, const std::function<uint64_t()>& frameDigest);
