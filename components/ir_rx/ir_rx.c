#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "driver/rmt_rx.h"
#include "ir_rx.h"

static const char *TAG = "ir_rx";

typedef struct {
    rmt_channel_handle_t chan;
    QueueHandle_t queue;
    ir_rx_cb_t cb;
    void *arg;
} ir_rx_ctx_t;

static ir_rx_ctx_t s_ctx;
static rmt_symbol_word_t s_buf[IR_RX_MAX_SYMBOLS];
static ir_frame_t s_frame;

static bool IRAM_ATTR on_recv_done(rmt_channel_handle_t chan,
                                   const rmt_rx_done_event_data_t *edata, void *user)
{
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR((QueueHandle_t)user, edata, &woken);
    return woken == pdTRUE;
}

static inline bool in_range(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi;
}

/* 受信モジュールの出力はアクティブLOWなので、LOW区間 = mark とする */
static void to_raw(const rmt_symbol_word_t *s, size_t n, ir_frame_t *f)
{
    f->raw_pairs = 0;
    for (size_t i = 0; i < n && i < IR_RX_MAX_SYMBOLS; i++) {
        uint32_t mark  = s[i].level0 == 0 ? s[i].duration0 : s[i].duration1;
        uint32_t space = s[i].level0 == 0 ? s[i].duration1 : 0;
        f->raw[f->raw_pairs * 2]     = mark;
        f->raw[f->raw_pairs * 2 + 1] = space;
        f->raw_pairs++;
    }
}

static bool decode_nec(ir_frame_t *f)
{
    const uint16_t *r = f->raw;
    if (f->raw_pairs < 1 || !in_range(r[0], 7500, 10500)) return false;
    if (in_range(r[1], 1800, 2800)) {           /* リピートコード */
        f->proto = IR_PROTO_NEC_REPEAT;
        return true;
    }
    if (!in_range(r[1], 3800, 5200) || f->raw_pairs < 33) return false;
    uint32_t code = 0;
    for (int i = 0; i < 32; i++) {
        uint16_t space = r[(i + 1) * 2 + 1];
        if (space > 1120) code |= (1UL << i);
    }
    f->proto = IR_PROTO_NEC;
    f->nec_code = code;
    return true;
}

static bool decode_aeha(ir_frame_t *f)
{
    const uint16_t *r = f->raw;
    if (f->raw_pairs < 2) return false;
    /* leader: 8T / 4T (T = 350〜500us) */
    if (!in_range(r[0], 2600, 4300) || !in_range(r[1], 1200, 2200)) return false;
    uint32_t t = (r[0] / 8 + r[1] / 4) / 2;
    size_t bits = 0;
    memset(f->aeha_data, 0, sizeof(f->aeha_data));
    for (size_t i = 1; i < f->raw_pairs; i++) {
        uint16_t space = r[i * 2 + 1];
        if (space == 0 || space > 6 * t) break;   /* stop bit / フレーム間 */
        if (bits / 8 >= sizeof(f->aeha_data)) break;
        if (space > 2 * t) f->aeha_data[bits / 8] |= (1 << (bits % 8));
        bits++;
    }
    if (bits < 8) return false;
    f->proto = IR_PROTO_AEHA;
    f->aeha_len = bits / 8;
    f->aeha_t_us = t;
    if (bits % 8) ESP_LOGW(TAG, "AEHA: bit count %u is not a multiple of 8", (unsigned)bits);
    return true;
}

void ir_rx_print_frame(const ir_frame_t *f)
{
    switch (f->proto) {
    case IR_PROTO_NEC:
        printf("[NEC] code=0x%08lX  addr=0x%02lX ~addr=0x%02lX cmd=0x%02lX ~cmd=0x%02lX\n",
               (unsigned long)f->nec_code,
               (unsigned long)(f->nec_code & 0xFF), (unsigned long)((f->nec_code >> 8) & 0xFF),
               (unsigned long)((f->nec_code >> 16) & 0xFF), (unsigned long)((f->nec_code >> 24) & 0xFF));
        printf("  -> ir_tx_send_nec(0x%08lX, 1);\n", (unsigned long)f->nec_code);
        break;
    case IR_PROTO_NEC_REPEAT:
        printf("[NEC] repeat\n");
        break;
    case IR_PROTO_AEHA:
        printf("[AEHA] T=%uus len=%u data=", f->aeha_t_us, (unsigned)f->aeha_len);
        for (size_t i = 0; i < f->aeha_len; i++) printf("%02X ", f->aeha_data[i]);
        printf("\n  -> static const uint8_t code[] = {");
        for (size_t i = 0; i < f->aeha_len; i++) printf("0x%02X%s", f->aeha_data[i], i + 1 < f->aeha_len ? ", " : "");
        printf("};\n     ir_tx_send_aeha(code, sizeof(code), %u, 1);\n", f->aeha_t_us);
        break;
    default:
        printf("[UNKNOWN] %u pairs\n", (unsigned)f->raw_pairs);
        break;
    }
    printf("  raw (%u pairs): static const uint16_t raw[] = {", (unsigned)f->raw_pairs);
    for (size_t i = 0; i < f->raw_pairs * 2; i++) {
        printf("%u%s", f->raw[i], i + 1 < f->raw_pairs * 2 ? "," : "");
    }
    printf("};\n\n");
}

static void rx_task(void *pv)
{
    rmt_receive_config_t rcfg = {
        .signal_range_min_ns = 1250,          /* これより短いパルスはノイズとして無視 */
        .signal_range_max_ns = 12 * 1000 * 1000, /* 12ms 無信号でフレーム終了 */
    };
    rmt_rx_done_event_data_t ev;

    ESP_ERROR_CHECK(rmt_receive(s_ctx.chan, s_buf, sizeof(s_buf), &rcfg));
    for (;;) {
        if (xQueueReceive(s_ctx.queue, &ev, portMAX_DELAY) == pdTRUE) {
            memset(&s_frame, 0, sizeof(s_frame));
            to_raw(ev.received_symbols, ev.num_symbols, &s_frame);
            /* 次の受信をすぐ開始（s_frame にコピー済み） */
            ESP_ERROR_CHECK(rmt_receive(s_ctx.chan, s_buf, sizeof(s_buf), &rcfg));

            if (s_frame.raw_pairs < 2) continue;  /* ノイズ */
            if (!decode_nec(&s_frame)) decode_aeha(&s_frame);
            if (s_ctx.cb) s_ctx.cb(&s_frame, s_ctx.arg);
        }
    }
}

esp_err_t ir_rx_start(gpio_num_t gpio, ir_rx_cb_t cb, void *arg)
{
    rmt_rx_channel_config_t cfg = {
        .gpio_num = gpio,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000000,
        .mem_block_symbols = IR_RX_MAX_SYMBOLS, /* ESP32: 64シンボル x 4ブロック */
    };
    ESP_RETURN_ON_ERROR(rmt_new_rx_channel(&cfg, &s_ctx.chan), TAG, "rmt_new_rx_channel");

    s_ctx.queue = xQueueCreate(2, sizeof(rmt_rx_done_event_data_t));
    ESP_RETURN_ON_FALSE(s_ctx.queue, ESP_ERR_NO_MEM, TAG, "queue");
    s_ctx.cb = cb;
    s_ctx.arg = arg;

    rmt_rx_event_callbacks_t cbs = { .on_recv_done = on_recv_done };
    ESP_RETURN_ON_ERROR(rmt_rx_register_event_callbacks(s_ctx.chan, &cbs, s_ctx.queue), TAG, "callbacks");
    ESP_RETURN_ON_ERROR(rmt_enable(s_ctx.chan), TAG, "rmt_enable");

    ESP_LOGI(TAG, "IR RX ready on GPIO%d", gpio);
    BaseType_t ok = xTaskCreate(rx_task, "ir_rx", 4096, NULL, 5, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
