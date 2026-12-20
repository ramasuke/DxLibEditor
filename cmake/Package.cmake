# 配布用の zip を作る: cmake --build --preset release --target package
# DX ライブラリを /MD で使うので、VC++ のランタイムも同じフォルダに入れる。
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
include(InstallRequiredSystemLibraries)

install(TARGETS dxlibeditor-cli RUNTIME DESTINATION .)
if(DXE_BUILD_EDITOR)
	install(TARGETS DxLibEditor RUNTIME DESTINATION .)
endif()
install(FILES README.md README.en.md LICENSE THIRD_PARTY_NOTICES.txt DESTINATION .)
install(DIRECTORY docs/images DESTINATION docs)
install(FILES docs/features.md docs/technical-notes.md DESTINATION docs)
install(FILES samples/robot.fbx samples/robot_face.png samples/robot.dxe.json DESTINATION samples)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME DxLibEditor)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_FILE_NAME DxLibEditor-${PROJECT_VERSION}-win64)
set(CPACK_PACKAGE_DIRECTORY ${CMAKE_BINARY_DIR}/package)
include(CPack)

# Blender のアドオン (Blender 4.2 からの拡張機能) の zip を作る:
#   cmake --build --preset release --target blender_addon
# Blender にドラッグ & ドロップするか、「ディスクからインストール」で入る。変換の道具と
# VC++ のランタイムを bin に同梱するので、ほかに入れるものは無い。
set(DXE_ADDON_SOURCE ${CMAKE_SOURCE_DIR}/blender/dxlibeditor)
set(DXE_ADDON_STAGE ${CMAKE_BINARY_DIR}/blender_addon)
set(DXE_ADDON_ZIP ${CMAKE_BINARY_DIR}/package/DxLibEditor-blender-${PROJECT_VERSION}-win64.zip)
file(STRINGS ${DXE_ADDON_SOURCE}/blender_manifest.toml DXE_ADDON_VERSION REGEX "^version = ")
if(NOT DXE_ADDON_VERSION STREQUAL "version = \"${PROJECT_VERSION}\"")
	message(FATAL_ERROR "blender/dxlibeditor/blender_manifest.toml の version を ${PROJECT_VERSION} にしてください")
endif()
file(GLOB DXE_ADDON_SCRIPTS CONFIGURE_DEPENDS ${DXE_ADDON_SOURCE}/*.py)
set(DXE_ADDON_FILES blender_manifest.toml LICENSE THIRD_PARTY_NOTICES.txt bin)
foreach(script IN LISTS DXE_ADDON_SCRIPTS)
	get_filename_component(name ${script} NAME)
	list(APPEND DXE_ADDON_FILES ${name})
endforeach()
set(DXE_ADDON_TOOLS $<TARGET_FILE:dxlibeditor-cli>)
if(DXE_BUILD_EDITOR)
	list(APPEND DXE_ADDON_TOOLS $<TARGET_FILE:DxLibEditor>)
endif()
add_custom_command(
	OUTPUT ${DXE_ADDON_ZIP}
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${DXE_ADDON_STAGE}
	COMMAND ${CMAKE_COMMAND} -E make_directory ${DXE_ADDON_STAGE}/bin ${CMAKE_BINARY_DIR}/package
	COMMAND ${CMAKE_COMMAND} -E copy ${DXE_ADDON_SCRIPTS} ${DXE_ADDON_SOURCE}/blender_manifest.toml
	        ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt ${DXE_ADDON_STAGE}
	COMMAND ${CMAKE_COMMAND} -E copy ${DXE_ADDON_TOOLS} ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS}
	        ${DXE_ADDON_STAGE}/bin
	COMMAND ${CMAKE_COMMAND} -E rm -f ${DXE_ADDON_ZIP}
	COMMAND ${CMAKE_COMMAND} -E chdir ${DXE_ADDON_STAGE}
	        ${CMAKE_COMMAND} -E tar cf ${DXE_ADDON_ZIP} --format=zip -- ${DXE_ADDON_FILES}
	DEPENDS ${DXE_ADDON_SCRIPTS} ${DXE_ADDON_SOURCE}/blender_manifest.toml ${DXE_ADDON_TOOLS}
	        ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt
	COMMENT "Blender のアドオンの zip を作ります"
	VERBATIM)
add_custom_target(blender_addon DEPENDS ${DXE_ADDON_ZIP})
