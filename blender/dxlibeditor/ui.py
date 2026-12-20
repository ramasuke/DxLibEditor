"""3D ビューのサイドバー (N) の「DxLib」のタブ。"""

import os
import unicodedata

import bpy

from . import checks, exporter, operators, tools


def _wrap(text, width):
    """全角を 2 文字分として、width 文字分ずつに分ける。"""
    lines = []
    line = ""
    used = 0
    for char in text:
        size = 2 if unicodedata.east_asian_width(char) in "WF" else 1
        if used + size > width and line:
            lines.append(line)
            line, used = "", 0
        line += char
        used += size
    if line:
        lines.append(line)
    return lines


def _label_lines(layout, context, text, icon="NONE"):
    scale = max(context.preferences.system.ui_scale, 0.5)
    width = max(20, int(context.region.width / (7.0 * scale)) - 4)
    column = layout.column(align=True)
    for i, line in enumerate(_wrap(text, width)):
        column.label(text=line, icon=icon if i == 0 else "BLANK1")


class DXLIB_UL_issues(bpy.types.UIList):
    def draw_item(self, context, layout, data, item, icon, active_data, active_property, index):
        icon = "ERROR" if item.severity == checks.WARNING else "INFO"
        layout.label(text=item.message, icon=icon)


class DxLibPanel:
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "DxLib"


class VIEW3D_PT_dxlib(DxLibPanel, bpy.types.Panel):
    bl_label = "DX ライブラリ (.mv1)"

    def draw(self, context):
        layout = self.layout
        settings = context.scene.dxlib_export
        layout.prop(settings, "filepath", text="")
        output = exporter.default_output(context, settings)
        if not settings.filepath:
            layout.label(text=os.path.basename(output) if output else "書き出すときに場所を聞きます")
        operators.draw_settings(layout, settings)
        row = layout.row(align=True)
        row.scale_y = 1.4
        row.operator("dxlib.check", icon="VIEWZOOM")
        row.operator("dxlib.export", icon="EXPORT")
        if not tools.find(tools.CLI_NAME):
            layout.label(text=f"{tools.CLI_NAME} が見つかりません", icon="ERROR")


class VIEW3D_PT_dxlib_issues(DxLibPanel, bpy.types.Panel):
    bl_label = ".mv1 で変わるところ"
    bl_parent_id = "VIEW3D_PT_dxlib"

    def draw_header(self, context):
        issues = context.window_manager.dxlib_issues
        warnings = sum(1 for i in issues if i.severity == checks.WARNING)
        if warnings:
            self.layout.label(text=str(warnings), icon="ERROR")

    def draw(self, context):
        layout = self.layout
        wm = context.window_manager
        if not wm.dxlib_checked:
            layout.label(text="「確かめる」か「書き出す」で調べます")
            return
        if wm.dxlib_summary:
            _label_lines(layout, context, wm.dxlib_summary)
        if not wm.dxlib_issues:
            return
        layout.template_list(
            "DXLIB_UL_issues", "", wm, "dxlib_issues", wm, "dxlib_issue_index", rows=4
        )
        if 0 <= wm.dxlib_issue_index < len(wm.dxlib_issues):
            issue = wm.dxlib_issues[wm.dxlib_issue_index]
            box = layout.box()
            _label_lines(box, context, issue.message)
            if issue.object_name or issue.material_name:
                box.operator("dxlib.select_issue", icon="RESTRICT_SELECT_OFF").index = (
                    wm.dxlib_issue_index
                )


class VIEW3D_PT_dxlib_editor(DxLibPanel, bpy.types.Panel):
    bl_label = "DxLibEditor"
    bl_parent_id = "VIEW3D_PT_dxlib"
    bl_options = {"DEFAULT_CLOSED"}

    def draw(self, context):
        layout = self.layout
        settings = context.scene.dxlib_export
        _label_lines(
            layout,
            context,
            "DX ライブラリでの本当の見た目を見ながら、トゥーン・輪郭線・描き方などを直せます。"
            "直しは書き出しにもかかります。",
        )
        row = layout.row()
        row.scale_y = 1.4
        row.operator("dxlib.send_to_editor", icon="HIDE_OFF")
        layout.prop(settings, "send_on_save")
        layout.prop(settings, "recipe_path", text="直し")
        recipe = exporter.recipe_path(settings)
        if recipe is None:
            layout.label(text=".blend を保存すると、隣に直しを残せます", icon="INFO")
        elif os.path.isfile(recipe):
            layout.label(text=os.path.basename(recipe), icon="CHECKMARK")
        else:
            layout.label(text="DxLibEditor で保存すると作られます", icon="INFO")
        if not tools.find(tools.EDITOR_NAME):
            layout.label(text=f"{tools.EDITOR_NAME} が見つかりません", icon="ERROR")


classes = (DXLIB_UL_issues, VIEW3D_PT_dxlib, VIEW3D_PT_dxlib_issues, VIEW3D_PT_dxlib_editor)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)


def unregister():
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)
