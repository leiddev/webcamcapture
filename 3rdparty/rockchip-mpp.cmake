# External build: rockchip-mpp

if(UNIX)
    set(ROCKCHIP-MPP_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-mpp-install/lib/librockchip_mpp.so
    )

    ExternalProject_Add(
        rockchip-mpp-external

        # Prefix directory
        PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-mpp-prefix

        # Source: local directory
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/rockchip-mpp

        # Out-of-tree build directory
        BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-mpp-build

        # Install prefix inside this build tree
        INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-mpp-install

        CMAKE_ARGS
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}

        BUILD_BYPRODUCTS
            ${ROCKCHIP-MPP_BYPRODUCT}
    )

    # Convenience path variables
    ExternalProject_Get_Property(rockchip-mpp-external INSTALL_DIR)
    set(ROCKCHIP-MPP_INSTALL_DIR ${INSTALL_DIR})
    set(ROCKCHIP-MPP_INCLUDE_DIR ${ROCKCHIP-MPP_INSTALL_DIR}/include/rockchip)
    set(ROCKCHIP-MPP_LIB_DIR ${ROCKCHIP-MPP_INSTALL_DIR}/lib)

    # Interface target for consumers.
    add_library(rockchip-mpp INTERFACE)
    target_include_directories(rockchip-mpp INTERFACE "${ROCKCHIP-MPP_INCLUDE_DIR}")
    target_link_libraries(rockchip-mpp INTERFACE "${ROCKCHIP-MPP_BYPRODUCT}")
    add_dependencies(rockchip-mpp rockchip-mpp-external)

endif()
