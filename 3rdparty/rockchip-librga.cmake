# External build: rockchip-librga

if(UNIX)
    set(ROCKCHIP-LIBRGA_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-librga-install/lib/librga.so
    )

    ExternalProject_Add(
        rockchip-librga-external

        # Prefix directory
        PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-librga-prefix

        # Source: local directory
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/rockchip-librga

        # Out-of-tree build directory
        BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-librga-build

        # Install prefix inside this build tree
        INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/rockchip-librga-install

        CMAKE_ARGS
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DCMAKE_BUILD_TARGET=buildroot
            -DRGA_SOURCE_CODE_TYPE=cpp

        BUILD_BYPRODUCTS
            ${ROCKCHIP-LIBRGA_BYPRODUCT}
    )

    # Convenience path variables
    ExternalProject_Get_Property(rockchip-librga-external INSTALL_DIR)
    set(ROCKCHIP-LIBRGA_INSTALL_DIR ${INSTALL_DIR})
    set(ROCKCHIP-LIBRGA_INCLUDE_DIR ${ROCKCHIP-LIBRGA_INSTALL_DIR}/include)
    set(ROCKCHIP-LIBRGA_LIB_DIR ${ROCKCHIP-LIBRGA_INSTALL_DIR}/lib)

    # Interface target for consumers.
    add_library(rockchip-librga INTERFACE)
    target_include_directories(rockchip-librga INTERFACE "${ROCKCHIP-LIBRGA_INCLUDE_DIR}")
    target_link_libraries(rockchip-librga INTERFACE "${ROCKCHIP-LIBRGA_BYPRODUCT}")
    add_dependencies(rockchip-librga rockchip-librga-external)

endif()
