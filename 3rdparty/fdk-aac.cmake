# External build: fdk-aac

if(WIN32)
    set(FDK-AAC_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/fdk-aac-install/lib/fdk-aac.lib
    )
else()
    set(FDK-AAC_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/fdk-aac-install/lib/libfdk-aac.a
    )
endif()

ExternalProject_Add(
    fdk-aac-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/fdk-aac-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/fdk-aac

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/fdk-aac-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/fdk-aac-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DBUILD_SHARED_LIBS=OFF

    BUILD_BYPRODUCTS
        ${FDK-AAC_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(fdk-aac-external INSTALL_DIR)
set(FDK-AAC_INSTALL_DIR ${INSTALL_DIR})
set(FDK-AAC_INCLUDE_DIR ${FDK-AAC_INSTALL_DIR}/include)
set(FDK-AAC_LIB_DIR ${FDK-AAC_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(fdk-aac INTERFACE)
target_include_directories(fdk-aac INTERFACE "${FDK-AAC_INCLUDE_DIR}")
target_link_libraries(fdk-aac INTERFACE "${FDK-AAC_BYPRODUCT}")
add_dependencies(fdk-aac fdk-aac-external)