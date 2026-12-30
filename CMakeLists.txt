cmake_minimum_required(VERSION 3.24)
set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0 CACHE STRING "The oldest macOS it runs on")
project(Voxeler VERSION 0.1.0 LANGUAGES C CXX)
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
  target_compile_options(voxeler_options INTERFACE /W4 /WX /utf-8)
else()
  target_compile_options(voxeler_options INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
  if(VOXELER_SANITIZE)
    target_compile_options(voxeler_options INTERFACE -fsanitize=address,undefined -fno-sanitize-recover=all -g)
    target_link_options(voxeler_options INTERFACE -fsanitize=address,undefined)
  endif()
endif()

file(GLOB core_sources CONFIGURE_DEPENDS src/core/*.cpp)
add_library(voxeler_core STATIC ${core_sources})
target_include_directories(voxeler_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(voxeler_core PUBLIC Threads::Threads PRIVATE voxeler_options)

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
endif()

foreach(script cycles luxcore mitsuba voxeler_scene)
  set(header ${CMAKE_BINARY_DIR}/embedded/generated/${script}.hpp)
  add_custom_command(OUTPUT ${header} COMMAND ${CMAKE_COMMAND} -DFROM=${CMAKE_SOURCE_DIR}/src/render/scripts/${script}.py -DTO=${header} -DNAME=${script}_py
    -P ${CMAKE_SOURCE_DIR}/cmake/embed.cmake DEPENDS src/render/scripts/${script}.py cmake/embed.cmake VERBATIM)
  list(APPEND script_headers ${header})
endforeach()
add_library(voxeler_render STATIC ${script_headers} src/render/atmosphere.cpp src/render/camera.cpp src/render/lighting.cpp src/render/offline.cpp src/render/renderer.cpp src/render/image_io.cpp src/render/stb.cpp)
target_include_directories(voxeler_render PRIVATE shaders ${CMAKE_BINARY_DIR}/embedded)
target_include_directories(voxeler_render SYSTEM PRIVATE ${stb_SOURCE_DIR})
set_source_files_properties(src/render/stb.cpp PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>")
target_link_libraries(voxeler_render PUBLIC voxeler_gpu PRIVATE voxeler_options)

add_library(voxeler_editor STATIC src/app/editor.cpp)
target_link_libraries(voxeler_editor PUBLIC voxeler_render PRIVATE voxeler_options)

add_library(imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp src/app/ui_names.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
# Lets scripted runs find widgets by label. See src/app/ui_names.cpp.
target_compile_definitions(imgui PUBLIC IMGUI_ENABLE_TEST_ENGINE)

add_library(voxeler_app STATIC src/app/app.cpp src/app/files.cpp src/app/game_window.cpp src/app/live_render.cpp src/app/offline_render.cpp src/app/panels.cpp src/app/brush_panel.cpp src/app/color_panel.cpp
  src/app/objects_panel.cpp src/app/render_panel.cpp src/app/icons.cpp src/app/widgets.cpp src/app/workspace.cpp src/app/ui_backend.cpp)
target_include_directories(voxeler_app PRIVATE shaders)
target_link_libraries(voxeler_app PUBLIC voxeler_editor imgui PRIVATE voxeler_options)

add_library(voxeler_program STATIC $<IF:$<BOOL:${WIN32}>,src/platform/program_windows.cpp,src/platform/program_posix.cpp>)
target_link_libraries(voxeler_program PUBLIC voxeler_core PRIVATE voxeler_options)

if(VOXELER_DESKTOP)
  set(GLFW_BUILD_DOCS OFF)
  set(GLFW_BUILD_TESTS OFF)
  set(GLFW_BUILD_EXAMPLES OFF)
  set(GLFW_INSTALL OFF)
  FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG d9d6f0f1f967807ffade6598ea9a631ebaf37a56 SYSTEM)
  FetchContent_MakeAvailable(glfw)
  add_executable(voxeler WIN32 MACOSX_BUNDLE src/platform/glfw/main.cpp)
  target_link_libraries(voxeler PRIVATE voxeler_app voxeler_program glfw voxeler_options)
  if(APPLE)
    target_sources(voxeler PRIVATE src/platform/glfw/surface_mac.mm src/platform/glfw/dialogs_mac.mm)
    set_source_files_properties(src/platform/glfw/surface_mac.mm src/platform/glfw/dialogs_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(voxeler PRIVATE "-framework Cocoa" "-framework QuartzCore" "-framework UniformTypeIdentifiers")
    set_target_properties(voxeler PROPERTIES OUTPUT_NAME Voxeler MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/Info.plist.in)
    # The other renderers are a large download, so only these two targets get them. The app uses them once they are there.
    set(renderers ${CMAKE_BINARY_DIR}/renderers)
    add_custom_command(TARGET voxeler POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:voxeler>/Resources
      COMMAND ${CMAKE_COMMAND} -E create_symlink ${renderers} $<TARGET_BUNDLE_CONTENT_DIR:voxeler>/Resources/renderers)
    add_custom_command(OUTPUT ${renderers}/bin/python3.13 DEPENDS tools/fetch_renderers.sh packaging/renderers.txt
      COMMAND ${CMAKE_SOURCE_DIR}/tools/fetch_renderers.sh ${renderers} COMMAND ${CMAKE_COMMAND} -E touch ${renderers}/bin/python3.13 VERBATIM)
    add_custom_target(renderers DEPENDS ${renderers}/bin/python3.13)
    add_custom_target(release DEPENDS voxeler renderers
      COMMAND ${CMAKE_SOURCE_DIR}/tools/release_mac.sh $<TARGET_BUNDLE_DIR:voxeler> ${renderers} ${CMAKE_BINARY_DIR}/release VERBATIM)
  else()
    target_sources(voxeler PRIVATE src/platform/glfw/surface_vulkan.cpp)
    target_include_directories(voxeler SYSTEM PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
    if(WIN32)
      target_sources(voxeler PRIVATE src/platform/glfw/dialogs_windows.cpp)
      target_link_libraries(voxeler PRIVATE ole32 uuid)
      if(MSVC)
        target_link_options(voxeler PRIVATE /ENTRY:mainCRTStartup)
      endif()
    else()
      target_sources(voxeler PRIVATE src/platform/glfw/dialogs_linux.cpp)
    endif()
  endif()
endif()

add_executable(voxeler_replay src/platform/headless/replay.cpp)
target_link_libraries(voxeler_replay PRIVATE voxeler_app voxeler_program voxeler_options)

add_executable(voxeler_shot tools/shot.cpp)
target_link_libraries(voxeler_shot PRIVATE voxeler_render voxeler_options)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_include_directories(core_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(core_tests PRIVATE voxeler_core voxeler_options)
add_test(NAME core COMMAND core_tests)

add_executable(game_tests tests/game_tests.cpp)
target_link_libraries(game_tests PRIVATE voxeler_core voxeler_options)
target_include_directories(game_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME game COMMAND game_tests)

add_executable(import_tests tests/import_tests.cpp)
target_link_libraries(import_tests PRIVATE voxeler_core voxeler_options)
target_include_directories(import_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
add_test(NAME import COMMAND import_tests)

if(UNIX)
  add_executable(program_tests tests/program_tests.cpp)
  target_link_libraries(program_tests PRIVATE voxeler_program voxeler_options)
  target_include_directories(program_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
  add_test(NAME program COMMAND program_tests)
endif()

add_executable(vox_fuzz tests/vox_fuzz.cpp)
target_link_libraries(vox_fuzz PRIVATE voxeler_core voxeler_options)
foreach(seed RANGE 1 6)
  add_test(NAME vox_fuzz_${seed} COMMAND vox_fuzz 4000 ${seed})
endforeach()

add_executable(vox_check tests/vox_check.cpp)
target_link_libraries(vox_check PRIVATE voxeler_core voxeler_options)

add_executable(render_tests tests/render_tests.cpp)
target_include_directories(render_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR}/doctest)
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

file(GLOB ui_scripts CONFIGURE_DEPENDS tests/ui/*.txt)
if(WIN32)
  # Shell scripts stand in for the other program.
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
