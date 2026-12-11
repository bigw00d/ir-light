#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GPIO HIGH = LED ON（NPNトランジスタ駆動を想定）。38kHz / duty 33% */
esp_err_t ir_tx_init(gpio_num_t gpio);

/* 生データ送信。pairs = {mark_us, space_us, mark_us, space_us, ...}
 * n_pairs はペア数。最後の space が 0 の場合はフレーム間ギャップに置き換える */
esp_err_t ir_tx_send_raw(const uint16_t *pairs, size_t n_pairs, int repeat);

/* NECフォーマット。code は受信側 ir_rx が表示した32bit値（LSBから送信） */
esp_err_t ir_tx_send_nec(uint32_t code, int repeat);

/* 家製協(AEHA)フォーマット。t_us は単位時間 T（通常 350〜500us、0なら425us） */
esp_err_t ir_tx_send_aeha(const uint8_t *data, size_t len, uint16_t t_us, int repeat);

#ifdef __cplusplus
}
#endif
