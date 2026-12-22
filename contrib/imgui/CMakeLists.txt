project(imgui LANGUAGES CXX)
set(BUILD_SHARED_LIBS OFF)
if (NOT ANDROID)
	add_definitions(-DIMGUI_IMPL_OPENGL_LOADER_GLEW=1)
endif()
add_library(${PROJECT_NAME}
	imgui.cpp
	imgui_draw.cpp
	imgui_demo.cpp
	imgui_tables.cpp
	imgui_widgets.cpp
	imgui_stdlib.cpp
	backends/imgui_impl_sdl2.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE ${SDL2_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} LINK_PRIVATE
	${OPENGL_LIBRARIES}
	${GLEW_LIBRARIES}
	${SDL2_LIBRARIES}
)
