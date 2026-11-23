# FFmpeg の構成・配布

## 使用コンポーネント

| ライブラリ | 用途 | 使用開始 |
|---|---|---|
| libavformat | コンテナ解析・demux/mux（MP4, MOV, MKV, AVI, WAV, MP3 …） | Phase 2 実装済（素材解析）/ Phase 9 実装済（MP4 書き出し、faststart） |
| libavcodec | デコード/エンコード | Phase 2・4 実装済（サムネイル、プレビュー用のフレーム単位で正確なデコード）/ Phase 9 実装済（H.264：GPU・Media Foundation・OpenH264、AAC：内蔵） |
| libavutil | 共通ユーティリティ、time_base、ライセンス情報 | Phase 0 |
| libswscale | 画素形式・解像度変換 | Phase 2・4 実装済（サムネイル、プレビューの縮小とRGBA変換）/ Phase 9 実装済（RGBA→YUV。BT.709・リミテッドレンジ） |
| libswresample | 音声のサンプルレート・形式変換、モノラル→ステレオ（0 dB で両方へ。FFmpeg 既定の −3 dB は使わない） | Phase 6 実装済（再生・波形） |
| libavfilter | **使わない方針**（エフェクトは自前の render モジュールで実装し、プレビューと書き出しを一致させるため） | — |
| ffmpeg.exe / ffprobe.exe | **同梱しない**（ライブラリAPIのみ使用） | — |

## ビルド・入手
- 開発・初期配布：BtbN/FFmpeg-Builds の **`win64-lgpl-shared`**（8.1系）を使用。BtbN の `latest` リリースは新しい系列しか残さないため、7.1 から 8.1 に変更した（2026-11）。
  - 含まれる外部ライブラリが LGPL 互換であることを、採用バージョンごとに `avformat_configuration()` の出力で確認し、本ファイルに記録する。
- 将来（配布前）：必要なデコーダ/エンコーダ/demuxer/muxerだけを有効化した自前LGPLビルドに切り替え、
  サイズ削減とライセンス範囲の明確化を行う。configureの方針：
  ```
  --disable-gpl --disable-nonfree --enable-shared --disable-static
  --disable-programs --disable-doc --disable-avdevice
  --enable-mediafoundation（h264_mf / aac_mf）
  ```

## 必要なバージョン
- **FFmpeg 6.1以上**（libavcodec 60.31〜）。回転情報の取得に `AVCodecParameters::coded_side_data` を使うため。
  6.0以前向けの代替コードも用意しているが、検証はしていない。

## テスト素材
`tests/media/GenerateTestMedia.cmake` が、ビルド時に ffmpeg コマンドで小さなテスト素材を生成する（`build/<preset>/test_media/`）。
- 使うエンコーダーはLGPLビルドにもあるものだけ：mpeg4, mjpeg, ffv1, aac, flac, pcm, png, libmp3lame, libwebp（libx264 は使わない）
- 作れなかった素材は `failed.txt` に記録し、それを使うテストはスキップ扱いにする（失敗にはしない）

## 実装上のルール
- FFmpegヘッダを include してよいのは `src/media/src/*.cpp` のみ。公開ヘッダにFFmpeg型を出さない。
- `AVFormatContext` 等はRAIIラッパ（unique_ptr + カスタムデリータ）で管理し、リークさせない。
- FFmpegのエラーコードは `av_strerror` で文字列化して上位に返す。握りつぶさない。
- pts/dts は必ず `Time::fromTimeBase(pts, stream->time_base)` でエンジン時間に変換する。
- 起動時に実行時DLLとヘッダのメジャーバージョンを比較し、不一致なら警告（実装済）。
- YUV→RGB の変換では、フレームの色空間タグ（BT.601 / 709 / 2020）と範囲（リミテッド / フル）を使う（`applyYuvColorspace`）。
  タグが無い映像は、720 ライン以上を BT.709、それ未満を BT.601 とみなす。書き出しは BT.709・リミテッドレンジで、タグも書き込む。
- 書き出しで試すエンコーダの順序は LICENSES.md §5。GPU エンコーダはドライバや GPU が無いと開けないので、開けなければ次を試す。
  Windows では書き出しスレッドで COM を初期化する（Media Foundation に必要）。
- エンコーダごとの追加オプション（`WriterSettings::encoderOptions`）は、実際に開いたエンコーダにだけ渡す。
  NVENC の設定は `nvencOptions()` で `preset`（p1〜p7）/ `tune=hq` / `rc=vbr` / `cq` / `b` / `maxrate` / `bufsize` / `bf` /
  `multipass`（disabled・qres・fullres）/ `spatial_aq` / `profile=high` に変換する。FFmpeg やドライバが知らないオプションはログに警告を出し、書き出しは続ける。
- FFmpeg 自身のログ（警告・エラー）は `setFFmpegLogHandler` でアプリのログファイルに送る（標準エラーには出さない）。

## 配布物に含めるもの
- `avformat-*.dll` など使用するDLL一式
- FFmpegの `LICENSE`（LGPL-2.1）と、使用ビルドの configure 文字列
- ソースコード入手先（使用したタグ／コミットとビルドスクリプト）

## 記録
| 日付 | 環境 | バージョン | ライセンス | 備考 |
|---|---|---|---|---|
| 2026-11-23 | Linux（開発検証） | 6.1.1（Ubuntu） | GPL | 検証専用。配布不可。警告表示を確認 |
| — | Windows CI | 8.1（BtbN lgpl-shared） | LGPL予定 | CI初回実行時に記録。8.x でのビルドは未確認（使っている API は 6.1 と 8.x の両方にある。表示行列の取得のみバージョンで分岐） |
