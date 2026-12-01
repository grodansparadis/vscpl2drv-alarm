# Tests for vscpl2drv-alarm (-DVSCPL2DRV_ALARM_BUILD_TESTS=ON, then ctest)

# Configuration, templates and the rules
add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE alarm_core)
add_test(NAME core COMMAND test_core ${CMAKE_SOURCE_DIR}/resources/vscpl2drv-alarm.json)

# The notification channels against local mock servers (POSIX: sockets and a
# pseudo terminal for the modem)
if(NOT WIN32)
  add_executable(test_channels test_channels.cpp)
  target_link_libraries(test_channels PRIVATE alarm_core $<$<NOT:$<BOOL:${APPLE}>>:util>)
  add_test(NAME channels COMMAND test_channels)
  set_tests_properties(channels PROPERTIES TIMEOUT 120)
endif()

# The built driver through its API, end to end
if(NOT WIN32)
  add_executable(test_driver test_driver.cpp)
  target_link_libraries(test_driver PRIVATE alarm_core ${CMAKE_DL_LIBS})
  add_dependencies(test_driver vscpl2drv-alarm)
  add_test(NAME driver COMMAND test_driver $<TARGET_FILE:vscpl2drv-alarm>)
  set_tests_properties(driver PROPERTIES TIMEOUT 120)
endif()

# The driver loaded like the daemons do, by a program that links nothing
add_executable(load_driver load_driver.c)
if(UNIX)
  target_link_libraries(load_driver PRIVATE ${CMAKE_DL_LIBS})
endif()
add_dependencies(load_driver vscpl2drv-alarm)
add_test(NAME load COMMAND load_driver $<TARGET_FILE:vscpl2drv-alarm>)
