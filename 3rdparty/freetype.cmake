# External build: freetype

if(WIN32)
    set(FREETYPE_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/freetype-install/lib/freetype.lib
    )
else()
    set(FREETYPE_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/freetype-install/lib/libfreetype.a
    )
endif()

ExternalProject_Add(
    freetype-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/freetype-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/freetype

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/freetype-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/freetype-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DBUILD_SHARED_LIBS=OFF
        -DDISABLE_FORCE_DEBUG_POSTFIX=ON
        -DFT_DISABLE_ZLIB=ON
        -DFT_DISABLE_BZIP2=ON
        -DFT_DISABLE_PNG=ON
        -DFT_DISABLE_HARFBUZZ=ON
        -DFT_DISABLE_BROTLI=ON

    BUILD_BYPRODUCTS
        ${FREETYPE_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(freetype-external INSTALL_DIR)
set(FREETYPE_INSTALL_DIR ${INSTALL_DIR})
set(FREETYPE_INCLUDE_DIR ${FREETYPE_INSTALL_DIR}/include/freetype2)
set(FREETYPE_LIB_DIR ${FREETYPE_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(freetype INTERFACE)
target_include_directories(freetype INTERFACE "${FREETYPE_INCLUDE_DIR}")
if(WIN32)
    target_link_libraries(freetype INTERFACE "${FREETYPE_BYPRODUCT}")
else()
    target_link_libraries(freetype INTERFACE "${FREETYPE_BYPRODUCT}" z)
endif()
add_dependencies(freetype freetype-external)