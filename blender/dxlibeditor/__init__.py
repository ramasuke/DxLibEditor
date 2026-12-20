"""DxLibEditor の Blender アドオン: Blender から DX ライブラリのモデル (.mv1) を書き出す。

Blender の glTF の書き出しで glb にしてから、DxLibEditor の dxlibeditor-cli で .mv1 にする。
書き出す前に、Blender ではできても .mv1 に入らないものを調べて知らせる (checks.py)。
"""

from . import operators, preferences, properties, ui

_modules = (properties, preferences, operators, ui)


def register():
    for module in _modules:
        module.register()


def unregister():
    for module in reversed(_modules):
        module.unregister()
