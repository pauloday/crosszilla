# The firmware's screens as a program for a computer, for test/ui/screenshot.py, which passes these:
#   TREE  the copy of src/ and lib/ with the generated headers in it
#   SDK   freeink-sdk/libs
# The definitions repeat those of platformio.ini that change what is drawn: when they change there, change them here too.
cmake_minimum_required(VERSION 3.22)
project(ui_sim C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 11)
set(HAL "${CMAKE_CURRENT_SOURCE_DIR}/hal")

# The same revisions as in platformio.ini. stb_image reads the pictures in place of JPEGDEC and PNGdec.
include(FetchContent)
foreach(dep
    "arduinojson https://github.com/bblanchon/ArduinoJson/archive/refs/tags/v7.4.2.tar.gz"
    "animatedgif https://github.com/bitbank2/AnimatedGIF/archive/67cfacafe12ef4926c7713342c57d2a4af040e5e.tar.gz"
    "qrcode https://github.com/ricmoo/QRCode/archive/refs/tags/v0.0.1.tar.gz"
    "stb https://github.com/nothings/stb/archive/21866938dc8288aec83f31bb02e655a0d3847cd7.tar.gz")
  string(REPLACE " " ";" dep "${dep}")
  list(GET dep 0 name)
  list(GET dep 1 url)
  # SOURCE_SUBDIR: only the sources, not the project's own build.
  set(patch "")
  if(name STREQUAL animatedgif)
    set(patch PATCH_COMMAND python3 "${TREE}/scripts/patch_animatedgif.py" <SOURCE_DIR>)
  endif()
  FetchContent_Declare(${name} URL "${url}" SOURCE_SUBDIR none ${patch})
  FetchContent_MakeAvailable(${name})
endforeach()

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "${TREE}/src/*.cpp" "${TREE}/src/*.c")
list(FILTER SOURCES EXCLUDE REGEX "/src/(network/(FirmwareFlasher|OtaBootSwitch|OtaUpdater)\\.cpp|platform/(S31|skip_).*)$")

set(INCLUDES "${HAL}" "${TREE}/src" "${SDK}/network/BleKeyboardHost/include" "${SDK}/book/ContentProtection/include"
    "${SDK}/font/FreeInkFont/third_party/stb" "${SDK}/font/FreeInkFont/third_party/freetype/include"
    "${arduinojson_SOURCE_DIR}/src" "${animatedgif_SOURCE_DIR}/src" "${qrcode_SOURCE_DIR}/src" "${stb_SOURCE_DIR}")

# Every library of the firmware but the drivers of radio, USB and the board.
file(GLOB libs CONFIGURE_DEPENDS LIST_DIRECTORIES true "${TREE}/lib/*" "${SDK}/assets/Icons" "${SDK}/font/FreeInkFont"
     "${SDK}/network/CatalogList" "${SDK}/network/JsonSax" "${SDK}/network/Opds" "${SDK}/ui/FreeInkUI")
list(FILTER libs EXCLUDE REGEX "/lib/(hal|ClassicBt|UsbHostUac|liblc3|README)$")
foreach(lib ${libs})
  set(root "${lib}")
  if(lib MATCHES "^${SDK}" OR EXISTS "${lib}/src")
    set(root "${lib}/src")
  endif()
  file(GLOB_RECURSE found CONFIGURE_DEPENDS "${root}/*.cpp" "${root}/*.c" "${root}/*.cc")
  list(APPEND SOURCES ${found})
  foreach(dir "" /src /include)
    if(IS_DIRECTORY "${lib}${dir}")
      list(APPEND INCLUDES "${lib}${dir}")
    endif()
  endforeach()
endforeach()
# hal/Radio.cpp takes its place.
list(FILTER SOURCES EXCLUDE REGEX "/BlePageTurner/src/NoRadio\\.cpp$")
# Tests, files that others include, and the device's decryption.
list(FILTER SOURCES EXCLUDE REGEX "/test/|/expat/xmltok_(impl|ns)\\.c$|/Epub/ContentProtection\\.cpp$")

file(GLOB_RECURSE HAL_SOURCES CONFIGURE_DEPENDS "${HAL}/*.cpp")
list(APPEND SOURCES ${HAL_SOURCES} "${TREE}/lib/hal/HalFrontlight.cpp" "${animatedgif_SOURCE_DIR}/src/AnimatedGIF.cpp"
     "${qrcode_SOURCE_DIR}/src/qrcode.c")
list(APPEND INCLUDES "${TREE}/lib/hal")  # last: only what hal/ has no stand-in for

find_package(Threads REQUIRED)
add_executable(ui_sim ${SOURCES})
target_link_libraries(ui_sim PRIVATE Threads::Threads)
target_include_directories(ui_sim PRIVATE ${INCLUDES})
target_compile_options(ui_sim PRIVATE -w "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-Wno-narrowing -include ${HAL}/std_gaps.h>")
target_compile_definitions(ui_sim PRIVATE
  SIMULATOR
  CROSSPOINT_EMULATED=1
  FREEINK_FONT_ENABLE_AUTOHINT=1
  FREEINK_FONT_ENABLE_CFF=1
  FREEINK_DEVICE_METALIO_EINK4_PLUS=1
  CROSSPOINT_VERSION="test"
  ARDUINOJSON_ENABLE_ARDUINO_STRING=1
  ENABLE_SERIAL_LOG
  LOG_LEVEL=2
  EINK_DISPLAY_SINGLE_BUFFER_MODE=1
  MINIZ_NO_ZLIB_COMPATIBLE_NAMES=1
  XML_GE=0
  XML_CONTEXT_BYTES=1024
  USE_UTF8_LONG_NAMES=1
  MAX_WIDTH=3072
  PNG_MAX_BUFFERED_PIXELS=16416
  DISABLE_FS_H_WARNING=1
  DESTRUCTOR_CLOSES_FILE=1
  BOARD_HAS_PSRAM
  FREEINK_CAP_USB_MSC=1
  CROSSFADE_AUDIO=1
  CROSSFADE_AAC=0
  CROSSFADE_AUDIO_SPEAKER=1)

# The libraries' own flags, from their library.json.
foreach(source ${SOURCES})
  if(source MATCHES "/AnimatedGIF\\.cpp$")
    set_source_files_properties(${source} PROPERTIES COMPILE_OPTIONS "-include;${HAL}/Arduino.h")
  elseif(source MATCHES "/lib/AudioCore/")
    set_source_files_properties(${source} PROPERTIES COMPILE_DEFINITIONS "MINIMP3_ONLY_MP3;MINIMP3_NO_SIMD")
  elseif(source MATCHES "/lib/Oido/")
    set_source_files_properties(${source} PROPERTIES COMPILE_DEFINITIONS TASR_NO_RNNT)
  endif()
endforeach()
