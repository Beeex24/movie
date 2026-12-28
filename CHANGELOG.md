# Changelog

形式は [Keep a Changelog](https://keepachangelog.com/ja/1.1.0/)、バージョンは SemVer に従う。

## [Unreleased]
### Added
- 点から点への移動（UI/UX 監査、[docs/UX_AUDIT.md](docs/UX_AUDIT.md)）
  - プレビューにモーションパス（軌跡・フレームごとの点・キーフレームの点。緑＝始点、赤＝終点）を表示。
    点をドラッグするとその時点の位置が変わり（Shift で縦横のみ）、クリックでその時点へ移動、右クリックで移動方法・削除
  - プロパティ「位置」に X・Y をまとめ、キーフレームボタンを1つに。「移動を作成」で始点と終点を一度に作り、再生ヘッドを終点へ移す
  - 「移動方法」：再生ヘッドがある区間の動き方（直線・加速・減速・加減速・曲線・瞬間）を選べる。キーフレームボタンの右クリックでも、区間ごと／全区間に設定
  - 補間「曲線移動」（`Interpolation::Curve`、キーフレームをなめらかに通る Catmull-Rom）
  - タイムラインのキーフレームの印：クリックでその時点へ移動、ドラッグで時間を変更（同じ時点のすべての値のキーフレームが一緒に動く）
  - キーフレームのメニューとショートカット：中間点を追加（P）、前／次のキーフレームへ（J / K）
  - model：`edit::createMove` / `moveKeyframes` / `setSegmentInterpolation` / `setAllInterpolation`、`positionKeyFrames`、`segmentStart`
### Changed
- X と Y は「位置」として一緒にキーフレームを持つ（After Effects の位置と同じ）。片方だけにキーフレームがある古いプロジェクトは、次に位置を編集したときにそろえる
- プロジェクト形式 v6（曲線移動の追加。5→6 の変換は不要）
### Fixed
- X だけにキーフレームがある状態でプレビュー上をドラッグすると、Y がクリップ全体で動いていた

## [0.10.0] - 2026-11-23 — Phase 10
### Added
- 自動保存（`AutosaveController`、作業用フォルダ・ロックファイルで実行中のセッションを区別）と、起動時の復元の確認
- 上書き保存時のバックアップ（`model::backupBeforeSave`、世代数を設定）、`History::markDirty`
- 環境設定画面（自動保存・バックアップ・ショートカットの変更と重複検出）、`Preferences`、`ActionManager` のショートカット上書き
- 書き出し：出力 FPS の変更、プリセット（1920×1080/60・1920×1080/30・1280×720/30）、終了時のタスクバー通知
- NVENC の詳細設定（`NvencSettings` / `nvencOptions`）とエンコーダごとの追加オプション
- 並列処理（`render::parallelFor`）：エフェクト・合成を複数コアで処理
- ログファイル（Qt と FFmpeg の警告・エラー、自動切り替え）、ヘルプ > ログフォルダを開く / ライセンス情報
- `THIRD_PARTY_NOTICES.md`、ライセンス表記の同梱、アプリのアイコン（.ico / ウィンドウ）、Inno Setup のインストーラスクリプト
- 最近使ったファイル、Qt 標準の文言の日本語化（qtbase_ja）
- CMake オプション `DESTINY_DISTRIBUTION`（LGPL 以外の FFmpeg では起動しない）
- テスト12件
### Changed
- Windows CI：FFmpeg 7.1 → 8.1（BtbN の latest から 7.1 がなくなったため）、配布用ビルド・同梱物のスモークテスト・インストーラの作成を追加
- ベンチマークに 1スレッド / 複数スレッドの比較を追加
### Fixed
- （開発中に発見）同じ秒に作ったバックアップの新旧の順番が逆になり、新しいほうが先に削除されることがあった


## [0.9.0] - 2026-11-23 — Phase 9
### Added
- media：`MediaWriter`（MP4、H.264 + AAC、BT.709、faststart）、ライセンスに合わせた H.264 エンコーダの選択（`orderH264Encoders`）
- `FrameRenderer`：プレビューと書き出しで共通の描画処理（プレビュー用スレッドから切り出し）
- `Exporter`：別スレッドで書き出し（プロジェクトの複製、進捗、中止、一時ファイル、素材の確認）
- 書き出し画面（保存先・解像度・画質・音声・エンコーダ、ファイルサイズの目安、進捗・残り時間、結果とフォルダを開く）。メニュー「動画を書き出し」（Ctrl+E）を有効化
- テスト6件（エンコーダの選択、書き出してデコードし直した映像・音声、エラー、プレビューとの一致、中止、画面）
### Fixed
- 動画のデコードとサムネイルで、色空間（BT.709 など）とレンジのタグを無視して BT.601 として変換していた。HD の動画で色がわずかにずれていた
### Changed
- Windows：書き出しスレッドで COM を初期化（Media Foundation 用。ole32 をリンク）


## [0.8.0] - 2026-11-23 — Phase 8
### Added
- model：`Keyframe` / `Animation`（補間 Linear・Hold・EaseIn・EaseOut・EaseInOut）、値のパスによる汎用のアニメーション
  （`Clip::animations`・`Effect::animations`）、評価（`transformAt` / `volumeAt` / `effectAt`）、
  編集（`setKeyframe` / `removeKeyframe` / `setKeyframeInterpolation` / `clearAnimation` / `setValueAt` / `applyTransformAt`）
- 先頭のトリミングと分割でキーフレームを内容に合わせてずらす
- render：描画と音声（サンプル単位の音量変化）にキーフレームを反映
- プロジェクト形式 v5（4→5 の変換あり）
- UI：キーフレームボタン（プロパティ・エフェクトの各数値）、右クリックメニュー（補間・前後へ移動・解除）、
  再生ヘッド位置の値の表示、プレビュー上のドラッグでのキーフレーム追加、タイムラインのキーフレームの印
- テスト9件（補間・評価・編集・トリミングと分割・保存・描画・音声・パネル操作）
### Changed
- プロパティパネルの「リセット」は配置のアニメーションも解除する
- エフェクトの追加メニューは、選択したクリップが変わったときだけ作り直す（メニューの操作中に作り直さない）


## [0.7.0] - 2026-11-23 — Phase 7
### Added
- model：エフェクトの定義（`EffectInfo`・`effectCatalog`）とクリップのエフェクト（`Clip::effects`）、
  編集関数（`addEffect` / `removeEffect` / `moveEffect` / `setEffectEnabled` / `setEffectParam`）、検証
- render：エフェクト処理（色調補正・ぼかし・シャープ・クロップ・拡大縮小・回転・フェード）と音量調整、
  `applyLayerEffects`（プレビューの選択枠もエフェクト後の形に合う）
- プロジェクト形式 v4（3→4 の変換あり）。知らない種類のエフェクトは保存時にそのまま残す
- エフェクトパネル（追加・有効/無効・順序変更・削除・パラメータ、映像と音声）、タイムラインの fx 表示、アイコン 3 種
- ベンチマークにエフェクトごとの処理時間を追加
- テスト16件（モデル・処理の画素単位の検証・パネル操作・プレビューの選択枠・音声の音量）
### Changed
- アプリの仮称を「Kumiki」から「Destiny」に変更（実行ファイル `Destiny.exe`、名前空間 `destiny`、CMake ターゲット `destiny_*` / `Destiny::*`、
  環境変数 `DESTINY_*`、プロジェクトファイル `.destiny` / `"format": "destiny-project"`）
- 旧名のプロジェクトファイル（`.kumiki` / `"kumiki-project"`）は引き続き開ける。保存は新しい名前で行う
- 設定の保存先の名前が変わったため、ウィンドウの配置は一度初期状態に戻る
- `RgbaImage` の塗りつぶしを高速化
- ARCHITECTURE：レイヤーごとの GPU 合成を Phase 7 から Phase 10 に延期（§10・§13）

## [0.6.0] - 2026-11-23 — Phase 6
### Added
- media：`AudioDecoder`（FFmpeg swresample、サンプル単位で正確、連続読み込みでシークしない）、`computeWaveform`（中断可能）
- render：`AudioTimeline` / `mixAudio`（クリップ音量 × トラック音量、フェード、ミュート、無効化）
- 音声出力：miniaudio 0.11.21（SHA256 検証付き取得）による `AudioEngine`（先読みスレッド、リングバッファ、出力位置の時計）
- 再生の時計を音声出力位置に合わせた（出力できない場合は時刻ベースに戻る）
- タイムライン：音声クリップの波形、フェードの表示、トラック音量（ヘッダーの右クリック、0〜400%）
- プロジェクト形式 v3（トラック音量）と 2→3 の変換
- テスト13件（デコーダ・ミキサー・音声出力・再生の時計・波形）。テスト用の番号付き音声素材（WAV/FLAC）
### Changed
- テストとスモークテストは `DESTINY_AUDIO_BACKEND=null`（無音デバイス）で実行する
- プロパティパネルの「音声の再生は Phase 6」の注記を削除

## [0.5.0] - 2026-11-23 — Phase 5
### Added
- model：`Transform`（位置・拡大率・回転・不透明度）、`Fade`、`TextStyle`（フォント・色・縁取り・影・背景・行間・字間・揃え）、`volume`、
  検証付きの編集関数（`setTransform` / `setFade` / `setText` / `setVolume` / `setClipEnabled`）、`fadeFactor`
- プロジェクト形式 v2 と、1→2 の自動変換
- render：変形とフェードを反映したフレーム計画、回転付きの合成（双線形補間・プリマルチプライド）、`pictureBaseSize`
- UI：プレビュー上での直接操作（選択・移動・拡大縮小・回転、選択枠・ハンドル・回転つまみ）、プロパティパネル（時間・配置・フェード・音声・テキスト）、
  書式付きテキストの描画（ベクター描画、影のぼかし、背景）、描画したオブジェクトの枠をプレビューに返す仕組み
- テスト12件（モデル・合成・テキスト描画・プレビュー操作・プロパティパネル）
### Changed
- 既定のレイアウト：プロパティとエフェクトを同じ列のタブにし、プレビューとタイムラインの高さの比率を調整した（レイアウト版 2。古い保存レイアウトは無視する）
- タイムラインのクリップに設定した長さより、フェードが長くならないようにした（分割・トリミング時に自動調整）

## [0.4.0] - 2026-11-23 — Phase 4
### Added
- core：`RgbaImage`、`rotateImage`
- media：`VideoDecoder`（フレーム単位で正確なランダムアクセス、連続デコード、Bフレーム対応、回転の反映、静止画とカバーアート）
- render（新規モジュール・純C++）：`FramePlan` / `buildFramePlan`（ある時刻のレイヤー一覧、AviUtl と同じレイヤー順、レターボックス配置）、`compositeLayer`（CPU合成）
- UI：`PreviewRenderer`（描画スレッド、最新の要求を優先）、`PreviewPresenter`、`PreviewView`（OpenGL表示と自動フォールバック）、`PlaybackController`（再生・一時停止・停止・末尾で停止）、
  テキストとプレースホルダーの描画、プレビュー解像度、描画時間 / fps の表示
- テスト：フレーム番号を埋め込んだテスト動画（30 / 29.97 / 25 fps、Bフレームあり）、デコード精度・合成・再生のテスト13件
- ベンチマークツール `destiny_bench_preview`
- 依存ライブラリ：Qt OpenGL / OpenGLWidgets（LGPL）
### Changed
- 再生 / 一時停止（Space）と停止（Ctrl+.）を実装済みにした

## [0.3.0] - 2026-11-23 — Phase 3
### Added
- model：`Project` / `Scene` / `Track` / `Clip`、編集操作（`TimelineEdit.h`）、`History`（Undo/Redo、保存位置の記録、操作のまとめ、件数上限）、
  `TimelineChangeCommand` / `SettingsChangeCommand`、プロジェクトファイルの保存と読み込み（`.destiny`、formatVersion 1、検証、相対パスでの素材探索、壊れない保存方法）
- UI：タイムライン（ルーラー、トラックヘッダー、クリップのサムネイル、グリッド、再生ヘッド、スナップの表示、ロック中の斜線表示、ドラッグ中のプレビュー）、
  素材パネルからタイムラインへのD&D、右クリックメニュー、トラック追加ボタン
- `TimelineController`：選択、再生ヘッド、クリップボード、各種編集コマンド
- 新規 / 開く / 保存 / 名前を付けて保存 / プロジェクト設定、タイトルバーの未保存マーク、終了時の保存確認
- アイコン8種（ロック・ロック解除・表示・非表示・スピーカー・ミュート・テキスト・追加）
- ドキュメント `docs/PROJECT_FORMAT.md`
- 依存ライブラリ：nlohmann/json 3.11（MIT）
### Changed
- 素材一覧は Project が持つようにした。タイムラインで使っている素材は一覧から削除できない
- 編集、再生ヘッドの移動、プロジェクト操作のアクションを実装済みにした
- 初回起動時はウィンドウを最大化する。パネルの初期サイズはウィンドウ表示後に適用する

## [0.2.0] - 2026-11-23 — Phase 2
### Added
- `core`：`Uuid`（v4）、`MediaInfo` / `VideoStreamInfo` / `AudioStreamInfo`（FFmpegに依存しない素材情報の型）
- `model`（新規モジュール・純C++）：`MediaLibrary`（追加・重複検出・解析結果の反映・削除・リンク切れの検知・再リンク・古い結果の破棄）
- `media`：`probeMedia`（キャンセル対応）、`extractThumbnail`（10%位置のフレーム、回転・非正方形ピクセル・カバーアートに対応）、対応拡張子の一覧
- UI：素材パネル（カード表示、空のときの案内、D&D読み込みとドラッグ中の表示、右クリックメニュー、再リンク）、`MediaImportController`（スレッドプールで非同期処理、終了時も安全）
- 起動時に引数で渡したファイルを読み込む機能
- アイコン3種（音声・画像・警告）
- テスト素材の自動生成、テスト29件を追加
### Changed
- 「素材を読み込み」（Ctrl+I）を実装済みにした
- 素材パネルの既定の幅を広げた（2列で表示される）

## [0.1.0] - 2026-11-23 — Phase 1
### Added
- メイン画面：メニュー・ツールバー・ステータスバー＋5パネル（素材・プレビュー・プロパティ・エフェクト・タイムライン）をすべてドックで配置
- パネル登録方式（`PanelRegistry` / `PanelContext`）、独自デザインのドックタイトルバー（切り離し・閉じるボタン）
- `ActionManager`：全操作をIDで管理。未実装の機能は無効状態にし、ツールチップに対応予定のPhaseを表示
- ダークテーマ（デザイントークン → QPalette＋QSS）、コード描画による統一アイコンセット（24種）
- レイアウトの保存・復元（バージョン付き）、初期配置へのリセット、起動オプション `--reset-layout`
- プレビューパネルの骨組み（16:9の枠、再生操作バー、タイムコード表示）
- UIテスト11件
### Changed
- UIコードを `destiny_ui` ライブラリに分離し、実行ファイルは `main()` のみにした
- 設計判断：Undo/Redoは独自のCommand/History、JSONは nlohmann/json を使う（案A）

## [0.0.1] - 2026-11-23 — Phase 0
### Added
- CMakeプロジェクト（プリセット：Windows MSVC / Linux）、モジュール分割（core / media / app / tests）
- `core`：整数ティック（1/705,600,000秒）による時間型 `Time`、`Rational`、`FrameRate`、
  128bit中間値の `mulDiv`、フレーム/サンプル/FFmpeg time_base 変換、ノンドロップタイムコードの整形・解析
- `media`：FFmpeg実行時バージョン・ヘッダとのABI互換・ライセンス種別の取得
- `app`：最小メインウィンドウ（バージョン・ライセンス表示、GPL版FFmpeg検出時の警告）、`--smoke-test`
- Catch2テスト（core 17件、media 2件、起動スモークテスト1件）
- GitHub Actions：Windows（MSVC + Qt 6.8 + LGPL FFmpeg）ビルド・テスト・パッケージ
- ドキュメント一式
