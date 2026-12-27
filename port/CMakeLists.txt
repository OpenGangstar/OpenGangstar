cmake_minimum_required(VERSION 3.24)
project(OpenGangstarWindows LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Configure the port for 64-bit Windows. Use -A x64 with Visual Studio.")
endif()
if(MSVC AND NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "The native port requires the AMD64 toolchain. Use -A x64.")
endif()
# OG-154: Debug executables link without the incremental linker. CMake's Debug default
# (/INCREMENTAL) patches the previous image through its .ilk, and the transient
# LNK1163 "invalid selection for COMDAT section" seen on the first Debug link after
# integrating source changes succeeded on the next full link of the same objects.
# Release already links with /INCREMENTAL:NO; compile flags are unchanged.
if(MSVC)
    add_link_options("$<$<CONFIG:Debug>:/INCREMENTAL:NO>")
endif()

find_path(VULKAN_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include" REQUIRED)
find_program(GLSLC NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
set(city_shaders)
foreach(stage vert frag)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/city.${stage}")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/city_${stage}.inc")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${GLSLC}" --target-env=vulkan1.0 -mfmt=c "${source}" -o "${output}"
        DEPENDS "${source}" VERBATIM)
    list(APPEND city_shaders "${output}")
endforeach()
# OG-752: the session's 2D layers (session_ui_renderer.cpp).
set(session_ui_shaders)
foreach(stage vert frag)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/session_ui.${stage}")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/session_ui_${stage}.inc")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${GLSLC}" --target-env=vulkan1.0 -O -mfmt=c "${source}" -o "${output}"
        DEPENDS "${source}" VERBATIM)
    list(APPEND session_ui_shaders "${output}")
endforeach()
# The port builds against the original sources at the superproject's pinned
# gangstar-wch commit. When the submodule checkout has moved past that pin (for
# example while decompilation continues there), export the pinned src/game tree
# into the build directory instead of patching newer sources. Worker worktrees
# without an initialized submodule may pass -DWCH_SOURCE=<path> explicitly.
set(wch_checkout "${CMAKE_CURRENT_SOURCE_DIR}/../games/gangstar-wch")
set(wch_default "${wch_checkout}/src/game")
if(NOT DEFINED WCH_SOURCE OR WCH_SOURCE STREQUAL "")
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" ls-tree HEAD games/gangstar-wch
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
        OUTPUT_VARIABLE wch_tree OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE wch_tree_result)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
        WORKING_DIRECTORY "${wch_checkout}"
        OUTPUT_VARIABLE wch_head OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE wch_head_result)
    string(REGEX MATCH "[0-9a-f]+\tgames/gangstar-wch$" wch_pin_field "${wch_tree}")
    string(REGEX REPLACE "\t.*" "" wch_pin "${wch_pin_field}")
    set(wch_resolved "${wch_default}")
    if(EXISTS "${wch_checkout}/.git" AND wch_tree_result EQUAL 0 AND wch_head_result EQUAL 0 AND wch_pin AND NOT wch_pin STREQUAL wch_head)
        set(wch_export "${CMAKE_CURRENT_BINARY_DIR}/wch-pinned")
        set(wch_stamp "${wch_export}/.pinned-commit")
        set(wch_stamped "")
        if(EXISTS "${wch_stamp}")
            file(READ "${wch_stamp}" wch_stamped)
        endif()
        if(NOT wch_stamped STREQUAL wch_pin)
            message(STATUS "gangstar-wch checkout ${wch_head} differs from pin ${wch_pin}; exporting pinned src/game")
            file(REMOVE_RECURSE "${wch_export}")
            file(MAKE_DIRECTORY "${wch_export}")
            execute_process(COMMAND "${GIT_EXECUTABLE}" archive --format=tar -o "${wch_export}/src.tar" "${wch_pin}" src/game
                WORKING_DIRECTORY "${wch_checkout}" RESULT_VARIABLE wch_archive_result)
            if(NOT wch_archive_result EQUAL 0)
                message(FATAL_ERROR "Could not export pinned gangstar-wch commit ${wch_pin} from the submodule checkout.")
            endif()
            file(ARCHIVE_EXTRACT INPUT "${wch_export}/src.tar" DESTINATION "${wch_export}")
            file(REMOVE "${wch_export}/src.tar")
            file(WRITE "${wch_stamp}" "${wch_pin}")
        endif()
        set(wch_resolved "${wch_export}/src/game")
    endif()
    set(WCH_SOURCE "${wch_resolved}")
endif()
if(NOT EXISTS "${WCH_SOURCE}/persistence/StreamReader.cpp")
    message(FATAL_ERROR "Initialize the gangstar-wch submodule before configuring the port.")
endif()

include(cmake/GameSources.cmake)

include(FetchContent)
set(ZLIB_BUILD_SHARED OFF)
set(ZLIB_BUILD_TESTING OFF)
set(ZLIB_INSTALL OFF)
FetchContent_Declare(zlib
    URL https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz
        https://zlib.net/fossils/zlib-1.4.tar.gz
    URL_HASH SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(zlib)
include(cmake/GameSWF.cmake)
include(cmake/Vorbis.cmake)
include(cmake/Box2D.cmake)
include(cmake/Jpeg.cmake)

add_library(opengangstar_physics STATIC retail_physics.cpp retail_height.cpp retail_steering.cpp retail_contacts.cpp retail_jump.cpp retail_actor_physics.cpp retail_jump_surface.cpp retail_world.cpp retail_actor_controller.cpp retail_scene.cpp retail_actor_heading.cpp retail_npc_path.cpp retail_random_position.cpp retail_random48.cpp retail_actor_scene.cpp retail_actor_graph.cpp retail_actor_shadow.cpp retail_actor_pose.cpp retail_actor_floor.cpp retail_actor_position.cpp retail_actor_material.cpp retail_deformation.cpp retail_timeline.cpp retail_actor_target.cpp retail_actor_resource.cpp retail_weapon.cpp retail_actor_animation_host.cpp retail_character_reload.cpp retail_character_target.cpp retail_actor_deformation.cpp retail_game_object_list.cpp)
target_include_directories(opengangstar_physics PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(opengangstar_physics PUBLIC opengangstar_box2d opengangstar_assets)
if(MSVC)
    target_compile_options(opengangstar_physics PRIVATE /fp:strict /we4302 /we4311 /we4312)
endif()

add_library(opengangstar_assets STATIC
    asset_reader.cpp
    bres_animation.cpp
    bres_material.cpp
    bres_mesh.cpp
    bres_particles.cpp
    bres_reader.cpp
    bres_scene.cpp
    bres_texture.cpp
    game_assets.cpp
    metatype_loader.cpp
    navigation_loader.cpp
    script_program.cpp
    retail_animation.cpp
    retail_actor_animation.cpp
    retail_skinning.cpp
    retail_morph.cpp
    retail_skin_bounds.cpp
    retail_material.cpp
    retail_material_renderer.cpp
    filesystem.cpp
    retail_audio.cpp
    retail_radio.cpp
    retail_save.cpp
    retail_achievements.cpp
    retail_constants.cpp
    retail_sprite.cpp
    retail_minimap.cpp
    retail_mission.cpp
    session_ui_reference.cpp
    texture.cpp
    vorbis_audio.cpp
    wave_output.cpp
    "${WCH_SOURCE}/persistence/FileSystemBase.cpp"
    "${WCH_SOURCE}/persistence/StreamReader.cpp")
target_compile_features(opengangstar_assets PUBLIC cxx_std_17)
target_include_directories(opengangstar_assets PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${WCH_SOURCE}/persistence")
target_link_libraries(opengangstar_assets PRIVATE ole32 shell32 uuid windowscodecs vorbisfile winmm opengangstar_jpeg6b)

add_executable(gangstar-wch
    application_input.cpp
    application_input_smoke.cpp
    application_world.cpp
    session_frame_renderer.cpp
    session_script_checks.cpp
    session_damage_smoke.cpp
    session_achievement_smoke.cpp
    session_smokes.cpp
    error_report.cpp
    intro_movie.cpp
    main.cpp
    menu_font.cpp
    menu_raster.cpp
    menu_runtime.cpp
    menu_swf.cpp
    private_desktop.cpp
    session_ui_compare.cpp
    session_ui_renderer.cpp
    startup_logo.cpp
    startup_loop.cpp
    vulkan_device.cpp
    vulkan_recovery.cpp
    window_pause.cpp
    world_material_pipelines.cpp
    world_static_batches.cpp
    ${city_shaders}
    ${session_ui_shaders}
)
target_compile_features(gangstar-wch PRIVATE cxx_std_17)
target_compile_definitions(gangstar-wch PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX VK_NO_PROTOTYPES VK_USE_PLATFORM_WIN32_KHR)
target_include_directories(gangstar-wch PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${VULKAN_HEADERS}" "${WIN32_GAME_SOURCE}/ai"
    "${WIN32_GAME_SOURCE}/input" "${WCH_SOURCE}/persistence")
target_link_libraries(gangstar-wch PRIVATE gdi32 mfplat mfreadwrite mfuuid ole32 user32 winmm wtsapi32 xinput9_1_0
    ZLIB::ZLIBSTATIC gameswf_core opengangstar_assets opengangstar_physics)

opengangstar_copy_jpeg_notice(gangstar-wch)

include(CTest)
if(BUILD_TESTING)
    # OG-648: the results the renderer recovers from, and the switch that injects them.
    add_executable(vulkan_recovery_test tests/vulkan_recovery.cpp vulkan_recovery.cpp)
    target_compile_features(vulkan_recovery_test PRIVATE cxx_std_17)
    target_compile_definitions(vulkan_recovery_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX VK_NO_PROTOTYPES)
    target_include_directories(vulkan_recovery_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${VULKAN_HEADERS}")
    add_test(NAME vulkan_recovery COMMAND vulkan_recovery_test)

    # OG-752: every kind of 2D draw on the graphics device against the CPU reference, without a window. The second run has the
    # validation layer on.
    add_executable(session_ui_renderer_test tests/session_ui_renderer.cpp session_ui_renderer.cpp vulkan_recovery.cpp
        ${session_ui_shaders})
    target_compile_features(session_ui_renderer_test PRIVATE cxx_std_17)
    target_compile_definitions(session_ui_renderer_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX VK_NO_PROTOTYPES)
    target_include_directories(session_ui_renderer_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}"
        "${VULKAN_HEADERS}")
    target_link_libraries(session_ui_renderer_test PRIVATE opengangstar_assets)
    add_test(NAME session_ui_renderer COMMAND session_ui_renderer_test)
    set_tests_properties(session_ui_renderer PROPERTIES SKIP_REGULAR_EXPRESSION "OG-752 skip: ")
    # OG-749: the desktop of an automated run's own.
    add_executable(private_desktop_test tests/private_desktop.cpp private_desktop.cpp)
    target_compile_features(private_desktop_test PRIVATE cxx_std_17)
    target_compile_definitions(private_desktop_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(private_desktop_test PRIVATE user32)
    add_test(NAME private_desktop COMMAND private_desktop_test)
    # OG-746: a start without a smoke option (tests/background_start.cpp).
    add_executable(background_start_test tests/background_start.cpp private_desktop.cpp)
    target_compile_features(background_start_test PRIVATE cxx_std_17)
    target_compile_definitions(background_start_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(background_start_test PRIVATE ole32 user32 winmm)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME background_start COMMAND background_start_test "$<TARGET_FILE:gangstar-wch>"
            "${OPENGANGSTAR_RETAIL_ASSETS}" "${CMAKE_CURRENT_BINARY_DIR}/background_start/$<CONFIG>")
        set_tests_properties(background_start PROPERTIES SKIP_REGULAR_EXPRESSION "OG-746 skip: " RUN_SERIAL TRUE TIMEOUT 300)
    endif()
    # OG-763: the input before the main menu (tests/startup_input.cpp): its rules, then the program played by messages.
    add_executable(startup_input_test tests/startup_input.cpp private_desktop.cpp win32_touch.cpp
        "${WIN32_GAME_SOURCE}/input/TouchScreenBase.cpp")
    target_compile_features(startup_input_test PRIVATE cxx_std_17)
    target_compile_definitions(startup_input_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_include_directories(startup_input_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${WIN32_GAME_SOURCE}/input")
    target_link_libraries(startup_input_test PRIVATE user32 xinput9_1_0)
    add_test(NAME startup_input COMMAND startup_input_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME startup_input_game COMMAND startup_input_test "$<TARGET_FILE:gangstar-wch>"
            "${OPENGANGSTAR_RETAIL_ASSETS}" "${CMAKE_CURRENT_BINARY_DIR}/startup_input/$<CONFIG>")
        set_tests_properties(startup_input_game PROPERTIES RUN_SERIAL TRUE TIMEOUT 400)
    endif()
    # OG-724: the window messages that pause and resume the application.
    add_executable(window_pause_test tests/window_pause.cpp window_pause.cpp)
    target_compile_features(window_pause_test PRIVATE cxx_std_17)
    target_compile_definitions(window_pause_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_include_directories(window_pause_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(window_pause_test PRIVATE user32 wtsapi32)
    add_test(NAME window_pause COMMAND window_pause_test)
    add_executable(retail_actor_deformation_test tests/retail_actor_deformation.cpp)
    target_link_libraries(retail_actor_deformation_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_deformation_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_deformation COMMAND retail_actor_deformation_test)

    add_executable(retail_game_object_list_test tests/retail_game_object_list.cpp)
    target_link_libraries(retail_game_object_list_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_game_object_list_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_game_object_list COMMAND retail_game_object_list_test)

    add_executable(retail_character_target_test tests/retail_character_target.cpp)
    target_link_libraries(retail_character_target_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_character_target_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_character_target COMMAND retail_character_target_test)

    add_executable(retail_metatypes_test tests/retail_metatypes.cpp)
    target_link_libraries(retail_metatypes_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_metatypes_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_metatypes COMMAND retail_metatypes_test)

    add_executable(retail_character_reload_test tests/retail_character_reload.cpp)
    target_link_libraries(retail_character_reload_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_character_reload_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_character_reload COMMAND retail_character_reload_test)

    add_executable(retail_actor_animation_host_test tests/retail_actor_animation_host.cpp)
    target_link_libraries(retail_actor_animation_host_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_animation_host_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_animation_host COMMAND retail_actor_animation_host_test)

    add_executable(retail_actor_finalizer_test tests/retail_actor_finalizer.cpp)
    target_link_libraries(retail_actor_finalizer_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_finalizer_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_finalizer COMMAND retail_actor_finalizer_test)

    add_executable(retail_weapon_test tests/retail_weapon.cpp)
    target_link_libraries(retail_weapon_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_weapon_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_weapon COMMAND retail_weapon_test)

    add_executable(retail_actor_resource_test tests/retail_actor_resource.cpp)
    target_link_libraries(retail_actor_resource_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_resource_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_resource COMMAND retail_actor_resource_test)

    add_executable(retail_actor_target_test tests/retail_actor_target.cpp)
    target_link_libraries(retail_actor_target_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_target_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_target COMMAND retail_actor_target_test)

    add_executable(retail_timeline_test tests/retail_timeline.cpp)
    target_link_libraries(retail_timeline_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_timeline_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_timeline COMMAND retail_timeline_test)

    add_executable(retail_deformation_test tests/retail_deformation.cpp)
    target_link_libraries(retail_deformation_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_deformation_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_deformation COMMAND retail_deformation_test)

    add_executable(retail_actor_material_test tests/retail_actor_material.cpp)
    target_link_libraries(retail_actor_material_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_material_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_material COMMAND retail_actor_material_test)

    add_executable(retail_actor_bounds_test tests/retail_actor_bounds.cpp)
    target_link_libraries(retail_actor_bounds_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_bounds_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_bounds COMMAND retail_actor_bounds_test)

    add_executable(retail_actor_graph_test tests/retail_actor_graph.cpp)
    target_link_libraries(retail_actor_graph_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_graph_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_graph COMMAND retail_actor_graph_test)

    add_executable(retail_scene_graph_test tests/retail_scene_graph.cpp)
    target_link_libraries(retail_scene_graph_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_scene_graph_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_scene_graph COMMAND retail_scene_graph_test)

    add_executable(retail_vertex_streams_test tests/retail_vertex_streams.cpp)
    target_link_libraries(retail_vertex_streams_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_vertex_streams_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_vertex_streams COMMAND retail_vertex_streams_test)

    add_executable(retail_actor_position_test tests/retail_actor_position.cpp)
    target_link_libraries(retail_actor_position_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_position_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_position COMMAND retail_actor_position_test)

    add_executable(retail_actor_floor_test tests/retail_actor_floor.cpp retail_actor_position.cpp)
    target_link_libraries(retail_actor_floor_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_floor_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_floor COMMAND retail_actor_floor_test)

    add_executable(retail_skin_catalog_test tests/retail_skin_catalog.cpp)
    target_link_libraries(retail_skin_catalog_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_skin_catalog_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_skin_catalog COMMAND retail_skin_catalog_test)

    add_executable(retail_skin_bounds_test tests/retail_skin_bounds.cpp)
    target_link_libraries(retail_skin_bounds_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_skin_bounds_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_skin_bounds COMMAND retail_skin_bounds_test)

    add_executable(retail_actor_pose_test tests/retail_actor_pose.cpp retail_actor_floor.cpp retail_actor_position.cpp)
    target_link_libraries(retail_actor_pose_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_pose_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_pose COMMAND retail_actor_pose_test)

    add_executable(retail_actor_shadow_test tests/retail_actor_shadow.cpp retail_actor_pose.cpp retail_actor_floor.cpp retail_actor_position.cpp)
    target_link_libraries(retail_actor_shadow_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_shadow_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_shadow COMMAND retail_actor_shadow_test)

    add_executable(retail_material_test tests/retail_material.cpp)
    target_link_libraries(retail_material_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_material_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_material COMMAND retail_material_test)

    # OG-168 material-renderer registry (CNullDriver::addMaterialRenderer 0x2c28cd).
    add_executable(retail_material_renderer_test tests/retail_material_renderer.cpp)
    target_link_libraries(retail_material_renderer_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_material_renderer_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_material_renderer COMMAND retail_material_renderer_test)

    add_executable(animation_library_test tests/animation_library.cpp)
    target_link_libraries(animation_library_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(animation_library_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME animation_library COMMAND animation_library_test)

    add_executable(retail_morph_test tests/retail_morph.cpp)
    target_link_libraries(retail_morph_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_morph_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_morph COMMAND retail_morph_test)

    add_executable(retail_actor_scene_test tests/retail_actor_scene.cpp)
    target_link_libraries(retail_actor_scene_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_actor_scene_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_scene COMMAND retail_actor_scene_test)

    add_executable(retail_height_from_test tests/retail_height_from.cpp)
    target_link_libraries(retail_height_from_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_height_from_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_height_from COMMAND retail_height_from_test)

    add_executable(retail_skinning_test tests/retail_skinning.cpp)
    target_link_libraries(retail_skinning_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_skinning_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_skinning COMMAND retail_skinning_test)

    add_executable(retail_random48_test tests/retail_random48.cpp)
    target_link_libraries(retail_random48_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_random48_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_random48 COMMAND retail_random48_test)

    add_executable(retail_animation_pose_test tests/retail_animation_pose.cpp)
    target_link_libraries(retail_animation_pose_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_animation_pose_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_animation_pose COMMAND retail_animation_pose_test)

    add_executable(retail_random_position_test tests/retail_random_position.cpp)
    target_link_libraries(retail_random_position_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_random_position_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_random_position COMMAND retail_random_position_test)

    add_executable(retail_npc_path_test tests/retail_npc_path.cpp)
    target_link_libraries(retail_npc_path_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_npc_path_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_npc_path COMMAND retail_npc_path_test)

    add_executable(retail_actor_heading_test tests/retail_actor_heading.cpp)
    target_link_libraries(retail_actor_heading_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_actor_heading_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_heading COMMAND retail_actor_heading_test)

    add_executable(retail_scene_test tests/retail_scene.cpp)
    target_link_libraries(retail_scene_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_scene_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_scene COMMAND retail_scene_test)

    add_executable(retail_actor_animation_test tests/retail_actor_animation.cpp)
    target_link_libraries(retail_actor_animation_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_animation_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_animation COMMAND retail_actor_animation_test)

    add_executable(animation_catalog_test tests/animation_catalog.cpp)
    target_link_libraries(animation_catalog_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(animation_catalog_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME animation_catalog COMMAND animation_catalog_test)

    add_executable(retail_actor_controller_test tests/retail_actor_controller.cpp)
    target_link_libraries(retail_actor_controller_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_controller_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_controller COMMAND retail_actor_controller_test)

    add_executable(retail_world_test tests/retail_world.cpp)
    target_link_libraries(retail_world_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_world_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_world COMMAND retail_world_test)

    add_executable(retail_jump_surface_test tests/retail_jump_surface.cpp)
    target_link_libraries(retail_jump_surface_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_jump_surface_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_jump_surface COMMAND retail_jump_surface_test)

    add_executable(retail_actor_physics_test tests/retail_actor_physics.cpp)
    target_link_libraries(retail_actor_physics_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_physics_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_physics COMMAND retail_actor_physics_test)

    add_executable(retail_jump_test tests/retail_jump.cpp)
    target_link_libraries(retail_jump_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_jump_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_jump COMMAND retail_jump_test)

    add_executable(retail_animation_test tests/retail_animation.cpp)
    target_link_libraries(retail_animation_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_animation_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_animation COMMAND retail_animation_test)

    add_executable(retail_contacts_test tests/retail_contacts.cpp)
    target_link_libraries(retail_contacts_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_contacts_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_contacts COMMAND retail_contacts_test)

    add_executable(gameswf_memory_test tests/gameswf_memory.cpp)
    target_link_libraries(gameswf_memory_test PRIVATE gameswf_core)
    add_test(NAME gameswf_memory COMMAND gameswf_memory_test)

    add_executable(box2d_test tests/box2d.cpp)
    target_link_libraries(box2d_test PRIVATE opengangstar_box2d)
    add_test(NAME box2d COMMAND box2d_test)

    add_executable(retail_height_test tests/retail_height.cpp)
    target_link_libraries(retail_height_test PRIVATE opengangstar_physics opengangstar_assets)
    add_test(NAME retail_height COMMAND retail_height_test)

    add_executable(retail_steering_test tests/retail_steering.cpp)
    target_link_libraries(retail_steering_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_steering_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_steering COMMAND retail_steering_test)

    add_executable(retail_physics_test tests/retail_physics.cpp)
    target_link_libraries(retail_physics_test PRIVATE opengangstar_physics)
    add_test(NAME retail_physics COMMAND retail_physics_test)

    add_executable(win32_input_test tests/win32_input.cpp win32_touch.cpp
        "${WIN32_GAME_SOURCE}/input/TouchScreenBase.cpp")
    target_compile_features(win32_input_test PRIVATE cxx_std_17)
    target_compile_definitions(win32_input_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_include_directories(win32_input_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${WIN32_GAME_SOURCE}/input")
    target_link_libraries(win32_input_test PRIVATE user32 xinput9_1_0)
    add_test(NAME win32_input COMMAND win32_input_test)

    add_executable(texture_ppm_test tests/texture_ppm.cpp)
    target_link_libraries(texture_ppm_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(texture_ppm_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME texture_ppm COMMAND texture_ppm_test)

    add_executable(texture_pcx_test tests/texture_pcx.cpp)
    target_link_libraries(texture_pcx_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(texture_pcx_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME texture_pcx COMMAND texture_pcx_test)

    add_executable(texture_png_test tests/texture_png.cpp)
    target_link_libraries(texture_png_test PRIVATE opengangstar_assets)
    add_test(NAME texture_png COMMAND texture_png_test)

    add_executable(retail_asset_audit tests/retail_asset_audit.cpp)
    target_link_libraries(retail_asset_audit PRIVATE opengangstar_session)

    # OG-760: the places where the original leaves its own memory and the port goes on with a defined result.
    add_executable(retail_deviations_test tests/retail_deviations.cpp)
    target_link_libraries(retail_deviations_test PRIVATE opengangstar_session)
    add_test(NAME retail_deviations COMMAND retail_deviations_test)

    # OG-765: the application's world session, without a window, under random orders of deaths, explosions, missions, menus, ends
    # and loads (tests/session_stress.cpp).
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_executable(session_stress_test tests/session_stress.cpp application_input.cpp application_world.cpp
            menu_font.cpp menu_raster.cpp menu_runtime.cpp menu_runtime_renderfx.cpp menu_swf.cpp world_static_batches.cpp)
        target_include_directories(session_stress_test PRIVATE "${WIN32_GAME_SOURCE}/ai")
        target_link_libraries(session_stress_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
            opengangstar_session opengangstar_assets opengangstar_physics)
        if(MSVC)
            target_compile_options(session_stress_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
        endif()
        add_test(NAME session_stress_assets COMMAND session_stress_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()

    # OG-760: no file of the game data holds a content that the port stops on.
    add_executable(retail_asset_limits_test tests/retail_asset_limits.cpp)
    target_link_libraries(retail_asset_limits_test PRIVATE opengangstar_session)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_asset_limits_assets COMMAND retail_asset_limits_test "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()

    add_executable(retail_audio_test tests/retail_audio.cpp)
    target_link_libraries(retail_audio_test PRIVATE opengangstar_assets)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS) # OG-679: the calls alone, without an output device
        add_test(NAME retail_audio_calls COMMAND retail_audio_test "${OPENGANGSTAR_RETAIL_ASSETS}" --calls)
    endif()

    add_executable(retail_radio_test tests/retail_radio.cpp)
    target_link_libraries(retail_radio_test PRIVATE opengangstar_assets)
    add_test(NAME retail_radio COMMAND retail_radio_test)

    add_executable(retail_save_test tests/retail_save.cpp)
    target_link_libraries(retail_save_test PRIVATE opengangstar_assets)
    add_test(NAME retail_save COMMAND retail_save_test)

    add_executable(filesystem_replace_save_test tests/filesystem_replace_save.cpp)
    target_link_libraries(filesystem_replace_save_test PRIVATE opengangstar_assets)
    add_test(NAME filesystem_replace_save COMMAND filesystem_replace_save_test)
endif()

if(MSVC)
    set_source_files_properties(retail_animation.cpp PROPERTIES COMPILE_OPTIONS /fp:strict)
    foreach(target opengangstar_assets gangstar-wch gameswf_core)
        target_compile_options(${target} PRIVATE /we4302 /we4311 /we4312)
    endforeach()
endif()

if(MSVC)
    set_source_files_properties(retail_actor_animation.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()

if(MSVC)
    set_source_files_properties(retail_skinning.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()

if(MSVC)
    set_source_files_properties(retail_morph.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()

if(MSVC)
    set_source_files_properties(retail_skin_bounds.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()

# OG-103 native SceneNodeManager pool.
target_sources(opengangstar_physics PRIVATE retail_scene_pool.cpp)
if(BUILD_TESTING)
    add_executable(retail_scene_pool_test tests/retail_scene_pool.cpp)
    target_link_libraries(retail_scene_pool_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_scene_pool_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_scene_pool COMMAND retail_scene_pool_test)
endif()

# OG-169 CColladaDatabase::constructAnimator 0x298069, CRootSceneNode record, Item glow pools.
target_sources(opengangstar_physics PRIVATE retail_collada_animator.cpp)
if(BUILD_TESTING)
    add_executable(retail_collada_animator_test tests/retail_collada_animator.cpp)
    target_link_libraries(retail_collada_animator_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_collada_animator_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_collada_animator COMMAND retail_collada_animator_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_collada_animator_assets COMMAND retail_collada_animator_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-675 the particle nodes CityRender draws, over the session's RetailActorScene and RetailColladaAnimator.
target_sources(opengangstar_physics PRIVATE retail_particle_effect.cpp)
if(MSVC)
    set_source_files_properties(retail_particle_effect.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_particle_effect_test tests/retail_particle_effect.cpp)
    target_link_libraries(retail_particle_effect_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_particle_effect_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_particle_effect COMMAND retail_particle_effect_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_particle_effect_assets COMMAND retail_particle_effect_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-235 the constructScene(name, factory) 0x297ddc animator tail in the native factories
# (CGameBillboardFactory, CGameFactory, CCarFactory), against original ARM execution
# (tests/retail_collada_scene_tail_original.inc, port/build/reviews/OG-235/og235_construct_scene.py).
if(BUILD_TESTING)
    add_executable(retail_collada_scene_tail_test tests/retail_collada_scene_tail.cpp)
    target_link_libraries(retail_collada_scene_tail_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_collada_scene_tail_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_collada_scene_tail COMMAND retail_collada_scene_tail_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_collada_scene_tail_assets COMMAND retail_collada_scene_tail_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-247 CColladaDatabase::constructNode(scene, node, factory) 0x2971c9 in the native CGameFactory, against
# original ARM execution (tests/retail_collada_construct_node_original.inc,
# port/build/reviews/OG-247/og247_construct_node.py).
if(BUILD_TESTING)
    add_executable(retail_collada_construct_node_test tests/retail_collada_construct_node.cpp)
    target_link_libraries(retail_collada_construct_node_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_collada_construct_node_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_collada_construct_node COMMAND retail_collada_construct_node_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_collada_construct_node_assets COMMAND retail_collada_construct_node_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-104 original BRES image path resolution.
if(BUILD_TESTING)
    add_executable(texture_resolution_test tests/texture_resolution.cpp)
    target_link_libraries(texture_resolution_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(texture_resolution_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME texture_resolution COMMAND texture_resolution_test)
endif()

# OG-107 CCarFactory production deformation composition.
if(BUILD_TESTING)
    add_executable(retail_car_factory_test tests/retail_car_factory.cpp)
    target_link_libraries(retail_car_factory_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_car_factory_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_car_factory COMMAND retail_car_factory_test)
endif()

# OG-106 canonical native LevelObject.
target_sources(opengangstar_physics PRIVATE retail_level_object.cpp)
if(BUILD_TESTING)
    add_executable(retail_level_object_test tests/retail_level_object.cpp)
    target_link_libraries(retail_level_object_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_level_object_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_level_object COMMAND retail_level_object_test)
endif()

# OG-114 native Script VM interpreter.
target_sources(opengangstar_assets PRIVATE retail_script_vm.cpp)
if(BUILD_TESTING)
    add_executable(retail_script_vm_test tests/retail_script_vm.cpp)
    target_link_libraries(retail_script_vm_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_script_vm_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_script_vm COMMAND retail_script_vm_test)
    # OG-760: ActorGetOut (39) for the Player (tests/retail_script_vm.cpp is compiled in).
    add_executable(retail_script_get_out_test tests/retail_script_get_out.cpp)
    target_link_libraries(retail_script_get_out_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_script_get_out_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_script_get_out COMMAND retail_script_get_out_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_script_vm_assets COMMAND retail_script_vm_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
        # OG-746: the camera commands of every retail script (tests/retail_script_vm.cpp is compiled in).
        add_executable(retail_script_vm_cameras_test tests/retail_script_vm_cameras.cpp)
        target_link_libraries(retail_script_vm_cameras_test PRIVATE opengangstar_assets)
        if(MSVC)
            target_compile_options(retail_script_vm_cameras_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
        endif()
        add_test(NAME retail_script_vm_cameras_assets COMMAND retail_script_vm_cameras_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-129 Android SoundManager, CarSounds and vehicle sound feed parity.
if(MSVC)
    set_source_files_properties(retail_audio.cpp PROPERTIES COMPILE_OPTIONS /fp:strict)
endif()
if(BUILD_TESTING)
    add_executable(retail_sound_oracle_test tests/retail_sound_oracle_test.cpp)
    target_link_libraries(retail_sound_oracle_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_sound_oracle_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_sound_oracle COMMAND retail_sound_oracle_test)
endif()

# OG-116 original GameObjectManager loading.
target_sources(opengangstar_physics PRIVATE retail_game_object_manager.cpp)
if(BUILD_TESTING)
    add_executable(retail_game_object_manager_test tests/retail_game_object_manager.cpp)
    target_link_libraries(retail_game_object_manager_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_game_object_manager_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_game_object_manager COMMAND retail_game_object_manager_test)
endif()

# OG-108 native Vehicle physics core.
target_sources(opengangstar_physics PRIVATE retail_vehicle.cpp)
# OG-356: Vehicle::explode 0x3130a1's driver (retailExplodeStageVehicle), shared by RetailVehicle and the
# CityRender mission car.
target_sources(opengangstar_physics PRIVATE retail_vehicle_explosion.cpp)
if(BUILD_TESTING)
    add_executable(retail_vehicle_test tests/retail_vehicle.cpp)
    target_link_libraries(retail_vehicle_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_vehicle_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_vehicle COMMAND retail_vehicle_test)
    # OG-294 Vehicle explosion stage (explode 0x3130a1 -> postExplosion 0x30a2ad).
    add_executable(retail_vehicle_explosion_stage_test tests/retail_vehicle_explosion_stage.cpp)
    target_link_libraries(retail_vehicle_explosion_stage_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_vehicle_explosion_stage_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_vehicle_explosion_stage COMMAND retail_vehicle_explosion_stage_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_vehicle_explosion_stage_assets
                 COMMAND retail_vehicle_explosion_stage_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-111 canonical Character over the OG-106 LevelObject.
target_sources(opengangstar_physics PRIVATE retail_character.cpp)
if(MSVC)
    set_source_files_properties(retail_character.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_character_test tests/retail_character.cpp)
    target_link_libraries(retail_character_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_character_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_character COMMAND retail_character_test)
endif()
# OG-350 Character vehicle transitions (Character::enterVehicle 0x2f50c9 .. hijacked 0x2f64b9), against original
# execution (tests/retail_character_vehicle_original.inc, port/build/reviews/OG-350/og350_oracle.py).
target_sources(opengangstar_physics PRIVATE retail_character_vehicle.cpp)
if(MSVC)
    set_source_files_properties(retail_character_vehicle.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_character_vehicle_test tests/retail_character_vehicle.cpp)
    target_link_libraries(retail_character_vehicle_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_character_vehicle_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_character_vehicle COMMAND retail_character_vehicle_test)
endif()

# OG-118 GS3DStuff visibility, renderable collection and world streaming.
target_sources(opengangstar_physics PRIVATE retail_visibility.cpp)
if(BUILD_TESTING)
    add_executable(retail_visibility_test tests/retail_visibility.cpp)
    target_link_libraries(retail_visibility_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_visibility_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_visibility COMMAND retail_visibility_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_visibility_assets COMMAND retail_visibility_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-115 native EventManager and mission script delegation.
# retail_events.cpp builds the script object index over the OG-116 GameObjectManager (physics).
target_sources(opengangstar_physics PRIVATE retail_events.cpp)
if(BUILD_TESTING)
    add_executable(retail_events_test tests/retail_events.cpp)
    target_link_libraries(retail_events_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_events_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_events COMMAND retail_events_test)
    # OG-297: the cinematic end's same-update continuation against the original ScriptManager::update.
    add_executable(retail_script_scene_end_test tests/retail_script_scene_end.cpp)
    target_link_libraries(retail_script_scene_end_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_script_scene_end_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_script_scene_end COMMAND retail_script_scene_end_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_events_assets COMMAND retail_events_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-112 canonical NPC over the OG-111 Character.
target_sources(opengangstar_physics PRIVATE retail_npc.cpp)
if(MSVC)
    set_source_files_properties(retail_npc.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_npc_test tests/retail_npc.cpp)
    target_link_libraries(retail_npc_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_npc_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_npc COMMAND retail_npc_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_npc_assets COMMAND retail_npc_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-139 billboard scene nodes.
target_sources(opengangstar_physics PRIVATE retail_billboard.cpp)
if(BUILD_TESTING)
    add_executable(retail_billboard_test tests/retail_billboard.cpp)
    target_link_libraries(retail_billboard_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_billboard_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_billboard COMMAND retail_billboard_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_billboard_assets COMMAND retail_billboard_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-123 original HUD manager (CHudManager, HUD elements, Ammo, TargetMarker, Message).
target_sources(opengangstar_assets PRIVATE retail_hud.cpp)
if(MSVC)
    set_source_files_properties(retail_hud.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_hud_test tests/retail_hud.cpp)
    target_link_libraries(retail_hud_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_hud_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_hud COMMAND retail_hud_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_hud_assets COMMAND retail_hud_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-140 PlayerTest car-interaction state machine (+372); the Script VM adapter reads it.
target_sources(opengangstar_assets PRIVATE retail_player.cpp)
if(BUILD_TESTING)
    add_executable(retail_player_test tests/retail_player.cpp)
    target_link_libraries(retail_player_test PRIVATE opengangstar_assets opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_player_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_player COMMAND retail_player_test)
endif()

# OG-746: the retail data readers and small shared rules the session's world is built from.
if(BUILD_TESTING)
    add_executable(retail_scene_data_test tests/retail_scene_data.cpp world_static_batches.cpp)
    target_link_libraries(retail_scene_data_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_scene_data_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_scene_data COMMAND retail_scene_data_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_scene_data_assets COMMAND retail_scene_data_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-137 original static city batch grid (compileBatch / CBatchGridSceneNode).
target_sources(opengangstar_physics PRIVATE retail_batch_grid.cpp)
if(BUILD_TESTING)
    add_executable(retail_batch_grid_test tests/retail_batch_grid.cpp)
    target_link_libraries(retail_batch_grid_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_batch_grid_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_batch_grid COMMAND retail_batch_grid_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_batch_grid_assets COMMAND retail_batch_grid_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-343 CSceneManager::registerNodeForRendering 0x2196fd / CCustomSceneManager::drawAll 0x2d87a9 render
# lists (SCENE_MANAGER.md), against original execution (tests/retail_scene_manager_original.inc).
target_sources(opengangstar_physics PRIVATE retail_scene_manager.cpp)
if(BUILD_TESTING)
    add_executable(retail_scene_manager_test tests/retail_scene_manager.cpp)
    target_link_libraries(retail_scene_manager_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_scene_manager_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_scene_manager COMMAND retail_scene_manager_test)
endif()

# OG-113 AI controllers (AIManager, NPC/Vehicle controllers) over the canonical NPC/Vehicle.
target_sources(opengangstar_physics PRIVATE retail_ai.cpp)
if(MSVC)
    set_source_files_properties(retail_ai.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_ai_test tests/retail_ai.cpp)
    target_link_libraries(retail_ai_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_ai_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_ai COMMAND retail_ai_test)
endif()

# OG-117 original SpawnPoint (Load, CreateAllSpawnInstances, UpdateSpawnCenters, canSpawn, Update, spawn).
target_sources(opengangstar_physics PRIVATE retail_spawn_point.cpp)
if(BUILD_TESTING)
    add_executable(retail_spawn_point_test tests/retail_spawn_point.cpp)
    target_link_libraries(retail_spawn_point_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_spawn_point_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_spawn_point COMMAND retail_spawn_point_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_spawn_point_assets COMMAND retail_spawn_point_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-136 world-load driver, SpawnGameObject and canonical creators.
target_sources(opengangstar_physics PRIVATE retail_world_load.cpp)
if(BUILD_TESTING)
    add_executable(retail_world_load_test tests/retail_world_load.cpp)
    target_link_libraries(retail_world_load_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_world_load_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_world_load COMMAND retail_world_load_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_world_load_assets COMMAND retail_world_load_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-128 original StringManager (packs, getString, formatAmount, TextStyles).
target_sources(opengangstar_assets PRIVATE retail_text.cpp)
if(BUILD_TESTING)
    add_executable(retail_text_test tests/retail_text.cpp)
    target_link_libraries(retail_text_test PRIVATE opengangstar_assets)
    add_test(NAME retail_text COMMAND retail_text_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_text_assets COMMAND retail_text_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-119 original mission lifecycle (Mission, Checkpoint, Reward, Revive).
target_sources(opengangstar_assets PRIVATE retail_mission_lifecycle.cpp)
if(MSVC)
    set_source_files_properties(retail_mission_lifecycle.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_mission_lifecycle_test tests/retail_mission_lifecycle.cpp)
    target_link_libraries(retail_mission_lifecycle_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_lifecycle_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_mission_lifecycle COMMAND retail_mission_lifecycle_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_mission_lifecycle_assets COMMAND retail_mission_lifecycle_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-236: a save written mid-mission (SampleAndSave / LoadAndApply / Mission::end).
    add_executable(mid_mission_save_test tests/mid_mission_save.cpp)
    target_link_libraries(mid_mission_save_test PRIVATE opengangstar_physics opengangstar_assets)
    add_test(NAME mid_mission_save COMMAND mid_mission_save_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME mid_mission_save_assets COMMAND mid_mission_save_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-126 original CameraManager and cameras (renderer-independent).
target_sources(opengangstar_physics PRIVATE retail_camera.cpp)
if(MSVC)
    set_source_files_properties(retail_camera.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_camera_test tests/retail_camera.cpp)
    target_link_libraries(retail_camera_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_camera_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_camera COMMAND retail_camera_test)
endif()

# OG-124 original MiniMap (MiniMap.cpp, Map::setMap/draw, the TrackableObject registry).
if(MSVC)
    set_source_files_properties(retail_minimap.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_minimap_test tests/retail_minimap.cpp)
    target_link_libraries(retail_minimap_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_minimap_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_minimap COMMAND retail_minimap_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_minimap_assets COMMAND retail_minimap_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-147 production mission integration (Mission/Reward/Revive/Checkpoint hosts' renderer-independent parts).
target_sources(opengangstar_assets PRIVATE retail_mission_production.cpp)
if(MSVC)
    set_source_files_properties(retail_mission_production.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_mission_production_test tests/retail_mission_production.cpp)
    target_link_libraries(retail_mission_production_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_production_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_production COMMAND retail_mission_production_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_mission_production_assets COMMAND retail_mission_production_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-293 WaitEscape (Script opcode 101) through the host facade of a world session vs the original ARM rows.
    add_executable(retail_mission_wait_escape_test tests/retail_mission_wait_escape.cpp)
    target_link_libraries(retail_mission_wait_escape_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_wait_escape_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_wait_escape COMMAND retail_mission_wait_escape_test)
endif()

# OG-143 NPC/Character combat and weapon effects (Rocket, Explosion, BulletTraceManager).
target_sources(opengangstar_physics PRIVATE retail_weapon_effects.cpp)
if(MSVC)
    set_source_files_properties(retail_weapon_effects.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_combat_test tests/retail_combat.cpp)
    target_link_libraries(retail_combat_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_combat_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_combat COMMAND retail_combat_test)
endif()

# OG-130 original menu layer: RenderFX input/update, MenuManager update/texts/stack/map, Shop.
target_sources(opengangstar_assets PRIVATE retail_menu.cpp)
if(MSVC)
    set_source_files_properties(retail_menu.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_menu_test tests/retail_menu.cpp)
    target_link_libraries(retail_menu_test PRIVATE opengangstar_assets ZLIB::ZLIBSTATIC)
    if(MSVC)
        target_compile_options(retail_menu_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_menu COMMAND retail_menu_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_menu_assets COMMAND retail_menu_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-285a: the MenuFX state stack and the MenuManager widgets over RetailRenderFX (menu_runtime_fx.h),
# against original execution (tests/menu_runtime_fx_original.inc, port/build/reviews/OG-285/og285_oracle.py).
target_sources(opengangstar_assets PRIVATE menu_runtime_fx.cpp)
# OG-705: the menus by keyboard and gamepad.
target_sources(opengangstar_assets PRIVATE menu_navigation.cpp)
if(MSVC)
    set_source_files_properties(menu_runtime_fx.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(menu_runtime_fx_test tests/menu_runtime_fx.cpp)
    target_link_libraries(menu_runtime_fx_test PRIVATE opengangstar_assets ZLIB::ZLIBSTATIC)
    if(MSVC)
        target_compile_options(menu_runtime_fx_test PRIVATE /fp:strict)
    endif()
    add_test(NAME menu_runtime_fx COMMAND menu_runtime_fx_test)
endif()

# OG-127 original SaveGame/Persistence/Preferences against original execution (digests in
# tests/retail_save_oracle.inc), plus the shipped Gangstar2.sav through the existing save test.
if(BUILD_TESTING)
    add_executable(retail_save_original_test tests/retail_save_original.cpp)
    target_link_libraries(retail_save_original_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_save_original_test PRIVATE /bigobj)
    endif()
    add_test(NAME retail_save_original COMMAND retail_save_original_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_save_original_assets COMMAND retail_save_original_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
        add_test(NAME retail_save_assets COMMAND retail_save_test "${OPENGANGSTAR_RETAIL_ASSETS}/Gangstar2.sav")
    endif()
endif()

# OG-171 ScriptManager::resetGame 0x33ed95 / loadGame 0x33ef25 against original execution (digests in
# tests/retail_script_game_original.inc); the assets run reads the shipped Gangstar2.sav.
if(BUILD_TESTING)
    add_executable(retail_script_game_test tests/retail_script_game.cpp)
    target_link_libraries(retail_script_game_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_script_game_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_script_game COMMAND retail_script_game_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_script_game_assets COMMAND retail_script_game_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-714 / OG-715: every retail string in the fields of newmenu.swf (glyph coverage, drawn extent, field sizes).
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    add_executable(menu_text_test tests/menu_text.cpp menu_runtime.cpp menu_runtime_renderfx.cpp menu_font.cpp
        menu_raster.cpp menu_swf.cpp "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
    target_include_directories(menu_text_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${WIN32_GAME_SOURCE}/ai"
        "${WCH_SOURCE}/persistence")
    target_link_libraries(menu_text_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    add_test(NAME menu_text_assets COMMAND menu_text_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
endif()

# OG-679: the main menu on the application's SoundManager: its music, its sounds, and their end when a game starts.
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    add_executable(menu_sound_test tests/menu_sound.cpp menu_runtime.cpp menu_runtime_renderfx.cpp menu_font.cpp
        menu_raster.cpp menu_swf.cpp "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
    target_include_directories(menu_sound_test PRIVATE "${WIN32_GAME_SOURCE}/ai" "${WCH_SOURCE}/persistence")
    target_link_libraries(menu_sound_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    add_test(NAME menu_sound_assets COMMAND menu_sound_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    # The same way through the menus as the samples an output device gets (tests/wave_output_fake.h).
    add_executable(menu_audio_output_test tests/menu_audio_output.cpp menu_runtime.cpp menu_runtime_renderfx.cpp menu_font.cpp
        menu_raster.cpp menu_swf.cpp "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
    target_include_directories(menu_audio_output_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${WIN32_GAME_SOURCE}/ai"
        "${WCH_SOURCE}/persistence")
    target_link_libraries(menu_audio_output_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    add_test(NAME menu_audio_output COMMAND menu_audio_output_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    # OG-762: a missing, failing or lost output device, for the game's sounds and the intro movie.
    add_executable(sound_device_loss_test tests/sound_device_loss.cpp intro_movie.cpp)
    target_link_libraries(sound_device_loss_test PRIVATE mfplat mfreadwrite mfuuid ole32 winmm opengangstar_assets)
    add_test(NAME sound_device_loss COMMAND sound_device_loss_test "${OPENGANGSTAR_RETAIL_ASSETS}")
    add_test(NAME sound_device_loss_session COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/sound_device_loss/$<CONFIG>"
        "-DMODE=--drive-radio-smoke-test --retail-session" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/sound_device_loss.cmake")
    set_tests_properties(sound_device_loss_session PROPERTIES RUN_SERIAL TRUE)
endif()

# OG-131 Gameloft GameSWF extensions (gameswf_ext.cpp is built into gameswf_core by cmake/GameSWF.cmake).
if(MSVC)
    set_source_files_properties(gameswf_ext.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(gameswf_ext_test tests/gameswf_ext.cpp)
    target_include_directories(gameswf_ext_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(gameswf_ext_test PRIVATE gameswf_core ZLIB::ZLIBSTATIC)
    if(MSVC)
        target_compile_options(gameswf_ext_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME gameswf_ext COMMAND gameswf_ext_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME gameswf_ext_assets COMMAND gameswf_ext_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()

    # OG-177 GameSWF blend modes: the original onSetMaterial 0x3cbc95 / set_blend_mode 0x3cadd5
    # (tests/menu_raster_oracle.inc) and the menu raster's pixels per mode.
    add_executable(menu_raster_test tests/menu_raster.cpp menu_raster.cpp)
    target_include_directories(menu_raster_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(menu_raster_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(menu_raster_test PRIVATE gameswf_core opengangstar_assets ZLIB::ZLIBSTATIC)
    if(MSVC)
        target_compile_options(menu_raster_test PRIVATE /fp:strict)
    endif()
    add_test(NAME menu_raster COMMAND menu_raster_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME menu_raster_assets COMMAND menu_raster_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-132 sky box, sun and animated-material color tracks against original execution (SKY.md;
# digests in tests/retail_sky_fixtures.inc and tests/retail_material_animation_fixtures.inc).
target_sources(opengangstar_physics PRIVATE retail_sky.cpp)
if(BUILD_TESTING)
    add_executable(retail_sky_test tests/retail_sky.cpp)
    target_link_libraries(retail_sky_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_sky_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_sky COMMAND retail_sky_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_sky_assets COMMAND retail_sky_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
if(BUILD_TESTING)
    add_executable(retail_material_animation_test tests/retail_material_animation.cpp)
    target_link_libraries(retail_material_animation_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_material_animation_test PRIVATE /fp:strict)
    endif()
    add_test(NAME retail_material_animation COMMAND retail_material_animation_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_material_animation_assets COMMAND retail_material_animation_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-152 original particle system (irr::ps behind collada::CParticleSystemSceneNode) and Trail/TrailMgr.
target_sources(opengangstar_assets PRIVATE retail_particles.cpp retail_trail.cpp)
if(MSVC)
    set_source_files_properties(retail_particles.cpp retail_trail.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_particles_test tests/retail_particles.cpp)
    target_link_libraries(retail_particles_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_particles_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_particles COMMAND retail_particles_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_particles_assets COMMAND retail_particles_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-153 original Weapon game object and WeaponManager (inventory, ammo, limit, switching, saves).
target_sources(opengangstar_physics PRIVATE retail_weapon_manager.cpp)
if(MSVC)
    set_source_files_properties(retail_weapon_manager.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_weapon_manager_test tests/retail_weapon_manager.cpp)
    target_link_libraries(retail_weapon_manager_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_weapon_manager_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_weapon_manager COMMAND retail_weapon_manager_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_weapon_manager_assets COMMAND retail_weapon_manager_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-155 canonical LevelObject kinds Item, Checkpoint, Shop and Path.
target_sources(opengangstar_physics PRIVATE retail_level_object_kinds.cpp retail_level_object_kinds_shop.cpp)
if(BUILD_TESTING)
    add_executable(retail_level_object_kinds_test tests/retail_level_object_kinds.cpp)
    target_link_libraries(retail_level_object_kinds_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_level_object_kinds_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_level_object_kinds COMMAND retail_level_object_kinds_test)
endif()

# OG-121 original WantedLevelManager (the one wanted-level owner) and the WantedMeter HUD component.
target_sources(opengangstar_assets PRIVATE retail_wanted.cpp)
if(MSVC)
    set_source_files_properties(retail_wanted.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_wanted_test tests/retail_wanted.cpp)
    target_link_libraries(retail_wanted_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_wanted_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_wanted COMMAND retail_wanted_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_wanted_assets COMMAND retail_wanted_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-125 original control manager, control handlers and touch controls (CONTROLS.md).
# OG-151: the Win32 TouchScreenBase (win32_touch + the original TouchScreenBase), the control
# manager and the OG-159 session host are one library, compiled once. The game and the control /
# session tests link it, so production builds retail_session.cpp in the same form the tests check.
# OG-249: the application StateMachine (the decompilation's ai/StateMachine.cpp with the Win32 patch) is
# part of it too; the game's front end and the world session share that one compiled class.
add_library(opengangstar_session STATIC retail_controls.cpp win32_touch.cpp
    "${WIN32_GAME_SOURCE}/input/TouchScreenBase.cpp" "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
target_compile_features(opengangstar_session PUBLIC cxx_std_17)
target_compile_definitions(opengangstar_session PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(opengangstar_session PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${WIN32_GAME_SOURCE}/input"
    "${WIN32_GAME_SOURCE}/ai")
target_link_libraries(opengangstar_session PUBLIC opengangstar_physics opengangstar_assets user32 xinput9_1_0)
target_link_libraries(gangstar-wch PRIVATE opengangstar_session)
if(MSVC)
    set_source_files_properties(retail_controls.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_controls_test tests/retail_controls.cpp)
    target_link_libraries(retail_controls_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_controls_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_controls COMMAND retail_controls_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_controls_assets COMMAND retail_controls_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-229 (K42): RetailMenuHost over menu_runtime (MenuManager's callees: the original TouchScreenBase,
# the StateMachine, RenderFX, SoundManager, the Texts fields); oracle tests/world_host_menu_original.inc.
if(BUILD_TESTING)
    add_executable(world_host_menu_test tests/world_host_menu.cpp menu_runtime.cpp menu_font.cpp menu_raster.cpp
        menu_swf.cpp "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
    target_include_directories(world_host_menu_test PRIVATE "${WIN32_GAME_SOURCE}/ai" "${WCH_SOURCE}/persistence")
    target_link_libraries(world_host_menu_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    add_test(NAME world_host_menu COMMAND world_host_menu_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_menu_assets COMMAND world_host_menu_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-705: every menu of newmenu.swf by the keys and the gamepad.
    add_executable(menu_navigation_test tests/menu_navigation.cpp menu_runtime.cpp menu_runtime_renderfx.cpp
        menu_font.cpp menu_raster.cpp menu_swf.cpp "${WIN32_GAME_SOURCE}/ai/StateMachine.cpp")
    target_include_directories(menu_navigation_test PRIVATE "${WIN32_GAME_SOURCE}/ai" "${WCH_SOURCE}/persistence")
    target_link_libraries(menu_navigation_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME menu_navigation_assets COMMAND menu_navigation_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-230 (cluster K43, HOST_INVENTORY.md): the menu map host (RetailMenuMapWorldHost, menu_runtime_map.h: the
# MenuManager map callees over the application TouchScreenBase, the CHudManager MiniMap tracking list, the
# Player and the screen size) and the RenderFX host (RetailMenuRenderFXHost, menu_runtime_renderfx.h: RenderFX's
# GameSWF endpoints over the patched fork and the RenderFX +0xc8 listener). world_host_menu_map checks them
# against tests/world_host_menu_map_original.inc (port/build/reviews/OG-230/og230_oracle.py);
# world_host_menu_map_assets runs the RenderFX host over the retail newmenu.swf.
target_sources(opengangstar_session PRIVATE menu_runtime_map.cpp)
target_sources(gangstar-wch PRIVATE menu_runtime_renderfx.cpp)
if(MSVC)
    set_source_files_properties(menu_runtime_map.cpp menu_runtime_renderfx.cpp PROPERTIES
        COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    target_sources(world_host_menu_test PRIVATE menu_runtime_renderfx.cpp)
    add_executable(world_host_menu_map_test tests/world_host_menu_map.cpp menu_runtime_renderfx.cpp menu_raster.cpp)
    target_link_libraries(world_host_menu_map_test PRIVATE ZLIB::ZLIBSTATIC gameswf_core opengangstar_session
        opengangstar_assets opengangstar_physics)
    if(MSVC)
        target_compile_options(world_host_menu_map_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_menu_map COMMAND world_host_menu_map_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_menu_map_assets COMMAND world_host_menu_map_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-172 RetailActorScene draw list for the Vulkan city pipelines (ACTOR_RENDERING.md).
target_sources(opengangstar_physics PRIVATE retail_actor_scene_draw.cpp)
if(MSVC)
    set_source_files_properties(retail_actor_scene_draw.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_actor_scene_draw_test tests/retail_actor_scene_draw.cpp)
    target_link_libraries(retail_actor_scene_draw_test PRIVATE opengangstar_physics opengangstar_assets)
    add_test(NAME retail_actor_scene_draw COMMAND retail_actor_scene_draw_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_actor_scene_draw_assets COMMAND retail_actor_scene_draw_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-231 particle/force/light/billboard nodes of RetailActorScene.
    add_executable(retail_actor_scene_particles_test tests/retail_actor_scene_particles.cpp)
    target_link_libraries(retail_actor_scene_particles_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_actor_scene_particles_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_actor_scene_particles COMMAND retail_actor_scene_particles_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_actor_scene_particles_assets COMMAND retail_actor_scene_particles_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-156 canonical Rocket LevelObject (the remaining world-load creators).
target_sources(opengangstar_physics PRIVATE retail_rocket_object.cpp)
if(MSVC)
    set_source_files_properties(retail_rocket_object.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()

# OG-158 canonical Player (PlayerTest ctor, Update, move, updateAnim, UpdateSceneNode, switchContext).
# OG-170: Factions (retail_factions.cpp), the static table the PlayerTest ctor initializes.
# OG-181: it lives in opengangstar_assets, beside its Script VM consumer (retail_mission.cpp,
# setFactionAsEnemy); opengangstar_physics links assets PUBLIC, so its consumers keep it.
target_sources(opengangstar_physics PRIVATE retail_player_object.cpp)
target_sources(opengangstar_assets PRIVATE retail_factions.cpp)
if(MSVC)
    set_source_files_properties(retail_player_object.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_player_object_test tests/retail_player_object.cpp)
    target_link_libraries(retail_player_object_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_player_object_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_player_object COMMAND retail_player_object_test)
    # OG-110: the PlayerTest::Update branches beyond the OG-158 fixture (original ARM execution).
    add_executable(retail_player_update_test tests/retail_player_update.cpp)
    target_link_libraries(retail_player_update_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_player_update_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_player_update COMMAND retail_player_update_test)
endif()

# OG-173 the RetailCameraHost over the canonical Player: the world load's
# CameraManager::enterMode(0, player, 0, 0) (CAMERA.md "OG-173").
target_sources(opengangstar_physics PRIVATE retail_player_camera.cpp)
if(MSVC)
    set_source_files_properties(retail_player_camera.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_player_camera_test tests/retail_player_camera.cpp)
    target_link_libraries(retail_player_camera_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_player_camera_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_player_camera COMMAND retail_player_camera_test)
endif()

# OG-187 Lock.cpp (Lock::Lock 0x2fd079 with its sfx_lock.bdae billboard, getInstance, setTarget,
# clean) and the K03 lock / targeting hosts (LOCK.md), against original ARM execution
# (tests/retail_lock_original.inc, port/build/og187/og187_lock.py).
target_sources(opengangstar_physics PRIVATE retail_lock.cpp world_host_targets.cpp)
if(MSVC)
    set_source_files_properties(retail_lock.cpp world_host_targets.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_lock_test tests/retail_lock.cpp)
    target_link_libraries(retail_lock_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_lock_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_lock COMMAND retail_lock_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_lock_assets COMMAND retail_lock_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-282 LevelObject::showHighlight 0x316d09 (both paths) over the pools, the graph and the K03 host
# (tests/retail_level_object_highlight_original.inc, port/build/reviews/OG-282/og282_oracle.py).
if(BUILD_TESTING)
    add_executable(retail_level_object_highlight_test tests/retail_level_object_highlight.cpp)
    target_link_libraries(retail_level_object_highlight_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_level_object_highlight_test PRIVATE /fp:strict /we4302 /we4311 /we4312 /bigobj)
    endif()
    add_test(NAME retail_level_object_highlight COMMAND retail_level_object_highlight_test)
endif()

# OG-159 session host (GS3DStuff::load steps 7, 8 and 11..13 on their ported owners) and the
# step-11 resource loaders (LevelObject::loadHighlights, Character::loadBloodObjects). The session
# composes RetailControlManager (the Win32 TouchScreenBase), so it is part of opengangstar_session
# (OG-151), which gangstar-wch links.
target_sources(opengangstar_physics PRIVATE retail_world_resources.cpp)
target_sources(opengangstar_session PRIVATE retail_session.cpp)
if(MSVC)
    set_source_files_properties(retail_session.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_session_test tests/retail_world_load.cpp)
    target_compile_definitions(retail_session_test PRIVATE RETAIL_WORLD_LOAD_SESSION)
    target_link_libraries(retail_session_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_session_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_session COMMAND retail_session_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_session_assets COMMAND retail_session_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-167 GS3DStuff::loadPerformanceProfile / setPerformanceType (WORLD_LOAD.md, OG-167): world-load
# step 0 on the session host, against original ARM execution (tests/retail_performance_profile_original.inc).
target_sources(opengangstar_physics PRIVATE retail_performance_profile.cpp)
if(MSVC)
    set_source_files_properties(retail_performance_profile.cpp PROPERTIES COMPILE_OPTIONS "/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_performance_profile_test tests/retail_performance_profile.cpp)
    target_link_libraries(retail_performance_profile_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_performance_profile_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_performance_profile COMMAND retail_performance_profile_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_performance_profile_assets COMMAND retail_performance_profile_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-237 fixed-function fog (FOG.md): CCommonGLDriver::setFog 0x2c54d1 over the step-12 setFog,
# the GL ES 1.1 linear fog equation the city shaders evaluate and the material GL_FOG flag.
target_sources(opengangstar_session PRIVATE retail_fog.cpp)
if(MSVC)
    set_source_files_properties(retail_fog.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_fog_test tests/retail_fog.cpp)
    target_link_libraries(retail_fog_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_fog_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_fog COMMAND retail_fog_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_fog_assets COMMAND retail_fog_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-120 original side missions (SIDE_MISSIONS.md): SideMission, Taxi/Ambulance/Delivery,
# SideMissionManager, GSSideMissionMenu and MissionConditionDriveWell.
target_sources(opengangstar_assets PRIVATE retail_side_mission.cpp)
if(MSVC)
    set_source_files_properties(retail_side_mission.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_side_mission_test tests/retail_side_mission.cpp)
    target_link_libraries(retail_side_mission_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_side_mission_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_side_mission COMMAND retail_side_mission_test)
endif()

# OG-165 SoundManager radio: the retail radio data must match the catalog the original constructor read.
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    add_test(NAME retail_radio_assets COMMAND retail_radio_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
endif()

# OG-186 (cluster K01, HOST_INVENTORY.md): the production RetailWorldSession (world_session.h): the
# session's owners, its RetailWorldLoadHost frontier (steps 0..6, 9, 10), its RetailLoadingHost, the
# production CGameFactory / CCarFactory and the device clock. retail_world_session_assets constructs it
# over the retail data and runs GSLoading (WORLD_LOAD.md "OG-186").
# OG-249: GSLoading / GS3DStuff as states of the application StateMachine and the GS* menu pushes
# (retail_state_machine.h, STATE_MACHINE.md); retail_state_machine compares the native StateMachine
# and the two states with original execution (tests/retail_state_machine_original.inc).
target_sources(opengangstar_session PRIVATE retail_state_machine.cpp)
if(BUILD_TESTING)
    add_executable(retail_state_machine_test tests/retail_state_machine.cpp)
    target_link_libraries(retail_state_machine_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_state_machine_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_state_machine COMMAND retail_state_machine_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_state_machine_assets COMMAND retail_state_machine_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-250: GS3DStuff::update 0x2e078d (RetailGS3DStuff::update) against original execution
    # (tests/retail_gs3dstuff_update_original.inc, port/build/reviews/OG-250/og250_update.py).
    add_executable(retail_gs3dstuff_update_test tests/retail_gs3dstuff_update.cpp)
    target_link_libraries(retail_gs3dstuff_update_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_gs3dstuff_update_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_gs3dstuff_update COMMAND retail_gs3dstuff_update_test)
endif()
# OG-284a: the application's GSLoading screen (retail_loading_screen.h): m_background over ./splash.bsprite /
# ./splash.bmp and GSLoading::draw 0x2e2d45's driver calls (PaintFrame / PaintFModule / PaintModule);
# retail_loading_screen_assets compares them with original execution (tests/retail_loading_screen_original.inc).
target_sources(opengangstar_session PRIVATE retail_loading_screen.cpp)
if(BUILD_TESTING)
    add_executable(retail_loading_screen_test tests/retail_loading_screen.cpp)
    target_link_libraries(retail_loading_screen_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_loading_screen_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_loading_screen COMMAND retail_loading_screen_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_loading_screen_assets COMMAND retail_loading_screen_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-311: ASprite::PaintFrame / PaintFModule / PaintModule (retail_sprite.h) over a hand-built sprite,
# compared with original execution (tests/retail_sprite_paint_original.inc, port/build/reviews/OG-311/og311_oracle.py).
if(BUILD_TESTING)
    add_executable(retail_sprite_paint_test tests/retail_sprite_paint.cpp)
    target_link_libraries(retail_sprite_paint_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_sprite_paint_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_sprite_paint COMMAND retail_sprite_paint_test)
endif()
# OG-328: the startup logo's screen regions over retailSpritePaintFrameImages (startup_logo.h); the asset run
# compares the retail gameloft_logo_01.bsprite regions with those of the pre-consolidation clipping.
if(BUILD_TESTING)
    add_executable(startup_logo_test tests/startup_logo.cpp startup_logo.cpp)
    target_link_libraries(startup_logo_test PRIVATE opengangstar_assets)
    target_include_directories(startup_logo_test PRIVATE "${WCH_SOURCE}/persistence")
    if(MSVC)
        target_compile_options(startup_logo_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME startup_logo COMMAND startup_logo_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME startup_logo_assets COMMAND startup_logo_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-256: the GSFailure and GSBustedMenu application states (retail_gs_failure.h, retail_gs_busted_menu.h);
# retail_gs_failure compares both with original execution (tests/retail_gs_failure_original.inc).
target_sources(opengangstar_session PRIVATE retail_gs_failure.cpp retail_gs_busted_menu.cpp)
if(MSVC)
    set_source_files_properties(retail_gs_failure.cpp retail_gs_busted_menu.cpp PROPERTIES COMPILE_OPTIONS
                                "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_gs_failure_test tests/retail_gs_failure.cpp)
    target_link_libraries(retail_gs_failure_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_gs_failure_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_gs_failure COMMAND retail_gs_failure_test)
endif()
# OG-351: the GSBlockingTutorial application state (retail_gs_blocking_tutorial.h); retail_gs_blocking_tutorial
# compares it with original execution (tests/retail_gs_blocking_tutorial_original.inc,
# port/build/reviews/OG-351/og351_oracle.py).
target_sources(opengangstar_session PRIVATE retail_gs_blocking_tutorial.cpp)
if(MSVC)
    set_source_files_properties(retail_gs_blocking_tutorial.cpp PROPERTIES COMPILE_OPTIONS
                                "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_gs_blocking_tutorial_test tests/retail_gs_blocking_tutorial.cpp)
    target_link_libraries(retail_gs_blocking_tutorial_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_gs_blocking_tutorial_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_gs_blocking_tutorial COMMAND retail_gs_blocking_tutorial_test)
endif()
# OG-285b: the GSInGameMenu / GSCarRentalMenu / GSWeaponShopMenu / GSCarRepairMenu / GSFade application states
# (retail_gs_menus.h) and the MenuManager / Menus::Dialog / Menus::Confirm callees they reach
# (menu_runtime_fx.h); retail_gs_menus compares both with original execution
# (tests/retail_gs_menus_original.inc, port/build/reviews/OG-285/og285b_oracle.py).
target_sources(opengangstar_session PRIVATE retail_gs_menus.cpp)
if(MSVC)
    set_source_files_properties(retail_gs_menus.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_gs_menus_test tests/retail_gs_menus.cpp)
    target_link_libraries(retail_gs_menus_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_gs_menus_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_gs_menus COMMAND retail_gs_menus_test)
endif()
target_sources(opengangstar_session PRIVATE world_session.cpp)
if(MSVC)
    set_source_files_properties(world_session.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    # OG-286: world_static_batches.cpp for the session-fed CityStaticBatches (the renderer's static city).
    # OG-385: the application MenuManager is the production MenuRuntime over newmenu.swf (as world_host_menu_test).
    # OG-746: application_input.cpp for the camera's taps.
    add_executable(retail_world_session_test tests/world_session.cpp
        application_input.cpp world_static_batches.cpp menu_runtime.cpp menu_font.cpp
        menu_raster.cpp menu_swf.cpp menu_runtime_renderfx.cpp)
    target_include_directories(retail_world_session_test PRIVATE "${WIN32_GAME_SOURCE}/ai")
    target_link_libraries(retail_world_session_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC gameswf_core
        opengangstar_session opengangstar_assets opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_world_session_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_world_session COMMAND retail_world_session_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_world_session_assets COMMAND retail_world_session_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
        # OG-676: the same rig (tests/world_session.cpp is compiled in): a session that ends after a receiver's error.
        add_executable(retail_session_event_error_test tests/world_session_event_error.cpp
            application_input.cpp world_static_batches.cpp menu_runtime.cpp
            menu_font.cpp menu_raster.cpp menu_swf.cpp menu_runtime_renderfx.cpp)
        target_include_directories(retail_session_event_error_test PRIVATE "${WIN32_GAME_SOURCE}/ai")
        target_link_libraries(retail_session_event_error_test PRIVATE gdi32 ole32 user32 winmm ZLIB::ZLIBSTATIC
            gameswf_core opengangstar_session opengangstar_assets opengangstar_physics)
        if(MSVC)
            target_compile_options(retail_session_event_error_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312
                /wd4505) # the rig's functions this test does not call
        endif()
        add_test(NAME retail_session_event_error COMMAND retail_session_event_error_test
            --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
        # OG-678: the report of an error that ends ~RetailWorldSession in a deleted object's destructor, through OG-684's log.
        target_sources(retail_session_event_error_test PRIVATE error_report.cpp)
        add_test(NAME retail_session_teardown_report COMMAND retail_session_event_error_test
            --teardown-report "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-191 (cluster K02, HOST_INVENTORY.md): RetailWorldSessionBoundary (world_host_boundary.h), the
# production RetailSessionBoundary / RetailBulletTraceHost the session composes, and the video
# driver's textures, fog and orientation; the fog against original execution
# (tests/world_host_boundary_oracle.inc, WORLD_LOAD.md "OG-191").
target_sources(opengangstar_session PRIVATE world_host_boundary.cpp)
if(MSVC)
    set_source_files_properties(world_host_boundary.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_boundary_test tests/world_host_boundary.cpp)
    target_link_libraries(world_host_boundary_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_boundary_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_boundary COMMAND world_host_boundary_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_boundary_assets COMMAND world_host_boundary_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-201 (HOST_INVENTORY.md K22): RetailWorldSpawnHost, the production RetailSpawnPointHost and its
# RetailSpawnPointActor views (world_host_spawn.h), against original execution
# (tests/world_host_spawn_original.inc, port/build/og201/og201_spawn_host.py).
target_sources(opengangstar_physics PRIVATE world_host_spawn.cpp)
if(MSVC)
    set_source_files_properties(world_host_spawn.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_spawn_test tests/world_host_spawn.cpp)
    target_link_libraries(world_host_spawn_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_spawn_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_spawn COMMAND world_host_spawn_test)
endif()

# OG-209 (HOST_INVENTORY.md K21): RetailWorldAi, the AIManager owner (AIManager::getInstance
# 0x2dbae9) and the production AI hosts (world_host_ai.h), with the ported GameObjectManager::spawnNPC
# / spawnNPCInVehicle and Vehicle::setDriver, against original execution
# (tests/world_host_ai_original.inc, port/build/og209/og209_oracle.py).
target_sources(opengangstar_physics PRIVATE world_host_ai.cpp)
if(MSVC)
    set_source_files_properties(world_host_ai.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_ai_test tests/world_host_ai.cpp)
    target_link_libraries(world_host_ai_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_ai_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_ai COMMAND world_host_ai_test)
endif()

# OG-208 (HOST_INVENTORY.md K20): RetailWorldNpcVehicles, the production NPC / Character / combat seat
# views of a Vehicle (world_host_npc_vehicle.h), with the ported Vehicle::getCollisionRect /
# getNearestDoorDummy, against original execution (tests/world_host_npc_vehicle_original.inc,
# port/build/reviews/OG-208/og208_oracle.py).
target_sources(opengangstar_physics PRIVATE world_host_npc_vehicle.cpp)
if(MSVC)
    set_source_files_properties(world_host_npc_vehicle.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_npc_vehicle_test tests/world_host_npc_vehicle.cpp)
    target_link_libraries(world_host_npc_vehicle_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_npc_vehicle_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_npc_vehicle COMMAND world_host_npc_vehicle_test)
endif()

# OG-188 (HOST_INVENTORY.md K13): RetailWorldAchievements, the AchievementManager callees of the
# world hosts over RetailAchievementState, against original execution (world_host_achievements_oracle.inc).
target_sources(opengangstar_physics PRIVATE world_host_achievements.cpp)
if(BUILD_TESTING)
    add_executable(world_host_achievements_test tests/world_host_achievements.cpp)
    target_link_libraries(world_host_achievements_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_achievements_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_achievements COMMAND world_host_achievements_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_achievements_assets COMMAND world_host_achievements_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-189 (cluster K11, HOST_INVENTORY.md): the CHudManager part of the world hosts (world_host_hud.h)
# over the native RetailHud; the AnimatedButton, HitWarning and RetroEffect ports are retail_hud.cpp.
# retail_world_host_hud_assets compares them with og189_oracle.py's traces (HUD.md "OG-189").
target_sources(opengangstar_session PRIVATE world_host_hud.cpp)
if(MSVC)
    set_source_files_properties(world_host_hud.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
endif()
if(BUILD_TESTING)
    add_executable(retail_world_host_hud_test tests/world_host_hud.cpp)
    target_link_libraries(retail_world_host_hud_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_world_host_hud_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_world_host_hud COMMAND retail_world_host_hud_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_world_host_hud_assets COMMAND retail_world_host_hud_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-242: CHudManager +152 SpyGauge (retail_hud.h RetailHudSpyGauge) and the DriveWell / StayBetween
# conditions bound to it (RetailMissionConditions::bindSpyGauge). The tests replay og242_oracle.py's
# traces (tests/world_host_spy_gauge_original.inc); world_host_spy_gauge_assets adds the real RetailHud.
if(BUILD_TESTING)
    add_executable(world_host_spy_gauge_test tests/world_host_spy_gauge.cpp)
    target_link_libraries(world_host_spy_gauge_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_spy_gauge_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_spy_gauge COMMAND world_host_spy_gauge_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_spy_gauge_assets COMMAND world_host_spy_gauge_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-265: MissionConditionSetUsUpTheBomb (retail_mission.h RetailSetUsUpTheBomb), Script opcode 74 and the
# identity-kept condition targets (DriveWell / SetUsUpTheBomb). The test replays og265_oracle.py's traces
# (tests/retail_mission_bomb_original.inc, port/build/reviews/OG-265/work/og265_oracle.py).
if(BUILD_TESTING)
    add_executable(retail_mission_bomb_test tests/retail_mission_bomb.cpp)
    target_link_libraries(retail_mission_bomb_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_bomb_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_bomb COMMAND retail_mission_bomb_test)
    # OG-307: retailExplodeStageOnlyVehicle with RetailVehicleExplosionStage, and Vehicle::explode of the session's
    # Vehicle from opcodes 106 and 74.
    add_executable(retail_mission_stage_explode_test tests/retail_mission_stage_explode.cpp)
    target_link_libraries(retail_mission_stage_explode_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_stage_explode_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_stage_explode COMMAND retail_mission_stage_explode_test)
endif()

# OG-304: MissionConditionPhotographQuickly (retail_mission.h RetailPhotographQuickly; evaluate 0x3373d1, the
# unclamped int32 subtraction at 0x337454). The test replays og304_oracle.py's traces
# (tests/retail_mission_photograph_original.inc, port/build/reviews/OG-304/work/og304_oracle.py).
if(BUILD_TESTING)
    add_executable(retail_mission_photograph_test tests/retail_mission_photograph.cpp)
    target_link_libraries(retail_mission_photograph_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_photograph_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_mission_photograph COMMAND retail_mission_photograph_test)
endif()

# OG-310: MissionConditionStayWithin (retail_mission.h RetailStayWithin; ctor 0x3381a9, evaluate 0x33820d) and
# the shared mission timer text (formatRetailMissionTimer: char[8] overflow -> __stack_chk_fail, explicit throw).
# The test replays og310_oracle.py's traces (tests/retail_mission_stay_within_original.inc,
# port/build/reviews/OG-310/work/og310_oracle.py).
if(BUILD_TESTING)
    add_executable(retail_mission_stay_within_test tests/retail_mission_stay_within.cpp)
    target_link_libraries(retail_mission_stay_within_test PRIVATE opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_stay_within_test PRIVATE /fp:strict /bigobj)
    endif()
    add_test(NAME retail_mission_stay_within COMMAND retail_mission_stay_within_test)
endif()

# OG-219 (cluster K32, HOST_INVENTORY.md): the production RetailWantedHost (RetailWorldWantedHost over
# the session's EventManager / ScriptManager / PlayerTest, the K11 WantedMeter, the K13 achievements and
# the tutorial owners) and RetailWorldDriveWellVehicles (world_host_wanted.h). world_host_wanted_assets
# replays the original WantedLevelManager traces (tests/retail_wanted_original.inc, og121_oracle.py)
# through it (WANTED.md "OG-219").
target_sources(opengangstar_session PRIVATE world_host_wanted.cpp)
if(MSVC)
    set_source_files_properties(world_host_wanted.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj")
endif()
if(BUILD_TESTING)
    add_executable(world_host_wanted_test tests/world_host_wanted.cpp)
    target_link_libraries(world_host_wanted_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_wanted_test PRIVATE /fp:strict /bigobj)
    endif()
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_wanted_assets COMMAND world_host_wanted_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-278: the WantedLevelManager's IEventReceiver (RetailWantedEventReceiver, the session's
    # wantedReceiver) over the EvPlayer / EvNPC / EvNPCVehicle RetailAiEvent payloads the native producers
    # raise, replaying the same original traces through a real RetailEventManager and RetailNpc +428.
    add_executable(retail_wanted_events_test tests/retail_wanted_events.cpp)
    target_link_libraries(retail_wanted_events_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_wanted_events_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_wanted_events COMMAND retail_wanted_events_test)
endif()

# OG-210 (cluster K14, HOST_INVENTORY.md): the production RetailWeaponHost / RetailWeaponManagerHost /
# RetailPlayerWeaponHost (world_host_weapon.h) over the native scenes, the session's Player and its parts,
# with Character::switchWeapon 0x2f28ed / goFromCombatToIdle 0x2f27c9. world_host_weapon_test replays
# original executions (tests/world_host_weapon_original.inc, port/build/og210/og210_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_weapon.cpp)
if(MSVC)
    set_source_files_properties(world_host_weapon.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_weapon_test tests/world_host_weapon.cpp)
    target_link_libraries(world_host_weapon_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_weapon_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_weapon COMMAND world_host_weapon_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_weapon_assets COMMAND world_host_weapon_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-212 (cluster K16, HOST_INVENTORY.md): the production RetailRocketObjectHost (world_host_rocket.h)
# over the native PhysicAttributes(1, NULL), the K14 weapon scene host and the session's K12 sound.
# world_host_rocket_test replays Character::onRocketLaunched 0x2f1d79 original executions
# (tests/world_host_rocket_oracle.inc, port/build/reviews/OG-212/og212_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_rocket.cpp)
if(MSVC)
    set_source_files_properties(world_host_rocket.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_rocket_test tests/world_host_rocket.cpp)
    target_link_libraries(world_host_rocket_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_rocket_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_rocket COMMAND world_host_rocket_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_rocket_assets COMMAND world_host_rocket_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-217 (cluster K30, HOST_INVENTORY.md): the production RetailMissionHost (RetailWorldMissionHost, the
# Mission.cpp callees over the application MenuManager / CameraManager / TouchScreen, the session's K11 HUD,
# ScriptManager, WantedLevelManager, Player and K13 state, and the K12 / K31 / K33 / K41 dependencies;
# world_host_mission.h). world_host_mission_assets replays the original Mission::idle / start / update / end
# and callee traces (tests/world_host_mission_original.inc, port/build/og217/og217_oracle.py) through it
# (MISSIONS.md "OG-217").
target_sources(opengangstar_session PRIVATE world_host_mission.cpp)
if(MSVC)
    set_source_files_properties(world_host_mission.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_mission_test tests/world_host_mission.cpp)
    target_link_libraries(world_host_mission_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_mission_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_mission_assets COMMAND world_host_mission_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-224 (cluster K37, HOST_INVENTORY.md): the K37 part of the RetailScriptHost facade (RetailWorldScriptFlow:
# ScriptManager / Mission / Race / EventManager / AchievementManager / WantedLevelManager callees of the Script
# VM; world_host_script_flow.h). world_host_script_flow replays the original Race and ScriptManager::moveObject
# traces (tests/world_host_script_flow_original.inc, port/build/reviews/OG-224/og224_oracle.py) through it.
target_sources(opengangstar_session PRIVATE world_host_script_flow.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_flow.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_flow_test tests/world_host_script_flow.cpp)
    target_link_libraries(world_host_script_flow_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_flow_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_flow COMMAND world_host_script_flow_test)
endif()
# OG-216 (cluster K29, HOST_INVENTORY.md): the production RetailScriptManagerHost (RetailWorldScriptManagerHost,
# the ScriptManager::update / pause / playerDrives callees over the ScriptManager::setup objects it owns, the
# application MenuManager / TouchScreen / bIsInCutscene, the session's K11 HUD, Mission, Player and K13 state,
# and the K30 / K31 hosts; world_host_script_manager.h). world_host_script_manager_assets replays the original
# ScriptManager::update traces (tests/world_host_script_manager_original.inc,
# port/build/reviews/OG-216/og216_oracle.py) through it.
target_sources(opengangstar_session PRIVATE world_host_script_manager.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_manager.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_manager_test tests/world_host_script_manager.cpp)
    target_link_libraries(world_host_script_manager_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_manager_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_script_manager_assets COMMAND world_host_script_manager_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-218 (cluster K31, HOST_INVENTORY.md): the production RetailRewardHost / RetailReviveHost /
# RetailMissionManagerHost (RetailWorldRewardHost, RetailWorldReviveHost, RetailWorldMissionManagerHost: the
# CHudManager Reward, the ScriptManager +0x40 Revive and the ScriptManager::update callees over the session's
# Player / WeaponManager / ScriptManager / Mission rows, the application MenuManager, the K29 host's
# ScriptManager::setup objects (OG-259) and the StateMachine; world_host_mission_flow.h). world_host_mission_flow replays
# the original Reward / Revive / ScriptManager::update traces (tests/world_host_mission_flow_original.inc,
# port/build/reviews/OG-218/og218_oracle.py) through them (MISSIONS.md "OG-218").
target_sources(opengangstar_session PRIVATE world_host_mission_flow.cpp)
if(MSVC)
    set_source_files_properties(world_host_mission_flow.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_mission_flow_test tests/world_host_mission_flow.cpp)
    target_link_libraries(world_host_mission_flow_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_mission_flow_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_mission_flow COMMAND world_host_mission_flow_test)
endif()

# OG-195 (cluster K27, HOST_INVENTORY.md): the production RetailLevelObjectKindsHost (RetailWorldKindsHost, the
# Item / Checkpoint / Shop / Path callees over the application CameraManager / CHudManager MiniMap /
# MenuManager, the session's ScriptManager, Mission, WantedLevelManager, Player and K13 part, and the K20 /
# K38 / K42 dependencies; world_host_kinds.h). world_host_kinds replays the original callee bodies
# (tests/world_host_kinds_original.inc, port/build/reviews/OG-195/og195_oracle.py) through it;
# world_host_kinds_assets runs it over the retail Item / Checkpoint / Shop models (LEVEL_OBJECT.md "OG-195").
target_sources(opengangstar_session PRIVATE world_host_kinds.cpp)
if(MSVC)
    set_source_files_properties(world_host_kinds.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_kinds_test tests/world_host_kinds.cpp)
    target_link_libraries(world_host_kinds_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_kinds_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_kinds COMMAND world_host_kinds_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_kinds_assets COMMAND world_host_kinds_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-199 (cluster K12, HOST_INVENTORY.md): the production SoundManager part of the world hosts
# (RetailWorldSound, world_host_sound.h) over the application's one RetailAudio: the bracketed playEx,
# stop, isSoundPlaying, setSourcePos / setListenerPos, playPriorityAudio, the radio pair, the CarSounds
# callbacks and the vehicle radio host. world_host_sound replays original executions
# (tests/world_host_sound_original.inc, port/build/og199/og199_oracle.py); world_host_sound_assets runs the
# K12 rows over the retail Res.array sound table and radio catalogue (AUDIO.md "OG-199").
target_sources(opengangstar_session PRIVATE world_host_sound.cpp)
if(MSVC)
    set_source_files_properties(world_host_sound.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_sound_test tests/world_host_sound.cpp)
    target_link_libraries(world_host_sound_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_sound_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_sound COMMAND world_host_sound_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_sound_assets COMMAND world_host_sound_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-299: the host methods whose original callee is an Android stub (CarSoundCallbacks::setPitch, the
    # SoundManager iPod calls) on their production owner RetailAudio, at the boundaries the oracles do not reach.
    add_executable(world_host_android_stubs_test tests/world_host_android_stubs.cpp)
    target_link_libraries(world_host_android_stubs_test PRIVATE opengangstar_session)
    add_test(NAME world_host_android_stubs COMMAND world_host_android_stubs_test)
endif()

# OG-680: every script scene's cameras against the scripts and the static city.
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    add_executable(cinematic_cameras_test tests/cinematic_cameras.cpp)
    target_link_libraries(cinematic_cameras_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    add_test(NAME cinematic_cameras_assets COMMAND cinematic_cameras_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
endif()

# OG-190 (HOST_INVENTORY.md K04): the production Player host (world_host_player.h): RetailWorldPlayerHost,
# the RetailPlayerObjectHost facade, and RetailWorldPlayerContext, the K04 bodies of PlayerTest(b2World*)
# and PlayerTest::switchContext 0x301a75 over their native owners (RetailSessionHost, so the session
# library). world_host_player_test checks them against the original switchContext call sequence.
target_sources(opengangstar_session PRIVATE world_host_player_context.cpp)
if(MSVC)
    set_source_files_properties(world_host_player_context.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_player_test tests/world_host_player.cpp)
    target_link_libraries(world_host_player_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_player_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_player COMMAND world_host_player_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_player_assets COMMAND world_host_player_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
    # OG-275: PlayerTest::Respawn 0x3049e5 against original execution (tests/retail_player_respawn_original.inc,
    # port/build/reviews/OG-275/og275_oracle.py), RetailWorldPlayerRespawn and RetailWorldPlayerCombat.
    add_executable(retail_player_respawn_test tests/retail_player_respawn.cpp)
    target_link_libraries(retail_player_respawn_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_player_respawn_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_player_respawn COMMAND retail_player_respawn_test)
endif()
# OG-203 (HOST_INVENTORY.md K05): RetailWorldPlayerFrame, the K05 part of the Player host facade
# (world_host_player_frame.h): the PlayerTest frame / applyDamage / setVehicle / switchContext callees over
# their native owners, PlayerTest::orientTowards 0x302241 and onObjectKilled 0x304c05, against original
# execution (tests/world_host_player_frame_original.inc, port/build/reviews/OG-203/og203_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_player_frame.cpp)
if(MSVC)
    set_source_files_properties(world_host_player_frame.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_player_frame_test tests/world_host_player_frame.cpp)
    target_link_libraries(world_host_player_frame_test PRIVATE opengangstar_session opengangstar_physics)
    if(MSVC)
        target_compile_options(world_host_player_frame_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_player_frame COMMAND world_host_player_frame_test)
endif()
# OG-197 (HOST_INVENTORY.md K09): RetailWorldVehiclePhysics, the K22 spawn callees (Vehicle::clean,
# Vehicle::setSpeed, PhysicAttributes::Init / GetHeight) and the K09 RetailVehicleHost part
# (world_host_vehicle_physics.h), against original execution
# (tests/world_host_vehicle_physics_original.inc, port/build/og197/og197_oracle.py).
target_sources(opengangstar_physics PRIVATE world_host_vehicle_physics.cpp)
if(MSVC)
    set_source_files_properties(world_host_vehicle_physics.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_vehicle_physics_test tests/world_host_vehicle_physics.cpp)
    target_link_libraries(world_host_vehicle_physics_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_vehicle_physics_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_vehicle_physics COMMAND world_host_vehicle_physics_test)
endif()
# OG-196 (HOST_INVENTORY.md K45): RetailWorldVehicleAttributes / RetailWorldVehiclePhysicAttributes (a
# Vehicle's PhysicAttributes) and RetailWorldEligibleVehicles (GS3DStuff::update's vehicle vector)
# (world_host_vehicle_attributes.h), against original execution
# (tests/world_host_vehicle_attributes_original.inc, port/build/reviews/OG-196/og196_oracle.py).
target_sources(opengangstar_physics PRIVATE world_host_vehicle_attributes.cpp)
if(MSVC)
    set_source_files_properties(world_host_vehicle_attributes.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_vehicle_attributes_test tests/world_host_vehicle_attributes.cpp)
    target_link_libraries(world_host_vehicle_attributes_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_vehicle_attributes_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_vehicle_attributes COMMAND world_host_vehicle_attributes_test)
endif()
# OG-193 (HOST_INVENTORY.md K08): RetailWorldVehicleScene, the K08 RetailVehicleHost part
# (world_host_vehicle_scene.h), against original execution (tests/world_host_vehicle_scene_original.inc,
# port/build/og193/og193_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_vehicle_scene.cpp)
if(MSVC)
    set_source_files_properties(world_host_vehicle_scene.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_vehicle_scene_test tests/world_host_vehicle_scene.cpp)
    target_link_libraries(world_host_vehicle_scene_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_vehicle_scene_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_vehicle_scene COMMAND world_host_vehicle_scene_test)
endif()
# OG-198 (HOST_INVENTORY.md K10): RetailWorldVehicleWorld, the K10 RetailVehicleHost part (PlayerTest
# statistics, ScriptManager, EventManager, Explosion, the AI target; world_host_vehicle_world.h), against
# original execution (tests/world_host_vehicle_world_original.inc, port/build/reviews/OG-198/og198_oracle.py);
# world_host_vehicle_world_assets replays the statistics over the retail AchievementManager catalogue and
# the ScriptManager rows over the retail Script table.
target_sources(opengangstar_session PRIVATE world_host_vehicle_world.cpp)
if(MSVC)
    set_source_files_properties(world_host_vehicle_world.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_vehicle_world_test tests/world_host_vehicle_world.cpp)
    target_link_libraries(world_host_vehicle_world_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_vehicle_world_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_vehicle_world COMMAND world_host_vehicle_world_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_vehicle_world_assets COMMAND world_host_vehicle_world_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-202 (HOST_INVENTORY.md K24): RetailWorldCamera, the camera callees' world part bound into the OG-173
# RetailPlayerCameraHost (world_host_camera.h), against original execution
# (tests/world_host_camera_original.inc, port/build/reviews/OG-202/og202_oracle.py); world_host_camera_assets
# replays the Vehicle rows over every retail Car record and the radio over the retail RadioStation catalogue.
target_sources(opengangstar_session PRIVATE world_host_camera.cpp)
if(MSVC)
    set_source_files_properties(world_host_camera.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_camera_test tests/world_host_camera.cpp)
    target_link_libraries(world_host_camera_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_camera_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_camera COMMAND world_host_camera_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_camera_assets COMMAND world_host_camera_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-200 (HOST_INVENTORY.md K23): RetailWorldContactHost (the ContactListener's game bindings over the
# session's objects, world_host_contacts.h) and RetailWorldVisibilityHost (GS3DStuff::updateVisibility's
# scene host, world_host_visibility.h), against original execution (tests/world_host_contacts_original.inc,
# port/build/reviews/OG-200/og200_oracle.py). The retail-asset coverage is the K23 section of
# world_session_assets (tests/world_session.cpp).
target_sources(opengangstar_session PRIVATE world_host_contacts.cpp world_host_visibility.cpp)
if(MSVC)
    set_source_files_properties(world_host_contacts.cpp world_host_visibility.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_contacts_test tests/world_host_contacts.cpp)
    target_link_libraries(world_host_contacts_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_contacts_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_contacts COMMAND world_host_contacts_test)
endif()
# OG-211 (HOST_INVENTORY.md K15): RetailWorldExplosion, the production RetailExplosionHost (world_host_explosion.h)
# over the session's owners, against original execution (tests/world_host_explosion_original.inc,
# port/build/reviews/OG-211/og211_oracle.py); world_host_explosion_assets constructs the retail
# ./p_explosion_00.bdae scene through loadExplosion and drives drawExplosion over it.
target_sources(opengangstar_session PRIVATE world_host_explosion.cpp)
if(MSVC)
    set_source_files_properties(world_host_explosion.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_explosion_test tests/world_host_explosion.cpp)
    target_link_libraries(world_host_explosion_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_explosion_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_explosion COMMAND world_host_explosion_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_explosion_assets COMMAND world_host_explosion_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-204 (HOST_INVENTORY.md K06): RetailWorldPlayerVehicle, the vehicle side of the Player host
# (world_host_player_vehicle.h), against original execution (tests/world_host_player_vehicle_oracle.inc,
# port/build/reviews/OG-204/og204_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_player_vehicle.cpp)
if(MSVC)
    set_source_files_properties(world_host_player_vehicle.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_player_vehicle_test tests/world_host_player_vehicle.cpp)
    target_link_libraries(world_host_player_vehicle_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_player_vehicle_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_player_vehicle COMMAND world_host_player_vehicle_test)
endif()
# OG-205 (HOST_INVENTORY.md K07): RetailWorldPlayerScript, the script / control / camera / event side of the
# Player host (world_host_player_script.h), against original execution
# (tests/world_host_player_script_original.inc, port/build/reviews/OG-205/og205_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_player_script.cpp)
if(MSVC)
    set_source_files_properties(world_host_player_script.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_player_script_test tests/world_host_player_script.cpp)
    target_link_libraries(world_host_player_script_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_player_script_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_player_script COMMAND world_host_player_script_test)
endif()
# OG-192 (HOST_INVENTORY.md K28): the production RetailScriptGameWorld (world_host_script_game.h), the
# ScriptManager::resetGame / loadGame callees over the native owners, replayed against the OG-171
# original-execution digests (tests/retail_script_game_original.inc) through the production world.
target_sources(opengangstar_session PRIVATE world_host_script_game.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_game.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_game_test tests/world_host_script_game.cpp)
    target_link_libraries(world_host_script_game_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_game_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_game COMMAND world_host_script_game_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_script_game_assets COMMAND world_host_script_game_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-228 (HOST_INVENTORY.md K41): the production SaveGame source RetailWorldSave and the Preferences source /
# target RetailWorldPreferences (world_host_save.h) over the native owners, against original execution
# (tests/world_host_save_original.inc, port/build/reviews/OG-228/og228_oracle.py); world_host_save_assets also
# replays the shipped Gangstar2.sav (read only) and the retail text packs. Temporary save directories only.
target_sources(opengangstar_session PRIVATE world_host_save.cpp)
if(MSVC)
    set_source_files_properties(world_host_save.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_save_test tests/world_host_save.cpp)
    target_link_libraries(world_host_save_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_save_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_save COMMAND world_host_save_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_save_assets COMMAND world_host_save_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-221 (HOST_INVENTORY.md K34): RetailWorldScriptVehicles, the Script VM host part S2 (the Vehicle
# methods of RetailScriptHost, world_host_script_vehicles.h) over the native RetailVehicle / RetailPath and
# the K09 callees, against original execution (tests/world_host_script_vehicles_original.inc,
# port/build/reviews/OG-221/og221_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_script_vehicles.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_vehicles.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_vehicles_test tests/world_host_script_vehicles.cpp)
    target_link_libraries(world_host_script_vehicles_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_script_vehicles_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_vehicles COMMAND world_host_script_vehicles_test)
endif()
# OG-194 (HOST_INVENTORY.md K17): RetailWorldNpcHost, the production RetailNpcHost / RetailCharacterHost
# facade and its K17 bodies (world_host_npc.h) over the world session's owners (the session library),
# against original execution (tests/world_host_npc_original.inc, port/build/og194/og194_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_npc.cpp world_host_vehicle_driver.cpp) # OG-710: the driver word
if(MSVC)
    set_source_files_properties(world_host_npc.cpp world_host_vehicle_driver.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_npc_test tests/world_host_npc.cpp)
    target_link_libraries(world_host_npc_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_npc_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_npc COMMAND world_host_npc_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_npc_assets COMMAND world_host_npc_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-213 (HOST_INVENTORY.md K25): the RetailControlHost facade (RetailWorldControlHost) and its K25 part
# RetailWorldControlsFoot, the on-foot / combat / weapon callees of the control code over the native Player,
# WeaponManager and K03 / K14 parts (world_host_controls.h); K26 / K44 add world_host_controls_drive.cpp /
# world_host_controls_ui.cpp. world_host_controls_foot_test replays original execution
# (tests/world_host_controls_foot_original.inc, port/build/reviews/OG-213/og213_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_controls_foot.cpp)
if(MSVC)
    set_source_files_properties(world_host_controls_foot.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_controls_foot_test tests/world_host_controls_foot.cpp)
    target_link_libraries(world_host_controls_foot_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_controls_foot_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_controls_foot COMMAND world_host_controls_foot_test)
endif()
# OG-214 (HOST_INVENTORY.md K26): RetailWorldControlsDrive, the facade's driving / vehicle / radio part over
# the native RetailVehicle (K04 name resolver, K20 seat), PhysicAttributes::s_world and RetailAudio
# (world_host_controls_drive.h). world_host_controls_drive_test replays original execution
# (tests/world_host_controls_drive_original.inc, port/build/reviews/OG-214/og214_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_controls_drive.cpp)
if(MSVC)
    set_source_files_properties(world_host_controls_drive.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_controls_drive_test tests/world_host_controls_drive.cpp)
    target_link_libraries(world_host_controls_drive_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_controls_drive_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_controls_drive COMMAND world_host_controls_drive_test)
endif()
# OG-215 (HOST_INVENTORY.md K44): RetailWorldControlsUi, the K44 RetailControlUiPart of the RetailControlHost
# facade (world_host_controls_ui.h): the ScriptManager / CHudManager / CameraManager / SoundManager /
# MenuManager / tutorial / development-key callees of the control code over the native owners.
# world_host_controls_ui_test replays original execution (tests/world_host_controls_ui_original.inc,
# port/build/reviews/OG-215/og215_oracle.py); its HUD rows need the retail huds.bsprite (--assets).
target_sources(opengangstar_session PRIVATE world_host_controls_ui.cpp)
if(MSVC)
    set_source_files_properties(world_host_controls_ui.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_controls_ui_test tests/world_host_controls_ui.cpp)
    target_link_libraries(world_host_controls_ui_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_controls_ui_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_controls_ui COMMAND world_host_controls_ui_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_controls_ui_assets COMMAND world_host_controls_ui_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-206 (HOST_INVENTORY.md K18): RetailWorldCharacterCombat, the production RetailCharacterCombatHost
# (world_host_npc_combat.h), against original execution (tests/world_host_npc_combat_original.inc,
# port/build/reviews/OG-206/og206_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_npc_combat.cpp)
if(MSVC)
    set_source_files_properties(world_host_npc_combat.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_npc_combat_test tests/world_host_npc_combat.cpp)
    target_link_libraries(world_host_npc_combat_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_npc_combat_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_npc_combat COMMAND world_host_npc_combat_test)
endif()
# OG-220 (HOST_INVENTORY.md K33): RetailWorldScriptObjects, the K33 part of the RetailScriptHost facade
# (world_host_script_objects.h): the Script VM level-object / GameObjectManager / Item / Shop / Path / Lock
# callees over the native owners, against original execution (tests/world_host_script_objects_original.inc,
# port/build/reviews/OG-220/og220_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_script_objects.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_objects.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_objects_test tests/world_host_script_objects.cpp)
    target_link_libraries(world_host_script_objects_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_objects_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_objects COMMAND world_host_script_objects_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_script_objects_assets COMMAND world_host_script_objects_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-222 (HOST_INVENTORY.md K35): RetailWorldScriptNpcs, the K35 part of the RetailScriptHost facade
# (world_host_script_npcs.h): the Script VM's Character / NPC / AIManager callees over the K21 RetailWorldAi and the
# native Character / NPC / Path objects, against original execution (tests/world_host_script_npcs_original.inc,
# port/build/reviews/OG-222/og222_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_script_npcs.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_npcs.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_npcs_test tests/world_host_script_npcs.cpp)
    target_link_libraries(world_host_script_npcs_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_npcs_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_npcs COMMAND world_host_script_npcs_test)
endif()
# OG-223 (HOST_INVENTORY.md K36): RetailWorldScriptPlayer, the K36 part of the RetailScriptHost facade
# (world_host_script_player.h): the Script VM Player / controls / camera / weapon / faction callees over the
# native owners, against original execution (tests/world_host_script_player_original.inc,
# port/build/reviews/OG-223/og223_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_script_player.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_player.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_player_test tests/world_host_script_player.cpp)
    target_link_libraries(world_host_script_player_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_script_player_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_player COMMAND world_host_script_player_test)
endif()
# OG-225 (HOST_INVENTORY.md K38): RetailWorldScriptUi (world_host_script_ui.h), the K38 part of the
# RetailScriptHost facade (MenuManager, CHudManager, ScriptManager AnimObjects, SoundManager), against the
# rows decoded from the original code (tests/world_host_script_ui_original.inc,
# port/build/reviews/OG-225/og225_oracle.py static rows, og225_exec.py executed rows); world_host_script_ui_assets
# runs the CHudManager methods over the retail huds.bsprite.
target_sources(opengangstar_session PRIVATE world_host_script_ui.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_ui.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_ui_test tests/world_host_script_ui.cpp)
    target_link_libraries(world_host_script_ui_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_script_ui_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_ui COMMAND world_host_script_ui_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_script_ui_assets COMMAND world_host_script_ui_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-270 (HOST_INVENTORY.md K33): the production RetailScriptHost facade (world_host_script_facade.h) over the
# K33..K38 parts: every row routed to its one part (table-driven over recording parts, then the real parts), the
# 33 rows no part owns are strict throws naming their originals.
target_sources(opengangstar_session PRIVATE world_host_script_facade.cpp)
if(MSVC)
    set_source_files_properties(world_host_script_facade.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_script_facade_test tests/world_host_script_facade.cpp)
    target_link_libraries(world_host_script_facade_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_script_facade_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_script_facade COMMAND world_host_script_facade_test)
endif()
# OG-226 (HOST_INVENTORY.md K39): the world part of the production RetailSideMissionHost
# (world_host_side_mission.h; K40 adds world_host_side_mission_ui.cpp), with the ported
# GameObjectManager::spawnNPC(int, int, vector3d, u16, u16) 0x316385, against original execution
# (tests/world_host_side_mission_world_original.inc, port/build/reviews/OG-226/og226_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_side_mission_world.cpp)
if(MSVC)
    set_source_files_properties(world_host_side_mission_world.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_side_mission_world_test tests/world_host_side_mission_world.cpp)
    target_link_libraries(world_host_side_mission_world_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_side_mission_world_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_side_mission_world COMMAND world_host_side_mission_world_test)
endif()
# OG-207 (HOST_INVENTORY.md K19): RetailWorldNpcCombat / RetailWorldNpcCombatBindings, the production
# RetailNpcCombatHost / RetailNpcCombatBindingHost (world_host_npc_combat_binding.h), with the ported
# GameObjectManager::getAttackableTarget, against original execution
# (tests/world_host_npc_combat_binding_original.inc, port/build/reviews/OG-207/og207_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_npc_combat_binding.cpp)
if(MSVC)
    set_source_files_properties(world_host_npc_combat_binding.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_npc_combat_binding_test tests/world_host_npc_combat_binding.cpp)
    target_link_libraries(world_host_npc_combat_binding_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_npc_combat_binding_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_npc_combat_binding COMMAND world_host_npc_combat_binding_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_npc_combat_binding_assets COMMAND world_host_npc_combat_binding_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-227 (HOST_INVENTORY.md K40): RetailWorldSideMissionHost, the production RetailSideMissionHost
# (world_host_side_mission_ui.h): the K39 world part plus the ScriptManager / HUD / menu / StateMachine /
# AchievementManager / lrand48 callees and the GSSideMissionMenu state, against original execution
# (tests/world_host_side_mission_ui_original.inc, port/build/reviews/OG-227/og227_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_side_mission_ui.cpp)
if(MSVC)
    set_source_files_properties(world_host_side_mission_ui.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_side_mission_ui_test tests/world_host_side_mission_ui.cpp)
    target_link_libraries(world_host_side_mission_ui_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_side_mission_ui_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_side_mission_ui_assets COMMAND world_host_side_mission_ui_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-281 (K39 / K40 in the session): RetailWorldSideMissions (world_host_side_mission_session.h), the world
# session's SideMissionManager state and production RetailSideMissionHost over the session's owners, with the
# manager bound to the session's MATERIAL_TYPE_* table. Retail never calls SideMissionManager::init / update /
# start / draw / clean (tests/world_host_side_mission_session_original.inc, port/build/reviews/OG-281/og281_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_side_mission_session.cpp)
if(MSVC)
    set_source_files_properties(world_host_side_mission_session.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_side_mission_session_test tests/world_host_side_mission_session.cpp)
    target_link_libraries(world_host_side_mission_session_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_side_mission_session_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_side_mission_session COMMAND world_host_side_mission_session_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_side_mission_session_assets COMMAND world_host_side_mission_session_test
                 --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()
# OG-272: GS3DStuff::update's list-0 / proximity callees (checkForDespawn 0x2dd0c1, checkVehicleProximity
# 0x2dc715, checkPickableProximity 0x2deba1, Item::pickup 0x2fcff9, Vehicle::initializeDriver 0x30a8bd) and
# the NPC::OnDespawn 0x2fee69 / NPC::disable 0x2fec29 bodies (retail_npc.cpp), world_host_gs3d.h, against
# original execution (tests/world_host_gs3d_original.inc, port/build/reviews/OG-272/og272_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_gs3d.cpp)
if(MSVC)
    set_source_files_properties(world_host_gs3d.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_gs3d_test tests/world_host_gs3d.cpp)
    target_link_libraries(world_host_gs3d_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(world_host_gs3d_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_gs3d COMMAND world_host_gs3d_test)
    # OG-279: GS3DStuff::CreateStaticBodies 0x2ddf79's CollisionBodyDefs (RetailGs3dCollisionBodies) and
    # updateVisibility 0x2dd7e1's create / destroy, against original execution of the Plane branch
    # (tests/world_host_gs3d_static_bodies_original.inc, port/build/reviews/OG-279/og279_oracle.py).
    add_executable(world_host_gs3d_static_bodies_test tests/world_host_gs3d_static_bodies.cpp)
    target_link_libraries(world_host_gs3d_static_bodies_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_gs3d_static_bodies_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_gs3d_static_bodies COMMAND world_host_gs3d_static_bodies_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME world_host_gs3d_static_bodies_assets COMMAND world_host_gs3d_static_bodies_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-271: PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 (-> 0x31b9a9) and LevelObject::
# canSeeLevelObject 0x317381 / CastRay 0x3179d5 (retail_raycast.h; the production K21 sight is
# world_host_ai.h RetailWorldLevelObjectSight), against original execution
# (tests/retail_raycast_original.inc, port/build/reviews/OG-271/og271_oracle.py).
target_sources(opengangstar_physics PRIVATE retail_raycast.cpp)
if(BUILD_TESTING)
    add_executable(retail_raycast_test tests/retail_raycast.cpp)
    target_link_libraries(retail_raycast_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_raycast_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_raycast COMMAND retail_raycast_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_raycast_assets COMMAND retail_raycast_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-352: MeshCollision::MeshCollision 0x318eed / checkCollision 0x318f01 / isRayCollideMesh 0x319119
# and CMatrix4<float>::getInverse 0x1c8fcd (retail_mesh_collision.h), LevelObject::CastRay 0x3179d5's
# detailed mesh path, against original execution (tests/retail_mesh_collision_original.inc,
# port/build/reviews/OG-352/og352_oracle.py).
target_sources(opengangstar_physics PRIVATE retail_mesh_collision.cpp)
if(BUILD_TESTING)
    add_executable(retail_mesh_collision_test tests/retail_mesh_collision.cpp)
    target_link_libraries(retail_mesh_collision_test PRIVATE opengangstar_physics)
    if(MSVC)
        target_compile_options(retail_mesh_collision_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mesh_collision COMMAND retail_mesh_collision_test)
endif()

# OG-283a: RetailGS3DOrientation (retail_gs3d_orientation.h), the application's GS3DStuff::s_orientation /
# b_isAutoOri owner behind K41 Preferences block 6 and the K44 controls orientation row, against original
# execution (tests/retail_gs3d_orientation_original.inc, port/build/reviews/OG-283a/og283a_oracle.py).
target_sources(opengangstar_session PRIVATE retail_gs3d_orientation.cpp)
if(MSVC)
    set_source_files_properties(retail_gs3d_orientation.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_gs3d_orientation_test tests/retail_gs3d_orientation.cpp)
    target_link_libraries(retail_gs3d_orientation_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_gs3d_orientation_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_gs3d_orientation COMMAND retail_gs3d_orientation_test)
endif()

# OG-319: RetailApplication (retail_application.h), the production application owner: Application::InitWin32 /
# Application::Init's StateMachine (+0x40) and StringManager (+0x44), InitWin32's SetOrientation(GetOrientation())
# and the GS* menu callees (RetailApplicationGSMenus) bound into its RetailApplicationStates. vulkan.cpp builds it.
target_sources(opengangstar_session PRIVATE retail_application.cpp)
if(MSVC)
    set_source_files_properties(retail_application.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_application_test tests/retail_application.cpp)
    target_link_libraries(retail_application_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_application_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_application COMMAND retail_application_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_application_assets COMMAND retail_application_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-424: Vehicle::explode 0x3130a1's Vehicle +344 gates and Explosion::applyExplosionDamage 0x32f769 for the
# production mission car (the CityRender LevelObjects as victims, the EvNPC receivers).
target_sources(opengangstar_physics PRIVATE retail_mission_car_explosion.cpp)
if(BUILD_TESTING)
    add_executable(retail_mission_car_explosion_test tests/retail_mission_car_explosion.cpp)
    target_link_libraries(retail_mission_car_explosion_test PRIVATE opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(retail_mission_car_explosion_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_car_explosion COMMAND retail_mission_car_explosion_test)
endif()

# OG-306: the LevelObject words WaitKilled (87) writes on the production mission car.
target_sources(opengangstar_physics PRIVATE retail_mission_car_marks.cpp)
if(BUILD_TESTING)
    add_executable(retail_mission_car_marks_test tests/retail_mission_car_marks.cpp)
    target_link_libraries(retail_mission_car_marks_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_mission_car_marks_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_mission_car_marks COMMAND retail_mission_car_marks_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_mission_car_marks_assets
                 COMMAND retail_mission_car_marks_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-276 (HOST_INVENTORY.md K05 / K25 / K26 / K35): the Player's attack functions (PlayerTest::attack 0x305a1d,
# acquireTarget 0x3035d1, getAttackableTarget 0x303315, snipe 0x30577d, photo 0x303079) and Vehicle::shoot
# 0x310909 over the native owners (world_host_player_attack.h). world_host_player_attack_test replays original
# execution (tests/world_host_player_attack_original.inc, port/build/reviews/OG-276/og276_oracle.py).
target_sources(opengangstar_session PRIVATE world_host_player_attack.cpp)
if(MSVC)
    set_source_files_properties(world_host_player_attack.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(world_host_player_attack_test tests/world_host_player_attack.cpp)
    target_link_libraries(world_host_player_attack_test PRIVATE opengangstar_session opengangstar_physics opengangstar_assets)
    if(MSVC)
        target_compile_options(world_host_player_attack_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME world_host_player_attack COMMAND world_host_player_attack_test)
endif()

# OG-354: ScriptManager::draw 0x33fe71 and getAvailableMissionScripts 0x33fc01 (retail_script_manager_draw.h), the
# production draw over the world session (vulkan.cpp ApplicationWorld::drawOverlays). retail_script_manager_draw_test
# replays the original bodies (tests/retail_script_manager_draw_original.inc, port/build/reviews/OG-354/og354_oracle.py).
target_sources(opengangstar_session PRIVATE retail_script_manager_draw.cpp)
if(MSVC)
    set_source_files_properties(retail_script_manager_draw.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/bigobj;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_script_manager_draw_test tests/retail_script_manager_draw.cpp)
    target_link_libraries(retail_script_manager_draw_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_script_manager_draw_test PRIVATE /fp:strict /bigobj /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_script_manager_draw COMMAND retail_script_manager_draw_test)
    # OG-365: the production RetailWorldScriptManagerDraw over the retail world session.
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_script_manager_draw_assets
                 COMMAND retail_script_manager_draw_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-364: the shared libgcc float -> int models (retail_libgcc.h retailF2iz / retailF2uiz) against the original
# __fixsfsi / __fixunssfsi bodies run under unicorn (tests/retail_libgcc_original.inc,
# port/build/reviews/OG-364/og364_oracle.py). Built with and without /fp:strict, as the call sites are.
if(BUILD_TESTING)
    add_executable(retail_libgcc_test tests/retail_libgcc.cpp)
    target_include_directories(retail_libgcc_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME retail_libgcc COMMAND retail_libgcc_test)
    add_executable(retail_libgcc_strict_test tests/retail_libgcc.cpp)
    target_include_directories(retail_libgcc_strict_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MSVC)
        target_compile_options(retail_libgcc_strict_test PRIVATE /fp:strict)
    endif()
    add_test(NAME retail_libgcc_strict COMMAND retail_libgcc_strict_test)
endif()

# OG-361: IVideoDriver::draw2DRectangle(SColor, rect, clip) (vt+0xc8, CCommonGLDriver 0x2c47c9) and the driver's 2D
# state of Application::_Draw's overlays (retail_video_rect.h). retail_video_rect_test compares the corner colours,
# material and clip with original execution (tests/retail_video_rect_original.inc, port/build/reviews/OG-361/
# og361_oracle.py) and rasterises the rectangle and tinted quads.
target_sources(opengangstar_session PRIVATE retail_video_rect.cpp)
if(MSVC)
    set_source_files_properties(retail_video_rect.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_video_rect_test tests/retail_video_rect.cpp)
    target_link_libraries(retail_video_rect_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_video_rect_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_video_rect COMMAND retail_video_rect_test)
endif()

# OG-695: CHudManager's RetroEffect 0x32aa98 / 0x32abe8 (retail_retro_effect.h). retail_retro_effect_test replays original
# execution (tests/retail_retro_effect_original.inc, port/build/reviews/OG-695/arm/og695_oracle.py) and checks the
# additive quad's pixels; the _assets run loads the retail ./effect.tga.
target_sources(opengangstar_session PRIVATE retail_retro_effect.cpp)
if(MSVC)
    set_source_files_properties(retail_retro_effect.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict;/we4302;/we4311;/we4312")
endif()
if(BUILD_TESTING)
    add_executable(retail_retro_effect_test tests/retail_retro_effect.cpp)
    target_link_libraries(retail_retro_effect_test PRIVATE opengangstar_session)
    if(MSVC)
        target_compile_options(retail_retro_effect_test PRIVATE /fp:strict /we4302 /we4311 /we4312)
    endif()
    add_test(NAME retail_retro_effect COMMAND retail_retro_effect_test)
    if(DEFINED OPENGANGSTAR_RETAIL_ASSETS)
        add_test(NAME retail_retro_effect_assets
                 COMMAND retail_retro_effect_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endif()
endif()

# OG-445: gangstar-wch.exe under VK_LAYER_KHRONOS_validation (tests/vulkan_validation.cmake): the startup smoke and
# the opening smoke (its frames and the material proof) must log no validation error. Skipped when the layer is not
# installed; needs a Vulkan GPU and a desktop session, as the smokes do. A smoke's exit code is checked before the skip,
# so it still fails the test when the layer is missing.
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    foreach(mode smoke-test opening-smoke-test)
        add_test(NAME vulkan_validation_${mode} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/${mode}"
            "-DMODE=--${mode}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(vulkan_validation_${mode} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
    # OG-474, OG-476: Continue over the game data's save, and over a save that cannot be read to its end.
    foreach(start "continue" "continue-fallback empty" "continue-fallback truncated")
        string(REPLACE " " ";" start_words "${start}")
        list(POP_FRONT start_words start_option)
        string(REPLACE " " "_" start_name "${start}")
        string(REPLACE "-" "_" start_name "${start_name}")
        add_test(NAME retail_session_${start_name} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/${start_name}"
            "-DMODE=--${start_option}-smoke-test ${start_words}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(retail_session_${start_name} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
    # OG-481: a mission started from the pause menu's list. OG-478: the pause menu, and back to the game.
    foreach(smoke mission-start pause-resume)
        string(REPLACE "-" "_" smoke_name "${smoke}")
        add_test(NAME retail_session_${smoke_name} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/${smoke}-smoke-test"
            "-DMODE=--${smoke}-smoke-test"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(retail_session_${smoke_name} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
    # OG-664: the retail session's car entry, drive, radio stations, exit and quit to the main menu (AUDIO.md "OG-664"),
    # run the same way: the smoke's own checks decide the exit code.
    add_test(NAME retail_session_drive_radio COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/drive-radio-smoke-test"
        "-DMODE=--drive-radio-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_drive_radio PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-355: the same start, skipping script 17's cinematic by touch, then aiming, firing and leaving with the sniper rifle
    # and the camera (HUD.md "OG-355").
    add_test(NAME retail_session_skip_aim COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/skip-aim-smoke-test"
        "-DMODE=--skip-aim-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_skip_aim PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-702: Continue in the prison while two races wait in the city, the quit and Continue there, then the story's way out
    # and in (SCRIPT_VM.md "The owner of the scripts").
    add_test(NAME retail_session_prison COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/prison-smoke-test"
        "-DMODE=--prison-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_prison PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-748: a second session after the quit to the main menu.
    add_test(NAME retail_session_quit_to_menu COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/quit-to-menu-smoke-test"
        "-DMODE=--quit-to-menu-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_quit_to_menu PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-748: single mission scripts of the retail session, taken through their stages, and the failure cases
    # (MISSIONS.md "OG-748").
    foreach(check 1 17 33 18:death-in-scene 33:lost 33:arrest 33:arrest-refused 33:arrest-seated 33:crew
            74:timeout 18:traffic)
        string(REPLACE ":" "_" check_name "${check}")
        add_test(NAME retail_session_script_${check_name} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/script-${check_name}"
            "-DMODE=--session-script-smoke-test ${check}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(retail_session_script_${check_name} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
    # OG-648: a lost swapchain, surface and device in every presenting path, and the window's changes
    # (VULKAN_RECOVERY.md); then a mix of them under the validation layer.
    add_test(NAME vulkan_recovery_session COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_recovery/$<CONFIG>/session" "-DMODE=--opening-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_recovery.cmake")
    set_tests_properties(vulkan_recovery_session PROPERTIES RUN_SERIAL TRUE)
    add_test(NAME vulkan_recovery_validation_session COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/recovery-session" "-DMODE=--opening-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    # OG-752: every 25th frame's 2D layers are also compared with the CPU reference (HUD.md "The 2D layers on the
    # graphics device"), at the window's other sizes too; here and in the two tests below.
    set_tests_properties(vulkan_recovery_validation_session PROPERTIES
        ENVIRONMENT "OPENGANGSTAR_UI_COMPARE=25;OPENGANGSTAR_VULKAN_FAULTS=present:1:outOfDate,acquire:2:surfaceLost,present:3:deviceLost,present:4:suboptimal,acquire:20:outOfDate,window:30:640x360,window:40:minimize,window:44:restore,present:50:surfaceLost,acquire:60:deviceLost,submit:70:deviceLost,waitIdle:80:deviceLost,createSwapchain:81:outOfDate*2,createDevice:81:deviceLost,present:90:fullScreenLost,createSwapchain:91:outOfDate,window:95:854x480,createTargets:95:deviceLost,present:99:outOfDate,createSwapchain:100:outOfDate*2,acquire:104:timeout"
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-752: the renderer's test under the validation layer (it takes no arguments and ignores the script's).
    add_test(NAME session_ui_renderer_validation COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:session_ui_renderer_test>"
        "-DASSETS=none" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/session-ui-renderer" "-DMODE=--quick"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(session_ui_renderer_validation PROPERTIES SKIP_REGULAR_EXPRESSION "OG-(445|752) skip: ")
    # OG-677: the same start, played by the keyboard and then by pad states: skip, walk, fight, aim, pause and drive
    # (CONTROLS.md "Keyboard and gamepad").
    add_test(NAME retail_session_keys COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/session-keys-smoke-test"
        "-DMODE=--session-keys-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_keys PROPERTIES
        ENVIRONMENT "OPENGANGSTAR_UI_COMPARE=100"
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-705: the menus by keyboard and gamepad (CONTROLS.md "The menus by keyboard and gamepad").
    add_test(NAME menu_keys_session COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/menu-keys-smoke-test"
        "-DMODE=--menu-keys-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(menu_keys_session PROPERTIES
        ENVIRONMENT "OPENGANGSTAR_UI_COMPARE=150"
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-724: the window loses the focus, is minimised, locked and put to sleep in every state the run reaches, by messages
    # to the run's own window (STATE_MACHINE.md "Pause and resume").
    foreach(mode session prison)
        set(mode_options "--focus-pause-smoke-test")
        if(mode STREQUAL "prison")
            string(APPEND mode_options " --prison-smoke-test")
        endif()
        add_test(NAME focus_pause_${mode} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/focus-pause-smoke-test-${mode}"
            "-DMODE=${mode_options}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(focus_pause_${mode} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
    # OG-536: a car is shot until it burns, explodes and is gone, and drawn in every stage (STATE_MACHINE.md "A damaged car").
    add_test(NAME retail_session_car_damage COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/car-damage-smoke-test"
        "-DMODE=--car-damage-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_car_damage PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-581: one kill completes two achievements; their popups, the quit to the main menu and Continue (STATE_MACHINE.md "A
    # completed achievement").
    add_test(NAME retail_session_achievement COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/achievement-smoke-test"
        "-DMODE=--achievement-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_achievement PROPERTIES
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-664: the drive above, then the game closed while the player sits in the car (ApplicationWorld::quit's refresh).
    add_test(NAME retail_session_close_in_car COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/close-in-car"
        "-DMODE=--drive-radio-smoke-test"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
    set_tests_properties(retail_session_close_in_car PROPERTIES ENVIRONMENT "OPENGANGSTAR_OG664_CLOSE_IN_CAR=1"
        SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    # OG-647: a start over saved options that are not the defaults (SAVES.md "OG-647").
    foreach(mode session drive)
        set(saved_options_mode "--saved-options-smoke-test")
        if(mode STREQUAL "drive") # the drive above, on the options' slides
            string(APPEND saved_options_mode " --drive-radio-smoke-test")
        endif()
        add_test(NAME saved_options_${mode} COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
            "-DASSETS=${OPENGANGSTAR_RETAIL_ASSETS}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/vulkan_validation/$<CONFIG>/saved-options-${mode}"
            "-DMODE=${saved_options_mode}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/vulkan_validation.cmake")
        set_tests_properties(saved_options_${mode} PROPERTIES
            SKIP_REGULAR_EXPRESSION "OG-445 skip: " RUN_SERIAL TRUE)
    endforeach()
endif()

if(BUILD_TESTING)
    # OG-684: the error log and the error dialog's hook (README.md "When the game stops with an error").
    add_executable(error_report_test tests/error_report.cpp error_report.cpp)
    target_compile_features(error_report_test PRIVATE cxx_std_17)
    target_link_libraries(error_report_test PRIVATE opengangstar_physics user32)
    add_test(NAME error_report COMMAND error_report_test)
    add_test(NAME error_report_game COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:gangstar-wch>"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/error_report/$<CONFIG>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/error_report.cmake")
    # No failing check of a test program opens a dialog.
    get_property(all_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target ${all_targets})
        get_target_property(type ${target} TYPE)
        if(type STREQUAL "EXECUTABLE" AND NOT target STREQUAL "gangstar-wch")
            target_sources(${target} PRIVATE tests/quiet_crt.cpp)
            target_compile_features(${target} PRIVATE cxx_std_17)
        endif()
    endforeach()
endif()

# OG-746: the parts of these tests that read the supplied game data. Without this run they only check their own fixtures.
if(BUILD_TESTING AND DEFINED OPENGANGSTAR_RETAIL_ASSETS)
    foreach(test animation_library retail_actor_animation retail_actor_bounds retail_actor_floor retail_actor_graph
                 retail_actor_material retail_actor_pose retail_actor_resource retail_actor_shadow retail_actor_target
                 retail_animation retail_animation_pose retail_deformation retail_height retail_height_from retail_jump_surface
                 retail_metatypes retail_morph retail_random_position retail_scene retail_skin_bounds retail_skin_catalog
                 retail_skinning retail_weapon)
        add_test(NAME ${test}_assets COMMAND ${test}_test "${OPENGANGSTAR_RETAIL_ASSETS}")
    endforeach()
    foreach(test retail_actor_animation_host retail_actor_deformation retail_actor_finalizer retail_actor_physics
                 retail_actor_scene retail_car_factory retail_steering retail_timeline)
        add_test(NAME ${test}_assets COMMAND ${test}_test --assets "${OPENGANGSTAR_RETAIL_ASSETS}")
    endforeach()
    # The whole inventory: every resource of the game decodes, and the missing textures are the known ones (MISSING_ASSETS.md).
    add_test(NAME retail_asset_audit COMMAND retail_asset_audit "${OPENGANGSTAR_RETAIL_ASSETS}")
    add_test(NAME retail_deformation_morph_assets COMMAND retail_deformation_test --current-retail "${OPENGANGSTAR_RETAIL_ASSETS}")
endif()
