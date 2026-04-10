# External build: alsa-lib

if(UNIX)
    set(ALSA_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/alsa-lib-install/lib/libasound.so
    )

    ExternalProject_Add(
        alsa-lib-external

        # Prefix directory
        PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/alsa-lib-prefix

        # Source: local directory
        SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/alsa-lib

        # Out-of-tree build directory
        BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/alsa-lib-build

        # Install prefix inside this build tree
        INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/alsa-lib-install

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
                --enable-shared=yes
                --enable-static=no
                --disable-old-symbols
                --disable-python
                --with-librt=no
        
        BUILD_BYPRODUCTS ${ALSA_BYPRODUCT}

        LOG_DOWNLOAD 0 LOG_UPDATE 0 LOG_CONFIGURE 0 LOG_BUILD 0 LOG_INSTALL 0
        LOG_OUTPUT_ON_FAILURE 0
    )

    # Convenience path variables
    ExternalProject_Get_Property(alsa-lib-external INSTALL_DIR)
    set(ALSA_INSTALL_DIR ${INSTALL_DIR})
    set(ALSA_INCLUDE_DIR ${ALSA_INSTALL_DIR}/include)
    set(ALSA_LIB_DIR ${ALSA_INSTALL_DIR}/lib)

    # Interface target for consumers.
    add_library(alsa-lib INTERFACE)
    target_include_directories(alsa-lib INTERFACE "${ALSA_INCLUDE_DIR}")
    target_link_libraries(alsa-lib INTERFACE "${ALSA_BYPRODUCT}" dl)
    add_dependencies(alsa-lib alsa-lib-external)

endif()
