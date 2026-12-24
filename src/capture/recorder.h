/*
 * recorder.h — save raw MJPEG frames to a simple MJPEG AVI file.
 *
 * The capture daemon already receives each camera frame as a complete JPEG.
 * Recording writes those frames unchanged into an AVI (fourcc MJPG) that
 * plays in common players and can be converted with ffmpeg.  Screenshots are
 * written beside the video as single JPEG files (see gogglecam_capture.c).
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_RECORDER_H
#define GC_RECORDER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gc_avi_writer gc_avi_writer_t;

/* Create `path` (truncate if it exists) and write the AVI headers. */
gc_avi_writer_t *gc_avi_open(const char *path, int width, int height,
                             char *err, size_t errlen);
/* Append one JPEG frame.  Returns 0 on success. */
int gc_avi_write_frame(gc_avi_writer_t *w, const uint8_t *jpg, size_t len);
/* Write the index, patch sizes and frame rate, close the file and free `w`. */
int gc_avi_close(gc_avi_writer_t *w);
/* Current recording file path (empty before open), and frame count. */
const char *gc_avi_path(const gc_avi_writer_t *w);
uint64_t gc_avi_frames(const gc_avi_writer_t *w);

#ifdef __cplusplus
}
#endif

#endif /* GC_RECORDER_H */
