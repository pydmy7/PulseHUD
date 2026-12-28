add_library(PresentData STATIC
    PresentData/Debug.cpp
    PresentData/GpuTrace.cpp
    PresentData/PresentMonTraceConsumer.cpp
    PresentData/PresentMonTraceSession.cpp
    PresentData/TraceConsumer.cpp
    IntelPresentMon/CommonUtilities/Hash.cpp)
target_compile_definitions(PresentData PUBLIC PRESENTMON_ENABLE_DEBUG_TRACE=0 UNICODE _UNICODE)
target_include_directories(PresentData SYSTEM PUBLIC .)
target_link_libraries(PresentData PUBLIC advapi32 tdh)
install(FILES LICENSE.txt NOTICE.txt DESTINATION licenses/PresentMon)
