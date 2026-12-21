# System libturbojpeg (runtime .so.0 only) as libjpeg-turbo::turbojpeg.
# turbojpeg.h is vendored under third_party/turbojpeg (2.1.5.1 header).
get_filename_component(_krkr_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

if(NOT TARGET libjpeg-turbo::turbojpeg)
    add_library(libjpeg-turbo::turbojpeg UNKNOWN IMPORTED)
    set_target_properties(libjpeg-turbo::turbojpeg PROPERTIES
        IMPORTED_LOCATION "/usr/lib/aarch64-linux-gnu/libturbojpeg.so.0"
        INTERFACE_INCLUDE_DIRECTORIES "${_krkr_root}/third_party/turbojpeg")
endif()
