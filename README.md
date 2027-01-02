# 墨卷 · 本地漫画阅读器（Qt 6 版）

> **开发说明：本项目为全 AI 开发**——从早期 HTML 原型、界面配色，到 Qt 6 无边框圆角窗口、毛玻璃吸顶、文档与测试，全部由 AI 生成与迭代，仅作个人学习参考。

当前进度：**第 11 步 · 独立阅读窗口**（Qt 6.7.3 + CMake + C++17 + zlib，Windows 10 实测）。

> 原先的 Qt 5.14 + qmake 工程已整体推翻，改用本机自带的 Qt 6.7.3（`E:\Programs\Qt\Qt6.7.3`）+ CMake + MinGW 11.2。

## 目录结构

```
MojuanReader/
├─ CMakeLists.txt              # CMake 工程：主程序 + 数据层 / 导入 / 阅读内核测试（依赖 Qt Widgets/Sql/Test + zlib）
├─ README.md
├─ .gitignore                  # 忽略 build/、Qt Creator 临时文件、测试样本与压缩包等
├─ docs/                       # 设计稿（ai-api-design.md：AI 接入与 API 接口设计，仅设计未实现）与运行截图
├─ tests/
│  ├─ data_tests.cpp           # 数据层 + AppSettings 自动化测试（Qt Test，21 个用例）
│  ├─ import_tests.cpp         # 导入链路 + 后台队列自动化测试（9 个用例，含 17 本真实样本回归与 TXT 小说导入）
│  └─ reading_tests.cpp        # 第 11 步阅读内核测试（17 个用例：跨页分组 / 进度换算 / TXT 解码与切章 / 漫画文件夹页序）
├─ tools/
│  └─ import_cli.cpp           # MojuanImportTool：命令行导入入口（界面按钮接好之前的验收工具）
└─ src/
   ├─ main.cpp                 # 入口：QApplication + 打开数据库 + FramelessWindow
   ├─ app/
   │  ├─ AppSettings.h/.cpp    # 应用偏好设置（QSettings 封装：默认值 / 范围夹取 / changed 信号）
   │  └─ LibraryPaths.h/.cpp   # 书库目录约定：个人数据目录与软件/仓库分离（开发期默认 F:\my\MojuanReader-data）
   ├─ import/
   │  ├─ ZipArchive.h/.cpp     # 极简 ZIP/CBZ 只读解析：中央目录 + stored/deflate + CRC + UTF-8/GBK 文件名
   │  ├─ ImportService.h/.cpp  # 导入核心：扫描文件夹/压缩包/TXT、排页、MD5 去重、封面、copy/move/link、事务写库
   │  └─ ImportQueue.h/.cpp    # 后台导入队列：QThread worker + 独立数据库连接，进度/批次汇总/空闲信号
   ├─ reading/                 # 第 11 步阅读内核（纯数据层，不依赖 Qt Widgets，可单测）
   │  ├─ ReaderMath.h          # 双页跨页分组（封面单独 [0] [1,2] [3,4]…）与漫画 / 小说进度百分比换算
   │  ├─ ComicDocument.h/.cpp  # 漫画页源：文件夹递归扫描 / ZIP / CBZ → 有序页列表；按需解码单页、读页宽高
   │  └─ NovelDocument.h/.cpp  # 小说文本源：TXT 解码（BOM / UTF-8 / 系统编码兜底）+ 按标题切章（导入与阅读共用）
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
      ├─ ReadingWindow.h/.cpp    # 第 11 步独立阅读窗口：漫画（单页/双页/卷轴/缩放）+ 小说（主题/字号/行距/目录），整窗单 QWidget 自绘（第 11 步修订：全幅阅读 + 自动隐藏浮层工具条 + 设置面板 + 目录抽屉）
      ├─ AppShell.h/.cpp         # 主界面外壳：导航 + 工具栏 + 页面栈 + 导入菜单 / 队列 / Toast + 阅读窗口管理 + 全局 QSS
      └─ pages/
         ├─ ReadingPage.h/.cpp   # 阅读页（启动页）：真实数据驱动的继续阅读、待读清单（拖拽排序）、阅读历史、阅读统计（热力图 / 时段分布 / 月报），支持全部 / 漫画 / 小说筛选
         ├─ ReadingStatsWidgets.h/.cpp # 自绘阅读热力图（近 12 个月）与 24 小时阅读时段分布，悬停使用主题一致提示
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
- [x] **独立阅读窗口（第 11 步）**：
  - 新增独立顶层窗口 `ReadingWindow`（`Qt::Window | FramelessWindowHint` + 分层透明，自绘圆角纸白卡片与阴影，18px 阴影边距，贴屏幕边 / 最大化 / 全屏时对应边去边距去圆角）；自带顶栏（书名 + 类型角标「漫画 / 小说」+ 小说专属「目录」按钮 + 最小化 / 最大化 / 关闭）、底栏与舞台；顶栏拖动 `startSystemMove`、最大化 / 全屏时先还原到光标下同一相对位置再移交移动（沿用主窗口第 4 步的经验）、四边 6px `startSystemResize`、双击顶栏最大化、F11 全屏
  - **整窗单一 QWidget 全自绘、无任何子控件**：所有按钮 / 进度条 / 目录行都是 `Hit{QRectF, HitKind, arg}` 命中区域（`rebuildHits()`），每次状态变化 `update()` 整窗重画——刻意绕开主窗口踩过的「分层透明窗口 + 非整数 DPI，子控件局部重绘右缘漏 1px 桌面」坑
  - 漫画：`ComicDocument` 把文件夹 / ZIP / CBZ 统一读成有序页列表（与导入同一套扫描排序规则）；单页按舞台适应居中；**双页**按单行本习惯分组：封面单独 `[0]`，之后 `[1,2] [3,4] …`（`ReaderMath::spreadForPage / nextSpreadStart / prevSpreadStart`），每页各自适配半宽后并排；**卷轴**按 `displayW = 舞台宽 × 缩放` 纵向排版（页间距 6）并把宽度不足的图撑满宽，滚轮 / PageDown 滚 0.86 屏，缩放时保持滚动比例；缩放 40%~400%（×1.15 步进，`0` 复位），放大超出舞台后可拖动平移（`clampPan`），舞台左右 28% 点击翻页，双击 / 滚轮翻页；解码图 LRU 缓存（上限 `max(4, 预加载数+2)`，保护当前可见页）+ 缩放结果缓存（≤4 条，按目标尺寸 × DPR 平滑缩放），`QTimer::singleShot(0)` 预加载后续页，失败页显示占位不崩
  - 小说：`NovelDocument` 读 TXT（UTF-8 BOM / UTF-16 LE·BE BOM / 严格 UTF-8 / 系统编码 GBK 兜底），正则切章（`第 X 章/回/卷/集/部/篇/话`、`Chapter N`、序章 / 楔子 / 前言 / 后记 / 尾声 / 终章 / 番外等；第一章标题前的文字单独成「前言」；没有标题则整本一章「全文」）；正文用 `QTextDocument` + 块格式排版（首行缩进两字、行距 1.4 / 1.8 / 2.2 循环、空行段距、最后一章末尾居中「· 全 书 完 ·」），正文列宽 `min(720, 舞台宽 - 2×边距)` 居中；三套主题：**纸白 / 暖黄 / 墨黑**（舞台、文字、栏、进度条一起换色）；字号 **A− / A+** 步进 2（12~36，默认 18）；翻页语义是一屏滚动（0.88 屏），越过章底 / 章首自动切下一章 / 上一章（回到章首或章尾）；「目录」抽屉从舞台左侧浮出，显示「目录 · 共 N 章」，当前章高亮，滚轮滚目录、点行跳章并收起
  - 进度与历史：`ReadingProgress` 漫画存当前页（双页为跨页起始页、卷轴为当前可见页）+ 页数 + 百分比 + `finished`；小说存章序号 + 章内滚动比例 + 标题 id + 百分比 + `finished`；翻页 / 滚动 / 调字号后 500ms 防抖写库，关闭窗口立即写库；窗口激活且未最小化时每秒累计阅读秒数，关闭时写一条 `reading_history`（detail 如「第 2 章 · 第一章 渡口」）并按 `historyLimit` 裁剪
  - 偏好落盘：漫画模式 → `reading/mode`（single / double / scroll，`AppSettings` 白名单归一）；小说主题 → `reading/novelTheme`（paper / sepia / night）；字号 → `reading/novelFontSize`；行距 → `reading/novelLineHeight`；`AppSettings` 原有 `preloadPages / maxWindows / historyLimit / zipEncoding` 直接复用
  - 快捷键：`Esc` 关目录 / 退全屏 / 关窗口，`F11` 全屏；漫画 `← PageUp` 上页、`→ PageDown Space` 下页、`Home End` 首尾、`F1 F2 F3` 单页 / 双页 / 卷轴、`+ - 0` 缩放、`Ctrl+滚轮` 缩放、滚轮翻页；小说 `← PageUp ↑` 上翻、`→ PageDown ↓ Space` 下翻、`Home End` 章首尾、`+ -` 字号、`Ctrl+滚轮` 字号
  - 接线：`AppShell::openReader(bookId)` 统一入口——同一本书已开着就提到前面；超过 `maxWindows`（默认 1）先关掉最早打开的；按主窗口所在屏幕居中弹出（卡片宽 `qBound(900, 可用宽×0.72, 1240)` 高 `qBound(600, 可用高×0.80, 860)`，外加 18px 阴影边距），**先 `setGeometry` 再 `loadBook`**（卷轴排版与小说恢复滚动位置依赖舞台尺寸）；`loadBook` 失败就 `delete` + Toast 提示；`WA_DeleteOnClose`；`closed(bookId)` 信号回到 `AppShell` 后按当前所在页刷新阅读页 / 书架（保留滚动位置）；`FramelessWindow::closeEvent` 与 `~AppShell` 都调 `closeAllReaders()`，避免关掉主窗后进程留在后台
  - 三个入口统一改发 `readRequested(qint64)`：简介页「开始阅读」、书架右键「开始阅读」、阅读页的继续阅读卡片 / 待读行 / 历史行 / 顶部「继续阅读」；原来这些位置的占位 Toast 全部移除
  - 顺手接入**最小 TXT 小说导入**（为了让小说阅读有真实数据可测）：`ImportService::importOne` 遇到 `.txt` 走 `importTxt`——MD5 去重 → `NovelDocument` 解码切章 → 按 `copy / move / link` 放文件 → 单事务写 `books(type=novel)` + `book_files(kind=txt)` + 每章一条 `chapters`（`word_count` 记非空白字符数）；`.epub` 仍为「暂不支持」；导入文件对话框过滤器加 `*.txt`
  - 自动化测试：新增 `MojuanReadingTests`（17 个用例：跨页分组 9 组数据、跨页前后导航、漫画 / 小说百分比、TXT 四种编码解码、切章（含前言 / 无标题 / 空标题退化）、TXT 文档读取、漫画文件夹自然排序与尺寸读取）；`MojuanImportTests` 中 TXT 由「不支持」改为「已导入（2 章）」，仍 9 个用例通过；`MojuanDataTests` 21 个通过
  - UI 实测（脚本 + 截图）：从书架 → 简介 →「开始阅读」打开《Ubunchu_Ch05》漫画：单页适应、双页（第 2–3 / 12 页）、卷轴（第 2 / 12 页 · 卷轴）、卷轴放大 132%、单页放大 115%、最大化（1920×1034）均正常；从书架打开 TXT 小说《雨夜行》（测试样本，导入工具导入开发书库，测完已还原）：纸白 / 暖黄 / 墨黑三套主题、点舞台右侧翻到下一章、点左侧回上一章章尾、目录抽屉（4 章、当前章高亮、点行跳章并收起）、字号 A+ 生效且重启保持；关闭阅读窗口后 `reading_progress` 写入 `chapter_index=1, position=1.0, percent=50`、`reading_history` 写入「第 2 章 · 第一章 渡口 · 6 秒」，主界面阅读页的继续阅读 / 阅读历史 / 阅读统计立即出现对应数据；主窗口收到关闭消息时进程随阅读窗口一起退出；阅读页「继续阅读」卡片点击直接弹阅读窗口（用户手测确认）
- [x] **阅读窗口 UI 重做（第 11 步修订；改的是独立阅读窗口 `ReadingWindow`，不是侧栏「阅读页」`ReadingPage`）**：
  - 说明：上一轮误把「阅读页」当成导航页重做（commit `dbfc481`），已 `git revert`（commit `df2feef`）恢复原阅读页；本轮只重做独立阅读窗口
  - 参考 Komga / 微信读书的阅读界面：画面铺满整张卡片（`m_stageRect = m_cardRect`），去掉旧版常驻的 40px 顶栏 + 38px 底栏 + 底部一排按钮；工具条改为浮在画面上的**自动隐藏浮层**
  - 漫画浮层：顶 / 底暖黑渐变（`rgba(14,12,10,205→0)`）；顶条左侧书名 13px，右侧 36px 最小化 / 最大化 / 关闭；底条左侧页码（单页「3 / 12」、双页「2–3 / 12」、卷轴「3 / 12 · 卷轴」）+ 3px 细进度条（可拖、点轨道跳转）+ 齿轮设置按钮
  - 漫画设置面板（贴在底条右上方，暖深色 `#2a2724`）：「阅读模式」单页 / 双页 / 卷轴三选胶囊；「缩放」− / 百分比 / +（点百分比复位）
  - 小说浮层：用当前主题的实底条（顶 46px / 底 54px）+ 细分割线；底条「第 x / y 章」+ 细进度条 + 目录按钮 + 「Aa」设置按钮
  - 小说设置面板：「字号」A− / 当前字号 / A+；「行距」1.4 / 1.8 / 2.2；「主题」纸白 / 暖黄 / 墨黑（带色点）；行距改由 `setNovelLineHeight(double)` 直接写 `AppSettings`（替代旧的循环切换）
  - 浮层显隐规则：鼠标进入顶部 56px / 底部 64px 热区自动出现；点画面正中间切换显示 / 收起（收起时顺带关设置面板）；2.6s 无操作自动隐藏；设置面板或目录打开时不隐藏；鼠标离开窗口 0.5s 后收起
  - 点击语义：左 28% 上一页 / 上翻、右 28% 下一页 / 下翻（漫画卷轴模式只滚动不翻页）、中间点一下显隐浮层；浮层显示时顶条空白处仍可拖动窗口，双击顶条最大化；四边缩放热区、`Esc`（顺序：关设置面板 → 关目录 → 退全屏 → 关窗口）等快捷键保持
  - 目录抽屉重做：宽 320、头部 64px「目录 · 共 N 章」、行高 44（序号 + 标题）；当前章左侧赭石竖条 + 淡赭石底；抽屉外遮罩压暗，点抽屉外或 `Esc` 关闭
  - 实测（用 `MojuanImportTool` 向临时书库 `F:\my\MojuanReader-testlib` 导入《雨夜行》测试，测完已删临时库并还原开发书库与注册表）：漫画单页 / 双页 / 卷轴、缩放、面板模式切换、浮层自动隐藏 / 热区唤出 / 中间点击切换、右侧点击翻页、关闭窗口；小说面板（行距 2.2、纸白 / 暖黄 / 墨黑、字号 A+ 两次）、目录抽屉跳章、右侧点击翻到下一章、关闭窗口均正常
- [x] **阅读窗口调整（第 11 步修订二，按用户反馈）**：
  - **全幅贴边**：去掉单页 / 双页四周 10px 留白与卷轴首尾空白，画面上下 / 左右都贴满舞台；**双页改成两页作为整体一起缩放**（按「两页总宽 + 页间距」与「最高页」取同一个缩放比例），两页等高并共同撑满窗口，不再各自在半宽盒子里缩放不一
  - **页间距可设置**：默认 0（中间无缝），漫画设置面板新增第三行「页间距」：无 / 8 / 16 / 24（逻辑像素），双页缝隙与卷轴页间距共用；存 `AppSettings` 的 `reading/pageGap`（0~40，clamp）
  - **每本漫画单独记忆阅读模式**：数据库升级到 schema v2，新增 `book_comic_modes(book_id, mode, updated_at)`；`ReadingDao::comicModeFor / saveComicMode`。打开书时优先用这本书自己的记录，没有才回退到全局 `reading/mode`；切换模式时同时写本书记录 + 更新全局默认（给没记录过的新书用）。清空阅读进度不会丢模式
  - **底条 / 进度条重做**：左侧改为两行信息（漫画：大号当前页「2–3 / 12」+ 小字「双页 · 115%」；小说：「第 2 / 20 章」+ 章节名），进度条加粗、悬停 / 拖动时变粗并出现圆形光晕，圆点外圈加细环；漫画每 10% 画极淡刻度，小说在每章边界画细刻度（章节 ≤80 才画）；鼠标停 / 拖进度条时在圆点上方弹出气泡，显示目标页（双页显示「第 4–5 页」）/ 章节名与百分比；右侧按钮统一 36×36 圆形悬停底，关闭按钮悬停变红
  - **新增测试小说**（放在仓库外 `F:\my\MojuanReader-testdata\samples\novel\`，不入 Git）：`雾港来信.txt`（8 章连载，约 3.3k 字）、`山中有客.txt`（楔子 + 4 章 + 尾声，完结）、`星际拾荒者.txt`（`Chapter 1` 英文标题 4 章 + 番外）、`长街短梦.txt`（无章节标题，1 章整本）、`夜航船.txt`（20 章微型短篇集，专门测目录滚动 / 进度条刻度）；原有 `雨夜行.txt`（4 章）保留
  - 实测：临时书库导入《Ubunchu_Ch05_eng》测单页贴边、双页撑满（第 2–3 页满高满宽）、页间距 16、卷轴满宽、气泡「第 6–7 页 · 42%」；设成单页后关闭并把全局 `reading/mode` 手工改成 `double` 再重开，该书仍按自己的记录显示单页（`book_comic_modes` 行 `mode=single`）→ 每本记忆生效；novel 用《夜航船》测 20 章章界刻度、气泡「第十一章 茶碗 · 55%」、三主题切换、目录滚轮滚动、点行跳章；`V1 → V2` 迁移用用户备份数据库副本实测（`user_version` 1→2，`book_comic_modes` 表出现）；三套自动化测试全部通过（`data_tests` 补了 v2 表名与阅读模式记忆断言）；测完已删临时书库并还原注册表（`reading/mode=single`，清掉测试写入的 `pageGap / novelTheme` 等）
- [x] **第 12 步 · 设置页（常用项接入真实设置）**：
  - **通用**：简介页打开方式（当前页可用，弹窗 / 侧栏仍禁用占位）；**启动时打开**（阅读页 / 书架 / 上次停留，新增 `AppSettings::lastPage()`，`AppShell` 启动时按 `startupPage()` 决定首页、`showPage` 每次记录 `lastPage`）；窗口位置与大小记忆 / 界面语言（状态展示）；**书库位置**一行显示当前生效路径（默认 `F:\my\MojuanReader-data`），「更改位置…」弹目录选择框（标题里注明默认建议 `%APPDATA%\Mojuan\MojuanReader`，可任意选别处），确认后写入 `library/root` 提示重启生效、原位置文件不搬走，「恢复默认」清空该键
  - **外观与主题**：主题 / 强调色 / 界面字号仍是静态 QSS，如实标「当前：纸白 / 待接入」，不假装可调
  - **阅读**：默认阅读模式（单页 / 双页 / 卷轴，写 `reading/mode`）、漫画页间距（无 / 8 / 16 / 24，写 `reading/pageGap`）、小说默认主题（纸白 / 暖黄 / 墨黑）、小说字号（12~36 px 步进器）、小说行距（1.4 / 1.8 / 2.2）、预加载页数（1~20 步进器）、历史记录保留条数（200 / 500 / 1000 / 5000）——全部直接读写 `AppSettings`，阅读窗口打开时读取
  - **导入**：文件传输规则（复制 / 移动 / 仅记录原路径）、ZIP 默认编码（自动 / GBK / UTF-8）接入真实导入链路；小说格式标注「TXT 已支持 · EPUB 预留」
  - **隐私与高级**：同时打开的阅读窗口上限（1~5 步进器，`AppShell::openReader` 已消费）；隐私模式标「待接入」占位；**重置全部设置…**（红色 `DangerBtn`，二次确认后 `AppSettings::resetAll()` 清空全部 QSettings 键并重建当前页，提示重启生效；不动书库里的书 / 进度 / 历史）
  - 实测：截图检查六个分类；点「阅读 → 单页」后注册表 `reading/mode` 变为 `single`；把 `startup/page` 设为 `shelf` 重启后直接落在书架页；设置行说明长文本自动换行，右侧控件不再被撑出卡片；三套自动化测试仍全部通过
  - 已知边界：主题模式 / 强调色 / 界面字号、书架默认排序与默认视图、隐私模式、简介页弹窗 / 侧栏尚未接入，界面如实标注；阅读类设置对之后新打开的阅读窗口生效（已经开着的窗口不热更新）
- [x] **第 13 步 · 导入补全（按原始需求清单重新排序：先补模块，联网 / 多平台 / AI 最后）**：
  - **格式支持**：在文件夹 / ZIP / CBZ / TXT 基础上新增 **RAR / CBR / 7Z**；新增 `src/import/ArchiveExtract.*` 统一解压入口——ZIP / CBZ 走自己的 `ZipArchive`（保留 zipEncoding 自动/UTF-8/GBK）；**7Z 用随软件内置的 `third_party/7zip/7zr.exe`**（LGPL，约 600KB，构建时复制到程序目录）；**RAR / CBR 用 Windows 10/11 自带的 `System32\tar.exe`（bsdtar / libarchive，支持 RAR5，中文文件名正常）**，不装任何东西也能导入；本机装了 7-Zip（完整版 7z / 7za，7zr 不支持 RAR）或 WinRAR（UnRAR.exe）时作为后备；`MOJUAN_7Z` 可指定完整版 7z 路径；设置页「导入 → 压缩包格式支持」实时显示 `ArchiveExtract::backendStatus()`（如「内置解压已就绪（7zr + 系统 tar）」）
  - **统一链路**：RAR / CBR / 7Z 先解到临时目录，再走原有的文件夹导入链路（MD5/文件夹指纹去重、封面提取、写库）；书库里存解压后的页面文件夹，原始压缩包按「文件传输规则」处理：copy 保留原包；move 成功后删原包；**link 对这类压缩包等价于“页面复制进书库 + 原压缩包原地保留”**（因为页面在压缩包内部，没法像文件夹那样只记一个可直接读取的原路径；临时解压目录会被删掉，不能存进数据库）；临时目录只用于中转
  - **嵌套压缩包**：ZIP 里含 `.zip/.cbz/.rar/.cbr/.7z` 时自动改走「整包解压 → 递归展开内层 → 一起按自然顺序排页」；`ZipArchive::extractAll` 带路径穿越防护（拒绝 `..` / 绝对路径 / 带冒号段），嵌套限制深度 3 层、最多 32 个；外层只有嵌套包没有自己的图片也能导入
  - **拖拽导入**：`AppShell` 开启 `setAcceptDrops`，把文件夹 / 压缩包 / TXT 拖进主窗口即进入同一个 `ImportQueue` 后台队列；导入菜单与文件对话框筛选器补上 `*.cbr *.rar *.7z`（还包含文件夹与 TXT），书架空状态提示同步更新
  - **损坏文件隔离**：任何 `Failed` 的导入（坏包 / 缺文件 / 解压失败）都会把「时间 + 源路径 + 原因」追加写入 `书库根目录/quarantine/import_failures.log`（UTF-8，不删不改源文件，坏文件不影响同批其它文件）；导入完成 Toast 提示「失败记录已写入 quarantine/import_failures.log」
  - 自动化测试：`MojuanImportTests` 新增 `importNestedZip`（外层 1 图 + 内层 CBZ → 3 页；仅内层包 → 2 页，均存为 Folder）、`import7zArchive`（用内置 7zr 现造真实 `.7z` → 导入 2 页）、`importRarArchive`（用本机 Rar.exe 现造真实 `.rar`，含中文文件名 → 导入 2 页，无 Rar.exe 时自动 skip）、`quarantineLogRecordsFailures`（坏包 + 缺失路径各写一行日志、源坏包保留）；共 13 个用例全部通过；`MojuanDataTests` / `MojuanReadingTests` 仍为 exit 0；设置页新增「压缩包格式支持」行实测截图正常；`third_party/7zip/License.txt` 随 7zr.exe 一起保留许可证说明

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
- 版本管理：`PRAGMA user_version` 存 schema 版本（当前 `kSchemaVersion = 5`）。`migrate()` 发现版本低就按顺序升级，每段迁移放在一个事务里（建表 / 加列 / 写版本号一起提交，失败整体回滚）；版本比程序高的库拒绝打开，避免把新数据写坏。加表 / 加列只需追加新的 `migrationV*()` 并把版本加 1（v2 加 `book_comic_modes`，v3 加 books 的文件不符列，v4 加 `book_aliases` 与两索引，v5 加 `source_mismatch_detail` 并把旧版布尔标记升级为 level 2）。
- `close()` 先让 `QSqlDatabase` 局部变量出作用域再 `removeDatabase()`，避免 Qt 的 “connection still in use” 警告。

### 2. 表结构（v2，16 张表）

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
| `book_comic_modes`（v2） | 每本漫画的阅读模式记忆 | 主键 = `book_id`，`mode` 只允许 `single / double / scroll`；和 `reading_progress` 分开存：清空进度不会丢模式，删条目级联删；没有记录时退回全局默认 `reading/mode` |

- 所有时间戳用 Unix 秒（`INTEGER`），布尔用 0/1；所有关联 `book_id` 的外键都 `ON DELETE CASCADE`，删除条目时文件、章节、进度、历史、待读、标签关联、合集/收藏夹/分类关联会自动清理干净。
- 索引按查询方向建：`books(type/title/updated_at)`、`book_files(book_id/md5/path)`、`chapters(book_id, index_no)`、`reading_history(book_id, started_at / started_at)` 等。

### 3. DAO 分组

- **`BookDao`**：`insert / update / remove / findById / list / count`。`list(const ShelfQuery&)` 是书架页与搜索的统一入口，一个 `ShelfQuery` 可以组合：类型（漫画/小说）、关键词（标题/原标题/别名/作者/简介等 `LIKE`，`% _ \` 已转义按字面匹配）、标签、合集、分类、只看收藏、排序（最近更新 / 最近添加 / 标题升序 / 出版时间新→旧 / 收藏级别 / 最近阅读）、`limit/offset` 分页；返回 `BookSummary`（条目 + 当前进度 + 文件数）。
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
| `appearance/theme` | `paper` | 主题模式：`paper` 纸白 / `sepia` 暖纸 / `night` 夜墨（兼容旧值 `warm`、`dark`；空值或其它值按纸白处理） |
| `appearance/accent` | `#9a5f2f` | 强调色（默认赭石棕），存 `#rrggbb`；读取到非法颜色回退默认 |
| `appearance/fontSize` | `14` | 界面字号，夹取 10~28；QSS 字号按 `uiFontSize/14` 等比缩放 |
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
| `privacy/mode` | `false` | 隐私模式开关：开启后封面改为带锁占位块，阅读页阅读历史改为隐藏提示 |
| `privacy/appLockSalt` | 无 | 应用密码随机盐（32 位十六进制）；与 `privacy/appLockHash` 成对存在 |
| `privacy/appLockHash` | 无 | 应用密码哈希（盐 + 明文经 12000 轮 SHA-256，64 位十六进制），不保存明文 |
| `library/root` | 空 | 用户选择的书库位置；为空表示还没选过（开发期回落到 `F:\my\MojuanReader-data`，以后接首次启动位置弹窗） |
| `window/geometry` | 无效矩形 | 普通状态窗口位置大小（自存 `QRect`，沿用旧键名） |
| `window/maximized` | `false` | 关闭时是否最大化（沿用旧键名） |

- 两种构造：`AppSettings(QObject *parent)` 用 QSettings 原生位置；`AppSettings("xxx.ini")` 用指定的 `.ini`（测试隔离用）。
- 只在值真的变化时才写并 `emit changed(key)`；getter 读取到脏数据时自动回退默认值或夹到合法范围；只读默认值不会把默认值写进配置。
- `FramelessWindow` 改用 `AppSettings` 读写窗口状态；以后主题色 / 阅读设置 / 设置页都从这里接。
- 应用密码（启动锁）只保存随机盐与多轮 SHA-256 哈希，QSettings 里没有明文密码；启动时在创建主窗口前用统一的 `PaperDialog` 密码弹窗解锁，点取消 / 关闭则退出；设置页可设置 / 修改 / 清除密码（修改与清除前需验证当前密码）。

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
         ├─ ShelfPage(database, libraryRoot, settings)  # 书架页直接查 DAO，不写 SQL；settings 用于记住侧栏收起状态（侧栏固定在右侧）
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
- **只读正文排版**：`m_descDisplay` 使用 `Qt::RichText`，简介按 Markdown 渲染（`QTextDocument::setMarkdown(MarkdownDialectGitHub)` 后转 HTML 显示），内部链接可点击且正文可选中；`wordWrap(true)` + `Minimum` 尺寸策略让长段落自动折行并撑高卡片。空简介显示弱提示“还没有简介，点击右上角「编辑」补上一段介绍。”，用动态属性 `empty` 切换弱色。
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

## 独立阅读窗口（第 11 步，配合源码看）

> 一句话结构：**纯数据层 `src/reading/`（可单测）+ 单文件自绘窗口 `src/ui/ReadingWindow`（漫画 / 小说共用一个窗口类）**。阅读逻辑里凡是「和控件无关」的东西都拆到了 `src/reading/`，窗口只负责「拿数据 → 排版 → 画 → 把鼠标命中的区域翻译成操作」。

### 1. `src/reading/`：三个纯数据件

- **`ReaderMath.h`**（纯 inline 函数）
  - `spreadForPage(page, count, coverAlone=true)`：给定页号返回所在跨页的 `{第一页, 第二页}`。封面（第 0 页）单独一组，之后两两一组；偶数总页数时最后一页 `second = -1` 单独显示。
  - `nextSpreadStart / prevSpreadStart`：用同一套分组规则算下一 / 上一跨页的起始页，到头就停在原地。
  - `comicPercent(page, count)` = `(page+1)/count × 100`；`novelPercent(chapter, count, fraction)` = `(chapter + fraction)/count × 100`。
- **`ComicDocument`**：`open(BookFile, zipEncoding)` 把书库里的一条文件记录统一看成「一串图片页」。文件夹递归扫图并按 `naturalLess` 自然排序（跳过隐藏文件 / 系统垃圾），ZIP / CBZ 走 `ZipArchive::imageEntries()`——和导入时同一套顺序规则，所以封面永远是第 0 页。`image(i)` 按需解码单页（压缩包只解这一页），`imageSize(i)` 只读图片头拿宽高（卷轴排版用，不解码整张）。
- **`NovelDocument`**：`readTextFile` → `decodeText`（BOM 优先 → 严格 UTF-8 → 系统编码兜底）→ `splitChapters`（按行用正则判断章节标题：`第 X 章/回/卷/集/部/篇/话`、`Chapter N`、`序章 / 楔子 / 引子 / 前言 / 后记 / 尾声 / 终章 / 番外…`；限制标题行长 ≤ 34 且不含句读，避免把正文误判成标题；第一章标题之前的内容单独成「前言」；只有空标题没有正文的行丢掉；一个标题都没有就整本一章「全文」）。**`ImportService::importTxt` 直接用同一个 `splitChapters` 写 `chapters` 表**，所以数据库里的章节和阅读窗口里的章节一一对应。

### 2. 为什么整窗只有一个 QWidget

主窗口（`FramelessWindow`）踩过的坑：分层透明窗口（`WA_TranslucentBackground`）+ 非整数缩放（本机 110%）时，子控件局部重绘会在右缘漏出 1px 桌面。阅读窗口要频繁翻页 / 滚动 / 跟随鼠标高亮，如果给每个按钮、进度条、目录行都用子控件，等于把这个坑放大几十倍。

所以 `ReadingWindow` 是**一个 QWidget 全自绘**：

- `paintEvent` → 先 `rebuildHits()` 重建命中区，再按顺序画：阴影小图 → 圆角卡片裁切 → 舞台（漫画深暖底 / 小说主题色）→ 顶栏 → 底栏；
- 所有可交互元素都是 `Hit { QRectF rect; HitKind kind; int arg; }`，`hitAt(pos)` 从后往前找第一个包含点的区域；`rebuildHits()` 根据当前窗口尺寸和阅读状态算好全部按钮 / 进度条 / 目录行的矩形，绘制和鼠标判定**共用这一份数据**，不会出现「画的位置和点的位置对不上」；
- 任何状态变化 = 改成员变量后 `update()` 整窗重画，不需要 QSS，不需要 `unpolish/polish`；
- 代价：`rebuildHits()` 每次 `paintEvent` 都跑一遍，但它只是几十个矩形算术，可以忽略。

### 3. 布局与命中区一览

```
cardRect（四周各 18px 阴影边距；最大化 / 全屏 / 贴屏幕边时对应方向为 0）
├─ 顶栏 40px：书名（左侧 18px 起，elide） + 类型角标 | 右侧：关闭[42] 最大化[42] 最小化[42]（贴右，关闭 hover 红底白字） + 小说时「目录」[48]
├─ 舞台（topBar.bottom ~ bottomBar.top）：漫画深暖底 #2b2723 / 小说按主题；小说目录抽屉贴在舞台左侧
└─ 底栏 38px：左 页码 / 章节（elide） | 中 进度条（轨道 4px，命中区 22px，可点可拖） | 右：
      漫画 [单页|双页|卷轴] + [−][100%][+]
      小说 [纸白|暖黄|墨黑] + [A−][18][A+] + [行距 1.8]
```

- 选中态胶囊：`accentSoft` 底 + `accentSoftLine` 边 + `accentText` 加粗字；hover 是 6% 墨色叠加；禁用变淡。
- 进度条：`progressRatio()` 漫画走 `ReaderMath::comicPercent`，小说走 `novelPercent(章, 总数, 章内滚动比例)`；点击 / 拖动 `seekFromSliderX` 按百分比直达页或「章 + 章内位置」。
- 圆角与阴影：`updateCardGeometry()` 按 `windowZoomed()` 和窗口是否贴着屏幕工作区边缘决定四条边是否保留 18px 边距与圆角半径，与主窗口同一套思路；`rebuildShadow()` 在 1/5 大小的低分辨率图上画圆角矩形、跑 3 次 3×3 盒式模糊，再平滑放大绘制。

### 4. 漫画渲染（单页 / 双页 / 卷轴）

- **单页 / 双页**：`pageSize(i)` 读尺寸（`imageSize`，失败回退 3:4），在 `comicContentSize()` 里按舞台算「适应」尺寸再乘 `m_zoom`；双页时 `boxW = (可用宽 - 10) / 2`，每页独立适配、并排后整体居中，各自垂直居中。放大超出舞台后 `m_pan` 平移并 `clampPan()` 夹在 `±(内容 - 舞台)/2`。
- **卷轴**：`ensureScrollMetrics()` 计算 `m_scrollDisplayW = 舞台宽 × zoom` 和每页高度 `m_scrollHeights[i] = 显示宽 × 原高 / 原宽`、累计 `m_scrollTops[i]`、总高 `m_scrollTotalH`（间距 6、底部留 24）。`m_scrollDisplayW > 舞台宽` 时可左右平移（`m_scrollPanX`）；`currentScrollPage()` = 第一张「底边 > 滚动位置 + 0.35 屏高」的页；缩放时按滚动比例保持位置。
- **图片缓存**：`m_images`（解码后的 QImage，LRU 上限 `max(4, 预加载数 + 2)`，当前可见页受保护，失败页记入 `m_failedPages` 并画占位）、`m_scaledCache`（≤4 条，键 = 页号 + 目标尺寸 + DPR，直接 `SmoothTransformation` 到 `目标 × DPR` 并设 `devicePixelRatio`，避免高分屏发糊）；`schedulePreload()` 用 `singleShot(0)` 在界面空闲时预加载后面 `preloadPages` 页。

### 5. 小说排版（QTextDocument）

- `rebuildNovelDoc(keepFraction)`：新建 `QTextDocument`，`setDocumentMargin(0)`，`setTextWidth(列宽)`；用 `QTextCursor` 逐块插入：章标题（微软雅黑 DemiBold，字号 `qBound(22, 正文字号+10, 34)`，下边距 22）→ 每段正文（字体回退链 `Source Han Serif SC → Noto Serif SC → SimSun → Microsoft YaHei UI`，按 `novelLineHeight` 设 `ProportionalHeight`，首行缩进两字，空行给 `0.6 × 字号` 的下边距）→ 最后一章末尾居中「· 全 书 完 ·」。正文颜色显式用主题色，不跟随系统调色板。
- 绘制：`paintNovel` 里 `documentLayout()->draw(&p, ctx)`，`ctx.palette` 的 Text 设成舞台文字色，`ctx.clip` 设成文档坐标里可见的那一段，`painter.translate(列左边界, 舞台顶 + 34 - m_scrollY)`。
- 翻页：一屏 = `舞台高 × 0.88`，`novelScrollBy(delta)` 负责越界判断——往下越过 `m_docMaxScroll` 就 `setNovelChapter(章+1, 0.0)`，往上越过 0 就 `setNovelChapter(章-1, 1.0)`（回到上一章末尾）。
- 改字号 / 行距 / 主题 / 窗口宽度后重新排版并保持章内滚动比例；换章则重置为指定比例。

### 6. 进度、历史与偏好

- `saveProgressNow()`：漫画写 `pageIndex`（卷轴先取 `currentScrollPage()`；双页存跨页起始页）、`pageCount`、`percent`、`finished`（最后可见页 ≥ 末页）；小说写 `chapterIndex`、`chapterId`（`chapters` 表里对应那一条）、`position`（章内滚动比例）、`percent`、`finished`（末章且滚动到底）。
- `addHistoryForSession()`：关闭时用累计的激活秒数写 `reading_history`（低于 1 秒但打开超过 300ms 也记 1 秒，保证历史 / 统计里看得到），`detail` 漫画「第 N 页」、小说「第 N 章 · 标题（超 16 字截断）」，然后 `pruneHistory(historyLimit)`。
- 偏好：`AppSettings` 新增 `novelTheme()` / `setNovelTheme()`，`readingMode()` 收窄为 single / double / scroll（非法值回退 single）；字号、行距、预加载页数、历史上限、同时打开窗口数沿用已有键。

### 7. 踩过的细节

- 多顶级窗口的收尾：阅读窗口没有父窗口，主窗口关闭后不会自动消失，`FramelessWindow::closeEvent` 先把 `m_shell->closeAllReaders()` 关闭并写盘，否则进程会留在后台。
- 子控件坐标陷阱：`AppShell` 是主窗口里的子控件，`geometry()` 是相对主窗口的；阅读窗口居中要用 `window()->geometry()`（顶层窗口的屏幕位置），否则会按主窗口左上角去居中。
- 自动化脚本里的坑：PowerShell 5.1 读无 BOM 的 `.ps1` 会按 ANSI 解析，脚本里不要写中文常量（用句柄 / 坐标判断）；测试时桌面若处于「显示桌面」状态，第一下点击会落空，先 `ShowWindow(SW_RESTORE)` 再点。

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

运行自动化测试（数据层 27 个 + 导入 18 个 + 阅读内核 17 个 + 封面缓存 2 个用例）：

```powershell
# 直接在带 Qt DLL 的 PATH 下运行；也可以先 cd build 再 ctest --output-on-failure
$env:QT_QPA_PLATFORM = "offscreen"
.\build\MojuanDataTests.exe
.\build\MojuanImportTests.exe
.\build\MojuanReadingTests.exe
.\build\MojuanCacheTests.exe
# 或统一通过 CTest 跑全部 4 组测试
ctest --test-dir .\build --output-on-failure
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
- 最新提交：第 11 步 · 独立阅读窗口（新增 `src/reading/` 阅读内核 `ReaderMath / ComicDocument / NovelDocument` 与单 QWidget 自绘 `ReadingWindow`；漫画单页 / 双页 / 卷轴 / 缩放拖动 / 预加载，小说 TXT 解码切章 / 主题 / 字号 / 行距 / 目录抽屉 / 自动跨章，共用进度与历史写入；`AppShell::openReader / closeAllReaders` 统一入口与主窗口退出清理；三处入口统一 `readRequested`；顺手接入最小 TXT 小说导入；新增 `MojuanReadingTests` 17 个用例，`MojuanImportTests` 9 个用例，`MojuanDataTests` 21 个用例全部通过）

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
- 第 11 步已完成：独立阅读窗口（漫画 / 小说共用 `ReadingWindow`，进度 / 历史写入 `reading_progress / reading_history`，偏好落 `AppSettings`）；顺手接入最小 TXT 小说导入（`.epub` 仍不支持，留给后续步骤）。实测后已用备份还原开发书库（17 本干净样本，0 进度 / 0 历史）并清掉测试写入的 `HKCU\Software\Mojuan\MojuanReader\reading` 设置项。
- 第 11 步修订三：修复导入文件对话框默认筛选只有「漫画压缩包 (*.cbz *.zip)」导致小说 TXT 在文件列表里看不到的问题（默认改为「支持的文件 (*.cbz *.zip *.txt)」，标题改为「导入文件」），书架空状态提示补上「TXT 小说」；并把 `F:\my\MojuanReader-testdata\samples\novel\` 的 6 本测试小说导入开发书库（现有 17 漫画 + 6 小说 = 23 本，导入前备份在 agent 工作区 `bak13_mojuan.db`）
- 第 11 步的已知小限制：小说正文优先用 Source Han Serif SC / Noto Serif SC，本机没装这两种字体会落到 SimSun（宋体），观感可在设置页「阅读」里再调；阅读窗口暂不做整窗动画（与主窗口一样以不卡为先）；小说翻页只支持滚动式，没有横向分页；`reading_progress` 里漫画 `chapters` 只有一条「全一话」的分卷标签暂时没用上。
- 自动化测试未直接覆盖阅读窗口 UI 交互（与阅读页一致：靠实测脚本 + 截图验证）；`MojuanReadingTests` 只测纯数据层（跨页分组 / 进度换算 / 解码 / 切章 / 漫画页序）。
- 第 12 步已完成设置页常用项接入；仍未接入的项在设置页如实标注「待接入 / 当前：xxx」：主题模式、强调色、界面字体字号、简介页弹窗 / 侧栏、隐私模式、EPUB；阅读类设置对之后新打开的阅读窗口生效。
- 第 14 步（第一阶段）已完成：`ShelfQuery` 支持多标签筛选（AND / OR）、阅读状态（未读 / 在读 / 已读完）、手动分类、收藏夹、只看收藏；排序补齐出版时间 / 收藏级别 / 最近阅读 / 阅读次数 / 文件大小（`BookSummary` 增加 `readCount` / `totalSize`）；书架封面叠加已读完角标、收藏星标、在读细进度条，卡片元信息显示状态与收藏级别；右键菜单支持加入 / 移出收藏夹与手动分类（含新建顶层与子级，树形嵌套）；顶部「筛选」菜单接全部分组条件并提供清除；设置页「书架与分类」接入默认排序（8 种）与默认视图（网格 / 列表），书架工具栏切换也会写回 `shelf/defaultSort`、`shelf/defaultView` 并即时生效。测试：`MojuanDataTests` 23 项全过。
- 第 14 步第二阶段（第一批已完成）：
  - 封面提取规则：`ImportOptions` 新增 `coverRule`（first / index / manual）与 `coverIndex`，`AppSettings` 新增 `cover/extractRule`、`cover/extractIndex`（默认 first / 1，index 越界夹到最后一页，manual 不自动生成封面），设置页「书架与分类」接入「封面提取规则」三选与「封面指定位置」步进器；导入时通过 `AppShell::startImport` 读取并生效。
  - 自定义封面：简介页封面卡片下方新增「更换封面…」轻文字按钮（位于封面框外，不再包在封面卡里），选本地图片后缩到 640 宽并保存为书库 `covers/custom_<bookId>.jpg`，写回 `books.cover_path` 并刷新详情 / 书架。
  - 元数据编辑：简介页编辑模式新增「出版时间」输入（存入 `books.published_on`）。
  - 全维度检索扩展：`ShelfQuery.search` 现在同时匹配书名、原名、作者、简介全文、出版时间（年份）和标签名；`ShelfQuery` 新增 `minFavoriteLevel`。
  - 动态分类：书架侧栏新增「动态分类」分组，按类型（漫画 / 小说）、收藏评分（★5 / ★4 以上 / ★3 以上）、书籍实际使用的标签（按使用次数取前 4 个）一键归类，与阅读状态、收藏夹、手动分类并列。
- 第 14 步第二阶段（第二批已完成，按反馈重做）：
  - 简繁转换：新增 `MetadataTools::toTraditional/toSimplified`（Windows 走系统 `LCMapStringEx`，非 Windows 原样返回）。书架工具栏设独立「简繁」按钮（另有 `Ctrl+T`），**点一下直接切换、不弹菜单也不弹确认框**：自动统计当前列表里转为繁体与转为简体各自能改动的书名 / 作者条数，按改动更多的方向执行，只弹底部 Toast 结果；转换范围为当前筛选 / 搜索后的列表。若要指定方向，用批量编辑栏里的「转为繁体 / 转为简体」。
  - 批量编辑：书架工具栏「批量编辑」进入勾选模式（卡片左上角出现勾选圆点、选中卡片淡赭石描边），标题下方出现批量操作栏：已选数量 / 全选 / 清空 / 转为繁体 / 转为简体 / 完成；退出后恢复普通点击打开简介。
  - 自动补全元数据：放在**导入过程**（`ImportOptions::autoMetadata`，`AppSettings` 键 `import/autoMetadata` 默认开启，设置页「导入」可关；文件夹 / ZIP / CBZ / 暂存解压包 / TXT 均生效）与**简介页**（简介卡片右上「按文件名补全」直接生效，不弹窗，只补空字段、不覆盖已填内容）。`MetadataTools::parseFilenameStem` 支持 `[作者] 标题`、`【作者】标题`、`标题 (作者)`、`标题 - 作者`、`作者：X`、`标题 by 作者`，并把 `[完结]` / `[全彩]` / 汉化组 / 卷号等作为噪声不显示在标题里。
  - 原始文件名不丢：磁盘文件名 / 文件夹名从不改动；简介页「文件信息」始终显示「原始文件名」，编辑态标题框上方显示 `原始文件名：…` 与「用原始文件名」链接，可一键填回完整文件名再手动改，补全错误或被部分清理时可随时改回。`MetadataTools::rawStemFromPath` 统一从书库文件记录取原始文件名。
  - 测试：`MojuanImportTests` 的 `metadataToolsAndImportAutofill` 覆盖简繁双向、原始文件名提取、5 组文件名解析、导入自动补全与关闭开关（15 项全过）；`MojuanDataTests` 23 项、`MojuanReadingTests` 17 项全过；已实测书架新工具栏、批量编辑勾选与简介页「按文件名补全」按钮。
  - 漫画 / 小说分开放：书架页头改为「漫画 N / 小说 N」两个胶囊分栏（默认漫画），不再提供「全部」混合视图；侧栏「动态分类」移除类型项；左侧导航「全部书籍」改为「默认浏览」（仅清收藏夹 / 分类 / 阅读状态筛选，不改分栏）；副标题显示「漫画 · 共 17 本」/「小说 · 共 6 本」；「筛选」菜单去掉类型分组，底部「清除其他筛选条件」不再切换分栏。
  - 简繁转换不重建卡片：用户反馈的闪烁实际发生在点「简繁」时（此前 `convertBooks()` 写库后调用 `reloadKeepingScroll()`，销毁并重建全部卡片导致整架闪一下）。现改为 `refreshEntriesInPlace()`：直接从数据库刷新内存中的 `m_entries`，原地更新现有卡片的标题 / 作者 / 元信息文字与无封面占位标题；仅「按标题排序」时重排现有卡片位置，全程不删除控件，不重建封面与卡片。切回书架仍由 `AppShell::m_shelfDirty` 控制，只在书库确有变更时刷新。
  - 文件丢失与重新关联（第 14 步追加）：`ImportService` 新增 `sourceExists()`、`refreshBookSource()`、`relocateBookSource()` 与 `SourceRelinkResult`。简介页在封面卡片上方新增「文件丢失」提示条（仅当原始文件找不到时显示）：写明丢失前的存储位置、可能是移动硬盘 / U 盘未接入或文件被移动改名，并提供「重新检测」与「更改存储位置…」；丢失时「开始阅读」「在文件夹中显示」置灰，阅读入口也会拦截并提示原位置。`book_files.status` 随检测同步 Missing / Ok。
    - 原位置放回文件：点「重新检测」按当前磁盘内容重新校验并刷新文件大小 / 修改时间 / MD5 / 页数（漫画）或章节（TXT，按当前文本重新切章），即使标题、画质、图片数量与之前不同也能正确对接；只更新文件与页数 / 章节记录，不改书名、作者、简介、封面、标签、评分与收藏夹。
    - 文件移动 / 改名 / 换盘符：点「更改存储位置…」选择文件夹（漫画文件夹）或文件（ZIP/CBZ、TXT），校验类型与内容可读后把 `book_files.path` 指向新位置，并同步刷新 MD5 / 页数 / 章节；同一份内容已属于另一本书时拒绝重复关联。
    - 阅读进度保护：按整本百分比保留，漫画页数或小说章节数变少时把页码 / 章节序号夹回有效范围（TXT 章节整本替换后清空失效的 `chapter_id`，阅读窗口按章节序号 + 章内位置恢复）。
  - 右下角 Toast 重做：墨色 `#2b261f` 背景、14px 圆角、暖白文字、赭石小圆点前缀、淡赭石细描边与投影（`QGraphicsDropShadowEffect`），按纯文本字体宽度精确计算气泡宽高、长文案自动换行，不再使用旧白色直角框。
  - 文件与元数据不符分级标记（schema v3 加列，v5 分级 + 说明列）：`重新检测` / `更改存储位置` 会照常关联候选文件并刷新文件记录、页数 / 章节与进度（不再拒绝或暂停阅读），只按不符项分级提醒：
    - **元数据不符（level 1，可忽略）**：页数 / 章节数与记录不一致，或同一文件内容已关联到另一本书（原来直接拒绝重复关联，现在只标记）；简介页显示「元数据不符 · 可忽略」提示条与具体不符项（如「原 3 页，当前 2 页」「同一文件内容已关联到《X》」），提供「忽略标记」「重新选择位置…」；书架卡片 / 列表显示浅赭石描边「元数据不符」角标。用户点「忽略标记」即清除标记（文件与进度保持不变）。
    - **书名不符（level 2，不可忽略）**：文件名解析出的标题与本书书名 / 原名都对不上；简介页显示深赭石「书名不符 · 已标记（不可忽略）」提示条与「重新检测」「重新选择位置…」，不提供忽略按钮；书架显示实心赭石「书名不符」角标。该标记无法忽略，只能在重新检测 / 重新选择到与书名一致的文件后重新计算消除。
    - **阅读不拦截**：`AppShell::openReader`、`ReadingWindow::loadBook` 与简介页「开始阅读 / 在文件夹中显示」都不再因不符标记禁用或阻止；只有文件本身丢失才拦截。标记只显示在简介页提示条与书架角标上，给用户完全的自由。
  - 本轮实测：`MojuanDataTests` 24 项、`MojuanImportTests` 16 项（`sourceRelinkMissingAndMoved` 覆盖原位置重检、移动改名、页数不符可忽略、书名不符不可忽略 / 换回匹配文件后消除、重复内容只标记不拒绝、TXT 章节数不符可忽略与进度夹回）、`MojuanReadingTests` 17 项全过；隔离测试书库截图核对：文件丢失提示条、元数据不符可忽略提示条与书架/阅读行为、点击「忽略标记」后 DB 清空、书名不符不可忽略提示条与「书名不符」角标、两种标记下点「开始阅读」均可正常打开阅读窗口。
  - 简介页第二阶段（多封面管理 + 全本缩略图预览，schema v6 `book_covers` + 新增 `CoverDao`）：
    - **多封面管理**：封面框下方改为「更换封面… · 封面管理（N）」两个轻文字链接；点「封面管理」在页内展开卡片面板（不弹原生窗口），展示自动提取 / 手动指定 / 从漫画第 N 页提取的全部封面缩略图、来源说明与「当前封面」标记，可「设为封面」切换或「删除」非当前封面（当前封面禁止删除并提示）；面板提供「从漫画第 N 页提取封面」数字输入 + 按钮（页号越界校验）。每次手动 / 页面提取都用唯一文件名存入 `covers/`，不覆盖旧封面；旧书库首次打开简介页时按 `books.cover_path` 自动补种一条封面库记录；导入漫画时同步写入自动提取封面；移除书籍时一并清理封面库所有文件（只删 `covers/` 下的文件）。
    - **全本缩略图预览**：单本漫画简介页底部新增「全本预览」卡，通过 `ComicDocument` 按页生成缩略图并用 0ms 定时器逐页追加（第 1 页立即显示，其余页渐进加载，避免大书卡界面）；横向滚动、悬停高亮、点击任意缩略图直接发出 `readRequested` 打开阅读窗口；小说 / 文件丢失时隐藏该卡。
    - **实测与测试**：`MojuanDataTests` 增至 25 项（新增 `coverDaoMultiCovers` 覆盖 seed 只补一次、追加手动 / 页面封面顺序、切换当前封面写回 `books.cover_path`、跨书切换被拒、删除单条与删书级联，迁移期望表含 `book_covers`）；`MojuanImportTests` 16 项、`MojuanReadingTests` 17 项全过。隔离书库截图核对：封面管理展开面板、从第 3 页提取封面并自动设为当前封面、切换回第 1 页自动封面并出现 Toast、删除非当前封面后文件被清理、全本 5 页缩略图与点击缩略图成功打开阅读窗口。
  - 简介页 UI 修订（反馈：预览横向滚动条丑、展开封面管理闪烁、盲填页码看不到图）：
    - **全本预览改为铺满宽度的缩略图网格**：移除横向滚动条和固定高度，缩略图放大为 128×172 并按页序自动换行，随整个简介页直接向下滚动；依然逐页渐进加载、点击任意缩略图打开阅读窗口。
    - **封面管理去掉盲填页码**：不再用数字框输入页号，改为「从漫画页面选封面…」按钮；点开后在面板内展开整本漫画的页面缩略图网格（每张标注「第 N 页」，已有封面的页标「第 N 页 · 已保存」并描边），点击某一页就提取并设为当前封面（已保存的页直接切换为当前封面），完成后自动收起选择器。
    - **消除展开 / 操作闪烁**：封面管理面板只在 `loadBook` / 封面数据变化时维护内容，展开与收起仅切换可见性不重建；重排时用 `setUpdatesEnabled(false/true)` 包裹整块重建；切换封面不再触发全本预览重载。
    - 实测截图核对：封面管理展开无闪烁、页面选择网格 13 页完整显示且第 3 页标「已保存」、点击第 10 页提取并自动收起选择器、全本预览两行铺满宽度无横向滚动条。
- 第 14 步第二阶段剩余：动态分类按作者 / 年份 / 页数的更多条件、多封面管理。（“文件名读音”并非原始需求内容，已确认不做。）
- 第 14 步 UI 修订：所有弹出菜单统一走 `Theme::menuStyle()/Theme::polishMenu()`（纸白圆角、淡赭石选中底与赭石字、透明圆角窗口），覆盖工具栏排序/筛选/导入、书架右键与子菜单、溢出菜单、设置页下拉；设置页「默认排序方式」由原生 QToolButton 改为 `GhostBtn` 按钮 + 纸白菜单，与页面按钮一致；书架新增常驻左侧导航栏（浏览全部 / 只看收藏、阅读状态、收藏夹树、手动分类树，支持 ＋ 新建与右键新建子级 / 删除）；简介页新增「阅读整理」区：未读 / 在读 / 已读完切换、收藏夹多选胶囊与现场新建收藏夹。
- 第 14 步 UI 修订（书架侧栏增强）：书架导航栏暂时固定在右侧（不再支持拖动换边），可点标题行右侧 `‹` 收起成窄竖条，收起态显示 `›` 展开与 全 / ★ / 未 / 读 / 完 快捷筛选；收起状态持久化到 `AppSettings` 的 `shelf/sidebarCollapsed`。书架网格封面格按默认封面比例（236:332）随列宽联动高度（由 `ShelfPage::updateCoverHeights` 在重载 / 尺寸变化 / 页面切回时统一重算，避免阅读页与书架来回切换时布局错乱），收起/展开侧栏不再被拉扁或拉长；真实封面改为完整等比居中显示，不裁切图片，填不满的区域保持透明透出纸白底而不铺白边。
- 第 14 步 UI 修订（漫画 / 小说分栏与反馈修正）：书架不再有「全部」混合视图，改为页头「漫画 / 小说」两个胶囊分栏，默认漫画并显示各自数量；「简繁」改为一键直切（自动判定方向，无菜单）；右下角 Toast 改为墨色圆角气泡；简繁转换改为原地更新卡片文字（不重建卡片，不再闪烁）；新增原始文件丢失提示条与「重新检测 / 更改存储位置…」重新关联（保留元数据、封面与阅读进度，兼容内容变化与文件移动）。

- 第 15 步分集交互修订：简介页只有多集漫画才显示入口，按钮与面板统一叫「选集（N）」/「选集」而不再叫“分集管理”；单本短篇不显示选集入口。书架「批量编辑」栏移除批量转繁 / 转简按钮（简繁仍由工具栏独立按钮一键切换），改为「合并为分集」：勾选两本以上漫画后按导入先后合并成一本多分集漫画，第一本作主书籍、其余依次成为分集，合并后原书封面文件清理、其余元数据随删书清理。

- 第 15 步分集体验再修订：多集漫画简介页不再有「选集」按钮，分集列表直接在简介页默认展示，标题为「分集」；每行提供紧凑的「上移 / 下移 / 改名 / 移出」操作（改名为行内输入，不弹原生框）。书架上「合并为分集」会自动按集号（Ch01 / 第 1 话 / Vol.2）排序，并从分集标题里去掉集号与语言标签后取公共前缀生成系列名（如 Ubunchu_Ch01_eng… → Ubunchu）；若标题不含集号则保留导入顺序、系列名退回「合集」，用户可在简介页改名和调序。

- 第 15 步分集版式与简介再修订：合并分集时同步合并各书简介（去重、按分集顺序以空行连接），不再只保留第一话简介；分集列表改为漫画详情页常见的章节表格样式（单一列表容器 + 分隔线 + 悬停高亮），默认只显示页码与「⋯」，悬停或点开「⋯」才露出上移 / 下移 / 改名 / 移出；标题区只保留「分集 · 5 集 · 60 页」和低调的「导入文件 / 导入文件夹」文字按钮。

- 第 15 步分集三种视图：简介页分集区右上新增「紧凑 / 卡片 / 封面」切换，默认「紧凑」（胶囊式选集行 + 选中集操作条）；「卡片」为四列带分集首图缩略图的网格卡片，每卡带操作按钮；「封面」为横向封面大卡片行（选中集赭石底）。三种视图共享选中集、上下移、改名与移出逻辑；同时把「＋ 新建收藏夹」统一成与收藏夹胶囊同高的样式。

- 第 15 步分集细节修订：分集缩略图改为后台并发读取（QFutureWatcher + QtConcurrent），切换「卡片 / 封面」不再同步打开压缩包导致一卡一卡；去掉分集列表外层 EpisodeList 容器边框与选中集操作条的底色包边，封面视图不再在底部附加操作条；紧凑胶囊与操作条按钮缩小（胶囊 40px 高、操作按钮 24px 高）。

- 第 15 步预览与封面修订：封面外框去掉底色、边框与 10px 内边距，封面图片直接贴在简介主卡片上；全本预览默认只加载前 5 页，底部提供「显示其余 N 页」按钮，点击后才后台解码剩余页面；分集缩略图与预览缩略图各走独立单线程池，并直接把 128×172 缩略图传回界面，避免打开简介页或切换分集视图时一卡一卡。

- 第 15 步交互与稳定性修订：全本预览改为每批 5 页后台解码，未加载前不塞占位卡片，点击「显示其余 N 页」后逐批追加并显示进度，避免批量替换造成闪烁；分集列表去掉左上角「分集」标题；单击分集原地更新选中态、双击某一集直接从该集第一页打开阅读窗口（已打开的同书窗口会跳到该集）；「批量编辑」和「分集管理」拆成两个顶部工具入口：批量编辑负责加入收藏夹 / 分类等书架分组，分集管理负责合并为分集与拆分分集，拆分使用同主题勾选对话框。

- 第 16 步分组系统：`collections / collection_books` 作为书架分组使用，不占侧栏——默认书架视图把同一分组的多本书合并成一张堆叠卡片（多本书封面错位叠放、标题为分组名、标题行用与普通卡片一致的标签显示「漫画 · N 本」、元信息列出组内书名），卡片仍占一个普通卡片位置；点击堆叠卡进入分组视图查看组内书籍，页头复用「← 返回书架 + 分组名 / 分组 · N 本 + 重命名… / 解散分组…」，不额外占行、卡片与普通书架同高对齐；右键堆叠卡可打开、重命名、移动父分组或删除分组；批量编辑模式下勾选堆叠卡等于一次勾选组内全部书。支持直接拖拽整理：单书拖到分组堆叠卡上加入该分组，两本单书互拖可新建分组，分组互拖可合并，拖放悬停时目标卡片高亮并提示松手动作；分组视图内右键书籍可「移出分组…」。分组通过卡片右键「分组」子菜单或批量编辑「加入分组」创建与加入（新建分组 / 子分组），导入菜单「导入并创建分组…」导入后自动归入新分组。新增 `collectionNestingMoveAndOrder` 测试覆盖嵌套防环、排序、跨分组移动与父分组删除后的子分组提升。

- 第 16 步修订（分组与分集拆清）：分组不再区分有序 / 无序，也不再提供组内排序 / 卷标操作；有序 / 无序迁移到分集本身——schema v10 `books.episode_kind`（`ordered` / `unordered`，默认有序），简介页分集面板头部新增「有序分集 / 无序分集」切换并持久化，无序分集隐藏上移 / 下移按钮，摘要显示「N 集 · 有序 / 无序分集」。实机验证书架堆叠分组卡片（网格与列表）、分组视图返回与组内书目、侧栏已无分组分区与分集类型切换，`data_tests` 补充 `episodeKind` 读写断言。

- 第 16 步弹窗统一：新增 PaperDialog，应用内弹窗统一为无系统标题栏的纸白圆角卡片（自绘标题行、可拖动、统一关闭按钮、赭石棕主按钮与描边次按钮、柔和投影）；输入框、选择列表、确认框、提示框及拆分分集勾选面板全部改用它，拆分列表使用自绘赭石棕勾选框，不再出现原生标题栏和原生复选框。系统文件/文件夹选择框仍遵循系统规范。

- 第 16 步分组系统整体重构（交互统一，参考微信读书「选择→分组到」弹窗、Mihon「Set categories」、Apple Books「Add to Collection」的成熟心智）：分组改为扁平、单归属——一本书同时只属于一个分组，`OrganizationDao::setBookCollection(bookId, collectionId)` 在一个事务里先清旧归属再加入目标分组末尾（`collectionId <= 0` 表示移出不分组）；移走后空分组自动清理。所有分组入口收敛为同一个纸白单选弹窗 `chooseGroupDialog`（自绘 `PaperChoiceRow` 单选行，列出「不分组（移出分组）」+ 分组列表 +「新建分组…」，当前归属预选；批量选中归属不一致时默认不预选，必须明确选择才能移动；支持滚动与重名复用）：卡片右键第一屏直接是「移到分组…」，不再有「分组 ›」嵌套子菜单；批量编辑栏按钮改为「移到分组… / 加入收藏夹… / 加入分类…」，批量移动完成自动退出勾选态并回到书架；拖拽整理复用同一套 `assignBooksToGroup` 单归属语义（单书拖入分组、两本单书互拖新建/复用同名分组、分组互拖合并、分组拖到单书收编），不再出现「追加式加入导致一本书挂在多个分组、书架却只显示第一个」的数据/界面不一致。删除「移动到其他分组下面… / 新建子分组」等旧嵌套分组入口，堆叠卡右键只保留打开 / 重命名 / 解散分组，解散文案明确「只解散分组，不删除书，书回到普通书架」；`PaperDialog` 补充主/次按钮 disabled 样式。测试新增 `setBookCollection` 独占归属与移出断言。

- CI 修复：`NovelDocument::decodeText` 的 GBK 回退原来依赖 `QStringConverter::System`，结果随 Windows 区域设置变化，英文 runner（GitHub Actions windows-latest）上把 GBK 测例解成乱码导致 `reading_tests` 失败；Windows 下改为显式 `MultiByteToWideChar` 走 GB18030（54936）/ GBK（936），不再依赖系统区域。另把测试目标设为控制台子系统并在 `add_test` 中用 QTest `-o *_tests.log,txt` 落盘，CI `Run tests` 失败时自动 `cat` 各测试日志（此前 QTest 输出在 CI 日志里为空，只看到 `reading_tests Failed` 没有失败详情）。

## 下一步（一步一审批）

> 阅读对象同时支持**漫画**和**小说**：数据层已预留 `comic / novel` 类型、小说章节、文件与进度字段；**漫画源 / 小说源设置与多平台接入放在最后做**。

1. ~~第 5 步 · 主界面骨架~~（已完成）
2. ~~第 6 步 · 数据层~~（已完成：SQLite 15 表 + 迁移 + 5 组 DAO + AppSettings + 测试）
3. ~~第 7 步 · 导入链路~~（已完成：ZipArchive + ImportService + ImportQueue；`MojuanImportTests` 7 个用例 + 17 本真实样本 183 页回归）
4. ~~第 8 步 · 书架页 + 导入入口~~（已完成：真实数据书架、网格/列表、排序/筛选/搜索、右键菜单、简介占位弹窗、顶部导入菜单 + ImportQueue 进度/汇总 Toast）
5. ~~第 9 步 · 简介页 + 标签 / 收藏基础~~（已完成：当前页简介页、只读 / 编辑双视图、1~5 星收藏评分、已选标签 + 漫画 / 小说标签池 + 自定义标签、`ui/bookDetailMode` 设置；弹窗/侧栏留待后续）
6. ~~第 10 步 · 阅读页（启动页：继续阅读 / 待读清单 / 阅读历史 / 阅读统计，接真实数据）~~（已完成：`ReadingPage` 真实数据驱动 + 类型筛选 + 空状态 / 错误卡片；`ReadingDao` 按类型统计与 `isInReadingList`；简介页 / 书架右键菜单 / 顶部工具栏接入待读清单）
7. ~~第 11 步 · 独立阅读窗口~~（已完成：`src/reading/` 阅读内核 + `ReadingWindow` 独立无边框自绘窗口；漫画单页 / 双页 / 卷轴 / 缩放拖动；小说 TXT 主题 / 字号 / 行距 / 目录抽屉 / 自动跨章；进度与历史写入；`AppShell::openReader` 统一入口；顺手接入 TXT 小说导入；`MojuanReadingTests` 17 个用例）
8. ~~第 12 步 · 设置页（常用项接入真实设置）~~（已完成：通用 / 阅读 / 导入 / 隐私与高级已接入真实 `AppSettings`；启动页 `lastPage`、书库位置选择与恢复默认、测试用重置全部设置；外观主题 / 书架默认项 / 隐私模式仍如实占位待接）
9. ~~第 13 步 · 导入补全~~（已完成：RAR / CBR / 7Z（7-Zip / UnRAR）、嵌套压缩包展开、拖拽导入、损坏文件隔离日志；剩余 EPUB、大文件分块 / 缓存策略留待后续）
10. 第 14 步 · 书架完善（第一阶段已完成：标签组合筛选 AND/OR、阅读状态与收藏夹/手动分类筛选、收藏夹与手动分类树右键新建/加入、封面角标与进度条、阅读次数/文件大小排序、默认排序与视图持久化；第二阶段第一、二批已完成：封面提取规则 / 手动更换封面 / 出版时间编辑 / 全维度检索（标签与年份）/ 侧栏动态分类 / 独立「简繁」按钮（直接生效且原地刷新）/ 「批量编辑」勾选模式 / 导入与简介页「按文件名补全」+ 原始文件名随时可调回 / 原始文件丢失重新检测与更改存储位置；剩余：更多动态分类与多封面管理）
11. 第 15 步 · 简介页完善（第一批已完成：schema v4 `book_aliases` 别名系统 + 书架搜索书名 / 原名 / 别名双向匹配；简介支持 Markdown 富文本渲染，编辑态新增别名输入；简介页 `F5` 刷新元数据并保留滚动位置。第二阶段已完成多封面管理与全本缩略图预览（schema v6 `book_covers` + `CoverDao`；封面管理页内面板、页面提取、切换 / 删除；单本漫画全本缩略图渐进加载、点击打开阅读）；第三阶段已完成「导出」：简介页操作行新增「导出」按钮，菜单内提供「直接导出（原文件 / 文件夹原样复制）」与「默认导出（漫画按页序打包为单文件 CBZ，保留原始图片字节；小说按章节整理为 UTF-8 TXT）」，同名已存在自动追加 (2)，`ExportService` + `MojuanImportTests::exportDirectAndDefault` 覆盖；第四阶段已完成「分集」：简介页操作行新增「分集」按钮，展开页内分集管理面板（不弹窗）——按集列出集号、集名、格式与页数，支持「导入分集文件…」（可多选 ZIP / CBZ）与「导入分集文件夹…」，单集时导入后自动把“全一话”补成分集名；每集可「移出为独立书籍」（不删文件，自动生成该集封面并保持原书其余集完整）；阅读窗口用 `ComicSeries` 把一本书的多个分集按顺序拼成连续页面，底部显示“第 N 集 · 集名”，进度按当前集记录；`MojuanImportTests::episodesAddReadAndDetach` 覆盖；同时简介页移除「阅读整理」下方多余提示小字，漫画文件信息改为「总页数 · 集数」。第 15 步全部完成）
12. ~~第 16 步 · 分组系统（书架堆叠分组卡、嵌套、跨组移动、导入时创建）~~（已完成，并已修订为：合集改名分组，不占侧栏；默认书架将同组多本书合并成一张堆叠卡片（可见多本书、N 本角标），点击进入分组视图，卡片右键/分组视图头部可重命名、移动、解散；有序 / 无序迁移到分集 `books.episode_kind`（schema v10），简介页分集头部可切换；`OrganizationDao` 提供分组增删改查与组内关联接口，`MojuanDataTests::collectionNestingMoveAndOrder` 覆盖嵌套防环、排序、跨组移动与删父组后的子组提升）
13. 第 17 步 · 编辑漫画（页面增删排序、单页编辑、图层、撤销重做、备份与版本回滚、图片编辑设置）
14. ~~第 18 步 · 阅读窗口完善~~（已完成：底部浮层选集、时间/电量、亮度对比度底色、自动翻页、G 跳页、[ ] 间距快捷键、摸鱼模式、广告页标记与跳过）
15. ~~第 19 步 · 设置页剩余项 + 多套主题 / 自定义配色 + 隐私模式 / 密码管理器~~（已完成：纸白 / 暖纸 / 夜墨主题实时切换、6 个强调色预设 + 自定义十六进制色、界面字号 10~28 实时缩放；统一 `Theme` 动态调色 + `processQss` 角色感知重映射（含内联 QSS / 菜单 / 对话框 / 标题栏工具栏毛玻璃）；隐私模式隐藏封面与阅读历史；应用密码启动锁（盐 + 哈希））
16. ~~第 20 步 · 阅读页统计完善（热力图 / 时长分布 / 月报 / 待读拖拽排序）~~（已完成：`ReadingDao` 新增按天时间范围、24 小时与 Top 书聚合查询；新增自绘 `HeatmapWidget / HourDistributionWidget` 与主题一致的悬停提示；阅读页新增全宽热力图、时段分布、月报（`‹ ›` 切月、本月指标、常读 Top 4）；待读清单支持按住拖动手柄排序、筛选下保持另一类型槽位、展开全部 / 收起；`MojuanDataTests` 27、`MojuanImportTests` 18、`MojuanReadingTests` 17 全过）
17. ~~第 21 步 · 全局快捷键统一 + 多语言与简繁 + 引导 / 无障碍 / 响应式~~（已完成：统一快捷键与快捷键一览、溢出菜单真实动作、界面简繁切换 `zh-Hans / zh-Hant`、首次启动四步新手引导、高对比度模式、书架键盘焦点导航与 2~4 列响应式网格、阅读统计窄宽堆叠；`MojuanImportTests` 18 / `MojuanDataTests` 27 / `MojuanReadingTests` 17 全过）
18. ~~第 22 步 · 性能缓存优化与测试 / CI~~（已完成：`CoverCache` 封面原图 64MB LRU 内存缓存（路径 + 大小 + 修改时间失效）；`CoverPlaceholder` 按控件尺寸缓存缩放结果，悬停 / 焦点重绘不再重复平滑缩放；新增 `MojuanCacheTests` 与 `.github/workflows/ci.yml`（Windows MSYS2 MINGW64 + Qt6，构建并运行全部 4 组 CTest））
19. 靠后阶段：内容源设置与多平台接入 → WebDAV / 云同步 / 移动端预留 → AI 接入（按 `docs/ai-api-design.md` 分阶段实现）与插件 / 脚本 / API 暴露
- 第 16 步修复（合并/拆分后标题与简介）：schema v7 为 chapters 增加独立元数据列（description / author / original_title / published_on），合并为分集时把主书与每个单集书籍各自的标题/简介/作者等存到对应章节；拆出时新书直接用自己的章节元数据，不再拼成「原书名 · 分集名」也不再丢简介，旧合并书按原书简介分段与分集顺序回退还原（原书只剩一集时也还原为该集自己的标题与简介）；合并标题生成时去掉末尾纯数字编号，避免 xkcd_Geek_Collection_01/02/03 合并后残留 _0。真实书库已恢复 8 本受损书籍的标题与简介（改动前备份 mojuan_backup_before_restore_s46.db）；实机验证合并 2 集再拆出，标题/简介/作者/原名全部还原。

- 第 17 步（合集不再当成一本 60 页漫画 + 分集双击修复）：多集漫画在书架显示「合集 N 集」、简介页与文件信息只显示「N 集」不再把各集页数相加，全本预览只预览当前选中的一集（第 N 集 · 共 M 页），阅读窗口底部页数 / 进度条 / 双页跨页 / 进度保存都按当前集自己的页数走（Ubunchu 5 集每集 12 页，不再显示 1 / 60），schema v8 把旧合集进度从全书页号迁成集内页号；分集胶囊改为 selected 属性控制选中态，不再用 checkable，选中一集后双击不会再反选导致文字消失。实机验证书架、简介页、文件信息、预览、阅读窗口 1 / 12 与双击选中集后窗口正常。

- 第 18 步（阅读窗口完善）：
  - **底部浮层选集**：多集漫画底条在设置齿轮左侧新增 `第 N / M 集 ▾` 胶囊（110×30），点击打开宽 326px 的选集弹层（头部 46px、行高 42px、最多 6 行可滚轮滚动，行内显示集号 / 集名 / 页数）；当前集用赭石柔底 + 左侧细条标记，点行即跳到该集第一页并收起弹层，点面板外 / 再点胶囊 / `Esc` 收起，与设置面板互斥，打开时自动滚到当前集。小说与漫画底条新增「摸鱼」胶囊。
  - **时间 / 电量**：顶栏书名右侧新增时钟（`HH:mm`，15 秒刷新）与电池区域（Windows `GetSystemPowerStatus` 读取百分比 / 充电状态，自绘电池图标与百分比；无电池信息只显示时间）。
  - **亮度 / 对比度 / 底色**：设置面板加宽到 380px（漫画 8 行、小说 6 行）；漫画新增亮度 / 对比度（50%~150%，±10 步进，缩放后画面走 256 项 LUT 处理，透明像素用当前底色合成）与舞台底色（墨黑 / 纯黑 / 纸白 / 米黄）；偏好持久化到 `AppSettings`。自动翻页选项修复为「关 / 3s / 5s / 10s」正确文案与选中态；底色胶囊加宽后不再截断；漫画底条渐变加深，白底页面上按钮与文字也清晰可读。
  - **自动翻页**：设置面板可选 关 / 3s / 5s / 10s；时间到后漫画卷轴模式向下滚 0.86 屏、分页模式前进一跨页（`nextComicStep` 自动跳过广告页），小说翻页；打开设置 / 选集 / 跳页 / 目录 / 摸鱼时暂停，关闭后重排计时。
  - **快捷键**：漫画 `G` 打开居中跳页弹层（输入页码、Enter 跳转、Esc 取消，非法页码清空重输；跳页浮层打开时底条进度条几何保持不塌缩）；`[` / `]` 在 `{0,8,16,24}` 间切换页间距；`M` 或设置面板按钮标记 / 取消当前页为广告页；`` ` `` / `~` 或底条「摸鱼」胶囊切换摸鱼伪装（仿 Word 的《季度工作总结.docx - Word》假工作文档，Esc 或 `` ` `` 退出）；广告页自动跳过；底条第二行优先显示「广告页 · 双页」等状态（避免被长集名省略）。小说底条同步新增摸鱼胶囊与自动翻页。
  - **数据与测试**：schema 升级 v9 新增 `ad_pages(book_id, page_index, created_at)` 表，`ReadingDao` 新增 `adPages / setAdPage / clearAdPages`；`MojuanImportTests` 18、`MojuanDataTests` 25、`MojuanReadingTests` 17 全部通过；实机验证选集弹层切集、时间电量、设置面板全部新控件、自动翻页实际推进、`G` 跳页、`[ ]` 间距、`M` 广告标记与恢复、摸鱼伪装画面。

- 第 19 步（设置页剩余项 + 多套主题 / 自定义配色 + 隐私模式 / 密码管理器）：
  - **主题体系**：`Theme.h` 改为运行时调色板（`paper` 纸白 / `sepia` 暖纸 / `night` 夜墨），提供 `paper()/card()/ink()/accent()/...` 动态取色；所有进入控件的 QSS（AppShell 主样式、FramelessWindow、PaperDialog、ShelfPage 内联样式等）统一经 `Theme::setStyle` 记录原始 QSS 并走 `Theme::processQss`：按属性角色（文字 / 背景 / 边框）重映射颜色、识别并重算强调色家族、把低透明度深色遮罩翻成浅色、按 `uiFontSize/14` 缩放 `font-size`；主题切换时 `FramelessWindow` 重配调色板、重刷全部控件样式与标题栏 / 工具栏毛玻璃快照，自绘窗口（标题栏、导航栏、封面占位、阅读窗口）实时重绘。
  - **外观设置**：设置页「外观与主题」接入主题模式胶囊（纸白 / 暖纸 / 夜墨）、6 个强调色圆形色块（赭石棕 / 青黛 / 沉蓝 / 绛陶 / 苔绿 / 暮紫，选中带白环与 ✓ + 名称 hex）与「自定义…」（PaperDialog 输入 6 位 hex，格式不对有提示）、界面字号步进器（10~28 px），全部立即生效并持久化。
  - **隐私模式**：`CoverPlaceholder` 在隐私模式开启时不再绘制真实封面与书名（书架 / 简介页 / 阅读页全部生效），改画暖灰圆角块 + 锁形图标，大封面加「已隐藏」小字；阅读页 `buildListsRow` 把阅读历史替换为「隐私模式已开启 / 阅读历史已隐藏」提示，计数也改为「已隐藏」；关闭后立即恢复。
  - **应用密码 / 密码管理器**：`AppSettings` 新增 `hasAppPassword / verifyAppPassword / setAppPassword / clearAppPassword`，使用 16 字节随机盐 + 12000 轮 SHA-256 保存，无明文；`PaperDialog::getPassword` 支持圆点掩码输入与两次确认；设置页「隐私与高级」新增隐私模式开关、应用密码行（未设置「设置密码…」；已设置「修改密码… / 清除密码」，修改与清除前先验证当前密码，至少 4 位）；`main.cpp` 启动时若已设密码则先弹出「墨卷已锁定」`PaperDialog`，验证通过后才创建主窗口，取消则退出。
  - **测试与验证**：`MojuanDataTests` 新增 `appLockPasswordHashOnly`（验证盐 / 哈希落盘不含明文、改密换盐、清除），26 个用例通过；实机验证三套主题实时切换、自定义强调色、字号 15px 缩放、隐私模式封面与历史隐藏、设置密码弹窗掩码与两次输入、重启启动锁错误 / 正确密码、清除密码流程。

- 第 20 步（阅读页统计完善）：
  - **数据层**：`Models.h` 新增 `ReadingBookStat{bookId,title,type,seconds,sessions}`；`ReadingDao` 新增 `durationByDayRangeFor(since, until, type, error)`（`until<=0` 不设上界，旧 `durationByDayFor` 转调它）、`durationByHourFor(since, until, type, error)`（24 个本地小时槽位）与 `topBooksFor(since, until, type, limit, error)`（JOIN books 按书聚合时长 / 次数并排序）。
  - **自绘统计控件**：新增 `src/ui/ReadingStatsWidgets.h/.cpp`：`HeatmapWidget` 为 53 列 × 7 行周一对齐的近 12 个月热力图，按相对最大时长分 5 级并随 `Theme` 动态取色，悬停方格描边并用主题一致的墨色圆角提示显示日期与时长，月份标签按包含每月 1 号的那一周绘制，底部有“少…多”图例与“已读 N 天 · 最长连续 N 天”；`HourDistributionWidget` 为 24 小时柱状图，峰值用强调色、底部 0/6/12/18/23 刻度，悬停显示时段 / 时长 / 占比；两个图表的悬停提示改为自绘 `ChartTooltip`，不再出现系统原生白色提示框。
  - **阅读页布局**：保留 4 个 KPI 与近 14 天柱状图，新增全宽“阅读热力图”卡片，底部并排“阅读时段分布”与“月报”；月报默认当月，支持 `‹ ›` 切换月份（不能到未来），显示本月阅读时长、阅读天数 / 次数 / 日均 / 最长连续，以及本月常读 Top 4（细进度条，点击行继续阅读）；全部 / 漫画 / 小说筛选同时作用于热力图、时段分布与月报。
  - **待读清单拖拽排序**：每行新增拖动柄，按住移动超过 `startDragDistance` 才进入拖动、轻点仍打开阅读；拖动中按行中心实时交换布局、拖动行赭石描边加柔底，30ms 定时器负责拖到边缘自动滚动；默认显示 6 行并提供“展开全部（还有 N 本）/ 收起待读清单”；松手后结合当前类型筛选，只重排可见类型所在的槽位，另一类型保持原位置，再调用 `reorderReadingList` 持久化，失败则回滚并 Toast；底部提示为“按住拖动排序 · 点 × 移出”。
  - **测试与验证**：`MojuanDataTests` 新增 `statsRangesHoursAndTopBooks`（按天范围、类型筛选、上界、24 小时分布与筛选、Top 书排序 / limit / 空结果），27 个用例通过；`MojuanImportTests` 18、`MojuanReadingTests` 17 全过。实机验证热力图月份标签与悬停主题提示、时段分布与提示、月报切换 2026 年 12 月 / 2027 年 1 月、待读 8 本展开收起、拖动重排以及漫画筛选下拖动保持小说槽位；测试后已还原开发书库（17 本、0 待读）。

- 第 21 步（全局快捷键统一 + 多语言与简繁 + 引导 / 无障碍 / 响应式）：
  - **统一快捷键**：`AppShell::installShortcuts` 集中注册并在 `HelpDialogs::showShortcutHelp` 中列出——全局 `Ctrl+O` 导入、`Alt+W` 把当前书籍（书架焦点卡片 / 简介页当前书 / 阅读页最近在读）加入待读、`Ctrl+Shift+P` 开关隐私模式；书架 `Ctrl+F` 展开并聚焦搜索、`Ctrl+1 / Ctrl+2` 切换网格 / 列表、`Ctrl+T` 简繁转换、方向键在卡片间移动焦点、`Enter / Space` 打开简介或勾选、`Shift+F10 / 菜单键` 打开卡片菜单；简介页 `Ctrl+D` 收藏 / 取消收藏（5 星与 0 间切换）、`F5` 重新检测源文件并刷新元数据、`Esc` 编辑态先退出编辑、非编辑态返回书架；阅读窗口 `Ctrl+M` 开关摸鱼模式、`Ctrl+E` 预留编辑模式入口（显示主题 OSD 提示）。溢出菜单从禁用占位改为真实动作（导入、加入待读、收藏、隐私模式、新手引导、快捷键一览、关于墨卷）。
  - **界面简繁**：新增 `src/ui/L10n.h`，`L10n::setLanguage("zh-Hans" / "zh-Hant")` 后用 `MetadataTools::toTraditional` 转换静态 UI 文案并缓存，`L10n::ui()` 包住界面字符串；书名、作者、标签、章节名等用户数据不经过转换，保持原样。`AppSettings` 新增 `ui/language`（默认简体，保存后重启生效），设置页「通用 → 界面语言」改为简体 / 繁体胶囊；书籍解析 / 写库用的数据字面量（“全一话”“合集”“分集”及集号正则）保持简体不转换。
  - **新手引导与快捷键帮助**：新增 `src/ui/HelpDialogs.h/.cpp`，首次启动自动弹出 4 步可交互 `PaperDialog` 向导（跳过 / 上一步 / 下一步 / 开始使用，支持左右方向键，完成后写 `ui/onboardingDone`）；「快捷键一览」按全局 / 书架 / 简介页 / 阅读窗口分组展示。设置页通用页新增「新手引导与快捷键」行可随时重看，溢出菜单也有入口。
  - **无障碍与高对比度**：`AppSettings` 新增 `accessibility/highContrast`，`Theme` 增加高对比度调色板（浅色主题纯白底 + 纯黑字、夜墨纯黑底 + 纯白字、加深边框与焦点框），并修复 `transformColor` 亮度未归一导致高对比度深色文字变白的问题；设置页外观页新增「高对比度模式」开关，重启后仍保持。`PaperDialog` 按钮支持键盘焦点并绘制可见焦点框；`BookCard` 支持 `StrongFocus`、可访问名称与 2px 强调色焦点框。
  - **响应式布局**：书架网格按内容区宽度在 2~4 列间自适应（目标列宽 220px，四舍五入取列数），宽度变化时原地重排现有卡片并重算封面高度，不重建卡片；阅读页「阅读时段分布 + 月报」在滚动区宽度小于 1120px 时从左右两栏切为上下堆叠。
  - **测试与验证**：`MojuanImportTests` 18、`MojuanDataTests` 27、`MojuanReadingTests` 17 全过。实机验证首次启动引导及完成标记、快捷键一览与溢出菜单真实动作、简体 / 繁体切换重启后界面繁体而书名保持原样、高对比度开关与重启恢复、书架宽屏 4 列 / 窄屏 3 列（1141px 窗口）原地重排、阅读统计窄屏上下堆叠、`Ctrl+F / Ctrl+1 / Ctrl+2 / Ctrl+D / Alt+W / Ctrl+Shift+P / Ctrl+O / Esc / Ctrl+E / Ctrl+M`、键盘焦点框与方向键 / Enter 打开简介；测试后已还原开发书库（17 本、2 待读）与注册表。

- 第 21 步修订（按用户反馈）：
  - **统一页面画布与书卡底色**：`#PageCanvas` 改为透明，不再用经过主题变换的矩形底色铺满；书架卡片自绘的 `Theme::paper()` 与 FramelessWindow 自绘的圆角纸面成为同一层颜色，纸白 / 暖纸 / 夜墨三套主题下卡片与背板完全一致，同时露出窗口右上 / 右下圆角（修复设置页右上、右下变直角的问题）。
  - **精简溢出菜单**：移除“添加当前到待读”“收藏当前书籍”两个不属于全局菜单的操作，仅保留导入、隐私模式、新手引导、快捷键一览、关于墨卷；`Alt+W` 与 `Ctrl+D` 快捷键在对应页面仍可用。
  - **关闭按钮悬停圆角**：`TitleBar::WinButton` 绘制悬停 / 按下背景时按标题栏上圆角路径裁剪，关闭按钮贴右上角的红色悬停底不再把无边框窗口圆角盖成直角。

- 第 22 步（性能缓存优化与测试 / CI）：
  - **封面原图 LRU 缓存**：新增 `src/ui/CoverCache.h/.cpp`，以「路径 + 文件大小 + 修改时间」为键缓存解码后的封面 `QPixmap`，上限 64 MB（按像素字节数计成本，超出按 LRU 淘汰；单张超过上限一半不缓存；损坏 / 缺失文件不污染缓存）；书架网格 / 列表、阅读页、简介页的封面加载统一走 `CoverCache::load()`，避免页面切换或重建卡片时重复读盘解码；应用退出例程清空静态缓存，避免 `QPixmap` 晚于 GUI 平台释放。
  - **封面缩放结果缓存**：`CoverPlaceholder` 新增 `scaledCover()`，按控件尺寸与源图 `cacheKey` 缓存 `SmoothTransformation` 结果；悬停 / 焦点框重绘时不再每次都整图重新平滑缩放；`setCoverPixmap()` 替换封面时自动失效。
  - **自动化测试**：新增 `tests/cache_tests.cpp` / `MojuanCacheTests`，覆盖首次加载入缓存、二次读取命中同一底层数据不重复解码、替换文件后失效重载、缺失 / 损坏文件不缓存、清空后计数与占用归零；CMake 注册 `cache_tests` 到 CTest。
  - **CI**：新增 `.github/workflows/ci.yml`，在 `windows-latest` 的 MSYS2 MINGW64 环境安装 GCC / CMake / Ninja / Qt6 / zlib，Release 配置构建后以 `QT_QPA_PLATFORM=offscreen` 运行全部 4 组 CTest（`data_tests / import_tests / reading_tests / cache_tests`）。
  - **验证**：本地 `ctest` 4/4 全过；`MojuanCacheTests` 输出 4 passed（含 init / cleanup）；Release 构建实机启动阅读页与书架页，封面显示与缓存命中前一致。

- 阅读窗口体验优化（「编辑漫画」前）：
  - **进度条拖动不卡顿**：按住 / 拖动进度条只更新滑块位置与目标页码气泡（`m_sliderDragRatio`），不改页、不解码；松手才 `seekToRatio` 真正跳页并触发短过渡。拖动期间不自动隐藏浮层；单击进度条同样在松手时生效，保持「先看目标、确认再跳」的预览语义。
  - **漫画翻页过渡**：单页 / 双页翻页改为 190ms ease-out 过渡（`m_flipTimer` + `QElapsedTimer` 按真实时间计进度）：旧页留在底层保持不透明并轻让 5.5% 舞台宽，新页从翻页方向滑入并淡入，全程不透出舞台底色闪白；支持正向 / 反向及快速连翻打断重启。重构 `paintComic` 的排版为 `spreadPages / spreadTargets / drawSpread` 复用，翻页期间原图缓存与缩放缓存共同保护旧页、避免动画中途被淘汰重算。
  - **预加载更温和**：原图预加载由「一次同步解码后续 4 页」改为 `m_preloadQueue` 逐页处理（每页间隔 20ms），并暂停在翻页动画 / 平滑滚动期间，避免抢 GUI 线程掉帧；补上往前预载 1~2 页，缩放缓存从 4 条增到 6 条并改为 LRU（命中移到队尾）；只对前后相邻的一组页做 `SmoothTransformation` 预缩放，更远页只预载原图，减少无谓的大图缩放卡顿。
  - **平滑滚动与输入**：小说正文一屏滚动 / 滚轮滚动、漫画卷轴模式的滚轮 / 翻页键滚动都改为 60fps 指数缓动（`m_scrollTimer`，约 0.3 每帧逼近目标，离目标越远越快、临近收住）；支持触控板 / 高精度滚轮的 `pixelDelta`（小说 / 卷轴按像素滚，分页漫画累计 90px 翻一页）；新增鼠标侧键（后退 / 前进）翻页 / 滚一屏。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）；Release 实机打开《Ubunchu》双页（4–5 / 12）点右侧翻页，40ms 截图可见旧页从左让位、新页滑入淡入，190ms 已落定到 6–7；拖进度条从第 6–7 页拖到 75%，拖动中画面仍是 6–7 而气泡显示「第 1 集 · 第 10–11 页 · 75%」，松手 250ms 后落到 10–11 页；设置面板切卷轴模式后滚轮滚动正常；《雾港来信》滚轮 / 跨章正常。测完关闭应用，已用备份还原开发书库与 `reading/mode=double`。

- 阅读窗口体验优化·第二轮（大跨度跳页更丝滑 + 进度条缩略图）：
  - **后台异步整页渲染**：`ComicDocument / ComicSeries` 新增 `thumbnail(index, box, nativeSize*, error*)`（`QImageReader::setScaledSize` 直接按目标框解码缩小，同时返回原图尺寸，损坏文件返回错误）；阅读窗口新增前台渲染（2 线程）、预加载（1 线程）、缩略图（1 线程）三个 `QThreadPool`，通过 `QtConcurrent::run + QFutureWatcher` 回到界面线程，后台读取只读 `std::shared_ptr<const ComicSeries>` 副本，`m_renderEpoch` 在换书 / 布局 / 缩放 / 间距 / 亮度 / 对比度 / 底色变化时丢弃过期结果。单页 / 双页在后台把整组跨页解码、排版、缩放、调色后合成为一张透明底图缓存（LRU 6），界面线程只贴已合成像素，不再同步解压 / 解码 / 取尺寸；卷轴模式也改为异步缩略渲染 + 极淡圆角占位，缓存 LRU 10；预加载逐组补队且旧任务不会清掉新任务状态。
  - **过渡动画重做**：相邻翻页 200ms ease-out——旧页沿方向让位并随时间渐隐（`1 - t²`）、新页滑入并淡入（`1 - (1 - t)^3`），解决封面 / 尾页与双页宽高比不同结束时硬切的问题；大跨度跳页改用 300ms fade-through——旧页保留在画面中整体淡出并轻放大（0.35s 内 `smoothstep`），新页从 98% 缩放淡入（后 70% 时间 `smoothstep`），不再复用「只滑一格」的翻页过渡；目标远页尚未解码完成时保留旧页，延迟 140ms 才在底部显示「正在载入 第 X 集 · 第 Y 页…」小药丸，解码完成后直接进入 fade-through；动画打断时从上一段目标页继续；首次打开做淡入。
  - **进度条缩略图预览**：悬停进度条 130ms 后、按住拖动时立即在滑块上方弹出深色圆角缩略图卡片（最大 208×148 逻辑像素、带小三角、柔和阴影与「第 1 集 · 第 6–7 页 · 42%」标签），双页模式在后台把目标跨页两页缩略图并排拼成一张跨页预览；缩略图单线程池异步解码，LRU 24，损坏页记入失败集合显示「无法预览」，加载中显示「载入中…」并保持与已缓存页 / 默认比例一致的占位框；快速拖动只保留最新等待目标，上一张解码完再补最新一张，不堆积过期请求；悬停 / 拖动 / 松手 / 离开 / 隐藏浮层 / 关闭窗口均清理状态；小说进度条仍使用紧凑章节气泡。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）；Release 实机悬停进度条出现《Ubunchu》第 6–7 页双页缩略图卡片，拖动到最左时画面保持旧页 10–11 而卡片立即显示封面单页缩略图 0%，松手后先旧页 +「正在载入 第 1 集 · 第 1 页…」、随后旧页整体变暗淡出、最终封面淡入落定；相邻翻页、单页 / 双页 / 卷轴模式切换与卷轴滚轮均正常。测完关闭应用，已用备份还原开发书库并确认 `reading/mode=double`。

- 阅读窗口体验优化·第三轮（去除晃眼动效 + 重做浮层显隐条件）：
  - **翻页动画改成原位淡入**：参考 CDisplayEx 的 In-place 过渡（「下一 / 上一页在原位逐渐显现，不移动」）以及电子墨水阅读器「可关闭翻页转场」的建议，彻底去掉上一轮的整页横向位移、缩放和「先淡出到空背景再淡入」做法：旧页保持原位垫底，新页在同一位置以 ease-out 快速淡入，旧页只在新页几乎完全覆盖后的最后 22% 收尾淡出；不再透出深色底造成整屏明暗起伏，也没有位移造成的视觉晃动。相邻翻页 90ms，跨页大跳 160ms；首次打开 / 重新布局不再播整屏淡入，直接落定。相邻翻页逐帧亮度采样 119.3→115.6（只体现两页本身平均亮度差异，中途无下探）；大跳时旧页 + 延迟「正在载入…」保留，后台完成后同样原位淡入，亮度 211→211→193 单调跟随目标页，中途无暗场。
  - **浮层显隐条件重做**（参考 ComicRack「鼠标移动到窗口底部才出现导航条」、CDisplayEx「点击画面中央显示界面」及沉浸式阅读器的边缘唤出）：
    - 隐藏时：鼠标真正进入窗口顶 / 底 28px 边缘热区才唤出浮层，原来上下 56 / 64px 一整片区域一划过就弹的情况取消；加入迟滞，隐藏后指针若仍在热区内，必须先移出热区再回来才会重新唤出，不会原地反复闪出。
    - 显示时：在顶栏 / 底栏上移动会重新计时空闲隐藏（2.6 秒）；从浮层移回阅读画面后 420ms 收起；鼠标离开整个窗口 420ms 后收起；静止 2.6 秒后无论指针停在进度条还是按钮上都会收起（修掉拖动松手后鼠标停在进度条上导致浮层常驻不隐藏的问题）。
    - 阅读动作退场：点击左右翻页区、滚轮 / 触控板翻页滚动、方向键 / 空格 / 自动翻页触发阅读导航时，浮层若开着会在 420ms 后收起，不再被翻页动作反复续命；设置 / 选集 / 跳页 / 目录等弹层仍保持常显直到关闭。
    - 设置面板：点击面板外任意非按钮位置只收起设置面板，不会穿透到舞台翻页；中键 / 中央点击切换浮层、齿轮开关设置等既有操作保留。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证：画面中部移动不唤出浮层；进入旧顶栏下沿（y=80）不唤出，真正贴近顶边（y=42）才出现；移回画面 600ms 后收起；底部边缘唤出正常；拖动进度条后松手 600ms 仍显示，3.4 秒后即使指针仍停在进度条上也已自动隐藏；设置面板点外部只关闭面板且页码不变，随后自动隐藏；浮层显示时按右方向键翻页后浮层退场；屏幕抓帧确认相邻翻页与大跳均为原位淡入、无位移 / 缩放 / 暗场。测完关闭应用，已用备份还原开发书库与阅读设置（双页）。

- 阅读窗口体验优化·第四轮（跨集分段进度条 + 设置全滑条 + 改任何设置都不再闪屏）：
  - **进度条真正分段**：参考 YouTube / Bilibili 章节分段进度条与 SegmentedProgressBar 每段独立填充的做法，新增 `ComicProgressSegment / comicProgressSegments()`：多集漫画按每集页数占全书页数比例分配段宽，段间留细缝，单集时退化为整条一段；每段独立绘制圆角轨道与填充（前面的集全满、当前集按可见最后一页比例、拖动时跟随指针所在段与 x 连续填充），去掉原先只在 10% 处画装饰小点的摆设逻辑。悬停 / 拖动 / 点击统一经 `comicTargetFromSegments()` 做「轨道比例 → 段 → 集内页 → 双页跨页」映射，气泡显示全书百分比与集号（如「第 2 集 · 第 1 页 · 22%」），缩略图预览也跟随跨集分段，点击任意一段可直接跳到对应集页。
  - **设置面板连续量改滑条**：漫画设置面板的缩放 / 页间距 / 亮度 / 对比度、小说设置面板的字号 / 行距全部改为自绘滑动条（轨道 + 填充 + 圆点 + 光晕 + 右侧加粗数值，纸白 / 暖色 / 夜墨主题配色统一，悬停与拖动高亮，鼠标移入变水平拖动光标），阅读模式、自动翻页、底色、主题、广告页保持胶囊 / 按钮；范围：缩放 40%~400%（接近 100% 吸附）、页间距 0~40px、亮度 / 对比度 50%~150%、字号 12~36、行距 1.20~3.00（0.05 步进）。
  - **改设置不再闪屏**：
    - 单页 / 双页渲染缓存 `SpreadEntry` 改为保存「未调色底图 `base` + 当前调色结果 `pix`」，后台只负责解码 / 缩放 / 拼合，亮度、对比度、底色在绘制时用 256 项 LUT 即时重算；改色调不再清空缓存、不递增 epoch，当前跨页与进度条缩略图都从底图即时重调。
    - 卷轴模式 `ScaledEntry` 同样改为保存底图并在绘制时即时调色（亮度 / 对比度 / 底色不再触发后台重渲染），拖动滑条时卷轴页逐帧跟随变亮变暗，滚动和调色都不再等待后台重绘。
    - `invalidateScaledCache()` 改为只递增 `m_renderEpoch` 并取消在途任务，保留旧缓存条目作为过渡底图；缩放 / 页间距滑条拖动期间只更新数值并启动 90ms 防抖提交，拖动中用当前底图按比例原位缩放预览，松手后再后台重渲染清晰版并原位替换；卷轴模式过渡帧按新槽位铺放旧图。
    - 模式切换新增过渡底图 `m_modeGhost`：单页 / 双页 / 卷轴互切前先把当前舞台画面拍成快照盖在最上层，新模式首帧就绪后 160ms ease 淡出，解决卷轴模式没有通用缓存导致切换时露出约 100ms 空舞台黑底的问题。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证：《Ubunchu》5 集进度条显示 5 段且段间细缝清晰，悬停第 2 段弹出「第2集·第1页·22%」缩略图，点击第 2 段跳到第 2 集第 1 页；缩放滑条拖动过程采样亮度 84~102 无空帧、松手 220% 清晰落定；页间距拖动 0→13px 采样恒为 141.6、松手后 143.5 无闪屏；亮度拖动（单页 / 双页与卷轴模式）亮度 181→150→146 即时平滑下降，对比度拖动 146→137 即时变化；双页↔单页 ↔卷轴切换采样连续（卷轴→双页 145→139→111、双页→卷轴 115→117→124→141→146，中途无暗底）；切换纸白底色立即生效；小说面板显示字号 / 行距 / 亮度 / 对比度滑条，拖动字号 18→23 实时重排无空白，拖动亮度 226.5→194.8 平滑变暗。测完关闭应用，已还原开发书库与阅读设置（双页、亮度 / 对比度 100、页间距 0、字号 18、默认底色）。

- 阅读窗口体验优化·第五轮（中央载入转圈 + 滑条手指光标 + 快捷键按鼠标位置缩放）：
  - **画面中央载入转圈**：移除原先舞台底部的小药丸「正在载入…」提示，改为舞台正中央 44px 高深色半透明圆角药丸（`#201d1a` 214 alpha 底 + 1px 白 28 描边），左侧 18px 直径转圈（淡白底环 + 250° 亮白弧、圆头，`m_spinTimer` 16ms 刷新约 0.9 秒顺时针一圈），右侧 12px 半粗体暖白文字「正在载入 第 6–7 页…」/「正在载入…」（过长省略）；保留 140ms 延迟避免瞬时闪提示。旧页仍可见而目标页未就绪时在旧页正中央叠加转圈；无任何可见帧时 `drawStageLoading` 立即绘制同一转圈；切页完成、翻页动画中、模式过渡底图期间、卷轴模式及关闭窗口时停止转圈定时器。
  - **滑条 / 进度条手指光标**：设置滑条与进度条悬停、按下、拖动全程使用 `Qt::PointingHandCursor`（手指），不再出现水平双向箭头 `↔`；窗口边缘拖拽缩放的光标保持不变。
  - **快捷键缩放锚定鼠标位置**：新增 `setComicZoomAt(zoom, anchor)`：键盘 `+` / `-` 与 `Ctrl+滚轮` 以当前鼠标位置（不在舞台上则用舞台中心）为锚点，单页 / 双页保持鼠标下的内容点不动，卷轴模式记录锚点所在页与页内相对位置后反算滚动量；设置面板的缩放滑条仍保持舞台中心缩放（拖动时按比例更新 pan 并夹紧边界）。缩放过渡预览改为以内容中心 + pan 等比绘制，预览与清晰版位置一致。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证：滑条悬停与拖动时 `GetCursorInfo` 光标句柄与系统手形光标一致；鼠标在 (700,330) 从 100% 连按 `+` 放大到约 266%，缩放前后该坐标附近发梢与耳朵区域并排对比完全对齐（同一内容点留在鼠标下，而非向舞台中心偏移）；用 8 页 4000×5600 高复杂度 PNG 漫画制造慢载入场景，`G` 跳到未预载的第 6–7 页时画面正中央出现旋转药丸「正在载入 第 6–7 页…」，连续两帧圆弧角度不同确认转动，加载完成后转圈消失并显示目标页。测试后已关闭应用、还原开发书库与阅读设置，并清理测试导入文件。

- 阅读窗口体验优化·第六轮（进度条按当前集单条 + 修复关窗/加载中退出卡顿与缩放后切页比例回退）：
  - **进度条改回按当前集**：删除全书跨集分段（`ComicProgressSegment / comicProgressSegments / comicTargetFromSegments`）。漫画进度条现在始终只有一条连续轨道，只表示「当前这一集」内的进度：`comicProgressTarget(ratio)` 先取当前页（卷轴模式按视口 35% 位置探测所在页）得到所在集，再用 `ratio × 本集页数` 映射到集内页号，双页模式再合并跨页；悬停 / 拖动 / 点击都只在当前集内跳页，不会跳到其他集；气泡百分比为本集内进度（多集时仍带「第 x 集 ·」），换集通过选集菜单 / 目录。
  - **关闭阅读窗口 / 加载中退出不再卡住主界面**：根因是 `ReadingWindow` 把三个 `QThreadPool` 作为子对象，析构时会等待全部排队与在途解码任务结束，GUI 线程被阻塞数秒，表现为关窗后点「继续阅读」无响应。现改为 `m_cancelFlag`（共享原子取消标记）+ `releaseRenderPools()`：析构时置取消标记、将线程池摘离父对象并 `clear()` 丢弃排队任务，再交给后台 `std::thread(...).detach()` 等待在途任务结束后 `delete`，GUI 不等待；后台解码 / 缩放 / 拼合循环中多处检查取消标记提前返回。
  - **缩放后切页不再出现比例回退**：`PagedRenderResult` 增加 `zoom / gap / dpr`，提交任务时记录并按实际参数建立缓存条目，不再用结果回来时的当前缩放误建；`paintComic` 统一按 `m_zoom / entry.zoom` 缩放预览旧页 / 新页 / 等待期间保留的旧页；只有当前 epoch（或与当前跨页一致）的条目才会被当作当前画面绘制，避免旧 epoch 帧串页。
  - **快速缩放后切页不再被过期预加载堵塞**：新增共享 `m_taskEpoch`，`resetComicRendering()` / `invalidateScaledCache()` 递增 `m_renderEpoch` 时同步写入；所有分页 / 缩放后台任务捕获自己的 epoch，任务开始前与解码 / 缩放 / 拼合过程中一旦发现 epoch 过期立即放弃，线程池不会被旧 epoch 的排队预加载堵住。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证（《Ubunchu》双页）：连按 3 次 `+`（约 152%）后立刻按 `→`，旧页保持放大、中央转圈显示「正在载入 第 1 集 · 第 10–11 页…」，约 1 秒内目标页以 152% 清晰落定、不再缩回 100%；复位 100% 后连按 10 次 `+`（约 400%）并立刻翻页，约 120ms 后 Alt+F4 关闭，阅读窗口 77ms 内隐藏，主界面立刻响应（250ms 内点击卡片即可打开另一本书阅读窗口，约 300ms 出现窗口）；连续多轮打开 / 关闭《Ubunchu》阅读窗口，打开约 0.5s、关闭 15~77ms，主界面与「继续阅读」卡片始终可点、无未响应。测完已关闭应用，并用备份还原开发书库与阅读设置。

- 阅读窗口体验优化·第七轮（当前集按页分段进度条 + 缩放后切页复位 + 模糊预览渐进加载 + 无序分集整理 + 书架左右独立滚动）：
  - **进度条一集一条、集内按页分段**：进度条只表示当前所在集（一集一条，不按全书多集切段）；条内按本集页面等分成一条条小段（段间留细缝，每段独立圆角，页数很多时自适应收窄间距避免糊成或溢出）。已读页整段填充，当前双页跨页对应两页一起填充，滑块停在已读最后一页段末；悬停 / 拖动 / 点击由 `comicTargetFromSegments()` 按落点对应页（双页对齐跨页）映射集内页码，气泡显示「第 N 集 · 第 x–y 页 · 本集百分比」，缩略图预览跟随目标页；换集后进度条切换为该集页段。
  - **缩放后切页缩回原比例**：`setComicPage()` 单页 / 双页切到新跨页前，若当前缩放不是 100% 则先复位 `m_zoom = 1.0`、清空平移并让缩放缓存失效，再切换页码，避免旧缩放预载帧被当作目标页画面；卷轴模式滚动不强制复位。
  - **大幅跳页先显示模糊低清预览**：`SpreadEntry / PagedRenderResult` 增加 `lowRes` 标记与 `m_pendingPreviewStarts` 去重集合；翻页目标先提交一张约 420×600 解码框的低清合成预览并立刻原位淡入显示，同时提交完整清晰渲染，清晰帧到达后原位替换，不覆盖已到清晰帧、不写入失败页；`spreadPreviewReady()` 让低清预览显示时停止转圈等待提示。`ComicDocument::readThumb()` 改为仅当原图大于目标框时才 `setScaledSize`，避免把小图放大解码；整页渲染也改走 `thumbnail()` 按目标框缩放解码，明显缩短单页等待时间。
  - **简介页无序分集整理**：无序分集隐藏「紧凑」视图并强制切到卡片；切换到无序时用 `QCollator`（数字自然序、忽略大小写）按文件名 stem 排序（文件夹取文件夹名），通过新增 `ImportService::reorderEpisodes()` 事务化写入 `book_files.sort_order` 与 `chapters.index_no`；无序下卡片 / 封面视图隐藏序号角标，章节标题若是「第 N 集」这类自动序号则回退显示文件名；无序时上移 / 下移按钮同样显示可用，调整后持久化并在重开后保持。
  - **书架左右独立滚动**：`ShelfPage` 拆出 `m_cardsScroll`（左侧卡片区）与 `m_sidebarScroll`（右侧书架导航）两个透明无边框 `QScrollArea`，外层页面自身关闭纵向滚动条；侧栏固定宽度设在滚动区上、内部面板填满视口，右侧出现滚动条时导航内容 x 坐标不再左右偏移；`reloadKeepingScroll()` 分别保存 / 恢复两栏滚动位置。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证：《Ubunchu》第 4 集（12 页）双页模式底部浮层显示一条 12 段页分段进度条，第 10–11 页时已读 11 段、仅最后 1 段未填充，悬停第 4 页段缩略图气泡显示「第 4 集 · 第 4–5 页 · 42%」，点击该段跳转到 4–5 / 12 后前 5 段填充、滑块停在段末；按 `0` 复位后连按 `+` 到约 152%，按 `→` 后约 340ms 已显示目标页模糊低清预览且页码 / 缩放回到 100%，约 1s 后清晰帧原位替换；已用临时 900ms 清晰帧延迟专门抓帧确认低清预览与清晰帧两阶段画面（测试后已移除延迟代码）。简介页把 Ubunchu 从有序切到无序后 toast 提示按文件名排序、紧凑按钮隐藏、卡片显示 `Ubunchu_Ch01_eng` 等无序号标题且上移 / 下移可用；书架在 1467×620 窗口下左侧卡片区与右侧导航各自出现独立滚动条，进入「英文」分组后右侧导航位置与宽度保持不变。测完已用备份还原开发书库、阅读设置与注册表。
  - **第七轮修订（按用户反馈）**：移除漫画按页分段进度条上的圆形滑块与悬停落点圆点，不再绘制任何圆点/光晕；改为悬停命中某一段时由该段自身呈现悬浮态——段高由 6px 增至 9px，未读段叠加浅色高亮，已读段通过抬高段高凸显；页码气泡与缩略图预览保持不变。实机验证悬停已读第 1 段与未读第 12 段时对应段落明显变高/提亮，无圆点遮挡，气泡分别显示「第 5 集 · 第 1 页 · 8%」「第 5 集 · 第 12 页 · 100%」。

- 导入文件夹改为自动分析弹窗（支持分组 / 分集 / 批量单本）：
  - **原因**：菜单「导入文件夹…」原来直接走 `ImportService::importFolder`，只会递归收集散图；遇到只含 CBZ 等压缩包的文件夹（如 39 话的 Pepper&Carrot 测试目录）时扫描不到任何图片，直接导入失败。
  - **目录分析**：新增 `ImportFolderAnalyzer`，递归扫描所选目录并识别最小可导入单元——漫画图片文件夹（含直接散图且整棵子树没有压缩包时整包作为一本；同目录同时有压缩包时忽略散图）、CBZ / ZIP、RAR / CBR / 7Z、TXT 小说；记录顶层子文件夹名作为候选分组，按相对路径自然排序；损坏或不支持的项计入忽略列表并保留名称；提供漫画 / 小说数量、总页数、总章节数、是否全部可作分集、是否可归组等判断。
  - **多模式导入**：新增全集 / 分集打包 `ImportService::importEpisodeBundle(title, paths)`，首项建书并改名为合集名，其余按顺序调用 `addEpisodeToBook` 追加为分集；`ImportQueue::enqueueEpisodes` 接入后台队列，失败集写入隔离日志，首项失败则不创建合集。`AppShell` 的「导入文件夹…」与拖入单个文件夹统一走 `promptFolderImport`；同名顶层分组自动复用，批量分组导入结束后只重载一次书架。
  - **自动分析弹窗**：新增 `ImportFolderDialog`（继承 `PaperDialog`，沿用纸白无边框主题）：顶部展示「已从『文件夹』自动识别出：N 本漫画（M 页）、K 本小说（C 章）」与已选数量，悬停忽略项可看名称；中间是自绘圆角复选框列表（全部默认勾选、支持全选 / 取消全选，右侧显示格式 / 页数 / 顶层分组），下方四张自绘单选方式卡片——「分集导入」「归入同一分组」「按子文件夹分组」「批量作为单本导入」，不可用的方式置灰并写明原因（如混入小说不能分集、所选内容不在子文件夹里不能按子文件夹分组）；按目录结构智能推荐默认方式（符合剧集命名规律且全为漫画→分集；有子文件夹→按子文件夹分组；否则→单本）；分集与同一分组模式显示名称输入行（默认文件夹名，为空时拦截），底部「取消 / 开始导入」。
  - **测试与实测**：`tests/import_tests.cpp` 新增 `folderImportAnalysisAndEpisodeBundle`，覆盖混合目录分析、跳过项、图片文件夹整包规则、分集命名识别、自然排序、合集建书 / 改名 / 分集标题与页数 / 进度回调；本地 `ctest` 4/4 全过（data / import / reading / cache）。Release 实机验证：① 混合目录（5 个 CBZ + 1 个 TXT，含 SeriesA / SeriesB 两个子文件夹）弹窗识别 5 本漫画 10 页 + 1 本小说 2 章，默认「按子文件夹分组」，导入后新增 6 本，SeriesA 归入 2 本、SeriesB 归入 2 本，根目录的 Standalone 与 Novel_Test 保持独立；② 仅含 `Episode_Series_E01/E02.cbz` 的目录默认「分集导入」，名称框默认目录名，导入后生成一本 2 集 4 页的合集；③ 普通两本 CBZ 目录默认「批量作为单本导入」，改选「归入同一分组」并导入后生成 `ui-group-test` 分组且组内 2 本。测完已关闭应用并还原开发书库（17 本、23 个文件记录、2 个分组、11 张封面）、files / covers 目录与注册表。
- 阅读窗口与简介页体验·第八轮（按阅读单元分段 + 超长分集自适应分组 + 简介页分集折叠 + 卷轴裁切修复）：
  - **双页 / 多页按阅读单元分段**：`ReaderMath::progressUnits(pageCount, doubleMode)` 给出本集每个阅读单元的页区间——单页 / 卷轴一页一单元；双页第 1 页封面单独一个单元，之后每两页合成一个跨页单元（5 页双页 = [1][2–3][4–5] 三段，7 页 = 4 段，4 页 = 3 段）。`ReadingWindow` 的进度条只画当前这一集的一条，段与段之间留圆角细缝；悬停 / 拖动 / 点击命中哪一段就映射到对应的阅读单元（双页自动对齐跨页），当前单元整段填满，拖动时跟随指针在该段内连续填充；去掉所有圆点 / 光晕，悬停时只让该段自身抬高并提亮。
  - **超过 100 页按窗口宽度自适应合并**：新增 `ReaderMath::progressBlockSize(unitCount, barWidth, doubleMode)`：阅读单元数超过 100 时每段至少合并 2 个单元；同时按进度条可用宽度保证每段约 ≥7px（`maxSegs = floor(barWidth / 7)`，`block = max(2, ceil(unitCount / maxSegs))`），余数单元摊到前几段，不会出现只剩 1 个单元的尾段。实机以 100 / 150 / 200 / 250 页漫画测试：1423×867 窗口（进度条约 885px）单页模式分别 100 / 75 / 100 / 125 段（150 / 200 / 250 页均为 2 页一段，250 页双页 126 个跨页单元合并为 63 段）；缩到 1000×700（进度条约 460px）后 250 页单页为 62 段（4 页一段）、250 页双页为 63 段（每段 2 个跨页单元）。`ctest` 的 `progressUnitsAndGrouping` 覆盖 5 / 7 / 4 / 1 页分段及 100 / 101 / 150 / 200 / 250 在 885px、460px、1600px 宽度下的分组边界。
  - **卷轴模式右侧不再被裁切**：`paintComic` 卷轴分支绘制位图时源矩形改用 `pm.size()`（位图设备像素尺寸），不再用 `deviceIndependentSize()`（高 DPI 下只覆盖 1/DPR 宽度导致右侧被截）。实机 Pepper 第 2 集卷轴模式在 1423×867 窗口下整页白色边界完整显示。
  - **简介页卡片 / 封面视图超过 10 集默认折叠**：新增 `EpisodeFadeHost / EpisodeFadeOverlay` 与 `EpisodeExpandBtn`。卡片视图只创建前 10 张卡片并在底部 86px 渐隐、封面视图只创建前 10 张封面并在右侧 104px 渐隐，下方显示「展开全部（还有 N 集）」/「收起分集」按钮；选中集位于第 11 集以后时首次进入自动展开；紧凑视图不折叠；切换视图或重新加载书籍重置折叠状态。封面横排支持滚轮横向浏览与按住拖动（超过 5px 才判定为拖动，不误触选中）。
  - **无序分集按钮悬停竖线**：`有序分集 / 无序分集` 与 `紧凑 / 卡片 / 封面` 按钮 hover 时触发整张分集卡片 `update()` 并在 QSS 中关闭 `outline`，消除透明窗口下按钮单独重绘残留的 1px 竖线；无序分集保持按文件名自然排序、标题不显示序号、可上移 / 下移。
  - **附带修复**：封面视图点击「展开全部 / 收起分集」重建分集面板时，`BookDetailPage::eventFilter` 原先对封面卡片的所有事件（包括旧卡片销毁时的 `ChildRemoved / Destroy`）都调用 `m_episodePanel->findChild<QScrollArea*>()`，在已析构一半的对象树里递归查找导致栈溢出、进程无提示退出。现改为只处理 `Wheel / MouseButtonPress / MouseMove / MouseButtonRelease` 指针事件，并沿父链向上找 `EpisodeCoverScroll`，销毁事件直接跳过。实机 39 集《Pepper-and-Carrot》封面视图（无序分集）展开到 39 张、收起回 10 张、横向滚轮滚动均正常，重复切换进程稳定。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。实机核对：Pepper 第 2 集 7 页双页显示 4 段（当前第 4–5 页填前 3 段），卷轴整页完整；100 / 150 / 200 / 250 页分集进度条与页码信息、1000×700 窄窗口 250 页单页 / 双页自适应；Pepper 39 集卡片视图与封面视图折叠 / 渐隐 / 展开 / 收起及封面横向滚动正常，无序分集悬停 4 倍放大无竖线。测完已关闭应用并从备份还原开发书库、files / covers 与注册表。
- 简介页分集展示·第九轮（取消固定集数折叠 + 卡片两行可滚动渐隐 + 封面全量横滑 + 缩略图完整显示）：
  - **取消固定 10 集折叠**：删除 `kEpisodeCollapseLimit`、`addFoldToggleRow()` 与 `m_episodeExpanded / m_episodeCollapseDecided`；卡片 / 封面视图始终创建全部分集，不再出现底部「展开全部 / 收起分集」按钮。紧凑胶囊视图保持不变。
  - **卡片视图两行高度 + 第三行渐隐 + 内部滑动**：`BookDetailPage.cpp` 用 `QScrollArea#EpisodeCardScroll` 承载四列 `QGridLayout`，透明无边框、隐藏滚动条，视口高度固定为两行完整卡片 + 行距 + 第三行露出约 64px；底部 `EpisodeFadeOverlay(Bottom)` 在内部未滚到底时显示 86px 渐隐、滚到底自动隐藏。`eventFilter` 对卡片滚动区内滚轮优先滚内部，到尽头后把剩余滚动量交还外层 `BookDetailPage` 页面，实现连续滚动；选中集自动滚入视野。每个卡片固定高度（内容 `sizeHint` + 2px），避免 QSS 边框导致布局实际高度大于 `sizeHint` 时把操作行裁掉（4 集单行时不会被误判为有更多行而出现渐隐）。
  - **封面视图全量横排 + 右侧渐隐**：`EpisodeCoverScroll` 创建全部分集封面，横向滚轮 / 按住拖动浏览；右侧 104px 渐隐由 `horizontalScrollBar` 的 `valueChanged / rangeChanged` 控制，滚到最右自动隐藏；选中封面自动滚入视野；不再有任何展开按钮。
  - **缩略图完整显示**：`scheduleThumb` 后台使用 `doc.thumbnail(0, QSize(300, 360), nullptr, &err)` 按最大框等比缩小解码（避免一次列出全部分集缓存整张原图占内存）；`applyPixmapToLabel` 从 `KeepAspectRatioByExpanding + 居中裁切` 改为 `KeepAspectRatio` 等比完整居中显示。卡片 68×68 与封面 150×182 的缩略图框不变，横竖长条、跨页等任意比例页面都完整显示（两侧或上下留卡片底色，不再放大裁掉一部分）。
  - **验证**：`ctest` 4/4 全过（data / import / reading / cache）。实机核对：Pepper 39 集卡片视图显示两行完整卡片（01–08）+ 第三行 09–12 渐隐，卡片区内滚轮滚到 17–24 集仍保持渐隐，可继续滚到底；4 集长页数测试卡片视图一行四张完整显示、操作行不被裁切且无渐隐；Pepper 封面视图 39 张全部横排无展开按钮、右侧渐隐随横向滚动、选中第 20 集正常；长页数测试封面视图四张完整竖版封面无裁切。100 / 150 / 200 / 250 页测试漫画已通过「导入文件夹 → 分集导入」命名为「长页数测试」导入并保留在开发书库（4 集：Long_Test_100P / 150P / 200P / 250P，共 700 页）。
