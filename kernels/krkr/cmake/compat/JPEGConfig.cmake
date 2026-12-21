# System libjpeg (libjpeg-turbo runtime) as JPEG::JPEG.
if(NOT TARGET JPEG::JPEG)
    add_library(JPEG::JPEG UNKNOWN IMPORTED)
    set_target_properties(JPEG::JPEG PROPERTIES
        IMPORTED_LOCATION "/usr/lib/aarch64-linux-gnu/libjpeg.so"
        INTERFACE_INCLUDE_DIRECTORIES "/usr/include")
endif()
