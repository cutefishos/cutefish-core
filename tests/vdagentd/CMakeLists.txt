cmake_minimum_required(VERSION 3.22)
project(vdagentd_test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(CutefishToolkit REQUIRED)
find_package(GTest REQUIRED)
set(DAEMON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../vdagentd)
set(VDAGENT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../cutefish-services/vdagent)
add_executable(vdagentd_test pointer_test.cpp relay_test.cpp agent_server_test.cpp display_size_test.cpp
    ${DAEMON_DIR}/pointer.cpp
    ${DAEMON_DIR}/relay.cpp
    ${DAEMON_DIR}/agentserver.cpp
    ${DAEMON_DIR}/displaysize.cpp
    ${VDAGENT_DIR}/vdagentprotocol.cpp)
target_include_directories(vdagentd_test PRIVATE ${DAEMON_DIR} ${VDAGENT_DIR})
target_link_libraries(vdagentd_test PRIVATE Cutefish::ToolkitBase GTest::gtest_main)
enable_testing()
add_test(NAME vdagentd_test COMMAND vdagentd_test)
