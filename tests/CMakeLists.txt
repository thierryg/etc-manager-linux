# GoogleTest and GoogleMock: installed package, distribution sources, then download.
find_package(GTest QUIET)
if(NOT TARGET GTest::gmock)
  if(EXISTS /usr/src/googletest/CMakeLists.txt)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    add_subdirectory(/usr/src/googletest ${CMAKE_BINARY_DIR}/googletest EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
    FetchContent_MakeAvailable(googletest)
  endif()
  set(ETCMGR_GMOCK gmock)
else()
  set(ETCMGR_GMOCK GTest::gmock)
endif()

find_package(Qt6 REQUIRED COMPONENTS Test)
include(GoogleTest)

function(etcmgr_add_test name)
  cmake_parse_arguments(ARG "" "" "SOURCES;LIBRARIES" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE ${ARG_LIBRARIES} Qt6::Test ${ETCMGR_GMOCK})
  gtest_discover_tests(${name}
    DISCOVERY_TIMEOUT 60
    PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

foreach(suite text manifest repository restore monitor service)
  etcmgr_add_test(test_${suite} SOURCES unit/test_${suite}.cpp unit/main.cpp
    LIBRARIES etcmgr_bus)
endforeach()

target_compile_definitions(test_service PRIVATE
  ETCMGR_POLICY_FILE="${PROJECT_SOURCE_DIR}/data/integration/io.github.thierryg.etcmanager.policy")

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui.cpp)
  etcmgr_add_test(test_gui
    SOURCES gui/test_gui.cpp gui/main.cpp ${PROJECT_SOURCE_DIR}/data/resources.qrc
    LIBRARIES etcmgr_gui)
  add_executable(screenshots EXCLUDE_FROM_ALL
    gui/screenshots.cpp ${PROJECT_SOURCE_DIR}/data/resources.qrc)
  target_include_directories(screenshots PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(screenshots PRIVATE etcmgr_gui Qt6::Test)
endif()

add_test(NAME scripts
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_scripts.sh ${PROJECT_SOURCE_DIR})
add_test(NAME cli
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli.sh
    $<TARGET_FILE:etc-managerd> $<TARGET_FILE:etc-manager-cli>)
set_tests_properties(cli scripts PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
