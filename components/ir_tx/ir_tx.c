#include <stdlib.h>
#include "esp_check.h"
#include "esp_log.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "ir_tx.h"

static const char *TAG = "ir_tx";

#define IR_RES_HZ      1000000   /* 1 tick = 1us */
#define IR_MAX_TICKS   32767     /* RMT duration は15bit */
#define IR_FRAME_GAP   20000     /* フレーム間ギャップ(us) */

static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_enc;

static inline uint32_t clamp_ticks(uint32_t us)
{
    if (us == 0) return 1;              /* duration 0 は終端扱いになるため */
    return us > IR_MAX_TICKS ? IR_MAX_TICKS : us;
}

static inline rmt_symbol_word_t mark_space(uint32_t mark_us, uint32_t space_us)
{
    return (rmt_symbol_word_t){
        .level0 = 1, .duration0 = clamp_ticks(mark_us),
        .level1 = 0, .duration1 = clamp_ticks(space_us),
    };
}

esp_err_t ir_tx_init(gpio_num_t gpio)
{
    rmt_tx_channel_config_t cfg = {
        .gpio_num = gpio,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RES_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&cfg, &s_chan), TAG, "rmt_new_tx_channel");

    rmt_carrier_config_t carrier = {
        .frequency_hz = 38000,
        .duty_cycle = 0.33f,   /* 平均電流を抑えるため 1/3 */
    };
    ESP_RETURN_ON_ERROR(rmt_apply_carrier(s_chan, &carrier), TAG, "rmt_apply_carrier");

    rmt_copy_encoder_config_t enc_cfg = {};
    ESP_RETURN_ON_ERROR(rmt_new_copy_encoder(&enc_cfg, &s_enc), TAG, "rmt_new_copy_encoder");

    ESP_RETURN_ON_ERROR(rmt_enable(s_chan), TAG, "rmt_enable");
    ESP_LOGI(TAG, "IR TX ready on GPIO%d", gpio);
    return ESP_OK;
}

static esp_err_t transmit(const rmt_symbol_word_t *sym, size_t n, int repeat)
{
    if (!s_chan) return ESP_ERR_INVALID_STATE;
    if (repeat < 1) repeat = 1;
    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    for (int r = 0; r < repeat; r++) {
        ESP_RETURN_ON_ERROR(rmt_transmit(s_chan, s_enc, sym, n * sizeof(rmt_symbol_word_t), &tx_cfg),
                            TAG, "rmt_transmit");
        ESP_RETURN_ON_ERROR(rmt_tx_wait_all_done(s_chan, 1000), TAG, "wait");
    }
    return ESP_OK;
}

esp_err_t ir_tx_send_raw(const uint16_t *pairs, size_t n_pairs, int repeat)
{
    if (!pairs || n_pairs == 0) return ESP_ERR_INVALID_ARG;
    rmt_symbol_word_t *sym = malloc(n_pairs * sizeof(*sym));
    if (!sym) return ESP_ERR_NO_MEM;
    for (size_t i = 0; i < n_pairs; i++) {
        uint32_t space = pairs[i * 2 + 1];
        if (i == n_pairs - 1 && space == 0) space = IR_FRAME_GAP;
        sym[i] = mark_space(pairs[i * 2], space);
    }
    esp_err_t err = transmit(sym, n_pairs, repeat);
    free(sym);
    return err;
}

esp_err_t ir_tx_send_nec(uint32_t code, int repeat)
{
    /* leader + 32bit + stop */
    rmt_symbol_word_t sym[34];
    size_t n = 0;
    sym[n++] = mark_space(9000, 4500);
    for (int i = 0; i < 32; i++) {
        sym[n++] = mark_space(560, (code >> i) & 1 ? 1690 : 560);
    }
    sym[n++] = mark_space(560, IR_FRAME_GAP);
    return transmit(sym, n, repeat);
}

esp_err_t ir_tx_send_aeha(const uint8_t *data, size_t len, uint16_t t_us, int repeat)
{
    if (!data || len == 0) return ESP_ERR_INVALID_ARG;
    if (t_us == 0) t_us = 425;
    size_t n_sym = 1 + len * 8 + 1;
    rmt_symbol_word_t *sym = malloc(n_sym * sizeof(*sym));
    if (!sym) return ESP_ERR_NO_MEM;
    size_t n = 0;
    sym[n++] = mark_space(8 * t_us, 4 * t_us);
    for (size_t b = 0; b < len; b++) {
        for (int i = 0; i < 8; i++) {   /* 各バイトLSBから */
            sym[n++] = mark_space(t_us, (data[b] >> i) & 1 ? 3 * t_us : t_us);
        }
    }
    sym[n++] = mark_space(t_us, IR_FRAME_GAP);
    esp_err_t err = transmit(sym, n, repeat);
    free(sym);
    return err;
}
