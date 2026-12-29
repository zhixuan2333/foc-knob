cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(foc_knob)

set(engine ${CMAKE_CURRENT_LIST_DIR}/../third_party/detent-dial)
file(GLOB sources CONFIGURE_DEPENDS src/*.cpp)
target_sources(app PRIVATE ${sources} ${engine}/dd_engine.cpp ${engine}/dd_protocol.cpp)
target_include_directories(app PRIVATE src ${engine})
target_compile_definitions(app PRIVATE DD_MAX_TABLE=128)
