# 墨卷 · 本地漫画阅读器（Qt 6 版）

> **开发说明：本项目为全 AI 开发**——从早期 HTML 原型、界面配色，到 Qt 6 无边框圆角窗口、毛玻璃吸顶、文档与测试，全部由 AI 生成与迭代，仅作个人学习参考。

当前进度：**第 5 步 · 主界面骨架**（Qt 6.7.3 + CMake + C++17，Windows 10 实测）。

> 原先的 Qt 5.14 + qmake 工程已整体推翻，改用本机自带的 Qt 6.7.3（`E:\Programs\Qt\Qt6.7.3`）+ CMake + MinGW 11.2。

## 目录结构

```
MojuanReader/
├─ CMakeLists.txt              # CMake 工程：只依赖 Qt6::Widgets
├─ README.md
├─ .gitignore                  # 忽略 build/、Qt Creator 临时文件等
├─ docs/                       # 运行截图（step2 直角版 / step3 圆角版 / step5 主界面骨架）
└─ src/
   ├─ main.cpp                 # 入口：QApplication + FramelessWindow
   └─ ui/
      ├─ Theme.h                 # 全局配色：纸白 / 墨色 / 赭石棕
      ├─ Glyphs.h                # Segoe MDL2 字体图标字符码 + 转 QIcon 小工具
      ├─ Motion.h                # 全局动效参数：时长 / 缓动 / 颜色插值（只用于按钮等局部微动效）
      ├─ CornerPath.h            # 四角可分别指定半径的圆角矩形路径（工具函数）
      ├─ FramelessWindow.h/.cpp  # 无边框圆角主窗口：原生命中 + 自绘卡片/阴影 + 双层毛玻璃刷新
      ├─ TitleBar.h/.cpp         # 吸顶标题栏：标题 + 三按钮（WinButton 带 hover/press 微动效）+ 毛玻璃绘制
      ├─ CoverPlaceholder.h/.cpp # 占位封面：浅色纸白淡出 + 居中宋体大字
      ├─ SideBar.h/.cpp          # 左侧导航窄栏（76px）：溢出菜单 / 阅读 / 书架 / 设置
      ├─ TopBar.h/.cpp           # 顶部工具栏（46px）：常用工具 + 右侧可展开搜索框 + 毛玻璃
      ├─ AppShell.h/.cpp         # 主界面外壳：导航 + 工具栏 + 页面栈 + 溢出菜单 + 全局 QSS
      └─ pages/
         ├─ ReadingPage.h/.cpp   # 阅读页（启动页）占位骨架
         ├─ ShelfPage.h/.cpp     # 书架页占位骨架（15 张占位书卡）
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

Qt Creator 也可以直接打开 `CMakeLists.txt`，选择 Qt 6.7.3 MinGW 64-bit 套件。

## Git

仓库已初始化，分支 `main`，提交历史：

- `8e60d90` 初始提交：Qt6 无边框窗口 + 毛玻璃吸顶标题栏（直角版基线）
- `f4c4110` 圆角窗口（分层透明 + 自绘圆角卡片与阴影）
- `0541304` README 注明全 AI 开发
- `4c5a512` 修复最大化拖标题栏还原时鼠标上跳
- `304722a` README 记录「动画过渡生硬」
- `d62a352` 第 4 步动效基础（整窗动画版）
- `9dc4369` 第 4 步改为不卡优先（去掉整窗逐帧动画，仅保留按钮局部微动效，阴影低分辨率优化）
- 最新提交：第 5 步主界面骨架（左边栏 + 顶部工具栏 + 三页占位 + 双层毛玻璃）

`build/` 已在 `.gitignore` 里忽略，只跟踪源码、README、docs 截图与 `.gitignore`。

```powershell
git -C F:\my\MojuanReader log --oneline      # 看提交历史
git -C F:\my\MojuanReader status             # 看工作区状态
git -C F:\my\MojuanReader diff               # 看未提交改动
```

## 已知问题（待处理）

- 暂无。（第 5 步里的工具按钮、搜索、溢出菜单条目、待读 / 历史 / 统计、书架卡片、设置项都是占位，数据与真实功能从第 6 步起逐步接入。）

## 下一步（一步一审批）

> 阅读对象同时支持**漫画**和**小说**：第 5 步骨架已给小说留出位置（筛选胶囊、占位书卡 / 简介卡、设置里的阅读与导入项）；第 6 步数据层预留 `comic / novel` 类型与小说章节、阅读进度字段；**漫画源 / 小说源设置与多平台接入放在最后做**。

1. ~~第 5 步 · 主界面骨架~~（已完成：左边栏 / 顶部工具栏 / 三页切换 / 双层毛玻璃 / 小说位置预留）
2. 第 6 步 · 数据层：SQLite 建表（漫画 / 文件 / 标签 / 阅读历史 / 合集 / 分类，预留 `type=comic/novel` 与小说章节、阅读进度字段）+ DAO
3. 第 7 步 · 导入链路：文件夹 + ZIP/CBZ、解析、封面提取、MD5 去重、后台队列进度、坏文件隔离；同时预留小说文本（TXT/EPUB 等）导入入口
4. 第 8 步 · 书架页：网格 / 列表切换、封面卡片、排序、搜索 / 筛选、右键菜单、点击进简介（接真实数据）
5. 第 9 步 · 简介页 + 标签 / 收藏基础
6. 第 10 步 · 阅读页（启动页：待读清单 / 阅读历史 / 阅读统计，接真实数据）
7. 第 11 步 · 独立阅读窗口：漫画（单页 / 双页 / 卷轴、翻页、缩放、进度）与小说（章节、字号 / 行距 / 主题、翻页、进度、快捷键）共用窗口与进度体系
8. 第 12 步 · 设置页（先常用项，隐私 / 高级项后补）
9. 第 13 步 · 内容源设置：漫画源 / 小说源管理、启用与排序；之后再做多平台接入（放在最后）
