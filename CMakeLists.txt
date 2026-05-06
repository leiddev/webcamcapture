cmake_minimum_required(VERSION 3.10)
project(WebcamCapture)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(ExternalProject)
# Include External Project
include(3rdparty/libjpeg.cmake)
include(3rdparty/libyuv.cmake)
include(3rdparty/x264.cmake)
include(3rdparty/live555.cmake)
include(3rdparty/freetype.cmake)
include(3rdparty/libfacedetection.cmake)
include(3rdparty/mp4v2.cmake)
include(3rdparty/fdk-aac.cmake)
if(UNIX)
    include(3rdparty/rockchip-mpp.cmake)
    include(3rdparty/rockchip-librga.cmake)
    include(3rdparty/alsa-lib.cmake)
endif()

add_executable(webcam_capture main.cpp)

if(WIN32)
    add_definitions(-DWIN32_LEAN_AND_MEAN)
    add_definitions(-DNOMINMAX)
    add_definitions(-D_CRT_SECURE_NO_WARNINGS)

    target_sources(webcam_capture PRIVATE
        src/vfw_capture.cpp
        src/directshow_capture.cpp
        src/wavein_capture.cpp
    )
    target_link_libraries(webcam_capture vfw32.lib comctl32.lib strmiids.lib uuid.lib ws2_32 shlwapi.lib)

else()
    find_package(Threads REQUIRED)

    target_sources(webcam_capture PRIVATE 
        src/v4l2_capture.cpp
        src/alsa_capture.cpp
        src/rockchip_encoder.cpp
        src/rockchip_jpeg_decoder.cpp
        src/dma_alloc.cpp
        src/rga_buffer.cpp
    )
    target_link_libraries(webcam_capture alsa-lib rockchip-mpp rockchip-librga ${CMAKE_THREAD_LIBS_INIT})
endif()

target_sources(webcam_capture PRIVATE
    src/webcam_interface.cpp
    src/webcam_factory.cpp
    src/test_pattern_capture.cpp
    src/audio_capture_interface.cpp
    src/audio_capture_factory.cpp
    src/test_wave_capture.cpp
    src/rgb_converter.cpp
    src/rgb_converter_libyuv.cpp
    src/rgb_converter_rga.cpp
    src/libyuv_jpeg_decoder.cpp
    src/jpeg_decoder_factory.cpp
    src/x264_encoder.cpp
    src/h264_encoder_factory.cpp
    src/rtsp_server.cpp
    src/osd_renderer.cpp
    src/pipeline.cpp
    src/face_detector.cpp
    src/mp4_writer.cpp
    src/mpegts_writer.cpp
    src/aac_writer.cpp
    src/video_writer_factory.cpp
    src/posix_storage.cpp
    src/win32_storage.cpp
    src/buffered_storage.cpp
    src/video_file_manager.cpp
    src/aac_encoder.cpp
    src/audio_pipeline.cpp
    src/scale_converter.cpp
    src/scale_converter_libyuv.cpp
    src/scale_converter_rga.cpp
)

# for libfacedetection
FIND_PACKAGE(OpenMP)
if(OPENMP_FOUND)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${OpenMP_CXX_FLAGS}")
endif()

target_include_directories(webcam_capture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(webcam_capture x264 libyuv libjpeg live555 freetype libfacedetection mp4v2 fdk-aac)
target_compile_definitions(webcam_capture PRIVATE NO_OPENSSL LIVEMEDIA_API= MP4V2_USE_STATIC_LIB)

# Unit test for BufferedStorageDevice
add_executable(buffered_storage_test
    test/buffered_storage_test.cpp
    src/buffered_storage.cpp
    src/posix_storage.cpp
    src/win32_storage.cpp
)
target_include_directories(buffered_storage_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Performance test for BufferedStorageDevice
add_executable(buffered_storage_perf_test
    test/buffered_storage_perf_test.cpp
    src/buffered_storage.cpp
    src/posix_storage.cpp
    src/win32_storage.cpp
)
target_include_directories(buffered_storage_perf_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

message(STATUS "Build completed for ${CMAKE_SYSTEM_NAME}")
message(STATUS "C compiler: ${CMAKE_C_COMPILER}")
message(STATUS "C++ compiler: ${CMAKE_CXX_COMPILER}")
