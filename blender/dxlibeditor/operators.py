"""書き出す・確かめる・DxLibEditor で見る。"""

import os

import bpy
from bpy.app.handlers import persistent
from bpy.props import IntProperty, StringProperty
from bpy_extras.io_utils import ExportHelper

from . import checks, exporter, properties, tools


def _summary_of(issues):
    warnings = sum(1 for i in issues if i.severity == checks.WARNING)
    infos = len(issues) - warnings
    if not issues:
        return "気になるところはありません"
    return f"注意 {warnings} 件、お知らせ {infos} 件"


def _show_popup(context, title, issues):
    """書き出したあとに、注意を窓で見せる。ウィンドウの無いとき (バックグラウンド) は出さない。"""
    if bpy.app.background or context.window_manager.windows is None:
        return
    warnings = [i for i in issues if i.severity == checks.WARNING]

    def draw(menu, _context):
        layout = menu.layout
        for issue in warnings[:12]:
            layout.label(text=issue.message, icon="ERROR")
        if len(warnings) > 12:
            layout.label(text=f"ほか {len(warnings) - 12} 件 (サイドバーの「DxLib」で見られます)")

    context.window_manager.popup_menu(draw, title=title, icon="ERROR")


def run_export(operator, context, output):
    settings = context.scene.dxlib_export
    try:
        result = exporter.export_mv1(context, settings, output)
    except tools.ToolError as error:
        operator.report({"ERROR"}, str(error))
        return {"CANCELLED"}
    name = os.path.basename(result.output)
    summary = f"{name} を書き出しました ({result.size / 1024:.1f} KB、{_summary_of(result.issues)})"
    properties.store_issues(context, result.issues, summary)
    if result.warnings:
        operator.report({"WARNING"}, summary)
        _show_popup(context, f"{name}: .mv1 で変わるところがあります", result.issues)
    else:
        operator.report({"INFO"}, summary)
    return {"FINISHED"}


def _store_path(settings, path):
    """書き出し先を、.blend からの相対パスで覚える (ドライブが違えば、そのまま)。"""
    try:
        settings.filepath = bpy.path.relpath(path) if bpy.data.filepath else path
    except ValueError:
        settings.filepath = path


def draw_settings(layout, settings):
    column = layout.column()
    column.use_property_split = True
    column.use_property_decorate = False
    column.prop(settings, "use_selection")
    column.prop(settings, "use_visible")
    column.prop(settings, "apply_modifiers")
    column.prop(settings, "animations")
    column.prop(settings, "content")
    column.prop(settings, "vertex_colors")
    column.prop(settings, "unit_scale")
    column.prop(settings, "use_recipe")


class EXPORT_SCENE_OT_dxlib_mv1(bpy.types.Operator, ExportHelper):
    """DX ライブラリのモデル (.mv1) に書き出す"""

    bl_idname = "export_scene.dxlib_mv1"
    bl_label = "DX ライブラリ (.mv1) に書き出す"
    bl_options = {"REGISTER"}

    filename_ext = ".mv1"
    filter_glob: StringProperty(default="*.mv1", options={"HIDDEN"})

    def invoke(self, context, event):
        settings = context.scene.dxlib_export
        self.filepath = exporter.default_output(context, settings) or (
            exporter.model_stem(context, settings) + ".mv1"
        )
        issues = checks.collect(context, settings)
        properties.store_issues(context, issues, _summary_of(issues))
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def draw(self, context):
        layout = self.layout
        draw_settings(layout, context.scene.dxlib_export)
        issues = context.window_manager.dxlib_issues
        warnings = [i for i in issues if i.severity == checks.WARNING]
        box = layout.box()
        box.label(text=_summary_of(issues) if issues else "気になるところはありません",
                  icon="ERROR" if warnings else "CHECKMARK")
        for issue in warnings[:6]:
            box.label(text=issue.message)
        if len(warnings) > 6:
            box.label(text=f"ほか {len(warnings) - 6} 件")

    def execute(self, context):
        _store_path(context.scene.dxlib_export, self.filepath)
        return run_export(self, context, self.filepath)


class DXLIB_OT_export(bpy.types.Operator):
    """設定の書き出し先に .mv1 を書き出す (決まっていなければ、場所を聞く)"""

    bl_idname = "dxlib.export"
    bl_label = "書き出す"

    def execute(self, context):
        settings = context.scene.dxlib_export
        output = exporter.default_output(context, settings)
        if not output:
            return bpy.ops.export_scene.dxlib_mv1("INVOKE_DEFAULT")
        return run_export(self, context, output)


class DXLIB_OT_check(bpy.types.Operator):
    """書き出す前に、.mv1 に入らないものを調べる"""

    bl_idname = "dxlib.check"
    bl_label = "確かめる"

    def execute(self, context):
        issues = checks.collect(context, context.scene.dxlib_export)
        summary = _summary_of(issues)
        properties.store_issues(context, issues, summary)
        warned = any(i.severity == checks.WARNING for i in issues)
        self.report({"WARNING"} if warned else {"INFO"}, summary)
        return {"FINISHED"}


class DXLIB_OT_send_to_editor(bpy.types.Operator):
    """DxLibEditor で、DX ライブラリでの本当の見た目を見る。開いている間は、送るたびに読み直す"""

    bl_idname = "dxlib.send_to_editor"
    bl_label = "DxLibEditor で見る"

    def execute(self, context):
        settings = context.scene.dxlib_export
        try:
            _, opened = exporter.send_to_editor(context, settings)
        except tools.ToolError as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}
        issues = checks.collect(context, settings)
        properties.store_issues(context, issues, _summary_of(issues))
        if opened and not bpy.data.filepath:
            self.report({"WARNING"}, ".blend を保存していないので、DxLibEditor での直しは一時フォルダに残ります")
        else:
            self.report({"INFO"}, "DxLibEditor を開きました" if opened else "DxLibEditor に送りました")
        return {"FINISHED"}


class DXLIB_OT_select_issue(bpy.types.Operator):
    """この注意のオブジェクトを選ぶ"""

    bl_idname = "dxlib.select_issue"
    bl_label = "選ぶ"
    bl_options = {"REGISTER", "UNDO"}

    index: IntProperty()

    def execute(self, context):
        issues = context.window_manager.dxlib_issues
        if not 0 <= self.index < len(issues):
            return {"CANCELLED"}
        issue = issues[self.index]
        obj = bpy.data.objects.get(issue.object_name)
        if obj is None and issue.material_name:
            obj = next(
                (
                    o
                    for o in context.view_layer.objects
                    if any(s.material and s.material.name == issue.material_name for s in o.material_slots)
                ),
                None,
            )
        if obj is None or obj.name not in context.view_layer.objects:
            self.report({"WARNING"}, "選べるオブジェクトがありません")
            return {"CANCELLED"}
        if context.mode != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")
        for other in context.selected_objects:
            other.select_set(False)
        obj.select_set(True)
        context.view_layer.objects.active = obj
        if issue.material_name:
            index = obj.material_slots.find(issue.material_name)
            if index >= 0:
                obj.active_material_index = index
        return {"FINISHED"}


@persistent
def send_on_save(_file):
    context = bpy.context
    scene = getattr(context, "scene", None)
    if scene is None or not scene.dxlib_export.send_on_save:
        return
    settings = scene.dxlib_export
    glb = exporter.preview_glb(context, settings)
    if not exporter.editor_running(glb):
        return
    try:
        exporter.write_glb(context, settings, glb)
    except tools.ToolError as error:
        print(f"DxLibEditor: 送れませんでした: {error}")


def menu_export(menu, _context):
    menu.layout.operator(EXPORT_SCENE_OT_dxlib_mv1.bl_idname, text="DX ライブラリ (.mv1)")


classes = (
    EXPORT_SCENE_OT_dxlib_mv1,
    DXLIB_OT_export,
    DXLIB_OT_check,
    DXLIB_OT_send_to_editor,
    DXLIB_OT_select_issue,
)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.TOPBAR_MT_file_export.append(menu_export)
    bpy.app.handlers.save_post.append(send_on_save)


def unregister():
    if send_on_save in bpy.app.handlers.save_post:
        bpy.app.handlers.save_post.remove(send_on_save)
    bpy.types.TOPBAR_MT_file_export.remove(menu_export)
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)
