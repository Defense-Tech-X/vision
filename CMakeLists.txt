cmake_minimum_required(VERSION 3.21)
project(vision LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_definitions(UNICODE _UNICODE NOMINMAX)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
endif()

add_executable(vision-host
    host/main.cpp
    host/DxgiCaptureService.cpp
    host/SharedFrameWriter.cpp
    common/VisionSettings.cpp
)
target_include_directories(vision-host PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/host
)
target_link_libraries(vision-host PRIVATE d3d11 dxgi d3dcompiler ole32 winmm)

add_custom_command(TARGET vision-host POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/host/preprocess.hlsl"
        "$<TARGET_FILE_DIR:vision-host>/preprocess.hlsl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/vision-settings"
        "$<TARGET_FILE_DIR:vision-host>/vision-settings"
    VERBATIM
)

find_package(OpenCV REQUIRED COMPONENTS core imgproc video)

add_executable(vision-client
    client/main.cpp
    client/SharedFrameReader.cpp
    client/SharedPointsWriter.cpp
    client/FeatureTrackingService.cpp
    client/CameraTurn.cpp
    client/HudMask.cpp
    client/PointReferences.cpp
    client/TrackRequestsServer.cpp
    client/ReferenceTracker.cpp
    common/VisionSettings.cpp
)
target_include_directories(vision-client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/client
)
target_link_libraries(vision-client PRIVATE ${OpenCV_LIBS} windowscodecs ole32 winmm)

add_executable(vision-film
    film/main.cpp
    client/SharedFrameReader.cpp
    common/VisionSettings.cpp
)
target_include_directories(vision-film PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/client
)
