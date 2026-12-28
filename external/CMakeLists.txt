add_library(volk STATIC volk/volk.c)
target_include_directories(volk SYSTEM PUBLIC volk)
target_link_libraries(volk PUBLIC Vulkan::Headers PRIVATE ${CMAKE_DL_LIBS})

add_library(imgui STATIC imgui/imgui.cpp imgui/imgui_draw.cpp imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp imgui/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui SYSTEM PUBLIC imgui imgui/backends)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK IMGUI_DISABLE_DEMO_WINDOWS)
target_link_libraries(imgui PUBLIC volk)

if(WIN32)
    add_subdirectory(PresentMon)
endif()
install(FILES volk/LICENSE.txt DESTINATION licenses/volk)
install(FILES imgui/LICENSE.txt imgui/NOTICE.txt DESTINATION licenses/imgui)
