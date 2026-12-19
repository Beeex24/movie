# Destiny（仮称）

AviUtlのようなオブジェクト単位の自由な編集と拡張性を、現代的なUI・安定性で実現することを目指す
Windows向けネイティブ動画編集ソフトです。

> **現在の状態：Phase 10（完成度向上・配布準備）とエフェクト拡充の Phase 7（最適化）、カメラ制御の Phase 8（最適化と安定化）まで完了。Windows 実機での確認待ち**
> 素材の読み込み、タイムライン編集、Undo/Redo、保存と読み込み、プレビューと映像の再生、オブジェクトの配置・拡大縮小・回転・不透明度・フェード、
> テキストの書式設定（プレビュー上での直接操作とプロパティパネル）が動きます。
> 音声の再生（音量・フェード・トラック音量・波形表示）にも対応しました。
> エフェクト（色調補正・ぼかし・シャープ・クロップ・拡大縮小・回転・フェード・音量調整）にも対応しました。
> キーフレーム（位置・拡大率・回転・不透明度・音量・エフェクトの数値、5種類の補間）にも対応しました。
> MP4（H.264 / AAC）への書き出しにも対応しました（Windows のエンコーダでの動作は未確認）。
> 自動保存と復元、バックアップ、ショートカットの変更、NVENC の詳細設定、インストーラの作成手順も用意しました。未実装の機能は、画面上で「未実装」と明示しています。
> エフェクトの共通基盤（検索つきの追加画面、複製・並べ替え・折りたたみ・初期値に戻す・プリセット、パラメータ UI の自動生成）を整えました。
> 色調系エフェクト（色調変更・単色化・色反転・色ずれ・特定色域変換、色調補正の RGB・色温度・色合い）を追加しました。
> ブラー系エフェクト（放射ブラー・モーションブラー・レンズブラー・方向ブラー・凸エッジ、ぼかし・シャープの拡張）と、プレビュー上での中心点の操作を追加しました。
> 変形系エフェクト（ラスター・モザイク・振動、拡大縮小・回転の中心と補間）を追加しました。
> 光・特殊演出のエフェクト（グロー・発光・拡散・フラッシュ・ワイプ）を追加しました。
> シーンチェンジ（フェード・クロスフェード・ワイプ・マスク）と演出系エフェクト（画像ループ・RGBずれ・チャンネル分離）を追加しました。
> エフェクトの最適化：結果のキャッシュ、再生中の軽量表示、GPU（OpenGL）での処理（実験的）、処理エラーへの対策を追加しました。
> 拡張描画（3D）：オブジェクトを奥行き（Z）と X・Y・Z 軸の回転で 3D 空間に置き、透視投影で描けるようになりました奥行きで前後が決まり、交差も正しく描けます。カメラ制御オブジェクトで位置・向き・ズーム・注視点を決め、撮影するレイヤーを指定できます。プレビューでカメラを直接操作でき、3D のオブジェクトは Gizmo で動かせます。カメラの動きはキーフレーム（なめらか・ベジェ曲線などの補間）で作れます。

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
- [docs/EFFECTS.md](docs/EFFECTS.md) — エフェクトシステムの設計とエフェクトの追加方法
- [docs/CAMERA.md](docs/CAMERA.md) — カメラ制御・拡張描画（3D）の仕様（座標系・対象レイヤーの規則）と進み具合
- [CHANGELOG.md](CHANGELOG.md)

## ライセンス

本体のライセンスは未決定です（商用配布を想定）。依存ライブラリの条件は [LICENSES.md](LICENSES.md) を参照してください。
