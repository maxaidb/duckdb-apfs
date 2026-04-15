cmake_minimum_required(VERSION 2.8.12...3.29)

set(TARGET_NAME apfs)

set(EXTENSION_NAME ${TARGET_NAME}_extension)
set(LOADABLE_EXTENSION_NAME ${TARGET_NAME}_loadable_extension)

project(${TARGET_NAME})

include_directories(src/include)

set(EXTENSION_SOURCES
    src/apfs_extension.cpp
    src/apfs_fts_scanner.cpp
    src/apfs_spotlight_scanner.cpp
    src/apfs_has_changes.cpp
    src/apfs_utils.cpp)

build_static_extension(${TARGET_NAME} ${EXTENSION_SOURCES})
set(PARAMETERS "-warnings")
build_loadable_extension(${TARGET_NAME} ${PARAMETERS} ${EXTENSION_SOURCES})

# macOS frameworks for Spotlight MDQuery API and fts(3)
if(APPLE)
    find_library(CORE_FOUNDATION_LIB CoreFoundation)
    find_library(CORE_SERVICES_LIB CoreServices)
    if(CORE_FOUNDATION_LIB AND CORE_SERVICES_LIB)
        target_link_libraries(${EXTENSION_NAME} ${CORE_FOUNDATION_LIB} ${CORE_SERVICES_LIB})
        target_link_libraries(${LOADABLE_EXTENSION_NAME} ${CORE_FOUNDATION_LIB} ${CORE_SERVICES_LIB})
    endif()
endif()

install(
    TARGETS ${EXTENSION_NAME}
    EXPORT "${DUCKDB_EXPORT_SET}"
    LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
    ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")
