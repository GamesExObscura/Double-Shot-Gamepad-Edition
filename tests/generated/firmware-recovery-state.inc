static void apply_recovery(video_recovery_event_t event, bool pc)
{
    const video_recovery_effect_t effect = video_recovery_effect(event, pc);
    if (event == VIDEO_BEGIN_IDR)
    {
        atomic_store_explicit(&shared.recovering, effect.recovering != 0, memory_order_release);
        atomic_store_explicit(&shared.need_idr, effect.need_idr != 0, memory_order_release);
        return;
    }
    if (effect.started >= 0)
        atomic_store_explicit(&shared.video_started, effect.started != 0, memory_order_release);
    if (effect.need_idr >= 0)
        atomic_store_explicit(&shared.need_idr, effect.need_idr != 0, memory_order_release);
    if (effect.recovering >= 0)
        atomic_store_explicit(&shared.recovering, effect.recovering != 0, memory_order_release);
}

