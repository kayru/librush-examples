set(COMMON_SRC
	Utils.h
	Utils.cpp
	CommandLine.h
	CommandLine.cpp
	GpuTimingStats.h
	GpuTimingStats.cpp
	FramePacer.h
	FramePacer.cpp
	LineGraph.h
	LineGraph.cpp
	Reflect.h
	Model.h
	Model.cpp
	ExampleApp.h
	ExampleApp.cpp
	ImGuiImpl.h
	ImGuiImpl.cpp
	VirtualGamepad.h
	VirtualGamepad.cpp
)

add_library(Common STATIC ${COMMON_SRC})
target_include_directories(Common INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(Common PUBLIC Rush imgui stb tiny_obj_loader)
