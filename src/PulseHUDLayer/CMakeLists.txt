set(target PulseHUDLayer)
add_library(${target} SHARED PulseHUDLayer.cpp)
target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/src/PulseCore")
# The Vulkan loader calls this library. All Vulkan functions come from the
# negotiated chain, so linking the library back to the loader is unnecessary.
target_link_libraries(${target} PRIVATE Vulkan::Headers)
set_target_properties(${target} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)

set(manifest "$<TARGET_FILE_DIR:${target}>/VkLayer_PulseHUD.json")
file(GENERATE OUTPUT "${manifest}" INPUT "${CMAKE_CURRENT_SOURCE_DIR}/VkLayer_PulseHUD.json.in")
install(TARGETS ${target} LIBRARY DESTINATION .)
install(FILES "${manifest}" DESTINATION .)
