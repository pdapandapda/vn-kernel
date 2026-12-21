# System libvorbis / libvorbisfile / libvorbisenc imported targets.
set(_vorbis_libdir "/usr/lib/aarch64-linux-gnu")
set(_vorbis_incdir "/usr/include")

if(NOT TARGET Vorbis::vorbis)
    add_library(Vorbis::vorbis UNKNOWN IMPORTED)
    set_target_properties(Vorbis::vorbis PROPERTIES
        IMPORTED_LOCATION "${_vorbis_libdir}/libvorbis.so"
        INTERFACE_INCLUDE_DIRECTORIES "${_vorbis_incdir}")
endif()
if(NOT TARGET Vorbis::vorbisfile)
    add_library(Vorbis::vorbisfile UNKNOWN IMPORTED)
    set_target_properties(Vorbis::vorbisfile PROPERTIES
        IMPORTED_LOCATION "${_vorbis_libdir}/libvorbisfile.so"
        INTERFACE_INCLUDE_DIRECTORIES "${_vorbis_incdir}"
        INTERFACE_LINK_LIBRARIES "Vorbis::vorbis")
endif()
if(NOT TARGET Vorbis::vorbisenc)
    add_library(Vorbis::vorbisenc UNKNOWN IMPORTED)
    set_target_properties(Vorbis::vorbisenc PROPERTIES
        IMPORTED_LOCATION "${_vorbis_libdir}/libvorbisenc.so"
        INTERFACE_INCLUDE_DIRECTORIES "${_vorbis_incdir}"
        INTERFACE_LINK_LIBRARIES "Vorbis::vorbis")
endif()
set(Vorbis_FOUND TRUE)
