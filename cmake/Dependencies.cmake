include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

FetchContent_Declare(ufbx
	URL https://github.com/ufbx/ufbx/archive/refs/tags/v0.25.0.zip
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
	SOURCE_SUBDIR none)
FetchContent_Declare(cgltf
	URL https://github.com/jkuhlmann/cgltf/archive/refs/tags/v1.15.zip
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
	SOURCE_SUBDIR none)
FetchContent_Declare(json
	URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(stb
	URL https://github.com/nothings/stb/archive/21866938dc8288aec83f31bb02e655a0d3847cd7.zip
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
	SOURCE_SUBDIR none)
FetchContent_MakeAvailable(ufbx cgltf json stb)

add_library(ufbx STATIC ${ufbx_SOURCE_DIR}/ufbx.c)
target_include_directories(ufbx SYSTEM PUBLIC ${ufbx_SOURCE_DIR})

file(WRITE ${CMAKE_BINARY_DIR}/generated/cgltf.c "#define CGLTF_IMPLEMENTATION\n#include \"cgltf.h\"\n")
add_library(cgltf STATIC ${CMAKE_BINARY_DIR}/generated/cgltf.c)
target_include_directories(cgltf SYSTEM PUBLIC ${cgltf_SOURCE_DIR})
target_compile_definitions(cgltf PRIVATE _CRT_SECURE_NO_WARNINGS)

file(WRITE ${CMAKE_BINARY_DIR}/generated/stb.c
	"#define STB_IMAGE_IMPLEMENTATION\n#include \"stb_image.h\"\n"
	"#define STB_IMAGE_WRITE_IMPLEMENTATION\n#include \"stb_image_write.h\"\n")
add_library(stb STATIC ${CMAKE_BINARY_DIR}/generated/stb.c)
target_include_directories(stb SYSTEM PUBLIC ${stb_SOURCE_DIR})
target_compile_definitions(stb PRIVATE _CRT_SECURE_NO_WARNINGS)

if(DXE_BUILD_EDITOR)
	FetchContent_Declare(imgui
		URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1-docking.zip
		DOWNLOAD_EXTRACT_TIMESTAMP TRUE
		SOURCE_SUBDIR none)
	FetchContent_MakeAvailable(imgui)
	add_library(imgui STATIC
		${imgui_SOURCE_DIR}/imgui.cpp
		${imgui_SOURCE_DIR}/imgui_draw.cpp
		${imgui_SOURCE_DIR}/imgui_tables.cpp
		${imgui_SOURCE_DIR}/imgui_widgets.cpp
		${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
		${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
		${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp)
	target_include_directories(imgui SYSTEM PUBLIC
		${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
	target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS UNICODE _UNICODE)
	target_compile_options(imgui PRIVATE /utf-8)
	target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dxgi dwmapi imm32)
endif()
