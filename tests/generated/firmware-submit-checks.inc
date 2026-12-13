static bool submit_checked_frame(bool pc, bool idr, const uint8_t* payloads[CHUNK_COUNT],
                                 const uint16_t sizes[CHUNK_COUNT])
{
    bool sent = submit_frame(pc, idr, payloads, sizes);
    /* Keep the tested standby format-only slot after each IDR. */
    if (sent && idr && !pc)
        sent = submit_frame(pc, false, NULL, NULL);
    if (!sent)
    {
        if (pc)
            ++stats.local_failures;
        apply_recovery(VIDEO_LOCAL_FAILURE, pc);
        /* A local loss invalidates following P pictures. Notify the host even
         * though need_idr is already set, rather than waiting for its timer. */
        if (pc)
        {
            atomic_store_explicit(&shared.last_idr_notice_ms, (uint32_t)(esp_timer_get_time() / 1000),
                                  memory_order_release);
            ESP_LOGI(TAG, "PC_IDR_REQUEST");
            bridge_send(BRIDGE_IDR_REQUEST, 0, NULL, 0);
        }
    }
    return sent;
}

static bool send_video_frame(bool idr, const uint8_t* payloads[CHUNK_COUNT],
                             const uint16_t sizes[CHUNK_COUNT])
{
    bool sent;
    /* Keep P pictures ordered during receiver-requested recovery. A local
     * failure or reconnect still requires an IDR before dependent pictures. */
    if (!video_recovery_can_submit(idr, atomic_load_explicit(&shared.video_started, memory_order_acquire)))
    {
        ++stats.skipped;
        submit_frame(true, false, NULL, NULL);
        sent = false;
    } else
    {
        sent = submit_checked_frame(true, idr, payloads, sizes);
        if (sent)
            ++stats.sent;
    }
    return sent;
}

