# External build: libjpeg
#
# Notes:
# - The project bundles libjpeg source under `3rdparty/libjpeg/`.
# - We build it via ExternalProject and install into:
#     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install
# - For Ninja generators, we must declare file-level byproducts so that
#   the link step can correctly depend on the external build.

if(WIN32)
    set(LIBJPEG_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install/lib/libjpeg_a.lib
    )
else()
    set(LIBJPEG_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install/lib/libjpeg.a
    )
endif()

ExternalProject_Add(
    libjpeg-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/libjpeg

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/libjpeg-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DENABLE_SHARED=OFF
        -DENABLE_STATIC=ON
        -DWITH_TURBOJPEG=ON

    BUILD_BYPRODUCTS
        ${LIBJPEG_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(libjpeg-external INSTALL_DIR)
set(LIBJPEG_INSTALL_DIR ${INSTALL_DIR})
set(LIBJPEG_INCLUDE_DIR ${LIBJPEG_INSTALL_DIR}/include)
set(LIBJPEG_LIB_DIR ${LIBJPEG_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(libjpeg INTERFACE)
target_include_directories(libjpeg INTERFACE "${LIBJPEG_INCLUDE_DIR}")
target_link_libraries(libjpeg INTERFACE "${LIBJPEG_BYPRODUCT}")
add_dependencies(libjpeg libjpeg-external)