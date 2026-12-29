set(target PulseHUD)
add_executable(${target} WIN32 main.cpp Options.h Overlay.cpp Overlay.h PulseHUD.rc)
# Ninja cannot infer the icon and RCDATA inputs from the resource compiler.
set_property(SOURCE PulseHUD.rc APPEND PROPERTY OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/assets/fps.ico"
    "${PROJECT_SOURCE_DIR}/LICENSE"
    "${PROJECT_SOURCE_DIR}/external/PresentMon/LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/external/PresentMon/NOTICE.txt"
    "${PROJECT_SOURCE_DIR}/external/imgui/LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/external/imgui/NOTICE.txt"
    "${PROJECT_SOURCE_DIR}/external/volk/LICENSE.txt")
target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}")
target_link_libraries(${target} PRIVATE PulseCore PresentMonCapture gdiplus shcore shell32)
