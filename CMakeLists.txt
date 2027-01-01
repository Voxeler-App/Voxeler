cmake_minimum_required(VERSION 3.24)
set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0 CACHE STRING "The oldest macOS it runs on")
project(Voxeler VERSION 0.1.1 LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(VOXELER_DESKTOP "Build the windowed desktop app" ON)
option(VOXELER_GODOT "Build the plugin for Godot" OFF)
option(VOXELER_SANITIZE "Build with address and undefined-behavior sanitizers" OFF)

include(FetchContent)
FetchContent_Declare(doctest GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG 1da23a3e8119ec5cce4f9388e91b065e20bf06f5 SOURCE_SUBDIR unused)
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7 SOURCE_SUBDIR unused)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG 144727fad6ded3055d388dadc4072c9c25ee1891 SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(doctest stb imgui)

add_library(voxeler_options INTERFACE)
if(MSVC)
  target_compile_options(voxeler_options INTERFACE /W4 /utf-8)
else()
  target_compile_options(voxeler_options INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
  if(VOXELER_SANITIZE)
    target_compile_options(voxeler_options INTERFACE -fsanitize=address,undefined -fno-sanitize-recover=all -g)
    target_link_options(voxeler_options INTERFACE -fsanitize=address,undefined)
  endif()
endif()

# Documents and .vxlr files, for other programs too.
file(GLOB format_sources CONFIGURE_DEPENDS src/format/*.cpp)
add_library(voxeler_format STATIC ${format_sources})
target_include_directories(voxeler_format PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(voxeler_format PUBLIC Threads::Threads PRIVATE voxeler_options)

file(GLOB core_sources CONFIGURE_DEPENDS src/core/*.cpp)
add_library(voxeler_core STATIC ${core_sources})
target_link_libraries(voxeler_core PUBLIC voxeler_format PRIVATE voxeler_options)

# What plugins for game engines call.
add_library(voxeler_plugin STATIC src/plugin/voxeler.cpp)
target_link_libraries(voxeler_plugin PUBLIC voxeler_core PRIVATE voxeler_options)

add_library(voxeler_gpu STATIC src/gpu/gpu.cpp)
target_link_libraries(voxeler_gpu PUBLIC voxeler_core PRIVATE voxeler_options)
if(APPLE)
  target_sources(voxeler_gpu PRIVATE src/gpu/metal/metal_device.mm)
  set_source_files_properties(src/gpu/metal/metal_device.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_compile_definitions(voxeler_gpu PRIVATE VOXELER_METAL)
  target_link_libraries(voxeler_gpu PUBLIC "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics" "-framework Foundation")
else()
  FetchContent_Declare(vulkan_headers GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG ca4ece43971296ea761ab4d80425b2bdc142db71 SOURCE_SUBDIR unused)
  FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG 14a0f437cd0991f7615044b0664d2fc297e95363 SOURCE_SUBDIR unused)
  FetchContent_MakeAvailable(vulkan_headers volk)
  target_sources(voxeler_gpu PRIVATE src/gpu/vulkan/vulkan_device.cpp ${volk_SOURCE_DIR}/volk.c)
  target_include_directories(voxeler_gpu SYSTEM PRIVATE ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include)
  set_source_files_properties(${volk_SOURCE_DIR}/volk.c PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>")
  target_link_libraries(voxeler_gpu PRIVATE ${CMAKE_DL_LIBS})
  if(WIN32)
    target_sources(voxeler_gpu PRIVATE src/gpu/direct3d/direct3d_device.cpp)
    target_link_libraries(voxeler_gpu PRIVATE d3d11)
  endif()
endif()

foreach(file src/render/scripts/cycles.py src/render/scripts/luxcore.py src/render/scripts/mitsuba.py src/render/scripts/voxeler_scene.py tools/fetch_renderers.sh
    packaging/renderers.txt packaging/renderers_linux.txt packaging/renderers_windows.txt)
  get_filename_component(name ${file} NAME)
  string(REPLACE "." "_" identifier ${name})
  set(header ${CMAKE_BINARY_DIR}/embedded/generated/${identifier}.hpp)
  add_custom_command(OUTPUT ${header} COMMAND ${CMAKE_COMMAND} -DFROM=${CMAKE_SOURCE_DIR}/${file} -DTO=${header} -DNAME=${identifier}
    -P ${CMAKE_SOURCE_DIR}/cmake/embed.cmake DEPENDS ${file} cmake/embed.cmake VERBATIM)
  list(APPEND embedded ${header})
endforeach()
add_library(voxeler_render STATIC ${embedded} src/render/atmosphere.cpp src/render/camera.cpp src/render/lighting.cpp src/render/offline.cpp src/render/renderer.cpp src/render/renderer_parts.cpp src/render/image_io.cpp src/render/stb.cpp src/render/work_cost.cpp)
target_include_directories(voxeler_render PRIVATE shaders ${CMAKE_BINARY_DIR}/embedded)
target_include_directories(voxeler_render SYSTEM PRIVATE ${stb_SOURCE_DIR})
set_source_files_properties(src/render/stb.cpp PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")
target_link_libraries(voxeler_render PUBLIC voxeler_gpu PRIVATE voxeler_options)

add_library(voxeler_editor STATIC src/app/brushwork.cpp src/app/editor.cpp src/app/voxel_selection.cpp)
target_link_libraries(voxeler_editor PUBLIC voxeler_render PRIVATE voxeler_options)

add_library(imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp src/app/ui_names.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
# Lets scripted runs find widgets by label. See src/app/ui_names.cpp.
target_compile_definitions(imgui PUBLIC IMGUI_ENABLE_TEST_ENGINE)

add_library(voxeler_app STATIC src/app/app.cpp src/app/assistant_dialog.cpp src/app/backup.cpp src/app/files.cpp src/app/game_window.cpp src/app/live_render.cpp src/app/navigation.cpp src/app/program_run.cpp src/app/renderer_download.cpp src/app/renderer_store.cpp src/app/panels.cpp src/app/script_panel.cpp src/app/stamp_panel.cpp src/app/color_panel.cpp
  src/app/object_list.cpp src/app/objects_panel.cpp src/app/properties_panel.cpp src/app/render_page.cpp src/app/shortcuts.cpp src/app/shown_scene.cpp src/app/icons.cpp src/app/image_export.cpp src/app/keys_dialog.cpp src/app/widgets.cpp src/app/windows_fetch.cpp src/app/workspace.cpp src/app/ui_backend.cpp)
target_include_directories(voxeler_app PRIVATE shaders)
target_link_libraries(voxeler_app PUBLIC voxeler_editor imgui PRIVATE voxeler_options)

add_library(voxeler_program STATIC $<IF:$<BOOL:${WIN32}>,src/platform/program_windows.cpp,src/platform/program_posix.cpp>)
target_link_libraries(voxeler_program PUBLIC voxeler_core PRIVATE voxeler_options)

FetchContent_Declare(minih264 GIT_REPOSITORY https://github.com/lieff/minih264.git
  GIT_TAG 5d2b0058143ae225a7eb9664bba1f7324ab4a098 SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(minih264)
add_library(voxeler_h264 STATIC src/platform/minih264.c)
target_include_directories(voxeler_h264 SYSTEM PUBLIC ${minih264_SOURCE_DIR})
target_compile_definitions(voxeler_h264 PUBLIC H264E_SVC_API=0 H264E_MAX_THREADS=0)
target_compile_options(voxeler_h264 PRIVATE $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w;-fwrapv>)

set(video_sources src/platform/partial_file.cpp src/platform/video.cpp)
if(APPLE)
  add_library(voxeler_video STATIC ${video_sources} src/platform/video_apple.mm)
  set_source_files_properties(src/platform/video_apple.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(voxeler_video PRIVATE "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework Foundation")
else()
  add_library(voxeler_video STATIC ${video_sources} src/platform/video_software.cpp)
  target_link_libraries(voxeler_video PRIVATE voxeler_h264)
endif()
target_link_libraries(voxeler_video PUBLIC voxeler_core PRIVATE voxeler_options)

if(VOXELER_DESKTOP)
  set(GLFW_BUILD_DOCS OFF)
  set(GLFW_BUILD_TESTS OFF)
  set(GLFW_BUILD_EXAMPLES OFF)
  set(GLFW_INSTALL OFF)
  FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG d9d6f0f1f967807ffade6598ea9a631ebaf37a56)
  FetchContent_MakeAvailable(glfw)
  set_target_properties(glfw PROPERTIES SYSTEM ON)
  add_executable(voxeler WIN32 MACOSX_BUNDLE src/platform/glfw/main.cpp)
  target_link_libraries(voxeler PRIVATE voxeler_app voxeler_program voxeler_video glfw voxeler_options)
  if(APPLE)
    target_sources(voxeler PRIVATE src/platform/glfw/surface_mac.mm src/platform/glfw/dialogs_mac.mm src/platform/glfw/trackpad_mac.mm)
    set_source_files_properties(src/platform/glfw/surface_mac.mm src/platform/glfw/dialogs_mac.mm src/platform/glfw/trackpad_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(voxeler PRIVATE "-framework Cocoa" "-framework QuartzCore" "-framework UniformTypeIdentifiers")
    set_target_properties(voxeler PROPERTIES OUTPUT_NAME Voxeler MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/Info.plist.in)
    target_sources(voxeler PRIVATE packaging/icon/Voxeler.icns)
    set_source_files_properties(packaging/icon/Voxeler.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    # The app downloads the other renderers when they are wanted. The offline release has them inside.
    foreach(part python cycles luxcore mitsuba)
      set(files ${CMAKE_BINARY_DIR}/renderers/${part}/files.txt)
      add_custom_command(OUTPUT ${files} DEPENDS tools/fetch_renderers.sh packaging/renderers.txt ${python_part}
        COMMAND ${CMAKE_SOURCE_DIR}/tools/fetch_renderers.sh ${CMAKE_SOURCE_DIR}/packaging/renderers.txt ${part} ${CMAKE_BINARY_DIR}/renderers/${part}
        COMMENT "Downloading ${part}" VERBATIM)
      list(APPEND part_files ${files})
      if(part STREQUAL "python")
        set(python_part ${files})
      endif()
    endforeach()
    add_custom_target(release COMMAND ${CMAKE_SOURCE_DIR}/tools/release_mac.sh $<TARGET_BUNDLE_DIR:voxeler> ${CMAKE_BINARY_DIR}/release/Voxeler.dmg DEPENDS voxeler VERBATIM)
    add_custom_target(release_offline COMMAND ${CMAKE_SOURCE_DIR}/tools/release_mac.sh $<TARGET_BUNDLE_DIR:voxeler> ${CMAKE_BINARY_DIR}/release/Voxeler-offline.dmg
      ${CMAKE_BINARY_DIR}/renderers DEPENDS voxeler ${part_files} VERBATIM)
  else()
    target_sources(voxeler PRIVATE src/platform/glfw/surface_vulkan.cpp src/platform/glfw/trackpad_missing.cpp)
    target_include_directories(voxeler SYSTEM PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
    if(WIN32)
      target_sources(voxeler PRIVATE src/platform/glfw/dialogs_windows.cpp src/platform/glfw/surface_windows.cpp packaging/icon/voxeler.rc)
      set_source_files_properties(packaging/icon/voxeler.rc PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/packaging/icon OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/packaging/icon/voxeler.ico)
      target_link_libraries(voxeler PRIVATE ole32 uuid)
      if(MSVC)
        target_link_options(voxeler PRIVATE /ENTRY:mainCRTStartup)
      endif()
    else()
      set(header ${CMAKE_BINARY_DIR}/embedded/generated/window_icon.hpp)
      add_custom_command(OUTPUT ${header} COMMAND ${CMAKE_COMMAND} -DFROM=${CMAKE_SOURCE_DIR}/packaging/icon/voxeler-64.rgba -DTO=${header} -DNAME=window_icon
        -P ${CMAKE_SOURCE_DIR}/cmake/embed_pixels.cmake DEPENDS packaging/icon/voxeler-64.rgba cmake/embed_pixels.cmake VERBATIM)
      target_sources(voxeler PRIVATE src/platform/glfw/dialogs_linux.cpp ${header})
      target_include_directories(voxeler PRIVATE ${CMAKE_BINARY_DIR}/embedded)
    endif()
  endif()
endif()

add_executable(voxeler_replay src/platform/headless/replay.cpp)
target_link_libraries(voxeler_replay PRIVATE voxeler_app voxeler_program voxeler_video voxeler_options)

add_executable(voxeler_shot tools/shot.cpp)
target_link_libraries(voxeler_shot PRIVATE voxeler_render voxeler_options)

add_library(voxeler_mcp_server STATIC src/mcp/background.cpp src/mcp/exports.cpp src/mcp/folders.cpp src/mcp/framing.cpp src/mcp/json.cpp src/mcp/materials.cpp src/mcp/photographer.cpp src/mcp/picture_export.cpp src/mcp/scene_facts.cpp src/mcp/scene_file.cpp
  src/mcp/schema.cpp src/mcp/server.cpp src/mcp/tools.cpp src/mcp/turntable.cpp src/mcp/workshop.cpp)
target_compile_definitions(voxeler_mcp_server PRIVATE VOXELER_VERSION="${PROJECT_VERSION}")
target_link_libraries(voxeler_mcp_server PUBLIC voxeler_editor PRIVATE voxeler_video voxeler_options)
add_executable(voxeler_mcp src/mcp/main.cpp)
target_link_libraries(voxeler_mcp PRIVATE voxeler_mcp_server voxeler_options)
if(MINGW)
  target_link_options(voxeler_mcp PRIVATE -municode)
endif()
if(VOXELER_DESKTOP AND APPLE)
  # Goes along with the app, which tells assistants where it is.
  add_custom_command(TARGET voxeler_mcp POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:voxeler>/MacOS
    COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_BUNDLE_CONTENT_DIR:voxeler>/MacOS/voxeler_mcp
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:voxeler_mcp> $<TARGET_BUNDLE_CONTENT_DIR:voxeler>/MacOS/voxeler_mcp VERBATIM)
  add_dependencies(voxeler voxeler_mcp)
endif()

if(VOXELER_GODOT)
  add_subdirectory(plugins/godot)
endif()

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_include_directories(core_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(core_tests PRIVATE voxeler_core voxeler_options)
add_test(NAME core COMMAND core_tests)

add_executable(format_tests tests/format_tests.cpp)
target_include_directories(format_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(format_tests PRIVATE voxeler_format voxeler_options)
add_test(NAME format COMMAND format_tests)

add_executable(game_tests tests/game_tests.cpp)
target_link_libraries(game_tests PRIVATE voxeler_core voxeler_options)
target_include_directories(game_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME game COMMAND game_tests)

add_executable(plugin_tests tests/plugin_tests.c tests/plugin_scene.cpp)
target_link_libraries(plugin_tests PRIVATE voxeler_plugin voxeler_options)
add_test(NAME plugin COMMAND plugin_tests)
if(VOXELER_GODOT)
  find_program(GODOT NAMES godot Godot PATHS /Applications/Godot.app/Contents/MacOS)
  if(GODOT)
    add_test(NAME godot COMMAND ${CMAKE_COMMAND} -DGODOT=${GODOT} -DADDONS=${CMAKE_BINARY_DIR}/godot/addons -DSCENE_WRITER=$<TARGET_FILE:plugin_tests>
      -DFOLDER=${CMAKE_BINARY_DIR}/godot/test -P ${CMAKE_SOURCE_DIR}/plugins/godot/test/run.cmake)
  endif()
endif()

add_executable(import_tests tests/import_tests.cpp)
target_link_libraries(import_tests PRIVATE voxeler_core voxeler_options)
target_include_directories(import_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME import COMMAND import_tests)

if(UNIX)
  add_executable(program_tests tests/program_tests.cpp)
  target_link_libraries(program_tests PRIVATE voxeler_program voxeler_core voxeler_options)
  target_compile_definitions(program_tests PRIVATE FETCH_SCRIPT="${CMAKE_SOURCE_DIR}/tools/fetch_renderers.sh")
  target_include_directories(program_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
  add_test(NAME program COMMAND program_tests)
endif()

# The download of Windows, tested on all systems.
add_executable(fetch_tests tests/fetch_tests.cpp)
target_link_libraries(fetch_tests PRIVATE voxeler_app voxeler_program voxeler_options)
target_compile_definitions(fetch_tests PRIVATE FETCH_SCRIPT="${CMAKE_SOURCE_DIR}/tools/fetch_renderers.sh")
target_include_directories(fetch_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME fetch COMMAND fetch_tests)

add_executable(video_tests tests/video_tests.cpp)
target_link_libraries(video_tests PRIVATE voxeler_video voxeler_core voxeler_options)
target_compile_definitions(video_tests PRIVATE VIDEO_TEST_FOLDER="voxeler video tests")
target_include_directories(video_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME video COMMAND video_tests)
# The encoder of the other systems, tested on all of them.
add_executable(video_software_tests tests/video_tests.cpp ${video_sources} src/platform/video_software.cpp)
target_link_libraries(video_software_tests PRIVATE voxeler_h264 voxeler_core voxeler_options)
target_compile_definitions(video_software_tests PRIVATE VIDEO_TEST_FOLDER="voxeler software video tests")
target_include_directories(video_software_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME video_software COMMAND video_software_tests)

add_executable(vox_fuzz tests/vox_fuzz.cpp)
target_link_libraries(vox_fuzz PRIVATE voxeler_core voxeler_options)
foreach(seed RANGE 1 6)
  add_test(NAME vox_fuzz_${seed} COMMAND vox_fuzz vox 4000 ${seed})
  add_test(NAME vxlr_fuzz_${seed} COMMAND vox_fuzz vxlr 4000 ${seed})
endforeach()

add_executable(vox_check tests/vox_check.cpp)
target_link_libraries(vox_check PRIVATE voxeler_core voxeler_options)

add_executable(render_tests tests/render_tests.cpp)
target_include_directories(render_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest ${stb_SOURCE_DIR})
target_link_libraries(render_tests PRIVATE voxeler_render voxeler_options)
add_test(NAME render COMMAND render_tests)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(window_tests tests/window_tests.cpp)
  target_include_directories(window_tests PRIVATE shaders)
  target_include_directories(window_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include)
  target_link_libraries(window_tests PRIVATE voxeler_gpu voxeler_options)
  add_test(NAME window COMMAND window_tests)
endif()

add_executable(image_diff tests/image_diff.cpp)
target_include_directories(image_diff SYSTEM PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(image_diff PRIVATE voxeler_render voxeler_options)

add_test(NAME layering COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tests/layering.cmake)

add_executable(editor_tests tests/editor_tests.cpp)
target_include_directories(editor_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(editor_tests PRIVATE voxeler_editor voxeler_options)
add_test(NAME editor COMMAND editor_tests)

add_executable(mcp_tests tests/mcp_tests.cpp)
target_include_directories(mcp_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(mcp_tests PRIVATE voxeler_mcp_server voxeler_options)
add_test(NAME mcp COMMAND mcp_tests)

if(UNIX)
  add_executable(mcp_run_tests tests/mcp_run_tests.cpp)
  target_link_libraries(mcp_run_tests PRIVATE voxeler_mcp_server voxeler_options)
  target_compile_definitions(mcp_run_tests PRIVATE MCP_PROGRAM="$<TARGET_FILE:voxeler_mcp>")
  target_include_directories(mcp_run_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
  add_dependencies(mcp_run_tests voxeler_mcp)
  add_test(NAME mcp_run COMMAND mcp_run_tests)
endif()

add_executable(mcp_fuzz tests/mcp_fuzz.cpp)
target_link_libraries(mcp_fuzz PRIVATE voxeler_mcp_server voxeler_options)
foreach(seed RANGE 1 4)
  add_test(NAME mcp_fuzz_${seed} COMMAND mcp_fuzz 4000 ${seed})
endforeach()

file(GLOB ui_scripts CONFIGURE_DEPENDS tests/ui/*.txt)
if(NOT APPLE AND NOT (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"))
  # There are no other renderers for it yet.
  list(FILTER ui_scripts EXCLUDE REGEX "other_renderers")
endif()
foreach(script ${ui_scripts})
  get_filename_component(name ${script} NAME_WE)
  add_test(NAME ui_${name} COMMAND ${CMAKE_COMMAND} -DREPLAY=$<TARGET_FILE:voxeler_replay> -DSCRIPT=${script}
    -DFOLDER=${CMAKE_BINARY_DIR}/ui/${name} -P ${CMAKE_SOURCE_DIR}/tests/ui.cmake)
endforeach()

find_program(GLSLANG glslangValidator)
find_program(SPIRV_CROSS spirv-cross)
if(GLSLANG AND SPIRV_CROSS)
  add_test(NAME shaders_current COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_SOURCE_DIR} -DWORK=${CMAKE_BINARY_DIR} -P ${CMAKE_SOURCE_DIR}/tests/shaders_current.cmake)
endif()
