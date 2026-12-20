"""書き出す前に、Blender ではできても .mv1 に入らないものを調べる。

ここで調べるのは、Blender から glTF にする間と、glTF から .mv1 にする間で落ちるもの。
.mv1 にしたあとに分かること (画像が見つからない、ウェイトの合計など) は、変換の道具
(dxlibeditor-cli) が知らせるので、ここでは調べない。
"""

import os

import bpy
import numpy

# このままだと、見た目や動きが Blender と変わるもの。
WARNING = "WARNING"
# 書き出すときに自動で直るもの、または知っておくとよいもの。
INFO = "INFO"


class Issue:
    __slots__ = ("severity", "code", "message", "object_name", "material_name")

    def __init__(self, severity, code, message, object_name="", material_name=""):
        self.severity = severity
        # テストと画面で使う、変わらない名前。
        self.code = code
        self.message = message
        self.object_name = object_name
        self.material_name = material_name

    def __repr__(self):
        return f"Issue({self.severity}, {self.code}, {self.message!r})"


# 形として書き出されるオブジェクト。カーブと文字は、glTF にするときにメッシュになる。
GEOMETRY_TYPES = {"MESH", "CURVE", "SURFACE", "FONT"}
NOT_EXPORTED_TYPES = {
    "META": "メタボールは書き出されません。メッシュに変換してください (オブジェクト → 変換 → メッシュ)",
    "CURVES": "毛 (カーブの毛) は書き出されません",
    "POINTCLOUD": "点群は書き出されません",
    "VOLUME": "ボリュームは書き出されません",
    "GPENCIL": "グリースペンシルは書き出されません",
    "GREASEPENCIL": "グリースペンシルは書き出されません",
}
SIMULATION_MODIFIERS = {
    "CLOTH": "布",
    "SOFT_BODY": "ソフトボディ",
    "FLUID": "流体",
    "DYNAMIC_PAINT": "ダイナミックペイント",
}
PROCEDURAL_TEXTURES = {
    "TEX_NOISE",
    "TEX_VORONOI",
    "TEX_GRADIENT",
    "TEX_WAVE",
    "TEX_BRICK",
    "TEX_CHECKER",
    "TEX_MAGIC",
    "TEX_MUSGRAVE",
    "TEX_SKY",
    "TEX_WHITE_NOISE",
    "TEX_GABOR",
    "TEX_ENVIRONMENT",
    "TEX_POINTDENSITY",
    "TEX_IES",
    "AMBIENT_OCCLUSION",
}
COLOR_ADJUSTMENTS = {
    "HUE_SAT",
    "BRIGHTCONTRAST",
    "GAMMA",
    "INVERT",
    "VALTORGB",
    "CURVE_RGB",
    "RGB",
    "MIX",
    "MIX_RGB",
}
# Principled BSDF の入力のうち、.mv1 に入らないもの。
PBR_EXTRAS = (
    ("Metallic", "金属 (Metallic)"),
    ("Transmission Weight", "透過 (Transmission)"),
    ("Coat Weight", "クリアコート (Coat)"),
    ("Sheen Weight", "シーン (Sheen)"),
    ("Subsurface Weight", "サブサーフェス (Subsurface)"),
)
# アクションの中で、.mv1 のアニメーションになるもの。骨とオブジェクトの動きは、書き出すときに
# 毎フレームの姿勢を写すので、コンストレイントやドライバーで動く分も入る。
ANIMATED_PATHS = (
    "location",
    "rotation_euler",
    "rotation_quaternion",
    "rotation_axis_angle",
    "scale",
    "delta_location",
    "delta_rotation_euler",
    "delta_rotation_quaternion",
    "delta_scale",
    "pose.bones[",
    "constraints[",
    "key_blocks[",
    "eval_time",
)


def action_fcurves(action):
    """アクションの F カーブ。Blender 4.4 からの、スロットのあるアクションにも対応する。"""
    layers = getattr(action, "layers", None)
    if layers:
        for layer in layers:
            for strip in layer.strips:
                for bag in getattr(strip, "channelbags", ()):
                    yield from bag.fcurves
        return
    yield from getattr(action, "fcurves", ())


def export_objects(context, settings):
    """書き出しの設定で選ばれるオブジェクト (コレクションのインスタンスの中身も)。"""
    view_layer = context.view_layer
    objects = []
    for obj in view_layer.objects:
        if settings.use_selection and not obj.select_get(view_layer=view_layer):
            continue
        if settings.use_visible and not obj.visible_get(view_layer=view_layer):
            continue
        objects.append(obj)
    seen = set(objects)
    for obj in list(objects):
        if obj.instance_type == "COLLECTION" and obj.instance_collection is not None:
            for child in obj.instance_collection.all_objects:
                if child not in seen:
                    seen.add(child)
                    objects.append(child)
    return objects


def _names(items, limit=3):
    items = list(items)
    text = "、".join(items[:limit])
    return text + (f" ほか {len(items) - limit} 個" if len(items) > limit else "")


def _upstream(socket, visited=None):
    """ソケットにつながる、上流のノードを全部返す。"""
    nodes = []
    visited = set() if visited is None else visited
    for link in socket.links:
        if not link.is_valid or link.is_muted:
            continue
        node = link.from_node
        if node.name in visited:
            continue
        visited.add(node.name)
        nodes.append((node, link.from_socket))
        for input_socket in node.inputs:
            if input_socket.is_linked:
                nodes.extend(_upstream(input_socket, visited))
    return nodes


def _output_node(tree):
    for node in tree.nodes:
        if node.type == "OUTPUT_MATERIAL" and node.is_active_output:
            return node
    return tree.get_output_node("ALL")


class Checker:
    def __init__(self, context, settings):
        self.context = context
        self.settings = settings
        self.issues = []
        self.objects = export_objects(context, settings)
        self.object_set = set(self.objects)

    def add(self, severity, code, message, obj=None, material=None):
        self.issues.append(
            Issue(
                severity,
                code,
                message,
                obj.name if obj is not None else "",
                material.name if material is not None else "",
            )
        )

    def run(self):
        geometry = [o for o in self.objects if o.type in GEOMETRY_TYPES]
        armatures = [o for o in self.objects if o.type == "ARMATURE"]
        if not geometry and not armatures:
            self.add(WARNING, "NOTHING", "書き出す形も骨もありません")
            return self.issues
        lights = [o for o in self.objects if o.type in {"LIGHT", "CAMERA", "LIGHT_PROBE", "SPEAKER"}]
        if lights:
            self.add(INFO, "LIGHT_CAMERA", f"ライトとカメラは書き出しません ({len(lights)} 個)")
        for obj in self.objects:
            self.check_object(obj)
        for obj in geometry:
            if obj.type == "MESH":
                self.check_mesh(obj)
        for obj in armatures:
            self.check_armature(obj)
        self.check_materials(geometry)
        if self.settings.animations != "NONE":
            self.check_animation(armatures)
        return self.issues

    # オブジェクト

    def check_object(self, obj):
        message = NOT_EXPORTED_TYPES.get(obj.type)
        if message:
            self.add(WARNING, "NOT_EXPORTED_TYPE", f"{obj.name}: {message}", obj)
            return
        if obj.rigid_body is not None or obj.rigid_body_constraint is not None:
            self.add(
                WARNING,
                "RIGID_BODY",
                f"{obj.name}: Blender の剛体 (物理) は .mv1 の物理になりません。"
                "DxLibEditor の「物理」のパネルで、骨に付けてください",
                obj,
            )
        constraints = len(obj.constraints)
        if obj.type == "ARMATURE" and obj.pose is not None:
            constraints += sum(len(bone.constraints) for bone in obj.pose.bones)
        if constraints:
            self.add(
                INFO,
                "CONSTRAINTS",
                f"{obj.name}: コンストレイント ({constraints} 個) は .mv1 に残りません。"
                "アニメーションには、動いた結果を焼き込みます",
                obj,
            )
        drivers = 0
        for owner in (obj, obj.data, getattr(obj.data, "shape_keys", None)):
            data = getattr(owner, "animation_data", None)
            if data is not None:
                drivers += len(data.drivers)
        if drivers:
            self.add(
                INFO,
                "DRIVERS",
                f"{obj.name}: ドライバー ({drivers} 個) は .mv1 に残りません。"
                "アニメーションには、動いた結果を焼き込みます",
                obj,
            )
        if obj.type not in GEOMETRY_TYPES:
            return
        if obj.matrix_world.determinant() < 0:
            self.add(
                WARNING,
                "NEGATIVE_SCALE",
                f"{obj.name}: 拡大がマイナス (鏡写し) なので、.mv1 では面が裏返って見えます。"
                "拡大を適用してください (Ctrl+A → 拡大縮小)",
                obj,
            )
        for system in getattr(obj, "particle_systems", ()):
            self.add(
                WARNING,
                "PARTICLES",
                f"{obj.name}: パーティクル ({system.name}) は書き出されません",
                obj,
            )
        modifiers = [m for m in obj.modifiers if m.show_viewport]
        for modifier in modifiers:
            kind = SIMULATION_MODIFIERS.get(modifier.type)
            if kind:
                self.add(
                    WARNING,
                    "SIMULATION",
                    f"{obj.name}: {kind}のシミュレーションは .mv1 に入りません"
                    "(今のフレームの形で止まります)",
                    obj,
                )
        others = [m for m in modifiers if m.type != "ARMATURE"]
        if others and not self.settings.apply_modifiers:
            self.add(
                WARNING,
                "MODIFIERS_NOT_APPLIED",
                f"{obj.name}: モディファイアー ({_names(m.name for m in others)}) をかけずに書き出します",
                obj,
            )
        shape_keys = getattr(obj.data, "shape_keys", None)
        if others and self.settings.apply_modifiers and shape_keys is not None:
            count = len(shape_keys.key_blocks) - 1
            if count > 0:
                self.add(
                    WARNING,
                    "SHAPE_KEYS_LOST",
                    f"{obj.name}: モディファイアー ({_names(m.name for m in others)}) があるので、"
                    f"シェイプキー {count} 個が書き出されません。"
                    "モディファイアーを適用するか、「モディファイアーをかける」を切ってください",
                    obj,
                )
        self.check_armature_modifiers(obj, modifiers)

    def check_armature_modifiers(self, obj, modifiers):
        deforms = [m for m in modifiers if m.type == "ARMATURE" and m.object is not None]
        if len(deforms) > 1:
            self.add(
                WARNING,
                "ARMATURE_MULTIPLE",
                f"{obj.name}: 2 つ以上のアーマチュアでの変形は .mv1 に入りません",
                obj,
            )
        for modifier in deforms:
            if modifier.object not in self.object_set:
                self.add(
                    WARNING,
                    "ARMATURE_MISSING",
                    f"{obj.name}: アーマチュア「{modifier.object.name}」が書き出すものに入っていないので、"
                    "骨とウェイトが入りません",
                    obj,
                )
            if modifier.use_deform_preserve_volume:
                self.add(
                    WARNING,
                    "PRESERVE_VOLUME",
                    f"{obj.name}: 「体積を維持」(デュアルクォータニオン) は .mv1 に入りません。"
                    "曲げたところが細く見えることがあります",
                    obj,
                )
            if modifier.use_bone_envelopes:
                self.add(
                    WARNING,
                    "ENVELOPES",
                    f"{obj.name}: エンベロープでの変形は入りません。ウェイト (頂点グループ) にしてください",
                    obj,
                )

    def check_mesh(self, obj):
        mesh = obj.data
        uv_layers = mesh.uv_layers
        if len(uv_layers) > 2:
            self.add(
                WARNING,
                "UV_MAPS",
                f"{obj.name}: UV マップが {len(uv_layers)} 個あります。.mv1 に入るのは 2 つ目まで",
                obj,
            )
        if self.settings.vertex_colors == "ACTIVE" and len(mesh.color_attributes) > 1:
            active = mesh.color_attributes.active_color
            self.add(
                INFO,
                "COLOR_ATTRIBUTES",
                f"{obj.name}: 色の属性が {len(mesh.color_attributes)} 個あります。"
                f"書き出すのは「{active.name if active else '?'}」だけ",
                obj,
            )
        edge_of_corner = numpy.empty(len(mesh.loops), dtype=numpy.int32)
        mesh.loops.foreach_get("edge_index", edge_of_corner)
        loose = len(mesh.edges) - len(numpy.unique(edge_of_corner))
        if loose:
            self.add(INFO, "LOOSE_EDGES", f"{obj.name}: 面の無い辺 ({loose} 本) は書き出されません", obj)
        self.check_weights(obj)

    def check_weights(self, obj):
        armatures = [m.object for m in obj.modifiers if m.type == "ARMATURE" and m.object]
        if not armatures or not obj.vertex_groups:
            return
        deform = set()
        for armature in armatures:
            deform.update(b.name for b in armature.data.bones if b.use_deform)
        groups = {g.index for g in obj.vertex_groups if g.name in deform}
        over = 0
        for vertex in obj.data.vertices:
            if sum(1 for g in vertex.groups if g.group in groups and g.weight > 0) > 8:
                over += 1
        if over:
            self.add(
                INFO,
                "TOO_MANY_WEIGHTS",
                f"{obj.name}: 骨が 9 本以上付いた頂点が {over} 個あります (強い 8 本に減らします)",
                obj,
            )

    def check_armature(self, obj):
        bendy = [b.name for b in obj.data.bones if b.use_deform and b.bbone_segments > 1]
        if bendy:
            self.add(
                WARNING,
                "B_BONES",
                f"{obj.name}: ベンディボーン (B-Bone) の曲がりは .mv1 に入りません ({_names(bendy)})",
                obj,
            )
        scale = obj.matrix_world.to_scale()
        if any(abs(s - 1.0) > 1e-4 for s in scale):
            self.add(
                INFO,
                "SCALED_ARMATURE",
                f"{obj.name}: アーマチュアに拡大 ({scale.x:.3g}, {scale.y:.3g}, {scale.z:.3g}) が付いています。"
                "DxLibEditor で物理を付けるなら、先に拡大を適用してください",
                obj,
            )

    # マテリアル

    def check_materials(self, geometry):
        users = {}
        for obj in geometry:
            for slot in obj.material_slots:
                if slot.material is not None:
                    users.setdefault(slot.material, []).append(obj)
        double_sided = []
        for material, objects in users.items():
            if not material.use_backface_culling:
                double_sided.append(material.name)
            self.check_material(material, objects)
        if double_sided:
            self.add(
                INFO,
                "DOUBLE_SIDED",
                f"マテリアル {len(double_sided)} 個 ({_names(double_sided)}) は、裏の面も描きます。"
                "描かないなら、マテリアルの設定の「裏面を非表示」を入れてください",
            )

    def check_material(self, material, objects):
        name = material.name
        for owner in (material, material.node_tree):
            data = getattr(owner, "animation_data", None)
            if data is not None and (data.action is not None or data.drivers):
                self.add(
                    WARNING,
                    "MATERIAL_ANIMATION",
                    f"{name}: マテリアルの動きは .mv1 に入りません",
                    material=material,
                )
                break
        if not material.use_nodes or material.node_tree is None:
            return
        output = _output_node(material.node_tree)
        if output is None:
            return
        surface = output.inputs.get("Surface")
        if output.inputs.get("Displacement") is not None and output.inputs["Displacement"].is_linked:
            self.add(WARNING, "DISPLACEMENT", f"{name}: ディスプレイスメントは入りません", material=material)
        if surface is None or not surface.is_linked:
            return
        shader = surface.links[0].from_node
        if shader.type == "EMISSION":
            self.add(
                INFO,
                "EMISSION_SHADER",
                f"{name}: 放射 (Emission) だけのマテリアルは、自己発光の色として入ります",
                material=material,
            )
            return
        if shader.type != "BSDF_PRINCIPLED":
            label = shader.bl_label if shader.type != "GROUP" else f"ノードグループ「{shader.node_tree.name if shader.node_tree else ''}」"
            self.add(
                WARNING,
                "SHADER",
                f"{name}: {label} は .mv1 に入りません。Principled BSDF にしてください (近い色だけになります)",
                material=material,
            )
            return
        self.check_principled(material, shader, objects)

    def check_principled(self, material, bsdf, objects):
        name = material.name
        base = bsdf.inputs.get("Base Color")
        if base is not None and base.is_linked:
            upstream = _upstream(base)
            types = {node.type for node, _ in upstream}
            procedural = sorted({node.bl_label for node, _ in upstream if node.type in PROCEDURAL_TEXTURES})
            if procedural:
                self.add(
                    WARNING,
                    "PROCEDURAL",
                    f"{name}: 手続きテクスチャ ({_names(procedural)}) は .mv1 に入りません。画像に焼いてください",
                    material=material,
                )
            groups = [node for node, _ in upstream if node.type == "GROUP"]
            if groups:
                self.add(
                    WARNING,
                    "NODE_GROUP",
                    f"{name}: ノードグループの中は読めないので、ベースカラーが入らないことがあります",
                    material=material,
                )
            images = [node for node, _ in upstream if node.type == "TEX_IMAGE"]
            if len(images) > 1:
                self.add(
                    WARNING,
                    "MULTIPLE_IMAGES",
                    f"{name}: ベースカラーに画像が {len(images)} 枚つながっています。.mv1 に入るのは 1 枚",
                    material=material,
                )
            # 画像に頂点カラーをかけるだけなら、DX ライブラリでも同じになる。
            vertex_color = bool(types & {"ATTRIBUTE", "VERTEX_COLOR"})
            adjust = sorted(
                {
                    node.bl_label
                    for node, _ in upstream
                    if node.type in COLOR_ADJUSTMENTS
                    and not (vertex_color and node.type in {"MIX", "MIX_RGB"})
                }
            )
            if adjust and images:
                self.add(
                    INFO,
                    "COLOR_ADJUST",
                    f"{name}: 画像の色の調整 ({_names(adjust)}) は入りません (画像はそのままの色で入ります)",
                    material=material,
                )
        for node in material.node_tree.nodes:
            if node.type == "TEX_IMAGE":
                self.check_image_node(material, node, objects)
        extras = []
        for socket_name, label in PBR_EXTRAS:
            socket = bsdf.inputs.get(socket_name)
            if socket is not None and (socket.is_linked or socket.default_value > 0.0):
                extras.append(label)
        if extras:
            self.add(INFO, "PBR", f"{name}: {_names(extras, 5)} は .mv1 に入りません", material=material)
        roughness = bsdf.inputs.get("Roughness")
        if roughness is not None and roughness.is_linked:
            self.add(
                INFO,
                "ROUGHNESS_MAP",
                f"{name}: 粗さの画像は使わず、平均的なつやになります",
                material=material,
            )
        strength = bsdf.inputs.get("Emission Strength")
        color = bsdf.inputs.get("Emission Color")
        if strength is not None and color is not None and not strength.is_linked:
            lit = color.is_linked or any(c > 0.0 for c in color.default_value[:3])
            if lit and strength.default_value > 0.0 and abs(strength.default_value - 1.0) > 1e-4:
                self.add(
                    INFO,
                    "EMISSION_STRENGTH",
                    f"{name}: 発光の強さ ({strength.default_value:g}) は 1 として入ります",
                    material=material,
                )
        alpha = bsdf.inputs.get("Alpha")
        if alpha is not None and alpha.is_linked:
            math = [n for n, _ in _upstream(alpha) if n.type == "MATH"]
            if any(n.operation in {"ROUND", "GREATER_THAN", "LESS_THAN"} for n in math):
                self.add(
                    INFO,
                    "ALPHA_CLIP",
                    f"{name}: アルファの切り抜きは、ふつうの半透明として入ります",
                    material=material,
                )
        normal = bsdf.inputs.get("Normal")
        if normal is not None and normal.is_linked:
            for node, _ in _upstream(normal):
                if node.type == "BUMP":
                    self.add(
                        WARNING,
                        "BUMP",
                        f"{name}: バンプ (Bump) は入りません。法線マップに焼いてください",
                        material=material,
                    )
                elif node.type == "NORMAL_MAP" and node.space != "TANGENT":
                    self.add(
                        WARNING,
                        "NORMAL_SPACE",
                        f"{name}: 接空間 (Tangent) 以外の法線マップは入りません",
                        material=material,
                    )

    def check_image_node(self, material, node, objects):
        name = material.name
        image = node.image
        if image is None:
            return
        if image.source == "TILED":
            self.add(WARNING, "UDIM", f"{name}: UDIM (タイルの画像)「{image.name}」は入りません", material=material)
        elif image.source in {"MOVIE", "SEQUENCE"}:
            self.add(WARNING, "MOVIE", f"{name}: 動画・連番の画像「{image.name}」は入りません", material=material)
        elif image.source == "FILE" and image.packed_file is None:
            path = bpy.path.abspath(image.filepath, library=image.library)
            if not os.path.isfile(path):
                self.add(
                    WARNING,
                    "MISSING_IMAGE",
                    f"{name}: 画像のファイルが見つかりません: {image.filepath}",
                    material=material,
                )
        if node.projection != "FLAT":
            self.add(
                WARNING,
                "PROJECTION",
                f"{name}: 画像の投影 ({node.projection}) は入りません。UV で貼ってください",
                material=material,
            )
        vector = node.inputs.get("Vector")
        uv_name = ""
        if vector is not None and vector.is_linked:
            for source, socket in _upstream(vector):
                if source.type == "MAPPING":
                    self.add(
                        WARNING,
                        "MAPPING",
                        f"{name}: 画像の移動・回転・拡大 (Mapping) は入りません",
                        material=material,
                    )
                elif source.type == "TEX_COORD" and socket.name != "UV":
                    self.add(
                        WARNING,
                        "NON_UV",
                        f"{name}: UV 以外 ({socket.name}) で貼った画像は、.mv1 では UV で貼られます",
                        material=material,
                    )
                elif source.type == "UVMAP":
                    uv_name = source.uv_map
        for obj in objects:
            if obj.type != "MESH" or len(obj.data.uv_layers) < 2:
                continue
            layers = obj.data.uv_layers
            used = layers.get(uv_name) if uv_name else next((l for l in layers if l.active_render), None)
            if used is not None and used != layers[0]:
                self.add(
                    WARNING,
                    "SECOND_UV",
                    f"{name}: 画像を 2 つ目の UV マップ「{used.name}」で貼っています。"
                    ".mv1 では 1 つ目の UV で貼られます",
                    obj,
                    material,
                )
                break

    # アニメーション

    def check_animation(self, armatures):
        scene = self.context.scene
        actions = set()
        for obj in self.objects:
            for owner in (obj, getattr(obj.data, "shape_keys", None)):
                data = getattr(owner, "animation_data", None)
                if data is None:
                    continue
                if data.action is not None:
                    actions.add(data.action)
                for track in data.nla_tracks:
                    actions.update(s.action for s in track.strips if s.action is not None)
        if self.settings.animations == "ACTIONS":
            # アクションごとに書き出すときは、骨の名前が合うアクションも全部入る。
            bones = {b.name for a in armatures for b in a.data.bones}
            for action in bpy.data.actions:
                for curve in action_fcurves(action):
                    path = curve.data_path
                    if path.startswith('pose.bones["') and path[12:].split('"', 1)[0] in bones:
                        actions.add(action)
                        break
        if not actions:
            return
        fps = scene.render.fps / scene.render.fps_base
        if abs(fps - 30.0) > 1e-3:
            self.add(
                INFO,
                "FPS",
                f"シーンのフレームレートは {fps:g} です。.mv1 では 1 秒を 30 フレームとして書くので、"
                "フレームの番号が変わります (動きの速さは同じ)",
            )
        for action in sorted(actions, key=lambda a: a.name):
            lost = sorted(
                {
                    curve.data_path
                    for curve in action_fcurves(action)
                    if not curve.data_path.startswith(ANIMATED_PATHS)
                }
            )
            if lost:
                self.add(
                    WARNING,
                    "ANIMATION_PATHS",
                    f"アクション「{action.name}」の {_names(lost)} の動きは .mv1 に入りません",
                )


def collect(context, settings):
    """書き出す前の確かめ。Issue の一覧を返す。"""
    return Checker(context, settings).run()
