set(target PresentMonCapture)
add_library(${target} STATIC LocalCapture.cpp SharedCapture.cpp Capture.h CaptureRecovery.h
    PresentationTarget.cpp PresentationTarget.h)
target_include_directories(${target} PUBLIC .)
target_compile_definitions(${target} PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(${target} PUBLIC PulseCore PRIVATE PresentData)
