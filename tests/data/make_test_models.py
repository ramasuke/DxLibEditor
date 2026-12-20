"""テスト用のモデル (flag.fbx・flag.glb・cloth.png) を作る。

    blender --background --factory-startup --python tests/data/make_test_models.py

2 本の骨で曲がる旗。シェイプが 1 つ、20 フレームのアニメーションが 1 つ。
"""

import math
import os

import bpy

FOLDER = os.path.dirname(os.path.abspath(__file__))


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 30
    scene.frame_start = 0
    scene.frame_end = 20

    image = bpy.data.images.new("cloth", 16, 16)
    image.pixels = [
        value
        for y in range(16)
        for x in range(16)
        for value in ((0.9, 0.3, 0.2, 1.0) if (x // 4 + y // 4) % 2 else (0.95, 0.9, 0.8, 1.0))
    ]
    image.filepath_raw = os.path.join(FOLDER, "cloth.png")
    image.file_format = "PNG"
    image.save()

    material = bpy.data.materials.new("Cloth")
    material.use_nodes = True
    shader = material.node_tree.nodes["Principled BSDF"]
    texture = material.node_tree.nodes.new("ShaderNodeTexImage")
    texture.image = image
    material.node_tree.links.new(shader.inputs["Base Color"], texture.outputs["Color"])

    # 幅 1 m、高さ 2 m。2 x 4 のマス目。
    vertices = [(x * 0.5 - 0.5, 0.0, z * 0.5) for z in range(5) for x in range(3)]
    faces = [
        (z * 3 + x, z * 3 + x + 1, z * 3 + x + 4, z * 3 + x + 3) for z in range(4) for x in range(2)
    ]
    mesh = bpy.data.meshes.new("Flag")
    mesh.from_pydata(vertices, [], faces)
    mesh.materials.append(material)
    uv = mesh.uv_layers.new(name="UVMap")
    for loop in mesh.loops:
        x, _, z = vertices[loop.vertex_index]
        uv.data[loop.index].uv = (x + 0.5, z / 2.0)
    flag = bpy.data.objects.new("Flag", mesh)
    scene.collection.objects.link(flag)

    flag.shape_key_add(name="Basis")
    puff = flag.shape_key_add(name="Puff")
    for index, (x, _, z) in enumerate(vertices):
        puff.data[index].co.y -= 0.2 * math.sin(math.pi * z / 2.0)

    armature = bpy.data.armatures.new("Bones")
    rig = bpy.data.objects.new("Rig", armature)
    scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    root = armature.edit_bones.new("Root")
    root.head, root.tail = (0, 0, 0), (0, 0, 1)
    tip = armature.edit_bones.new("Tip")
    tip.head, tip.tail = (0, 0, 1), (0, 0, 2)
    tip.parent = root
    bpy.ops.object.mode_set(mode="OBJECT")

    flag.parent = rig
    flag.modifiers.new("Armature", "ARMATURE").object = rig
    groups = {name: flag.vertex_groups.new(name=name) for name in ("Root", "Tip")}
    for index, (_, _, z) in enumerate(vertices):
        weight = min(max(z - 0.5, 0.0), 1.0)
        if weight < 1.0:
            groups["Root"].add([index], 1.0 - weight, "REPLACE")
        if weight > 0.0:
            groups["Tip"].add([index], weight, "REPLACE")

    rig.animation_data_create()
    rig.animation_data.action = bpy.data.actions.new("Wave")
    for frame, angle, move in ((0, 0, 0.0), (10, 50, 0.1), (20, 25, 0.3)):
        for name in ("Root", "Tip"):
            bone = rig.pose.bones[name]
            bone.rotation_mode = "QUATERNION"
            half = math.radians(angle) / 2.0
            bone.rotation_quaternion = (math.cos(half), math.sin(half), 0.0, 0.0)
            bone.keyframe_insert("rotation_quaternion", frame=frame)
        rig.pose.bones["Root"].location = (move, 0.0, 0.0)
        rig.pose.bones["Root"].keyframe_insert("location", frame=frame)

    # FBX の骨の初期の向きには、書き出すときの姿勢が入る。
    scene.frame_set(0)
    # STRIP にすると、作った人のフォルダの名前がファイルに残らない。
    bpy.ops.export_scene.fbx(
        filepath=os.path.join(FOLDER, "flag.fbx"),
        path_mode="STRIP",
        add_leaf_bones=False,
        bake_anim_use_all_actions=False,
        bake_anim_use_nla_strips=False,
        use_mesh_modifiers=False,
    )
    bpy.ops.export_scene.gltf(
        filepath=os.path.join(FOLDER, "flag.glb"),
        export_format="GLB",
        export_animation_mode="ACTIVE_ACTIONS",
        export_frame_range=True,
    )


main()
