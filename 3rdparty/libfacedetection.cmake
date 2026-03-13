# External build: libfacedetection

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