add_executable(dxlibeditor-cli src/main.cc)
target_link_libraries(dxlibeditor-cli PRIVATE dxe_mv1 nlohmann_json::nlohmann_json)
