cmake_minimum_required(VERSION 3.25)
project(funnyfuse LANGUAGES C CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "funnyfuse requires macOS")
endif()

find_package(RocksDB CONFIG REQUIRED)
find_package(protobuf-c CONFIG REQUIRED)
find_package(Protobuf CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FUSE3 IMPORTED_TARGET fuse3)
if(NOT FUSE3_FOUND)
    message(FATAL_ERROR "Install macFUSE with FUSE 3 from https://macfuse.github.io/")
endif()

# proto-c 
set(PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/proto")
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}")

add_custom_command(
    OUTPUT ${GEN_DIR}/inode.pb-c.c ${GEN_DIR}/inode.pb-c.h
    COMMAND protobuf::protoc
        --plugin=protoc-gen-c=$<TARGET_FILE:protobuf-c::protoc-gen-c>
        --proto_path=${PROTO_DIR}
        --c_out=${GEN_DIR}
        ${PROTO_DIR}/inode.proto
    DEPENDS ${PROTO_DIR}/inode.proto
    VERBATIM
)

add_library(inode_proto STATIC ${GEN_DIR}/inode.pb-c.c ${GEN_DIR}/inode.pb-c.h)
target_link_libraries(inode_proto PUBLIC protobuf-c::protobuf-c)
target_include_directories(inode_proto PUBLIC ${GEN_DIR})

add_executable(app src/main.c
    src/backend.c
    src/fs.c
    include/fs.h
    include/backend.h
    include/common.h)
# The API level is major*100 + minor, so 3.17 is 317, not 35. The
# fuse_loop_cfg_* helpers need >= 312; the installed libfuse is 3.18.3.
set_target_properties(app PROPERTIES
    NO_SYSTEM_FROM_IMPORTED YES
)
target_compile_definitions(app PRIVATE
    FUSE_USE_VERSION=317
    FUSE_DARWIN_ENABLE_EXTENSIONS=0
)
target_compile_options(app PRIVATE -Wall -Wextra -Werror=incompatible-pointer-types)
target_link_libraries(app PRIVATE RocksDB::rocksdb inode_proto PkgConfig::FUSE3)
target_include_directories(app PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")

enable_testing()
add_executable(dependency_smoke tests/dependency_smoke.c)
# RocksDB is a C++ library even when called through its C API.
set_target_properties(dependency_smoke PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
    LINKER_LANGUAGE CXX
    # Search pkg-config's FUSE 3 headers before macFUSE's FUSE 2 shim.
    NO_SYSTEM_FROM_IMPORTED YES
)
target_compile_definitions(dependency_smoke PRIVATE FUSE_USE_VERSION=317)
target_link_libraries(dependency_smoke PRIVATE RocksDB::rocksdb PkgConfig::FUSE3)
add_test(NAME dependency_smoke COMMAND dependency_smoke)

add_executable(backend_inode_test
    tests/backend_inode_test.c
    src/backend.c
)
set_target_properties(backend_inode_test PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS NO
    LINKER_LANGUAGE CXX
)
target_include_directories(backend_inode_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(backend_inode_test PRIVATE RocksDB::rocksdb inode_proto)
add_test(NAME backend_inode_test COMMAND backend_inode_test)
