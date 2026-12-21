# System libopus imported target.
if(NOT TARGET Opus::opus)
    add_library(Opus::opus UNKNOWN IMPORTED)
    set_target_properties(Opus::opus PROPERTIES
        IMPORTED_LOCATION "/usr/lib/aarch64-linux-gnu/libopus.so"
        INTERFACE_INCLUDE_DIRECTORIES "/usr/include/opus")
endif()
set(Opus_FOUND TRUE)
