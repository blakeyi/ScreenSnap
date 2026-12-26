# ScreenSnap 开发设计文档

## 1. 项目定位

ScreenSnap 是一个 **Windows 原生轻量离线截图工具**，设计目标：

- **体积/形态对标 FastStone Capture**：单个 exe，约 1~3 MB，免安装、免 .NET 运行时、开箱即用。
- **任务流借鉴 ShareX**：采用「捕获 → 捕获后任务（After Capture Tasks）」的位标志流水线，而不是 FastStone 那种固定的菜单动作。
- **完全离线**：无任何上传、联网、URL 缩短、云存储功能。
- **双语**：简体中文 / 英文，可切换。

一句话概括：FastStone 的轻量原生形态 + ShareX 的任务流模型，去掉两者的重依赖与联网部分。

### 明确不做（Non-Goals）

- 任何上传/联网/分享（ShareX 的 `AfterUploadTasks` 整块砍掉）
- OCR（PaddleOCR / ONNX Runtime，体积大头）
- 录屏 / 音频 / 摄像头
- Avalonia / SkiaSharp / .NET 运行时
- 浏览器扩展、Steam、Microsoft Store、自动更新
- 多语言（仅中英文），复杂滤镜/特效

---

## 2. 技术选型

| 项 | 选择 | 理由 |
|---|---|---|
| 语言 | C++17 | 原生编译，无运行时 |
| UI | Win32 API + Common Controls v6 | 系统自带，零依赖 |
| 图形 | GDI + GDI+（`gdiplus.dll`） | 系统自带；截图用 GDI `BitBlt`，标注/编码用 GDI+ |
| 编译器 | MinGW-w64（g++，win32-threads，SEH） | 本机可装，免费；同时保留 CMake 以兼容 MSVC |
| 配置 | Windows INI API（`GetPrivateProfileString` 等） | 零第三方库，最小体积 |
| 图标资源 | 复用 `E:\code\c#\ShareX` 的 `.ico` / `.svg` | 用户指定，见第 6 节 |
| 打包 | 单 exe；可选 Inno Setup 生成安装器 | 默认免安装 |

**链接库**（全部 Windows 系统库）：`gdiplus`、`gdi32`、`user32`、`comctl32`、`shell32`、`ole32`、`oleaut32`、`comdlg32`、`advapi32`。

**Manifest 要求**：声明 Per-Monitor DPI Awareness V2、Common Controls v6（启用现代主题样式）、`asInvoker` 执行级别。

### 体积预算

| 组成 | 预估 |
|---|---|
| 主 exe（C++ 静态链接 CRT，GDI+ 系统库） | 1~2 MB |
| 图标资源（嵌入 exe 资源段） | ~0.3 MB |
| 配置文件（运行时生成，INI） | < 10 KB |
| **合计** | **约 1~3 MB 单文件** |

---

## 3. 功能范围（首版：完整离线任务流骨架）

### 3.1 捕获方式（CaptureType）

借鉴 ShareX `Enums.cs` 的 `CaptureType`，首版实现：

| 捕获类型 | 说明 | 优先级 |
|---|---|---|
| `Region` | 矩形区域选择（半透明遮罩 + 鼠标拖拽 + 尺寸提示） | P0 |
| `Fullscreen` | 整个虚拟桌面 | P0 |
| `ActiveWindow` | 当前活动窗口（含阴影/边框可选） | P0 |
| `Monitor` | 指定显示器 | P0 |
| `LastRegion` | 复用上次矩形区域 | P1 |
| `Window` | 点击选择窗口 | P1 |
| `ScrollingCapture` | 滚动长截图 | P2（暂缓） |

关键技术点：多显示器虚拟坐标（`GetSystemMetrics(SM_XVIRTUALSCREEN)` 等）、Per-Monitor DPI、`EnumDisplayMonitors`、窗口裁剪 `PrintWindow` / `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`。

### 3.2 捕获后任务流（AfterCaptureTasks）

核心设计：一个 `[Flags]` 位掩码，捕获完成后**按固定顺序**依次执行已启用的任务。对应 ShareX `Enums.cs` 的 `AfterCaptureTasks` 离线子集：

```
None                     = 0
AnnotateImage            = 1 << 0   // 打开标注编辑器（可设为总是/从不/询问）
CopyImageToClipboard     = 1 << 1   // 复制图像到剪贴板（CF_DIB）
SaveImageToFile          = 1 << 2   // 按文件名模板自动保存到目录
SaveImageToFileWithDialog= 1 << 3   // 弹出另存为对话框
CopyFilePathToClipboard  = 1 << 4   // 复制保存后的文件路径
ShowInExplorer           = 1 << 5   // 在资源管理器中定位/打开
PinToScreen              = 1 << 6   // 置顶贴屏
SendImageToPrinter       = 1 << 7   // 打印
```

默认任务流（对齐 ShareX `TaskSettings.cs` 默认值）：`CopyImageToClipboard | SaveImageToFile`（可选 `AnnotateImage`）。

执行顺序遵循 ShareX 语义：标注 → 剪贴板 → 保存 → 复制路径 → 资源管理器显示 → 贴屏/打印。任务之间传递的是同一份 `HBITMAP` / GDI+ `Bitmap` 与最终文件路径。

### 3.3 标注编辑器

对标 ShareX 内置 GDI 标注编辑器（Lite 版沿用的 legacy editor）的核心工具集：

- 形状：矩形、椭圆、直线、箭头
- 绘制：画笔（自由曲线）、高亮、马赛克/模糊
- 文字：单行文字标注
- 操作：撤销 / 重做、选中移动/删除、清空
- 输出：应用标注后回到任务流继续后续任务
- 快捷键：Ctrl+Z / Ctrl+Y、Esc 取消、Enter 完成

### 3.4 全局热键

`RegisterHotKey` 注册全局热键，映射 ShareX `HotkeyType` 的离线的子集：

| HotkeyType | 默认键 | 动作 |
|---|---|---|
| `CaptureRegion` | `PrintScreen` | 区域截图 |
| `CaptureFullscreen` | `Ctrl+PrintScreen` | 全屏截图 |
| `CaptureActiveWindow` | `Alt+PrintScreen` | 活动窗口截图 |
| `CaptureLastRegion` | `Shift+PrintScreen` | 上次区域截图 |
| `OpenMainForm` | 自定义 | 呼出主窗口 |

热键可配置，冲突时提示。

### 3.5 托盘与主窗口

- 托盘图标（`Shell_NotifyIcon`）：左键呼出主菜单，右键菜单含截图方式、任务流设置、历史、语言、退出。
- 主窗口：轻量单窗口，左侧动作列表 + 右侧任务流开关（对照 ShareX 主窗体风格，但更精简），不常驻占屏。
- 单实例：`CreateMutex` 保证单实例，重复启动激活已有窗口。

### 3.6 历史记录

- 每次保存到文件的截图追加一条记录到 `history.ini`（时间、路径、尺寸、格式）。
- 历史窗口列出记录，支持打开、在资源管理器显示、删除条目；缩略图按需加载。
- 可选：定期清理 / 最大条数限制。

### 3.7 本地化

- 中英文字符串表（`wchar_t` 资源或内嵌表），通过 `LoadString` / 自定义表按语言 ID 加载。
- 设置中切换语言并即时刷新已打开窗口；选择持久化到 INI。
- 默认自动：跟随系统 UI 语言（`GetUserDefaultUILanguage`），非中英文回退英文。

---

## 4. 架构设计

```
ScreenSnap/
├── main.cpp              // 入口、单实例、消息循环、初始化/清理
├── app.h / app.cpp       // 全局状态、配置持有、任务流调度入口
├── config.h / config.cpp // INI 读写、任务流位掩码、热键、路径模板序列化
├── i18n.h / i18n.cpp     // 中英文字符串表、语言切换
├── capture.h / capture.cpp
│                         // 屏幕/窗口/区域捕获，DPI 与多显示器处理
├── region_overlay.h/.cpp // 矩形选择透明遮罩窗口
├── editor.h / editor.cpp // 标注编辑器窗口与 GDI+ 绘制、撤销栈
├── tasks.h / tasks.cpp   // AfterCaptureTasks 流水线执行器
│                         // 剪贴板/保存/路径/资源管理器/贴屏/打印
├── hotkeys.h/.cpp        // RegisterHotKey 管理与分发
├── tray.h/.cpp           // 托盘图标与菜单
├── main_window.h/.cpp    // 主窗口（任务流配置界面）
├── history.h/.cpp        // 历史记录读写与列表窗口
├── util.h/.cpp           // 文件路径模板展开、GDI+ 编码、剪贴板 helper、DPI helper
├── resource.h / resources.rc / .ico  // 图标等资源
└── Makefile / CMakeLists.txt
```

### 核心数据流

```
[全局热键 / 托盘 / 主窗口]
        │  CaptureType + 当前配置
        ▼
[捕获引擎] ──► HBITMAP (GDI+ Bitmap)
        │
        ▼
[任务流执行器 tasks_run(bitmap, config.after_capture_tasks)]
        ├─ if AnnotateImage      ──► [标注编辑器] ──► 更新 bitmap
        ├─ if CopyImageToClipboard ──► 写 CF_DIB
        ├─ if SaveImageToFile    ──► 展开路径模板 ──► GDI+ 编码 PNG/JPG ──► 写文件 ──► 记入历史
        ├─ if SaveImageToFileWithDialog ──► GetSaveFileName
        ├─ if CopyFilePathToClipboard ──► 写 CF_UNICODETEXT
        ├─ if ShowInExplorer     ──► ShellExecute / SHOpenFolderAndSelectItems
        ├─ if PinToScreen        ──► 置顶无边框窗
        └─ if SendImageToPrinter ──► PrintDlg / GDI+ 打印
```

### 配置文件（config.ini）

```ini
[General]
Language=auto                ; auto | zh-CN | en-US
SaveFolder=%USERPROFILE%\Pictures\ScreenSnap
FileNameFormat=Screenshot-%y%mo%d-%h%mi%s
ImageFormat=png              ; png | jpg | bmp
PlaySound=0

[AfterCaptureTasks]
AnnotateImage=0
CopyImageToClipboard=1
SaveImageToFile=1
SaveImageToFileWithDialog=0
CopyFilePathToClipboard=0
ShowInExplorer=0
PinToScreen=0
SendImageToPrinter=0

[Hotkeys]
CaptureRegion=PrintScreen
CaptureFullscreen=Ctrl+PrintScreen
CaptureActiveWindow=Alt+PrintScreen
CaptureLastRegion=Shift+PrintScreen

[History]
MaxEntries=200
```

路径/文件名模板变量（借鉴 ShareX）：`%y` `%mo` `%d` `%h` `%mi` `%s` `%USERPROFILE%` 等。

---

## 5. 图标与资源复用

用户指定直接复用 `E:\code\c#\ShareX` 的图标资源。可用清单：

### 主图标（.ico，直接用）

| 文件 | 用途 |
|---|---|
| `ShareX/ShareX_Icon.ico`（41 KB） | 应用/主窗口图标（可改名 `ScreenSnap.ico`，可选重配色以去品牌化） |
| `ShareX.HelpersLib/Resources/ShareX_Icon_White.ico`（31 KB） | 浅色/托盘变体 |
| `ShareX/ShareX_File_Icon.ico`（32 KB） | 截图文件关联图标 |

### 菜单/工具图标（SVG，需转为 16/20/24 px 的 PNG 或 ICO 后嵌入资源）

从 `ShareX.Icons/Legacy/`（383 个）挑选截图工具相关图标：

- 捕获：`app.region.svg`、`app.fullscreen.svg`、`app.window.svg`、`app.last-region.svg`、`app.scrolling-capture.svg`
- 任务：`app.clipboard-image.svg`、`app.save.svg`、`app.save-as.svg`、`app.image-editor.svg`、`app.pin.svg`、`app.printer.svg`、`app.copy.svg`、`app.folder-open.svg`
- 界面：`app.history.svg`、`app.settings.svg`、`app.exit.svg`、`app.language.svg`、`app.after-capture-tasks.svg`
- 标注工具：`image-editor.*.svg`（矩形、椭圆、箭头、画笔、文字、高亮、模糊等）
- 语言旗帜：`ShareX/Resources/Flags/` 下的 `cn.svg`、`tw.svg`、`us.svg`

SVG → PNG/ICO 转换可用 Inkscape / rsvg-convert / ImageMagick（开发期工具，不进入成品）。最终图标编译进 `.rc` 资源段，运行时零外部文件依赖。

### 许可证注意（重要）

ShareX 全项目（含 `ShareX.Icons` 下所有 SVG/ICO）为 **GPLv3**（见 `E:\code\c#\ShareX\LICENSE.txt` 及各 `.cs` 头部 GPL v3 声明）。复用这些图标意味着：

- ScreenSnap 作为衍生作品，若分发则应以 **GPLv3** 发布并保留原版权/许可声明；或
- 仅内部自用不分发；或
- 改用自绘图标以规避 GPL 传染。

建议：ScreenSnap 采用 GPLv3 开源，并在 `res/` 下附图标来源与许可说明。若日后要闭源/商业分发，则需替换为自绘图标。

---

## 6. 目录结构（仓库）

```
E:\code\c#\ScreenSnap\
├── DESIGN.md             // 本文档
├── README.md             // 简介、编译、使用
├── LICENSE.txt           // GPLv3（复用 ShareX 图标）
├── src/                  // 第 4 节所列 .cpp/.h
├── res/                  // .ico、转换后的图标 PNG、resources.rc
│   └── ATTRIBUTION.md    // 图标来源与许可
├── Makefile              // MinGW-w64 构建
├── CMakeLists.txt        // 可选，兼容 MSVC
└── build.bat             // 一键编译脚本
```

---

## 7. 构建与打包

### 工具链准备

```powershell
winget install MSYS2.MSYS2
# 在 MSYS2 UCRT64 中安装 mingw-w64-ucrt-x86_64-gcc
pacman -S mingw-w64-ucrt-x86_64-gcc
```

### 编译

```powershell
cd E:\code\c#\ScreenSnap
mingw32-make          # 或 build.bat
```

产出 `ScreenSnap.exe`（单文件，约 1~3 MB）。

### 安装版（可选）

沿用本机已装的 Inno Setup 6.7.3，写一份精简 `.iss` 把单个 exe + 图标 + LICENSE 打包，可控制在 1~2 MB。

---

## 8. 分阶段实施计划

| 阶段 | 内容 | 产出 |
|---|---|---|
| P0 骨架 | Win32 窗口框架、单实例、DPI/Manifest、全局热键、托盘、INI 配置、中英文 i18n、资源编译 | 可启动、可切语言、可设热键的空壳 |
| P1 捕获 + 任务流 | 区域/全屏/活动窗口/显示器捕获、任务流执行器（剪贴板 + 保存 + 路径）、历史记录 | 能截图并按任务流保存的最小可用版 |
| P2 标注编辑器 | GDI+ 绘制工具、撤销重做、接入 `AnnotateImage` 任务 | 完整标注能力 |
| P3 剩余任务 | 另存为对话框、资源管理器定位、贴屏、打印、上次区域、点击选窗 | 完整离线任务流骨架 |
| P4 打磨 | 图标接入、设置界面完善、DPI/多显示器边界、安装器、测试 | 发布版 |

---

## 9. 风险与注意

1. **DPI 与多显示器**：高分屏 + 混合缩放是最易出 bug 的地方，全程使用物理像素坐标并开启 Per-Monitor V2。
2. **标注编辑器工作量最大**：GDI+ 手写绘图/撤销栈/命中测试是主要投入，建议 P2 单独迭代。
3. **GDI+ 初始化**：`GdiplusStartup` 在入口调用一次，退出时 `GdiplusShutdown`。
4. **剪贴板图像格式**：写 `CF_DIB`（兼容性最好），保存时全局内存 `GlobalAlloc/GLOBALMOVE` 正确释放。
5. **GPLv3 合规**：复用 ShareX 图标须遵守 GPLv3，见第 5 节。
6. **图标转换**：SVG 需开发期转位图；若暂时没有转换工具，P0/P1 可先用 `.ico` 直接作为主图标与托盘图标，菜单图标延后。
