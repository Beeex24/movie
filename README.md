# Destiny（仮称）

AviUtlのようなオブジェクト単位の自由な編集と拡張性を、現代的なUI・安定性で実現することを目指す
Windows向けネイティブ動画編集ソフトです。

> **現在の状態：Phase 10（完成度向上・配布準備）まで完了。Windows 実機での確認待ち**
> 素材の読み込み、タイムライン編集、Undo/Redo、保存と読み込み、プレビューと映像の再生、オブジェクトの配置・拡大縮小・回転・不透明度・フェード、
> テキストの書式設定（プレビュー上での直接操作とプロパティパネル）が動きます。
> 音声の再生（音量・フェード・トラック音量・波形表示）にも対応しました。
> エフェクト（色調補正・ぼかし・シャープ・クロップ・拡大縮小・回転・フェード・音量調整）にも対応しました。
> キーフレーム（位置・拡大率・回転・不透明度・音量・エフェクトの数値、5種類の補間）にも対応しました。
> MP4（H.264 / AAC）への書き出しにも対応しました（Windows のエンコーダでの動作は未確認）。
> 自動保存と復元、バックアップ、ショートカットの変更、NVENC の詳細設定、インストーラの作成手順も用意しました。未実装の機能は、画面上で「未実装」と明示しています。

「Destiny」は開発用の仮称です（0.6.0 までは「Kumiki」）。正式名称は商標調査のうえで決定します。

## 技術構成

| 項目 | 採用 |
|---|---|
| 言語 | C++20 |
| GUI | Qt 6（Widgets）— Windows配布は Qt 6.8 LTS を想定 |
| 動画・音声 | FFmpeg（**LGPLビルドのみ**、動的リンク） |
| 音声出力 | miniaudio（Unlicense / MIT-0、Windows では WASAPI） |
| ビルド | CMake 3.24+ / Ninja / MSVC 2022 |
| テスト | Catch2 v3 |
| 対象OS | Windows 10 / 11（x64） |

## ビルド

詳細な手順は [DEVELOPMENT.md](DEVELOPMENT.md) を参照してください。

```powershell
# Visual Studio 2022 の "x64 Native Tools Command Prompt" で
set QT_ROOT=C:\Qt\6.8.3\msvc2022_64
set FFMPEG_ROOT=C:\dev\ffmpeg-lgpl-shared
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
build\windows-msvc-debug\bin\Destiny.exe
```

## ドキュメント

- [ARCHITECTURE.md](ARCHITECTURE.md) — モジュール構成・時間管理・設計判断
- [ROADMAP.md](ROADMAP.md) — Phase別の計画と完成条件
- [DEVELOPMENT.md](DEVELOPMENT.md) — 環境構築・ビルド・開発状況
- [LICENSES.md](LICENSES.md) — 依存ライブラリのライセンスと配布条件
- [docs/FFMPEG.md](docs/FFMPEG.md) — FFmpegの構成・配布方法・注意点
- [docs/PROJECT_FORMAT.md](docs/PROJECT_FORMAT.md) — プロジェクトファイル（.destiny）の形式
- [CHANGELOG.md](CHANGELOG.md)

## ライセンス

本体のライセンスは未決定です（商用配布を想定）。依存ライブラリの条件は [LICENSES.md](LICENSES.md) を参照してください。
