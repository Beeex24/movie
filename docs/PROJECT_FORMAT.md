# プロジェクトファイル形式（.destiny）

UTF-8 の JSON。実装は `src/model/src/ProjectSerializer.cpp`、現行バージョンは **formatVersion 18**。

## 全体
```json
{
  "format": "destiny-project",
  "formatVersion": 18,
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
        "transform": { "x": 0, "y": 0, "scaleX": 1, "scaleY": 1, "rotation": 0, "opacity": 1,
                       "z": 0, "rotationX": 0, "rotationY": 0, "scaleZ": 1, "anchorX": 0, "anchorY": 0, "anchorZ": 0 },
        "renderMode": "standard",
        "cameraExcluded": false,
        "fade": { "in": 0, "out": 0 }, "volume": 1,
        "effects": [ { "id": "uuid", "type": "destiny.blur", "version": 1, "enabled": true, "name": "背景ぼかし",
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
  `name` は利用者が付けた表示名（省略時はエフェクトの名前）。同じ種類のエフェクトを 1 つのチェーンに何度でも入れられる。
  `params` の値はパラメータの種類で決まる：数値・整数・選択（番号）は数値、チェックボックスは true/false、
  色は `"#RRGGBBAA"`、座標は `"<key>.x"` と `"<key>.y"` の 2 つの数値、文字は文字列。
  - 知らない `type` のエフェクトは、内容を変えずに読み込み・保存する（描画では飛ばす）。
  - 知っている種類のパラメータが欠けていれば既定値を入れ、範囲外なら範囲内に収める。ID の重複、クリップに合わない種類（映像クリップに音声用など）は読み込みを拒否する。
- `animations`（キーフレーム）：移動方法（`motion`、v12）は docs/MOTION.md。補間は `linear` / `hold` / `easeIn` / `easeOut` / `easeInOut` / `smooth` / `bezier`（`bezier` のときは制御点 `"bezier": [x1, y1, x2, y2]`、x は 0〜1、y は −2〜3）。
  カメラ制御のクリップでは `camera.x` / `y` / `z` / `rotationX` / `rotationY` / `rotationZ` / `zoom` / `focalLength` / `targetX` / `targetY` / `targetZ`。
  キーはクリップの値のパス（`transform.x` / `y` / `scaleX` / `scaleY` / `rotation` / `opacity`、`volume`）、
  エフェクトの中ではパラメータ名。値は `frame`（クリップの先頭からのフレーム数、負や長さ以上も可）・`value`・`interp`
  （`linear` / `hold` / `easeIn` / `easeOut` / `easeInOut`：次のキーフレームまでの曲線）の配列。
  同じフレームの重複、不明な曲線、数値でない値は読み込みを拒否する。キーフレームがある値では、固定値（`transform` など）は使われない。
- `kind` が `"camera"`（カメラ制御）のクリップは `camera`：`{x, y, z, rotationX, rotationY, rotationZ, focalLength, zoom, useTarget, targetX, targetY, targetZ, targetLayers}`
  （省略した値は既定値。範囲外は読み込みを拒否。docs/CAMERA.md）。`asset` は null、有効・無効は `enabled`。
- `cameraExcluded`（省略可＝false）：拡張描画のオブジェクトをカメラ制御の対象から外す。
- `renderMode`（省略可＝`"standard"`）：`"standard"`（標準描画）／`"extended"`（拡張描画、3D）。`transform` の `z` 以降は拡張描画でだけ使う（docs/CAMERA.md）。
  3D の値のキーフレームのパスは `transform.z` / `rotationX` / `rotationY` / `scaleZ` / `anchorX` / `anchorY` / `anchorZ`。配置の値が範囲外・数値でない場合は読み込みを拒否する。
- `transitionIn`（省略可）：このクリップの始まりのシーンチェンジ。`{"duration": フレーム数, "effect": {エフェクトと同じ形式}}`。
  `effect.type` はシーンチェンジの種類（`destiny.transition.*`）。長さは 1 以上（描画ではクリップの長さまで）。音声クリップには付けられない。
  通常のエフェクトの種類が入っている場合は読み込みを拒否し、知らない種類はそのまま残す（描画では切り替えなし）。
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
| 6 | 0.11.0 | エフェクトに `name`、パラメータに色（`"#RRGGBBAA"`）・文字（文字列）・座標（`key.x` / `key.y`）を追加。5→6 の変換は不要（v5 の内容はそのまま v6 として正しい）。古いアプリが文字のパラメータを読めずに拒否するのを避けるため版を上げた |
| 7 | 0.16.0 | クリップに `transitionIn`（シーンチェンジ）を追加。6→7 の変換は不要（ない＝シーンチェンジなし） |
| 18 | 0.34.0 | 動画のクリップに `motionTracks`（モーショントラッキング：`id`・`name`・`patternSize`・`searchSize`・`points`＝`[フレーム, x, y, 一致度]` の配列。動画の画素）。なければ省略。17→18 の変換は不要 |
| 17 | 0.33.0 | クリップの種類 `null`（Null オブジェクト）。クリップに `parent`（親のクリップ ID）、`pathFollow`（`path`：シェイプのクリップ ID、`progress` 0〜100、`orient`）、`expressions`（値のパス → Lua の式）。どれもなければ省略。アニメーションのパス `pathProgress`。16→17 の変換は不要。自分自身を親にしたファイルは拒否 |
| 16 | 0.31.0 | クリップに `trackMatte`（none / alpha / alphaInverted / luma / lumaInverted、none なら省略）と `matteKeepSource`。エフェクトの種類の追加（クロマキーなど）。15→16 の変換は不要 |
| 15 | 0.29.0 | クリップの種類 `custom`（カスタムオブジェクト）と、その `generator`（エフェクトと同じ形）。14→15 の変換は不要（docs/CUSTOM_OBJECTS.md） |
| 14 | 0.28.0 | テキストのスタイルに `decoration`（文字の装飾）と `fill`。13→14 の変換は不要（省略時はカスタム・塗りあり。docs/BLEND.md） |
| 13 | 0.27.0 | クリップに `blendMode`（合成モード、通常なら省略）、テキストのスタイルに `autoScroll`。12→13 の変換は不要（docs/BLEND.md） |
| 12 | 0.26.0 | 値ごとの移動方法：`animations` の値が `{"keys": [...], "motion": {"mode", "accelerate", "decelerate", "amount", "interval", "seed", "smooth"}}` にもなる（既定の移動方法なら従来の配列）。11→12 の変換は不要（docs/MOTION.md） |
| 11 | 0.23.0 | カメラの値のキーフレーム（`camera.x` など）、補間 `"smooth"` と `"bezier"`（キーフレームに `"bezier": [x1, y1, x2, y2]`）。10→11 の変換は不要 |
| 10 | 0.21.0 | クリップに `cameraExcluded` を追加し、カメラの `targetLayers` が撮る範囲を決めるようになった。9→10 の変換は不要 |
| 9 | 0.20.0 | クリップの種類 `"camera"`（カメラ制御）と `camera` を追加。8→9 の変換は不要 |
| 8 | 0.18.0 | クリップに `renderMode`、`transform` に 3D の値（`z` など）を追加。7→8 の変換は不要（ない＝標準描画・初期値） |

## バージョンアップの手順
1. `kProjectFormatVersion` を1つ上げる
2. `migrate()` に「N → N+1」の変換を追加する
3. 古い形式のサンプルファイルをテストに追加する

古いファイルは、開くときに段階的に変換する。
