cmake_minimum_required(VERSION 3.15)
project(SkiaImGuiStudio CXX)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 1. 查找依赖包 (由 vcpkg 提供支持)
find_package(glfw3 CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(skia CONFIG REQUIRED)

# 2. 收集源文件
file(GLOB SOURCES "src/*.cpp" "src/*.h")

# 3. 创建可执行文件
add_executable(${PROJECT_NAME} ${SOURCES})

# 4. 链接库
# 注意：ImGui 和 Skia 在 vcpkg 中暴露的 target 名称
target_link_libraries(${PROJECT_NAME} PRIVATE
    glfw
    imgui::imgui
    skia::skia
)

# 把项目根目录作为字符串常量注入，供 C++ 侧解析导出目录
target_compile_definitions(${PROJECT_NAME} PRIVATE
    PROJECT_ROOT_DIR="${CMAKE_SOURCE_DIR}"
)

# 5. 如果是在 Windows 系统下，取消控制台黑框 (可选，仅用于发布)
if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Release")
    set_property(TARGET ${PROJECT_NAME} PROPERTY WIN32_EXECUTABLE ON)
endif()