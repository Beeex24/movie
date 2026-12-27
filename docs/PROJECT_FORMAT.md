# プロジェクトファイル形式（.destiny）

UTF-8 の JSON。実装は `src/model/src/ProjectSerializer.cpp`、現行バージョンは **formatVersion 5**。

## 全体
```json
{
  "format": "destiny-project",
  "formatVersion": 5,
  "settings": { "width": 1920, "height": 1080, "frameRate": { "num": 30000, "den": 1001 }, "sampleRate": 48000 },
  "assets": [ ... ],
  "scenes": [ ... ]
}
```

## 数値のルール
| 値 | 単位 | 理由 |
|---|---|---|
| `start` / `duration`（クリップ） | プロジェクトのフレーム数（整数） | タイムライン上の編集はフレーム単位 |
| `sourceIn`（クリップ） | ティック（1/705,600,000 秒、整数） | 素材内の位置は素材のフレームレートに依存しないようにする |
| `duration`（素材情報） | ティック（整数） | 同上 |
| フレームレート・アスペクト比 | `{num, den}` の分数 | 29.97 などを誤差なく保持する |

時間（位置・長さ）には浮動小数点数を使わない。配置・音量・エフェクトのパラメータなどの値は数値（浮動小数点数）で保存する。

## assets（素材）
```json
{ "id": "uuid", "path": "C:/動画/clip.mp4", "relativePath": "../動画/clip.mp4", "info": { ...MediaInfo... } | null }
```
- 読み込むときの手順
  1. `path` を探す
  2. 無ければ、プロジェクトファイルからの `relativePath` を探す（プロジェクトフォルダーごと移動・コピーした場合に対応）
  3. どちらも無ければ「リンク切れ」として扱う。`info` は残す
- ファイルが見つかった素材は、開いた後に解析し直す（情報とサムネイルを最新にする）

## scenes / tracks / clips
```json
{ "id": "uuid", "name": "メイン", "tracks": [
  { "id": "uuid", "kind": "video|audio", "name": "映像 1", "locked": false, "visible": true, "muted": false, "volume": 1,
    "clips": [
      { "id": "uuid", "kind": "video|audio|image|text", "name": "clip.mp4", "asset": "uuid|null",
        "start": 0, "duration": 60, "sourceIn": 0, "link": "uuid|null", "enabled": true, "text": "",
        "transform": { "x": 0, "y": 0, "scaleX": 1, "scaleY": 1, "rotation": 0, "opacity": 1 },
        "fade": { "in": 0, "out": 0 }, "volume": 1,
        "effects": [ { "id": "uuid", "type": "destiny.blur", "version": 1, "enabled": true,
                       "params": { "radius": 10.0, "fixedSize": false },
                       "animations": { "radius": [ { "frame": 0, "value": 30.0, "interp": "easeOut" } ] } } ],
        "animations": { "transform.x": [ { "frame": 0, "value": -700.0, "interp": "easeOut" },
                                         { "frame": 45, "value": 0.0, "interp": "linear" } ] },
        "textStyle": { "font": "Yu Gothic UI", "size": 72, "bold": true, "italic": false, "color": "#FFFFFFFF",
                       "align": "left|center|right", "lineSpacing": 1.2, "letterSpacing": 0,
                       "outline": true, "outlineColor": "#FF000000", "outlineWidth": 6,
                       "shadow": false, "shadowColor": "#A0000000", "shadowOffsetX": 4, "shadowOffsetY": 4, "shadowBlur": 6,
                       "background": false, "backgroundColor": "#99000000", "backgroundPadding": 16 } }
    ] } ] }
```
- `tracks` は画面での上から下の順。映像の合成では、下にあるトラックほど手前に描かれる（AviUtlのレイヤーと同じ）。
- トラックの `volume` は音声トラックのみ意味を持つ（0〜4）。聞こえる音量 = クリップの `volume` × トラックの `volume`。
- `effects` は上から順に処理する。`type` は種類ID（組み込みは `destiny.*`、将来のプラグインは `作者.名前`）、`version` はその種類の版。
  `params` の値は数値（チェックボックスの項目は true/false）。
  - 知らない `type` のエフェクトは、内容を変えずに読み込み・保存する（描画では飛ばす）。
  - 知っている種類のパラメータが欠けていれば既定値を入れ、範囲外なら範囲内に収める。ID の重複、クリップに合わない種類（映像クリップに音声用など）は読み込みを拒否する。
- `animations`（キーフレーム）：キーはクリップの値のパス（`transform.x` / `y` / `scaleX` / `scaleY` / `rotation` / `opacity`、`volume`）、
  エフェクトの中ではパラメータ名。値は `frame`（クリップの先頭からのフレーム数、負や長さ以上も可）・`value`・`interp`
  （`linear` / `hold` / `easeIn` / `easeOut` / `easeInOut` / `curve`：次のキーフレームまでの曲線。`curve` は前後のキーフレームを
  なめらかに通る）の配列。`transform.x` と `transform.y` は「位置」として同じフレームにキーフレームを持つ（アプリが編集時にそろえる）。
  同じフレームの重複、不明な曲線、数値でない値は読み込みを拒否する。キーフレームがある値では、固定値（`transform` など）は使われない。
- 同じ `link` を持つクリップ（動画とその音声）は、選択・移動・分割を一緒に行う。

## 旧名のファイル
0.6.0 までの開発版（仮称「Kumiki」）で保存した `.kumiki` ファイル（`"format": "kumiki-project"`）もそのまま開ける。
形式の中身は同じで、次に保存したときに `"destiny-project"` になる。「名前を付けて保存」では拡張子が `.destiny` になる。

## 読み込み時の検証
次の場合は読み込みを拒否し、理由を表示する（壊れたまま開かない）。
- JSONとして読めない、`format` が違う
- `formatVersion` が、このアプリが対応しているものより新しい
- ID の重複、クリップの重なり、長さが0以下、トラックとクリップの種類の不一致

次の場合は修復して開き、警告を表示する。
- 存在しない素材を参照しているクリップ（取り除く）

## 保存の安全性
保存は `<ファイル名>.saving` に書き込んでから、元のファイルと置き換える。そのため、保存中に落ちても元のファイルは壊れない。

## 変更履歴
| 版 | アプリ | 内容 |
|---|---|---|
| 1 | 0.3.0 | 最初の形式 |
| 2 | 0.5.0 | クリップに `transform` / `fade` / `volume` / `textStyle` を追加。1→2 の変換では、テキストの文字サイズをプロジェクトの高さの7%にする（v1 の見た目を保つため）。それ以外は既定値（＝変更なし） |
| 3 | 0.6.0 | トラックに `volume` を追加。2→3 の変換では 1（＝変更なし） |
| 4 | 0.7.0 | クリップに `effects` を追加。3→4 の変換では空（＝変更なし）。古いアプリがエフェクトを黙って捨てないよう版を上げた |
| 5 | 0.8.0 | クリップとエフェクトに `animations`（キーフレーム）を追加。4→5 の変換では空（＝変更なし） |
| 6 | 未リリース | キーフレームの補間に `curve`（曲線移動）を追加。5→6 の変換は不要。古いアプリが読めない値を含むため版を上げた |

## バージョンアップの手順
1. `kProjectFormatVersion` を1つ上げる
2. `migrate()` に「N → N+1」の変換を追加する
3. 古い形式のサンプルファイルをテストに追加する

古いファイルは、開くときに段階的に変換する。
