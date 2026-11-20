cmake_minimum_required(VERSION 3.16)

file(GLOB _component_dirs LIST_DIRECTORIES true "${CMAKE_CURRENT_LIST_DIR}/../components/*")
set(EXTRA_COMPONENT_DIRS "")
foreach(_dir IN LISTS _component_dirs)
    if(EXISTS "${_dir}/CMakeLists.txt")
        list(APPEND EXTRA_COMPONENT_DIRS "${_dir}")
    endif()
endforeach()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(recyconnect_test_app)
