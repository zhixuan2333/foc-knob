# foc-knob

ブラシレスモーターで手触りを作る、[SmartKnob](https://github.com/scottbez1/smartknob) 風のダイヤル。クリック、端の壁、バネ戻りをソフトで作り、同じモーターから音も鳴らす。

![完成図](cad/full_assembly.png)

- 軸の角度を 1 秒に 2000 回読み、力を決める
- 感触の切り替え、音楽の再生、Mac の音量やスクロールの操作は、ブラウザの画面から行う
- 頭は付け替え式: ノブ、猫、ルーレット

| 知りたいこと | 読むもの |
|---|---|
| 部品の印刷、ねじ、組み立て | [cad/README.md](cad/README.md) |
| 部品の仕様、測定値、センサーの癖 | [docs/HARDWARE.md](docs/HARDWARE.md) |
| 画面とボードの通信 | [docs/PROTOCOL.md](docs/PROTOCOL.md) |
| データシートの入手先 | [docs/README.md](docs/README.md) |
| 開発の状況、まだ確かめていないこと | [HANDOFF.md](HANDOFF.md) |

## 必要なもの

| 部品 | 使うもの |
|---|---|
| ボード | NUCLEO-F302R8 + X-NUCLEO-IHM07M1 |
| モーター | MiToot 2804 100T (100KV) |
| 角度センサー | MT6701 モジュール (I2C) と付属の磁石 φ4 × 2mm |
| 電源 | 12V アダプタ |
| 印刷する部品とねじ | [cad/README.md](cad/README.md) |

**モーターは MiToot 2804 専用。** 電圧の上限をこのモーターに合わせてある。キットの BR2804 は抵抗が小さく、このままつなぐと電流が流れすぎる。

## 配線

電源を全部抜いてから行う。

**センサー → Nucleo の CN10** (右端の 2 列ピン。USB 側を上にして、左の列の上から 2〜5 番目)

| MT6701 の J1 | CN10 | 左の列の上から |
|---|---|---|
| 4 SCL | 3 (PB8) | 2 番目 |
| 5 SDA | 5 (PB9) | 3 番目 |
| 1 VDD (四角いパッド) | 7 (AVDD、3.3V) | 4 番目 |
| 2 GND | 9 (GND) | 5 番目 |
| 3 OUT | つながない | |

- 右隣の CN10-8 は 5V。間違えない
- J1 の並びは同じ形のモジュールの印字による。手元の基板の裏の印字と合うか、通電前に確かめる
- センサーの線は、モーターの線や J1 / J2 (IHM07M1) から離す

**IHM07M1 の端子台**

| 端子 | つなぐもの |
|---|---|
| J2 (3 極) | モーターの 3 本。順番は自由 |
| J1 (2 極) | 12V アダプタ。`+VIN` に +、`GND` に - |

**ジャンパ**

| 使い方 | Nucleo の JP5 | IHM07M1 の J9 |
|---|---|---|
| USB と 12V の両方をつなぐ (ふつうはこれ) | U5V 側 (1-2) | 付けたまま |
| 12V だけで動かす | E5V 側 (2-3) | 付けたまま |

- J9 は 12V を Nucleo にも流す。Nucleo が受けられるのは 12V までなので、それより高い電源を使うなら J9 を外す
- E5V 側で USB もつなぐときは、12V を先に入れる

## 動かす

### 1. ファームを書き込む

    zephyr/build.sh flash

Zephyr 4.5.1 (`~/zephyrproject`)、Zephyr SDK 1.0.1 (`~/zephyr-sdk-1.0.1`)、OpenOCD がいる。場所が違うときは `ZEPHYR_WORKSPACE` と `ZEPHYR_SDK_INSTALL_DIR` で指定する。

### 2. 画面を開く

`dial-ui/start.command` をダブルクリックし、「Connect knob」で ST-Link のポートを選ぶ。ブラウザは Dia、Chrome、Edge のどれか。

- 初回は画面のビルドが走る。Node.js、yarn、Python 3 がいる。Mac の音を出すには `swiftc` (Xcode Command Line Tools) もいる
- 画面のコードを変えたら、`dial-ui` で `npm run build`

### 3. 校正する (初回だけ)

画面の Device タブでモーターを校正する。モーターが約 9 秒、勝手に 1 往復するので触らない。結果はボードに残り、ファームを書き直しても消えない。

**磁石を挿し直したとき、J2 の線を触ったときは、必ずやり直す。** 線の順番が変わると、モーターが逆に回り続けることがある。

校正が済んでいれば、12V を入れるだけでモーターが効き始める。画面をつないでいなくても同じ。

## 画面でできること

[Detent Dial](https://github.com/baku89/detent-dial) の画面をこのダイヤルで動くようにし、「foc-knob」タブを足した。Feel タブで感触を選ぶ。ダイヤルを押す操作は、ボードの青いボタンで行う。

| 「foc-knob」タブの項目 | できること |
|---|---|
| 音量と回転 | 音量 0〜200%。音を鳴らしながら 5〜120 rpm で回す |
| モーターで鳴らす | 用意した曲、音楽や MIDI のファイル、鍵盤 |
| Mac の音を出す | Mac の音をモーターから鳴らす |
| スクラッチ | 曲をレコードのようにこする。音は Mac から出る |
| Mac を動かす | 音量、Apple Music、スクロール |
| 時計とタイマー | 秒針、分針、手で巻くタイマー |
| 画面から動かす・記録 | 画面から回す、手の動きを記録して再生する |
| 金庫破り | ゲーム |
| 音の校正と見え方 | マイクで音のでこぼこを直す。スペクトログラム |

- **「爆速で回す」は 1000 rpm で回る。** 針や飾りを外し、手、髪、線を近づけない
- スクロールには「アクセシビリティ」、Mac の音には録音の許可がいる。`start.command` を動かすアプリ (ふつうはターミナル) に許可を出す
- 音は 250Hz〜9kHz が聞こえ、低音はほとんど出ない。置き方を変えたら「音を校正する」をやり直す
- 画面を閉じると音は止まる
- 感触はボードに保存できない。LED、傾き、押す強さもない

## 困ったとき

| 症状 | すること |
|---|---|
| 「センサー反応なし」と出る | センサー基板の J1 の線、特に SDA を確かめる。ここは抜けやすい (実機ではホットボンドで固定した)。戻ったら「モーターを入れる」を押す |
| 勝手に回る、逆に回る | 校正をやり直す |
| 5 分たつとモーターが切れる | 正常。ダイヤルを少し回すと戻る |
| ほかの理由でモーターが切れた | Log タブで理由を見る。直したら、画面を操作するか青いボタンを押す |

次のときはモーターの出力を自動で切る。

- 電源が 8〜14V の外
- ドライバが約 70℃ を超えた、またはドライバの異常検知 (DIAG) が出た
- 角度が 10ms 読めない
- 同じ向きに休みなく 4 回転した (回り続ける感触のときは除く)、または速すぎる
- 5 分間操作がない
- ファームが固まった (ウォッチドッグが再起動する)

## フォルダ

| 場所 | 中身 |
|---|---|
| `zephyr/` | ファーム |
| `third_party/detent-dial/` | 感触のエンジンと通信 (Detent Dial) |
| `dial-ui/` | 画面と、Mac を動かすサーバー。足した部分は `src/ours/` と `mac/` |
| `cad/` | 3D モデル、図面、印刷用のファイル |
| `test/` | ボードなしで動くファームの試験。動かし方は各ファイルの先頭 |
| `experiments/scope/` | オシロスコープなどでの測定 |

画面の試験は `cd dial-ui && npm test`。

## Special Thanks

- [SmartKnob](https://github.com/scottbez1/smartknob)
- [Detent Dial](https://github.com/baku89/detent-dial)
- [Tweeq](https://github.com/baku89/tweeq)
- [Maxwell the cat (Dingus)](https://sketchfab.com/3d-models/none-2ca7f3c1957847d6a145fc35de9046b0)

## ライセンス

[MIT](LICENSE)。次のものは元のライセンスのまま。

- `dial-ui/` と `third_party/detent-dial/`: 橋本麦さんの Detent Dial (MIT、それぞれの `LICENSE`)。SmartKnob (Copyright 2022 Scott Bezek、Apache 2.0 / CC BY 4.0) を元に変更したもの。足した部分も MIT
- `cad/fonts/`: Yusei Magic (SIL OFL 1.1)
- `cad/ref/` の画像と、それを見て作った猫の形: [Maxwell the cat (Dingus)](https://sketchfab.com/3d-models/none-2ca7f3c1957847d6a145fc35de9046b0)、alwayshasbean、[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)
