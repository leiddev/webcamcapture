# External build: x264

if(WIN32)
    set(X264_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-install/lib/x264_static.lib
    )
else()
    set(X264_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-install/lib/libx264.a
    )
endif()

if(WIN32)
    ExternalProject_Add(
        libx264-external

        # Prefix directory
        PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-prefix

        # Source: local directory
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/x264

        # Out-of-tree build directory
        BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-build

        # Install prefix inside this build tree
        INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-install

        CMAKE_ARGS
            -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DX264_ENABLE_SHARED=OFF
            -DX264_ENABLE_STATIC=ON
            -DX264_STATIC_TOOL=ON

        BUILD_BYPRODUCTS
            ${X264_BYPRODUCT}
    )
else()
    ExternalProject_Add(
        libx264-external

        # Prefix directory
        PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-prefix

        # Source: local directory
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/x264

        # Out-of-tree build directory
        BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-build

        # Install prefix inside this build tree
        INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/x264-install

        CONFIGURE_COMMAND
            ${CMAKE_COMMAND} -E env
                CC=${CMAKE_C_COMPILER}
                CCLD=${CMAKE_C_COMPILER}
                AR=${CMAKE_AR}
                RANLIB=${CMAKE_RANLIB}
                STRIP=${CMAKE_STRIP}
            <SOURCE_DIR>/configure
                --host=${CMAKE_C_COMPILER_TARGET}
                --prefix=<INSTALL_DIR>
                --enable-shared
                --enable-static
        
        BUILD_BYPRODUCTS ${X264_BYPRODUCT}

        LOG_DOWNLOAD 0 LOG_UPDATE 0 LOG_CONFIGURE 0 LOG_BUILD 0 LOG_INSTALL 0
        LOG_OUTPUT_ON_FAILURE 0
    )
endif()

# Convenience path variables
ExternalProject_Get_Property(libx264-external INSTALL_DIR)
set(X264_INSTALL_DIR ${INSTALL_DIR})
set(X264_INCLUDE_DIR ${X264_INSTALL_DIR}/include)
set(X264_LIB_DIR ${X264_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(x264 INTERFACE)
target_include_directories(x264 INTERFACE "${X264_INCLUDE_DIR}")
if(WIN32)
    target_link_libraries(x264 INTERFACE "${X264_BYPRODUCT}")
else()
     target_link_libraries(x264 INTERFACE "${X264_BYPRODUCT}" dl)
endif()
add_dependencies(x264 libx264-external)