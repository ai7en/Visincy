cmake_minimum_required(VERSION 3.5)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(Visincy C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Visincy")
set(VITA_TITLEID  "VISN00001")   # exactly 9 chars, unique
set(VITA_VERSION  "01.00")

option(VITASYNC_SMB "Build SMB share support (needs libsmb2)" ON)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)       # gnu11: GCC 15 defaults to gnu23 otherwise
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -O2 -pthread -Wno-format-truncation")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-q")

set(SOURCES
  src/core/vs_util.c
  src/core/config.c
  src/core/games.c
  src/core/ops.c
  src/vita/webdav.c
  src/vita/smb.c
  src/vita/ime.c
  src/vita/gfx.c
  src/vita/elf_pad.c
  src/vita/main.c
)

add_executable(${PROJECT_NAME} ${SOURCES})

set(LIBS
  vita2d
  curl ssl crypto zstd
  freetype png jpeg z m c
  SceNet_stub SceNetCtl_stub SceSysmodule_stub
  SceDisplay_stub SceGxm_stub SceCtrl_stub SceTouch_stub
  SceCommonDialog_stub SceIme_stub SceAppMgr_stub
  ScePgf_stub ScePvf_stub
  SceLibKernel_stub SceSysmem_stub
)

if(VITASYNC_SMB)
  target_compile_definitions(${PROJECT_NAME} PRIVATE VITASYNC_WITH_SMB=1)
  list(APPEND LIBS smb2)
endif()

target_link_libraries(${PROJECT_NAME} ${LIBS})

vita_create_self(eboot.bin ${PROJECT_NAME})  # safe eboot: no extended permissions needed

vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE assets/logo.png assets/logo.png
       sce_sys/icon0.png sce_sys/icon0.png
       sce_sys/livearea/contents/bg0.png sce_sys/livearea/contents/bg0.png
       sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
       sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
)
