get_filename_component(_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

file(GLOB _component_dirs LIST_DIRECTORIES true "${_root}/components/*")
set(_test_srcs "")
set(_test_reqs "")
foreach(_dir IN LISTS _component_dirs)
    if(EXISTS "${_dir}/CMakeLists.txt")
        get_filename_component(_name "${_dir}" NAME)
        list(APPEND _test_reqs "${_name}")
        file(GLOB _srcs "${_dir}/test/*.c")
        list(APPEND _test_srcs ${_srcs})
    endif()
endforeach()
file(GLOB _main_srcs "${_root}/main/test/*.c")
list(APPEND _test_srcs ${_main_srcs}
     "${_root}/main/boot_policy.c" "${_root}/main/learned_stats.c" "${_root}/main/button_hold.c")

idf_component_register(SRCS "test_main.c" ${_test_srcs}
                       INCLUDE_DIRS "." "${_root}/main"
                       PRIV_REQUIRES unity ${_test_reqs}
                       WHOLE_ARCHIVE)
