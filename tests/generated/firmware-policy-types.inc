typedef struct {
    int8_t started, need_idr, recovering;
} video_recovery_effect_t;
typedef enum {
    VIDEO_BEGIN_IDR,
    VIDEO_SUBMITTED_IDR,
    VIDEO_SUBMITTED_P,
    VIDEO_LOCAL_FAILURE,
    VIDEO_READY_LOST,
    VIDEO_READY_GAINED
} video_recovery_event_t;
