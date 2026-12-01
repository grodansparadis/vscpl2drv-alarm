# CMakeLists.txt
#
# vscpl2drv-alarm - VSCP Level II driver that raises alarms: e-mail, Telegram,
# Signal, SMS (Twilio, 46elks, any HTTP gateway, a GSM modem) or a webhook
# when a measurement is out of bounds, an event comes too often or does not
# come, and optionally an alarm event to the daemon.
#
# Copyright (C) 2000-2026 Åke Hedman and contributors, the VSCP Project
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.
#
# The VSCP sources and the header-only dependencies are downloaded with
# FetchContent (cmake/vscp-sources.cmake); libcurl, OpenSSL and expat are
# found on the system. To build against a local
# vscp checkout: -DFETCHCONTENT_SOURCE_DIR_VSCP_SOURCES=/path/to/vscp
#

cmake_minimum_required(VERSION 3.16)
project(vscpl2drv-alarm LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(VSCPL2DRV_ALARM_BUILD_TESTS "Build the tests" OFF)

# ---- Version (from src/version.h) ----
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/version.h")
file(READ "${CMAKE_SOURCE_DIR}/src/version.h" _version_h)
foreach(_part MAJOR MINOR RELEASE BUILD)
  string(REGEX MATCH "#define ${_part}_VERSION[ \t]+([0-9]+)" _ "${_version_h}")
  set(${_part}_VERSION ${CMAKE_MATCH_1})
endforeach()
set(APP_VERSION "${MAJOR_VERSION}.${MINOR_VERSION}.${RELEASE_VERSION}")
message(STATUS "vscpl2drv-alarm version ${APP_VERSION}")

# ---- Dependencies ----
include(${CMAKE_SOURCE_DIR}/cmake/vscp-sources.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/vscptokens.cmake)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED) # The vscp helpers (AES, MD5)
find_package(EXPAT REQUIRED)   # The vscp helpers (XML)
find_package(CURL REQUIRED)    # HTTP and SMTP for the notification channels

# The driver does not link vscp_util: leave out vscphelper call tracing
add_compile_definitions(VSCP_DISABLE_HELPER_LOGGING)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-psabi>) # ABI notes from nlohmann/json
endif()
if(WIN32)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

# Class and type tokens from the vscp headers
set(ALARM_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
vscp_generate_token_header("${ALARM_GENERATED_DIR}/vscptokens.h")

# ---- The driver code (also used by the tests) ----
add_library(alarm_core OBJECT
  src/config.cpp
  src/event.cpp
  src/text.cpp
  src/engine.cpp
  src/driver.cpp
  src/channels/http.cpp
  src/channels/channels.cpp
  src/channels/modem.cpp
  ${VSCP_ROOT}/src/vscp/common/guid.cpp
  ${VSCP_ROOT}/src/vscp/common/vscphelper.cpp
  ${VSCP_ROOT}/src/common/vscphelper-common.cpp
  ${VSCP_ROOT}/src/common/crc.c
  ${VSCP_ROOT}/src/common/crc8.c
  ${VSCP_ROOT}/src/common/vscp-aes.c
  ${VSCP_ROOT}/src/common/vscpbase64.c
  ${VSCP_ROOT}/src/common/vscpmd5.c
)
target_include_directories(alarm_core PUBLIC
  ${CMAKE_SOURCE_DIR}/src
  ${ALARM_GENERATED_DIR}
  ${VSCP_ROOT}/src/vscp/common
  ${VSCP_ROOT}/src/common
  ${VSCP_NLOHMANN_INCLUDE_DIR}
  ${VSCP_SPDLOG_INCLUDE_DIR}
  ${VSCP_MUSTACHE_INCLUDE_DIR}
  $<$<BOOL:${WIN32}>:${VSCP_ROOT}/src/common/windows>
  $<$<BOOL:${WIN32}>:${VSCP_ROOT}/src/vscp/common/win32helpers>
)
target_link_libraries(alarm_core PUBLIC
  CURL::libcurl
  Threads::Threads
  OpenSSL::SSL
  OpenSSL::Crypto
  EXPAT::EXPAT
  $<$<BOOL:${WIN32}>:ws2_32>
  $<$<AND:$<BOOL:${UNIX}>,$<NOT:$<BOOL:${APPLE}>>>:dl>
)
# Everything but the driver API stays inside the driver, so it never binds
# to (or replaces) the spdlog, fmt, json or vscp helper code of the daemon
# that loads it (vscp-tcpip-daemon or vscp-mqtt-daemon)
if(NOT WIN32)
  set_target_properties(alarm_core PROPERTIES
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Function-local statics in headers (the spdlog registry) are otherwise
    # "unique" symbols that the dynamic linker merges across loaded objects
    target_compile_options(alarm_core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>)
  endif()
endif()

# ---- The driver library ----
add_library(vscpl2drv-alarm SHARED src/vscpl2drv-alarm.cpp)
target_link_libraries(vscpl2drv-alarm PRIVATE alarm_core)
set_target_properties(vscpl2drv-alarm PROPERTIES PREFIX "lib")
if(NOT WIN32)
  set_target_properties(vscpl2drv-alarm PROPERTIES
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  if(NOT APPLE)
    target_link_options(vscpl2drv-alarm PRIVATE
      "LINKER:--version-script=${CMAKE_SOURCE_DIR}/cmake/driver-exports.map"
      "LINKER:-Bsymbolic"
      "LINKER:--no-undefined")
    set_property(TARGET vscpl2drv-alarm APPEND PROPERTY
      LINK_DEPENDS "${CMAKE_SOURCE_DIR}/cmake/driver-exports.map")
  endif()
endif()

# ---- Tests ----
if(VSCPL2DRV_ALARM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# ---- Install ----
# Linux packages go under /usr (CMake's default is /usr/local)
if(UNIX AND NOT APPLE AND CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Install prefix" FORCE)
endif()
include(GNUInstallDirs)
if(WIN32)
  # The DLLs the driver needs go next to it (the daemons load drivers with
  # LOAD_WITH_ALTERED_SEARCH_PATH, so they are found there), and the MSVC
  # runtime with them
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
    set(_dll_dirs "")
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
      list(APPEND _dll_dirs "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    endif()
    install(TARGETS vscpl2drv-alarm
      RUNTIME_DEPENDENCIES
        DIRECTORIES ${_dll_dirs}
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES ".*[Ss]ystem32/.*\\.dll$" ".*[Ss]ys[Ww][Oo][Ww]64/.*\\.dll$"
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  else()
    install(TARGETS vscpl2drv-alarm RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
  include(InstallRequiredSystemLibraries)
  install(FILES resources/vscpl2drv-alarm.json README.md LICENSE DESTINATION share/vscpl2drv-alarm)
else()
  # Where the VSCP daemons look for Level II drivers
  install(TARGETS vscpl2drv-alarm LIBRARY DESTINATION /var/lib/vscp/drivers/level2)
  install(FILES resources/vscpl2drv-alarm.json DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/vscpl2drv-alarm)
  install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()

# ---- Packages ----
set(CPACK_PACKAGE_NAME "vscpl2drv-alarm")
set(CPACK_PACKAGE_VENDOR "the VSCP Project")
set(CPACK_PACKAGE_CONTACT "akhe@vscp.org")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "VSCP Level II driver that sends alarms (e-mail, Telegram, Signal, SMS, webhooks) and alarm events")
set(CPACK_PACKAGE_VERSION_MAJOR "${MAJOR_VERSION}")
set(CPACK_PACKAGE_VERSION_MINOR "${MINOR_VERSION}")
set(CPACK_PACKAGE_VERSION_PATCH "${RELEASE_VERSION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/grodansparadis/vscpl2drv-alarm")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
if(NOT WIN32)
  # The driver goes to an absolute path (/var/lib/vscp/drivers/level2):
  # stage it inside the package, also for .tar.gz
  set(CPACK_SET_DESTDIR ON)
endif()
if(WIN32)
  set(CPACK_GENERATOR "ZIP")
elseif(APPLE)
  set(CPACK_GENERATOR "TGZ")
else()
  set(CPACK_GENERATOR "DEB;TGZ")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON) # The libraries it was built with (libcurl, libssl ...)
  set(CPACK_DEBIAN_PACKAGE_SECTION "net")
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
endif()
include(CPack)
