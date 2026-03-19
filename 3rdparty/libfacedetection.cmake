# External build: libfacedetection

# 自动检测平台并配置 SIMD 选项
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    # ARM 64位平台 - 使用 NEON
    set(FACEDETECT_ENABLE_NEON ON)
    set(FACEDETECT_ENABLE_AVX2 OFF)
    set(FACEDETECT_ENABLE_AVX512 OFF)
    message(STATUS "libfacedetection: ARM64 platform detected, enabling NEON")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    # x86_64 平台 - 使用 AVX2/AVX512
    set(FACEDETECT_ENABLE_NEON OFF)
    set(FACEDETECT_ENABLE_AVX2 ON)
    set(FACEDETECT_ENABLE_AVX512 OFF)
    message(STATUS "libfacedetection: x86_64 platform detected, enabling AVX2")
else()
    # 其他平台 - 关闭所有 SIMD 优化
    set(FACEDETECT_ENABLE_NEON OFF)
    set(FACEDETECT_ENABLE_AVX2 OFF)
    set(FACEDETECT_ENABLE_AVX512 OFF)
    message(STATUS "libfacedetection: Unknown platform, SIMD optimizations disabled")
endif()

if(WIN32)
    set(LIBFACEDETECTION_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libfacedetection-install/lib/facedetection.lib
    )
else()
    set(LIBFACEDETECTION_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libfacedetection-install/lib/libfacedetection.a
    )
endif()

ExternalProject_Add(
    libfacedetection-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libfacedetection-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/libfacedetection

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libfacedetection-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libfacedetection-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DBUILD_SHARED_LIBS=OFF
        -DDEMO=OFF
        -DENABLE_NEON=${FACEDETECT_ENABLE_NEON}
        -DENABLE_AVX2=${FACEDETECT_ENABLE_AVX2}
        -DENABLE_AVX512=${FACEDETECT_ENABLE_AVX512}

    BUILD_BYPRODUCTS
        ${LIBFACEDETECTION_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(libfacedetection-external INSTALL_DIR)
set(LIBFACEDETECTION_INSTALL_DIR ${INSTALL_DIR})
set(LIBFACEDETECTION_INCLUDE_DIR ${LIBFACEDETECTION_INSTALL_DIR}/include/facedetection)
set(LIBFACEDETECTION_LIB_DIR ${LIBFACEDETECTION_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(libfacedetection INTERFACE)
target_include_directories(libfacedetection INTERFACE "${LIBFACEDETECTION_INCLUDE_DIR}")
target_link_libraries(libfacedetection INTERFACE "${LIBFACEDETECTION_BYPRODUCT}")
add_dependencies(libfacedetection libfacedetection-external)