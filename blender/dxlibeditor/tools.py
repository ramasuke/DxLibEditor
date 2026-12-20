"""dxlibeditor-cli.exe と DxLibEditor.exe を見つけて呼ぶ。"""

import json
import os
import shutil
import subprocess
import time

import bpy

CLI_NAME = "dxlibeditor-cli.exe"
EDITOR_NAME = "DxLibEditor.exe"
# 開発やテストで、ビルドしたフォルダを指すとき。
FOLDER_VARIABLE = "DXLIBEDITOR_BIN"


class ToolError(Exception):
    pass


def addon_folder():
    return os.path.dirname(os.path.abspath(__file__))


def preferences():
    addon = bpy.context.preferences.addons.get(__package__)
    return addon.preferences if addon is not None else None


def configured_folder():
    prefs = preferences()
    if prefs is not None and prefs.tools_folder:
        return bpy.path.abspath(prefs.tools_folder)
    return ""


# 画面を描くたびに探さないように、少しの間だけ覚えておく。
_found = {}


def find(name):
    """設定のフォルダ → 環境変数 → アドオンに入っているもの → PATH の順に探す。"""
    folders = (configured_folder(), os.environ.get(FOLDER_VARIABLE, ""), os.path.join(addon_folder(), "bin"))
    key = (name, folders)
    cached = _found.get(key)
    if cached is not None and time.monotonic() - cached[0] < 2.0:
        return cached[1]
    path = next(
        (os.path.join(f, name) for f in folders if f and os.path.isfile(os.path.join(f, name))),
        None,
    )
    path = path or shutil.which(os.path.splitext(name)[0]) or ""
    _found[key] = (time.monotonic(), path)
    return path


def require(name):
    path = find(name)
    if not path:
        raise ToolError(
            f"{name} が見つかりません。アドオンの設定で、DxLibEditor のフォルダを選んでください"
        )
    return path


def _hidden_window():
    return subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0


def convert(glb, output, recipe=None, content="all", source_scale=1.0, timeout=600):
    """glb を .mv1 にする。dxlibeditor-cli の 1 件分の結果 (辞書) を返す。

    recipe が None なら、直しのファイルを使わない。source_scale は glb の単位を変える倍率で、
    直しの大きさはこの上にかかる。
    """
    args = [require(CLI_NAME), "convert", glb, "-o", output, "--json", "--content", content]
    args += ["--recipe", recipe] if recipe else ["--no-recipe"]
    args += ["--source-scale", repr(float(source_scale))]
    try:
        done = subprocess.run(
            args, capture_output=True, timeout=timeout, creationflags=_hidden_window()
        )
    except subprocess.TimeoutExpired:
        raise ToolError(f"変換が {timeout} 秒で終わりませんでした") from None
    except OSError as error:
        raise ToolError(f"{CLI_NAME} を動かせませんでした: {error}") from None
    stdout = done.stdout.decode("utf-8", "replace")
    stderr = done.stderr.decode("utf-8", "replace").strip()
    try:
        results = json.loads(stdout)
    except ValueError:
        raise ToolError(stderr or stdout.strip() or f"{CLI_NAME} が終わりの値 {done.returncode} で止まりました") from None
    if not results:
        raise ToolError(stderr or "変換の結果がありません")
    result = results[0]
    if "error" in result:
        raise ToolError(result["error"])
    return result


def open_editor(model, recipe=None, source_scale=1.0):
    """DxLibEditor でモデルを開く。開いたプロセスを返す。"""
    args = [require(EDITOR_NAME), "--source-scale", repr(float(source_scale))]
    if recipe:
        args += ["--recipe", recipe]
    # 古い DxLibEditor は知らないオプションも、最後の引数をモデルとして開くので、モデルを最後に置く。
    args.append(model)
    try:
        return subprocess.Popen(args, cwd=os.path.dirname(model))
    except OSError as error:
        raise ToolError(f"{EDITOR_NAME} を動かせませんでした: {error}") from None
