cmake_minimum_required(VERSION 3.21)

project(MojuanReader VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(MojuanReader WIN32
    src/main.cpp
    src/ui/FramelessWindow.h
    src/ui/FramelessWindow.cpp
    src/ui/TitleBar.h
    src/ui/TitleBar.cpp
    src/ui/DemoContent.h
    src/ui/DemoContent.cpp
)

target_link_libraries(MojuanReader PRIVATE Qt6::Widgets)

if (WIN32)
    # DWM 投影 / 窗口效果
    target_link_libraries(MojuanReader PRIVATE dwmapi)
endif()
