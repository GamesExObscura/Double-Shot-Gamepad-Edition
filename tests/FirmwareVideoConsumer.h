// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "common/drh_record.h"
#include "common/video_profile.h"
#include "common/bridge_record.h"
#include <atomic>
#include <cstring>
#include <string>
#include <span>
// Compile the actual, unchanged firmware function bodies. Host-only stand-ins
// stop at allocation/clock/logging/UDP boundaries; sequence and DRH checks are
// never replaced with a model. The build verifies the source against the image's
// source archive before generating this include.
namespace doubleshot::firmware_fixture {
using namespace std;
#include "generated/firmware-policy-types.inc"
extern "C" video_recovery_effect_t fixture_recovery_effect(video_recovery_event_t,bool);
extern "C" bool fixture_recovery_can_submit(bool,bool);
inline auto video_recovery_effect(video_recovery_event_t event,bool pc){return fixture_recovery_effect(event,pc);}
inline bool video_recovery_can_submit(bool idr,bool reference){return fixture_recovery_can_submit(idr,reference);}
inline constexpr char LOOP_MAGIC[]="TOFFEE-DRH-LOOP";
inline constexpr char TAG[]="fixture";
inline struct {uint32_t expected_frames{},parsed_frames{},record_sequence{};bool valid{};} stream;
inline struct {unsigned sent{},skipped{},local_failures{};int64_t next_report{};} stats;
inline struct {
    atomic_uint last_pc_activity_ms{},last_idr_notice_ms{},repeated_idr_notices{};
    atomic_bool video_started{},need_idr{},recovering{},standby_active{},gamepad_ready{true};
} shared;
inline struct {struct {int64_t next_deadline{};} schedule;} sender;
inline string lastError;inline unsigned errors{},begins{},submitted{},idrSubmitted{},idrRequests{};inline bool poolAvailable=true,failNextSubmission=false;
inline int64_t esp_timer_get_time(){return 1'000'000;}
inline void bridge_frame_credit_reset(){}
inline void audio_stream_set_active(bool){}
inline bool usb_stream_prepare_session(){return poolAvailable;}
inline void bridge_send_error(const char* text){lastError=text;++errors;}
inline void bridge_send(uint8_t type,uint32_t,const void*,size_t){if(type==BRIDGE_STREAM_READY)++begins;if(type==BRIDGE_IDR_REQUEST)++idrRequests;}
inline void log_pc_video_stats(){}
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#include "generated/firmware-recovery-state.inc"
inline constexpr unsigned CHUNK_COUNT=DRH_CHUNK_COUNT;
inline bool submit_frame(bool pc,bool idr,const uint8_t* payloads[CHUNK_COUNT],const uint16_t[CHUNK_COUNT]){
    if(!payloads)return true;
    if(idr)apply_recovery(VIDEO_BEGIN_IDR,pc);
    if(failNextSubmission){failNextSubmission=false;return false;}
    ++submitted;idrSubmitted+=idr;apply_recovery(idr?VIDEO_SUBMITTED_IDR:VIDEO_SUBMITTED_P,pc);return true;
}
#include "generated/firmware-submit-checks.inc"
#include "generated/firmware-video-consumer.inc"
#undef ESP_LOGE
#undef ESP_LOGW
#undef ESP_LOGI
#undef ESP_LOGD
inline bool Begin(span<const uint8_t> body,unsigned profile=VIDEO_STREAM_PROFILE){lastError.clear();begin_pc_stream(profile,body.data(),body.size());return stream.valid;}
inline bool Picture(uint32_t seq,span<const uint8_t> body){const auto before=errors;receive_pc_picture(seq,body.data(),body.size());return stream.valid&&errors==before;}
}
