# ボードと画面の取り決め

USB シリアル 921600bps。形式は Detent Dial と同じ (`third_party/detent-dial/dd_protocol.h`)。次の 2 つを足した (`zephyr/src/link.h`)。数はどれもリトルエンディアン。

| 種類 | 向き | 中身 |
|---|---|---|
| `0x60` SOUND | Mac → ボード | 16 ビット符号付きの波形、毎秒 20000 個。空なら停止 |
| `0x61` SOUND_STATE | ボード → Mac | 音が出ている間。u16 で、待っている数、途切れた回数、空き |
