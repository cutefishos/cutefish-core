cmake_minimum_required(VERSION 3.22)
project(vdagent_test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(CutefishToolkit REQUIRED)
find_package(GTest REQUIRED)
set(SERVICE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../cutefish-services)
add_executable(vdagent_test vdagent_protocol_test.cpp vdagent_bridge_test.cpp
    ${SERVICE_DIR}/log.cpp
    ${SERVICE_DIR}/vdagent/selectionfilter.cpp
    ${SERVICE_DIR}/vdagent/vdagentbridge.cpp
    ${SERVICE_DIR}/vdagent/vdagentprotocol.cpp)
target_include_directories(vdagent_test PRIVATE ${SERVICE_DIR} ${SERVICE_DIR}/vdagent)
target_link_libraries(vdagent_test PRIVATE Cutefish::ToolkitBase GTest::gtest_main)
enable_testing()
add_test(NAME vdagent_test COMMAND vdagent_test)
