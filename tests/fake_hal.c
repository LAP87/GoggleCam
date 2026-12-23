/* Fake display HAL for host-testing the GoggleCam overlay mod. */
#include <stdint.h>

static unsigned long g_push_calls;

__attribute__((visibility("default")))
unsigned long gc_fake_push_calls(void)
{
    return g_push_calls;
}

__attribute__((visibility("default")))
int duss_hal_display_push_frame(void *handle, int plane_id, void *frame_buf)
{
    (void)handle;
    (void)plane_id;
    (void)frame_buf;
    g_push_calls++;
    return 0;
}
