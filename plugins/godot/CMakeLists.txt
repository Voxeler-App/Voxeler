# The plugin for Godot, in build/godot/addons/voxeler. Copy "addons" into a project. An extension made for one version also works in later ones.
set(GODOTCPP_API_VERSION 4.7 CACHE STRING "")
set(GODOTCPP_TARGET editor CACHE STRING "")
set(GODOTCPP_BUILD_PROFILE ${CMAKE_CURRENT_SOURCE_DIR}/classes.json CACHE PATH "")
# Release 10.0.1
FetchContent_Declare(godot_cpp GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
  GIT_TAG 7d69bf214ce5f4bd2a75ce9047f606bdd536e679 SYSTEM EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(godot_cpp)

set(addon ${CMAKE_BINARY_DIR}/godot/addons/voxeler)
add_library(voxeler_godot SHARED src/register.cpp src/scene_importer.cpp src/scene_maker.cpp)
target_link_libraries(voxeler_godot PRIVATE voxeler_plugin godot::cpp voxeler_options)
set_target_properties(voxeler_godot PROPERTIES OUTPUT_NAME voxeler.macos LIBRARY_OUTPUT_DIRECTORY ${addon} CXX_VISIBILITY_PRESET hidden)
add_custom_command(TARGET voxeler_godot POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/addons/voxeler/voxeler.gdextension
  ${CMAKE_SOURCE_DIR}/packaging/licenses/godot-cpp.txt ${addon} VERBATIM)
