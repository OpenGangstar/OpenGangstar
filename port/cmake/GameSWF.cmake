# Use the single-threaded GameSWF core with our own Windows renderer integration.
FetchContent_Declare(gameswf
    URL https://codeload.github.com/killerdevildog/gameswf/tar.gz/6385d75c9c02c0e4059ce8629854406c3fa9063d
    URL_HASH SHA256=432aad386dde5bec0a7169994ba1ed31980b4531f7ba8a5bfd2dd6a6435e91b3
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR opengangstar-unused
)
FetchContent_MakeAvailable(gameswf)

# The patches below edit the fetched sources in place. When the patch set
# changes, an existing build directory still holds text patched by the previous
# set, so the new "before" strings no longer match. Re-extract the pristine
# archive whenever the recorded patch-set hash differs, then touch every file so
# incremental builds recompile against the restored sources.
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" gameswf_patch_hash_core)
file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/gameswf/gameloft_extensions.cmake" gameswf_patch_hash_ext)
set(gameswf_patch_hash "${gameswf_patch_hash_core}-${gameswf_patch_hash_ext}")
set(gameswf_patch_stamp "${gameswf_SOURCE_DIR}/.opengangstar-patch-set")
set(gameswf_applied_hash "")
if(EXISTS "${gameswf_patch_stamp}")
    file(READ "${gameswf_patch_stamp}" gameswf_applied_hash)
endif()
if(NOT gameswf_applied_hash STREQUAL gameswf_patch_hash)
    set(gameswf_archive "${FETCHCONTENT_BASE_DIR}/gameswf-subbuild/gameswf-populate-prefix/src/archive.tar")
    if(NOT EXISTS "${gameswf_archive}")
        message(FATAL_ERROR "GameSWF patch set changed but the pristine archive ${gameswf_archive} is missing. Delete the build directory and configure again.")
    endif()
    message(STATUS "GameSWF patch set changed; restoring pristine sources from ${gameswf_archive}")
    set(gameswf_restore "${CMAKE_CURRENT_BINARY_DIR}/gameswf-restore")
    file(REMOVE_RECURSE "${gameswf_restore}")
    file(ARCHIVE_EXTRACT INPUT "${gameswf_archive}" DESTINATION "${gameswf_restore}")
    file(GLOB gameswf_restore_top LIST_DIRECTORIES true "${gameswf_restore}/*")
    list(LENGTH gameswf_restore_top gameswf_restore_count)
    if(NOT gameswf_restore_count EQUAL 1)
        message(FATAL_ERROR "Unexpected GameSWF archive layout in ${gameswf_archive}.")
    endif()
    file(REMOVE_RECURSE "${gameswf_SOURCE_DIR}")
    file(COPY "${gameswf_restore_top}/" DESTINATION "${gameswf_SOURCE_DIR}")
    file(REMOVE_RECURSE "${gameswf_restore}")
    file(GLOB_RECURSE gameswf_restored_files "${gameswf_SOURCE_DIR}/*")
    file(TOUCH ${gameswf_restored_files})
endif()

function(patch_gameswf path before after)
    file(READ "${path}" contents)
    string(FIND "${contents}" "${after}" patched)
    if(patched EQUAL -1)
        string(FIND "${contents}" "${before}" original)
        if(original EQUAL -1)
            message(FATAL_ERROR "GameSWF compatibility patch did not match ${path}")
        endif()
        string(REPLACE "${before}" "${after}" contents "${contents}")
        file(WRITE "${path}" "${contents}")
    endif()
endfunction()

# Borrowed memory files must read through membuf's const accessor. The mutable
# accessor correctly asserts when the backing buffer is read-only.
patch_gameswf("${gameswf_SOURCE_DIR}/base/tu_file.cpp"
    [=[unsigned char*	get_cursor() { return ((unsigned char*) m_.data()) + m_position; }]=]
    [=[unsigned char*	get_cursor() { return ((unsigned char*) m_.data()) + m_position; }
	const unsigned char* get_cursor() const { return ((const unsigned char*) m_.data()) + m_position; }]=])
patch_gameswf("${gameswf_SOURCE_DIR}/base/tu_file.cpp"
    [=[memcpy(dst, buf->get_cursor(), bytes_to_read);]=]
    [=[memcpy(dst, static_cast<const filebuf*>(buf)->get_cursor(), bytes_to_read);]=])

if(MSVC)
    patch_gameswf("${gameswf_SOURCE_DIR}/base/tu_math.h"
        [=[#include <math.h>]=]
        [=[#include <math.h>
#include <cmath>]=])
    patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_player.cpp"
        [=["__DATE__" "__TIME__]=]
        [=[" __DATE__ " " __TIME__]=])

    # MSVC x64 does not support inline assembly. Keep debug assertions active.
    patch_gameswf("${gameswf_SOURCE_DIR}/base/utility.h"
        [=[__asm { int 3 }]=]
        [=[__debugbreak();]=])
    patch_gameswf("${gameswf_SOURCE_DIR}/base/utility.cpp"
        [=[__asm { int 3 }]=]
        [=[__debugbreak();]=])
endif()

# The game uses exported JPEG tags as placeholders for external textures.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_impl.cpp"
    [=[IF_VERBOSE_PARSE(log_msg("  define_bits_jpeg3_loader: charid = %d pos = 0x%x\n", character_id, in->get_position()));]=]
    [=[IF_VERBOSE_PARSE(log_msg("  define_bits_jpeg3_loader: charid = %d pos = 0x%x\n", character_id, in->get_position()));

        extern bitmap_info* load_opengangstar_bitmap(Uint16 id);
        if (bitmap_info* external = load_opengangstar_bitmap(character_id)) {
            m->add_bitmap_character(character_id, new bitmap_character(m, external));
            return;
        }]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_impl.cpp"
    [=[else if (sound_sample* ch = m->get_sound_sample(id))]=]
    [=[else if (bitmap_character_def* bitmap = m->get_bitmap_character(id))
            {
                m->export_resource(resource_name, bitmap);
            }
            else if (sound_sample* ch = m->get_sound_sample(id))]=])

# Register the retail device font before the SWF initializes its text fields.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_movie_def.cpp"
    [=[{
	}

	movie_def_impl::~movie_def_impl()]=]
    [=[{
        extern font* load_opengangstar_font(gameswf::player* player);
        if (font* external = load_opengangstar_font(player)) {
            add_font(-1, external);
        }
	}

	movie_def_impl::~movie_def_impl()]=])

# OG-385: a player built after the last one was destroyed. ~player (s_player_count 0) runs
# clear_standard_method_map, which deletes the builtin method maps without clearing the pointers, so the next
# player's standard_method_map_init (new_standard_method_map) adds into a freed map (SIGSEGV in a second
# MenuRuntime construction); and clears_tag_loaders empties the tag loader table while
# ensure_loaders_registered's s_registered stays true, so the next load would find no tag loader.
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_player.cpp"
    [=[				delete s_standard_method_map[i];]=]
    [=[				delete s_standard_method_map[i];
				s_standard_method_map[i] = NULL;]=])
patch_gameswf("${gameswf_SOURCE_DIR}/gameswf/gameswf_impl.cpp"
    [=[if (s_registered == false)]=]
    [=[if (s_registered == false || get_tag_loader(0, NULL) == false)]=])
# Gameloft GameSWF extensions missing from the fork (OG-131, GAMESWF.md).
include("${CMAKE_CURRENT_LIST_DIR}/gameswf/gameloft_extensions.cmake")
file(WRITE "${gameswf_patch_stamp}" "${gameswf_patch_hash}")

# USE_DL_MALLOC is unset. GameSWF maps allocation to the Windows C runtime.
set(gameswf_sources
    base/configvars.cpp
    base/container.cpp
    base/ear_clip_triangulate_float.cpp
    base/ear_clip_triangulate_sint16.cpp
    base/file_util.cpp
    base/image.cpp
    base/image_filters.cpp
    base/jpeg.cpp
    base/logger.cpp
    base/membuf.cpp
    base/png_helper.cpp
    base/postscript.cpp
    base/triangulate_float.cpp
    base/triangulate_sint32.cpp
    base/tu_file.cpp
    base/tu_gc_singlethreaded_marksweep.cpp
    base/tu_loadlib.cpp
    base/tu_random.cpp
    base/tu_timer.cpp
    base/tu_types.cpp
    base/utf8.cpp
    base/utility.cpp
    base/zlib_adapter.cpp
    gameswf/gameswf_abc.cpp
    gameswf/gameswf_action.cpp
    gameswf/gameswf_as_sprite.cpp
    gameswf/gameswf_avm2.cpp
    gameswf/gameswf_button.cpp
    gameswf/gameswf_canvas.cpp
    gameswf/gameswf_character.cpp
    gameswf/gameswf_disasm.cpp
    gameswf/gameswf_dlist.cpp
    gameswf/gameswf_environment.cpp
    gameswf/gameswf_filters.cpp
    gameswf/gameswf_font.cpp
    gameswf/gameswf_fontlib.cpp
    gameswf/gameswf_freetype.cpp
    gameswf/gameswf_function.cpp
    gameswf/gameswf_impl.cpp
    gameswf/gameswf_listener.cpp
    gameswf/gameswf_log.cpp
    gameswf/gameswf_morph2.cpp
    gameswf/gameswf_movie_def.cpp
    gameswf/gameswf_mutex.cpp
    gameswf/gameswf_object.cpp
    gameswf/gameswf_parser.cpp
    gameswf/gameswf_player.cpp
    gameswf/gameswf_render.cpp
    gameswf/gameswf_root.cpp
    gameswf/gameswf_shape.cpp
    gameswf/gameswf_sound.cpp
    gameswf/gameswf_sprite.cpp
    gameswf/gameswf_sprite_def.cpp
    gameswf/gameswf_stream.cpp
    gameswf/gameswf_styles.cpp
    gameswf/gameswf_tesselate.cpp
    gameswf/gameswf_text.cpp
    gameswf/gameswf_tools.cpp
    gameswf/gameswf_types.cpp
    gameswf/gameswf_value.cpp
    gameswf/gameswf_video_impl.cpp
    gameswf/gameswf_as_classes/as_array.cpp
    gameswf/gameswf_as_classes/as_boolean.cpp
    gameswf/gameswf_as_classes/as_broadcaster.cpp
    gameswf/gameswf_as_classes/as_class.cpp
    gameswf/gameswf_as_classes/as_color.cpp
    gameswf/gameswf_as_classes/as_color_transform.cpp
    gameswf/gameswf_as_classes/as_date.cpp
    gameswf/gameswf_as_classes/as_event.cpp
    gameswf/gameswf_as_classes/as_flash.cpp
    gameswf/gameswf_as_classes/as_geom.cpp
    gameswf/gameswf_as_classes/as_global.cpp
    gameswf/gameswf_as_classes/as_key.cpp
    gameswf/gameswf_as_classes/as_loadvars.cpp
    gameswf/gameswf_as_classes/as_math.cpp
    gameswf/gameswf_as_classes/as_matrix.cpp
    gameswf/gameswf_as_classes/as_mcloader.cpp
    gameswf/gameswf_as_classes/as_mouse.cpp
    gameswf/gameswf_as_classes/as_mouse_event.cpp
    gameswf/gameswf_as_classes/as_netconnection.cpp
    gameswf/gameswf_as_classes/as_netstream.cpp
    gameswf/gameswf_as_classes/as_number.cpp
    gameswf/gameswf_as_classes/as_point.cpp
    gameswf/gameswf_as_classes/as_selection.cpp
    gameswf/gameswf_as_classes/as_sharedobject.cpp
    gameswf/gameswf_as_classes/as_sound.cpp
    gameswf/gameswf_as_classes/as_string.cpp
    gameswf/gameswf_as_classes/as_textformat.cpp
    gameswf/gameswf_as_classes/as_transform.cpp
    gameswf/gameswf_as_classes/as_xml.cpp
    gameswf/gameswf_as_classes/as_xmlsocket.cpp
)
list(TRANSFORM gameswf_sources PREPEND "${gameswf_SOURCE_DIR}/")
add_library(gameswf_core STATIC ${gameswf_sources} "${CMAKE_CURRENT_SOURCE_DIR}/gameswf_ext.cpp")
target_include_directories(gameswf_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(gameswf_core PUBLIC cxx_std_17)
target_compile_definitions(gameswf_core
    PUBLIC TU_CONFIG_LINK_STATIC=1 TU_USE_SDL=0 TU_CONFIG_LINK_TO_THREAD=0
        TU_CONFIG_LINK_TO_JPEGLIB=0 TU_CONFIG_LINK_TO_LIBPNG=0 TU_ENABLE_NETWORK=0
    PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX
)
target_include_directories(gameswf_core SYSTEM PUBLIC "${gameswf_SOURCE_DIR}")
target_link_libraries(gameswf_core PRIVATE ZLIB::ZLIBSTATIC winmm ws2_32)
