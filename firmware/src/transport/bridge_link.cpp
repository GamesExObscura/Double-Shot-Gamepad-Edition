#include "bridge_link.h"
#include "network/country_config.h"
#include "common/bridge_record.h"
#include "network/pairing_ap.h"
#include "video/video_stream.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "frame_ack_retry.h"
#include <stdlib.h>
#include <string.h>
#include <atomic>

/* A record waits this long for room in the USB buffer before it is dropped. */
#define WAIT_MS 20

static const char* TAG = "bridge_link";
static uint32_t boot_id;
static std::atomic<uint32_t> dropped{0};
static_assert(std::atomic<uint32_t>::is_always_lock_free);
static FrameAckRetry credit;
static SemaphoreHandle_t credit_wire;
static portMUX_TYPE credit_lock=portMUX_INITIALIZER_UNLOCKED;
static std::atomic<uint32_t> credit_retries{0},credit_failures{0};

static void poll_credit()
{
    if(!credit_wire||xSemaphoreTake(credit_wire,0)!=pdTRUE)return;
    if(!video_stream_gamepad_ready()){
        portENTER_CRITICAL(&credit_lock);credit.Reset();portEXIT_CRITICAL(&credit_lock);
        xSemaphoreGive(credit_wire);return;
    }
    FrameAckRetry::Ticket ticket;
    portENTER_CRITICAL(&credit_lock);
    const bool due=credit.Take(esp_timer_get_time(),ticket);
    portEXIT_CRITICAL(&credit_lock);
    if(due){
        uint8_t record[RECORD_HEADER_SIZE];
        const auto size=bridge_encode(record,BRIDGE_FRAME_DONE,ticket.sequence,nullptr,0);
        if(ticket.retry)++credit_retries;
        // A full TX ring must not block the video sender or lose its only credit.
        if(!usb_serial_jtag_is_connected()||usb_serial_jtag_write_bytes(record,size,0)!=(int)size)++credit_failures;
    }
    xSemaphoreGive(credit_wire);
}
void bridge_frame_credit_complete(uint32_t sequence)
{
    xSemaphoreTake(credit_wire,portMAX_DELAY);
    // A frame finishing concurrently with disconnect cannot re-arm old retries.
    if(!video_stream_gamepad_ready()){xSemaphoreGive(credit_wire);return;}
    portENTER_CRITICAL(&credit_lock);credit.Complete(sequence,esp_timer_get_time());portEXIT_CRITICAL(&credit_lock);
    xSemaphoreGive(credit_wire);poll_credit();
}
void bridge_frame_credit_accepted(uint32_t sequence)
{
    xSemaphoreTake(credit_wire,portMAX_DELAY);
    portENTER_CRITICAL(&credit_lock);credit.Accepted(sequence);portEXIT_CRITICAL(&credit_lock);
    xSemaphoreGive(credit_wire);
}
void bridge_frame_credit_reset()
{
    if(!credit_wire)return;
    xSemaphoreTake(credit_wire,portMAX_DELAY);
    portENTER_CRITICAL(&credit_lock);credit.Reset();portEXIT_CRITICAL(&credit_lock);
    xSemaphoreGive(credit_wire);
}
static void credit_task(void*)
{
    unsigned reports=0;
    for(;;){poll_credit();if(++reports==500){reports=0;ESP_LOGI(TAG,"PC_ACK_STATS:retries=%lu queue_failures=%lu",(unsigned long)credit_retries.load(),(unsigned long)credit_failures.load());}vTaskDelay(pdMS_TO_TICKS(10));}
}

void bridge_send(uint8_t type, uint32_t sequence, const void* payload, size_t length)
{
    uint8_t record[RECORD_HEADER_SIZE + BRIDGE_MAX_PAYLOAD];
    const size_t size = bridge_encode(record, type, sequence, payload, length);
    /* The USB driver queues a whole write or none of it, so log text can land between records but
     * never inside one, and the PC finds each record by its magic and checksum. */
    if (!size || !usb_serial_jtag_is_connected() ||
        usb_serial_jtag_write_bytes(record, size, pdMS_TO_TICKS(WAIT_MS)) != (int)size)
        dropped.fetch_add(1, std::memory_order_relaxed);
}

void bridge_send_state(void)
{
    const int code = pairing_ap_code();
    const uint8_t payload[4] = {video_stream_gamepad_ready() ? (uint8_t)1 : (uint8_t)0,
                                code >= 0 ? (uint8_t)1 : (uint8_t)0, (uint8_t)(code >= 0 ? code : 0), 0};
    bridge_send(BRIDGE_STATE, 0, payload, sizeof(payload));
}

void bridge_send_error(const char* message)
{
    ESP_LOGE(TAG, "PC_STREAM_ERROR:%s", message);
    bridge_send(BRIDGE_ERROR, 0, message, strnlen(message, BRIDGE_MAX_PAYLOAD));
}

uint32_t bridge_dropped_records(void) { return dropped.load(std::memory_order_relaxed); }

static void announce_task(void* unused)
{
    (void)unused;
    uint8_t hello[8] = {6, 0, 255, 15}; // Raw NFC read/write plus native Wii U IRCOM; saved pairing/region unchanged.
    record_put_u32(hello + 4, boot_id);
    while (true)
    {
        bridge_send(BRIDGE_HELLO, 0, hello, sizeof(hello));
        bridge_send_state();
        country_config_report();
        country_config_poll();
        vTaskDelay(pdMS_TO_TICKS(BRIDGE_STATE_PERIOD_MS));
    }
}

void bridge_link_start(void)
{
    boot_id = esp_random();
    credit_wire=xSemaphoreCreateMutex();
    if(!credit_wire||xTaskCreate(credit_task,"frame_credit",2048,nullptr,4,nullptr)!=pdPASS)abort();
    if (xTaskCreate(announce_task, "bridge_state", 2560, NULL, 3, NULL) != pdPASS)
        abort();
}
