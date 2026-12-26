file(GLOB ETCMGR_CORE_SOURCES CONFIGURE_DEPENDS core/*.cpp core/*.h)
add_library(etcmgr_core STATIC ${ETCMGR_CORE_SOURCES})
target_include_directories(etcmgr_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(etcmgr_core PUBLIC Qt6::Core etcmgr_options)
target_precompile_headers(etcmgr_core PRIVATE <QtCore> <expected> <memory>)

file(GLOB ETCMGR_BUS_SOURCES CONFIGURE_DEPENDS client/*.cpp client/*.h daemon/BusService.*
  daemon/PolkitAuthorizer.*)
add_library(etcmgr_bus STATIC ${ETCMGR_BUS_SOURCES})
target_link_libraries(etcmgr_bus PUBLIC etcmgr_core Qt6::DBus)

file(GLOB_RECURSE ETCMGR_GUI_SOURCES CONFIGURE_DEPENDS gui/*.cpp gui/*.h)
add_library(etcmgr_gui STATIC ${ETCMGR_GUI_SOURCES})
target_link_libraries(etcmgr_gui PUBLIC etcmgr_bus Qt6::Widgets Qt6::Network Qt6::Svg)
target_precompile_headers(etcmgr_gui PRIVATE <QtCore> <QtWidgets> <expected>)

add_executable(etc-managerd daemon/main.cpp)
target_link_libraries(etc-managerd PRIVATE etcmgr_bus)

add_executable(etc-manager app/main.cpp ${PROJECT_SOURCE_DIR}/data/resources.qrc)
target_link_libraries(etc-manager PRIVATE etcmgr_gui)

add_executable(etc-manager-cli cli/main.cpp)
target_link_libraries(etc-manager-cli PRIVATE etcmgr_bus)

install(TARGETS etc-manager etc-manager-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS etc-managerd RUNTIME DESTINATION ${CMAKE_INSTALL_SBINDIR})
