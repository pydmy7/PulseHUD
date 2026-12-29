# Reuse CMake's resolved compiler path. A bare clang++ in the preset can
# survive Objective-C++ detection without being resolved to an executable.
if(NOT CMAKE_OBJCXX_COMPILER AND NOT DEFINED ENV{OBJCXX})
    set(CMAKE_OBJCXX_COMPILER "${CMAKE_CXX_COMPILER}")
endif()
enable_language(OBJCXX)

# Xcode 16.4 includes arithmetic between distinct enums in ColorSyncDeprecated.h.
# Probe the actual Cocoa headers. Only this translation unit may need C++23.
include(CheckSourceCompiles)
block(PROPAGATE cocoa_standard)
    unset(CMAKE_CXX_STANDARD)
    unset(CMAKE_OBJCXX_STANDARD)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    foreach(standard IN ITEMS 26 23)
        set(CMAKE_REQUIRED_FLAGS "-std=c++${standard} -fobjc-arc")
        check_source_compiles(OBJCXX "
            #import <Cocoa/Cocoa.h>
            int main() { return 0; }
        " PULSEHUD_COCOA_OBJCXX${standard})
        if(PULSEHUD_COCOA_OBJCXX${standard})
            set(cocoa_standard "${standard}")
            break()
        endif()
    endforeach()
endblock()
if(NOT cocoa_standard)
    message(FATAL_ERROR "Cannot compile Cocoa headers with Objective-C++26 or Objective-C++23.")
endif()
message(STATUS "Using Objective-C++${cocoa_standard} for the Cocoa entry point")
# Older CMake versions can lack the flag even when the compiler accepts it.
set(CMAKE_OBJCXX${cocoa_standard}_STANDARD_COMPILE_OPTION "-std=c++${cocoa_standard}")

set(target PulseHUD)
add_executable(${target} main.mm)
set_target_properties(${target} PROPERTIES
    OBJCXX_STANDARD "${cocoa_standard}" OBJCXX_STANDARD_REQUIRED YES OBJCXX_EXTENSIONS NO)
target_compile_options(${target} PRIVATE -fobjc-arc)
target_link_libraries(${target} PRIVATE PulseCore "-framework Cocoa")

install(PROGRAMS pulsehud-metal.sh DESTINATION .)
install(FILES MetalCapture.h DESTINATION include)
