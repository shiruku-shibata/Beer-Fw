# MAC アドレスと機器の入れ替え手順

M5StickC を交換・追加するときに、どこを書き換えて何を書き込み直せばよいかをまとめる。プログラムを読まなくても作業できるように書いている。

## 結論

- **MAC アドレスは 1 台ごとに違う。** 機種で決まる値ではない。同じ機種でも、本体を替えれば MAC は変わる。
- MAC は本体のチップに焼き込まれている。再起動しても、ファームを書き直しても変わらない。
- このシステムが MAC を使う場所は 2 つある。

| 使う場所 | 書く値 | 書き換えるもの | 書き込み直すもの |
| --- | --- | --- | --- |
| node が送り先を決める | gateway の **AP MAC** | `src/config.h` の `COMM_GATEWAY_MAC` | **node 全台** |
| gateway が node に番号を付ける | node の **STA MAC**（`My MAC`） | `src/config.h` の `GATEWAY_NODE_TABLE` | **gateway 1 台** |

つまり、**gateway を替えると node 全台の書き込み直しが必要**になる。node を替えるときは gateway を 1 台書き込み直すだけで済む（やらなくても動く）。

## 全体の仕組み

```mermaid
flowchart LR
    subgraph N["node（ジョッキ側・電池）"]
        N1["自分の MAC<br/>= STA MAC<br/>例 64:B7:08:85:64:54"]
        N2["送り先<br/>COMM_GATEWAY_MAC<br/>例 00:4B:12:A2:4C:5D"]
    end
    subgraph G["gateway（PC に USB 接続）"]
        G1["自分の MAC<br/>= AP MAC<br/>例 00:4B:12:A2:4C:5D"]
        G2["node の対応表<br/>GATEWAY_NODE_TABLE<br/>64:B7:08:85:64:54 → 1"]
    end
    PC["PC / Godot<br/>JSON の node 番号で区別"]

    N2 -- "ESP-NOW（宛先 = この MAC）" --> G1
    N1 -. "送信元として届く" .-> G2
    G2 -- "node 番号 1 の JSON 1 行" --> PC
```

- node は **宛先を指定して** gateway に送る（ESP-NOW のユニキャスト送信）。宛先の MAC が違うと、gateway には一切届かない。
- gateway は **どの node からでも受け取る**。届いたデータの送信元 MAC を対応表で引き、JSON の `"node"` 番号を決める。
- ゲーム（Godot）は `"node"` 番号しか見ない。MAC が変わってもこの番号が同じなら、ゲーム側の変更は要らない。

### 1 つの M5Stick に MAC が 2 つある

ESP32 は用途ごとに MAC を持っていて、このシステムではそのうち 2 つを使う。

| 名前 | 使う機器 | 値の関係 | どこで見るか |
| --- | --- | --- | --- |
| STA MAC | node | 本体の基本の MAC | node の B ボタン「My MAC」、起動時に 2 秒表示 |
| AP MAC | gateway | 多くの場合、STA MAC の末尾を +1 した値 | gateway の B ボタン、起動時に 3 秒表示、通常画面の下 |

例: いまの gateway は STA MAC が `00:4B:12:A2:4C:5C`、AP MAC が `00:4B:12:A2:4C:5D`。
**node の `COMM_GATEWAY_MAC` に書くのは AP MAC の方**。STA MAC を書くと届かない。+1 で計算せず、必ず画面に出た AP MAC をそのまま写すこと。

## データが届くまでの流れ

```mermaid
flowchart TD
    A["node 起動"] --> B["自分の STA MAC を 2 秒表示"]
    B --> C["COMM_GATEWAY_MAC を送り先に登録"]
    C --> D["データを送信（1 秒ごと・状態が変わった瞬間）"]
    D --> E{"宛先 MAC の gateway が<br/>同じチャンネルで動いている？"}
    E -- いいえ --> F["届かない<br/>node 画面に赤字 Send:FAIL"]
    E -- はい --> G["gateway が受信<br/>node 画面は緑字 Send: OK"]
    G --> H{"送信元 MAC が<br/>GATEWAY_NODE_TABLE にある？"}
    H -- ある --> I["表の番号を node 番号にする"]
    H -- ない --> J["node に書き込んだ NODE_ID を使う<br/>ログに表へ足す 1 行が出る"]
    I --> K["JSON を 1 行シリアル出力 → PC / Godot"]
    J --> K
```

対応表を引くのは、gateway がその node から初めて受信したときの 1 回だけ。表を書き換えたら gateway を書き込み直す（再起動する）こと。

## 何を変えればよいか（判断フロー）

```mermaid
flowchart TD
    S["何をする？"] --> Q1{"gateway を<br/>別の本体に替える？"}
    Q1 -- はい --> W1["手順 A<br/>新 gateway の AP MAC を調べ、<br/>COMM_GATEWAY_MAC を書き換えて<br/>node を全台書き込み直す"]
    Q1 -- いいえ --> Q2{"node を<br/>替える・増やす？"}
    Q2 -- はい --> W2["手順 B<br/>node に同じファームを書き込み、<br/>番号を固定したいなら<br/>GATEWAY_NODE_TABLE に足して gateway を書き込み直す"]
    Q2 -- いいえ --> Q3{"PC を替える？"}
    Q3 -- はい --> W3["MAC の作業は不要<br/>（beer-rhythm がシリアルを直接読めるのは<br/>Apple シリコンの Mac だけ）"]
```

## 手順

作業の前に、PlatformIO が使える状態にしておく（[README](../README.md) の「ビルド・書き込み」）。ポートは `ls /dev/cu.usbserial*` で確認できる。USB は書き込む 1 台だけを刺すと、取り違えずに済む。

### gateway が 2 組あるとき

`COMM_GATEWAY_MAC` は書き換えない（もう 1 組がつながらなくなる）。組に合わせて環境を選ぶ。

| 組 | gateway の AP MAC | ジョッキに書き込む環境 |
| --- | --- | --- |
| 1 組目 | `00:4B:12:A2:4C:5D` | `mug` |
| 2 組目 | `00:4B:12:A0:9A:5D` | `mug_b` |

書き込んだら、node の B ボタンの `To GW:` が組の AP MAC になっていることを確かめる。2 組目の gateway を替えたときは、`platformio.ini` の `mug_b` の `COMM_GATEWAY_MAC_HEX` を書き換える。

### 会場で gateway が壊れたとき（応急）

予備の本体に、壊れた gateway の AP MAC を名乗らせる。**node は書き込み直さなくてよい。**

1. 壊れた gateway の電源を切る。**同じ MAC の gateway を 2 台同時に動かさない**（データがどちらに届くか分からなくなる）。
2. 予備の本体に、壊れた gateway の AP MAC を付けて書き込む。`:` を取って `0x` を付ける。

   ```sh
   # 壊れた gateway の AP MAC が 00:4B:12:A2:4C:5D のとき
   PLATFORMIO_BUILD_FLAGS="-DGATEWAY_AP_MAC_HEX=0x004B12A24C5D" pio run -e gateway -t upload
   ```

3. 起動画面の AP MAC が、指定した値になっていることを確かめる。

元に戻すときは、指定なしで gateway を書き込み直す。書き込み済みの node が画面に出す `To GW:` を見れば、壊れて起動しない gateway の MAC も分かる。

### 手順 A: gateway を別の本体に替える

1. 新しい本体に gateway を書き込む。

   ```sh
   pio run -e gateway -t upload
   ```

2. 起動時の画面か B ボタンで **AP MAC** を読む。シリアルでも見られる（`pio device monitor -e gateway` で `AP  MAC: ... <- set this to COMM_GATEWAY_MAC` の行）。
3. `src/config.h` の `COMM_GATEWAY_MAC` を、その AP MAC に書き換える。1 バイトずつ `0x` を付けて並べる。

   ```c
   // AP MAC が 00:4B:12:A2:4C:5D なら
   #define COMM_GATEWAY_MAC        {0x00, 0x4B, 0x12, 0xA2, 0x4C, 0x5D}
   ```

4. node を **全台** 書き込み直す。ジョッキ用は `mug` 環境を使う。

   ```sh
   pio run -e mug -t upload --upload-port /dev/cu.usbserial-XXXX
   ```

5. node の通常画面が緑の `Send: OK` になること、B ボタンの `To GW:` が新しい AP MAC になっていることを確認する。画面は 10 秒で消えるので、消えていたら B ボタンで点ける（もう一度押すと通常画面に戻る）。

`GATEWAY_NODE_TABLE`（node の対応表）は gateway のファームに入っているので、手順 1 の書き込みでそのまま引き継がれる。表を変える必要はない。

### 手順 B: node を替える・増やす

1. 新しい本体に、他の node と同じファームを書き込む（ジョッキ用は `mug`）。
2. これだけで gateway に届く。ただし JSON の `"node"` 番号は書き込み時の `NODE_ID`（既定は 1）になる。**2 台とも 1 になってゲームで区別できない**ことがあるので、複数台使うときは次の 3〜5 で番号を固定する。
3. node の起動画面か B ボタンで `My MAC` を読む。gateway のシリアルにも `New node #2: AA:BB:CC:DD:EE:FF not in GATEWAY_NODE_TABLE, using NODE_ID 1. Add: {"AA:BB:CC:DD:EE:FF", 1},` と出る。
4. `src/config.h` の `GATEWAY_NODE_TABLE` に 1 行足す。番号は 1〜255 で重ならないようにする。交換した古い本体の行は消す。

   ```c
   #define GATEWAY_NODE_TABLE \
       {"64:B7:08:85:64:54", 1},   /* node（2026-10-18 登録） */ \
       {"AA:BB:CC:DD:EE:FF", 2},   /* 2 台目（2026-12-05 登録） */
   ```

   各行の末尾（最後の行以外）に `\` が必要。コメントは `/* */` で書く（`//` は使えない）。

5. gateway を書き込み直す。

   ```sh
   pio run -e gateway -t upload --upload-port /dev/cu.usbserial-XXXX
   ```

6. gateway のシリアルに `New node #1: AA:BB:CC:DD:EE:FF -> node 2 (table)` と出れば完了。

ゲームのプレイヤーとして使う node の番号は、ゲーム側（beer-rhythm の `SensorInputBridge` の `player_node_id`、既定 1）で決まっている。交換した node をそのままプレイヤーとして使うなら、表で古い本体と同じ番号を付ける。

### 番号の付け方（`NODE_ID` と対応表の使い分け）

| やり方 | 番号を決める場所 | 向いている場面 |
| --- | --- | --- |
| 対応表（おすすめ） | gateway の `GATEWAY_NODE_TABLE` | node は全台同じファームでよい。番号の一覧が 1 か所にまとまる |
| `NODE_ID` | node ごとの書き込み時に指定 | gateway を書き込み直せないとき |

`NODE_ID` で分ける場合の書き込み方:

```sh
PLATFORMIO_BUILD_FLAGS="-DNODE_ID=2" pio run -e mug -t upload
```

対応表に載っている node は、`NODE_ID` に関係なく表の番号になる。

## 困ったとき

| 症状 | よくある原因 | 確認・対処 |
| --- | --- | --- |
| node の画面が赤字 `Send:FAIL` | `COMM_GATEWAY_MAC` が今の gateway の AP MAC と違う | node の B ボタン `To GW:` と、gateway の B ボタンの AP MAC を見比べる。違えば手順 A |
| 同上 | gateway の STA MAC を書いた | gateway の画面の AP MAC を書き直す |
| 同上 | gateway の電源が入っていない、遠い | gateway の画面が動いているか確認し、近づける |
| ゲームで 2 台が同じ番号になる | 両方とも対応表になく、`NODE_ID` が同じ | 手順 B の 3〜5 |
| gateway の画面に node が出ない・`no data`（赤） | 3 秒以上届いていない | まず node 側の `Send:` を見る |
| 9 台目の node が無視される | gateway が扱えるのは最大 8 台（`GATEWAY_MAX_NODES`） | 使わない node の電源を切って **gateway を再起動する**（gateway は起動後に届いた台数を数え、減らさない）。9 台以上使うなら `config.h` の値を増やす |
| 起動時に `GATEWAY_NODE_TABLE: duplicate ...` | 表に同じ MAC か同じ番号が 2 回ある | 表を直して gateway を書き込み直す |

## 変更する場所の一覧

すべて `src/config.h` にある。

| 設定 | 意味 | 変えたら書き込むもの |
| --- | --- | --- |
| `COMM_GATEWAY_MAC` | node の送り先（gateway の AP MAC） | node 全台 |
| `GATEWAY_NODE_TABLE` | node の MAC と番号の対応 | gateway |
| `NODE_ID` | 対応表にない node の番号（既定 1） | その node |
| `COMM_ESPNOW_CHANNEL` | 無線のチャンネル（既定 1）。node と gateway で同じ値が必要 | node 全台と gateway |
| `GATEWAY_MAX_NODES` | gateway が起動してから受け付ける node の数（既定 8） | gateway |

コードで MAC を扱っているのは `src/core/comm.cpp`（送受信）と `src/app/gateway.cpp`（対応表を引く処理）。上の手順の範囲なら、これらのファイルを触る必要はない。
