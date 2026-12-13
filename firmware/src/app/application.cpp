#include "app/application.h"
#include "audio/audio_stream.h"
#include "gamepad/input_forwarder.h"
#include "diagnostics/memory_diagnostics.h"
#include "network/wifi_setup.h"
#include "network/country_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network/connection.h"
#include "gamepad/gamepad_runtime.h"
#include "transport/usb_stream.h"
#include "video/video_stream.h"

namespace app {
void run()
{
    memory_diagnostics_start();
    /* Core video needs one contiguous 64 KiB allocation. Reserve it before
     * Wi-Fi and the optional accessory tasks split the remaining heap. */
    const bool picture_buffer_reserved = usb_stream_reserve_picture_buffer();
    (void)picture_buffer_reserved; // A failed early reservation is retried at BEGIN.
    uint8_t mac[6];
    wifi_setup(mac);
    usb_stream_start();
    ESP_ERROR_CHECK(video_stream_start());
    audio_stream_start();
    input_start();
    // A blank adapter waits on USB setup before transmitting in any country.
    // Existing paired US adapters retain their previous startup behavior.
    while(!country_config_ready())vTaskDelay(pdMS_TO_TICKS(100));
    connect_gamepad(mac);
    runtime_start();
}
} // namespace app
