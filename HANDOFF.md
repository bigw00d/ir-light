# HANDOFF.md — ir-light 引き継ぎメモ

このファイルは Claude Code への引き継ぎ用。作業前に必ず読むこと。
応答・コメント・コミットメッセージは日本語でよい。

## 1. 目的

M5Stack Basic V2.7 (ESP32) から赤外線（G26、同一室内から 4 機種すべてに到達）を送信し、以下 4 機種を操作する。

- **コイズミ照明 `KRH-TG-9A`**（調光・調色対応 LED シーリングライト）※人感センサー連動の対象
- **ニトリ 照明用リモコン `CI01/CI02/CI03専用`**
- **DAIKIN `ARC478A114`**（小型エアコン）
- **DAIKIN `ARC472A124`**（大型エアコン）

操作のトリガーは次の3つ。

1. スマホ（Wi-Fi 経由。ブラウザから各機器を操作できる Web UI を想定）
2. 人感センサー（SB412A）による **コイズミ照明 `KRH-TG-9A`** の自動点灯 → 無反応が続いたら自動消灯
3. M5Stack 本体のボタン A/B/C（手動操作パネル）

## 2. 開発環境

- VS Code + ESP-IDF 拡張、**ESP-IDF v5.3 以降**（新 RMT ドライバ `driver/rmt_tx.h` / `rmt_rx.h`、
  コンポーネント名 `esp_driver_rmt` / `esp_driver_gpio` を使用）
- ターゲット: `esp32`（`sdkconfig.defaults` で指定済み、フラッシュ 16MB）
- 書き込み: USB（CH9102。Windows では CH343 系ドライバが必要）
- ソース管理: GitHub（Private 想定）
  - コミットする: `main/`, `components/`, `docs/`, `CMakeLists.txt`, `sdkconfig.defaults`, `.gitignore`, `README.md`, `HANDOFF.md`（存在すれば `dependencies.lock`）
  - コミットしない: `build/`, `sdkconfig`, `managed_components/`, `.vscode/`（`extensions.json` 以外）, `main/secrets.h`
  - menuconfig の変更は `idf.py save-defconfig` で `sdkconfig.defaults` に反映してコミットする
  - Wi-Fi の SSID/パスワードは `main/secrets.h`（git 管理外）に置く。リポジトリには `secrets.h.example` を置く

## 3. ハードウェア構成とピン割り当て

| 機能 | GPIO | 部品 / 備考 |
|---|---|---|
| IR 送信 | **G26** | 2SC1815 のベース（100Ω 経由）。HIGH = LED 点灯 |
| IR 受信 | **G36** | GP1UXC41QS（既製の受光基板）。出力アクティブ LOW。入力専用ピン |
| 人感センサー | **G35** | SB412A。検知時 HIGH(約3V)、待機時 0V。入力専用ピン |
| ボタン A/B/C | G39 / G38 / G37 | 本体ボタン。押すと LOW（基板側でプルアップ済み） |
| 使用禁止 | G25 | 本体スピーカー |
| 使用禁止 | G18/G19/G23/G4 等 | LCD・SD カードの SPI |
| 空き（候補） | G2, G5 | ブザー等を追加する場合 |

### IR 送信回路
- 5V → 10Ω → 赤外線 LED ×2（直列）→ 2SC1815 コレクタ、エミッタ → GND
- G26 → 100Ω → 2SC1815 ベース
- **注意**: 10Ω だとピーク約 200mA で 2SC1815 の定格 Ic=150mA を超える。
  対策候補: 22Ω に変更（約 90mA）または 2SC2120 等に交換。ソフト側はキャリア duty 33% で平均電流を抑えている
- 5V–GND 間に 100µF 程度の電解コンデンサを推奨
- 出力が HIGH のまま止まると LED が焼けるため、送信以外で G26 を HIGH にしないこと（RMT のアイドルは LOW）

### IR 受信（受光基板）
- 元は M5StickC 用の基板（GP1UXC41QS + 100µF + アクティブブザー）
- **受光モジュールの電源は 3.3V に接続**（5V だと出力が 5V になり ESP32 の入力定格を超える）
- 基板上のブザー（元配線 G26）は**接続しない**（G26 は IR 送信と衝突する）

### 人感センサー SB412A
- 電源 3〜12V（5V か 3.3V から供給）。出力保持時間は標準 10 秒（基板の抵抗で変更可能だが不要）
- 消灯までのタイマーは ESP32 側で管理する
- 電源投入直後は出力が不安定なので、起動後しばらく（例: 30〜60 秒）は検知を無視する
- 飼い犬（ハスキー）にも反応する可能性がある → センサー有効/無効の切替、手動消灯後の無効期間、
  有効時間帯の設定を用意すること

## 4. 操作対象（4 機種）

1. **コイズミ照明 `KRH-TG-9A`**（LED シーリングライト・人感センサー連動対象）
   - **解析済み（[docs/ir-codes.md](docs/ir-codes.md)）**: 拡張 NEC 形式（アドレス `0x80`, `0x6E`）
   - 全灯 `0xEE116E80` / 消灯 `0xFF006E80` は個別コード（トグルではない）であり、実機での RAW / NEC 送信動作確認済み
   - 常夜灯・調光・調色・2ch 等の他ボタンは必要に応じて追加解析
2. **ニトリ 照明用リモコン `CI01/CI02/CI03専用`**
   - **解析・実機送信検証済み（[docs/ir-codes.md](docs/ir-codes.md)）**: AEHA 形式（3 バイト, `T=380µs`, `repeat=3`）
   - 全灯 `{0x13, 0x17, 0x52}` / 電源トグル `{0x13, 0x17, 0x28}` ともに `ir_tx_send_aeha` で実機動作確認済み
3. **DAIKIN `ARC478A114`**（小型エアコン）
   - 未解析（エアコン特有のマルチフレーム連続送信が想定されるため、`ir_rx` 連続受信強化後に解析）
4. **DAIKIN `ARC472A124`**（大型エアコン）
   - 未解析（同上）

## 5. 現在のコード（ビルド・照明2機種実機検証済み）

```
ir-light/
├─ .gitignore
├─ CMakeLists.txt
├─ sdkconfig.defaults
├─ README.md
├─ HANDOFF.md
├─ docs/ir-codes.md       # 解析・検証済み IR コード一覧（KRH-TG-9A / ニトリ）
├─ main/
│  ├─ CMakeLists.txt
│  ├─ main.c              # 受信解析＋本体ボタン送信テスト（現在はニトリ用を割り当て）
│  └─ secrets.h.example   # Wi-Fi 認証情報の雛形
├─ components/ir_tx/      # RMT 送信: ir_tx_send_nec / ir_tx_send_aeha / ir_tx_send_raw
└─ components/ir_rx/      # RMT 受信＋簡易デコード（NEC / AEHA / RAW 表示）
```

- `ir_tx`: 1MHz 分解能、38kHz キャリア duty 33%、copy encoder。フレーム間ギャップ 20ms
- `ir_rx`: 1MHz、mem_block_symbols=256（ESP32 で 4 ブロック使用）、1.25µs 未満は無視、12ms 無信号でフレーム終了。
  受信結果を `ir_tx` にそのまま貼れる形式でシリアル出力する（DAIKIN エアコンの連続フレーム解析向けに今後マルチフレーム対応予定）
- `main.c`: テスト用ファームウェア（`ir_rx` 受信待機 + 本体ボタン A/B/C 送信。直近はニトリ照明のテスト用に設定）

## 6. TODO（優先順）

1. [x] `idf.py build` を通す（コンパイルエラー修正）
2. [x] 実機で `KRH-TG-9A`（全灯・消灯）を受信し、形式とコードを記録（`docs/ir-codes.md`）
3. [x] ボタン A/B/C 送信で `KRH-TG-9A` 照明が反応することを確認（NEC / RAW ともに確認済み）
4. [ ] 追加リモコンの信号解析・記録（`docs/ir-codes.md`）:
   - [x] ニトリ `CI01/CI02/CI03専用`（全灯・電源トグルの受信解析および実機送信確認済み）
   - [ ] `ir_rx`（および必要に応じ `ir_tx`）のマルチフレーム連続送受信対応
   - [ ] `DAIKIN ARC478A114`（小型エアコン） / `DAIKIN ARC472A124`（大型エアコン）
5. [ ] 確定したコードを定数化（例: `components/light/light_codes.h` 等）し、`light_on()` / `light_off()` および各機器の送信 API を作る
6. [ ] `components/pir`: G35 の検知（ウォームアップ無視、エッジ検出、デバウンス）
7. [ ] 自動制御ロジック: 検知で `KRH-TG-9A` を点灯 → N 分無反応で消灯。手動操作後の無効期間、有効時間帯、センサー有効/無効
8. [ ] Wi-Fi STA 接続（`secrets.h`）+ HTTP サーバー（`esp_http_server`）で スマホ用 Web UI（各機器操作 / センサー有効 / 状態表示）
9. [ ] 設定値（消灯までの分数など）を NVS に保存
10. [ ] LCD に状態表示（任意。LCD は ILI9342C、SPI ピンに注意）
11. [ ] 時刻が必要なら SNTP（タイムゾーン Asia/Tokyo, JST-9）

## 7. 方針・注意

- 既存コンポーネントの API は極力変えない。変更する場合はヘッダーのコメントも更新する
- ハードウェアに関わる変更（ピン、駆動電流、電源）はユーザーに確認してから行う
- 秘密情報（Wi-Fi 認証情報など）をコミットしない
