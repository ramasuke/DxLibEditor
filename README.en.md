# DxLibEditor

[日本語](README.md)

A Windows tool for making and fixing `.mv1` files, the model format of the [DX Library](https://dxlib.xsrv.jp/). It converts FBX and glTF models, and can also edit meshes, bones and animation. Use it from its editor window, the command line or the [Blender add-on](#blender-add-on).

![Editor window](docs/images/editor.png)

- **What you see is what you get**: the preview is drawn with the DX Library, so colors, textures, shapes and animation look the same as in your game.
- **Fixes are kept**: fixes to colors, images, scale and the like are saved to `<model>.dxe.json`, and the source file is never changed. Export the FBX again and the same fixes are applied.
- **Works in a build**: the command line tool converts whole folders.

> [!NOTE]
> This is an unofficial, personal project. It is not related to the author of the DX Library. The editor window is in Japanese only for now.

## Getting started

1. Download the zip from [Releases](https://github.com/ramasuke/DxLibEditor/releases), extract it and open `DxLibEditor.exe`.
2. Drop a model on the window. `samples/robot.fbx` is there to try.
3. Edit it in the panels on the right and press `Ctrl+E` to write the `.mv1`. After editing the mesh, bones or keys, `Ctrl+S` saves a project file (`.dxe`).

<img src="docs/images/walk.gif" width="300" alt="The sample robot walking">

You need 64-bit Windows 10 or 11 and a GPU that supports Direct3D 11.

| Action | Input |
|---|---|
| Orbit | middle or right drag |
| Pan | `Shift` + middle or right drag |
| Zoom | wheel |
| Frame the model | `F` |
| Enter or leave mesh editing | `Tab` |
| New | `Ctrl+N` |
| Open / save / export | `Ctrl+O` / `Ctrl+S` / `Ctrl+E` |
| Undo / redo | `Ctrl+Z` / `Ctrl+Y` |

## Features

| | |
|---|---|
| Open | FBX, glTF, GLB and `.mv1`, or start from nothing |
| Mesh | editing vertices, edges and faces, extrude, bevel, loop cut, sculpting, booleans |
| UV and color | unwrapping and editing UVs, painting vertex colors, painting on textures |
| Materials | colors, specular power, reassigning textures, toon, outline, sphere maps, blending |
| Images | finding missing images in a folder, converting PSD and others to PNG, separate alpha images |
| Bones | editing bones, painting and copying weights, automatic weights |
| Animation | posing with IK, timeline, curves, trimming and splitting clips, moving motion from another model |
| Shapes | making, fixing and animating morphs |
| Physics | rigid bodies and joints, with a live preview |
| Export | mesh only, animation only or both, data precision, output path |

See the [full list](docs/features.md) (Japanese).

Problems that usually show up only in the game, such as missing images, extreme sizes, weights that do not add up to 1 or black ambient colors, are listed while you edit. Most of them have a button that fixes them.

Loading PMX is not supported.

## Command line

```
dxlibeditor-cli convert Player.fbx
dxlibeditor-cli convert Assets/Models -o Build/Models
dxlibeditor-cli convert Run.fbx --content animation
dxlibeditor-cli inspect Player.fbx --json
```

If `<model>.dxe.json` is next to the model, the fixes you made in the editor are applied. The exit code is 1 if any model fails.

No window is shown, but the DX Library needs Direct3D to handle models, so it may not run on servers without a GPU.

## Blender add-on

An add-on for Blender 4.2 or later exports `.mv1` files straight from Blender.

1. Download `DxLibEditor-blender-<version>-win64.zip` from [Releases](https://github.com/ramasuke/DxLibEditor/releases). Do not unzip it.
2. In Blender, open Edit → Preferences → Add-ons, and choose the zip with "Install from Disk…" in the menu at the top right.
3. Export with File → Export → DX ライブラリ (.mv1), or from the "DxLib" tab in the sidebar (`N`) of the 3D Viewport.

<img src="docs/images/blender.png" width="300" alt="The DxLib tab listing what .mv1 cannot keep">

The converter is included in the add-on, so nothing else has to be installed. It has been tested with Blender 4.5.3 LTS. The add-on's interface is in Japanese.

- **Lists what `.mv1` cannot keep**: before exporting, it lists what works in Blender but does not survive in `.mv1`, such as procedural textures, Mapping nodes, shape keys dropped by modifiers, bendy bones, Blender rigid bodies, material animation and negative scale. Each entry can select its object.
- **Scale**: by default, 1 m in Blender becomes 100, the same as exporting FBX from Blender.
- **Preview in DxLibEditor**: opens the model in DxLibEditor to show how the DX Library really draws it, and sends it again every time you save the `.blend`. Toon, outline and blend settings made in DxLibEditor are kept in `<blend name>.dxe.json` and are applied when you export from Blender.

## Compatibility

Files are written with DX Library 3.25a. Loading them with 3.24d has also been checked.

## Building

You need Visual Studio 2022 (Desktop development with C++), CMake 3.24 or later and Ninja. Run these in the x64 Native Tools Command Prompt.

```
powershell -ExecutionPolicy Bypass -File scripts/fetch_dxlib.ps1
cmake --preset release
cmake --build --preset release
ctest --preset release
```

`fetch_dxlib.ps1` downloads the DX Library from its official site to `external/` (about 220 MB). It is not part of this repository.

`cmake --build --preset release --target package` makes the release zip, and `--target blender_addon` makes the Blender add-on zip, both in `build/release/package/`. If Blender is installed, `ctest` also tests the add-on.

[Technical notes](docs/technical-notes.md) (Japanese) describe how the `.mv1` files are made.

## License

[MIT License](LICENSE). Notices for the software it uses are in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

DX Library Copyright (C) 2001-2026 Takumi Yamada.
