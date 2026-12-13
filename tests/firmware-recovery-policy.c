/* Compile the actual firmware's C99/C11 policy unchanged, including compound
 * literals, rather than translating its recovery logic for the C++ host. */
#include "generated/firmware-video-policy.h"
video_recovery_effect_t fixture_recovery_effect(video_recovery_event_t event,bool pc){return video_recovery_effect(event,pc);}
bool fixture_recovery_can_submit(bool idr,bool reference){return video_recovery_can_submit(idr,reference);}
