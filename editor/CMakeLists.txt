# 画面に依存しない部分。テストからも使う。
add_library(dxe_session STATIC
	src/session.cc
	src/view_math.cc)
target_include_directories(dxe_session PUBLIC src)
target_link_libraries(dxe_session PUBLIC dxe_mv1)

add_executable(DxLibEditor WIN32
	src/app.cc
	src/app_edit.cc
	src/app_physics.cc
	src/app_shapes.cc
	src/edit_renderer.cc
	src/gizmo.cc
	src/image_cache.cc
	src/imgui_layer.cc
	src/input_script.cc
	src/main.cc
	src/mesh_editor.cc
	src/mesh_editor_paint.cc
	src/mesh_editor_ui.cc
	src/mesh_editor_uv.cc
	src/mesh_operators.cc
	src/panels.cc
	src/platform.cc
	src/physics_view.cc
	src/pose_editor.cc
	src/preview.cc
	src/settings.cc
	src/timeline.cc
	src/viewport.cc
	res/DxLibEditor.rc
	src/DxLibEditor.manifest)
target_link_libraries(DxLibEditor PRIVATE
	dxe_session imgui nlohmann_json::nlohmann_json ole32 shell32)
target_compile_definitions(DxLibEditor PRIVATE
	DXE_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
	DXE_VERSION_MINOR=${PROJECT_VERSION_MINOR}
	DXE_VERSION_PATCH=${PROJECT_VERSION_PATCH}
	DXE_VERSION="${PROJECT_VERSION}")
