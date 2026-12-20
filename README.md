# DxLibEditor

[English](README.en.md)

[DX ライブラリ](https://dxlib.xsrv.jp/)のモデル形式 `.mv1` を作って直せる、Windows 用のソフトです。FBX・glTF を変換するほか、形・骨・アニメーションも編集できます。画面・コマンド・[Blender のアドオン](#blender-から書き出す)から使えます。

![編集画面](docs/images/editor.png)

- **見たままで直せる**: プレビューは DX ライブラリで描いています。ゲームに出したときと同じ見え方のまま、色・テクスチャ・形・アニメーションを直せます。
- **直しが消えない**: 色・画像・大きさなどの直しは、元のモデルを変えずに `モデル名.dxe.json` に残ります。FBX を作り直しても、同じ直しが自動でかかります。
- **コマンドで変換できる**: フォルダごとまとめて変換できるので、ビルドの手順に組み込めます。

> [!NOTE]
> 個人が作っている非公式のツールです。DX ライブラリの作者の方とは関係ありません。DxLibEditor についての質問を、DX ライブラリの掲示板に書かないようお願いします。

## 使い方

1. [Releases](https://github.com/ramasuke/DxLibEditor/releases) から zip を落として展開し、`DxLibEditor.exe` を開きます。
2. モデルをウィンドウにドラッグします。試すだけなら `samples/robot.fbx` を使えます。
3. 右側のパネルで直し、`Ctrl+E` で `.mv1` に書き出します。形・骨・キーを編集したときは、`Ctrl+S` でプロジェクト (`.dxe`) に保存します。

<img src="docs/images/walk.gif" width="300" alt="付属のロボットが歩くアニメーション">

必要なもの: 64 ビットの Windows 10 / 11 と、Direct3D 11 が動くグラフィックス。

| 操作 | キー・マウス |
|---|---|
| 回す | 中ドラッグか右ドラッグ |
| 動かす | `Shift` を押しながら、中ドラッグか右ドラッグ |
| 近づく・離れる | ホイール |
| 全体が見える位置にする | `F` |
| 形の編集に入る・出る | `Tab` |
| 新しく作る | `Ctrl+N` |
| 開く / 保存 / 書き出す | `Ctrl+O` / `Ctrl+S` / `Ctrl+E` |
| 元に戻す / やり直す | `Ctrl+Z` / `Ctrl+Y` |

## できること

| | 内容 |
|---|---|
| 開く | FBX、glTF、GLB、`.mv1`。何も無いところからも作れます |
| 形 | 頂点・辺・面の編集、押し出し、ベベル、ループカット、スカルプト、形どうしの引く・足す |
| UV と色 | UV の展開と編集、頂点カラーを塗る、画像に直接塗る |
| マテリアル | 色、光沢、テクスチャのつなぎ直し、トゥーン、輪郭線、スフィアマップ、描画のブレンド |
| 画像 | 見つからない画像をフォルダからまとめて探す、PSD などを PNG に直す、アルファ用の画像 |
| 骨 | 骨の編集、ウェイトを塗る・写す、自動のウェイト |
| アニメ | 姿勢を付ける (IK)、タイムライン、カーブ、クリップの切り出しと分割、別のモデルから動きを移す |
| シェイプ | 表情などのモーフを作る・直す・動かす |
| 物理 | 剛体とジョイントを付けて、その場で揺らして見る |
| 書き出し | メッシュだけ・アニメーションだけ・両方、データの精度、書き出し先 |

くわしい一覧は[機能の一覧](docs/features.md)にあります。

見つからない画像、極端な大きさ、合計が 1 でないウェイト、真っ黒なアンビエントのように、ゲームに入れてから困りやすいことは「お知らせ」に出ます。多くはその場のボタンで直せます。

PMX の読み込みはできません。

## コマンドで使う

```
dxlibeditor-cli convert Player.fbx
dxlibeditor-cli convert Assets/Models -o Build/Models
dxlibeditor-cli convert Run.fbx --content animation
dxlibeditor-cli inspect Player.fbx --json
```

モデルの隣に `モデル名.dxe.json` があれば、画面で直した内容もかかります。1 つでも変換に失敗すると、終わりの値が 1 になります。ほかのオプションは `dxlibeditor-cli --help` で見られます。

ウィンドウは出ませんが、DX ライブラリがモデルを扱うのに Direct3D を使うので、GPU の無いサーバーでは動かないことがあります。

## Blender から書き出す

Blender 4.2 以降で使えるアドオンもあります。Blender の中から、そのまま `.mv1` に書き出せます。

1. [Releases](https://github.com/ramasuke/DxLibEditor/releases) から `DxLibEditor-blender-<版>-win64.zip` を落とします (展開はしません)。
2. Blender の「編集 → プリファレンス → アドオン」を開き、右上の「∨」の「ディスクからインストール…」で、その zip を選びます。
3. 「ファイル → エクスポート → DX ライブラリ (.mv1)」か、3D ビューのサイドバー (`N`) の「DxLib」のタブで書き出します。

<img src="docs/images/blender.png" width="300" alt="DxLib のタブ。.mv1 に入らないものの一覧が出ている">

変換の道具はアドオンに入っているので、ほかに入れるものはありません。動作は Blender 4.5.3 LTS で確かめています。

- **`.mv1` で変わるところを知らせる**: Blender ではできても `.mv1` に入らないもの (手続きテクスチャ、Mapping、モディファイアーで落ちるシェイプキー、ベンディボーン、Blender の剛体、マテリアルのアニメーション、マイナスの拡大など) を、書き出す前に一覧にします。一覧から、そのオブジェクトを選べます。
- **大きさ**: 既定では、Blender の 1 m を 100 にします (Blender から FBX で書き出したときと同じ)。
- **DxLibEditor で見る**: DX ライブラリでの本当の見た目を DxLibEditor で開きます。開いている間は、`.blend` を保存するたびに送り直します。DxLibEditor で付けたトゥーン・輪郭線・描き方などの直しは `.blend の名前.dxe.json` に残り、Blender からの書き出しにもかかります。

## 直しのファイル

`モデル名.dxe.json` は、変えた項目だけが入る JSON です。手で書いても、ほかのツールから作ってもかまいません。`.mv1` を直したときは `モデル名.mv1.dxe.json` になります。

```json
{
  "format": "dxlibeditor-recipe",
  "version": 1,
  "scale": 100.0,
  "fill_ambient": true,
  "materials": {
    "Body": { "diffuse": [1.0, 0.9, 0.8, 1.0], "double_sided": true }
  },
  "clips": {
    "Take 001": [
      { "name": "Idle", "start": 0, "end": 60 },
      { "name": "Run", "start": 61, "end": 90 }
    ]
  }
}
```

## `.mv1` の互換性

DX ライブラリ 3.25a で書き出します。3.24d で読み込めることも確かめています。

## ビルド

Visual Studio 2022 (C++ によるデスクトップ開発) と CMake 3.24 以上、Ninja が要ります。「x64 Native Tools Command Prompt」で動かしてください。

```
powershell -ExecutionPolicy Bypass -File scripts/fetch_dxlib.ps1
cmake --preset release
cmake --build --preset release
ctest --preset release
```

`fetch_dxlib.ps1` は、DX ライブラリを公式サイトから `external/` に落とします (約 220 MB)。リポジトリには入っていません。

配布用の zip は `cmake --build --preset release --target package`、Blender のアドオンの zip は `--target blender_addon` で `build/release/package/` にできます。Blender が入っていれば、`ctest` でアドオンのテストも動きます。

`.mv1` をどう作っているかは[技術メモ](docs/technical-notes.md)にまとめました。

## ライセンス

[MIT License](LICENSE)。使っているソフトウェアの表記は [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt) にあります。

DX Library Copyright (C) 2001-2026 Takumi Yamada.
