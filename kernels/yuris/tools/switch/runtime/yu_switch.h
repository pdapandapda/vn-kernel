#ifndef YU_SWITCH_H
#define YU_SWITCH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int32_t yu_switch_init_json(const char *json);
int32_t yu_switch_tick(void);
void yu_switch_frame_size(uint32_t *w, uint32_t *h);
const uint8_t *yu_switch_frame_ptr(uint32_t *w, uint32_t *h);
size_t yu_switch_copy_frame(uint8_t *out, size_t cap);
int32_t yu_switch_set_input(const char *button, uint8_t pressed);
int32_t yu_switch_set_cursor(int64_t x, int64_t y);
int32_t yu_switch_pending_dialogs(char *out, size_t cap);
int32_t yu_switch_answer_dialog(uint64_t id, uint8_t button, const char *text);
int32_t yu_switch_request_window_close(void);
int32_t yu_switch_suspend(void);
int32_t yu_switch_resume(void);
int32_t yu_switch_take_shutdown_request(void);
int32_t yu_switch_shutdown(void);
int32_t yu_switch_status(char *out, size_t cap);
int32_t yu_switch_last_error(char *out, size_t cap);
void yu_switch_set_audio_stream(void *sdl_audio_stream);
const char *yu_switch_version(void);

#ifdef __cplusplus
}
#endif

#endif
