# Beer-fw システム構成設計書

最終更新: 2026-10-05

## 概要

複数台の M5StickC Plus2（node）で計測したセンサー値を ESP-NOW で 1 台の gateway に集約し、PC 上の Godot Engine から入力として使えるようにする。特定のゲームに依存しない共通ファームウェアとし、ゲームごとの動作はゲーム専用モジュールとビルド環境で足す。

- **現状**: node（最大 8 台）→ gateway → USB シリアルの JSON 出力までを実装済み。汎用モジュールは加速度、振動（Vibration Hat）、電池残量監視。
- **ゲーム別**: ビールジョッキ（環境 `mug`）。飲酒検出モジュールを有効にし、ジョッキを傾けている間、node 単体で振動し続ける（ゴクゴクのパターンにも切り替えられる）。
- **本書のスコープ**: FW の構成、通信プロトコル、Godot 接続に向けた方針。
- **対象外**: Godot 側ゲームロジックの設計。
- ファイル構成の設計意図は [fw-structure-proposal.md](fw-structure-proposal.md) を参照。

## 全体構成

データは node → gateway → PC → Godot の一方向に流れる。

```mermaid
flowchart TB
    S["node（M5StickC Plus2 × 最大 8 台）<br/>有効なモジュールを周期ごとに計測<br/>全モジュールの値を 1 パケットにまとめて送信"]
    R["gateway（M5StickC シリーズ × 1 台）<br/>WiFi AP + ESP-NOW で受信、MAC で node を識別<br/>受信ごとに JSON を 1 行シリアル出力"]
    P["PC 側の受け口<br/>beer-rhythm: GDExtension でシリアルを直接読む<br/>接続確認（godot/）: ブリッジが UDP に中継する"]
    G["Godot Engine<br/>node ごとに 1 サンプルずつ受け取る<br/>ゲーム側ロジック（本書の対象外）"]

    S -- "ESP-NOW · ヘッダ + モジュール別レコード<br/>node 10 Hz、mug 1 Hz + 状態変化時" --> R
    R -- "USB シリアル 1500000 bps · 1 行 1 JSON" --> P
    P -- "GDExtension 直結、または UDP" --> G
```

PC 側の受け口は「Godot 連携方式」を参照。Godot からデバイスへの逆方向の通信は現状ない。

## ハードウェア・開発環境

node と gateway は同じソースツリーを使い、PlatformIO の環境で役割を切り替える。

| 項目 | 内容 |
| --- | --- |
| デバイス | node: M5StickC Plus2。gateway: M5StickC シリーズ（今の実機は ESP32-PICO-D4 の M5StickC / M5StickC Plus。Plus2 でも動作確認済み） |
| platform | espressif32@6.5.0 |
| board | m5stick-c |
| framework | arduino |
| ライブラリ | m5stack/M5Unified@0.1.12、m5stack/M5GFX@0.3.1 |
| CI | GitHub Actions（`.github/workflows/build.yml`）が PR ごとに全環境をビルドする |
| ビルド環境 | 下表 |
| シリアル | USB。gateway は 1500000 bps、node は 115200 bps（`COMM_SERIAL_BAUD`） |

### ビルド環境

| 区分 | 環境 | 内容 |
| --- | --- | --- |
| 汎用 | `node` | `-DROLE_NODE`。汎用モジュールのみ。100 ms ごとに送信 |
| 汎用 | `node_lowpower` | `node` の省電力版。送信時だけ無線を起動し、1 秒ごと＋状態変化時に送る |
| 汎用 | `gateway` | `-DROLE_GATEWAY`。ゲーム専用を含む全モジュールの JSON 変換を持つ |
| ゲーム別 | `mug` | ビールジョッキ。`node_lowpower` + 飲酒検出（`-DMODULE_DRINK_ENABLE=1`） |
| ゲーム別 | `mug_b` | `mug` と同じ。送り先だけ 2 組目の gateway にする（`-DCOMM_GATEWAY_MAC_HEX`） |

ゲーム専用モジュールは `config.h` で `MODULE_GAME_DEFAULT` を既定値にする。node では 0（無効）、gateway では 1（有効）になるため、gateway は 1 種類のビルドでどのゲームの node からも受けられる。

**新しいゲームを足す手順**

1. ゲーム専用の処理があれば、モジュールとして追加する（[fw-structure-proposal.md](fw-structure-proposal.md) の「新しいセンサーを追加する手順」）。`config.h` の既定値は `MODULE_GAME_DEFAULT` にする。
2. `platformio.ini` に `[env:<ゲーム名>]` を足し、`node` か `node_lowpower` を `extends` して、使うモジュールの `MODULE_*_ENABLE=1` を `build_flags` に足す。
3. 汎用モジュールが要らなければ、同じ `build_flags` で `MODULE_*_ENABLE=0` にする。

### ビルド・書き込み

```sh
pio run                                   # node と gateway を両方ビルド
pio run -e gateway -t upload              # gateway を書き込み
PLATFORMIO_BUILD_FLAGS="-DNODE_ID=2" pio run -e node -t upload   # node を ID 2 で書き込み
pio run -e mug -t upload                  # ゲーム別（ビールジョッキ）を書き込み
```

### ディレクトリ構成

```text
/
├── platformio.ini        # ビルド環境（汎用 node / node_lowpower / gateway、ゲーム別 mug）
├── doc/                  # 設計資料
└── src/
    ├── main.cpp          # setup() / loop()。起動順と呼び出しだけ
    ├── config.h          # コンパイル時設定・モジュール有効/無効
    ├── core/             # センサーに依存しない共通処理
    │   ├── system        # M5・シリアル初期化、毎ループの共通処理
    │   ├── scheduler     # モジュールの init / update を周期で呼ぶ
    │   ├── comm          # ESP-NOW 送受信、gateway の受信リングバッファ
    │   ├── protocol.h    # パケット形式・モジュール ID
    │   ├── power         # 電池残量
    │   ├── display       # LCD の共通レイアウト
    │   └── log.h         # "# " 始まりのログマクロ
    ├── modules/          # センサー・機能モジュール
    │   ├── module.h      # 共通インターフェース
    │   ├── registry.cpp  # 有効なモジュールの一覧
    │   ├── _template.cpp # 新規モジュールのひな形
    │   ├── accel.cpp     # 加速度
    │   ├── vibration.cpp/.h  # 振動（Vibration Hat U159）。操作 API をヘッダで公開
    │   ├── lowbat.cpp    # 電池残量監視。vibration を使う
    │   └── drink.cpp     # [ゲーム: mug] 飲酒検出。accel と vibration を使う
    └── app/
        ├── node.cpp      # 計測して送る
        └── gateway.cpp   # 受けて PC へ出す
```

## node 設計

node は有効なモジュールを各自の周期で計測し、`COMM_TX_PERIOD_MS`（既定 100 ms）ごとに全モジュールの最新値を 1 パケットにまとめて送る。

**初期化**

1. `system_init()`: M5、シリアル、LCD、電池残量を初期化する。
2. `comm_init()`: WiFi を STA モード・切断状態にし、ESP-NOW を初期化して `COMM_GATEWAY_MAC` をピア登録する。失敗したら赤画面を 10 秒出して再起動する。
3. 自機 MAC を 2 秒表示する。
4. `scheduler_init()`: 登録された全モジュールの `init()` を呼ぶ。失敗したモジュールだけ無効にして続行する。

**メインループ**

1. `system_update()`: ボタン状態と電池残量（5 秒ごと）を更新する。
2. `scheduler_run()`: 周期が来たモジュールの `update()` を呼ぶ。
3. 送信周期が来たら、各モジュールの `encode()` でパケットを組み立てて送る。低電力通信では、状態変化の送信が届かなければ 50 ms おきに最大 3 回送り直す（`COMM_EVENT_RETRY_*`）。
4. LCD は `DISPLAY_PERIOD_MS`（100 ms）ごとに更新する。各モジュールの `to_text()`、送信結果、電池残量を表示する。

## gateway 設計

gateway は最大 8 台の node を MAC で識別し、受信パケットごとに 1 行の JSON をシリアルへ出す。

**初期化**

1. WiFi を AP モードで起動する（SSID `ESPNOW-RX`、チャンネル `COMM_ESPNOW_CHANNEL` = 1、非公開）。目的は ESP-NOW の安定動作。
2. ESP-NOW を初期化し、受信コールバックを登録する。
3. AP MAC を 3 秒表示する。node の `COMM_GATEWAY_MAC` にはこの AP MAC を設定する。

**gateway 自身の加速度・角速度**（`GATEWAY_ACCEL_ENABLE`、既定 1）

- 初期化時に加速度モジュール（`module_find(MODULE_ID_ACCEL)`）の `init()` だけを呼ぶ（`scheduler` は回さない）。他のモジュール（振動・電池監視など）は gateway では動かさない。IMU が使えなければ警告を出して無効にする。
- 起動画面の後に IMU タスク（優先度 2。loop は 1）を起動する。タスクは `GATEWAY_ACCEL_PERIOD_MS`（既定 10 ms）ごとに `update()` → `encode()` と角速度（`M5.Imu.getGyroData()`）を読み、キュー（16 件）に積む。loop で読むと LCD の描き直し（約 25 ms）の間のサンプルが抜けるため。
- loop はキューを空になるまで取り出し、`to_json()` に `"gyro"` を足した `"node":0` の JSON 1 行ずつシリアルへ出す。node の行と同じモジュールの関数を使うので、`accel` の形式は node と一致する。
- node の受信処理を先に済ませてから出す。node が 1 台もいなくても出る。キューがあふれたら捨てて警告を出す（`seq` が飛ぶ）。
- `node_id` が 0 のパケットは gateway 自身の行と区別できないので、対応表に無ければ捨てる（警告は 5 秒に 1 回）。
- `GATEWAY_ACCEL_PERIOD_MS` が 10 未満ならコンパイルエラーにする。

**受信処理**

- 受信コールバックは `COMM_RX_QUEUE_LEN`（16）段のリングバッファにパケットを積むだけ。コールバックと loop の間は `portMUX` で排他する。満杯時は破棄して数え、loop 側で警告を出す。
- loop はバッファが空になるまで取り出し、ヘッダを検証して node 表に記録し、JSON を出力する。
- JSON の `node` は、MAC が `GATEWAY_NODE_TABLE`（`config.h`）にあればその番号、なければパケットの `node_id`。表は node を初めて受信したときに 1 回だけ引く。表にない node はログに追加用の 1 行を出す。
- 長さや版数が合わないパケットは捨てて、送信元の MAC を警告に出す（5 秒に 1 回まで）。
- 違う node が同じ番号になったら、両方の MAC を警告に出す。
- `seq` の飛びから欠落数（`lost`）を数える。1000 以上の飛びは node の再起動とみなして数えない。
- LCD の通常画面は、gateway 自身の加速度、node ごとの飲酒判定（drink の `to_text()` を番号順に最大 5 行。3 秒届かなければ `no data`）、AP MAC。最短 100 ms 間隔で描き直す。受信数・欠落数は画面に出さない（JSON には出す）。
- ボタン B で AP MAC の大きな表示（AP MAC・チャンネル）と切り替える。node 側もボタン B で自機 MAC・`NODE_ID`・送信先 gateway MAC を表示する。

## 振動モジュール（Vibration Hat）

M5StickC Vibration Hat（M5Stack U159、[製品ページ](https://www.switch-science.com/products/8867)）を node に取り付けて使う。

| 項目 | 内容 |
| --- | --- |
| 制御ピン | G26（Hat ヘッダ） |
| 駆動方式 | LEDC PWM、チャンネル 1、10 kHz、8 bit（チャンネル 7 は LCD バックライトが使用） |
| モーター | 定格 3.0 V、85 mA、12,000 rpm |
| 操作 API | `vibration_start(強さ 0〜100 %, 時間 ms)`（時間 0 は停止まで継続）、`vibration_stop()`、`vibration_is_active()` |
| 動作確認 | `PLATFORMIO_BUILD_FLAGS="-DVIBRATION_BOOT_TEST_MS=500" pio run -e node -t upload` で起動時に 0.5 秒振動 |

`MODULE_VIBRATION_ENABLE` が 0 のとき、API は何もしない関数になる。呼び出し側に `#if` は不要。

## 省電力

電池で動かす node（環境 `node_lowpower` と、それを継承する `mug` などのゲーム別環境）のため、次の対策を入れている。

| 対策 | 内容 | 設定 |
| --- | --- | --- |
| 送信時だけ無線を起動 | `node_lowpower` 系の環境では送信のたびに WiFi / ESP-NOW を起動し、送信完了（最大 30 ms 待ち）で止める。送るのは 1 秒ごとと、モジュールの状態変化時（`Module.take_event()`）。node 側は受信できない | `COMM_LOW_POWER=1`、`COMM_TX_PERIOD_MS=1000`（platformio.ini の `node_lowpower`）。通信自体を止めるなら `COMM_ENABLE=0` |
| 画面の自動消灯 | 操作がなければ 10 秒でパネルをスリープし、バックライトを消す。ボタン A / B で点灯 | `DISPLAY_AUTO_OFF_MS`、`DISPLAY_BRIGHTNESS`（64） |
| CPU クロック | 240 MHz → 80 MHz | `POWER_CPU_FREQ_MHZ` |
| 自動電源オフ | 加速度が 0.15 g 以上変わらず、ボタン操作もないまま 20 分たったら電源を切る（`mug` 系のみ）。USB 給電中は切れないので deep sleep になる | `POWER_AUTO_OFF_MS`（platformio.ini の `mug`）、`POWER_AUTO_OFF_MOVE_G` |
| 待ち時間の light sleep | 次のモジュール処理（最短 20 ms 後）まで light sleep。無線停止中・画面オフ・振動なしのときだけ | `POWER_LIGHT_SLEEP_ENABLE` |
| 未使用デバイス | 内蔵ブザーとマイクを初期化しない | `system_init()` |

振動中は light sleep しない（PWM が止まるため）。モジュールは `Module.busy()` で light sleep を止められる。

無線を起動したままの `node` 環境（100 ms ごと送信）では light sleep しない（`delay()` で CPU はアイドル）。この SDK では接続なし時の WiFi 省電力（`CONFIG_ESP_WIFI_STA_DISCONNECTED_PM_ENABLE`）が無効のため、待受中の省電力は使えない。

## 電池残量の監視

| 残量 | 動作 | 解除 |
| --- | --- | --- |
| 20 % 以下 | 「残量低下」フラグ（`"low":1`）を立て、すぐ gateway へ送る。node の画面に `LOW BAT` | 25 % 以上に戻ったとき |
| 5 % 以下 | 電源が落ちるまで 100 % で振動し続ける（他モジュールの振動より優先）。`"alarm":1` もすぐ送る | 10 % 以上に戻ったとき |

残量は電池電圧から求める。振動中は電圧が下がって低く出るため、直近 30 秒（5 秒 × 6 回）の最大値を使う（`POWER_LEVEL_WINDOW`）。

設定は `config.h` の `LOWBAT_LOW_PERCENT`、`LOWBAT_ALARM_PERCENT`、`LOWBAT_HYSTERESIS`。gateway 側（PC・Godot）は `battery.low` を見れば交換・充電の合図にできる。

## ゲーム: 飲酒検出（ビールジョッキ）

環境 `mug` で有効になるゲーム専用モジュール。M5Stick をジョッキに入れ、飲む動作（持ち上げて手前に傾ける）の間、振動させる（既定は連続振動。ゴクゴクと飲んでいるようなパターンにも切り替えられる）。node 単体で完結し、gateway や PC は不要。

```mermaid
stateDiagram-v2
    [*] --> 停止中: 起動
    停止中 --> 基準取得: ボタン A
    基準取得 --> 待機: 静止した 0.5 秒が取れた
    基準取得 --> 停止中: 10 秒たっても静止しない
    待機 --> 傾き中: 傾き ≥ 感度の角度（既定 20°）
    傾き中 --> 待機: 傾き < 15°
    傾き中 --> 飲んでいる: 0.02 秒継続
    飲んでいる --> 待機: 傾き < 15°（振動停止）
    飲んでいる --> 戻し中: 一番深い傾きから 25° 戻った（振動停止）
    戻し中 --> 傾き中: そこから 15° 傾け直した
    戻し中 --> 待機: 傾き < 15°
```

停止中以外では、ボタン A の短押しで基準取得へ、1 秒以上の長押しで停止中へ移る（図では省略）。

| 項目 | 内容 |
| --- | --- |
| 直立の基準 | ボタン A を離して 0.3 秒後からの、静止した 0.5 秒の重力方向。動いていれば測り直す。取れたら短く、10 秒で取れなければ長く振動し、前の基準に戻る（なければ停止中へ）。傾けたまま静止していると区別できないので、ジョッキを机に置いて行う |
| 画面が消えているとき | 検出中のボタン A の短押しは、画面を点けるだけ（手に持ったまま基準を取り直さないため） |
| 傾き | 基準とのなす角（方向は問わない）。M5Stick の入れ向きに依存しない |
| 感度 | 飲み始めの角度を 10 / 15 / 20 / 30 / 40° から選ぶ。ボタン B の 1 秒長押しで切り替え、本体（NVS）に保存する。飲み終わりはその 75 %（図の 15° は既定の 20° のとき） |
| 戻しの判定 | 元の位置まで戻さなくても次の一口に移れるように、一番深い傾きからの戻りでも終わらせる。傾けた勢いの行き過ぎで終わらないよう、一番深い傾きは滑らかにした値で測り、10°/s で下げる |
| 「持ち上げ」の扱い | 加速度だけでは高さを測れないため判定しない。満たしたジョッキを机に置いたまま 20° 傾けることはないので、傾きで代用する |
| 振動 | 既定は飲んでいる間ずっと振動する。立ち上がりの 0.15 秒は 100 %、その後は電池のため 60 %（`DRINK_VIB_CONTINUOUS=1`、強さは `DRINK_CONTINUOUS_STRENGTH`）。5 秒（`DRINK_VIB_MAX_MS`）続いたら振動だけ止め、`active` は保つ。`DRINK_VIB_CONTINUOUS=0` で下のゴクッのパターンを繰り返す |
| ゴクッ 1 回 | 100 % 160 ms → 休 40 ms → 100 % 120 ms（パターン時） |
| ゴクッの間隔 | 飲み始めの角度（既定 20°）で 650 ms、90° で 350 ms。深く傾けるほど速くなる。連続振動でも `gulps` はこの間隔で数える |
| 設定 | `config.h` の `DRINK_*`。`MODULE_DRINK_ENABLE`（既定は node で 0、`mug` で 1）には accel と vibration が必要（不足はビルドエラー） |

## 通信プロトコル

無線区間は「ヘッダ + モジュール別レコード」のバイナリ、PC 区間は 1 行 1 JSON のテキストである。定義は `src/core/protocol.h`。

**ESP-NOW パケット（node → gateway、最大 250 バイト）**

| 部分 | フィールド | 型 | 意味 |
| --- | --- | --- | --- |
| ヘッダ（9 バイト） | `version` | uint8 | プロトコル版数（現在 1）。不一致のパケットは gateway が破棄 |
| | `node_id` | uint8 | `NODE_ID`（1〜255） |
| | `seq` | uint16 | 送信ごとに +1 |
| | `time_ms` | uint32 | node の `millis()` |
| | `record_count` | uint8 | 後続レコード数 |
| レコード（繰り返し） | `module_id` | uint8 | `MODULE_ID_*` |
| | `length` | uint8 | 直後のデータ長 |
| | データ | — | 形式は各モジュールが決める |

gateway は知らない `module_id` のレコードを `length` で読み飛ばす。

**モジュール ID**

| ID | モジュール | データ |
| --- | --- | --- |
| 0x01 | accel | float x, y, z（12 バイト） |
| 0x02 | vibration | uint8 現在の振動の強さ 0〜100 %（1 バイト） |
| 0x03 | drink（ゲーム: mug） | uint8 フラグ（bit0 飲んでいる、bit1 検出中）、uint8 傾き [deg]、uint16 累計ゴクッ回数（4 バイト） |
| 0x04 | lowbat | int8 電池残量 [%]、uint8 フラグ（bit0 残量低下 ≤20 %、bit1 電池切れ警報 ≤5 %）（2 バイト） |

**シリアル出力（gateway → PC、1500000 bps）**

```json
{"node":1,"mac":"AA:BB:CC:DD:EE:FF","seq":42,"t":12345,"rx":43,"lost":0,"accel":{"x":0.1234,"y":-0.4567,"z":0.9789},"vibration":0,"drink":{"armed":1,"active":0,"tilt":3,"gulps":0},"battery":{"level":80,"low":0,"alarm":0}}
```

| フィールド | 意味 |
| --- | --- |
| `node` | node の番号。`GATEWAY_NODE_TABLE` にあればその番号、なければ `NODE_ID`。Godot 側のプレイヤー識別に使える。0 は gateway 自身の行 |
| `mac` | node の MAC（`node` = 0 の行は gateway の AP MAC） |
| `seq` / `t` | パケットのシーケンス番号と node 側の時刻 [ms] |
| `rx` / `lost` | その node からの累計受信数と推定欠落数（`node` = 0 の行には出ない） |
| モジュールのキー | 各モジュールの `to_json()` が出す要素（`accel` など） |

gateway 自身の加速度・角速度の行（`GATEWAY_ACCEL_PERIOD_MS` ごと）。`gyro` は [deg/s]:

```json
{"node":0,"mac":"00:4B:12:A2:4C:5D","seq":7,"t":12345,"accel":{"x":0.0012,"y":-0.0034,"z":1.0011},"gyro":{"x":-0.37,"y":0.06,"z":-0.12}}
```

ログ行はすべて `# ` で始まる。PC 側は `{` で始まる行だけを JSON として読めばよい。

## Godot 連携方式

推奨は「USB シリアルを維持し、PC 側で受ける」方式。無線構成を変えずに済む。ただし Godot 4 には標準のシリアル API がないため、受け口を別に用意する必要がある。

| 方式 | Godot 側の受け口 | gateway FW の変更 | 主な制約 |
| --- | --- | --- | --- |
| USB シリアル + GDExtension | シリアル用 GDExtension を導入 | 不要 | 拡張の導入と OS ごとのビルドが必要 |
| USB シリアル + PC ブリッジ | `PacketPeerUDP`（ブリッジがシリアルを UDP に中継） | 不要 | ブリッジ（Python 等）を別プロセスで動かす |
| WiFi UDP | `PacketPeerUDP` で直接受信 | WiFi 接続と UDP 送信を追加 | ESP-NOW と WiFi を同一チャンネルに揃える必要があり、node 側も影響を受ける |
| WiFi WebSocket | `WebSocketPeer` | WebSocket サーバーを追加 | UDP と同じチャンネル制約に加え、通信のオーバーヘッドが大きい |

どの方式でも、Godot 側は「1 メッセージ = 1 パケット分の JSON」を `node` ごとに受け取る形に揃える。

beer-rhythm は「USB シリアル + GDExtension」（gdext-serial、macOS の Apple シリコン用）を使う。接続確認用には「USB シリアル + PC ブリッジ」を使う（`tools/`・`godot/`）。手順は [godot-connection-test.md](godot-connection-test.md)。

## 現状の課題

| 課題 | 場所 | 影響 | 方針 |
| --- | --- | --- | --- |
| 送信周期 100 ms（10 Hz） | `config.h` `COMM_TX_PERIOD_MS`、`ACCEL_PERIOD_MS` | ゲーム入力としては遅延が大きい | 必要なレートが決まったら設定値を下げる |
| gateway MAC がハードコード | `config.h` `COMM_GATEWAY_MAC` | gateway を交換すると全 node の書き込み直しが必要（`build_flags` の `COMM_GATEWAY_MAC_HEX` で変えられる） | ブロードキャスト送信、またはペアリング手順を検討する |
| シリアルの帯域・ボーレート | gateway シリアル | 1500000 bps ≒ 150 kB/s。gateway 自身の行 約 142 バイト × 100 Hz ≒ 14 kB/s、`node` 環境の node 約 180 バイト × 10 Hz × 8 台 ≒ 14.4 kB/s で合計約 19 %。460800・921600 は macOS 標準ドライバ（FTDI / CH9102）で化けたため使わない。Windows では未確認 | ボーレートを変えるときは、使う PC・USB チップで実機確認する |
| LCD を毎回全面再描画 | `core/display` | ちらつき | 必要なら差分描画にする |

解決済み（2026-10-04 の構成変更で対応）: 受信キュー 1 件による欠落、ログと JSON の混在、ペイロードに版数・シーケンス番号がない、Sender / Receiver で構造体を二重管理。

## 未決事項

- [ ] ゲームで必要な送信レートと許容できる遅延
- [ ] 同時に使う node の台数（現状の上限は 8 台）
- [ ] 加速度以外に送るデータはあるか（ボタンなど。gateway のジャイロ・node の電池残量は対応済み）
- [ ] 飲酒検出のしきい値・振動パターンの実機調整（ジョッキの重さ、M5Stick の固定方法で変わる）
- [ ] Godot からデバイスへの逆方向通信（振動以外に LCD 表示など）は必要か
