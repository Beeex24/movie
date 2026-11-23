# ライセンス管理方針

> 本文書は技術的な整理であり法的助言ではない。**有料配布・収益化の前に、必ず専門家（弁護士・弁理士）の確認を受けること。**

## 1. 基本ルール
1. 新しい外部ライブラリは、導入前に本ファイルへ「名称・バージョン・ライセンス・用途・配布物に含むか」を追記し、合意を得てから導入する。
2. 配布物に含めてよいのは **パーミッシブ（MIT/BSD/BSL/Zlib/Apache-2.0）** または **LGPL（動的リンク）** のみ。
3. **GPL・AGPL・nonfree のコードは配布物に含めない**（含めると本体もGPLでの公開が必要になる）。
4. 配布物には全依存のライセンス文を `licenses/` フォルダとして同梱し、アプリの「バージョン情報」から参照できるようにする。

## 2. 依存一覧

| ライブラリ | ライセンス | 用途 | 配布物に含む | 条件・注意 |
|---|---|---|---|---|
| Qt 6（Core/Gui/Widgets/OpenGL/OpenGLWidgets） | LGPL-3.0（またはGPL/商用） | GUI、プレビュー表示（OpenGL） | ✅ DLL | 下記§3。OpenGL/OpenGLWidgets は Phase 4 で使い始めた |
| FFmpeg（avformat/avcodec/avutil/swscale/swresample） | LGPL-2.1+（LGPLビルド時） | デコード/エンコード | ✅ DLL | 下記§4・docs/FFMPEG.md |
| Catch2 v3 | BSL-1.0 | テスト | ❌ | テストのみ |
| アイコン | 自作（コード描画） | UI | ✅ | 外部素材なし |
| nlohmann/json 3.11 | MIT | プロジェクトの JSON 保存 | ✅ ヘッダのみ | Phase 3で導入。著作権表示を同梱する。Windows では GitHub のリリースを SHA256 で検証して取得 |
| miniaudio 0.11.21 | Unlicense または MIT-0（どちらか選択） | 音声出力（WASAPI 等） | ✅ 静的リンク（ヘッダのみ） | Phase 6で導入。著作権表示は不要だが、帰属を記録として同梱する。ビルド時に GitHub から SHA256 を検証して取得。Qt Multimedia は Qt 6.8 で FFmpeg を同梱しており、本体の FFmpeg DLL と名前が衝突する恐れがあるため使わない |
| Inno Setup 6 | Inno Setup License（商用利用可） | インストーラの作成 | ✅ セットアップ用の小さな実行部分のみ | Phase 10で導入。ビルド時のツール（CI で choco からインストール） |
| （候補）Qt Advanced Docking System | LGPL-2.1 | ドッキング | ✅ DLL | Phase 1で必要性を判断 |

## 3. Qt（LGPL-3.0）で配布する場合の条件
- Qtは**DLLとして動的リンク**する（静的リンクしない）。ユーザーがQt DLLを差し替えられる状態を保つ。
- Qtのライセンス文・著作権表示を同梱し、Qtを使用している旨をアプリ内（バージョン情報）に表示する。
- 使用したQtのソースコードの入手方法を提示する（改変していなければ、公式ソースの該当バージョンへの案内で足りるのが一般的）。
- Qtを改変した場合はその改変ソースを提供する（改変しない方針）。
- **GPL専用モジュール**（例：Qt Charts、Qt Data Visualization 等の一部アドオン）は使わない。使う前に各モジュールのライセンスを確認する。
- 将来的に静的リンクや上記条件が負担になる場合は Qt商用ライセンスを検討する。

## 4. FFmpeg（LGPL-2.1+）で配布する場合の条件
- `--enable-gpl` / `--enable-nonfree` を**含まない**ビルドを使い、DLLで動的リンクする。
- 実行時チェック：アプリは `avutil_license()` を読み、LGPL以外ならステータスバーに警告を出す（実装済）。
  配布用ビルド（CMake オプション `DESTINY_DISTRIBUTION=ON`。CI とインストーラはこれを使う）は、LGPL 以外の FFmpeg では起動を拒否する（Phase 10 で実装）。
- 同梱するライセンス表記：`licenses\THIRD_PARTY_NOTICES.md`（一覧・著作権表示）、`LICENSES.md`、FFmpeg の `LICENSE.txt`、
  LGPL-2.1 / LGPL-3.0 / GPL-3.0 の全文（CI が gnu.org から取得）。アプリの「ヘルプ > ライセンス情報」からも表示できる。
- FFmpegのライセンス文、使用したビルドの configure オプション、対応するソースコード（または入手先）を同梱・提示する。
- 利用規約（EULA）で、FFmpeg部分の改変やデバッグのためのリバースエンジニアリングを禁止しない（LGPL-2.1 §6）。

## 5. コーデックの特許（ライセンスとは別問題）
- **H.264 / AAC** は特許プールの対象（Via LA 等）。ソフトのライセンスがLGPLでも特許の問題は別に存在する。
- **方針（Phase 9 で実装）**：H.264 エンコーダは実行時に次の順で試し、最初に開けたものを使う（`media::orderH264Encoders`）。
  1. GPU：`h264_nvenc`（NVIDIA）/ `h264_qsv`（Intel）/ `h264_amf`（AMD）。FFmpeg 側はLGPLのラッパーで、実際の符号化はドライバが行う
  2. `h264_mf`：Windows 10/11 標準の Media Foundation エンコーダ
  3. `libopenh264`：FFmpeg ビルドに含まれる場合のみ（BSD-2）
  4. `libx264`：**FFmpeg が GPL ビルドのときだけ**候補にする（開発環境用）。配布する LGPL 版の FFmpeg には含まれないため、製品では使われない
  - 書き出し画面とテストで、LGPL ビルドでは x264 が候補に入らないことを確認している。
  - AAC は FFmpeg 内蔵の `aac` エンコーダ（LGPL）。`libfdk_aac` は nonfree のため使わない。
- **特許は未確認事項**：Media Foundation や GPU ドライバのエンコーダは、OS・ドライバ側で特許料が処理されているとされることが多いが、
  アプリの販売形態によって扱いが変わる可能性がある。OpenH264 は Cisco 配布のバイナリを使う場合に限り Cisco が特許料を負担する（自前ビルドは対象外）。
  **商用配布の前に、専門家（弁理士・弁護士）に確認すること。**
- 将来、特許フリーの出力形式（AV1 / VP9 / Opus、WebM）も選択肢として提供する。
