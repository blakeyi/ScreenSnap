# ScreenSnap 开发设计文档

## 1. 项目定位

ScreenSnap 是一个 **Windows 原生轻量离线截图工具**，设计目标：

- **体积/形态对标 FastStone Capture**：单个 exe，约 1~3 MB，免安装、免 .NET 运行时、开箱即用。
- **任务流借鉴 ShareX**：采用「捕获 → 捕获后任务（After Capture Tasks）」的位标志流水线，而不是 FastStone 那种固定的菜单动作。
- **完全离线**：无任何上传、联网、URL 缩短、云存储功能。
- **双语**：简体中文 / 英文，可切换。

一句话概括：FastStone 的轻量原生形态 + ShareX 的任务流模型，去掉两者的重依赖与联网部分。

### 屏幕录制

[GIF 与 MP4 录制开发设计](RECORDING_DESIGN.md) 说明了采集、编码、保存与验证流程。R1 支持单屏区域 GIF 和无声 MP4，两种格式都可在录制前选择是否录入鼠标指针，默认开启。R2 的点击特效、跨屏和窗口录制，以及 R3 的可选音频仍在规划中。

### 明确不做（Non-Goals）

- 任何上传/联网/分享（ShareX 的 `AfterUploadTasks` 整块砍掉）
- OCR（PaddleOCR / ONNX Runtime，体积大头）
- 摄像头采集、直播和视频剪辑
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
| 图标资源 | 原创 SVG、多尺寸 ICO、工具 PNG | 编译期嵌入，见第 5 节 |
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
| `ActiveWindow` | 当前活动窗口（可选包含标题栏和边框，或仅客户区） | P0 |
| `Monitor` | 指定显示器 | P0 |
| `LastRegion` | 复用上次矩形区域 | P1 |
| `Window` | 点击选择窗口 | P1 |
| `ScrollingCapture` | 滚动长截图 | P2（暂缓） |

关键技术点：多显示器虚拟坐标（`GetSystemMetrics(SM_XVIRTUALSCREEN)` 等）、Per-Monitor DPI、`EnumDisplayMonitors`、窗口裁剪 `PrintWindow` / `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`。

### 3.2 捕获后任务流（AfterCaptureTasks）

每条快捷键规则独立持有一个 `[Flags]` 位掩码，捕获完成后**按固定顺序**依次执行已启用的任务。对应 ShareX `Enums.cs` 的 `AfterCaptureTasks` 离线子集：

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

新增规则默认仅复制图像。绘图标注可作为独立输出，也可与其他输出组合。独立绘图跳过标注询问，按 Enter 复制并关闭，按 Esc 取消。组合输出可在标注前询问，完成后处理标注图，取消或关闭编辑器时终止整个任务。仅在用户选择“使用原图”或在标注前明确跳过时处理原图。复制图片与复制路径互斥，复制路径和资源管理器定位要求开启自动保存或另存为。关闭所有文件输出会同时清除这两项。

执行顺序遵循 ShareX 语义：标注 → 剪贴板 → 保存 → 复制路径 → 资源管理器显示 → 贴屏/打印。任务之间传递的是同一份 `HBITMAP` / GDI+ `Bitmap` 与最终文件路径。

### 3.3 标注编辑器

上排按选择、形状、绘制和编辑操作分组，右侧为取消与完成按钮，组合输出另有“使用原图”。窗口较窄时隐藏工具名称，鼠标悬停显示名称。下排可直接点选颜色和线宽，选中已有标注时同步显示其颜色与粗细。

对标 ShareX 内置 GDI 标注编辑器（Lite 版沿用的 legacy editor）的核心工具集：

- 形状：矩形、椭圆、直线、箭头
- 绘制：画笔（自由曲线）、高亮、马赛克/模糊
- 文字：单行文字标注
- 操作：撤销 / 重做、选中移动/删除、清空
- 输出：应用标注后回到任务流继续后续任务
- 快捷键：Ctrl+Z / Ctrl+Y、Ctrl+C 复制当前绘图并继续编辑、Esc 取消、Enter 完成

编辑器按窗口尺寸缓存缩放后的底图、已完成标注和拖动预览。画笔移动时刷新新增线段附近的区域，拖动图形时刷新新旧边界覆盖的区域。移动已有标注时按原有层次绘制，导出和复制仍使用原始分辨率。图片以外的空白区和工具栏使用箭头光标。

在 PowerShell 中设置 `$env:SCREENSNAP_BENCH_EDITOR='1'` 后执行 `.\build.bat test` 可测量绘图更新耗时。测试使用 3840×2160 合成底图和 1600×960 窗口，预置 40 个矩形后依次模拟画笔、矩形、移动和马赛克操作，每项 120 次。计时包括鼠标消息和同步重绘，不含初次打开、最终导出和屏幕刷新等待。

### 3.4 快捷键规则

每条 `Shortcut` 包含按键、启用状态、截图方式、输出位掩码、标注询问、显示器标识与序号、窗口边框、文件目录、模板和格式。按键是入口，相同截图方式可配置多条规则。初始提供以下示例。

| 快捷键 | 截图方式 | 输出 |
|---|---|---|
| `PrintScreen` | 矩形区域 | 剪贴板 |
| `Ctrl+PrintScreen` | 矩形区域 | 剪贴板和文件 |
| `Shift+PrintScreen` | 矩形区域 | 标注后复制 |
| `Alt+PrintScreen` | 活动窗口 | 剪贴板 |
| `Ctrl+Alt+T` | 矩形区域 | 置顶贴图 |
| `Ctrl+Alt+F` | 全屏 | 剪贴板 |
| `Ctrl+Alt+G` | 区域录制 | 循环 GIF |
| `Ctrl+Alt+R` | 区域录制 | 无声 MP4 |

主列表将两个固定录制入口放在截图规则之后。新增和删除截图规则只改变显示位置，录制动作使用独立的热键 ID 与配置字段。选择任一录制入口可编辑启动键和共用的暂停、停止键。常规设置可载入默认方案，保存前允许撤销。

启用的规则用 `RegisterHotKey` 注册。打开主窗口的热键单独保存在常规设置中，默认为 `Ctrl+Alt+S`。保存前检查重复组合键，保存后释放旧的注册并按新规则重新注册。无法注册的按键标出冲突，仍能通过菜单执行。

### 3.5 托盘与主窗口

- 托盘启用 `NIF_SHOWTIP`，悬停显示本地化应用名称。左键呼出主窗口，右键列出已启用的快捷键规则、语言、历史、主窗口和退出。
- 主窗口左侧显示快捷键列表及输出摘要，右侧编辑当前规则。草稿与生效配置分离，切换条目时保留编辑，保存统一生效，撤销更改恢复上次保存的内容。双击列表或点“立即截图”可执行当前草稿。
- 常规设置提供界面语言、打开主窗口的快捷键、启动时隐藏和通知开关。切换语言立即生效。
- 单实例：`CreateMutex` 保证单实例，重复启动激活已有窗口。

### 3.6 历史记录

- 截图与录制共享 `history.ini` 的时间、路径、尺寸、格式五个字段。一次读取和解析文件，按修改时间与大小复用缓存。写入时先写独立临时文件，再替换旧文件。失败时保留原列表，单独报告历史写入错误。
- 历史窗口使用虚拟列表。GIF 显示首帧，MP4 显示播放图标，双击由系统打开。
- 历史窗口列出记录，支持打开、在资源管理器显示、删除条目；缩略图按需加载。
- 可选：定期清理 / 最大条数限制。

### 3.7 本地化

- 中英文字符串表（`wchar_t` 资源或内嵌表），通过 `LoadString` / 自定义表按语言 ID 加载。
- 设置中切换语言并即时刷新已打开窗口；选择持久化到 INI。
- 默认自动：跟随系统 UI 语言（`GetUserDefaultUILanguage`），非中英文回退英文。

---

## 4. 架构设计

| 模块 | 主要职责 |
|---|---|
| [程序入口](../src/main.cpp) 与 [应用状态](../src/app.cpp) | 单实例、消息循环、任务调度与退出 |
| [配置](../src/config.cpp)、[历史](../src/history.cpp)、[语言](../src/i18n.cpp) | 持久化、历史缓存、中英文文案 |
| [截图](../src/capture/) | 屏幕与窗口捕获、矩形选区、输出任务和贴图 |
| [编辑器](../src/editor/) | 绘图、撤销和重做、工具栏和色板 |
| [录制](../src/recording/) | 控制条、会话和计时、采集、编码及文件提交 |
| [界面](../src/ui/) | 快捷键注册、主窗口、规则绘制、历史窗口和托盘 |
| [通用工具](../src/util.cpp) | 路径模板、图像编码、剪贴板和 DPI 工具 |

### 核心数据流

```
[全局热键 / 托盘 / 主窗口]
        │  当前 Shortcut 的独立副本
        ▼
[捕获引擎] ──► HBITMAP (GDI+ Bitmap)
        │
        ▼
[任务流执行器 run_after_capture(bitmap, owner, shortcut)]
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

新配置以 UTF-16 保存，使用临时文件整体替换。未设置 `[Shortcuts] Count` 时使用默认规则，`Count=0` 表示主动清空列表。旧版固定快捷键和全局任务配置不迁移。

```ini
[General]
Language=auto
OpenMainWindow=Ctrl+Alt+S
ShowBalloon=1
StartHidden=0

[History]
MaxEntries=200

[Shortcuts]
Count=2

[Shortcut1]
Key=PrintScreen
Enabled=1
Capture=Region
Tasks=2

[Shortcut2]
Key=Ctrl+PrintScreen
Enabled=1
Capture=Region
Tasks=6
SaveFolder=%USERPROFILE%\Pictures\ScreenSnap
FileNameFormat=Screenshot-%y%mo%d-%h%mi%s
ImageFormat=png
AskBeforeAnnotate=0
IncludeFrame=1
Monitor=0
```

`Tasks` 对应 3.2 节的位掩码。启用标注位后，`AskBeforeAnnotate=1` 表示先询问。`IncludeFrame=0` 用于只截取客户区，`Monitor` 为从零开始的显示器序号，仅用于展示。指定显示器截图按 `MonitorId` 匹配设备接口路径，找不到唯一设备时要求重选。首次框选后，将虚拟桌面物理坐标 `x,y,width,height` 保存到共享的 `[Capture] LastRegion`。

路径/文件名模板变量（借鉴 ShareX）：`%y` `%mo` `%d` `%h` `%mi` `%s` `%USERPROFILE%` 等。

---

## 5. 应用图标

ScreenSnap 使用「闪电取景」图标，深色圆角底上有白色取景框和荧光黄绿色闪电。`res/ScreenSnap.svg` 为主图，`res/ScreenSnap-small.svg` 用于 16、20、24 像素，采用纯色和加粗的取景框，便于在托盘中识别。

`res/resources.rc` 将多尺寸 `res/ScreenSnap.ico` 作为 `IDI_APPICON` 嵌入程序。主窗口、历史窗口、编辑器和托盘共用该资源，安装程序使用同一份 ICO。图标导出步骤见 [资源说明](../res/ATTRIBUTION.md)。

---

## 6. 目录结构

参见 [README 目录索引](../README.md#仓库目录)。Windows 清单与资源脚本位于 `res/`，控件 ID 在 [resource.h](../src/resource.h) 中声明。应用代码以 `src/` 为公共头文件搜索目录，跨模块引用使用模块路径。

## 7. 构建与打包

[构建与测试](../README.md#构建与测试)列出了 MinGW 和 CMake 命令。若不希望修改全局 PATH，可在本地 `build/mingw-bin.txt` 第一行填写工具链的 bin 目录。显式指定的 `MINGW_BIN` 优先。

[Makefile](../Makefile) 将中间文件放在 `build/obj/`，保留带符号的 `build/ScreenSnap.exe`。发布时通过 objcopy 精简副本。[安装脚本](../packaging/ScreenSnap.iss) 直接使用 `dist/ScreenSnap.exe`，并包含许可证和图标来源说明。卸载保留用户配置、历史与截图。

## 8. 分阶段实施计划

| 阶段 | 内容 | 产出 |
|---|---|---|
| P0 骨架 | Win32 窗口框架、单实例、DPI/Manifest、全局热键、托盘、INI 配置、中英文 i18n、资源编译 | 可启动、可切语言、可设热键的空壳 |
| P1 捕获 + 任务流 | 区域/全屏/活动窗口/显示器捕获、任务流执行器（剪贴板 + 保存 + 路径）、历史记录 | 能截图并按任务流保存的最小可用版 |
| P2 标注编辑器 | GDI+ 绘制工具、撤销重做、接入 `AnnotateImage` 任务 | 完整标注能力 |
| P3 剩余任务 | 另存为对话框、资源管理器定位、贴屏、打印、上次区域、点击选窗 | 完整离线任务流骨架 |
| P4 打磨 | 图标接入、设置界面完善、DPI/多显示器边界、安装器、测试 | 发布版 |

---

### 8.1 当前实现与验证范围

- P0–P3 已有实现。捕获流程支持六种入口和八个捕获后任务。标注支持反向拖绘，最近 50 次编辑可撤销、重做，包括移动、改色、改粗细、删除和清空。
- P4 已接入主窗口与托盘菜单图标，增加标注询问、窗口边框和启动选项。应用图标和工具 PNG 均为项目自绘资源，来源见 `res/ATTRIBUTION.md`。
- `build.bat test` 在独立桌面创建窗口，使用临时 INI 和合成位图。覆盖中英文主窗口在 96 和 144 DPI 消息下的布局、热键输入、复制与停用规则、冲突校验、独立输出与配置回读、剪贴板 DIB 方向和行对齐、三种图片编码、同名避让、历史刷新与上限、编辑器操作、负坐标裁剪、取消和贴屏。绘图复制测试使用独立窗口站的剪贴板，不写入用户剪贴板。
- 实机验收仍需检查不同缩放比例的多显示器之间拖动窗口与跨屏框选、真实前台窗口截图、系统热键冲突、另存为与打印对话框、安装和卸载。滚动长截图继续暂缓。

## 9. 风险与注意

1. **DPI 与多显示器**：高分屏 + 混合缩放是最易出 bug 的地方，全程使用物理像素坐标并开启 Per-Monitor V2。
2. **标注编辑器工作量最大**：GDI+ 手写绘图/撤销栈/命中测试是主要投入，建议 P2 单独迭代。
3. **GDI+ 初始化**：`GdiplusStartup` 在入口调用一次，退出时 `GdiplusShutdown`。
4. **剪贴板图像格式**：写 `CF_DIB`（兼容性最好），保存时全局内存 `GlobalAlloc/GLOBALMOVE` 正确释放。
5. **图标维护**：修改 SVG 后重新导出 ICO 和预览图，检查浅色和深色任务栏上的小尺寸辨识度。
