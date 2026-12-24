cmake_minimum_required(VERSION 3.16)
project(
  awcc
  LANGUAGES CXX
  VERSION 1.19.0)

set(APP_NAME awcc)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(BUILD_SHARED_LIBS OFF)

# if(NOT CMAKE_BUILD_TYPE)
set(CMAKE_BUILD_TYPE
    Release
    CACHE STRING "Build type" FORCE)
# endif()

add_compile_definitions(VERSION="${PROJECT_VERSION}")

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX
      "/usr"
      CACHE PATH "Install path prefix" FORCE)
endif()

# compile_commands.json symlink
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  add_custom_target(
    link_compile_commands ALL
    COMMAND
      ${CMAKE_COMMAND} -E create_symlink
      ${CMAKE_BINARY_DIR}/compile_commands.json
      ${CMAKE_SOURCE_DIR}/compile_commands.json
    BYPRODUCTS ${CMAKE_SOURCE_DIR}/compile_commands.json)
endif()

# Stamp unpacked downloads with the time of unpacking, so a changed version is
# rebuilt.
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

# Downloads are pinned by checksum, so a build does not change under our feet.
include(FetchContent)
find_package(OpenGL REQUIRED)

if(UNIX AND NOT APPLE)
  find_package(X11 REQUIRED)
endif()

# ===================== Loguru =====================
FetchContent_Declare(
  loguru
  # master of 2025-01, past the last release
  URL https://github.com/emilk/loguru/archive/ba2240d19baedc5a6727383040ff309810f0f825.tar.gz
  URL_HASH
    SHA256=1039add2ee9de66d3d17d68518e9584cc07d0a1db45d0f78962a3238e7573132)
set(LOGURU_WITH_STREAMS
    TRUE
    CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(loguru)

# ===================== nlohmann_json =====================
FetchContent_Declare(
  json
  # v3.12.0
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH
    SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa)
FetchContent_MakeAvailable(json)

# ===================== GLFW =====================
set(GLFW_BUILD_EXAMPLES
    OFF
    CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS
    OFF
    CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS
    OFF
    CACHE BOOL "" FORCE)
set(GLFW_INSTALL
    OFF
    CACHE BOOL "" FORCE)

FetchContent_Declare(
  glfw
  # 3.4
  URL https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
  URL_HASH
    SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01)
FetchContent_MakeAvailable(glfw)

# ===================== ImGui =====================
FetchContent_Declare(
  imgui
  # v1.91.8, the same as nix/package.nix
  URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.8.tar.gz
  URL_HASH
    SHA256=db3a2e02bfd6c269adf0968950573053d002f40bdfb9ef2e4a90bce804b0f286)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC)
target_sources(
  imgui
  PRIVATE ${imgui_SOURCE_DIR}/imgui.cpp
          ${imgui_SOURCE_DIR}/imgui_draw.cpp
          ${imgui_SOURCE_DIR}/imgui_tables.cpp
          ${imgui_SOURCE_DIR}/imgui_widgets.cpp
          ${imgui_SOURCE_DIR}/imgui_demo.cpp
          ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
          ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)

target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR}
                                        ${imgui_SOURCE_DIR}/backends)

target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

if(UNIX AND NOT APPLE)
  target_link_libraries(imgui PUBLIC X11::X11 dl pthread)
endif()

# ===================== libusb =====================
set(LIBUSB_BUILD_SHARED
    OFF
    CACHE BOOL "" FORCE)
set(LIBUSB_BUILD_STATIC
    ON
    CACHE BOOL "" FORCE)

FetchContent_Declare(
  libusb
  # v1.0.29-0
  URL https://github.com/libusb/libusb-cmake/archive/refs/tags/v1.0.29-0.tar.gz
  URL_HASH
    SHA256=8fc8f9f42eb5115b5fe55e44a992540656bf2793e1b3d023fba907c4b6e72039)
FetchContent_MakeAvailable(libusb)

# ===================== libevdev ============================================
include(ExternalProject)

ExternalProject_Add(
  libevdev
  # 1.13.6
  URL https://www.freedesktop.org/software/libevdev/libevdev-1.13.6.tar.xz
  URL_HASH
    SHA256=73f215eccbd8233f414737ac06bca2687e67c44b97d2d7576091aa9718551110
  CONFIGURE_COMMAND
    meson setup <BINARY_DIR> <SOURCE_DIR> --default-library=static
    -Ddocumentation=disabled -Dtests=disabled -Dtools=disabled
  BUILD_COMMAND meson compile -C <BINARY_DIR>
  INSTALL_COMMAND "" # CMAKE NEEDS A INSTALL COMMAND or it will run make
  BUILD_BYPRODUCTS <BINARY_DIR>/libevdev.a)

add_library(libevdev::libevdev STATIC IMPORTED)

ExternalProject_Get_Property(libevdev source_dir binary_dir)

set_target_properties(
  libevdev::libevdev PROPERTIES IMPORTED_LOCATION ${binary_dir}/libevdev.a
                                INTERFACE_INCLUDE_DIRECTORIES ${source_dir})

add_dependencies(libevdev::libevdev libevdev)

# ===================== stb =====================
FetchContent_Declare(
  stb
  # master of this date; stb has no releases
  URL https://github.com/nothings/stb/archive/21866938dc8288aec83f31bb02e655a0d3847cd7.tar.gz
  URL_HASH
    SHA256=53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c)
FetchContent_MakeAvailable(stb)

# ===================== App =====================
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)

add_executable(${APP_NAME} ${SOURCES})

target_include_directories(${APP_NAME} PRIVATE include ${stb_SOURCE_DIR})

target_link_libraries(
  ${APP_NAME}
  PRIVATE glfw
          imgui
          OpenGL::GL
          loguru::loguru
          nlohmann_json::nlohmann_json
          usb-1.0
          libevdev::libevdev)

if(UNIX AND NOT APPLE)
  target_link_libraries(${APP_NAME} PRIVATE X11::X11 dl pthread)
endif()

# ===================== Install =====================
set(UDEV_RULES_DIR
    "/etc/udev/rules.d"
    CACHE PATH "Directory for udev rules")
set(SYSTEMD_UNIT_DIR
    "/etc/systemd/system"
    CACHE PATH "Directory for systemd service files")
set(AWCC_CONFIG_DIR
    "/etc/awcc"
    CACHE PATH "Directory for configuration files")

install(TARGETS ${APP_NAME} RUNTIME DESTINATION /usr/bin)

install(
  DIRECTORY app/
  DESTINATION /usr/share/applications
  FILES_MATCHING
  PATTERN "*.desktop")

install(
  DIRECTORY app/
  DESTINATION /usr/share/icons
  FILES_MATCHING
  PATTERN "*.png")

install(FILES app/70-awcc.rules DESTINATION ${UDEV_RULES_DIR})

if(OPENRC)
  message(STATUS "Configuring for OpenRC installation")
  install(
    FILES app/awccd.initd
    DESTINATION /etc/init.d
    RENAME awccd
    PERMISSIONS
      OWNER_READ
      OWNER_WRITE
      OWNER_EXECUTE
      GROUP_READ
      GROUP_EXECUTE
      WORLD_READ
      WORLD_EXECUTE)
else()
  message(STATUS "Configuring for systemd installation")
  set(SYSTEMD_UNIT_DIR
      "/etc/systemd/system"
      CACHE PATH "Directory for systemd service files")

  install(FILES app/awccd.service DESTINATION ${SYSTEMD_UNIT_DIR})
endif()

install(FILES database.json DESTINATION ${AWCC_CONFIG_DIR})

# ===================== Tests =====================
option(AWCC_BUILD_TESTS "Build the tests" OFF)
if(AWCC_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
