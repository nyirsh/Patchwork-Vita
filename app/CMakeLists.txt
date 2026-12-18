# The Patchwork app (patchwork.vpk): installs the plugin for each LittleBigPlanet PS Vita release,
# keeps the servers and sets each release's server and join key. Built with the plugin, from the
# top-level CMakeLists.txt, as it carries the patchwork.suprx built there.

set(PATCHWORK_APP_TITLE_ID "PWRK00001")
# The app's version, the plugin's (VERSION, read at the top level): ##.## in its PARAM.SFO, as the
# header shows it otherwise
set(PATCHWORK_APP_VERSION "${PATCHWORK_VERSION_NUMBER}")
if(PATCHWORK_VERSION_MAJOR GREATER 99 OR PATCHWORK_VERSION_MINOR GREATER 99)
  message(FATAL_ERROR "The app's PARAM.SFO takes versions up to 99.99, not ${PATCHWORK_APP_VERSION}")
endif()
string(LENGTH "${PATCHWORK_VERSION_MAJOR}" major_digits)
string(LENGTH "${PATCHWORK_VERSION_MINOR}" minor_digits)
set(sfo_major "${PATCHWORK_VERSION_MAJOR}")
set(sfo_minor "${PATCHWORK_VERSION_MINOR}")
if(major_digits EQUAL 1)
  set(sfo_major "0${sfo_major}")
endif()
if(minor_digits EQUAL 1)
  set(sfo_minor "0${sfo_minor}")
endif()
set(PATCHWORK_APP_SFO_VERSION "${sfo_major}.${sfo_minor}")

# Not the plugin's flags from the top level (-u module_start, made for a module rather than an app)
set(CMAKE_C_FLAGS "-Wl,-q")
set(CMAKE_EXE_LINKER_FLAGS "")
# vita_create_self is a macro: the plugin's call left its export config (-e exports.yml) in these
set(VITA_ELF_CREATE_FLAGS "")
set(VITA_MAKE_FSELF_FLAGS "")

add_executable(patchwork_app
  src/main.c
  src/ui.c
  src/system.c
  src/model.c
)
target_compile_options(patchwork_app PRIVATE -Wall -Wextra -O2 -std=gnu11)
if(PATCHWORK_WERROR)
  target_compile_options(patchwork_app PRIVATE -Werror)
endif()
target_compile_definitions(patchwork_app PRIVATE PATCHWORK_APP_VERSION="${PATCHWORK_APP_VERSION}")
target_link_libraries(patchwork_app
  vita2d
  SceGxm_stub
  SceAppMgr_stub
  SceDisplay_stub
  SceCtrl_stub
  ScePvf_stub
  SceHttp_stub
  SceSsl_stub
  SceNet_stub
  SceNetCtl_stub
  z
  SceCommonDialog_stub
  SceIme_stub
  SceAppUtil_stub
  SceSysmodule_stub
  ScePower_stub
  taihen_stub
  SceLibKernel_stub
  SceIofilemgr_stub
  SceKernelThreadMgr_stub
  SceProcessmgr_stub
  m
)

# UNSAFE: the app writes ur0:tai (the plugin and taiHEN's config.txt) and reboots the console
vita_create_self(eboot.bin patchwork_app UNSAFE)

vita_create_vpk(patchwork.vpk ${PATCHWORK_APP_TITLE_ID} eboot.bin
  VERSION ${PATCHWORK_APP_SFO_VERSION}
  NAME "Patchwork"
  FILE sce_sys/icon0.png sce_sys/icon0.png
       sce_sys/pic0.png sce_sys/pic0.png
       sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
       sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
       sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
       ${CMAKE_BINARY_DIR}/patchwork.suprx patchwork.suprx
)
# The plugin it carries is built in the directory above
add_dependencies(patchwork.vpk-vpk patchwork.suprx-self)
