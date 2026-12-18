cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(Patchwork_vita)

# The version of both the plugin and the app, MAJOR.MINOR, from VERSION: servers read it from the
# plugin's user agent (Refresh checks it against the oldest one it takes), and the app compares the
# installed plugin's with its own
file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" PATCHWORK_VERSION_NUMBER LIMIT_COUNT 1)
string(STRIP "${PATCHWORK_VERSION_NUMBER}" PATCHWORK_VERSION_NUMBER)
if(NOT PATCHWORK_VERSION_NUMBER MATCHES "^([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR "VERSION must be MAJOR.MINOR, such as 1.0, not '${PATCHWORK_VERSION_NUMBER}'")
endif()
set(PATCHWORK_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(PATCHWORK_VERSION_MINOR "${CMAKE_MATCH_2}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")
include("${VITASDK}/share/vita.cmake" REQUIRED)

#Setting C standard to prevent newer versions of VitaSDK from failing to build...
set(CMAKE_C_STANDARD 99)#FeTetra likes C 99

# Optimised for size, and with what nothing uses left out: the plugin sits in the game's memory, and
# nothing in it runs often enough for speed to matter. module_stop is kept explicitly, as only the
# exports name it, which the linker doesn't see; patchwork_data_anchor is explained in main.c.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wl,-q -Wall -Os -ffunction-sections -fdata-sections")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections -Wl,-u,module_start -Wl,-u,module_stop -Wl,-u,patchwork_data_anchor")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-rtti -fno-exceptions")

add_executable(Patchwork_vita
  src/main.c
  src/clib.c
  src/sha256.c
  src/hooks.c
  src/builds.c
  src/toml.c
  src/config.c
  src/message.c
)

# version.h: the version in VERSION, and the git commit the plugin is built from, logged at start
add_custom_target(patchwork_version
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DOUTPUT=${CMAKE_BINARY_DIR}/version.h
          -DRELEASE=${PATCHWORK_VERSION_NUMBER}
          -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${CMAKE_BINARY_DIR}/version.h
)
add_dependencies(Patchwork_vita patchwork_version)
target_include_directories(Patchwork_vita PRIVATE ${CMAKE_BINARY_DIR})

# CI turns this on, so a new warning fails the build instead of scrolling past.
option(PATCHWORK_WERROR "Treat warnings as errors" OFF)
if(PATCHWORK_WERROR)
  set_source_files_properties(src/main.c src/clib.c src/sha256.c src/hooks.c src/builds.c src/toml.c src/config.c src/message.c
    PROPERTIES COMPILE_OPTIONS "-Werror")
endif()

target_link_libraries(Patchwork_vita
  taihen_stub
  SceLibKernel_stub
  SceIofilemgr_stub
  SceAppMgr_stub
)

set_target_properties(Patchwork_vita
  PROPERTIES LINK_FLAGS "-nostartfiles"
)

vita_create_self(patchwork.suprx Patchwork_vita CONFIG exports.yml UNSAFE)

# The Patchwork app (app/), patchwork.vpk, which carries the plugin built above
option(PATCHWORK_APP "Build the Patchwork app (patchwork.vpk)" ON)
if(PATCHWORK_APP)
  add_subdirectory(app)
endif()
