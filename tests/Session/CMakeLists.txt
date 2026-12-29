add_executable(SessionTests src/SessionTests.cpp)
target_link_libraries(SessionTests PRIVATE PulseCore)
generatePath(SessionTests)
add_test(NAME Session COMMAND SessionTests)
set_tests_properties(Session PROPERTIES TIMEOUT 15)

# The standalone launcher can pass through an executable even on Linux.
add_test(NAME MetalScript COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/MetalLauncher.sh"
    sh "${PROJECT_SOURCE_DIR}/src/PulseHUD/macos/pulsehud-metal.sh")
if(APPLE)
    add_test(NAME MetalLauncher COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/MetalLauncher.sh"
        "$<TARGET_FILE:PulseHUD>" --metal)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(PULSEHUD_TEST_X11 "Test Vulkan presentation and the X11 overlay under Xvfb" OFF)
    if(PULSEHUD_TEST_X11)
        find_program(XVFB_RUN xvfb-run REQUIRED)
        find_program(VKCUBE vkcube REQUIRED)
        find_program(XWININFO xwininfo REQUIRED)
        add_test(NAME X11Vulkan COMMAND "${XVFB_RUN}" -a -e /dev/stderr
            sh "${CMAKE_CURRENT_SOURCE_DIR}/X11Vulkan.sh" "$<TARGET_FILE:PulseHUD>" "${VKCUBE}" "${XWININFO}")
        set_tests_properties(X11Vulkan PROPERTIES TIMEOUT 30)
    endif()
endif()
