cmake_minimum_required(VERSION 3.16)
project(gflvn CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(gflvn main.cpp runtime_log.cpp vita_memory.cpp)
target_include_directories(gflvn PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

if(VITA)
  include("${VITASDK}/share/vita.cmake" REQUIRED)
  target_compile_definitions(gflvn PRIVATE GFLVN_VITA)
  # vitasdk: ports install flat libs + headers under include/<lib>, no cmake configs
  target_include_directories(gflvn PRIVATE
      $ENV{VITASDK}/arm-vita-eabi/include/SDL2
      $ENV{VITASDK}/arm-vita-eabi/include/SDL2_image
      $ENV{VITASDK}/arm-vita-eabi/include/SDL2_mixer
      $ENV{VITASDK}/arm-vita-eabi/include/SDL2_ttf)
  option(GFLVN_VITA_TEST_APP "Use ux0:data/GirlsFrontline for GFLVN0002 data and progress" OFF)
  if(GFLVN_VITA_TEST_APP)
    target_compile_definitions(gflvn PRIVATE GFLVN_VITA_TEST_APP)
  endif()
  set(GFLVN_BC_SDL2 "" CACHE FILEPATH "SDL2 static archive with the gflvn Vita BC patch")
  set(GFLVN_SDL2 SDL2)
  if(GFLVN_BC_SDL2)
    if(NOT EXISTS "${GFLVN_BC_SDL2}")
      message(FATAL_ERROR "GFLVN_BC_SDL2 does not exist")
    endif()
    set(GFLVN_SDL2 "${GFLVN_BC_SDL2}")
    target_compile_definitions(gflvn PRIVATE GFLVN_VITA_BC)
  endif()
  find_library(GFLVN_XMP NAMES xmp-lite xmp REQUIRED)
  set(VITA_LIBS
      SDL2_image SDL2_ttf SDL2_mixer ${GFLVN_SDL2}
      webpdemux webpmux webp jpeg png16 z bz2
      freetype harfbuzz
      modplug mpg123 ${GFLVN_XMP} opusfile opus vorbisfile vorbis FLAC ogg
      vita2d
      SceLibKernel_stub SceGxm_stub SceDisplay_stub SceAppMgr_stub SceAppUtil_stub
      SceTouch_stub SceCommonDialog_stub SceAudio_stub SceCtrl_stub SceSysmodule_stub
      SceAudioIn_stub SceHid_stub SceMotion_stub ScePower_stub SceProcessmgr_stub SceIofilemgr_stub
      pthread m stdc++)
  target_link_libraries(gflvn PRIVATE -Wl,--start-group ${VITA_LIBS} -Wl,--end-group)
  # Reserve room after the RX segment for vita-elf-create's SCE metadata.
  # VitaSDK libstdc++ checks weak pthread symbols; linking libpthread.a alone
  # does not extract those members, so std::thread can throw before pthread_create.
  target_link_options(gflvn PRIVATE -Wl,--defsym=__sce_headroom=0x2000
      -Wl,-u,pthread_cancel,-u,pthread_once)
  vita_create_self(gflvn.self gflvn)
  # vpk packaging happens in tools/vita/build_vita.sh (vita-pack-vpk handles dirs)
else()
  include(CTest)
  find_package(Threads REQUIRED)
  if(BUILD_TESTING)
    add_executable(console_queue_test ../tests/native/console_queue.cpp)
    target_include_directories(console_queue_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(console_queue_test PRIVATE Threads::Threads)
    # Assertions are the native test oracle, including Release builds.
    target_compile_options(console_queue_test PRIVATE -UNDEBUG)
    add_test(NAME console_queue COMMAND console_queue_test)
    set_tests_properties(console_queue PROPERTIES TIMEOUT 10)
  endif()
  find_package(SDL2 REQUIRED)
  find_package(SDL2_image REQUIRED)
  find_package(SDL2_mixer REQUIRED)
  find_package(SDL2_ttf REQUIRED)
  if(BUILD_TESTING)
    add_executable(transitions_test ../tests/native/transitions.cpp runtime_log.cpp vita_memory.cpp)
    target_include_directories(transitions_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(transitions_test PRIVATE -UNDEBUG)
    target_link_libraries(transitions_test PRIVATE Threads::Threads SDL2::SDL2 SDL2_image::SDL2_image SDL2_mixer::SDL2_mixer SDL2_ttf::SDL2_ttf)
    add_test(NAME transitions COMMAND transitions_test)
    set_tests_properties(transitions PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.." TIMEOUT 15)
    add_executable(font_source_test ../tests/native/font_source.cpp)
    target_include_directories(font_source_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(font_source_test PRIVATE -UNDEBUG)
    target_link_libraries(font_source_test PRIVATE SDL2::SDL2 SDL2_ttf::SDL2_ttf)
    add_test(NAME font_source COMMAND font_source_test
        "${CMAKE_CURRENT_SOURCE_DIR}/fonts/NotoSansHans-Regular.ttf")
    set_tests_properties(font_source PROPERTIES TIMEOUT 10)
    add_executable(audio_ahead_test ../tests/native/audio_ahead.cpp)
    target_include_directories(audio_ahead_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(audio_ahead_test PRIVATE -UNDEBUG)
    target_link_libraries(audio_ahead_test PRIVATE SDL2::SDL2)
    add_test(NAME audio_ahead COMMAND audio_ahead_test)
    set_tests_properties(audio_ahead PROPERTIES TIMEOUT 10)
  endif()
  target_link_libraries(gflvn PRIVATE
      Threads::Threads SDL2::SDL2 SDL2_image::SDL2_image SDL2_mixer::SDL2_mixer SDL2_ttf::SDL2_ttf)
endif()
