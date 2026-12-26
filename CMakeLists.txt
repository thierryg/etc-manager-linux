cmake_minimum_required(VERSION 3.22)

include(cmake/SelectCompiler.cmake)

project(etc-manager-linux
  VERSION 1.0.0
  DESCRIPTION "Records, explains and reverts the changes made in /etc"
  LANGUAGES CXX)

option(ETCMGR_BUILD_TESTS "Build the unit, GUI and script tests" ON)
option(ETCMGR_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(ETCMGR_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ETCMGR_COVERAGE "Instrument the code for gcov/lcov" OFF)
set(ETCMGR_INIT "systemd" CACHE STRING "Service manager integration: systemd, openrc or none")
set_property(CACHE ETCMGR_INIT PROPERTY STRINGS systemd openrc none)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
include(CheckCXXSourceCompiles)

set(CMAKE_REQUIRED_FLAGS "${CMAKE_CXX23_STANDARD_COMPILE_OPTION}")
check_cxx_source_compiles("
  #include <expected>
  int main() { std::expected<int, int> v = 0; return *v; }" ETCMGR_HAS_EXPECTED)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT ETCMGR_HAS_EXPECTED)
  message(FATAL_ERROR
    "The C++ compiler does not provide std::expected. Use GCC 12 or later "
    "(for example: cmake -DCMAKE_CXX_COMPILER=g++-12).")
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core DBus Gui Widgets Network Svg)

add_library(etcmgr_options INTERFACE)
target_compile_options(etcmgr_options INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor -Woverloaded-virtual
  $<$<BOOL:${ETCMGR_WARNINGS_AS_ERRORS}>:-Werror>
  $<$<BOOL:${ETCMGR_SANITIZERS}>:-fsanitize=address,undefined -fno-omit-frame-pointer>
  $<$<BOOL:${ETCMGR_COVERAGE}>:--coverage -O0>
  -fstack-protector-strong)
target_compile_definitions(etcmgr_options INTERFACE
  ETCMGR_VERSION="${PROJECT_VERSION}" QT_NO_CAST_TO_ASCII
  $<$<AND:$<CONFIG:Release>,$<NOT:$<BOOL:${ETCMGR_SANITIZERS}>>>:_FORTIFY_SOURCE=2>)
target_link_options(etcmgr_options INTERFACE
  -Wl,-z,relro,-z,now
  $<$<BOOL:${ETCMGR_SANITIZERS}>:-fsanitize=address,undefined>
  $<$<BOOL:${ETCMGR_COVERAGE}>:--coverage>)

add_subdirectory(src)

if(ETCMGR_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Desktop integration, inside the installation prefix.
install(FILES data/etc-manager.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/etc-manager.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/io.github.thierryg.etc-manager.metainfo.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/etc-manager-linux)

# System integration. D-Bus, polkit and the service managers only read fixed
# directories, so these paths do not depend on the prefix.
set(ETCMGR_DAEMON_PATH "${CMAKE_INSTALL_FULL_SBINDIR}/etc-managerd")
foreach(file io.github.thierryg.EtcManager1.service etc-managerd.service etc-managerd.openrc)
  configure_file(data/integration/${file}.in ${CMAKE_BINARY_DIR}/integration/${file} @ONLY)
endforeach()
install(FILES data/integration/io.github.thierryg.EtcManager1.conf
  DESTINATION /usr/share/dbus-1/system.d)
install(FILES data/integration/io.github.thierryg.etcmanager.policy
  DESTINATION /usr/share/polkit-1/actions)
if(ETCMGR_INIT STREQUAL "systemd")
  install(FILES ${CMAKE_BINARY_DIR}/integration/io.github.thierryg.EtcManager1.service
    DESTINATION /usr/share/dbus-1/system-services)
  install(FILES ${CMAKE_BINARY_DIR}/integration/etc-managerd.service
    DESTINATION /etc/systemd/system)
elseif(ETCMGR_INIT STREQUAL "openrc")
  install(PROGRAMS ${CMAKE_BINARY_DIR}/integration/etc-managerd.openrc
    DESTINATION /etc/init.d RENAME etc-managerd)
endif()
