"""Blender のアドオンのテスト。ウィンドウを出さずに Blender で動かす。

    blender --background --factory-startup --python blender/tests/test_addon.py -- \\
        --bin build/debug/bin --out test_output/blender

--bin は dxlibeditor-cli.exe のあるフォルダ。ctest からも動く (tests/CMakeLists.txt)。
"""

import argparse
import importlib.util
import json
import os
import subprocess
import sys
import types
import unittest

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def parse_args():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    parser = argparse.ArgumentParser()
    parser.add_argument("--bin", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("unittest_args", nargs="*")
    return parser.parse_args(argv)


ARGS = parse_args()
OUT = os.path.abspath(ARGS.out)
os.environ["DXLIBEDITOR_BIN"] = os.path.abspath(ARGS.bin)
sys.path.insert(0, os.path.join(ROOT, "blender"))

import dxlibeditor  # noqa: E402
from dxlibeditor import checks, exporter  # noqa: E402


def load_robot_builder():
    spec = importlib.util.spec_from_file_location("make_robot", os.path.join(ROOT, "samples", "make_robot.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def inspect(path):
    cli = os.path.join(os.environ["DXLIBEDITOR_BIN"], "dxlibeditor-cli.exe")
    done = subprocess.run([cli, "inspect", path, "--json"], capture_output=True, check=True)
    return json.loads(done.stdout.decode("utf-8"))[0]


def empty_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.scene.render.fps = 30
    return bpy.context.scene


def principled_material(name, color=(0.8, 0.2, 0.2, 1.0)):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    material.use_backface_culling = True
    material.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = color
    return material


def add_cube(name, material=None, location=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(location=location)
    obj = bpy.context.object
    obj.name = name
    if material is not None:
        obj.data.materials.append(material)
    return obj


def add_rig(name="Rig", bones=(("Root", (0, 0, 0), (0, 0, 1), None), ("Tip", (0, 0, 1), (0, 0, 2), "Root"))):
    armature = bpy.data.armatures.new(name)
    rig = bpy.data.objects.new(name, armature)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    for bone_name, head, tail, parent in bones:
        bone = armature.edit_bones.new(bone_name)
        bone.head, bone.tail = head, tail
        bone.parent = armature.edit_bones[parent] if parent else None
    bpy.ops.object.mode_set(mode="OBJECT")
    return rig


def bind(obj, rig):
    obj.parent = rig
    obj.modifiers.new("Armature", "ARMATURE").object = rig
    for bone in rig.data.bones:
        group = obj.vertex_groups.new(name=bone.name)
        group.add(range(len(obj.data.vertices)), 0.5, "REPLACE")


def codes(issues, severity=None):
    return {i.code for i in issues if severity is None or i.severity == severity}


class AddonTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        dxlibeditor.register()

    @classmethod
    def tearDownClass(cls):
        dxlibeditor.unregister()

    def setUp(self):
        self.folder = os.path.join(OUT, self._testMethodName)
        os.makedirs(self.folder, exist_ok=True)
        for name in os.listdir(self.folder):
            path = os.path.join(self.folder, name)
            if os.path.isfile(path):
                os.remove(path)

    def settings(self):
        return bpy.context.scene.dxlib_export

    def test_clean_scene_has_no_warnings(self):
        empty_scene()
        cube = add_cube("Cube", principled_material("Red"))
        rig = add_rig()
        bind(cube, rig)
        rig.animation_data_create()
        rig.animation_data.action = bpy.data.actions.new("Bend")
        rig.pose.bones["Tip"].rotation_quaternion = (0.9, 0.4, 0, 0)
        rig.pose.bones["Tip"].keyframe_insert("rotation_quaternion", frame=0)
        rig.pose.bones["Tip"].rotation_quaternion = (1, 0, 0, 0)
        rig.pose.bones["Tip"].keyframe_insert("rotation_quaternion", frame=20)
        issues = checks.collect(bpy.context, self.settings())
        self.assertEqual([i for i in issues if i.severity == checks.WARNING], [])

    def test_reports_what_mv1_cannot_hold(self):
        scene = empty_scene()
        scene.render.fps = 24

        # 形
        bpy.ops.object.metaball_add(location=(6, 0, 0))
        shaped = add_cube("ShapeWithSubsurf", principled_material("Plain"))
        shaped.shape_key_add(name="Basis")
        shaped.shape_key_add(name="Up")
        shaped.modifiers.new("Subdivision", "SUBSURF")
        mirrored = add_cube("Mirrored", principled_material("Plain2"), (3, 0, 0))
        mirrored.scale.x = -1
        many_uv = add_cube("ManyUv", principled_material("Plain3"), (0, 3, 0))
        for name in ("Second", "Third"):
            many_uv.data.uv_layers.new(name=name)
        add_cube("Falling", principled_material("Plain4"), (0, 6, 0))
        bpy.ops.rigidbody.object_add()
        hairy = add_cube("Hairy", principled_material("Plain5"), (3, 3, 0))
        hairy.modifiers.new("Hair", "PARTICLE_SYSTEM")
        cloth = add_cube("Cloth", principled_material("Plain6"), (3, 6, 0))
        cloth.modifiers.new("Cloth", "CLOTH")
        bpy.ops.object.light_add(location=(0, 0, 5))

        # マテリアル
        noise = principled_material("Noise")
        tree = noise.node_tree
        texture = tree.nodes.new("ShaderNodeTexNoise")
        tree.links.new(texture.outputs["Color"], tree.nodes["Principled BSDF"].inputs["Base Color"])
        mapped = principled_material("Mapped")
        tree = mapped.node_tree
        image = tree.nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images.new("Packed", 4, 4)
        image.image.pack()
        mapping = tree.nodes.new("ShaderNodeMapping")
        tree.links.new(mapping.outputs["Vector"], image.inputs["Vector"])
        tree.links.new(image.outputs["Color"], tree.nodes["Principled BSDF"].inputs["Base Color"])
        bump = tree.nodes.new("ShaderNodeBump")
        tree.links.new(bump.outputs["Normal"], tree.nodes["Principled BSDF"].inputs["Normal"])
        missing = principled_material("Missing")
        tree = missing.node_tree
        image = tree.nodes.new("ShaderNodeTexImage")
        # 一度ファイルにして読んでから消す (あとで画像を動かしたり消したりしたとき)。
        gone = os.path.join(self.folder, "gone.png")
        written = bpy.data.images.new("Gone", 4, 4)
        written.filepath_raw = gone
        written.file_format = "PNG"
        written.save()
        image.image = bpy.data.images.load(gone, check_existing=False)
        os.remove(gone)
        tree.links.new(image.outputs["Color"], tree.nodes["Principled BSDF"].inputs["Base Color"])
        shiny = principled_material("Shiny")
        shiny.use_backface_culling = False
        bsdf = shiny.node_tree.nodes["Principled BSDF"]
        bsdf.inputs["Metallic"].default_value = 1.0
        bsdf.inputs["Emission Color"].default_value = (1, 1, 1, 1)
        bsdf.inputs["Emission Strength"].default_value = 5.0
        diffuse = bpy.data.materials.new("Diffuse")
        diffuse.use_nodes = True
        tree = diffuse.node_tree
        tree.nodes.remove(tree.nodes["Principled BSDF"])
        shader = tree.nodes.new("ShaderNodeBsdfDiffuse")
        tree.links.new(shader.outputs["BSDF"], tree.nodes["Material Output"].inputs["Surface"])
        second_uv = principled_material("SecondUv")
        tree = second_uv.node_tree
        image = tree.nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images["Packed"]
        tree.links.new(image.outputs["Color"], tree.nodes["Principled BSDF"].inputs["Base Color"])
        for i, material in enumerate((noise, mapped, missing, shiny, diffuse)):
            add_cube(f"Painted{i}", material, (i * 3, -3, 0))
        two_uv = add_cube("TwoUv", second_uv, (0, -6, 0))
        two_uv.data.uv_layers.new(name="Lightmap").active_render = True
        shiny.node_tree.animation_data_create()
        shiny.node_tree.animation_data.action = bpy.data.actions.new("Glow")

        # 骨とアニメーション
        body = add_cube("Body", principled_material("Skin"), (0, -9, 0))
        rig = add_rig()
        bind(body, rig)
        body.modifiers["Armature"].use_deform_preserve_volume = True
        rig.data.bones["Tip"].bbone_segments = 4
        rig.pose.bones["Tip"].constraints.new("DAMPED_TRACK")
        rig.animation_data_create()
        rig.animation_data.action = bpy.data.actions.new("Blink")
        rig.pose.bones["Tip"].keyframe_insert("rotation_quaternion", frame=0)
        rig.keyframe_insert("hide_render", frame=0)

        issues = checks.collect(bpy.context, self.settings())
        expected = {
            "NOT_EXPORTED_TYPE",
            "SHAPE_KEYS_LOST",
            "NEGATIVE_SCALE",
            "UV_MAPS",
            "RIGID_BODY",
            "PARTICLES",
            "SIMULATION",
            "LIGHT_CAMERA",
            "PROCEDURAL",
            "MAPPING",
            "BUMP",
            "MISSING_IMAGE",
            "PBR",
            "EMISSION_STRENGTH",
            "DOUBLE_SIDED",
            "SHADER",
            "SECOND_UV",
            "MATERIAL_ANIMATION",
            "PRESERVE_VOLUME",
            "B_BONES",
            "CONSTRAINTS",
            "FPS",
            "ANIMATION_PATHS",
        }
        self.assertEqual(expected - codes(issues), set(), issues)
        # 知らせる先のオブジェクトとマテリアルが分かる。
        by_code = {i.code: i for i in issues}
        self.assertEqual(by_code["NEGATIVE_SCALE"].object_name, "Mirrored")
        self.assertEqual(by_code["PROCEDURAL"].material_name, "Noise")
        self.assertIn("hide_render", by_code["ANIMATION_PATHS"].message)

        # 選んだものだけを書き出すと、メッシュの骨が入らないことも知らせる。
        for obj in bpy.context.view_layer.objects:
            obj.select_set(obj.name == "Body")
        self.settings().use_selection = True
        self.assertIn("ARMATURE_MISSING", codes(checks.collect(bpy.context, self.settings())))

    def test_robot_exports_like_the_fbx(self):
        load_robot_builder().build(self.folder)
        output = os.path.join(self.folder, "robot.mv1")
        result = exporter.export_mv1(bpy.context, self.settings(), output)
        self.assertTrue(os.path.isfile(output))
        self.assertEqual(result.warnings, [], result.issues)
        self.assertEqual(result.copied_textures, 1)
        self.assertTrue(os.path.isdir(os.path.join(self.folder, "robot_textures")))

        model = inspect(output)
        fbx = inspect(os.path.join(ROOT, "samples", "robot.fbx"))
        self.assertEqual(model["triangles"], fbx["triangles"])
        self.assertEqual(sorted(m["name"] for m in model["materials"]), sorted(m["name"] for m in fbx["materials"]))
        bones = {n["name"] for n in model["nodes"]}
        self.assertTrue({"Hips", "Head", "UpperArm.L", "LowerLeg.R"} <= bones)
        self.assertEqual(sorted(c["name"] for c in model["clips"]), ["Walk", "Wave"])
        for clip in model["clips"]:
            self.assertAlmostEqual(clip["length"], {"Walk": 32, "Wave": 60}[clip["name"]], delta=0.5)
        # 既定では Blender の 1 m を 100 にするので、FBX で書き出したときと同じ大きさ。
        for a, b in zip(model["size"], fbx["size"]):
            self.assertAlmostEqual(a, b, delta=b * 0.02)

    def test_recipe_next_to_the_blend_is_applied(self):
        load_robot_builder().build(self.folder)
        blend = os.path.join(self.folder, "robot.blend")
        bpy.ops.wm.save_as_mainfile(filepath=blend)
        recipe = {
            "format": "dxlibeditor-recipe",
            "version": 1,
            "scale": 2,
            "materials": {"Accent": {"diffuse": [0, 1, 0, 1]}},
            "clips": {"Wave": [{"name": "Hello"}]},
        }
        with open(os.path.join(self.folder, "robot.dxe.json"), "w", encoding="utf-8") as file:
            json.dump(recipe, file)
        self.assertEqual(exporter.recipe_path(self.settings()), os.path.join(self.folder, "robot.dxe.json"))

        output = exporter.default_output(bpy.context, self.settings())
        self.assertEqual(output, os.path.join(self.folder, "robot.mv1"))
        exporter.export_mv1(bpy.context, self.settings(), output)
        model = inspect(output)
        self.assertEqual(sorted(c["name"] for c in model["clips"]), ["Hello", "Walk"])
        accent = next(m for m in model["materials"] if m["name"] == "Accent")
        self.assertEqual(accent["diffuse"][:3], [0, 1, 0])
        # 直しの大きさ (2 倍) は、1 m = 100 の上にかかる。
        self.assertAlmostEqual(model["size"][1], 165 * 2, delta=3)

        self.settings().unit_scale = 1
        exporter.export_mv1(bpy.context, self.settings(), output)
        self.assertAlmostEqual(inspect(output)["size"][1], 1.65 * 2, delta=0.03)
        # 直しを切ると、何もかからない。
        self.settings().use_recipe = False
        exporter.export_mv1(bpy.context, self.settings(), output)
        model = inspect(output)
        self.assertEqual(sorted(c["name"] for c in model["clips"]), ["Walk", "Wave"])
        self.assertAlmostEqual(model["size"][1], 1.65, delta=0.02)

    def test_operator_exports_and_lists_issues(self):
        empty_scene()
        cube = add_cube("Cube", principled_material("Red"))
        cube.scale.x = -1
        output = os.path.join(self.folder, "cube.mv1")
        self.assertEqual(bpy.ops.export_scene.dxlib_mv1(filepath=output), {"FINISHED"})
        self.assertTrue(os.path.isfile(output))
        wm = bpy.context.window_manager
        self.assertIn("NEGATIVE_SCALE", {i.code for i in wm.dxlib_issues})
        self.assertIn("cube.mv1", wm.dxlib_summary)
        # 次からは、覚えた場所に書き出す。
        os.remove(output)
        self.assertEqual(bpy.ops.dxlib.export(), {"FINISHED"})
        self.assertTrue(os.path.isfile(output))
        self.assertEqual(bpy.ops.dxlib.select_issue(index=0), {"FINISHED"})
        self.assertEqual(bpy.context.view_layer.objects.active.name, "Cube")

    def test_animation_only(self):
        load_robot_builder().build(self.folder)
        self.settings().content = "animation"
        output = os.path.join(self.folder, "motion.mv1")
        exporter.export_mv1(bpy.context, self.settings(), output)
        model = inspect(output)
        self.assertEqual(model["triangles"], 0)
        self.assertEqual(len(model["clips"]), 2)

    def test_failures_are_reported(self):
        empty_scene()
        bpy.ops.object.light_add()
        with self.assertRaises(exporter.tools.ToolError):
            exporter.export_mv1(bpy.context, self.settings(), os.path.join(self.folder, "nothing.mv1"))

    def test_panels_draw_without_errors(self):
        # バックグラウンドでは画面を描けないので、名前を確かめる偽のレイアウトで描く。
        test = self

        class Layout:
            def __getattr__(self, name):
                return lambda *args, **kwargs: Layout()

            def prop(self, data, name, **kwargs):
                test.assertIn(name, data.bl_rna.properties, f"{type(data).__name__}.{name}")
                return Layout()

            def operator(self, idname, **kwargs):
                module, name = idname.split(".")
                getattr(getattr(bpy.ops, module), name).get_rna_type()
                return Layout()

        empty_scene()
        cube = add_cube("Cube", principled_material("Red"))
        cube.scale.x = -1
        bpy.ops.dxlib.check()
        context = types.SimpleNamespace(
            scene=bpy.context.scene,
            window_manager=bpy.context.window_manager,
            region=types.SimpleNamespace(width=320),
            preferences=bpy.context.preferences,
        )
        from dxlibeditor import operators, preferences, ui

        for panel in (ui.VIEW3D_PT_dxlib, ui.VIEW3D_PT_dxlib_issues, ui.VIEW3D_PT_dxlib_editor):
            panel.draw(types.SimpleNamespace(layout=Layout()), context)
        ui.VIEW3D_PT_dxlib_issues.draw_header(types.SimpleNamespace(layout=Layout()), context)
        operators.EXPORT_SCENE_OT_dxlib_mv1.draw(types.SimpleNamespace(layout=Layout()), context)
        prefs = types.SimpleNamespace(layout=Layout(), bl_rna=preferences.DxLibEditorPreferences.bl_rna)
        preferences.DxLibEditorPreferences.draw(prefs, context)
        item = bpy.context.window_manager.dxlib_issues[0]
        ui.DXLIB_UL_issues.draw_item(None, context, Layout(), None, item, 0, None, None, 0)
        self.assertEqual(ui._wrap("あいうえお abc", 6), ["あいう", "えお a", "bc"])

    def test_preview_file_is_replaced_in_place(self):
        empty_scene()
        add_cube("Cube", principled_material("Red"))
        glb = exporter.preview_glb(bpy.context, self.settings())
        exporter.write_glb(bpy.context, self.settings(), glb)
        first = os.path.getmtime(glb)
        exporter.write_glb(bpy.context, self.settings(), glb)
        self.assertGreaterEqual(os.path.getmtime(glb), first)
        self.assertFalse(os.path.exists(os.path.join(os.path.dirname(glb), "_writing.glb")))


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    program = unittest.main(argv=[sys.argv[0], "-v", *ARGS.unittest_args], exit=False)
    sys.exit(0 if program.result.wasSuccessful() else 1)
