"""アドオンの設定: 変換の道具の場所。"""

import bpy
from bpy.props import StringProperty

from . import tools


class DxLibEditorPreferences(bpy.types.AddonPreferences):
    bl_idname = __package__

    tools_folder: StringProperty(
        name="DxLibEditor のフォルダ",
        description="dxlibeditor-cli.exe と DxLibEditor.exe のあるフォルダ。空なら、アドオンに入っているものを使う",
        subtype="DIR_PATH",
    )

    def draw(self, context):
        layout = self.layout
        layout.prop(self, "tools_folder")
        column = layout.column(align=True)
        for name in (tools.CLI_NAME, tools.EDITOR_NAME):
            path = tools.find(name)
            column.label(text=f"{name}: {path or '見つかりません'}", icon="CHECKMARK" if path else "ERROR")


def register():
    bpy.utils.register_class(DxLibEditorPreferences)


def unregister():
    bpy.utils.unregister_class(DxLibEditorPreferences)
