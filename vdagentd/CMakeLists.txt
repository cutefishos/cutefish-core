project(cutefish-vdagentd)
set(TARGET cutefish-vdagentd)

find_package(PkgConfig REQUIRED)
pkg_check_modules(VdAgentdSystemd REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(VdAgentdUdev REQUIRED IMPORTED_TARGET libudev)

# What the daemon decides, without I/O; the tests build it too.
add_library(cutefish-vdagentd-logic STATIC pointer.cpp pointer.h relay.cpp relay.h)
set_target_properties(cutefish-vdagentd-logic PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(cutefish-vdagentd-logic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cutefish-vdagentd-logic PUBLIC cutefish-vdagent-logic)

add_executable(${TARGET}
    main.cpp
    agentserver.cpp
    agentserver.h
    daemon.cpp
    daemon.h
    displaysize.cpp
    displaysize.h
    sessionaccess.cpp
    sessionaccess.h
    uinputpointer.cpp
    uinputpointer.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../cutefish-services/vdagent/vdagentchannel.cpp
)
set_target_properties(${TARGET} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(${TARGET} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../cutefish-services/vdagent)
target_link_libraries(${TARGET} PRIVATE
    cutefish-vdagentd-logic
    Cutefish::ToolkitBase
    PkgConfig::VdAgentdSystemd
    PkgConfig::VdAgentdUdev
)

configure_file(cutefish-vdagentd.service.in cutefish-vdagentd.service @ONLY)

install(TARGETS ${TARGET} DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/cutefish-vdagentd.service DESTINATION lib/systemd/system)
