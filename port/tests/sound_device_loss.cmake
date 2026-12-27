# OG-762 (AUDIO.md "A missing or lost sound device"): runs gangstar-wch.exe once as it is, then with failing waveOut calls
# (OPENGANGSTAR_AUDIO_FAULTS), and fails unless each run ends well and says the same.
# cmake -DEXE=<gangstar-wch.exe> -DASSETS=<extracted game data> -DWORK=<scratch folder> -DMODE=<--drive-radio-smoke-test ...>
#       -P sound_device_loss.cmake
foreach(required EXE ASSETS WORK MODE)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "sound_device_loss.cmake: ${required} is not set.")
    endif()
endforeach()
separate_arguments(mode_args NATIVE_COMMAND "${MODE}")
file(REMOVE_RECURSE "${WORK}")

# `losses`, `returns`: how many of each the run has to report.
function(run name faults losses returns)
    if(faults STREQUAL "")
        unset(ENV{OPENGANGSTAR_AUDIO_FAULTS})
    else()
        set(ENV{OPENGANGSTAR_AUDIO_FAULTS} "${faults}")
    endif()
    file(MAKE_DIRECTORY "${WORK}/saves")
    execute_process(COMMAND "${EXE}" "${ASSETS}" --save-dir "${WORK}/saves" ${mode_args}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    file(REMOVE_RECURSE "${WORK}/saves")
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: gangstar-wch.exe ${MODE} exited with ${result} (${faults}):\n${errors}")
    endif()
    string(REGEX MATCHALL "The sound device is lost " lost "${errors}")
    string(REGEX MATCHALL "The sound device is back" back "${errors}")
    list(LENGTH lost lost)
    list(LENGTH back back)
    if(NOT "${lost} ${back}" STREQUAL "${losses} ${returns}")
        message(FATAL_ERROR "${name}: ${lost} losses and ${back} returns, not ${losses} and ${returns} (${faults}):\n${errors}")
    endif()
    string(REGEX REPLACE "[^\n]*frame timing[^\n]*\n" "" output "${output}")
    if(name STREQUAL "plain")
        set(plain_output "${output}" PARENT_SCOPE)
    elseif(NOT output STREQUAL plain_output)
        message(FATAL_ERROR "${name}: the game went another way (${faults}):\n${output}\nWithout a fault:\n${plain_output}")
    endif()
endfunction()

run(plain "" 0 0)
run(never "all:0:badDeviceId*999999999" 1 0)
run(start "all:0:noDriver*150" 1 1)
# The sound comes back a second of real time after the loss: the session must last that long after the second one.
run(again "all:60:noDriver*100,all:300:invalHandle*100" 2 2)
message("gangstar-wch.exe ${MODE}: the same game with a sound device that is missing, lost and back.")
