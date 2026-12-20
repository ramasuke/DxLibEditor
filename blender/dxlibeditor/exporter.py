"""Blender のシーンを glb にして、dxlibeditor-cli で .mv1 にする。"""

import hashlib
import os
import tempfile
import time

import addon_utils
import bpy

from . import checks, tools


def model_stem(context, settings):
    if settings.filepath:
        return os.path.splitext(os.path.basename(bpy.path.abspath(settings.filepath)))[0]
    if bpy.data.filepath:
        return os.path.splitext(os.path.basename(bpy.data.filepath))[0]
    return bpy.path.clean_name(context.scene.name) or "model"


def default_output(context, settings):
    """書き出し先の既定。保存していない .blend なら空。"""
    if settings.filepath:
        return bpy.path.abspath(settings.filepath)
    if bpy.data.filepath:
        return os.path.splitext(bpy.data.filepath)[0] + ".mv1"
    return ""


def recipe_path(settings):
    """DxLibEditor の直しのファイル。.blend を保存していなければ None。"""
    if settings.recipe_path:
        return bpy.path.abspath(settings.recipe_path)
    if bpy.data.filepath:
        return os.path.splitext(bpy.data.filepath)[0] + ".dxe.json"
    return None


def _gltf_options(settings, filepath):
    options = dict(
        filepath=filepath,
        check_existing=False,
        export_format="GLB",
        use_selection=settings.use_selection,
        use_visible=settings.use_visible,
        use_renderable=False,
        use_active_collection=False,
        use_active_scene=True,
        export_apply=settings.apply_modifiers,
        export_yup=True,
        export_texcoords=True,
        export_normals=True,
        export_tangents=False,
        export_materials="EXPORT",
        export_image_format="AUTO",
        export_vertex_color=settings.vertex_colors,
        export_all_vertex_colors=False,
        export_active_vertex_color_when_no_material=settings.vertex_colors != "NONE",
        export_attributes=False,
        use_mesh_edges=False,
        use_mesh_vertices=False,
        export_cameras=False,
        export_lights=False,
        export_extras=False,
        export_gn_mesh=True,
        export_gpu_instances=False,
        export_skins=True,
        # .mv1 は頂点ごとに 8 本まで。
        export_influence_nb=8,
        export_all_influences=False,
        export_def_bones=False,
        export_leaf_bone=False,
        export_rest_position_armature=True,
        export_morph=True,
        export_morph_normal=True,
        export_morph_tangent=False,
        export_morph_animation=True,
        export_animations=settings.animations != "NONE",
        export_animation_mode=settings.animations if settings.animations != "NONE" else "ACTIONS",
        export_force_sampling=True,
        export_frame_step=1,
        export_draco_mesh_compression_enable=False,
        export_use_gltfpack=False,
    )
    # Blender の版で無い設定は渡さない。
    known = {p.identifier for p in bpy.ops.export_scene.gltf.get_rna_type().properties}
    return {key: value for key, value in options.items() if key in known}


def _ensure_gltf():
    if not hasattr(bpy.ops.export_scene, "gltf") or not hasattr(bpy.types, "EXPORT_SCENE_OT_gltf"):
        addon_utils.enable("io_scene_gltf2", default_set=True)
    if not hasattr(bpy.types, "EXPORT_SCENE_OT_gltf"):
        raise tools.ToolError("glTF の書き出し (io_scene_gltf2) を有効にしてください")


def write_glb(context, settings, path):
    """シーンを glb に書く。書いている途中のファイルを DxLibEditor が読まないように、最後に置きかえる。"""
    _ensure_gltf()
    folder = os.path.dirname(path)
    os.makedirs(folder, exist_ok=True)
    writing = os.path.join(folder, "_writing.glb")
    try:
        result = bpy.ops.export_scene.gltf(**_gltf_options(settings, writing))
    except RuntimeError as error:
        raise tools.ToolError(f"glTF に書き出せませんでした: {error}") from None
    if "FINISHED" not in result or not os.path.isfile(writing):
        raise tools.ToolError("glTF に書き出せませんでした")
    # DxLibEditor が読んでいる間は置きかえられないので、少し待ってやり直す。
    for attempt in range(20):
        try:
            os.replace(writing, path)
            return
        except PermissionError:
            if attempt == 19:
                raise tools.ToolError(f"{path} を置きかえられませんでした") from None
            time.sleep(0.1)


class ExportResult:
    def __init__(self, output, size, copied_textures, issues):
        self.output = output
        self.size = size
        self.copied_textures = copied_textures
        self.issues = issues

    @property
    def warnings(self):
        return [i for i in self.issues if i.severity == checks.WARNING]


def export_mv1(context, settings, output):
    """.mv1 に書き出す。確かめた結果と、変換の道具の注意をまとめて返す。"""
    if not output:
        raise tools.ToolError("書き出し先を決めてください")
    if not output.lower().endswith(".mv1"):
        output += ".mv1"
    issues = checks.collect(context, settings)
    recipe = recipe_path(settings) if settings.use_recipe else None
    if recipe and not os.path.isfile(recipe):
        recipe = None
    tools.require(tools.CLI_NAME)
    with tempfile.TemporaryDirectory(prefix="dxlibeditor-") as folder:
        glb = os.path.join(folder, os.path.splitext(os.path.basename(output))[0] + ".glb")
        write_glb(context, settings, glb)
        result = tools.convert(
            glb,
            output,
            recipe=recipe,
            content=settings.content,
            source_scale=settings.unit_scale,
        )
    for warning in result.get("warnings", []):
        issues.append(checks.Issue(checks.WARNING, "CONVERT", warning))
    return ExportResult(result["output"], result.get("size", 0), result.get("copied_textures", 0), issues)


# DxLibEditor で見る

# 開いた DxLibEditor。glb のパス → プロセス、開いたときの大きさ。
_editors = {}
_scales = {}


def preview_glb(context, settings):
    """DxLibEditor に渡す glb の場所。.blend ごとに一時フォルダの中で決まる。"""
    key = bpy.data.filepath or f"unsaved:{context.scene.name}"
    digest = hashlib.sha1(key.encode("utf-8")).hexdigest()[:12]
    folder = os.path.join(tempfile.gettempdir(), "dxlibeditor-blender", digest)
    return os.path.join(folder, model_stem(context, settings) + ".glb")


def editor_running(glb):
    process = _editors.get(glb)
    return process is not None and process.poll() is None


def send_to_editor(context, settings):
    """glb を書いて、DxLibEditor が開いていなければ開く。開いていれば、DxLibEditor が読み直す。

    (glb のパス, 新しく開いたか) を返す。
    """
    glb = preview_glb(context, settings)
    if not editor_running(glb):
        tools.require(tools.EDITOR_NAME)
    write_glb(context, settings, glb)
    # 大きさを変えたときは、開き直さないと DxLibEditor にかからない。
    if editor_running(glb) and _scales.get(glb) == settings.unit_scale:
        return glb, False
    if editor_running(glb):
        _editors.pop(glb).terminate()
    _scales[glb] = settings.unit_scale
    recipe = recipe_path(settings) if settings.use_recipe else None
    _editors[glb] = tools.open_editor(glb, recipe, settings.unit_scale)
    return glb, True


def any_editor_running():
    return any(process.poll() is None for process in _editors.values())
