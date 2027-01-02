cmake_minimum_required(VERSION 3.21)

project(MojuanReader VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Sql Test Concurrent)

# zlib：ZIP/CBZ 的 deflate 解压用。常规环境让 CMake 找；MinGW 套件里 libz.a 在 sysroot 下，
# 这里从 C++ 编译器位置反推 sysroot 作为兜底，避免再让用户手动填路径。
find_package(ZLIB QUIET)
if(NOT ZLIB_FOUND)
    get_filename_component(_mojuan_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_mojuan_tool_root "${_mojuan_compiler_dir}/.." ABSOLUTE)
    file(GLOB _mojuan_tool_subdirs LIST_DIRECTORIES true "${_mojuan_tool_root}/*")
    set(_mojuan_zlib_roots "${_mojuan_tool_root}" ${_mojuan_tool_subdirs})
    find_path(ZLIB_INCLUDE_DIR NAMES zlib.h HINTS ${_mojuan_zlib_roots} PATH_SUFFIXES include)
    find_library(ZLIB_LIBRARY NAMES z zlib HINTS ${_mojuan_zlib_roots} PATH_SUFFIXES lib)
    if(ZLIB_INCLUDE_DIR AND ZLIB_LIBRARY)
        set(ZLIB_FOUND TRUE)
        set(ZLIB_INCLUDE_DIRS "${ZLIB_INCLUDE_DIR}")
        set(ZLIB_LIBRARIES "${ZLIB_LIBRARY}")
        if(NOT TARGET ZLIB::ZLIB)
            add_library(ZLIB::ZLIB UNKNOWN IMPORTED)
            set_target_properties(ZLIB::ZLIB PROPERTIES
                IMPORTED_LOCATION "${ZLIB_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${ZLIB_INCLUDE_DIR}")
        endif()
    endif()
endif()
if(NOT ZLIB_FOUND)
    message(FATAL_ERROR "找不到 zlib：ZIP/CBZ 解压需要它，请安装 zlib 开发包或检查 MinGW 套件")
endif()

qt_standard_project_setup()

# 内置的 7zr.exe（只支持 7Z 解压/压缩，LGPL，约 600KB）：复制到构建输出目录，和程序放在一起
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/third_party/7zip/7zr.exe ${CMAKE_BINARY_DIR}/7zr.exe COPYONLY)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/third_party/7zip/License.txt ${CMAKE_BINARY_DIR}/7zip-License.txt COPYONLY)

# 数据层 + 应用设置：主程序和测试共用同一份源码
set(MOJUAN_DATA_SOURCES
    src/data/Models.h
    src/data/TagCatalog.h
    src/data/DaoUtil.h
    src/data/Database.h
    src/data/Database.cpp
    src/data/BookDao.h
    src/data/BookDao.cpp
    src/data/CoverDao.h
    src/data/CoverDao.cpp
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

# 第 7 步导入链路：ZIP 解析 + 文件夹/压缩包导入 + 后台导入队列
set(MOJUAN_IMPORT_SOURCES
    src/import/ZipArchive.h
    src/import/ZipArchive.cpp
    src/import/ArchiveExtract.h
    src/import/ArchiveExtract.cpp
    src/import/MetadataTools.h
    src/import/MetadataTools.cpp
    src/import/ImportFolderAnalyzer.h
    src/import/ImportFolderAnalyzer.cpp
    src/import/ImportService.h
    src/import/ImportService.cpp
    src/import/ImportQueue.h
    src/import/ImportQueue.cpp
    src/import/ExportService.h
    src/import/ExportService.cpp
)

# 第 11 步阅读内核：漫画 / 小说文件解析 + 跨页 / 进度换算（纯数据层，测试与导入共用）
set(MOJUAN_READING_SOURCES
    src/reading/ReaderMath.h
    src/reading/ComicDocument.h
    src/reading/ComicDocument.cpp
    src/reading/ComicSeries.h
    src/reading/ComicSeries.cpp
    src/reading/NovelDocument.h
    src/reading/NovelDocument.cpp
)

qt_add_executable(MojuanReader WIN32
    src/main.cpp
    src/ui/CornerPath.h
    src/ui/Motion.h
    src/ui/Theme.h
    src/ui/L10n.h
    src/ui/HelpDialogs.h
    src/ui/HelpDialogs.cpp
    src/ui/PaperDialog.h
    src/ui/PaperDialog.cpp
    src/ui/ImportFolderDialog.h
    src/ui/ImportFolderDialog.cpp
    src/ui/Glyphs.h
    src/ui/FlowLayout.h
    src/ui/FramelessWindow.h
    src/ui/FramelessWindow.cpp
    src/ui/TitleBar.h
    src/ui/TitleBar.cpp
    src/ui/CoverCache.h
    src/ui/CoverCache.cpp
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
    src/ui/ReadingStatsWidgets.h
    src/ui/ReadingStatsWidgets.cpp
    src/ui/pages/ShelfPage.h
    src/ui/pages/ShelfPage.cpp
    src/ui/pages/BookDetailPage.h
    src/ui/pages/BookDetailPage.cpp
    src/ui/pages/SettingsPage.h
    src/ui/pages/SettingsPage.cpp
    src/ui/ReadingWindow.h
    src/ui/ReadingWindow.cpp
    ${MOJUAN_DATA_SOURCES}
    ${MOJUAN_IMPORT_SOURCES}
    ${MOJUAN_READING_SOURCES}
)

target_include_directories(MojuanReader PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanReader PRIVATE Qt6::Widgets Qt6::Sql Qt6::Concurrent ZLIB::ZLIB)

# ---------- 自动化测试（第 6 步：数据层 + AppSettings） ----------
enable_testing()

qt_add_executable(MojuanDataTests
    tests/data_tests.cpp
    ${MOJUAN_DATA_SOURCES}
)
target_include_directories(MojuanDataTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanDataTests PRIVATE Qt6::Sql Qt6::Gui Qt6::Test)

add_test(NAME data_tests COMMAND MojuanDataTests -o data_tests.log,txt)

# ---------- 自动化测试（第 7 步：导入链路 + 后台队列） ----------
qt_add_executable(MojuanImportTests
    tests/import_tests.cpp
    ${MOJUAN_DATA_SOURCES}
    ${MOJUAN_IMPORT_SOURCES}
    ${MOJUAN_READING_SOURCES}
)
target_include_directories(MojuanImportTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanImportTests PRIVATE Qt6::Sql Qt6::Gui Qt6::Test ZLIB::ZLIB)

add_test(NAME import_tests COMMAND MojuanImportTests -o import_tests.log,txt)

# ---------- 自动化测试（第 11 步：阅读内核，跨页 / 进度 / TXT 解码与切章） ----------
qt_add_executable(MojuanReadingTests
    tests/reading_tests.cpp
    ${MOJUAN_DATA_SOURCES}
    ${MOJUAN_IMPORT_SOURCES}
    ${MOJUAN_READING_SOURCES}
)
target_include_directories(MojuanReadingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanReadingTests PRIVATE Qt6::Sql Qt6::Gui Qt6::Test ZLIB::ZLIB)

add_test(NAME reading_tests COMMAND MojuanReadingTests -o reading_tests.log,txt)

# ---------- 自动化测试（第 22 步：封面内存缓存与失效） ----------
qt_add_executable(MojuanCacheTests
    tests/cache_tests.cpp
    src/ui/CoverCache.h
    src/ui/CoverCache.cpp
)
target_include_directories(MojuanCacheTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanCacheTests PRIVATE Qt6::Gui Qt6::Test)

add_test(NAME cache_tests COMMAND MojuanCacheTests -o cache_tests.log,txt)

# 测试程序统一走控制台子系统：CI / ctest 才能捕获 QTest 的失败输出（qt_add_executable 在 Windows 默认按 GUI 程序链接，stdout 会被丢弃）
foreach(_mojuan_test MojuanDataTests MojuanImportTests MojuanReadingTests MojuanCacheTests)
    set_target_properties(${_mojuan_test} PROPERTIES WIN32_EXECUTABLE FALSE)
endforeach()

# ---------- 命令行导入工具（第 7 步：界面导入按钮未接前的验收 / 批量导入入口） ----------
qt_add_executable(MojuanImportTool
    tools/import_cli.cpp
    ${MOJUAN_DATA_SOURCES}
    ${MOJUAN_IMPORT_SOURCES}
    ${MOJUAN_READING_SOURCES}
)
target_include_directories(MojuanImportTool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(MojuanImportTool PRIVATE Qt6::Core Qt6::Sql Qt6::Gui ZLIB::ZLIB)
