"""試すためのモデル robot.fbx と、その画像 robot_face.png を作る。

    blender --background --factory-startup --python samples/make_robot.py

歩くアニメーション (Walk) と、手を振るアニメーション (Wave) が入っている。
Blender のアドオンのテスト (blender/tests) は、build() でシーンだけを作って使う。
"""

import math
import os

import bmesh
import bpy
from mathutils import Vector

FOLDER = os.path.dirname(os.path.abspath(__file__))

# 部品: 名前 → (中心, 大きさ, 角の丸み, マテリアル, 付いていく骨)。単位は m。
PARTS = {
    "Head": ((0, 0, 1.28), (0.46, 0.38, 0.36), 0.08, "Body", "Head"),
    "Face": ((0, -0.196, 1.28), (0.34, 0.02, 0.24), 0.008, "Face", "Head"),
    "Antenna": ((0, 0, 1.52), (0.03, 0.03, 0.14), 0.01, "Dark", "Head"),
    "AntennaTip": ((0, 0, 1.61), (0.08, 0.08, 0.08), 0.035, "Accent", "Head"),
    "Neck": ((0, 0, 1.07), (0.14, 0.14, 0.08), 0.02, "Dark", "Chest"),
    "Chest": ((0, 0, 0.86), (0.44, 0.30, 0.36), 0.07, "Body", "Chest"),
    "Lamp": ((0.0, -0.152, 0.90), (0.12, 0.02, 0.12), 0.008, "Accent", "Chest"),
    "Hips": ((0, 0, 0.60), (0.34, 0.25, 0.14), 0.05, "Dark", "Hips"),
}
for side, x in (("L", 1), ("R", -1)):
    PARTS.update(
        {
            f"Shoulder.{side}": ((x * 0.28, 0, 0.96), (0.15, 0.17, 0.17), 0.06, "Accent", f"UpperArm.{side}"),
            f"UpperArm.{side}": ((x * 0.29, 0, 0.81), (0.09, 0.09, 0.20), 0.03, "Dark", f"UpperArm.{side}"),
            f"LowerArm.{side}": ((x * 0.29, 0, 0.61), (0.13, 0.14, 0.22), 0.045, "Body", f"LowerArm.{side}"),
            f"Hand.{side}": ((x * 0.29, 0, 0.46), (0.11, 0.12, 0.09), 0.035, "Accent", f"LowerArm.{side}"),
            f"UpperLeg.{side}": ((x * 0.11, 0, 0.45), (0.11, 0.12, 0.20), 0.03, "Dark", f"UpperLeg.{side}"),
            f"LowerLeg.{side}": ((x * 0.11, 0, 0.24), (0.15, 0.17, 0.24), 0.05, "Body", f"LowerLeg.{side}"),
            f"Foot.{side}": ((x * 0.11, -0.05, 0.06), (0.17, 0.30, 0.12), 0.045, "Accent", f"LowerLeg.{side}"),
        }
    )

# 骨: 名前 → (根元, 先, 親)。
BONES = {
    "Hips": ((0, 0, 0.58), (0, 0, 0.70), None),
    "Chest": ((0, 0, 0.70), (0, 0, 1.08), "Hips"),
    "Head": ((0, 0, 1.08), (0, 0, 1.46), "Chest"),
}
for side, x in (("L", 1), ("R", -1)):
    BONES[f"UpperArm.{side}"] = ((x * 0.29, 0, 0.95), (x * 0.29, 0, 0.71), "Chest")
    BONES[f"LowerArm.{side}"] = ((x * 0.29, 0, 0.71), (x * 0.29, 0, 0.42), f"UpperArm.{side}")
    BONES[f"UpperLeg.{side}"] = ((x * 0.11, 0, 0.55), (x * 0.11, 0, 0.34), "Hips")
    BONES[f"LowerLeg.{side}"] = ((x * 0.11, 0, 0.34), (x * 0.11, 0, 0.02), f"UpperLeg.{side}")

COLORS = {
    "Body": (0.80, 0.82, 0.84, 1.0),
    "Accent": (0.93, 0.36, 0.10, 1.0),
    "Dark": (0.10, 0.11, 0.13, 1.0),
    "Face": (1.0, 1.0, 1.0, 1.0),
}


def make_face_image(folder):
    """黒い画面に、四角い目と口がある顔。"""
    width, height = 128, 96
    pixels = []
    for y in range(height):
        for x in range(width):
            eye = any(abs(x - cx) < 9 and abs(y - 56) < 14 for cx in (40, 88))
            mouth = abs(x - 64) < 16 and 22 <= y < 28
            pixels.extend((0.35, 0.95, 0.90, 1.0) if eye or mouth else (0.03, 0.05, 0.07, 1.0))
    image = bpy.data.images.new("robot_face", width, height)
    image.pixels = pixels
    image.filepath_raw = os.path.join(folder, "robot_face.png")
    image.file_format = "PNG"
    image.save()
    return image


def make_materials(image):
    materials = {}
    for name, color in COLORS.items():
        material = bpy.data.materials.new(name)
        material.use_nodes = True
        nodes = material.node_tree.nodes
        shader = nodes["Principled BSDF"]
        shader.inputs["Base Color"].default_value = color
        shader.inputs["Roughness"].default_value = 0.45
        if name == "Face":
            texture = nodes.new("ShaderNodeTexImage")
            texture.image = image
            material.node_tree.links.new(shader.inputs["Base Color"], texture.outputs["Color"])
        materials[name] = material
    return materials


def make_mesh(scene, materials):
    mesh = bpy.data.meshes.new("Robot")
    robot = bpy.data.objects.new("Robot", mesh)
    scene.collection.objects.link(robot)
    slots = list(materials)
    for name in slots:
        mesh.materials.append(materials[name])
    groups = {name: robot.vertex_groups.new(name=name).index for name in BONES}

    body = bmesh.new()
    weights = body.verts.layers.deform.new()
    uv = body.loops.layers.uv.new("UVMap")
    for center, size, radius, material, bone in PARTS.values():
        before = set(body.verts)
        bmesh.ops.create_cube(body, size=1.0)
        verts = [v for v in body.verts if v not in before]
        for v in verts:
            v.co = Vector(c + p * s for c, p, s in zip(center, v.co, size))
        edges = list({e for v in verts for e in v.link_edges})
        bmesh.ops.bevel(body, geom=edges, offset=radius, segments=3, affect="EDGES", profile=0.5)
        for v in (v for v in body.verts if v not in before):
            v[weights][groups[bone]] = 1.0
            for face in v.link_faces:
                face.material_index = slots.index(material)
                face.smooth = True
                for loop in face.loops:
                    # 正面から見たままに貼る。
                    p = loop.vert.co
                    loop[uv].uv = (
                        (p.x - center[0]) / size[0] + 0.5,
                        (p.z - center[2]) / size[2] + 0.5,
                    )
    body.to_mesh(mesh)
    body.free()
    mesh.set_sharp_from_angle(angle=math.radians(40))
    return robot


def make_rig(scene, robot):
    armature = bpy.data.armatures.new("Bones")
    rig = bpy.data.objects.new("Rig", armature)
    scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    for name, (head, tail, parent) in BONES.items():
        bone = armature.edit_bones.new(name)
        bone.head, bone.tail = head, tail
        # どの骨も、X が左右の軸になるようにそろえる。
        bone.align_roll((0, -1, 0))
        bone.parent = armature.edit_bones[parent] if parent else None
    bpy.ops.object.mode_set(mode="OBJECT")
    robot.parent = rig
    robot.modifiers.new("Armature", "ARMATURE").object = rig
    for bone in rig.pose.bones:
        bone.rotation_mode = "XYZ"
    return rig


def key(rig, frame, pose, height=0.0):
    """pose は 骨の名前 → (X, Y, Z) の角度 (度)。"""
    for bone in rig.pose.bones:
        angles = pose.get(bone.name, (0, 0, 0))
        bone.rotation_euler = [math.radians(a) for a in angles]
        bone.keyframe_insert("rotation_euler", frame=frame)
    rig.pose.bones["Hips"].location = (0, height, 0)
    rig.pose.bones["Hips"].keyframe_insert("location", frame=frame)


def add_action(rig, name):
    rig.animation_data_create()
    action = bpy.data.actions.new(name)
    action.use_fake_user = True
    rig.animation_data.action = action


def make_walk(rig):
    add_action(rig, "Walk")
    for i in range(9):
        phase = i / 8 * 2 * math.pi
        swing = math.sin(phase)
        pose = {"Chest": (0, swing * 6, 0), "Head": (0, -swing * 5, 0)}
        for side, sign in (("L", 1), ("R", -1)):
            lift = max(0.0, math.cos(phase) * sign)
            pose[f"UpperLeg.{side}"] = (swing * sign * 28, 0, 0)
            pose[f"LowerLeg.{side}"] = (-lift * 42, 0, 0)
            pose[f"UpperArm.{side}"] = (-swing * sign * 26, 0, 0)
            pose[f"LowerArm.{side}"] = (22 + swing * sign * -8, 0, 0)
        key(rig, i * 4, pose, 0.02 * math.cos(phase * 2) - 0.01)


def make_wave(rig):
    add_action(rig, "Wave")
    key(rig, 0, {})
    for i, tilt in enumerate((20, -22, 20, -22, 20)):
        key(
            rig,
            12 + i * 8,
            {
                "UpperArm.L": (0, 0, 138),
                "LowerArm.L": (0, 0, tilt),
                "Head": (0, 0, 8),
                "Chest": (0, 0, -3),
            },
        )
    key(rig, 60, {})


def build(folder=FOLDER):
    """空のシーンにロボットを作る。顔の画像は folder に書く。(メッシュ, アーマチュア) を返す。"""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 30
    scene.frame_start, scene.frame_end = 0, 60
    materials = make_materials(make_face_image(folder))
    robot = make_mesh(scene, materials)
    rig = make_rig(scene, robot)
    make_walk(rig)
    make_wave(rig)
    for bone in rig.pose.bones:
        bone.rotation_euler = (0, 0, 0)
        bone.location = (0, 0, 0)
    rig.animation_data.action = None
    return robot, rig


def main():
    build()
    bpy.ops.export_scene.fbx(
        filepath=os.path.join(FOLDER, "robot.fbx"),
        path_mode="STRIP",
        add_leaf_bones=False,
        bake_anim_use_all_actions=True,
        bake_anim_use_nla_strips=False,
        use_mesh_modifiers=False,
        mesh_smooth_type="OFF",
    )


if __name__ == "__main__":
    main()
