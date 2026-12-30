cmake_minimum_required(VERSION 3.21)

project(MojuanReader VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Sql Test)
qt_standard_project_setup()

# 数据层 + 应用设置：主程序和测试共用同一份源码
set(MOJUAN_DATA_SOURCES
    src/data/Models.h
    src/data/DaoUtil.h
    src/data/Database.h
    src/data/Database.cpp
    src/data/BookDao.h
    src/data/BookDao.cpp
    src/data/FileDao.h
    src/data/FileDao.cpp
    src/data/ChapterDao.h
    src/data/ChapterDao.cpp
    src/data/ReadingDao.h
    src/data/ReadingDao.cpp
    src/data/OrganizationDao.h
    src/data/OrganizationDao.cpp
    src/app/AppSettings.h
    src/app/AppSettings.cpp
    src/app/LibraryPaths.h
    src/app/LibraryPaths.cpp
)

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
    ${MOJUAN_DATA_SOURCES}
)

target_include_directories(MojuanReader PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanReader PRIVATE Qt6::Widgets Qt6::Sql)

# ---------- 自动化测试（第 6 步：数据层 + AppSettings） ----------
enable_testing()

qt_add_executable(MojuanDataTests
    tests/data_tests.cpp
    ${MOJUAN_DATA_SOURCES}
)
target_include_directories(MojuanDataTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanDataTests PRIVATE Qt6::Sql Qt6::Gui Qt6::Test)

add_test(NAME data_tests COMMAND MojuanDataTests)
