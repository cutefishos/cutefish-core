cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(cutefish-vdagent LANGUAGES C CXX)
    find_package(CutefishToolkit REQUIRED)
    find_package(CutefishClients REQUIRED COMPONENTS display)
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(VdAgentWayland REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(VdAgentProtocols REQUIRED wayland-protocols>=1.39)
pkg_get_variable(VDAGENT_PROTOCOL_DIR wayland-protocols pkgdatadir)
pkg_get_variable(VDAGENT_SCANNER wayland-scanner wayland_scanner)
set(VDAGENT_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${VDAGENT_GENERATED_DIR})
set(xml ${VDAGENT_PROTOCOL_DIR}/staging/ext-data-control/ext-data-control-v1.xml)
set(header ${VDAGENT_GENERATED_DIR}/ext-data-control-v1-client-protocol.h)
set(code ${VDAGENT_GENERATED_DIR}/ext-data-control-v1-protocol.c)
add_custom_command(OUTPUT ${header} ${code}
    COMMAND ${VDAGENT_SCANNER} client-header ${xml} ${header}
    COMMAND ${VDAGENT_SCANNER} private-code ${xml} ${code}
    DEPENDS ${xml} VERBATIM)

# The protocol and the bridge's logic, without I/O.
add_library(cutefish-vdagent-logic STATIC
    vdagentbridge.cpp vdagentbridge.h vdagentprotocol.cpp vdagentprotocol.h guestclipboard.h
    selectionfilter.cpp selectionfilter.h)
set_target_properties(cutefish-vdagent-logic PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(cutefish-vdagent-logic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(cutefish-vdagent-logic PUBLIC Cutefish::ToolkitBase)

add_library(cutefish-vdagent-backend STATIC
    vdagent.cpp vdagent.h vdagentchannel.cpp vdagentchannel.h waylandguestclipboard.cpp waylandguestclipboard.h
    ${header} ${code})
set_target_properties(cutefish-vdagent-backend PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(cutefish-vdagent-backend PRIVATE ${VDAGENT_GENERATED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(cutefish-vdagent-backend PUBLIC cutefish-vdagent-logic
    PRIVATE Cutefish::DisplayClient cutefish-clipboard-backend PkgConfig::VdAgentWayland)
