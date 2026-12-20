add_library(dxe_core STATIC
	src/animation.cc
	src/brush.cc
	src/diagnose.cc
	src/document_ops.cc
	src/edit_mesh.cc
	src/import.cc
	src/import_fbx.cc
	src/import_gltf.cc
	src/keys.cc
	src/math.cc
	src/mesh_bevel.cc
	src/mesh_boolean.cc
	src/mesh_ops.cc
	src/model_document.cc
	src/physics.cc
	src/modifiers.cc
	src/planar_regions.cc
	src/primitives.cc
	src/project_file.cc
	src/recipe.cc
	src/recipe_json.cc
	src/shape_keys.cc
	src/texture_paint.cc
	src/skeleton.cc
	src/text.cc
	src/texture_files.cc
	src/uv_ops.cc)
target_include_directories(dxe_core PUBLIC include)
target_link_libraries(dxe_core PUBLIC dxe_options PRIVATE ufbx cgltf stb nlohmann_json::nlohmann_json)
