# OG-445: runs gangstar-wch.exe under VK_LAYER_KHRONOS_validation and fails on any validation error.
# cmake -DEXE=<gangstar-wch.exe> -DASSETS=<extracted game data> -DWORK=<scratch folder> -DMODE=<--smoke-test|...>
#       -P vulkan_validation.cmake
# The save folder is a fresh WORK/saves, deleted afterwards. When the layer is not installed the loader ignores
# VK_INSTANCE_LAYERS, the layer neither announces nor creates its log file, and the script prints the skip line
# that the test's SKIP_REGULAR_EXPRESSION matches (cmake_language(EXIT) needs CMake 3.29; the port requires 3.24).
foreach(required EXE ASSETS WORK MODE)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "vulkan_validation.cmake: ${required} is not set.")
    endif()
endforeach()
separate_arguments(mode_args NATIVE_COMMAND "${MODE}")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/saves")
set(log "${WORK}/validation.log")
set(ENV{VK_INSTANCE_LAYERS} "VK_LAYER_KHRONOS_validation")
set(ENV{VK_LAYER_REPORT_FLAGS} "error,warn")
set(ENV{VK_LAYER_DEBUG_ACTION} "VK_DBG_LAYER_ACTION_LOG_MSG")
set(ENV{VK_LAYER_LOG_FILENAME} "${log}")
set(ENV{VK_LAYER_ENABLE_MESSAGE_LIMIT} "false")
execute_process(COMMAND "${EXE}" "${ASSETS}" --save-dir "${WORK}/saves" ${mode_args}
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
file(REMOVE_RECURSE "${WORK}/saves")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "gangstar-wch.exe ${MODE} exited with ${result}:\n${errors}")
endif()
# The layer creates the log file at instance creation even when it reports nothing; either sign means it ran, so a
# changed announcement wording cannot turn the test into a silent skip.
if(NOT output MATCHES "Validation Layer Info - Logging validation error to" AND NOT EXISTS "${log}")
    message("OG-445 skip: VK_LAYER_KHRONOS_validation is not installed.")
    return()
endif()
set(messages "")
if(EXISTS "${log}")
    file(STRINGS "${log}" messages REGEX "^Validation Error: ")
endif()
list(LENGTH messages count)
if(count GREATER 0)
    file(READ "${log}" text)
    message(FATAL_ERROR "${count} Vulkan validation errors in gangstar-wch.exe ${MODE}:\n${text}")
endif()
message("gangstar-wch.exe ${MODE}: no Vulkan validation errors.")
