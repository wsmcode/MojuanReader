# 墨卷 · 本地漫画阅读器（Qt 6 版）

> **开发说明：本项目为全 AI 开发**——从早期 HTML 原型、界面配色，到 Qt 6 无边框圆角窗口、毛玻璃吸顶、文档与测试，全部由 AI 生成与迭代，仅作个人学习参考。

当前进度：**第 10 步 · 阅读页接入真实数据**（Qt 6.7.3 + CMake + C++17 + zlib，Windows 10 实测）。

> 原先的 Qt 5.14 + qmake 工程已整体推翻，改用本机自带的 Qt 6.7.3（`E:\Programs\Qt\Qt6.7.3`）+ CMake + MinGW 11.2。

## 目录结构

```
MojuanReader/
├─ CMakeLists.txt              # CMake 工程：主程序 + 数据层测试 + 导入测试（依赖 Qt Widgets/Sql/Test + zlib）
├─ README.md
├─ .gitignore                  # 忽略 build/、Qt Creator 临时文件、测试样本与压缩包等
├─ docs/                       # 设计稿（ai-api-design.md：AI 接入与 API 接口设计，仅设计未实现）与运行截图
├─ tests/
│  ├─ data_tests.cpp           # 数据层 + AppSettings 自动化测试（Qt Test，21 个用例）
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
   │  ├─ TagCatalog.h          # 标签大池：漫画 117 / 小说 130 个内置标签分组 + 自定义分组 / 标签（归一 / 合并 / JSON） + 默认小池
   │  ├─ DaoUtil.h             # DAO 内部小工具：错误记录 / 当前时间 / 可空 id / LIKE 转义 / 空串处理
   │  ├─ Database.h/.cpp       # 数据库连接：PRAGMA、按 user_version 迁移、建表 DDL
   │  ├─ BookDao.h/.cpp        # 条目 CRUD + 书架查询（筛选 / 搜索 / 排序 / 分页）
   │  ├─ FileDao.h/.cpp        # 条目文件：增删改查、MD5 去重、丢失/损坏状态
   │  ├─ ChapterDao.h/.cpp     # 章节 / 分卷：整本事务替换
   │  ├─ ReadingDao.h/.cpp     # 阅读进度 UPSERT、历史事件/统计（支持按漫画/小说过滤）、待读清单重排与成员查询
   │  └─ OrganizationDao.h/.cpp# 标签、合集、收藏夹（树）、手动分类（树）
   └─ ui/
      ├─ Theme.h                 # 全局配色：纸白 / 墨色 / 赭石棕
      ├─ Glyphs.h                # Segoe MDL2 字体图标字符码 + 转 QIcon 小工具
      ├─ FlowLayout.h            # 自动换行的流式布局（标签胶囊用；简介页小池 / 设置页大池共用）
      ├─ Motion.h                # 全局动效参数：时长 / 缓动 / 颜色插值（只用于按钮等局部微动效）
      ├─ CornerPath.h            # 四角可分别指定半径的圆角矩形路径（工具函数）
      ├─ FramelessWindow.h/.cpp  # 无边框圆角主窗口：原生命中 + 自绘卡片/阴影 + 双层毛玻璃刷新
      ├─ TitleBar.h/.cpp         # 吸顶标题栏：标题 + 三按钮（WinButton 带 hover/press 微动效）+ 毛玻璃绘制
      ├─ CoverPlaceholder.h/.cpp # 封面：有真实封面就圆角铺满绘制，没有就浅色纸白淡出 + 居中宋体大字
      ├─ SideBar.h/.cpp          # 左侧导航窄栏（76px）：溢出菜单 / 阅读 / 书架 / 设置
      ├─ TopBar.h/.cpp           # 顶部工具栏（46px）：常用工具 + 右侧可展开搜索框 + 毛玻璃
      ├─ AppShell.h/.cpp         # 主界面外壳：导航 + 工具栏 + 页面栈 + 导入菜单 / 队列 / Toast + 全局 QSS
      └─ pages/
         ├─ ReadingPage.h/.cpp   # 阅读页（启动页）：真实数据驱动的继续阅读、待读清单、阅读历史、阅读统计，支持全部 / 漫画 / 小说筛选
         ├─ ShelfPage.h/.cpp     # 书架页：真实书架数据（网格/列表、排序/筛选/搜索、右键菜单）
         ├─ BookDetailPage.h/.cpp# 简介页（当前页模式）：默认只读，点「编辑」修改标题/作者/简介；1~5 星评分 + 重置评分；标题 / 评分下方、操作按钮上方为标签区，默认只显示已选标签，点「添加」展开设置页小池 + 自定义标签入口 + 文件信息
         └─ SettingsPage.h/.cpp  # 设置页：7 个分类；已接入“简介页打开方式”和「标签」大池（自定义分组 / 标签 / 恢复默认）/ 固定小池配置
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
- [x] 阅读页占位（第 5 步骨架，已在第 10 步替换为真实数据）：全部 / 漫画 / 小说 筛选胶囊、继续阅读、待读清单、阅读历史、阅读统计 —— 给小说留出和漫画同等的阅读空间
- [x] 书架页占位：15 张书卡（9 漫画 + 6 小说），封面统一「浅色纸白淡出 + 居中宋体大字」，内容区限宽 1000px 居中，最窄 960px 窗口和最大化都排得下
- [x] 设置页占位：左侧 7 个分类（通用 / 外观与主题 / 阅读 / 标签 / 书架与分类 / 导入 / 隐私与高级），右侧详情点分类切换标题与占位行；已接入「简介页打开方式」与「标签」大池 / 固定小池（真正的开关 / 其余选项第 12 步接入）
- [x] 溢出菜单：纸白主题样式，条目与快捷键先按需求文档列出来（目前是禁用占位）
- [x] 配色集中到 `src/ui/Theme.h`，删除了演示用的 `DemoContent`
- [x] **数据层（第 6 步）**：`src/data/` 15 张 SQLite 表 + 迁移（`PRAGMA user_version`）+ 5 组 DAO（Book / File / Chapter / Reading / Organization）+ `src/app/AppSettings`（QSettings 封装）
- [x] 第 9 步给 `AppSettings` 增加了 `ui/bookDetailMode`（默认 `page`，允许 `page / popup / sidebar`，非法值回退 `page`），测试覆盖默认值不落盘 / 非法值回退 / 持久化
- [x] 启动时创建并打开书库数据库：开发期默认 `F:\my\MojuanReader-data\mojuan.db`（仓库外，个人数据与软件分离）；书库只有一种，测试时走同一套目录和代码，只是导入的样本不同；首次启动位置选择弹窗之后再做，不再默认写 C 盘 AppData
- [x] 自动化测试 `MojuanDataTests`：21 个用例覆盖迁移、各 DAO 的增删改查 / 过滤排序 / 事务回滚 / 级联删除、`TagCatalog` 标签大池与自定义分组 / 标签、`AppSettings` 默认值 / 夹取 / 持久化 / 信号，全部通过（本机约 0.8 秒）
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
  - 空书库 / 无匹配 / 读取失败各有独立空状态；点击卡片打开正式简介页（第 9 步，当前页模式）
  - 右键菜单：查看简介 / 开始阅读（第 11 步接入，当前 Toast 提示）/ 在文件夹中显示（Windows 用 Explorer `/select`）/ 从书库移除（二次确认，删库内副本和封面，link 引用的原文件不动）
  - 顶部「导入」按钮弹出菜单：压缩包（ZIP/CBZ 多选）与文件夹分开选择；走后台 `ImportQueue`，右下角 Toast 显示进度和批次汇总（新增 / 重复 / 不支持 / 失败），完成后自动刷新书架
  - 已实际验证：UI 导入新增 1 本（18 本）实时刷出；再次移除后数据库回到 17 books / 17 files / 17 chapters，covers 17 / files 子目录 17 同步清理
  - 修复两个 Qt 分层透明窗口细节：书架画布/卡片悬停改为铺满纸白底并让父容器联动重绘，消除 110% DPI 下悬停卡片右缘 1px 漏桌面缝隙
- [x] **简介页 + 标签 / 收藏基础（第 9 步）**：
  - 新增 `BookDetailPage`（当前页模式）：从 `BookDao / FileDao / ChapterDao / OrganizationDao` 读真实数据，展示封面、标题、作者、类型、格式、页数 / 章节、大小、导入时间、文件路径
  - 简介页整体 UI 重做：顶部是封面 + 标题 / 作者 / 评分 / 标签 / 操作按钮的 Hero 卡（标签区按需求放在标题 / 评分下方、操作按钮上方），下面左右两栏是「简介」与「文件信息」；不再把标签卡放到页面最底部
  - 简介默认只读：标题 / 作者 / 简介全部是干净的文字排版，不常驻输入框；只有点击「编辑」按钮才切到编辑视图，出现标题 / 作者 / 简介输入框和「取消 / 保存修改」；取消直接丢弃本次改动，保存时标题为空会拦截并提示；保存调用 `BookDao::update()`，返回书架后卡片标题同步刷新
  - 评分（第 9 步修订三）：1~5 颗星写回 `books.favorite_level`（0 = 未评分，1~5 = 星级），再次点击当前星级可清除；状态显示「已评分 · N 星 / 未评分」，右侧有独立的「重置评分」文字按钮，误触星标后可一键清零（0 分时按钮置灰）。收藏夹（`favorite_folders / favorite_books`）是独立表，等收藏夹 UI 接入时再拆分语义，界面文案不再把“收藏”和“评分”混在一起
  - 标签大池（`src/data/TagCatalog.h`，本步修订）：漫画 117 个 / 小说 130 个内置标签，按题材 / 设定 / 风格 / 形式 / 篇幅与状态等分组；`defaultSmallPool()` 给出每类默认 12 个固定小池标签，`normalizeSelected()` 负责去重、去空、过滤未知标签并按大池顺序排序；大池只是候选目录，不写进数据库
  - **标签大池扩展（修订二）**：设置页「标签」大池下方新增「自定义分组与标签」——可新建分组名、往分组里添加 / 连续添加自定义标签、单个删除自定义标签或整组删除；自定义分组 / 标签同样可以勾选进固定小池，简介页「添加」面板立即能看到；大池标题右侧也有独立的「恢复默认」，只清空当前类型（漫画 / 小说）的自定义分组与标签，并同步把固定小池里残留的自定义标签剔除（内置标签与小池的其他选择不动）
  - **标签大池扩展（修订三）**：每个内置分组（含题材 / 设定 / 风格等）也带「＋ 添加标签」入口，可往内置分组追加自定义标签；追加的标签带 `×` 可单独从大池删除，删光后不保留空壳；它们与内置标签一样可以勾入固定小池，仍统一存在 `ui/tagBigPoolCustomComic / ui/tagBigPoolCustomNovel`（与内置分组同名的条目在归一 / 合并时追加到对应内置分组末尾，内置标签本身不可删改）
  - 设置页「标签」分类：顶部在「漫画标签 / 小说标签」间切换；中间显示「固定标签小池」数量、已选胶囊预览（点胶囊即可移出）、「恢复默认」按钮；下方按组展示整座标签大池（内置分组 + 自定义分组），点任一胶囊即可加入 / 移出固定小池，选中态与预览、数量实时同步；空分组 / 重名 / 与内置分组或标签冲突 / 非法输入会在页内给出提示
  - 标签小池持久化到 `AppSettings` 的 `ui/tagPoolComic` / `ui/tagPoolNovel`（换行分隔字符串）：键不存在 → 用内置默认小池；键存在但为空 → 用户主动清空的小池；写入前统一 `normalizeSelected()` 归一（会带当前类型的自定义大池一起校验）
  - 简介页标签区（放在 Hero 卡内、标题 / 评分下方、操作按钮上方）：默认只显示这本书已有的标签（`# 名称 ×` 胶囊，点击移除），不显示不属于它的标签、没有常驻输入框；点右上角「添加」才展开 `QFrame#TagAddPanel` 面板，里面只显示设置页配置好的固定小池（可含自定义大池标签；小池为空时给提示），胶囊点击即加入 / 移出（内置大池标签走 `ensureTag(name, "genre")`，自定义大池标签走 `ensureTag(name, "custom")` / `removeTagFromBook()`），按钮同时变为「收起」
  - 自定义标签入口：面板底部先显示「＋ 自定义标签…」按钮，点击后才展开输入行（`QLineEdit#Field` + 添加 / 取消）；回车或点「添加」走 `ensureTag(name, "custom")`，与已选标签重名（忽略大小写）会提示并全选输入框
  - 添加 / 移除标签后面板保持展开，已选区、胶囊选中态、按钮文案同步刷新；小池内容来自设置页，不在简介页重复展示全量大池
  - 「开始阅读」暂为 Toast（第 11 步接入阅读窗口）；「在文件夹中显示」沿用书架 Explorer `/select` 逻辑
  - 第 10 步在「开始阅读」右侧新增「加入待读 / 移出待读」按钮（读写 `reading_list`，状态实时切换）；「开始阅读」Toast 文案改为「阅读窗口将在第 11 步接入」
  - 设置页「通用 → 简介页打开方式」三选一：`当前页 / 弹窗 / 侧栏`，目前只实现并启用「当前页」，另外两项禁用占位；选择值存 `AppSettings` 的 `ui/bookDetailMode`，后续补界面时直接读取
  - 当前页模式返回书架时保留原有搜索 / 筛选 / 排序 / 视图和滚动位置；`TopBar` 在书架 ↔ 简介之间保留搜索框文字和展开状态
  - 修复一个 QSS 级联坑：`QScrollArea::viewport()` 上直接写 `background: transparent` 会级联覆盖页面里所有子控件的背景（主按钮变成透明底白字），改为只匹配 `#PageViewport` 的 ID 选择器；书架 / 设置 / 简介三页一并修正
- [x] **阅读页接入真实数据（第 10 步）**：
  - `ReadingPage` 构造传入 `Database*`，四块内容全部来自真实查询：继续阅读（`BookDao::list(Sort::LastReadDesc)` + `ReadingDao::progressFor`，最多 6 张卡片）、待读清单（`reading_list` + 进度，最多 6 行，行尾 `×` 直接移出）、阅读历史（`recentHistory(50)` 客户端按类型过滤，最多 6 条时间轴）、阅读统计（今日 / 近 7 天 / 累计 / 次数四个统计块 + 近 14 天柱状图，今日柱用赭石强调，无记录为浅灰占位柱）
  - 顶部「全部 / 漫画 / 小说」筛选同时作用于四块；`ReadingDao` 新增按类型过滤的统计查询 `totalDurationSecondsFor / historyCountFor / durationByDayFor`（经 `books.type` 联表过滤）与 `isInReadingList(bookId)`，原方法改为委托 `nullopt` 不过滤
  - 顶部工具栏接入：「继续阅读」打开最近阅读那本书的简介页；「添加待读」弹出未加入待读的书单（标题 A–Z，最多 20 项），点选即写入 `reading_list` 并 Toast 提示，全部已加入时给出禁用提示
  - 书架右键菜单新增动态「加入待读 / 移出待读」；简介页新增同名按钮，与顶部菜单、阅读页行尾 `×` 共用同一套 `ReadingDao`，任一处改动后阅读页切回即刷新
  - 各块都有真实空状态（无进度 / 待读为空 / 无历史 / 零统计）和读取失败卡片；点击继续阅读卡片先进入该书简介页（阅读窗口第 11 步接入），从简介返回阅读页保留滚动位置
  - 自动化测试 `MojuanDataTests` 在 `historyStatsAndPrune` 补充漫画 / 小说分开统计断言，在 `readingListReorder` 补充 `isInReadingList` 断言（总用例数仍 21），`MojuanImportTests` 7 个用例保持通过
  - UI 实测：筛选「全部 / 漫画 / 小说」、顶部「继续阅读」打开最近读过的简介、顶部「添加待读」菜单选择后写入数据库、待读行尾 `×` 移出、简介页「加入待读 / 移出待读」双向切换并持久化均通过；修复待读清单多行时因缺少底部 stretch 被纵向均匀拉开的问题；实测后已用备份还原开发书库（17 本干净样本，0 进度 / 0 历史 / 0 待读）并检查空状态

## 主界面骨架（第 5 步，配合源码看）

```
窗口矩形（FramelessWindow，分层透明 + 自绘圆角纸白卡片 + 自绘阴影）
├─ TitleBar        吸顶 38px，浮在最上层，画毛玻璃（标题「墨卷」+ 最小化/最大化/关闭）
└─ AppShell        铺满整个卡片，由 FramelessWindow::updateCardLayout() 设置几何
   ├─ SideBar     x=0..76，整高；顶部留给标题栏，下面依次是 三道杠 / 阅读 / 书架 / 设置
   ├─ pageStack   x=76..右，y=0..底（页面从卡片最顶部开始铺，内容才能从毛玻璃下面穿过）
   │  ├─ ReadingPage   独立 QScrollArea，内容顶部留 38+46+20 的空白
   │  ├─ ShelfPage     独立 QScrollArea，内部限宽 1000 居中
   │  ├─ SettingsPage  独立 QScrollArea
   │  └─ BookDetailPage 独立 QScrollArea（第 9 步，简介当前页模式；只能从书架进入）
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
  - 历史：`addHistory`、`recentHistory`（联表 `books` 带出书名与类型）、`historyForBook`、`totalDurationSeconds(since)`、`historyCount(since)`、`durationByDay(since)`（按本地自然日 `strftime('%Y-%m-%d', ..., 'localtime')` 聚合）、`pruneHistory(keep)`；第 10 步新增按类型过滤的重载 `totalDurationSecondsFor(since, optional<BookType>, error)`、`historyCountFor(...)`、`durationByDayFor(...)`（经 `books.type` 联表过滤，`nullopt` 表示全部类型），原签名委托新方法保持兼容；
  - 待读：`addToReadingList`（重复加入忽略，新条目排末尾）、`removeFromReadingList`、`readingList`、`reorderReadingList`（事务批量更新 `sort_order`）、`isInReadingList(bookId)`（第 10 步新增，供简介页 / 书架菜单判断显示「加入待读」还是「移出待读」）。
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
| `ui/bookDetailMode` | `page` | 简介页展示方式：`page`（当前页，已实现）/ `popup`（弹窗，待实现）/ `sidebar`（侧栏，待实现），非法值回退 `page` |
| `ui/tagPoolComic` | 漫画默认 12 个 | 漫画固定标签小池，换行分隔；键不存在用 `TagCatalog::defaultSmallPool(Comic)`，键存在但为空 = 主动清空；允许含自定义大池标签 |
| `ui/tagPoolNovel` | 小说默认 12 个 | 小说固定标签小池，语义同上（`defaultSmallPool(Novel)`） |
| `ui/tagBigPoolCustomComic` | 空 | 漫画标签大池的自定义分组 / 标签，紧凑 JSON 数组 `[{"title":"我的收藏","tags":["想重看"]}]`；键不存在 = 只有内置大池；清空自定义内容时删除该键 |
| `ui/tagBigPoolCustomNovel` | 空 | 小说标签大池的自定义分组 / 标签，语义同上 |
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
- **右键菜单**：查看简介（`openInfo` 发 `bookOpenRequested(bookId)`，由 `AppShell` 切到 `BookDetailPage` 当前页）、开始阅读（Toast：第 11 步接入）、加入待读 / 移出待读（第 10 步接入，动态文案，调用 `ReadingDao` 并 Toast 提示）、在文件夹中显示（`QProcess::startDetached("explorer.exe", {"/select," + path})`）、从书库移除（`QMessageBox` 二次确认 → `BookDao::remove()` → 只删 `files/`、`covers/` 内的库内副本，`pathIsUnder()` 防止误删 link 的原文件）。
- **刷新**：`reload()` 清掉旧卡片 host（`hide()` + `deleteLater()`，防止在卡片自己的信号里析构）后重建网格/列表，并 `emit contentChanged()` 让外壳重抓毛玻璃；`reloadKeepingScroll()` 在重建前记住滚动条位置，重建后用 `QTimer::singleShot(0)` 放回，用于从简介页返回书架。

### 2. 顶部工具栏与 AppShell 的接线（`TopBar.*` / `AppShell.*`）

- `TopBar::rebuildTools()` 把「导入 / 网格 / 列表 / 排序 / 筛选」做成 `QToolButton`，点击发 `toolTriggered(id, globalPos)`（附屏幕坐标，菜单弹在按钮下方）；`view_grid / view_list` 为 checkable，由 `AppShell::syncShelfToolState()` 同步选中态。
- `AppShell::onToolTriggered()` 分发：导入 → `showImportMenu()`（`QFileDialog::getOpenFileNames` 多选 `.cbz/.zip` 或 `getExistingDirectory` 选文件夹）→ `startImport(paths)` 创建 `ImportQueue`（读取 `AppSettings::fileTransferRule()/zipEncoding()`）。
- 队列信号：`progress` → Toast 实时显示第几本/总数；`batchFinished` → 刷新 `ShelfPage::reload()` 并 Toast 汇总（新增/重复/不支持/失败，失败附首条原因）；`queueIdle` → `deleteLater` 队列对象并复位 `m_importRunning`。
- `TopBar::searchTextChanged` 直连 `ShelfPage::setSearchText`；顶部搜索框收起时会 `clear()`，自动恢复全部结果。

### 3. 两个踩过的 Qt 细节

- **封面铺图**：`CoverPlaceholder` 先按圆角 `clipPath` 裁剪，`KeepAspectRatioByExpanding` 居中铺满，再内缩 0.5px 画一圈 `kHairline` 描边；透明图先铺 `kPaper` 底。
- **分层透明窗口的 1px 漏缝**：本机 110% 缩放下，`BookCard` 悬停重绘时局部脏区边缘可能漏出 1px 桌面。处理方式是 `BookCard::paintEvent` 先整块铺 `Theme::kPaper`，悬停圆角底自己 `drawRoundedRect`；进入/离开悬停时让父容器 `update()`；同时书架网格/列表宿主设 `WA_StyledBackground`、`#PageCanvas` 用纸白不透明底。

## 简介页与标签 / 收藏基础（第 9 步，配合源码看）

```
ShelfPage::openInfo(bookId) --bookOpenRequested--> AppShell::showBookDetail(bookId)
  └─ BookDetailPage::loadBook(bookId)
       ├─ BookDao::findById          -> 封面 / 标题 / 作者 / 简介 / 出版信息 / favorite_level
       ├─ FileDao::listByBook        -> 格式 / 文件大小 / 路径
       ├─ ChapterDao::listByBook     -> 漫画页数（word_count）或小说章节数
       └─ OrganizationDao::tagsForBook -> 标签胶囊
返回：TopBar「返回书架」--detail_back--> AppShell::showPage(1)
       ├─ ShelfPage::reloadKeepingScroll()  # 保留搜索 / 筛选 / 排序 / 视图 / 滚动位置
       └─ TopBar::setPage(1)                # 恢复书架搜索框文字与展开状态
```

### 1. 当前页模式（`src/ui/pages/BookDetailPage.*`）

- `AppShell` 的 `QStackedWidget` 在第 0 阅读 / 1 书架 / 2 设置之后，又加了第 3 页 `BookDetailPage`；进入简介时左侧导航仍高亮「书架」，`TopBar::setPage(3)` 只显示「返回书架」并隐藏搜索按钮。
- `showPage(int index)` 只接受 0~2；简介页只能通过 `showBookDetail(bookId)`（书架卡片单击或右键「查看简介」）进入。返回时 `showPage(1)` 发现当前是简介页就调用 `reloadKeepingScroll()`，否则照旧 `reload()`。
- **只读 / 编辑双视图**：标题 / 作者 / 简介输入框放在 `m_editView` 中，初始 `hide()`，所以默认页面只有 `QLabel#DescText` 正文显示；`enterEditMode()` 用 `QSignalBlocker` 从 `m_book` 回填三个输入框、隐藏只读视图与「编辑」按钮并聚焦标题全选；`leaveEditMode()` 反向切回，取消时不需要额外回滚（下次进入会重新回填）。保存前逐字段比较 `m_book`，完全没改就直接退出编辑态，不白写一次 `updated_at`。
- **只读正文排版**：`m_descDisplay` 设了 `setTextFormat(Qt::PlainText)`，避免简介里出现 `<...>` 时被 `QLabel` 当富文本解析；`wordWrap(true)` + 默认 `Preferred` 尺寸策略让长段落自动折行并撑高卡片（不要设 `QSizePolicy::Ignored`，否则会丢掉 heightForWidth）。空简介显示弱提示“还没有简介，点击右上角「编辑」补上一段介绍。”，用动态属性 `empty` 切换弱色。
- **评分（修订三）**：5 个 `QToolButton#StarBtn`，悬停 `Enter / Leave` 事件用 `eventFilter` 做预览；点击第 N 颗写入 `favorite_level = N`，再次点击同一颗写回 0（未评分）。QSS 用动态属性 `filled` + `unpolish/polish` 切换金色 / 灰褐色；`FavoriteState` 用 `active` 属性区分“已评分 · N 星”和“未评分”。星级右侧的 `QPushButton#TextLinkBtn`「重置评分」在 `favoriteLevel > 0` 时可点，一键清零回未评分；该字段被书架“只看收藏 / 收藏优先”复用的历史语义留待收藏夹 UI 接入时拆分。
- **已选标签 + 添加面板**：`refreshTags()` 只重建已选标签胶囊（`QPushButton#TagChip`，整块可点移除）；默认不显示任何候选池。点右上角 `m_addTagBtn`（「添加」/「收起」）切换 `m_addPanel`（`QFrame#TagAddPanel`）显示与否：面板里的 `m_poolHost + FlowLayout` 只放 `AppSettings` 当前类型的固定小池（`smallTagPool()` → `comicTagPool()/novelTagPool()`），每个 `PoolChip` 选中态 = 该书是否已有此标签，点击走 `togglePoolTag(name)` 调 `addTagByName(name, "genre")` 或 `removeTag()`；小池为空时面板只显示提示文案。`loadBook()` 切换书籍时先 `closeAddPanel()`，自定义输入框清空并折叠。
- **自定义标签**：面板底部常驻虚线按钮 `m_customRevealBtn`（「＋ 自定义标签…」），点击才 `setCustomTagRowVisible(true)` 显示 `m_customRow`（`QLineEdit#Field` + 添加 / 取消）；回车或「添加」走 `addCustomTag()` → `addTagByName(name, "custom")`，成功后清空并保持输入焦点；重名时提示“已经有这个标签了”并全选；取消只折叠输入行。
- **标签区高度不抖**：`m_tagsHost->setMinimumHeight(26)` 让“还没有标签”占位行和一行标签胶囊高度一致，加第一枚 / 移除最后一枚标签时下方内容不会上下跳 10px。
- **文件信息**：格式取 `BookFile::kind`；页数沿用第 8 步约定——漫画取 `chapters.first().wordCount`（导入时暂存页数）；小说若以后接入则显示“N 章 · M 字”；文件大小累加 `BookFile::fileSize` 后格式化为 B / KB / MB / GB。

### 2. 设置里的“简介页打开方式”与「标签」大池 / 小池

- `AppSettings` 新增键 `ui/bookDetailMode`，默认 `"page"`，允许 `"page" / "popup" / "sidebar"`，读到非法值回退 `"page"`；读取默认值不会写入配置。
- `SettingsPage` 构造时注入 `AppSettings*`（`SettingsPage(AppSettings *settings, QWidget *parent)`）；「通用」分类第一行是真实控件：`当前页`（选中且可点）/ `弹窗`（禁用 + tooltip「后续步骤实现」）/ `侧栏`（禁用 + tooltip）。使用 `QButtonGroup` 互斥，点击可用的胶囊调用 `setBookDetailMode()`。
- 设置页新增「标签」分类（插入在第 4 项，后面的分类顺延）：`buildTagPoolSettings()` 先显示「漫画标签 / 小说标签」切换胶囊（`m_tagPoolKind`），再显示「固定标签小池」摘要（已选数量 `m_smallPoolCount` + 预览 `FlowLayout` + 「恢复默认」按钮），下方按 `TagCatalog::groupsFor(type)` 的组渲染内置大池；每枚大池胶囊是 `QPushButton#PoolChip`（checkable），点选 / 取消调用 `toggleSmallPoolTag(name, checked)`，预览胶囊点击调用 `removeSmallPoolTag(name)`，所有改动立刻写回 `AppSettings` 的 `ui/tagPoolComic` / `ui/tagPoolNovel` 并 `refreshSmallPoolUi()` 同步数量、预览和大池选中态
- 修订三起，`TagCatalog::normalizeCustomGroups` 不再丢弃与内置分组同名的条目：用内置分组名作标题表示“往该内置组追加自定义标签”，标签校验仍跳过全部内置标签并跨组去重，删光后不保留空壳；`mergedGroupsFor` 把这些标签追加到对应内置分组末尾，`allTagsFor(type, custom)` 改为遍历合并结果。设置页每个内置分组行都渲染 `＋ 添加标签` 按钮与追加标签（带 `×` 删除），`commitAddCustomTag` 遇到内置分组名会按需新建/复用同名自定义条目，`removeCustomTag` / 大池「恢复默认」继续沿用同一套 JSON 存储。
- 修订二起，大池标题右侧还有独立的「恢复默认」按钮（`resetBigPoolToDefault` → `setCurrentCustomGroups({})`），只清当前类型的内置之外内容；下方「自定义分组与标签」直接读 `TagCatalog::CustomGroups`：`createCustomGroup` 新建分组名（拒绝与内置 / 已自定义分组重名），`beginAddCustomTag` / `commitAddCustomTag` 在组内展开输入行并写入 `ui/tagBigPoolCustomComic` / `ui/tagBigPoolCustomNovel`（紧凑 JSON），`removeCustomTag` / `deleteCustomGroup` 可单项或整组删除。`AppSettings::set*CustomTagGroups()` 保存归一后的自定义大池后，会自动把固定小池里已不存在于大池的标签清掉（内置标签保留），并由 `TagCatalog::normalizeSelected(wanted, type, customGroups)` 统一校验。`currentSmallPool()` 始终经 `AppSettings` 读取，所以自定义大池标签可直接进小池、再出现在简介页的添加面板里
- `AppSettings` 读写语义：`comicTagPool()/novelTagPool()` 遇到「键不存在」返回 `TagCatalog::defaultSmallPool(type)`；遇到「键存在但为空」返回空列表（表示用户主动清空小池）；写入前统一 `TagCatalog::normalizeSelected()` 归一并过滤未知标签；设置默认值且键未落盘时不写寄存器
- 目前 `BookDetailPage` 只实现了当前页模式；弹窗 / 侧栏留到后续补界面时复用 `bookDetailMode()` 分流。

### 3. 这一步的 UI 实测（本机 1467×909 窗口区域）

- 数据层与导入自动化测试全部通过（`MojuanDataTests` 21 用例，含 `tagCatalogIntegrity`、`customTagCatalogAndSettings`、标签小池断言；`MojuanImportTests` 7 用例）。
- 默认只读视图：封面 / 类型与格式角标 / 标题 / 未收藏 0 星 / 13 页 / 379.2 KB / 导入时间 / 两行完整路径显示正常；简介卡里没有任何常驻输入框，空简介显示弱提示。
- 点「编辑」→ 出现标题 / 作者 / 简介输入框与「取消 / 保存修改」；改标题后点「取消」→ 直接回到只读视图，数据库字段不变。
- 再次点「编辑」→ 填入中文标题、作者与三段长简介 →「保存修改」→ 回到只读视图，正文按卡片宽度自动折行、段落间距正常、简介卡随内容撑高；数据库 `books` 对应字段更新，顶部作者行同步刷新。
- 收藏评分：点第 4 颗星 → 界面显示“已收藏 · 4 星”，数据库 `books.favorite_level = 4`，Toast「已收藏并评分：4 星」。
- 设置页「标签」：默认漫画小池显示「已选 12 个」+ 12 枚预览胶囊；大池分 9 组完整展示、已在小池内的标签高亮；点大池「推理」→ 数量变 13、预览多出 `# 推理 ×`、大池「推理」高亮；点预览 `# 热血 ×` → 数量回到 12、大池「热血」取消高亮、`ui/tagPoolComic` 实时写入；切换「小说标签」→ 显示小说默认 12 个；重启应用后读回修改过的漫画小池（包含推理、不含热血）；点「恢复默认」→ 回到 12 个默认漫画标签。
- 简介页标签卡（默认）：只有已选标签区（0 枚时显示空状态提示），不显示全量大池、没有常驻输入框；点右上角「添加」→ 按钮变「收起」，下方展开「常用标签小池 · 漫画 · 可在『设置 → 标签』调整」面板，正好是设置里配置的 12 枚标签 + 底部「＋ 自定义标签…」按钮。
- 小池点选：点「热血」→ 已选区出现 `# 热血 ×`、计数「已选 1」、小池胶囊高亮、Toast「已添加标签『热血』」，数据库 `book_tags` 关联 `热血 (genre)`；点「＋ 自定义标签…」→ 才出现输入行，粘贴“朋友推荐”点「添加」→ 已选区出现 `# 朋友推荐 ×`、计数「已选 2」，数据库 `tags.kind = 'custom'` 正确。
- 返回保留：书架滚动到中下部后点卡片进简介再点「返回书架」，截图对比滚动位置一致；搜索 `Ubunchu` 筛出 5 本 → 进简介 → 返回，搜索框仍显示 `Ubunchu` 且结果仍是 5 本。
- 设置页「通用 → 简介页打开方式」显示 `当前页` 选中胶囊，`弹窗 / 侧栏` 灰色禁用。
- 测试用开发库 `F:\my\MojuanReader-data\mojuan.db` 在测试前用 SQLite backup 备份、测试后还原，书库仍是 17 本干净的测试样本（`tags / book_tags` 为空）；测试写入的 `ui/tagPoolComic / ui/tagPoolNovel` 注册表键也已清掉，恢复默认小池状态。
- 修订二实测：设置 → 标签新建自定义分组「我的收藏」→ 自动展开组内输入行 → 添加自定义标签「想重看」并保持输入行继续添加 → 点该胶囊勾入固定小池（`ui/tagPoolComic` 13 个）→ 简介页顶部标签区点「添加」，小池面板末尾出现「想重看」→ 点选后书 17 关联 `想重看 (custom)`、Toast「已添加标签『想重看』」，标签区位于标题 / 评分下方、操作按钮上方；点大池右上角「恢复默认」→ 自定义键 `ui/tagBigPoolCustomComic` 被移除、小池自动回到 12 个内置默认、自定义分组消失。测试后已用备份还原 DB（17 本、简介保留、`tags/book_tags` 为 0）并移除注册表 `ui` 键。
- 修订三实测：简介页点第 5 颗星 →「已评分 · 5 星」、Toast「已评分：5 星」；点第 2 颗 →「已评分 · 2 星」；点「重置评分」→「未评分」、按钮置灰、Toast「已重置评分」，重新点亮 / 熄灭星标与 hover 星标后星标区无竖线残影。设置 → 标签点「风格」分组末尾「＋ 添加标签」→ 输入「赛博乙女」回车 → 分组内出现带 `×` 的「赛博乙女」胶囊、输入行保持展开，注册表 `ui/tagBigPoolCustomComic` 写入 `[{"tags":["赛博乙女"],"title":"风格"}]`；悬停「乙女」胶囊、移开鼠标后原位置不再出现竖线。测试后还原开发书库（17 本、0 进度 / 0 历史 / 0 待读）并清空注册表 `ui` 测试键。

### 4. 踩过的 Qt 细节

- **viewport 样式表会级联到所有子控件**：`QScrollArea` 原来写的是 `viewport()->setStyleSheet("background: transparent;")`，裸规则等价于给 viewport 及其所有后代设了透明背景，并且子控件继承的样式表优先级高于 `AppShell` 的全局 QSS —— 结果简介页的 `PrimaryBtn` 背景被盖成透明、白字几乎看不见。改成 `#PageViewport { background: transparent; }` 只命中 viewport 本身即可；三个滚动页（书架 / 设置 / 简介）统一改了。
- **搜索框跨页保留**：`TopBar::setPage()` 原本换页就 `clear()` 搜索框；但简介页是书架的“子页面”，如果直接清空，返回后书架仍按旧关键词过滤、搜索框却空了。现在 `setPage(3)` 只隐藏搜索框并暂存展开宽度，`3 -> 1` 时恢复文字 / 宽度，其它换页仍照旧清空。
- **路径字符串的换行高度**：`QLabel` 设了 `wordWrap(true)` 又设 `QSizePolicy::Ignored` 会丢掉 heightForWidth 标志，导致路径被裁掉；保持默认策略后完整折成两行显示。
- **只读 QLabel 也会“认 HTML”**：`QLabel` 默认 `AutoText`，简介里如果出现 `<`、`>` 可能被当成富文本标签吞掉；必须 `setTextFormat(Qt::PlainText)`。
- **可勾选胶囊 + 重建**：标签胶囊用 `setCheckable(true)` 但 QSS 要单独写 `QPushButton#PoolChip:checked`（与 `Chip`、`TagChip` 区分）；设置页大池点选后不销毁按钮，只 `refreshSmallPoolUi()` 同步 checked 与预览；简介页面板每次加 / 移除后 `rebuildAddPanel()`，点击回调只捕获标签名、不捕获按钮指针，旧按钮 `hide() + deleteLater()` 避免在自身 `clicked` 栈里析构。
- **动态重建行时的悬空指针**：`SettingsPage::showCategory()` 用 `deleteLater()` 延后销毁旧行控件，所以切分类 / 切漫画小说前先把 `m_tagPoolButtons`、`m_smallPoolPreviewHost`、`m_smallPoolPreviewLayout`、`m_smallPoolCount` 清空，避免 `refreshSmallPoolUi()` 访问已提交销毁的控件。
- **分层透明窗口的 1px 透底竖线（修订三修复）**：窗口用 `WA_TranslucentBackground` 自绘圆角 + 阴影；本机缩放 1.14583 不是整数，当子控件（如评分文字 `QLabel#FavoriteState`、`QPushButton#PoolChip`）重绘且脏区右边缘正好落在物理像素整边界时，Qt 会把右侧多出的 1 个物理像素列清成透明，父卡片又没被标脏，于是露出桌面（截图里像一条 1px 黑色静止光标，失焦 / 移走鼠标都不消失，缩放窗口触发全量重绘才消失）。修复思路：不整窗重绘，只在受影响的小区域把父级不透明卡片一起标脏——简介页 `scheduleStarRowHeal()` / 星级区 `Resize` 事件里让 Hero 卡片重画整条星级带；设置页 `healChipEdge()` 只让详情卡片重画胶囊右缘 5×30 逻辑像素窄带，`healPreviewRegion()` 重画小池预览区。这样既补回被清掉的像素列，又几乎不增加绘制开销。
- **加第一枚标签时页面抖动**：已选标签区从空状态文案变成 26px 高胶囊会让下方整体跳 10px；给 `m_tagsHost` 设 `setMinimumHeight(26)` 后空状态 / 一行标签高度一致，不再跳。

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

运行自动化测试（数据层 21 个 + 导入 7 个用例）：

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
- `f691981` 第 8 步书架页 + 导入入口（真实书架数据、网格/列表、排序/筛选/搜索、右键菜单、导入菜单与 ImportQueue 进度 Toast，UI 导入/移除实测通过）
- `ab51ed6` 第 9 步修订二：标签大池支持自定义分组 / 标签与独立「恢复默认」（`ui/tagBigPoolCustomComic / ui/tagBigPoolCustomNovel`，JSON 归一、清空即删键、同步清理小池残留）；简介页标签区移到标题 / 评分下方、操作按钮上方；`MojuanDataTests` 增至 21 个用例；开发书库 17 本测试漫画写入中文简介；新增 `docs/ai-api-design.md` 仅设计 AI API
- 最新提交：第 9 步修订三：简介页评分独立成「评分」并新增可一键清零的「重置评分」（`favorite_level` 0 = 未评分）；标签大池内置分组也可「＋ 添加标签」追加自定义标签（`TagCatalog` 归一 / 合并与设置页 UI、测试同步更新）；修复非整数缩放下分层透明窗口子控件重绘右侧 1px 透底竖线（简介页星级区、设置页标签胶囊 hover / 选中）；`MojuanDataTests` 仍 21 个用例、`MojuanImportTests` 9 个用例通过

`build/` 已在 `.gitignore` 里忽略，只跟踪源码、README、docs 截图与 `.gitignore`。

```powershell
git -C F:\my\MojuanReader log --oneline      # 看提交历史
git -C F:\my\MojuanReader status             # 看工作区状态
git -C F:\my\MojuanReader diff               # 看未提交改动
```

## 已知问题（待处理）

- 第 9 步修订三已完成：评分与“收藏”文案拆分（`favorite_level` 暂继续兼容书架“只看收藏 / 收藏优先”，等收藏夹 UI 接入后再拆分语义）；评分可一键重置；标签大池内置分组可追加自定义标签；分层透明窗口 1px 透底竖线已修（星级区 / 标签胶囊）。
- 第 10 步已完成：阅读页四块接入真实数据、类型筛选、空状态与错误卡片；简介页 / 书架右键菜单 / 顶部工具栏均可维护待读清单；实测后已还原开发书库（17 本干净样本，0 进度 / 0 历史 / 0 待读）。
- 第 9 步修订二：标签大池支持自定义分组与标签、大池独立「恢复默认」；简介页标签区移到 Hero 卡内（标题 / 评分下方、操作按钮上方）；开发书库 17 本测试漫画已写中文简介。
- AI 接入与 API 接口目前只有设计稿 `docs/ai-api-design.md`（本机 HTTP `/api/v1`、scope 权限、提案式写操作、MCP 适配、出站 `LlmProvider`、安全清单与分阶段实施建议），代码尚未实现，排在靠后阶段。
- 第 9 步原始功能：简介页当前页模式、只读 / 编辑双视图（点「编辑」才可修改）、1~5 星收藏评分、设置里的简介页展示方式选项均已接入并实测。
- 简介页的「弹窗 / 侧栏」两种展示方式目前只在设置里保留选项（禁用占位），界面等后续步骤补；导入弹窗统一 UI 提到靠后。
- 阅读窗口（第 11 步）尚未接入；简介页「开始阅读」与书架的「开始阅读」暂时都是 Toast 占位。
- 自动化测试未直接覆盖阅读页 UI 交互，仅覆盖数据层统计与待读成员查询；阅读页交互靠实测脚本 + 截图验证。

## 下一步（一步一审批）

> 阅读对象同时支持**漫画**和**小说**：数据层已预留 `comic / novel` 类型、小说章节、文件与进度字段；**漫画源 / 小说源设置与多平台接入放在最后做**。

1. ~~第 5 步 · 主界面骨架~~（已完成）
2. ~~第 6 步 · 数据层~~（已完成：SQLite 15 表 + 迁移 + 5 组 DAO + AppSettings + 测试）
3. ~~第 7 步 · 导入链路~~（已完成：ZipArchive + ImportService + ImportQueue；`MojuanImportTests` 7 个用例 + 17 本真实样本 183 页回归）
4. ~~第 8 步 · 书架页 + 导入入口~~（已完成：真实数据书架、网格/列表、排序/筛选/搜索、右键菜单、简介占位弹窗、顶部导入菜单 + ImportQueue 进度/汇总 Toast）
5. ~~第 9 步 · 简介页 + 标签 / 收藏基础~~（已完成：当前页简介页、只读 / 编辑双视图、1~5 星收藏评分、已选标签 + 漫画 / 小说标签池 + 自定义标签、`ui/bookDetailMode` 设置；弹窗/侧栏留待后续）
6. ~~第 10 步 · 阅读页（启动页：继续阅读 / 待读清单 / 阅读历史 / 阅读统计，接真实数据）~~（已完成：`ReadingPage` 真实数据驱动 + 类型筛选 + 空状态 / 错误卡片；`ReadingDao` 按类型统计与 `isInReadingList`；简介页 / 书架右键菜单 / 顶部工具栏接入待读清单）
7. 第 11 步 · 独立阅读窗口：漫画（单页 / 双页 / 卷轴、翻页、缩放、进度）与小说（章节、字号 / 行距 / 主题、翻页、进度、快捷键）共用窗口与进度体系
8. 第 12 步 · 设置页（先常用项，隐私 / 高级项后补）
9. 第 13 步 · 内容源设置：漫画源 / 小说源管理、启用与排序；之后再做多平台接入（放在最后）
10. 靠后阶段 · AI 接入：按 `docs/ai-api-design.md` 分阶段实现（先 `AiFacade` / 读接口 → 本机 HTTP → 提案式写 → 出站模型与内置助手 → MCP 适配）
