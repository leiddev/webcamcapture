# External build: mp4v2

if(WIN32)
    set(MP4V2_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/mp4v2-install/lib/mp4v2.lib
    )
else()
    set(MP4V2_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/mp4v2-install/lib/libmp4v2.a
    )
endif()

ExternalProject_Add(
    mp4v2-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/mp4v2-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/mp4v2

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/mp4v2-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/mp4v2-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DBUILD_SHARED=OFF

    BUILD_BYPRODUCTS
        ${MP4V2_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(mp4v2-external INSTALL_DIR)
set(MP4V2_INSTALL_DIR ${INSTALL_DIR})
set(MP4V2_INCLUDE_DIR ${MP4V2_INSTALL_DIR}/include)
set(MP4V2_LIB_DIR ${MP4V2_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(mp4v2 INTERFACE)
target_include_directories(mp4v2 INTERFACE "${MP4V2_INCLUDE_DIR}")
target_link_libraries(mp4v2 INTERFACE "${MP4V2_BYPRODUCT}")
add_dependencies(mp4v2 mp4v2-external)