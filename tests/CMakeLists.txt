FetchContent_Declare(googletest
	URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
include(GoogleTest)

add_executable(dxe_core_tests
	animation_test.cc
	brush_test.cc
	core_test.cc
	document_ops_test.cc
	edit_mesh_test.cc
	keys_test.cc
	mesh_ops_test.cc
	modifiers_test.cc
	physics_test.cc
	shape_keys_test.cc
	skeleton_test.cc
	texture_paint_test.cc
	uv_ops_test.cc)
target_link_libraries(dxe_core_tests PRIVATE dxe_core GTest::gtest GTest::gtest_main)
target_compile_definitions(dxe_core_tests PRIVATE DXE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
gtest_discover_tests(dxe_core_tests DISCOVERY_MODE PRE_TEST)

add_executable(dxe_mv1_tests
	mv1_main.cc
	build_model_test.cc
	convert_test.cc
	read_mv1_test.cc)
target_link_libraries(dxe_mv1_tests PRIVATE dxe_mv1 GTest::gtest)
target_compile_definitions(dxe_mv1_tests PRIVATE DXE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
if(DXE_BUILD_EDITOR)
	target_sources(dxe_mv1_tests PRIVATE session_test.cc)
	target_link_libraries(dxe_mv1_tests PRIVATE dxe_session)

	# 画面の計算だけなので、GPU は要らない。
	target_sources(dxe_core_tests PRIVATE view_math_test.cc ../editor/src/view_math.cc)
	target_include_directories(dxe_core_tests PRIVATE ../editor/src)
endif()
# DX ライブラリは Direct3D が無いとモデルを扱えない。GPU の無い所では ctest -LE gpu で外す。
gtest_discover_tests(dxe_mv1_tests DISCOVERY_MODE PRE_TEST PROPERTIES LABELS gpu)

# 公式のビューアーの変換結果と比べるための道具。自動のテストでは動かさない。
add_executable(dxe_compare_mv1 compare_mv1.cc)
target_link_libraries(dxe_compare_mv1 PRIVATE dxe_mv1)

# Blender のアドオンのテスト。Blender が入っているときだけ (ウィンドウは出さない)。
file(GLOB DXE_BLENDER_FOLDERS "$ENV{ProgramFiles}/Blender Foundation/Blender *")
find_program(DXE_BLENDER blender PATHS ${DXE_BLENDER_FOLDERS})
if(DXE_BLENDER)
	add_test(NAME blender_addon
		COMMAND ${DXE_BLENDER} --background --factory-startup
		        --python ${CMAKE_SOURCE_DIR}/blender/tests/test_addon.py
		        -- --bin $<TARGET_FILE_DIR:dxlibeditor-cli> --out ${CMAKE_BINARY_DIR}/test_output/blender)
	set_tests_properties(blender_addon PROPERTIES LABELS "gpu;blender" TIMEOUT 600)
endif()
