cmake_minimum_required(VERSION 3.16)

# options
# libdrm is provided by the target system at runtime (boards ship libdrm2
# 2.4.113); only the aarch64 build-time copy is kept here and it is not
# installed.  The riscv64 copy has been removed.
if("${PLATFORM}" STREQUAL "soc")
    set(LIB_PATH lib_aarch64)
else()
    message(FATAL_ERROR "vo/drm: no libdrm copy for PLATFORM=${PLATFORM} (only soc; other targets use the system libdrm)")
endif()

# add header files path
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/libdrm/include/libdrm)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/libdrm/include)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/common)

# add library files path
link_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/libdrm/${LIB_PATH})

set(DRM_LIB_NAME drm_com CACHE INTERNAL "drm library name")
file(GLOB SRCS common/*.c)
set(component libsophon)

add_library(${DRM_LIB_NAME} SHARED ${SRCS})
target_link_libraries(${DRM_LIB_NAME} -ldrm -lm)

# avoid to compile source file repeated
add_library(${DRM_LIB_NAME}-static STATIC $<TARGET_OBJECTS:${DRM_LIB_NAME}>)
# sync static lib name with dynamic lib name
set_target_properties(${DRM_LIB_NAME}-static PROPERTIES OUTPUT_NAME ${DRM_LIB_NAME})
target_link_libraries(${DRM_LIB_NAME}-static -ldrm -lm)

# build drm test case
file(GLOB TEST_SRCS *.c)
foreach(test_src ${TEST_SRCS})
    string(LENGTH ${test_src} len)
    math(EXPR len "${len} - 2")
    string(SUBSTRING ${test_src} 0 ${len} target)
    string(FIND ${target} "/" index REVERSE)
    math(EXPR index "${index} + 1")
    string(SUBSTRING ${target} ${index} -1 target)
    add_executable(${target} ${test_src})
    target_link_libraries(${target} ${DRM_LIB_NAME} -ldrm -lm)
    install(TARGETS ${target}
    RUNTIME DESTINATION bin
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    COMPONENT ${component})
    list(APPEND TEST_CASES ${target})
endforeach()

add_custom_target(drm_all ALL DEPENDS ${DRM_LIB_NAME} ${DRM_LIB_NAME}-static ${TEST_CASES})

install(TARGETS ${DRM_LIB_NAME}
    LIBRARY DESTINATION lib
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    COMPONENT ${component})

install(TARGETS ${DRM_LIB_NAME}-static
    DESTINATION lib
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    COMPONENT ${component}-dev)

# NOTE: the drm libraries are deliberately NOT installed -- the target system
# provides them at runtime (libdrm2 2.4.113 on Ubuntu 22.04 boards).  The
# copy in 3rdparty/libdrm is a link-time reference only.
