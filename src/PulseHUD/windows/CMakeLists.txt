set(target PulseHUD)
add_executable(${target} WIN32 main.cpp Options.h Overlay.cpp Overlay.h PulseHUD.rc)
target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}")
target_link_libraries(${target} PRIVATE PulseCore PresentMonCapture gdiplus shcore shell32)
