#ifndef MOVIE_H
#define MOVIE_H

#include <stdint.h>
#include <stddef.h>

/* Decoded MPEG movie playback support for G20/012c (libavformat/libavcodec).
   All movie files in these titles are 1280x720 60fps MPEG-1 video + MP3
   audio; audio is pre-decoded/resampled to 44.1kHz stereo S16, video is
   decoded on demand one frame at a time. */
typedef struct Movie Movie;

Movie *movie_open(const char *path, char *err, size_t errsz);
void   movie_close(Movie *m);
int    movie_width(const Movie *m);
int    movie_height(const Movie *m);
double movie_duration(const Movie *m);

/* Decode all audio to 44100 Hz stereo S16 (interleaved). Returns frame count
   (0 when the movie has no audio). Pointer stays owned by the Movie. */
int    movie_audio_prepare(Movie *m);
const int16_t *movie_audio_data(const Movie *m, int *frames);

/* Decode the next video frame into the internal RGBA buffer.
   Returns 1 with *pts seconds, 0 at EOF, -1 on error. */
int    movie_video_next(Movie *m, double *pts);
const unsigned char *movie_video_rgba(const Movie *m);

#endif
