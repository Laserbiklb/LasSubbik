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

# Проверка Windows ML. Пакет Microsoft.Windows.AI.MachineLearning 2.6.93 с nuget.org
# распаковывается в build/winml/pkg; без него эта часть просто не собирается.
set(WINML_PACKAGE "${CMAKE_BINARY_DIR}/winml/pkg" CACHE PATH "Распакованный пакет Windows ML")
if(EXISTS "${WINML_PACKAGE}/build/cmake")
    find_package(microsoft.windows.ai.machinelearning CONFIG REQUIRED PATHS "${WINML_PACKAGE}/build/cmake" NO_DEFAULT_PATH)
    add_executable(proba_winml src/winml.cpp)
    set_target_properties(proba_winml PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/winml-proba")
    target_compile_definitions(proba_winml PRIVATE UNICODE NOMINMAX)
    target_compile_options(proba_winml PRIVATE /W4 /utf-8 /permissive- /external:W0)
    target_link_libraries(proba_winml PRIVATE WindowsML::Api WindowsML::OnnxRuntime advapi32)
    add_custom_command(TARGET proba_winml POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:proba_winml> ${WINML_RUNTIME_FILES}
                $<TARGET_FILE_DIR:proba_winml>
        COMMAND_EXPAND_LISTS)
endif()
