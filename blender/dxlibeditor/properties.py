"""シーンに残す書き出しの設定と、確かめた結果の一覧。"""

import bpy
from bpy.props import (
    BoolProperty,
    CollectionProperty,
    EnumProperty,
    FloatProperty,
    IntProperty,
    StringProperty,
)


class DxLibExportSettings(bpy.types.PropertyGroup):
    filepath: StringProperty(
        name="書き出し先",
        description="書き出す .mv1。空なら「.blend の名前.mv1」",
        subtype="FILE_PATH",
    )
    use_selection: BoolProperty(name="選んだものだけ", default=False)
    use_visible: BoolProperty(name="見えているものだけ", default=True)
    apply_modifiers: BoolProperty(
        name="モディファイアーをかける",
        description="アーマチュア以外のモディファイアーをかけた形で書き出す。シェイプキーのあるメッシュでは、シェイプキーが落ちる",
        default=True,
    )
    animations: EnumProperty(
        name="アニメーション",
        items=[
            ("ACTIONS", "アクションごと", "アクション 1 つを、.mv1 のアニメーション 1 つにする"),
            ("ACTIVE_ACTIONS", "今のアクションだけ", "オブジェクトに付いているアクションだけを書き出す"),
            ("NLA_TRACKS", "NLA のトラックごと", "NLA のトラック 1 本を、アニメーション 1 つにする"),
            ("NONE", "書き出さない", "形と骨だけ"),
        ],
        default="ACTIONS",
    )
    content: EnumProperty(
        name="中身",
        items=[
            ("all", "形とアニメ", ""),
            ("mesh", "形だけ", "アニメーションを入れない"),
            ("animation", "アニメだけ", "ほかのモデルに付けて使うアニメーションだけの .mv1"),
        ],
        default="all",
    )
    vertex_colors: EnumProperty(
        name="頂点カラー",
        items=[
            ("MATERIAL", "マテリアルで使うもの", "マテリアルの「カラー属性」ノードで使っている色だけ"),
            ("ACTIVE", "選んでいる色の属性", "マテリアルで使っていなくても、選んでいる色の属性を書き出す"),
            ("NONE", "書き出さない", ""),
        ],
        default="MATERIAL",
    )
    unit_scale: FloatProperty(
        name="大きさ (1 m を)",
        description="Blender の 1 m を、DX ライブラリでいくつにするか。100 なら、Blender から FBX で"
        "書き出したときと同じ大きさ。DxLibEditor で付けた大きさは、この上にかかる",
        default=100.0,
        min=1e-6,
        soft_min=0.01,
        soft_max=10000.0,
    )
    use_recipe: BoolProperty(
        name="直しのファイルを使う",
        description="DxLibEditor で付けた直し (トゥーン・輪郭線・描き方など) をかける",
        default=True,
    )
    recipe_path: StringProperty(
        name="直しのファイル",
        description="DxLibEditor の直し。空なら「.blend の名前.dxe.json」",
        subtype="FILE_PATH",
    )
    send_on_save: BoolProperty(
        name="保存したら送る",
        description="DxLibEditor で見ている間、.blend を保存するたびに送り直す",
        default=True,
    )


class DxLibIssue(bpy.types.PropertyGroup):
    severity: StringProperty()
    code: StringProperty()
    message: StringProperty()
    object_name: StringProperty()
    material_name: StringProperty()


def store_issues(context, issues, summary=""):
    wm = context.window_manager
    wm.dxlib_issues.clear()
    for issue in sorted(issues, key=lambda i: i.severity != "WARNING"):
        item = wm.dxlib_issues.add()
        item.severity = issue.severity
        item.code = issue.code
        item.message = issue.message
        item.object_name = issue.object_name
        item.material_name = issue.material_name
    wm.dxlib_issue_index = 0
    wm.dxlib_summary = summary
    wm.dxlib_checked = True


classes = (DxLibExportSettings, DxLibIssue)


def register():
    for cls in classes:
        bpy.utils.register_class(cls)
    bpy.types.Scene.dxlib_export = bpy.props.PointerProperty(type=DxLibExportSettings)
    bpy.types.WindowManager.dxlib_issues = CollectionProperty(type=DxLibIssue)
    bpy.types.WindowManager.dxlib_issue_index = IntProperty()
    bpy.types.WindowManager.dxlib_summary = StringProperty()
    bpy.types.WindowManager.dxlib_checked = BoolProperty()


def unregister():
    for name in ("dxlib_issues", "dxlib_issue_index", "dxlib_summary", "dxlib_checked"):
        delattr(bpy.types.WindowManager, name)
    del bpy.types.Scene.dxlib_export
    for cls in reversed(classes):
        bpy.utils.unregister_class(cls)
