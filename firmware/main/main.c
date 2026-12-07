/*
 * Measures what a connection to a server costs an ESP32, the same way for
 * Pinscope (classic or post-quantum handshake) and for a TLS connection with
 * mbedTLS (esp-tls), so the numbers can be compared:
 *
 *   free_before     free heap with WiFi up, just before connecting
 *   held            how much of it the connection keeps while it is open
 *   peak            the most it took at any moment: free_before minus the
 *                   lowest free heap, sampled every millisecond by a task of
 *                   higher priority (the heap's own low-water mark is often
 *                   set earlier, by WiFi starting, so it cannot say this)
 *   connect_ms      from the start of the connection to online
 *
 * One line per round, starting with "MEASURE", read by measure.sh. The board
 * restarts for the next round, so every round starts from the same heap.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Pinscope
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#if CONFIG_MEASURE_TLS
#include "esp_tls.h"
extern const char ca_pem_start[] asm("_binary_measure_ca_pem_start");
#else
#include "pinscope.h"
#endif

static const char *TAG = "measure";
static EventGroupHandle_t net;

/* Kept across esp_restart() to count the rounds, and the build they belong to:
 * flashing resets the chip without powering it off, so a new firmware must
 * not carry on the count of the old one. */
RTC_NOINIT_ATTR static uint32_t round_magic, round_no, round_build;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(net, 1);
    }
}

static void wifi_up(void)
{
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t wifi = { 0 };

    net = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    strlcpy((char *)wifi.sta.ssid, CONFIG_MEASURE_WIFI_SSID, sizeof(wifi.sta.ssid));
    strlcpy((char *)wifi.sta.password, CONFIG_MEASURE_WIFI_PASSWORD, sizeof(wifi.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());
    xEventGroupWaitBits(net, 1, pdFALSE, pdTRUE, portMAX_DELAY);
}

static volatile uint32_t sampled_low;
static volatile int sampling;

static void sampler(void *arg)
{
    for (;;) {
        if (sampling) {
            uint32_t f = esp_get_free_heap_size();
            if (f < sampled_low) {
                sampled_low = f;
            }
        }
        vTaskDelay(1);
    }
}

#if CONFIG_MEASURE_FRAG_KB > 0
/* Cut the heap into pieces of FRAG_KB, so the largest block anyone can get is
 * about that size: a device that has been running for days. */
static void fragment(void)
{
    static void *blocks[256]; /* 1 KB of static RAM, in this measurement only */
    size_t size = CONFIG_MEASURE_FRAG_KB * 1024, n = 0;
    while (n < 256 && esp_get_free_heap_size() > 2 * size + 24 * 1024) {
        if (!(blocks[n] = malloc(size))) {
            break;
        }
        n++;
    }
    for (size_t i = 0; i < n; i += 2) {
        free(blocks[i]);
    }
    /* What was too small to cut stays whole; hold pieces of it too, so that no
     * free block is larger than about FRAG_KB anywhere. */
    static void *held[64];
    for (size_t h = 0; h < 64 && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) > size + 512; h++) {
        held[h] = malloc(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) - size / 2);
    }
    ESP_LOGI(TAG, "heap cut into %u KB pieces: %u free, largest block %u", CONFIG_MEASURE_FRAG_KB,
             (unsigned)esp_get_free_heap_size(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}
#endif

#if CONFIG_MEASURE_TLS
static const char *mode(void)
{
#if CONFIG_MEASURE_TLS12
    return "tls1.2";
#else
    return "tls1.3";
#endif
}

static esp_tls_t *tls;

/* 0 once a TLS session is open and has carried a message each way. */
static int connect_now(void)
{
    esp_tls_cfg_t cfg = {
        .cacert_buf = (const unsigned char *)ca_pem_start,
        .cacert_bytes = strlen(ca_pem_start) + 1,
        .common_name = "pinscope-measure",
        .timeout_ms = 15000,
#if CONFIG_MEASURE_TLS12
        .tls_version = ESP_TLS_VER_TLS_1_2,
#else
        .tls_version = ESP_TLS_VER_TLS_1_3,
#endif
    };
    tls = esp_tls_init();
    if (!tls || esp_tls_conn_new_sync(CONFIG_MEASURE_TLS_HOST, strlen(CONFIG_MEASURE_TLS_HOST),
                                      CONFIG_MEASURE_TLS_PORT, &cfg, tls) != 1) {
        return -1;
    }
    char buf[8];
    if (esp_tls_conn_write(tls, "ping\n", 5) != 5 || esp_tls_conn_read(tls, buf, sizeof(buf)) <= 0) {
        return -1;
    }
    return 0;
}
#else
static const char *mode(void)
{
#if CONFIG_PINSCOPE_PQ
    return "pinscope-pq";
#else
    return "pinscope";
#endif
}

static int connect_now(void)
{
    pinscope_start(NULL);
    for (int i = 0; i < 300; i++) {
        if (pinscope_state() == PINSCOPE_ONLINE) {
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return -1;
}
#endif

void app_main(void)
{
    uint32_t build = 0;
    for (const char *c = __DATE__ __TIME__ CONFIG_MEASURE_WIFI_SSID; *c; c++) {
        build = build * 31 + (uint8_t)*c;
    }
    build ^= (uint32_t)CONFIG_MEASURE_FRAG_KB << 24;
#if CONFIG_MEASURE_TLS
    build ^= 0x7151;
#endif
#if CONFIG_PINSCOPE_PQ
    build ^= 0x9090;
#endif
    if (round_magic != 0x5053514d || round_build != build || esp_reset_reason() == ESP_RST_POWERON) {
        round_magic = 0x5053514d;
        round_build = build;
        round_no = 0;
    }
    round_no++;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    wifi_up();
    vTaskDelay(pdMS_TO_TICKS(2000)); /* let WiFi settle */

#if CONFIG_MEASURE_FRAG_KB > 0
    fragment();
#endif
    xTaskCreate(sampler, "sampler", 2048, NULL, configMAX_PRIORITIES - 2, NULL);
    vTaskDelay(pdMS_TO_TICKS(100));
    uint32_t before = esp_get_free_heap_size(), low_before = esp_get_minimum_free_heap_size();
    sampled_low = before;
    sampling = 1;
    int64_t t0 = esp_timer_get_time();
    int rc = connect_now();
    uint32_t ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    vTaskDelay(pdMS_TO_TICKS(3000)); /* the connection settles: metrics, first frames */
    sampling = 0;
    uint32_t after = esp_get_free_heap_size(), low = esp_get_minimum_free_heap_size();
    if (low < low_before && low < sampled_low) {
        sampled_low = low; /* a new low-water mark is exact, and lower than any sample */
    }

    printf("MEASURE mode=%s round=%u ok=%d connect_ms=%u free_before=%u held=%d peak=%d "
           "lowest_before=%u lowest=%u largest_block=%u frag_kb=%d\n",
           mode(), (unsigned)round_no, rc == 0, (unsigned)ms, (unsigned)before, (int)(before - after),
           (int)(before - sampled_low), (unsigned)low_before, (unsigned)low,
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), CONFIG_MEASURE_FRAG_KB);
    fflush(stdout);

    if (round_no < CONFIG_MEASURE_ROUNDS) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
    printf("MEASURE done\n");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        printf("MEASURE idle free=%u lowest=%u\n", (unsigned)esp_get_free_heap_size(),
               (unsigned)esp_get_minimum_free_heap_size());
    }
}
