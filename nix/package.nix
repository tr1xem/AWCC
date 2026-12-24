{ lib, stdenv, cmake, ninja, pkg-config
, libusb1, libevdev, udev
, libglvnd, libx11, libxrandr, libxinerama, libxcursor, libxi
, libxkbcommon, wayland, wayland-protocols
, waylandScanner
, loguru, nlohmann_json, glfw, stb
, fetchFromGitHub
}:

let
  imgui-src = fetchFromGitHub {
    owner = "ocornut";
    repo = "imgui";
    rev = "v1.91.8";
    hash = "sha256-+BuSAXvLvOYOmENzxd1pGDE6llWhTGVu7C3RnoVLVzg=";
  };
in stdenv.mkDerivation {
  pname = "awcc";
  version = "1.19.0";

  src = lib.cleanSource ./..;

  nativeBuildInputs = [ cmake ninja pkg-config waylandScanner wayland-protocols ];

  buildInputs = [
    libusb1 libevdev udev
    libglvnd libx11 libxrandr libxinerama libxcursor libxi
    libxkbcommon wayland
    loguru nlohmann_json glfw stb
  ];

  cmakeFlags = [
    "-DFETCHCONTENT_SOURCE_DIR_IMGUI=${imgui-src}"
    "-DUDEV_RULES_DIR=${placeholder "out"}/lib/udev/rules.d"
    "-DAWCC_CONFIG_DIR=${placeholder "out"}/share/awcc"
    "-DSYSTEMD_UNIT_DIR=${placeholder "out"}/etc/systemd/system"
  ];

  NIX_CFLAGS_COMPILE = [ "-I${stb}/include/stb" ];

  preConfigure =
    let
      libusbBlock = ''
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
FetchContent_MakeAvailable(libusb)'';
      libusbReplace = ''
# ===================== libusb =====================
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED libusb-1.0 IMPORTED_TARGET)
add_library(usb-1.0 INTERFACE IMPORTED)
target_link_libraries(usb-1.0 INTERFACE PkgConfig::LIBUSB)'';
      libevdevBlock = ''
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
  libevdev::libevdev PROPERTIES IMPORTED_LOCATION ''${binary_dir}/libevdev.a
                                INTERFACE_INCLUDE_DIRECTORIES ''${source_dir})

add_dependencies(libevdev::libevdev libevdev)'';
      libevdevReplace = ''
# ===================== libevdev ============================================
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBEVDEV REQUIRED libevdev>=1.0 IMPORTED_TARGET)
add_library(libevdev::libevdev INTERFACE IMPORTED)
target_link_libraries(libevdev::libevdev INTERFACE PkgConfig::LIBEVDEV)'';
      loguruBlock = ''
FetchContent_Declare(
  loguru
  # master of 2025-01, past the last release
  URL https://github.com/emilk/loguru/archive/ba2240d19baedc5a6727383040ff309810f0f825.tar.gz
  URL_HASH
    SHA256=1039add2ee9de66d3d17d68518e9584cc07d0a1db45d0f78962a3238e7573132)
set(LOGURU_WITH_STREAMS
    TRUE
    CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(loguru)'';
      jsonBlock = ''
FetchContent_Declare(
  json
  # v3.12.0
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH
    SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa)
FetchContent_MakeAvailable(json)'';
      glfwBlock = ''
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
FetchContent_MakeAvailable(glfw)'';
      stbBlock = ''
FetchContent_Declare(
  stb
  # master of this date; stb has no releases
  URL https://github.com/nothings/stb/archive/21866938dc8288aec83f31bb02e655a0d3847cd7.tar.gz
  URL_HASH
    SHA256=53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c)
FetchContent_MakeAvailable(stb)'';
    in ''
    # Make install destinations relative so they respect CMAKE_INSTALL_PREFIX
    substituteInPlace CMakeLists.txt \
      --replace-fail 'RUNTIME DESTINATION /usr/bin' 'RUNTIME DESTINATION bin' \
      --replace-fail 'DESTINATION /usr/share/applications' 'DESTINATION share/applications' \
      --replace-fail 'DESTINATION /usr/share/icons' 'DESTINATION share/icons'

    # Remove forced /usr install prefix
    substituteInPlace CMakeLists.txt \
      --replace-fail $'if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)\n  set(CMAKE_INSTALL_PREFIX\n      "/usr"\n      CACHE PATH "Install path prefix" FORCE)\nendif()' ""

    # Use system libraries instead of FetchContent
    substituteInPlace CMakeLists.txt \
      --replace-fail '${loguruBlock}' 'find_package(loguru REQUIRED)'
    substituteInPlace CMakeLists.txt \
      --replace-fail '${jsonBlock}' 'find_package(nlohmann_json REQUIRED)'
    substituteInPlace CMakeLists.txt \
      --replace-fail '${glfwBlock}' 'find_package(glfw3 REQUIRED)'
    substituteInPlace CMakeLists.txt \
      --replace-fail '${stbBlock}' '# stb provided by nixpkgs'
    substituteInPlace CMakeLists.txt \
      --replace-fail '${libusbBlock}' '${libusbReplace}'
    substituteInPlace CMakeLists.txt \
      --replace-fail '${libevdevBlock}' '${libevdevReplace}'

    # Fix link targets
    substituteInPlace CMakeLists.txt \
      --replace-fail $'\n          usb-1.0\n          libevdev::libevdev)' $'\n          PkgConfig::LIBUSB\n          PkgConfig::LIBEVDEV)'

    # Remove stb_SOURCE_DIR from include path
    substituteInPlace CMakeLists.txt \
      --replace-fail 'include ''${stb_SOURCE_DIR}' 'include'
  '';

  meta = {
    description = "Unofficial Alienware Command Centre for Linux";
    homepage = "https://github.com/randomboi404/AWCC";
    license = lib.licenses.gpl3Plus;
    platforms = lib.platforms.linux;
    maintainers = [ ];
  };
}
