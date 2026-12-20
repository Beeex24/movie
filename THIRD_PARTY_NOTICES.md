# サードパーティ製ソフトウェアのライセンス表記

Destiny は次のソフトウェアを利用しています。各ライセンスの全文は、配布物の `licenses` フォルダにあります。
（このファイルは配布物に同梱されます。依存関係を変えたときは必ず更新してください。管理方針は LICENSES.md。）

## Qt 6
- ライセンス：GNU Lesser General Public License v3（LGPL-3.0）
- 利用方法：動的リンク（Qt の DLL を同梱）。DLL を差し替えて動かすことができます。
- ソースコード：https://download.qt.io/official_releases/qt/
- Copyright (C) The Qt Company Ltd. and other contributors.

## FFmpeg
- ライセンス：GNU Lesser General Public License v2.1 以降（LGPL-2.1-or-later）。`--enable-gpl` / `--enable-nonfree` を含まないビルドを使用
- 利用方法：動的リンク（avformat / avcodec / avutil / swscale / swresample の DLL を同梱）
- 使用したビルド：BtbN/FFmpeg-Builds の LGPL shared ビルド（バージョンと configure の内容は「Destinyについて」およびログに表示）
- ソースコード：https://ffmpeg.org/download.html （使用したリビジョンは https://github.com/BtbN/FFmpeg-Builds のリリースに記載）
- FFmpeg は FFmpeg 開発者の商標です。Copyright (C) the FFmpeg developers.

## nlohmann/json 3.11
- ライセンス：MIT License
- Copyright (c) 2013-2023 Niels Lohmann

  Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
  documentation files (the "Software"), to deal in the Software without restriction, including without limitation
  the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
  permit persons to whom the Software is furnished to do so, subject to the following conditions:
  The above copyright notice and this permission notice shall be included in all copies or substantial portions of
  the Software.
  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.

## miniaudio 0.11.21
- ライセンス：Unlicense（パブリックドメイン相当）または MIT No Attribution を選択可。Destiny は MIT-0 として利用
- Copyright 2025 David Reid（表記の義務はありませんが、記録として掲載します）

## Lua 5.4.7
- 用途：カスタムオブジェクトのスクリプトとエクスプレッション（third_party/lua にソースを同梱し、静的リンク）
- ライセンス：MIT License。全文は licenses/Lua-LICENSE.txt
- Copyright (C) 1994-2024 Lua.org, PUC-Rio.
  Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
  documentation files (the "Software"), to deal in the Software without restriction, including without limitation
  the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
  permit persons to whom the Software is furnished to do so, subject to the following conditions:
  The above copyright notice and this permission notice shall be included in all copies or substantial portions of
  the Software.
  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.

## アイコン
- すべて Destiny のために作成したもの（コードで描画）。外部の素材は使っていません。

## 実行時に使われる OS・ドライバの機能（同梱していません）
- Windows Media Foundation（H.264 エンコーダ、Windows に付属）
- NVIDIA NVENC / Intel Quick Sync Video / AMD AMF（各社のグラフィックスドライバに付属）
