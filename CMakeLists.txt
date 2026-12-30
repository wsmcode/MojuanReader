cmake_minimum_required(VERSION 3.21)

project(MojuanReader VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(MojuanReader WIN32
    src/main.cpp
    src/ui/CornerPath.h
    src/ui/Motion.h
    src/ui/Theme.h
    src/ui/Glyphs.h
    src/ui/FramelessWindow.h
    src/ui/FramelessWindow.cpp
    src/ui/TitleBar.h
    src/ui/TitleBar.cpp
    src/ui/CoverPlaceholder.h
    src/ui/CoverPlaceholder.cpp
    src/ui/SideBar.h
    src/ui/SideBar.cpp
    src/ui/TopBar.h
    src/ui/TopBar.cpp
    src/ui/AppShell.h
    src/ui/AppShell.cpp
    src/ui/pages/ReadingPage.h
    src/ui/pages/ReadingPage.cpp
    src/ui/pages/ShelfPage.h
    src/ui/pages/ShelfPage.cpp
    src/ui/pages/SettingsPage.h
    src/ui/pages/SettingsPage.cpp
)

target_link_libraries(MojuanReader PRIVATE Qt6::Widgets)
