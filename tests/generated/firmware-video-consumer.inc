static void begin_pc_stream(uint32_t sequence, const uint8_t* payload, size_t length)
{
    bridge_frame_credit_reset();
    audio_stream_set_active(false);
    const bool valid = sequence == VIDEO_STREAM_PROFILE && length == 32 &&
                       memcmp(payload, LOOP_MAGIC, sizeof(LOOP_MAGIC)) == 0 &&
                       drh_read_u32(payload + 16) == VIDEO_WIDTH &&
                       drh_read_u32(payload + 20) == VIDEO_HEIGHT &&
                       drh_read_u32(payload + 24) == VIDEO_FPS && drh_read_u32(payload + 28) > 0;
    if (!valid)
    {
        stream.valid = false;
        bridge_send_error("stream header rejected");
        return;
    }
    if (!usb_stream_prepare_session())
    {
        stream.valid = false;
        atomic_store_explicit(&shared.last_pc_activity_ms, 0, memory_order_release);
        return;
    }
    stream.expected_frames = drh_read_u32(payload + 28);
    stream.parsed_frames = 0;
    stream.valid = true;
    atomic_store_explicit(&shared.last_pc_activity_ms, (uint32_t)(esp_timer_get_time() / 1000),
                          memory_order_release);
    memset(&stats, 0, sizeof(stats));
    stats.next_report = esp_timer_get_time() + 1000000;
    atomic_store_explicit(&shared.last_idr_notice_ms, 0, memory_order_release);
    atomic_store_explicit(&shared.repeated_idr_notices, 0, memory_order_relaxed);
    atomic_store_explicit(&shared.video_started, false, memory_order_release);
    atomic_store_explicit(&shared.need_idr, true, memory_order_release);
    sender.schedule.next_deadline = esp_timer_get_time();
    if (atomic_exchange_explicit(&shared.standby_active, false, memory_order_acq_rel))
    {
        ESP_LOGI(TAG, "PC video stream started");
    }
    ESP_LOGD(TAG, "USB video stream started: %lu frames at %ux%u/%u",
             (unsigned long)stream.expected_frames, VIDEO_WIDTH, VIDEO_HEIGHT, VIDEO_FPS);
    audio_stream_set_active(true);
    ESP_LOGI(TAG, "PC_STREAM_READY:%lu", (unsigned long)sequence);
    bridge_send(BRIDGE_STREAM_READY, sequence, NULL, 0);
}


static void receive_pc_picture(uint32_t sequence, const uint8_t* payload, size_t length)
{

    drh_picture_t picture;
    unsigned invalid_chunk = 0;
    const drh_record_error_t error = drh_parse_picture(payload, length, &picture, &invalid_chunk);
    if (sequence != stream.parsed_frames || sequence >= stream.expected_frames ||
        error == DRH_RECORD_HEADER_INVALID || (sequence == 0 && payload[0] == 0))
    {
        ESP_LOGE(TAG, "USB video frame %lu header invalid", (unsigned long)sequence);
        bridge_send_error("video frame header invalid");
        stream.valid = false;
        return;
    }
    if (error != DRH_RECORD_OK)
    {
        stream.valid = false;
        bridge_send_error(error == DRH_RECORD_CHUNK_INVALID ? "video frame chunk invalid"
                                                            : "video frame malformed");
        if (error == DRH_RECORD_CHUNK_INVALID)
            ESP_LOGE(TAG, "USB video frame %lu chunk %u invalid", (unsigned long)sequence,
                     invalid_chunk);
        else if (error == DRH_RECORD_TRAILING_BYTES)
            ESP_LOGE(TAG, "USB video frame %lu has trailing bytes", (unsigned long)sequence);
        return;
    }
    ++stream.parsed_frames;
    atomic_store_explicit(&shared.last_pc_activity_ms, (uint32_t)(esp_timer_get_time() / 1000),
                          memory_order_release);
    if (!atomic_load_explicit(&shared.gamepad_ready, memory_order_acquire))
    {
        ++stats.skipped;
        if (sequence == 0)
            ESP_LOGW(TAG, "GamePad not ready; ignoring frames until control is active");
        return;
    }
    stream.record_sequence = sequence;
    const bool sent = send_video_frame(picture.idr, picture.chunks, picture.sizes);
    if (sent && picture.idr)
    {
        // Local submission, not a GamePad recovery-success
        ESP_LOGI(TAG, "PC_IDR_SENT:%lu", (unsigned long)sequence);
        bridge_send(BRIDGE_IDR_SENT, sequence, NULL, 0);
    }
    log_pc_video_stats();
}
