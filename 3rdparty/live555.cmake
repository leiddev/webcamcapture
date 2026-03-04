# External build: live555

if(WIN32)
    set(LIVE555_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/${CMAKE_BUILD_TYPE}/liveMedia.lib
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/${CMAKE_BUILD_TYPE}/BasicUsageEnvironment.lib
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/${CMAKE_BUILD_TYPE}/groupsock.lib
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/${CMAKE_BUILD_TYPE}/UsageEnvironment.lib
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/${CMAKE_BUILD_TYPE}/EpollTaskScheduler.lib
    )
else()
    set(LIVE555_BYPRODUCT
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/libliveMedia.a
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/libBasicUsageEnvironment.a
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/libgroupsock.a
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/libUsageEnvironment.a
        ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install/lib/libEpollTaskScheduler.a
    )
endif()

ExternalProject_Add(
    live555-external

    # Prefix directory
    PREFIX     ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-prefix

    # Source: local directory
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/live555

    # Out-of-tree build directory
    BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-build

    # Install prefix inside this build tree
    INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/3rdparty/live555-install

    CMAKE_ARGS
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
        -DLIVE555_ENABLE_OPENSSL=OFF
        -DLIVE555_BUILD_EXAMPLES=ON
        -DLIVE555_BUILD_SHARED_LIBS=OFF

    BUILD_BYPRODUCTS
        ${LIVE555_BYPRODUCT}
)

# Convenience path variables
ExternalProject_Get_Property(live555-external INSTALL_DIR)
set(LIVE555_INSTALL_DIR ${INSTALL_DIR})
set(LIVE555_INCLUDE_DIR ${LIVE555_INSTALL_DIR}/include)
set(LIVE555_LIB_DIR ${LIVE555_INSTALL_DIR}/lib)

# Interface target for consumers.
add_library(live555 INTERFACE)
target_include_directories(live555 INTERFACE
    "${LIVE555_INCLUDE_DIR}"
    "${LIVE555_INCLUDE_DIR}/BasicUsageEnvironment"
    "${LIVE555_INCLUDE_DIR}/EpollTaskScheduler"
    "${LIVE555_INCLUDE_DIR}/groupsock"
    "${LIVE555_INCLUDE_DIR}/liveMedia"
    "${LIVE555_INCLUDE_DIR}/UsageEnvironment")
target_link_libraries(live555 INTERFACE "${LIVE555_BYPRODUCT}")
add_dependencies(live555 live555-external)