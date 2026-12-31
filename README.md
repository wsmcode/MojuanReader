# 墨卷 · 本地漫画阅读器（Qt 6 版）

> **开发说明：本项目为全 AI 开发**——从早期 HTML 原型、界面配色，到 Qt 6 无边框圆角窗口、毛玻璃吸顶、文档与测试，全部由 AI 生成与迭代，仅作个人学习参考。

当前进度：**第 8 步 · 书架页 + 导入入口**（Qt 6.7.3 + CMake + C++17 + zlib，Windows 10 实测）。

> 原先的 Qt 5.14 + qmake 工程已整体推翻，改用本机自带的 Qt 6.7.3（`E:\Programs\Qt\Qt6.7.3`）+ CMake + MinGW 11.2。

## 目录结构

```
MojuanReader/
├─ CMakeLists.txt              # CMake 工程：主程序 + 数据层测试 + 导入测试（依赖 Qt Widgets/Sql/Test + zlib）
├─ README.md
├─ .gitignore                  # 忽略 build/、Qt Creator 临时文件、测试样本与压缩包等
├─ docs/                       # 运行截图（step2 直角版 / step3 圆角版 / step5 主界面骨架）
├─ tests/
│  ├─ data_tests.cpp           # 数据层 + AppSettings 自动化测试（Qt Test，19 个用例）
│  └─ import_tests.cpp         # 导入链路 + 后台队列自动化测试（7 个用例，含 17 本真实样本回归）
├─ tools/
│  └─ import_cli.cpp           # MojuanImportTool：命令行导入入口（界面按钮接好之前的验收工具）
└─ src/
   ├─ main.cpp                 # 入口：QApplication + 打开数据库 + FramelessWindow
   ├─ app/
   │  ├─ AppSettings.h/.cpp    # 应用偏好设置（QSettings 封装：默认值 / 范围夹取 / changed 信号）
   │  └─ LibraryPaths.h/.cpp   # 书库目录约定：个人数据目录与软件/仓库分离（开发期默认 F:\my\MojuanReader-data）
   ├─ import/
   │  ├─ ZipArchive.h/.cpp     # 极简 ZIP/CBZ 只读解析：中央目录 + stored/deflate + CRC + UTF-8/GBK 文件名
   │  ├─ ImportService.h/.cpp  # 导入核心：扫描文件夹/压缩包、排页、MD5 去重、封面、copy/move/link、事务写库
   │  └─ ImportQueue.h/.cpp    # 后台导入队列：QThread worker + 独立数据库连接，进度/批次汇总/空闲信号
   ├─ data/
   │  ├─ Models.h              # 纯数据结构：Book / BookFile / Chapter / Progress / History / ShelfQuery 等
   │  ├─ DaoUtil.h             # DAO 内部小工具：错误记录 / 当前时间 / 可空 id / LIKE 转义 / 空串处理
   │  ├─ Database.h/.cpp       # 数据库连接：PRAGMA、按 user_version 迁移、建表 DDL
   │  ├─ BookDao.h/.cpp        # 条目 CRUD + 书架查询（筛选 / 搜索 / 排序 / 分页）
   │  ├─ FileDao.h/.cpp        # 条目文件：增删改查、MD5 去重、丢失/损坏状态
   │  ├─ ChapterDao.h/.cpp     # 章节 / 分卷：整本事务替换
   │  ├─ ReadingDao.h/.cpp     # 阅读进度 UPSERT、历史事件/统计/裁剪、待读清单重排
   │  └─ OrganizationDao.h/.cpp# 标签、合集、收藏夹（树）、手动分类（树）
   └─ ui/
      ├─ Theme.h                 # 全局配色：纸白 / 墨色 / 赭石棕
      ├─ Glyphs.h                # Segoe MDL2 字体图标字符码 + 转 QIcon 小工具
      ├─ Motion.h                # 全局动效参数：时长 / 缓动 / 颜色插值（只用于按钮等局部微动效）
      ├─ CornerPath.h            # 四角可分别指定半径的圆角矩形路径（工具函数）
      ├─ FramelessWindow.h/.cpp  # 无边框圆角主窗口：原生命中 + 自绘卡片/阴影 + 双层毛玻璃刷新
      ├─ TitleBar.h/.cpp         # 吸顶标题栏：标题 + 三按钮（WinButton 带 hover/press 微动效）+ 毛玻璃绘制
      ├─ CoverPlaceholder.h/.cpp # 封面：有真实封面就圆角铺满绘制，没有就浅色纸白淡出 + 居中宋体大字
      ├─ SideBar.h/.cpp          # 左侧导航窄栏（76px）：溢出菜单 / 阅读 / 书架 / 设置
      ├─ TopBar.h/.cpp           # 顶部工具栏（46px）：常用工具 + 右侧可展开搜索框 + 毛玻璃
      ├─ AppShell.h/.cpp         # 主界面外壳：导航 + 工具栏 + 页面栈 + 导入菜单 / 队列 / Toast + 全局 QSS
      └─ pages/
         ├─ ReadingPage.h/.cpp   # 阅读页（启动页）占位骨架
         ├─ ShelfPage.h/.cpp     # 书架页：真实书架数据（网格/列表、排序/筛选/搜索、右键菜单、简介弹窗占位）
         └─ SettingsPage.h/.cpp  # 设置页占位骨架（分类 + 详情）
```

## 已经实现并验证的行为（本机 1920×1080 主屏、110 DPI、双屏）

- [x] 无系统标题栏 / 无边框，自定义标题栏（`墨卷` + 最小化 / 最大化(还原) / 关闭）
- [x] **圆角 10px（抗锯齿）+ 四周柔和阴影**；最大化 / 贴屏幕边时自动变成直角、去掉阴影边距
- [x] 标题栏空白处拖动移动；双击最大化 / 还原；右键系统菜单（Windows 原生）
- [x] 最大化铺满工作区（本机 110% 缩放下高度 1034，比工作区 1033 多 1px，是 Qt 逻辑坐标取整，视觉上无感）
- [x] 最大化后拖标题栏往下：自己接管还原（光标留在可见标题栏原位置，不再上跳），再交回系统原生移动循环；还原回到原位置
- [x] 四周 8×dpr 像素原生缩放（热区贴着“可见卡片边缘”，含卡片外侧阴影边）
- [x] 关闭记住位置 / 大小 / 最大化状态，重启恢复（存 `QSettings`，自存 QRect）
- [x] 毛玻璃吸顶标题栏：内容从标题栏下方滚过时实时模糊，标题栏始终吸顶；标题栏上滚轮也能滚内容
- [x] 最小窗口 960×600（卡片区域）+ 两侧阴影边距
- [x] **动效基础（第 4 步，以“不卡顿”为第一优先）**：统一动效参数在 `src/ui/Motion.h`（时长 `kPress 90ms` / `kFast 130ms` / `kNormal 180ms`，缓动 OutCubic，颜色插值 `mixColor`）
- [x] 标题栏三按钮 hover / press 背景与图标颜色短过渡（`kFast` / `kPress`）；关闭按钮悬停渐变成红底白字——只重绘按钮小区域，开销可忽略
- [x] 最大化 / 还原、贴边 / 离开屏幕边全部**即时切换**（实测单帧完成，不再做整窗逐帧动画）
- [x] 阴影改为低分辨率小图模糊后再平滑放大绘制（重建不到 1ms），平移 / 缩放窗口更轻
- [x] 为什么不做整窗动画：本窗口是 Win10 分层透明窗口，每帧 `setGeometry` 都要整窗重绘并重新提交透明表面，实测帧间隔 20–27ms 且有抖动，看起来一卡一卡；因此宁可不要动画，只保留局部微动效。后续页面切换等动效也只做小范围、不整窗逐帧重排
- [x] **主界面骨架（第 5 步）**：左边栏（溢出菜单 / 阅读 / 书架 / 底部设置）+ 顶部工具栏（按页面切换常用工具、最右搜索键点击展开 210px 搜索框）+ 三页（阅读 / 书架 / 设置）
- [x] 左侧导航选中态：淡赭石底 + 左侧赭石竖条，hover / 选中用 `Motion::kFast` 短过渡；只重绘按钮自己这一小块
- [x] 顶部工具栏也做了毛玻璃（和标题栏同配方）；页面滚动内容会依次从工具栏（46px）和标题栏（38px）下面穿过
- [x] 阅读页占位：全部 / 漫画 / 小说 筛选胶囊、继续阅读（2 漫画 + 1 小说）、待读清单、阅读历史、阅读统计 —— 给小说留出和漫画同等的阅读空间
- [x] 书架页占位：15 张书卡（9 漫画 + 6 小说），封面统一「浅色纸白淡出 + 居中宋体大字」，内容区限宽 1000px 居中，最窄 960px 窗口和最大化都排得下
- [x] 设置页占位：左侧 6 个分类，右侧详情点分类切换标题与占位行（真正的开关 / 选项第 12 步接入）
- [x] 溢出菜单：纸白主题样式，条目与快捷键先按需求文档列出来（目前是禁用占位）
- [x] 配色集中到 `src/ui/Theme.h`，删除了演示用的 `DemoContent`
- [x] **数据层（第 6 步）**：`src/data/` 15 张 SQLite 表 + 迁移（`PRAGMA user_version`）+ 5 组 DAO（Book / File / Chapter / Reading / Organization）+ `src/app/AppSettings`（QSettings 封装）
- [x] 启动时创建并打开书库数据库：开发期默认 `F:\my\MojuanReader-data\mojuan.db`（仓库外，个人数据与软件分离）；书库只有一种，测试时走同一套目录和代码，只是导入的样本不同；首次启动位置选择弹窗之后再做，不再默认写 C 盘 AppData
- [x] 自动化测试 `MojuanDataTests`：19 个用例覆盖迁移、各 DAO 的增删改查 / 过滤排序 / 事务回滚 / 级联删除、`AppSettings` 默认值 / 夹取 / 持久化 / 信号，全部通过（本机约 0.7 秒）
- [x] 窗口位置 / 最大化状态改走 `AppSettings`（键名仍是 `window/geometry`、`window/maximized`，兼容旧配置）；无边框窗口拖拽回归脚本复测通过
- [x] **导入链路（第 7 步）**：文件夹散图 / ZIP / CBZ → 图片自然排序 → 文件夹指纹或压缩包 MD5 去重 → 提取第一页生成 640px JPEG 封面 → `copy / move / link` 三种传输规则 → 一个事务写入 `books + book_files + chapters`（漫画先写一条“全一话”，`word_count` 暂存页数）
- [x] ZIP 读取用的自写 `ZipArchive`：不依赖 Qt 私有头文件，支持 stored / deflate、CRC 校验、UTF-8 标志位与 `zipEncoding`（auto / utf-8 / gbk）
- [x] 坏文件 / 重复 / 不支持类型逐条隔离，不中断整批；TXT / EPUB 小说入口已预留（返回“暂不支持”） 
- [x] 后台导入队列 `ImportQueue`：`enqueue()` 塞路径，worker 线程独立打开 SQLite 连接，发 `progress / batchFinished / queueIdle` 信号
- [x] 导入测试 `MojuanImportTests`：7 个用例（文件夹、deflate 压缩包、GBK 文件名、move/link、坏文件隔离、后台队列、17 本真实样本 183 页回归）全部通过
- [x] **书架页 + 导入入口（第 8 步）**：
  - 书架页接真实数据库（`BookDao / FileDao / ChapterDao`），读当前书库 17 本样本；真实封面铺满圆角卡片，没封面才回落到纸白淡出 + 居中宋体大字
  - 网格 / 列表两种视图；顶部工具「网格 / 列表」有选中态；返回网格时保持当前搜索/筛选/排序
  - 排序菜单（最近更新 / 最近添加 / 标题 A–Z / 最近阅读）、类型筛选（全部 / 漫画 / 小说，右上胶囊与工具栏「筛选」菜单同步）、顶部搜索框实时搜书名 / 作者 / 简介
  - 空书库 / 无匹配 / 读取失败各有独立空状态；点击卡片弹出简介占位弹窗（第 9 步升级为正式简介页）
  - 右键菜单：查看简介 / 开始阅读（第 11 步接入，当前 Toast 提示）/ 在文件夹中显示（Windows 用 Explorer `/select`）/ 从书库移除（二次确认，删库内副本和封面，link 引用的原文件不动）
  - 顶部「导入」按钮弹出菜单：压缩包（ZIP/CBZ 多选）与文件夹分开选择；走后台 `ImportQueue`，右下角 Toast 显示进度和批次汇总（新增 / 重复 / 不支持 / 失败），完成后自动刷新书架
  - 已实际验证：UI 导入新增 1 本（18 本）实时刷出；再次移除后数据库回到 17 books / 17 files / 17 chapters，covers 17 / files 子目录 17 同步清理
  - 修复两个 Qt 分层透明窗口细节：书架画布/卡片悬停改为铺满纸白底并让父容器联动重绘，消除 110% DPI 下悬停卡片右缘 1px 漏桌面缝隙

## 主界面骨架（第 5 步，配合源码看）

```
窗口矩形（FramelessWindow，分层透明 + 自绘圆角纸白卡片 + 自绘阴影）
├─ TitleBar        吸顶 38px，浮在最上层，画毛玻璃（标题「墨卷」+ 最小化/最大化/关闭）
└─ AppShell        铺满整个卡片，由 FramelessWindow::updateCardLayout() 设置几何
   ├─ SideBar     x=0..76，整高；顶部留给标题栏，下面依次是 三道杠 / 阅读 / 书架 / 设置
   ├─ pageStack   x=76..右，y=0..底（页面从卡片最顶部开始铺，内容才能从毛玻璃下面穿过）
   │  ├─ ReadingPage   独立 QScrollArea，内容顶部留 38+46+20 的空白
   │  ├─ ShelfPage     独立 QScrollArea，内部限宽 1000 居中
   │  └─ SettingsPage  独立 QScrollArea
   └─ TopBar      x=76..右，y=38..84，浮在 pageStack 上方（是 pageStack 的兄弟，不随页面滚动）
```

- **页面切换**：`SideBar::pageRequested(index)` → `AppShell::showPage(index)` → `pageStack->setCurrentIndex()` + `sideBar->setCurrentIndex()` + `topBar->setPage()`；换页只切 `QStackedWidget` 当前页并重抓毛玻璃快照，不做整窗动画。
- **两层毛玻璃怎么刷新**：`AppShell::contentScrolled()`（任一页面滚动 / 切页 / 外壳尺寸变化时发出）→ `FramelessWindow::updateTitleBarBackdrop()`：
  - 标题栏：`m_shell->grab(标题栏区域)` → `frostedFrom()` → `TitleBar::setBackdrop()`
  - 工具栏：`pageStack->grab(工具栏正下方那一条)`（工具栏是 pageStack 的兄弟，不会抓到它自己）→ `frostedFrom()` → `TopBar::setBackdrop()`
- **顶部工具栏**：`TopBar::rebuildTools(page)` 按页面生成 QToolButton；右侧 `m_searchEdit` 初始宽 0 隐藏，点放大镜后用 `QVariantAnimation` 每帧 `setFixedWidth()` 在 0 ↔ 210 之间展开 / 收起，只影响工具栏这一条小区域。
- **封面占位**：`CoverPlaceholder::paintEvent` 只做三件事：圆角裁剪 → 暖调淡色到纸白的竖向渐变 + 底部纸白淡出 → 居中宋体大字；不画手绘图形。
- **样式**：`AppShell::applyStyle()` 里集中放页面 / 卡片 / 胶囊 / 工具栏按钮 / 设置导航 / 搜索框的 QSS；全局滚动条和标题栏文字仍在 `FramelessWindow::applyStyle()`。溢出菜单是独立弹出窗口，单独在 `showOverflowMenu()` 里设样式。

运行截图见 `docs/step5-read.png`、`docs/step5-read-scrolled.png`、`docs/step5-shelf.png`、`docs/step5-search.png`、`docs/step5-settings.png`。

## 数据层（第 6 步，配合源码看）

这一层是书库的“账本 + 检索系统”。**数据库只存元信息与文件路径，不把漫画图片或小说正文塞进库**；界面不直接写 SQL，而是走 `Models`（数据结构）→ `Database`（连接 / 迁移）→ 各 DAO（业务查询）。

### 1. 数据库文件与连接（`Database.h/.cpp`）

- 书库根目录由 `src/app/LibraryPaths.h/.cpp` 统一管理，目录结构为 `<root>/mojuan.db`、`<root>/files/`（导入文件）、`<root>/covers/`（封面缓存）、`<root>/logs/`。
  - **书库只有一种**：不存在单独的“测试库模式”。测试时同样走这一套目录和同一套业务代码，只是导入的测试样本不同；需要清空时用设置里的重置按钮。
  - **个人数据与软件目录分离**：书库不在仓库 `F:\my\MojuanReader` 里，开发期默认放在 `F:\my\MojuanReader-data`，升级或清理仓库都不影响书库。
  - 后续由首次启动的位置选择弹窗把用户选定的路径写入 `AppSettings::libraryRoot()`；弹窗可以默认建议 `%APPDATA%\Mojuan\MojuanReader\`，但必须允许改到其他盘。在弹窗做出来、或用户尚未选择之前，先用 `F:\my\MojuanReader-data`，不会自动写到 C 盘。
  - 测试样本放在仓库外的 `F:\my\MojuanReader-testdata\samples`，只是待导入的原始文件，不是另一套书库，也不提交 Git。
- `Database` 是普通类而非单例：构造时可指定路径与连接名（测试用 `QTemporaryDir` 里的临时库，互不干扰）。
- 打开时设置 PRAGMA：`foreign_keys = ON`（级联删除依赖它）、`journal_mode = WAL`、`synchronous = NORMAL`、`busy_timeout = 5000`。
- 版本管理：`PRAGMA user_version` 存 schema 版本（当前 `kSchemaVersion = 1`）。`migrate()` 发现版本低就按顺序升级，每段迁移放在一个事务里（建表 + 写版本号一起提交，失败整体回滚）；版本比程序高的库拒绝打开，避免把新数据写坏。以后加表 / 加列只需追加 `migrationV2()` 并把版本加 1。
- `close()` 先让 `QSqlDatabase` 局部变量出作用域再 `removeDatabase()`，避免 Qt 的 “connection still in use” 警告。

### 2. 表结构（v1，15 张表）

| 表 | 作用 | 关键点 |
| --- | --- | --- |
| `meta` | 杂项键值 | 预留放书库级信息（如上次整理时间） |
| `books` | 条目：漫画 + 小说共用 | `type` 只允许 `comic / novel`；`source_key` 默认 `local`，为以后内容源预留；`favorite_level` 是书架收藏级别 |
| `book_files` | 条目关联的文件 / 文件夹 / 压缩包 / 小说文本 | `kind`：`folder / zip / cbz / txt / epub / other`；`md5` 用于导入去重；`status`：`ok / missing / broken`；删条目时级联删 |
| `chapters` | 章节 / 分卷 | `UNIQUE(book_id, index_no)`；`file_id` 可空，删文件时置空（`SET NULL`） |
| `reading_progress` | 每本一条当前进度 | 主键 = `book_id`；漫画记 `page_index / page_count`，小说记 `chapter_id / chapter_index / position`，`percent` 0~100；删条目级联删 |
| `reading_history` | 每次阅读一条事件 | `started_at / ended_at / duration_seconds / detail / percent`；阅读统计由它聚合 |
| `reading_list` | 待读清单 | 主键 = `book_id`，`sort_order` 决定顺序（可拖拽重排） |
| `tags` / `book_tags` | 标签 + 条目标签关联 | `UNIQUE(name, kind)`；`kind` 如 `author / genre / custom` |
| `collections` / `collection_books` | 合集（无序 / 有序）+ 合集内条目 | 有序合集用 `sort_order` 排卷序，`label` 存“第 2 卷”这类标注 |
| `favorite_folders` / `favorite_books` | 收藏夹（树形）+ 收藏夹内条目 | `parent_id` 自引用、`ON DELETE CASCADE`：删父文件夹连同子文件夹与收藏关系一起删 |
| `categories` / `book_categories` | 手动分类（树形）+ 分类内条目 | 同样是自引用树 + 级联删除 |

- 所有时间戳用 Unix 秒（`INTEGER`），布尔用 0/1；所有关联 `book_id` 的外键都 `ON DELETE CASCADE`，删除条目时文件、章节、进度、历史、待读、标签关联、合集/收藏夹/分类关联会自动清理干净。
- 索引按查询方向建：`books(type/title/updated_at)`、`book_files(book_id/md5/path)`、`chapters(book_id, index_no)`、`reading_history(book_id, started_at / started_at)` 等。

### 3. DAO 分组

- **`BookDao`**：`insert / update / remove / findById / list / count`。`list(const ShelfQuery&)` 是书架页与搜索的统一入口，一个 `ShelfQuery` 可以组合：类型（漫画/小说）、关键词（标题/原标题/作者/简介 `LIKE`，`% _ \` 已转义按字面匹配）、标签、合集、分类、只看收藏、排序（最近更新 / 最近添加 / 标题升序 / 出版时间新→旧 / 收藏级别 / 最近阅读）、`limit/offset` 分页；返回 `BookSummary`（条目 + 当前进度 + 文件数）。
- **`FileDao`**：文件增删改查、`findByMd5`（导入去重）、`findByPath`、`setStatus`（丢失 / 损坏隔离）。
- **`ChapterDao`**：`add`、`replaceForBook`（整本替换：先删后插放在一个事务里，中途有任何一条失败就整体回滚、旧章节保留）、`listByBook`、`countByBook`。
- **`ReadingDao`**：
  - 进度：`saveProgress` 用 SQLite 的 `INSERT ... ON CONFLICT(book_id) DO UPDATE`（UPSERT），每本始终只有一条；`progressFor`、`clearProgress`；
  - 历史：`addHistory`、`recentHistory`（联表 `books` 带出书名与类型）、`historyForBook`、`totalDurationSeconds(since)`、`historyCount(since)`、`durationByDay(since)`（按本地自然日 `strftime('%Y-%m-%d', ..., 'localtime')` 聚合）、`pruneHistory(keep)`；
  - 待读：`addToReadingList`（重复加入忽略，新条目排末尾）、`removeFromReadingList`、`readingList`、`reorderReadingList`（事务批量更新 `sort_order`）。
- **`OrganizationDao`**：标签（`ensureTag` 幂等创建 + 关联）、合集、收藏夹（树）、手动分类（树）的增删查与关联操作。

### 4. 约定与踩过的坑

- 出错不抛异常：写操作返回 `false / -1`，查询返回空列表 / `std::nullopt`，可选的 `QString *error` 带回原因。
- id `<= 0` 表示“无关联”，写库前经 `DaoUtil::nullableId()` 转成 `SQL NULL`，否则外键会失败。
- **Qt 的 SQLite 驱动会把默认构造的 `QString()`（null QString）当成 SQL NULL**，直接绑定到 `NOT NULL DEFAULT ''` 的文本列会报 `NOT NULL constraint failed`。所有绑定文本列前统一过一遍 `DaoUtil::text()`，把 null 串转成非 null 空串。
- 迁移里的 DDL 用 `QStringList` 一条一条执行（`QSqlQuery::exec` 一次只跑一条语句），整段包在事务里。
- `BookDao` 的“只看收藏”同时认两种收藏：`books.favorite_level > 0` 或该书在任意收藏夹里。

### 5. 应用设置 `AppSettings`（`src/app/AppSettings.h/.cpp`）

书库数据进 SQLite，**应用级偏好进 QSettings**（Windows 下默认在注册表 `HKCU\Software\Mojuan\MojuanReader`）。`AppSettings` 把键名、默认值、范围、`changed(key)` 信号集中管理：

| 键 | 默认值 | 说明 / 合法范围 |
| --- | --- | --- |
| `appearance/theme` | `paper` | 主题模式（空值回退 `paper`） |
| `appearance/accent` | `#9a5f2f` | 强调色（赭石棕），存 `#rrggbb`；读取到非法颜色回退默认 |
| `appearance/fontSize` | `14` | 界面字号，夹取 10~28 |
| `startup/page` | `reading` | 启动页：`reading / shelf / last`，非法值回退 `reading` |
| `reading/mode` | `single` | 默认阅读模式 |
| `reading/novelFontSize` | `18` | 小说字号，夹取 12~36 |
| `reading/novelLineHeight` | `1.8` | 小说行距，夹取 1.2~3.0（保留两位小数） |
| `reading/preloadPages` | `4` | 预加载页数，夹取 1~20 |
| `reading/historyLimit` | `1000` | 历史记录上限，夹取 100~10000 |
| `reading/maxWindows` | `1` | 最大窗口数，夹取 1~5 |
| `import/fileTransferRule` | `copy` | 导入文件处理：`copy / move / link`，非法回退 `copy` |
| `import/zipEncoding` | `auto` | ZIP 文件名编码，默认 `auto` |
| `privacy/mode` | `false` | 隐私模式开关 |
| `library/root` | 空 | 用户选择的书库位置；为空表示还没选过（开发期回落到 `F:\my\MojuanReader-data`，以后接首次启动位置弹窗） |
| `window/geometry` | 无效矩形 | 普通状态窗口位置大小（自存 `QRect`，沿用旧键名） |
| `window/maximized` | `false` | 关闭时是否最大化（沿用旧键名） |

- 两种构造：`AppSettings(QObject *parent)` 用 QSettings 原生位置；`AppSettings("xxx.ini")` 用指定的 `.ini`（测试隔离用）。
- 只在值真的变化时才写并 `emit changed(key)`；getter 读取到脏数据时自动回退默认值或夹到合法范围；只读默认值不会把默认值写进配置。
- `FramelessWindow` 改用 `AppSettings` 读写窗口状态；以后主题色 / 阅读设置 / 设置页都从这里接。
- 以后若加入账号密码等敏感信息，走 Windows 凭据加密，不直接裸存 QSettings。

## 导入链路（第 7 步，配合源码看）

分三层，各自只做一件事：

1. **`ZipArchive`（文件解析）**：从文件尾部找 EOCD → 读中央目录建立条目索引 → `imageEntries()` 过滤隐藏文件 / `__MACOSX` 并按自然顺序排页 → `read()` 时按偏移取本地文件头、解压（stored 或 raw deflate）、校验 CRC。文件名按 ZIP 标志位 bit 11 判 UTF-8，否则按 `zipEncoding` 设置走 auto（先严格 UTF-8，失败再 GBK）/ utf-8 / gbk。
2. **`ImportService`（导入核心，同步）**：
   - 文件夹：`QDirIterator` 递归扫图片；指纹 MD5 = 按页序拼接“相对路径 + 每张图 MD5”再做 MD5，所以换个盘符 / 文件夹名也能命中同一条目。
   - 压缩包：直接对整个文件算 MD5；先查重，再解析压缩包，读第一页并解码成功才算有效（结构坏了 / CRC 错 / 第一页不是图片都归 Failed）。
   - 封面：`covers/<md5>.jpg`，宽超过 640 等比缩小，透明图铺纸白底，JPEG 质量 86。
   - 落盘：`link` 只把源路径记进库；`copy` 放 `files/<md5>/...` 副本；`move` 移过去（跨盘自动退化为复制后删源）。
   - 写库：`books` + `book_files` + 一条 `chapters`（`index_no=1`、`title=全一话`、`word_count=页数`）在同一个事务里，失败回滚并清理封面 / 复制件 / 还原移动件。
   - 批量：每个路径独立返回 `ImportResult`（Imported / Duplicate / Unsupported / Failed），一个坏文件不影响后面的文件；后续接 TXT / EPUB 解析时，在 `importOne()` 的类型分流处补即可。
3. **`ImportQueue`（后台队列）**：`enqueue()` 可以连续塞多批路径，只跑一个 QThread；worker 在自己的线程里重新 `Database::open(databasePath)`（`QSqlDatabase` 不能跨线程共用，WAL 模式下主线程读、后台线程写互不阻塞）；导完一条发 `progress(done, total, path)`，一批完发 `batchFinished(summary)`，队列空了发 `queueIdle()`。

这一步先把导入能力做成可测试的核心层；**第 8 步已把顶部「导入」按钮、文件选择、后台队列进度 Toast 和书架页刷新接上**（见下一节）。

在 UI 接好之前，可以用命令行工具 `MojuanImportTool` 走同一套导入代码（默认写入同一个书库 `F:\my\MojuanReader-data`）：

```powershell
# 导入若干文件 / 文件夹（默认 copy；可加 --move / --link；--library-root 可临时指定别的书库目录）
.\build\MojuanImportTool.exe --library-root F:\my\MojuanReader-data --copy `
    F:\my\MojuanReader-testdata\samples\Ubunchu\Ubunchu_Ch01_eng.cbz
```

目前开发书库 `F:\my\MojuanReader-data` 已经用这个工具导入全部 17 本测试样本：17 本书、17 个文件、17 张封面、183 页；重新导入同样内容会按 MD5 判重跳过。

## 书架页与导入入口（第 8 步，配合源码看）

```
main.cpp
  AppSettings -> libraryRoot（当前 F:\my\MojuanReader-data）
  Database   -> 打开 mojuan.db
  FramelessWindow(&database, &bootSettings, libraryRoot)
    └─ AppShell(database, settings, libraryRoot)
         ├─ ShelfPage(database, libraryRoot)     # 书架页直接查 DAO，不写 SQL
         ├─ ImportQueue(database->path(), libraryRoot, options, this)  # 导入时临时创建
         └─ QLabel#Toast                           # 右下角提示
```

### 1. 书架页（`src/ui/pages/ShelfPage.h/.cpp`）

- **状态**：`m_viewMode`（Grid/List）、`m_typeFilter`（`std::optional<BookType>`，空 = 全部）、`m_sortMode`、`m_searchText`；任何变化都调用 `reload()`。
- **查询**：`queryEntries()` 组装 `ShelfQuery` → `BookDao::list()`；再对每条用 `ChapterDao::listByBook()` 取第一话 `wordCount`（漫画暂存页数）、`FileDao::listByBook()` 取文件类型与路径。
- **卡片**：`BookCard` 继承 `QFrame`，左键单击发 `activated(bookId)`，右键发 `menuRequested(bookId, globalPos)`；内部 `ElidedLabel` 负责单行标题省略号 + tooltip。封面用 `CoverPlaceholder::setCoverPixmap()` 铺真实图，失败/无封面自动回落原纸白淡出字。
- **空状态**：`buildEmptyState()` 区分「书库为空（带选择文件导入按钮）」/「筛选或搜索无结果」/「读取失败」。
- **右键菜单**：查看简介（`openInfo` 轻量弹窗占位）、开始阅读（Toast：第 11 步接入）、在文件夹中显示（`QProcess::startDetached("explorer.exe", {"/select," + path})`）、从书库移除（`QMessageBox` 二次确认 → `BookDao::remove()` → 只删 `files/`、`covers/` 内的库内副本，`pathIsUnder()` 防止误删 link 的原文件）。
- **刷新**：`reload()` 清掉旧卡片 host（`hide()` + `deleteLater()`，防止在卡片自己的信号里析构）后重建网格/列表，并 `emit contentChanged()` 让外壳重抓毛玻璃。

### 2. 顶部工具栏与 AppShell 的接线（`TopBar.*` / `AppShell.*`）

- `TopBar::rebuildTools()` 把「导入 / 网格 / 列表 / 排序 / 筛选」做成 `QToolButton`，点击发 `toolTriggered(id, globalPos)`（附屏幕坐标，菜单弹在按钮下方）；`view_grid / view_list` 为 checkable，由 `AppShell::syncShelfToolState()` 同步选中态。
- `AppShell::onToolTriggered()` 分发：导入 → `showImportMenu()`（`QFileDialog::getOpenFileNames` 多选 `.cbz/.zip` 或 `getExistingDirectory` 选文件夹）→ `startImport(paths)` 创建 `ImportQueue`（读取 `AppSettings::fileTransferRule()/zipEncoding()`）。
- 队列信号：`progress` → Toast 实时显示第几本/总数；`batchFinished` → 刷新 `ShelfPage::reload()` 并 Toast 汇总（新增/重复/不支持/失败，失败附首条原因）；`queueIdle` → `deleteLater` 队列对象并复位 `m_importRunning`。
- `TopBar::searchTextChanged` 直连 `ShelfPage::setSearchText`；顶部搜索框收起时会 `clear()`，自动恢复全部结果。

### 3. 两个踩过的 Qt 细节

- **封面铺图**：`CoverPlaceholder` 先按圆角 `clipPath` 裁剪，`KeepAspectRatioByExpanding` 居中铺满，再内缩 0.5px 画一圈 `kHairline` 描边；透明图先铺 `kPaper` 底。
- **分层透明窗口的 1px 漏缝**：本机 110% 缩放下，`BookCard` 悬停重绘时局部脏区边缘可能漏出 1px 桌面。处理方式是 `BookCard::paintEvent` 先整块铺 `Theme::kPaper`，悬停圆角底自己 `drawRoundedRect`；进入/离开悬停时让父容器 `update()`；同时书架网格/列表宿主设 `WA_StyledBackground`、`#PageCanvas` 用纸白不透明底。

## 圆角是怎么做的（为什么不用 SetWindowRgn / DWM 圆角）

- Win11 可以用 `DwmSetWindowAttribute` 的 `DWMWA_WINDOW_CORNER_PREFERENCE` 做原生圆角；本机是 Win10 19045，不支持。
- `SetWindowRgn` / `setMask` 做圆角：边缘是**锯齿**的，而且给窗口设区域会**丢掉系统阴影**（也会破坏分层）。
- 所以改成 **分层透明窗口（`WA_TranslucentBackground`）+ 自绘**：
  1. 窗口矩形本身透明；普通状态卡片四周留 18px 透明边距（`kShadowMargin`），内容是里面的圆角纸白卡片（`kCornerRadius = 10`）；
  2. `FramelessWindow::paintEvent` 画自绘阴影（`rebuildShadow()`：卡片形状→缩小→三次盒式模糊→放大）+ 圆角纸白卡片；
  3. `TitleBar::paintEvent` 用 `roundedPath()` 裁掉上面两个圆角，避免标题栏直角盖住卡片圆角；
  4. 滚动区 / 画布背景全透明，纸白由父窗口的圆角卡片统一画；
  5. 窗口贴到屏幕边（拖到边缘 / 分屏 / 最大化）时 `updateCardLayout()` 把贴边那一侧的阴影边距设为 0、对应角改为直角，避免露出桌面缝；
  6. 关键坑：`initNativeFrame()`（改原生窗口样式 `WS_OVERLAPPED|WS_THICKFRAME` 等）必须在**第一次显示之前**调用；如果等 `showEvent` 再改，`SetWindowPos(SWP_FRAMECHANGED)` 会把分层窗口已画好的画面清掉，窗口看起来全透明。
- 因为去掉了 `DwmExtendFrameIntoClientArea`，`CMakeLists.txt` 也不再链接 `dwmapi`。

## 毛玻璃吸顶的实现思路

抓取目标区域（标题栏下方 / 工具栏下方那一条）→ 垫一层纸白 → 缩小约 1/8 → 两次 3×3 盒式模糊 → 平滑放大 → 控件先画它再覆盖纸白半透明蒙层。标题栏和工具栏共用 `FramelessWindow.cpp` 里的 `frostedFrom()`，只是抓取来源不同（外壳 / 页面栈）。

## 参考的开源项目 / 资料

- QWindowKit（FramelessHelper 现代重构）https://github.com/stdware/qwindowkit/
- FramelessHelper（Qt-Widgets 镜像）https://github.com/Qt-Widgets/framelesshelper-framelesswindow
- AcrylicWindow https://github.com/SunnyCapturer/AcrylicWindow
- SetWindowCompositionAttribute 实测 https://cloud.tencent.com/developer/article/2348928
- Apply rounded corners in desktop apps（Win11 DWM 圆角）https://learn.microsoft.com/zh-cn/windows/apps/desktop/modernize/ui/apply-rounded-corners

## 编译运行（Qt 6.7.3 + MinGW 11.2 + Ninja）

```powershell
$qt    = "E:\Programs\Qt\Qt6.7.3\6.7.3\mingw_64\bin"
$mingw = "E:\Programs\Qt\Qt6.7.3\Tools\mingw1120_64\bin"
$cmake = "E:\Programs\Qt\Qt6.7.3\Tools\CMake_64\bin\cmake.exe"
$ninja = "E:\Programs\Qt\Qt6.7.3\Tools\Ninja"
$env:Path = "$qt;$mingw;$ninja;$env:Path"

& $cmake -S F:\my\MojuanReader -B F:\my\MojuanReader\build -G Ninja `
         -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=E:/Programs/Qt/Qt6.7.3/6.7.3/mingw_64
& $cmake --build F:\my\MojuanReader\build
.\build\MojuanReader.exe
```

Qt Creator 也可以直接打开 `CMakeLists.txt`，选择 Qt 6.7.3 MinGW 64-bit 套件。ZIP/CBZ 解压需要 zlib：CMake 优先用 `find_package(ZLIB)`，找不到时自动从 MinGW 编译器目录反推 sysroot 里的 `zlib.h / libz.a`，无需手动配置。

运行自动化测试（数据层 19 个 + 导入 7 个用例）：

```powershell
# 直接在带 Qt DLL 的 PATH 下运行；也可以先 cd build 再 ctest --output-on-failure
.\build\MojuanDataTests.exe
.\build\MojuanImportTests.exe
```

## Git

仓库已初始化，分支 `main`，提交历史：

- `8e60d90` 初始提交：Qt6 无边框窗口 + 毛玻璃吸顶标题栏（直角版基线）
- `f4c4110` 圆角窗口（分层透明 + 自绘圆角卡片与阴影）
- `0541304` README 注明全 AI 开发
- `4c5a512` 修复最大化拖标题栏还原时鼠标上跳
- `304722a` README 记录「动画过渡生硬」
- `d62a352` 第 4 步动效基础（整窗动画版）
- `9dc4369` 第 4 步改为不卡优先（去掉整窗逐帧动画，仅保留按钮局部微动效，阴影低分辨率优化）
- `51b70bd` 第 5 步主界面骨架（左边栏 + 顶部工具栏 + 三页占位 + 双层毛玻璃）
- `8c54bc5` 第 6 步数据层（SQLite 15 表 + 迁移 + 5 组 DAO + AppSettings + 19 个自动化测试）
- `67cd1cd` 书库路径改到 F 盘；`b39f73b` 修正书库模型为“只有一套书库”，隔离只指个人数据与软件/仓库分离
- 最新提交：第 8 步书架页 + 导入入口（真实书架数据、网格/列表、排序/筛选/搜索、右键菜单、导入菜单与 ImportQueue 进度 Toast，UI 导入/移除实测通过）

`build/` 已在 `.gitignore` 里忽略，只跟踪源码、README、docs 截图与 `.gitignore`。

```powershell
git -C F:\my\MojuanReader log --oneline      # 看提交历史
git -C F:\my\MojuanReader status             # 看工作区状态
git -C F:\my\MojuanReader diff               # 看未提交改动
```

## 已知问题（待处理）

- 暂无阻塞问题。第 8 步的书架页 + 导入入口已完成；简介弹窗目前是占位版本，真正的简介页 / 标签 / 收藏在第 9 步做；阅读窗口在第 10 / 11 步接入。

## 下一步（一步一审批）

> 阅读对象同时支持**漫画**和**小说**：数据层已预留 `comic / novel` 类型、小说章节、文件与进度字段；**漫画源 / 小说源设置与多平台接入放在最后做**。

1. ~~第 5 步 · 主界面骨架~~（已完成）
2. ~~第 6 步 · 数据层~~（已完成：SQLite 15 表 + 迁移 + 5 组 DAO + AppSettings + 测试）
3. ~~第 7 步 · 导入链路~~（已完成：ZipArchive + ImportService + ImportQueue；`MojuanImportTests` 7 个用例 + 17 本真实样本 183 页回归）
4. ~~第 8 步 · 书架页 + 导入入口~~（已完成：真实数据书架、网格/列表、排序/筛选/搜索、右键菜单、简介占位弹窗、顶部导入菜单 + ImportQueue 进度/汇总 Toast）
5. 第 9 步 · 简介页 + 标签 / 收藏基础
6. 第 10 步 · 阅读页（启动页：待读清单 / 阅读历史 / 阅读统计，接真实数据）
7. 第 11 步 · 独立阅读窗口：漫画（单页 / 双页 / 卷轴、翻页、缩放、进度）与小说（章节、字号 / 行距 / 主题、翻页、进度、快捷键）共用窗口与进度体系
8. 第 12 步 · 设置页（先常用项，隐私 / 高级项后补）
9. 第 13 步 · 内容源设置：漫画源 / 小说源管理、启用与排序；之后再做多平台接入（放在最后）
