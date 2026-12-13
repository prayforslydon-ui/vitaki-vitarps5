cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(horizon_launcher C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Horizon Launcher")
set(VITA_TITLEID  "HZLA00001")
set(VITA_VERSION  "02.00")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2")

add_executable(${PROJECT_NAME}
  src/main.c
  src/apps.c
  src/settings.c
  src/music.c
  src/sfx.c
  src/loader.c
  src/gfx.c
)

target_link_libraries(${PROJECT_NAME}
  vita2d
  freetype
  png
  jpeg
  z
  m
  c
  SceLibKernel_stub
  SceDisplay_stub
  SceGxm_stub
  SceCtrl_stub
  SceTouch_stub
  SceSysmodule_stub
  SceCommonDialog_stub
  ScePgf_stub
  ScePvf_stub
  SceAppMgr_stub
  SceAppUtil_stub
  SceAudio_stub
  ScePower_stub
  SceRtc_stub
)

# UNSAFE: needed to read ux0:app (enable "Unsafe Homebrew" in HENkaku settings).
vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} UNSAFE)
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE assets/bgm.wav assets/bgm.wav
  FILE assets/sfx_nav.wav assets/sfx_nav.wav
  FILE assets/sfx_tab.wav assets/sfx_tab.wav
  FILE assets/sfx_confirm.wav assets/sfx_confirm.wav
  FILE assets/sfx_back.wav assets/sfx_back.wav
  FILE assets/sfx_fav.wav assets/sfx_fav.wav
  FILE assets/sfx_open.wav assets/sfx_open.wav
  FILE assets/sfx_launch.wav assets/sfx_launch.wav
  FILE assets/sfx_startup.wav assets/sfx_startup.wav
)
