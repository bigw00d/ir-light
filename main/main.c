/*
 * ステップ1〜3: ニトリ照明 (CI01/CI02/CI03) 実機送信テスト（M5Stack Basic V2.7）
 *
 *  - ニトリ CI01/CI02/CI03 解析済みコード（docs/ir-codes.md）を本体ボタンに割り当て:
 *    - ボタンA (G39): 全灯 (AEHA {0x13, 0x17, 0x52}, T=380us, repeat=3)
 *    - ボタンB (G38): 電源トグル (AEHA {0x13, 0x17, 0x28}, T=380us, repeat=3)
 *    - ボタンC (G37): 電源トグル (RAW 78 pairs 実測値そのまま)
 *  - IR 受信 (G36) も継続動作
 *
 * 配線:
 *  IR送信回路(2SC1815ベース抵抗側) -> G26
 *  IR受信モジュール OUT            -> G36（VCC=3.3V）
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "ir_tx.h"
#include "ir_rx.h"

#define IR_TX_GPIO  GPIO_NUM_26
#define IR_RX_GPIO  GPIO_NUM_36
#define BTN_A_GPIO  GPIO_NUM_39
#define BTN_B_GPIO  GPIO_NUM_38
#define BTN_C_GPIO  GPIO_NUM_37

static const char *TAG = "main";

static const uint8_t s_nitori_full_on[] = {0x13, 0x17, 0x52};
static const uint8_t s_nitori_power[]   = {0x13, 0x17, 0x28};

static const uint16_t s_raw_nitori_power[] = {
    3173,1359,534,992,536,989,536,201,562,203,561,964,562,201,562,202,562,202,562,990,
    535,991,535,991,535,203,561,991,536,201,562,202,562,202,561,203,561,202,561,203,
    561,991,535,202,562,991,535,203,561,202,561,8929,
    3172,1359,535,990,536,990,536,204,559,202,562,991,535,203,560,202,563,202,561,990,
    536,991,535,991,535,203,560,991,535,204,560,202,561,203,561,203,561,202,559,205,
    561,990,536,201,562,991,535,203,561,203,561,8953,
    3174,1357,535,965,561,990,536,201,563,202,561,990,536,202,561,202,562,201,562,990,
    536,990,536,990,536,202,560,992,535,202,562,200,563,202,562,202,561,203,561,202,
    562,965,560,202,561,990,536,202,562,201,562,0
};

static void on_ir_frame(const ir_frame_t *f, void *arg)
{
    (void)arg;
    ir_rx_print_frame(f);
}

static void button_task(void *pv)
{
    (void)pv;
    /* G37/38/39 は入力専用。基板側でプルアップ済み、押すとLOW */
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << BTN_A_GPIO) | (1ULL << BTN_B_GPIO) | (1ULL << BTN_C_GPIO),
        .mode = GPIO_MODE_INPUT,
    };
    gpio_config(&io);

    int prev_a = 1, prev_b = 1, prev_c = 1;
    for (;;) {
        int a = gpio_get_level(BTN_A_GPIO);
        int b = gpio_get_level(BTN_B_GPIO);
        int c = gpio_get_level(BTN_C_GPIO);
        if (prev_a && !a) {
            ESP_LOGI(TAG, "BTN A: Nitori FULL ON (AEHA)");
            esp_err_t err = ir_tx_send_aeha(s_nitori_full_on, sizeof(s_nitori_full_on), 380, 3);
            if (err != ESP_OK) ESP_LOGE(TAG, "send failed: %s", esp_err_to_name(err));
        }
        if (prev_b && !b) {
            ESP_LOGI(TAG, "BTN B: Nitori POWER TOGGLE (AEHA)");
            esp_err_t err = ir_tx_send_aeha(s_nitori_power, sizeof(s_nitori_power), 380, 3);
            if (err != ESP_OK) ESP_LOGE(TAG, "send failed: %s", esp_err_to_name(err));
        }
        if (prev_c && !c) {
            size_t pairs = sizeof(s_raw_nitori_power) / (2 * sizeof(uint16_t));
            ESP_LOGI(TAG, "BTN C: Nitori POWER TOGGLE (RAW %u pairs)", (unsigned)pairs);
            esp_err_t err = ir_tx_send_raw(s_raw_nitori_power, pairs, 1);
            if (err != ESP_OK) ESP_LOGE(TAG, "send failed: %s", esp_err_to_name(err));
        }
        prev_a = a;
        prev_b = b;
        prev_c = c;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(ir_tx_init(IR_TX_GPIO));
    ESP_ERROR_CHECK(ir_rx_start(IR_RX_GPIO, on_ir_frame, NULL));
    xTaskCreate(button_task, "buttons", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "準備完了: A=ニトリ全灯(AEHA), B=ニトリ電源(AEHA), C=ニトリ電源(RAW)");
}
