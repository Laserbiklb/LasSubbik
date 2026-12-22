cmake_minimum_required(VERSION 3.25)
project(LasSubbikProba LANGUAGES CXX)

# Опытный образец этапа «Фундамент». Это не часть программы: он только проверяет основу.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Версия Qt закреплена: 6.12 — последняя, что работает на Windows 10.
find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(proba WIN32
    src/engine.cpp src/engine.h
    src/window.cpp src/window.h
    src/autotest.cpp src/autotest.h
    src/main.cpp)
target_compile_definitions(proba PRIVATE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(proba PRIVATE /W4 /utf-8 /permissive-)
target_link_libraries(proba PRIVATE Qt6::Widgets d3d11 dxgi d3dcompiler user32 gdi32 dwmapi)
