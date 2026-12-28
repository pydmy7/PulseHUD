find_package(X11 REQUIRED COMPONENTS Xext Xrandr Xrender)

set(target PulseHUD)
add_executable(${target} main.cpp)
target_link_libraries(${target} PRIVATE
    PulseCore
    X11::X11 X11::Xext X11::Xrandr X11::Xrender
)
