# External build: libyuv
#
# Notes:
# - The project bundles libyuv source under `3rdparty/libyuv/`.
# - We build it via ExternalProject and install into:
#     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-install
# - For Ninja generators, we must declare file-level byproducts so that
#   the link step can correctly depend on the external build.

if(WIN32)
    set(LIBYUV_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-install/lib/yuv.lib
    )
    set(LIBJPEG_LIB
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install/lib/libjpeg_a.lib
    )
else()
    set(LIBYUV_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-install/lib/libyuv.a
    )
    set(LIBJPEG_LIB
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install/lib/libjpeg.a
    )
endif()

ExternalProject_Add(
    libyuv-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/libyuv

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libyuv-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DJPEG_INCLUDE_DIR=${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install/include
        -DJPEG_LIBRARY=${LIBJPEG_LIB}
        -DENABLE_SHARED=OFF
    
    DEPENDS libjpeg

    BUILD_BYPRODUCTS
        ${LIBYUV_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(libyuv-external INSTALL_DIR)
set(LIBYUV_INSTALL_DIR ${INSTALL_DIR})
set(LIBYUV_INCLUDE_DIR ${LIBYUV_INSTALL_DIR}/include)
set(LIBYUV_LIB_DIR ${LIBYUV_INSTALL_DIR}/lib)

# Interface target for consumers
add_library(libyuv INTERFACE)
target_include_directories(libyuv INTERFACE "${LIBYUV_INCLUDE_DIR}")
target_link_libraries(libyuv INTERFACE "${LIBYUV_BYPRODUCT}")
add_dependencies(libyuv libyuv-external)