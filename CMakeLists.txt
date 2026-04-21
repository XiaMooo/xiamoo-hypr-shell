cmake_minimum_required(VERSION 3.20)
project(xm_hypr_shell LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(XM_ENABLE_VULKAN "Enable Vulkan-backed renderer implementation" OFF)
option(XM_ENABLE_QUICKSHELL "Enable QuickShell extension bridge" OFF)
option(XM_ENABLE_WAYLAND "Enable Wayland layer-shell runtime" ON)
option(XM_ENABLE_OPENGL "Enable OpenGL ES renderer path for wayland layers" ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT wayland-client)
pkg_check_modules(EGL egl)
pkg_check_modules(GLESV2 glesv2)
pkg_check_modules(WAYLAND_EGL wayland-egl)

set(XM_WAYLAND_ENABLED FALSE)
if(XM_ENABLE_WAYLAND AND WAYLAND_CLIENT_FOUND)
  set(XM_WAYLAND_ENABLED TRUE)
endif()

set(XM_GL_ENABLED FALSE)
if(XM_WAYLAND_ENABLED AND XM_ENABLE_OPENGL AND EGL_FOUND AND GLESV2_FOUND AND WAYLAND_EGL_FOUND)
  set(XM_GL_ENABLED TRUE)
endif()

add_library(xm_core
  src/core/geometry.cpp
  src/core/occlusion.cpp
  src/core/pet_core.cpp
  src/platform/hypr/hypr_bridge.cpp
  src/platform/wayland/layer_shell_runtime.cpp
  src/apps/shell_pet/world_adapter.cpp
  src/apps/shell_pet/quickshell_extension.cpp
  src/scene/scene_layer.cpp
  src/render/renderer.cpp
)

if(XM_WAYLAND_ENABLED)
  target_sources(xm_core PRIVATE
    third_party/protocols/wlr-layer-shell-unstable-v1-protocol.c
    third_party/protocols/xdg-shell-protocol.c
  )
  target_include_directories(xm_core PRIVATE ${WAYLAND_CLIENT_INCLUDE_DIRS} third_party/protocols)
  target_link_libraries(xm_core PRIVATE ${WAYLAND_CLIENT_LIBRARIES})
  if(XM_GL_ENABLED)
    target_include_directories(xm_core PRIVATE ${EGL_INCLUDE_DIRS} ${GLESV2_INCLUDE_DIRS} ${WAYLAND_EGL_INCLUDE_DIRS})
    target_link_libraries(xm_core PRIVATE ${EGL_LIBRARIES} ${GLESV2_LIBRARIES} ${WAYLAND_EGL_LIBRARIES})
  endif()
endif()

target_include_directories(xm_core PUBLIC include)

target_compile_definitions(xm_core PUBLIC
  $<$<BOOL:${XM_ENABLE_VULKAN}>:XM_ENABLE_VULKAN=1>
  $<$<BOOL:${XM_ENABLE_QUICKSHELL}>:XM_ENABLE_QUICKSHELL=1>
  $<$<BOOL:${XM_WAYLAND_ENABLED}>:XM_ENABLE_WAYLAND=1>
  $<$<BOOL:${XM_GL_ENABLED}>:XM_ENABLE_GL=1>
)

add_executable(shell_pet src/apps/shell_pet/main.cpp)
target_link_libraries(shell_pet PRIVATE xm_core)

add_executable(xm_bridge src/apps/bridge/main.cpp)
target_link_libraries(xm_bridge PRIVATE xm_core)

add_executable(xm_tests tests/test_main.cpp)
target_link_libraries(xm_tests PRIVATE xm_core)

enable_testing()
add_test(NAME xm_tests COMMAND xm_tests)
