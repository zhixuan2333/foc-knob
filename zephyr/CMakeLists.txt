cmake_minimum_required(VERSION 3.20.0)

# KNOB_MOTOR=any_motor limits the output to 1.0 V, see any_motor.conf
if(KNOB_MOTOR)
  set(EXTRA_CONF_FILE ${CMAKE_CURRENT_LIST_DIR}/${KNOB_MOTOR}.conf)
endif()

# KNOB_FIRMWARE=dial speaks the protocol of the Detent Dial page (dial-ui/) instead of docs/PROTOCOL.md
if(KNOB_FIRMWARE STREQUAL dial)
  list(APPEND EXTRA_CONF_FILE ${CMAKE_CURRENT_LIST_DIR}/dial.conf)
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(foc_knob)

# knob.h and foc_math.h are shared with test/sim.cpp
set(KNOB_INCLUDE ${CMAKE_CURRENT_LIST_DIR}/../include CACHE PATH "where knob.h is")
target_include_directories(app PRIVATE ${KNOB_INCLUDE})

file(GLOB sources CONFIGURE_DEPENDS src/*.cpp)
if(KNOB_FIRMWARE STREQUAL dial)
  set(engine ${CMAKE_CURRENT_LIST_DIR}/../third_party/detent-dial)
  list(FILTER sources EXCLUDE REGEX "/(main|control|protocol)\\.cpp$")
  list(APPEND sources dial/dial.cpp ${engine}/dd_engine.cpp ${engine}/dd_protocol.cpp)
  target_include_directories(app PRIVATE src dial ${engine})
  target_compile_definitions(app PRIVATE KNOB_DIAL DD_MAX_TABLE=128)
endif()
target_sources(app PRIVATE ${sources})
if(CONFIG_KNOB_ANY_MOTOR)
  target_compile_definitions(app PRIVATE V_LIMIT_VOLTS=1.0f V_START_VOLTS=0.3f)
else()
  target_compile_definitions(app PRIVATE V_LIMIT_VOLTS=5.8f V_START_VOLTS=5.0f)
endif()
