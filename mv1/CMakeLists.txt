add_library(dxe_mv1 STATIC
	src/build_model.cc
	src/convert.cc
	src/dxlib_runtime.cc
	src/mv1_model.cc
	src/read_geometry.cc
	src/read_mv1.cc)
target_include_directories(dxe_mv1 PUBLIC include)
target_include_directories(dxe_mv1 SYSTEM PUBLIC ${DXE_DXLIB_DIR}/include)
target_link_directories(dxe_mv1 PUBLIC ${DXE_DXLIB_DIR}/lib)
target_link_libraries(dxe_mv1 PUBLIC dxe_core)

# 内部のヘッダーは、モデルを組み立てる所と読み戻す所からだけ見えるようにする。警告は出さない。
set_source_files_properties(src/build_model.cc src/read_geometry.cc PROPERTIES
	COMPILE_OPTIONS "/external:I${DXE_DXLIB_DIR}/src;/external:W0")
