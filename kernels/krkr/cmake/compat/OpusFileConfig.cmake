# System libopusfile imported target.
if(NOT TARGET OpusFile::opusfile)
    add_library(OpusFile::opusfile UNKNOWN IMPORTED)
    set_target_properties(OpusFile::opusfile PROPERTIES
        IMPORTED_LOCATION "/usr/lib/aarch64-linux-gnu/libopusfile.so"
        INTERFACE_INCLUDE_DIRECTORIES "/usr/include/opus"
        INTERFACE_LINK_LIBRARIES "Opus::opus")
endif()
set(OpusFile_FOUND TRUE)
