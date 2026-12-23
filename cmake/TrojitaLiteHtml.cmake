# Prepare the bundled qlitehtml and litehtml.
#
# These are unmodified git submodules. Our patches are applied to a copy in the build directory.

set(_qlitehtml_origin ${CMAKE_CURRENT_SOURCE_DIR}/src/3rdparty/qlitehtml/src)
set(_qlitehtml_copy ${CMAKE_CURRENT_BINARY_DIR}/qlitehtml-patched/src)
set(_litehtml_patch ${CMAKE_CURRENT_SOURCE_DIR}/src/3rdparty/patches/litehtml-layout-complexity.patch)

if(NOT EXISTS ${_qlitehtml_origin}/3rdparty/litehtml/CMakeLists.txt)
    message(FATAL_ERROR "qlitehtml is missing; please run `git submodule update --init --recursive`")
endif()

# Is the copy up-to-date?
file(GLOB_RECURSE _qlitehtml_files LIST_DIRECTORIES false ${_qlitehtml_origin}/*.cpp ${_qlitehtml_origin}/*.h
    ${_qlitehtml_origin}/*.c ${_qlitehtml_origin}/CMakeLists.txt)
list(SORT _qlitehtml_files)
set(_qlitehtml_hashes "")
foreach(_file ${_qlitehtml_files} ${_litehtml_patch})
    file(SHA1 ${_file} _hash)
    string(APPEND _qlitehtml_hashes "${_hash}")
endforeach()
string(SHA1 _qlitehtml_hash "${_qlitehtml_hashes}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_litehtml_patch})

set(_qlitehtml_stamp ${CMAKE_CURRENT_BINARY_DIR}/qlitehtml-patched/stamp)
set(_qlitehtml_old_hash "")
if(EXISTS ${_qlitehtml_stamp})
    file(READ ${_qlitehtml_stamp} _qlitehtml_old_hash)
endif()

if(NOT "${_qlitehtml_old_hash}" STREQUAL "${_qlitehtml_hash}")
    find_package(Git REQUIRED)
    file(REMOVE_RECURSE ${CMAKE_CURRENT_BINARY_DIR}/qlitehtml-patched)
    file(COPY ${_qlitehtml_origin} DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/qlitehtml-patched PATTERN ".git" EXCLUDE)
    # When run from within some repository, `git apply` silently ignores files in ignored directories, such as the usual
    # build directory. Do not let it find that repository.
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}/qlitehtml-patched
            ${GIT_EXECUTABLE} apply ${_litehtml_patch}
        WORKING_DIRECTORY ${_qlitehtml_copy}
        RESULT_VARIABLE _result)
    file(STRINGS ${_qlitehtml_copy}/3rdparty/litehtml/include/litehtml/document.h _patched REGEX "layout_too_complex")
    if(NOT _result EQUAL 0 OR NOT _patched)
        message(FATAL_ERROR "Cannot apply ${_litehtml_patch}")
    endif()
    file(WRITE ${_qlitehtml_stamp} "${_qlitehtml_hash}")
endif()

set(QLITEHTML_LIBRARY_TYPE STATIC)
add_subdirectory(${_qlitehtml_copy} ${CMAKE_CURRENT_BINARY_DIR}/qlitehtml EXCLUDE_FROM_ALL)
