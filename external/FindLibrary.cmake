# Only headers are needed at build time. Volk loads the user's Vulkan runtime.
if(WIN32)
    enable_language(RC)
    if(NOT MSVC AND NOT CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        message(FATAL_ERROR "Use clang++ for the Windows MSVC ABI, clang-cl, or MSVC.")
    endif()
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/EHsc;/Zc:__cplusplus>")
    endif()
    cmake_host_system_information(RESULT sdk QUERY WINDOWS_REGISTRY
        "HKLM/SYSTEM/CurrentControlSet/Control/Session Manager/Environment" VALUE VULKAN_SDK)
endif()
find_path(Vulkan_INCLUDE_DIR vulkan/vulkan.h
    HINTS "$ENV{VULKAN_SDK}/Include" "$ENV{VULKAN_SDK}/include" "${sdk}/Include"
    DOC "Vulkan headers (1.3 or newer)" REQUIRED)
add_library(Vulkan::Headers INTERFACE IMPORTED GLOBAL)
set_target_properties(Vulkan::Headers PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${Vulkan_INCLUDE_DIR}")
find_package(Threads REQUIRED)
