# System-library replacement for the vcpkg FFMPEG package.
# The krkrsdl3 CMake expects the variables FFMPEG_INCLUDE_DIRS,
# FFMPEG_LIBRARY_DIRS and FFMPEG_LIBRARIES to be set.
find_package(PkgConfig REQUIRED)
pkg_check_modules(PC_FFMPEG REQUIRED IMPORTED_TARGET
    libavformat libavcodec libavutil libswscale libswresample)

set(FFMPEG_FOUND TRUE)
set(FFMPEG_INCLUDE_DIRS ${PC_FFMPEG_INCLUDE_DIRS})
set(FFMPEG_LIBRARY_DIRS ${PC_FFMPEG_LIBRARY_DIRS})
set(FFMPEG_LIBRARIES PkgConfig::PC_FFMPEG)
