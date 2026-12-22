#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IR_RX_MAX_SYMBOLS 256

typedef enum {
    IR_PROTO_UNKNOWN = 0,
    IR_PROTO_NEC,
    IR_PROTO_NEC_REPEAT,
    IR_PROTO_AEHA,
} ir_proto_t;

typedef struct {
    ir_proto_t proto;
    uint32_t nec_code;              /* NEC: 受信順(LSB first)の32bit */
    uint8_t aeha_data[32];          /* AEHA: バイト列 */
    size_t aeha_len;
    uint16_t aeha_t_us;             /* AEHA: 推定した単位時間 T */
    uint16_t raw[IR_RX_MAX_SYMBOLS * 2]; /* {mark, space, ...} us */
    size_t raw_pairs;
} ir_frame_t;

typedef void (*ir_rx_cb_t)(const ir_frame_t *frame, void *arg);

/* 受信モジュール(VS1838B等、出力アクティブLOW)を gpio に接続。
 * 1フレーム受信ごとに cb が受信タスクから呼ばれる */
esp_err_t ir_rx_start(gpio_num_t gpio, ir_rx_cb_t cb, void *arg);

/* フレームの内容をログに出す（ir_tx 用のコードもそのまま出力） */
void ir_rx_print_frame(const ir_frame_t *f);

#ifdef __cplusplus
}
#endif
