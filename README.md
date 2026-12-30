# 墨卷 · 本地漫画阅读器（Qt 6 版）

当前进度：**第 2 步 · 无边框窗口 + 毛玻璃吸顶标题栏**（Qt 6.7.3 + CMake + C++17，Windows 10 实测）。

> 原先的 Qt 5.14 + qmake 工程已整体推翻，改用本机自带的 Qt 6.7.3（`E:\Programs\Qt\Qt6.7.3`）+ CMake + MinGW 11.2。

## 目录结构

```
MojuanReader/
├─ CMakeLists.txt              # CMake 工程：Qt6::Widgets + dwmapi
├─ README.md
├─ docs/                       # 运行截图
└─ src/
   ├─ main.cpp                 # 入口：QApplication + FramelessWindow
   └─ ui/
      ├─ FramelessWindow.h/.cpp  # 无边框主窗口：原生命中测试 + DWM 投影 + 毛玻璃刷新
      ├─ TitleBar.h/.cpp         # 吸顶标题栏：标题 + 三按钮 + 毛玻璃绘制
      └─ DemoContent.h/.cpp      # 演示用滚动占位（只为看毛玻璃吸顶，之后可删）
```

## 已经实现并验证的行为（本机 1920×1080 主屏、110 DPI、双屏）

- [x] 无系统标题栏 / 无边框，自定义标题栏（`墨卷` + 最小化 / 最大化(还原) / 关闭，Segoe MDL2 图标）
- [x] 标题栏空白处拖动移动；双击最大化 / 还原；右键出系统菜单（Windows 原生）
- [x] 最大化精确铺满工作区（0,0 → 1920×1033，不压任务栏）；还原回到原位置
- [x] 最大化后拖标题栏往下：系统原生还原 + 拖动
- [x] 四周 8 逻辑像素原生缩放（左右上下 + 四角，随 DPI 缩放）
- [x] 窗口带 DWM 系统投影；内容区铺满整个窗口、无漏边
- [x] 默认大小按主屏可用区 88% 计算并居中，适配本机 110 DPI（窗口逻辑 1280×793）
- [x] 关闭记住位置 / 大小 / 最大化状态，重启恢复（存 `QSettings`，自存 QRect）
- [x] `Win+↑/↓` 等系统快捷键可用
- [x] 毛玻璃吸顶标题栏：内容从标题栏下方滚过时被实时模糊，标题栏始终吸顶
- [x] 鼠标停在标题栏上滚滚轮也能滚动下方内容

## 毛玻璃吸顶的实现思路

不调用 Win10 的 undocumented Acrylic（`SetWindowCompositionAttribute`）：它要求窗口整体透明分层，
会丢掉 DWM 原生投影，而且 Win10 上还有拖动掉帧的已知问题。
这里直接用“**抓取标题栏下方那一条内容 → 缩小 → 盒式模糊 → 放大回去**”当标题栏底图：

1. `FramelessWindow::resizeEvent` 把滚动区铺满整个窗口（含标题栏下方），标题栏 `raise()` 浮在最上层；
2. 滚动条 `valueChanged` / 窗口尺寸变化时调用 `updateTitleBarBackdrop()`：
   `m_scroll->grab(标题栏所在的一条)` → `frostedFrom()`：缩小到约 1/8 → 两次 3×3 盒式模糊 → 平滑放大；
3. `TitleBar::paintEvent`：先画模糊底图，再盖一层 65% 不透明度的纸白蒙层，最后画底部 1px 细线。

## 参考的开源项目 / 资料

- QWindowKit（wangwenx190 FramelessHelper 思路的现代重构）：无边框窗口保留系统移动、缩放、菜单、Snap
  https://github.com/stdware/qwindowkit/
- FramelessHelper（Qt-Widgets 镜像）：WM_NCCALCSIZE / WM_NCHITTEST / WS_THICKFRAME 的原生命中测试方案
  https://github.com/Qt-Widgets/framelesshelper-framelesswindow
- AcrylicWindow：Qt 窗口毛玻璃（Win7 Aero / Win10 Acrylic / Win11 Mica）
  https://github.com/SunnyCapturer/AcrylicWindow
- walterlv：SetWindowCompositionAttribute 的 AccentState / GradientColor 实测（Win10 Acrylic 的坑）
  https://cloud.tencent.com/developer/article/2348928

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

## 下一步

1. 去掉 `DemoContent`，把真实三页（阅读 / 书架 / 设置）放进 `contentArea()`（注意内容容器顶部已天然在标题栏下面）
2. 数据层（SQLite：漫画 / 文件 / 标签 / 历史 / 合集 / 分类）
3. 导入页、阅读窗口、编辑页、快捷键
