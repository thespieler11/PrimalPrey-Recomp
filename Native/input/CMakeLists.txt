cmake_minimum_required(VERSION 3.20)
project(PreyInput LANGUAGES CXX)

find_package(Threads REQUIRED)
add_library(prey_input STATIC input.cpp controller.cpp controller_picker.cpp controller_host.cpp profile_store.cpp controls_menu.cpp idle_check.cpp)
target_link_libraries(prey_input PUBLIC Threads::Threads)
target_compile_features(prey_input PUBLIC cxx_std_17)
target_include_directories(prey_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(WIN32)
    target_link_libraries(prey_input PUBLIC xinput)
endif()

option(PREY_INPUT_SDL "Compile the optional SDL3 gamepad adapter" OFF)
if(PREY_INPUT_SDL)
    target_sources(prey_input PRIVATE sdl_driver.cpp)
    find_package(SDL3 3.2 CONFIG REQUIRED)
    target_link_libraries(prey_input PUBLIC SDL3::SDL3)
    target_compile_definitions(prey_input PUBLIC PREY_INPUT_SDL)
endif()

enable_testing()
add_executable(input_tests tests.cpp)
target_link_libraries(input_tests PRIVATE prey_input)
add_test(NAME synthetic_input COMMAND input_tests)

if(PREY_INPUT_SDL)
    add_executable(pad_monitor monitor.cpp)
    target_link_libraries(pad_monitor PRIVATE prey_input)
    if(WIN32)
        target_compile_definitions(pad_monitor PRIVATE NOMINMAX UNICODE _UNICODE)
        target_link_libraries(pad_monitor PRIVATE gdiplus)
    endif()
    if(WIN32 AND TARGET SDL3::SDL3-shared)
        add_custom_command(TARGET pad_monitor POST_BUILD COMMAND ${CMAKE_COMMAND}
            -E copy_if_different "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:pad_monitor>")
    endif()
    add_test(NAME virtual_controller COMMAND pad_monitor --virtual)
endif()

find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    if(PREY_INPUT_SDL)
        add_executable(timing_tests timing_tests.cpp)
        target_compile_definitions(timing_tests PRIVATE NOMINMAX)
        target_link_libraries(timing_tests PRIVATE prey_input)
        add_test(NAME recording_timing COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_timing.py" "$<TARGET_FILE:timing_tests>")
        add_test(NAME shortcut_recording COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_recording.py" "$<TARGET_FILE:pad_monitor>")
    endif()
    add_test(NAME host_recovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_recovery.py")
    add_test(NAME recovery_watch COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_watch.py")
    add_test(NAME retry_trials COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_retry.py")
    add_test(NAME controller_trials COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_trials.py")
    add_test(NAME monitor_sticks COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_sticks.py")
    add_test(NAME monitor_triggers COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_triggers.py")
    add_test(NAME monitor_pairs COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_pairs.py")
    add_test(NAME binding_inventory COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_inventory.py")
    add_test(NAME steam_layout COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_layout.py")
endif()

add_executable(controller_tests controller_tests.cpp)
target_link_libraries(controller_tests PRIVATE prey_input)
add_test(NAME controller_session COMMAND controller_tests)

add_executable(replay_tests replay_tests.cpp)
target_link_libraries(replay_tests PRIVATE prey_input)
add_test(NAME archived_input COMMAND replay_tests "${CMAKE_CURRENT_SOURCE_DIR}/../../Docs/controls/evidence")

add_executable(route_tests route_tests.cpp)
target_link_libraries(route_tests PRIVATE prey_input)
add_test(NAME staged_routes COMMAND route_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/../../staged/controls/steam/bindings.csv")

add_executable(host_route_audit host_route_audit.cpp)
target_link_libraries(host_route_audit PRIVATE prey_input)
add_test(NAME host_routes COMMAND host_route_audit)
add_test(NAME recovery_drift COMMAND host_route_audit --drift)
if(WIN32 AND TARGET SDL3::SDL3-shared AND PREY_INPUT_SDL)
    add_dependencies(host_route_audit pad_monitor) # stages the SDL runtime for both
endif()

add_executable(profile_tests profile_tests.cpp)
target_link_libraries(profile_tests PRIVATE prey_input)
add_test(NAME controller_profiles COMMAND profile_tests)

add_executable(store_tests store_tests.cpp)
target_link_libraries(store_tests PRIVATE prey_input)
add_test(NAME profile_storage COMMAND store_tests)

add_executable(profile_conflict_tests profile_conflict_tests.cpp)
target_link_libraries(profile_conflict_tests PRIVATE prey_input)
add_test(NAME profile_conflicts COMMAND profile_conflict_tests)

add_executable(recovery_prompt_tests recovery_prompt_tests.cpp)
target_link_libraries(recovery_prompt_tests PRIVATE prey_input)
add_test(NAME recovery_prompt COMMAND recovery_prompt_tests)

add_executable(menu_tests menu_tests.cpp)
target_link_libraries(menu_tests PRIVATE prey_input)
add_test(NAME controls_menu COMMAND menu_tests)

add_executable(calibration_tests calibration_tests.cpp)
target_link_libraries(calibration_tests PRIVATE prey_input)
add_test(NAME idle_calibration COMMAND calibration_tests)

add_executable(picker_tests picker_tests.cpp)
target_link_libraries(picker_tests PRIVATE prey_input)
add_test(NAME controller_selection COMMAND picker_tests)

add_executable(host_tests host_tests.cpp)
target_link_libraries(host_tests PRIVATE prey_input)
add_test(NAME controller_host COMMAND host_tests)

add_executable(driver_tests driver_tests.cpp)
target_link_libraries(driver_tests PRIVATE prey_input)
add_test(NAME controller_drivers COMMAND driver_tests)
