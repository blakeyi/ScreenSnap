# ScreenSnap

ScreenSnap 是一款 **Windows 原生 C++ (Win32 + GDI+)** 编写的轻量、纯离线截图工具：单文件免安装、不依赖 .NET 运行时，形态对标 FastStone Capture，捕获后处理采用 ShareX 风格的 `AfterCaptureTasks` 流水线模型。

## 功能特性

- **捕获方式**：矩形区域（半透明冻结遮罩 + 尺寸/坐标提示）、全屏（整个虚拟桌面）、活动窗口、指定显示器、上次区域、点击选择窗口。
- **捕获后任务（按固定顺序执行）**：
  1. 打开标注编辑器
  2. 复制图像到剪贴板（`CF_DIB`）
  3. 按模板自动保存到文件
  4. 另存为（系统对话框）
  5. 复制保存后的文件路径
  6. 在资源管理器中定位文件
  7. 置顶贴屏（左键拖动、滚轮缩放、双击或右键关闭）
  8. 发送到打印机打印（系统打印对话框）
  - 默认开启：`复制图像到剪贴板 | 自动保存到文件`（与 ShareX 默认一致）。
- **标注编辑器**：选择移动/Delete 删除、矩形、椭圆、直线、箭头、画笔、高亮、马赛克、文字、8 色调色板、7 档粗细、`Ctrl+Z` 撤销 / `Ctrl+Y` 重做、清空；`Enter` 完成并继续任务流，`Esc` 取消标注并保留原图继续后续任务（不丢失截图）。
- **全局热键**（可在主窗口用系统热键控件修改并保存，冲突时提示）：
  - 区域截图：`PrintScreen`
  - 全屏截图：`Ctrl+PrintScreen`
  - 活动窗口截图：`Alt+PrintScreen`
  - 上次区域截图：`Shift+PrintScreen`
  - 打开主窗口：`Ctrl+Shift+S`
- **主窗口 + 托盘**：托盘左键呼出主窗口、右键弹出功能菜单（捕获方式、任务开关、语言切换、历史、退出）；单实例互斥保护。
- **历史记录**：自动写入 `history.ini`，历史窗口支持查看缩略预览、打开文件、在目录显示、复制路径、删除单条与清空（不会删除磁盘上的图片）。
- **多语言**：简体中文 / English / 跟随系统，切换即时生效并持久化到 INI。
- **DPI 与多显示器**：Per-Monitor DPI V2，全程物理像素坐标，支持负坐标多屏布局。

## 构建

工具链：MinGW-w64 g++（本机安装于 `C:\mingw64\bin`，GCC 16.2.0 UCRT，已静态链接 CRT/STL，产物只依赖 Windows 系统 DLL）。

```powershell
cd E:\code\c#\ScreenSnap
.\build.bat
# 或直接使用 mingw32-make（确保 g++/windres/mingw32-make 在 PATH 中）
mingw32-make
```

清理：`build.bat clean` 或 `mingw32-make clean`。也提供 `CMakeLists.txt` 供 MSVC/CMake 构建使用。

编译输出：`ScreenSnap.exe`（单文件）。图标与 PNG 资源通过 `resources.rc` 编译进 exe，运行时零外部资源文件依赖。

## 便携配置文件

配置与历史默认保存在 **`ScreenSnap.exe` 所在目录**：

- `config.ini`：`[General]`（语言、保存目录、文件名模板、格式 png/jpg/bmp、气泡开关）、`[AfterCaptureTasks]`、`[Hotkeys]`、`[History]`、`[Capture]`（上次区域坐标）。可直接编辑 INI（修改前请先退出程序）。
- 文件名模板支持变量：`%y`（4 位年份）、`%mo`（月）、`%d`（日）、`%h`（时）、`%mi`（分）、`%s`（秒），以及 `%USERPROFILE%` 等系统环境变量。同名文件会自动追加 ` (1)`、` (2)` 避免覆盖。
- 启动参数 `ScreenSnap.exe -silent`：静默启动到托盘，不弹主窗口。

## 许可证

**GPLv3**（见 `LICENSE.txt`）。主图标复用自 ShareX（见 `res/ATTRIBUTION.md`）。
