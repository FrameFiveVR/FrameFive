#pragma once
/* Only app-owned slots live here. The tracker owns image slot 1 after a
 * successful initialize; its Finalize stops/unmaps/closes that slot. */
typedef int (*app_camera_slot_fn)(int slot);
typedef struct app_camera_slot {
    app_camera_slot_fn open, stop, close;
    int number, owned;
} app_camera_slot;

static inline int app_camera_slot_supported(const app_camera_slot *s)
{
    return s->open && s->stop && s->close;
}

static inline int app_camera_slot_open(app_camera_slot *s)
{
    if (!app_camera_slot_supported(s))
        return -1;  /* Do not open something we cannot stop and close. */
    if (s->owned)
        return 0;
    const int rc = s->open(s->number);
    if (!rc)
        s->owned = 1;
    return rc;
}

static inline int app_camera_slot_release(app_camera_slot *s)
{
    if (!s->owned)
        return 0;
    /* Close alone does not unmap the image buffer. Retain ownership if stop
     * fails so a subsequent teardown can retry without losing the mapping. */
    int rc = s->stop(s->number);
    if (rc)
        return rc;
    rc = s->close(s->number);
    if (!rc)
        s->owned = 0;
    return rc;
}
