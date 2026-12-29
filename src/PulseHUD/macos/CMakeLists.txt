# Reuse CMake's resolved compiler path. A bare clang++ in the preset can
# survive Objective-C++ detection without being resolved to an executable.
if(NOT CMAKE_OBJCXX_COMPILER AND NOT DEFINED ENV{OBJCXX})
    set(CMAKE_OBJCXX_COMPILER "${CMAKE_CXX_COMPILER}")
endif()
enable_language(OBJCXX)

# Some CMake versions know the C++26 flag for AppleClang but lack the
# corresponding Objective-C++ entry. Verify it before using it for .mm files.
if(NOT CMAKE_OBJCXX26_STANDARD_COMPILE_OPTION)
    include(CheckSourceCompiles)
    block()
        # Avoid inheriting the missing standard option during try_compile.
        unset(CMAKE_CXX_STANDARD)
        unset(CMAKE_OBJCXX_STANDARD)
        set(CMAKE_REQUIRED_FLAGS "-std=c++26")
        check_source_compiles(OBJCXX "
            static_assert(__cplusplus > 202302L);
            int main() { return 0; }
        " PULSEHUD_HAS_OBJCXX26)
    endblock()
    if(NOT PULSEHUD_HAS_OBJCXX26)
        message(FATAL_ERROR "PulseHUD needs clang++ with Objective-C++ support for -std=c++26.")
    endif()
    set(CMAKE_OBJCXX26_STANDARD_COMPILE_OPTION "-std=c++26")
endif()

set(target PulseHUD)
add_executable(${target} main.mm)
set_target_properties(${target} PROPERTIES
    OBJCXX_STANDARD "${CMAKE_CXX_STANDARD}" OBJCXX_STANDARD_REQUIRED YES OBJCXX_EXTENSIONS NO)
target_compile_options(${target} PRIVATE -fobjc-arc)
target_link_libraries(${target} PRIVATE PulseCore "-framework Cocoa")

install(PROGRAMS pulsehud-metal.sh DESTINATION .)
install(FILES MetalCapture.h DESTINATION include)
