#pragma once
#include <stdint.h>
typedef int (*ar_clock_pair_fn)(uint64_t *,uint32_t *);
typedef int (*ar_clock_convert_fn)(uint64_t *,uint32_t);
typedef uint64_t (*ar_host_time_fn)(void);
typedef struct ar_timed_pose {float head[4],eye[2][4];} ar_timed_pose;
typedef int (*ar_pose_at_fn)(uint64_t,ar_timed_pose *);
void ar_timing_bind(ar_clock_pair_fn pair,ar_clock_convert_fn convert,ar_host_time_fn now,ar_pose_at_fn pose);
uint64_t ar_timing_now(void);
void ar_timing_begin(uint64_t frame,uint64_t predicted,const float q[4],const float left[4],const float right[4],int tracked);
int ar_timing_diagnostic(void);
int ar_timing_recording(void);
void ar_timing_image(uint32_t id,uint32_t raw,uint64_t acquired,uint64_t copied);
/* The accepted image's capture time and head/eye pose, for temporal history.
 * 0 (outputs cleared) without a warmed live clock, a pose and tracking. */
int ar_timing_capture(uint32_t image_id,uint64_t *capture_us,ar_timed_pose *pose);
void ar_timing_visibility(int mode,int visible);
void ar_timing_forget_image(void);
void ar_timing_gpu(uint64_t submitted,uint64_t fence_observed,int ready);
void ar_timing_present(uint64_t begin,uint64_t end,int setparam_rc,int flip_rc);
/* Matrices map capture-eye -> render-eye; both succeed or neither is used. */
int ar_timing_motion(float matrix[2][9],float degrees[2]);
void ar_timing_correction(int requested,int ready,int applied,const float degrees[2]);
void ar_timing_rendered(int both_eyes);
