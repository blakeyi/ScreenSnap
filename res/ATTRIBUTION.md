# ScreenSnap 图标

![ScreenSnap 主图标](ScreenSnap.png)

- `ScreenSnap.svg` 为项目原创的「闪电取景」图标，`ScreenSnap-small.svg` 为 16、20、24 像素单独绘制。
- `ScreenSnap.ico` 包含 16、20、24、28、32、36、40、48、64、96、128 和 256 像素的透明图标。`ScreenSnap.png` 是 256 像素预览。
- `icons/*.png` 是仓库已有的 16×16 自绘工具图标。

这些资源随项目按 GPLv3 发布，许可文本见 `LICENSE.txt`。历史版本的主图标来自 ShareX Team / Jaex（https://github.com/ShareX/ShareX），现已替换。

## 重新导出

日常构建直接使用仓库中的 ICO。修改 SVG 后，在项目根目录执行以下命令重新导出并编译。

```powershell
npm.cmd install --prefix build/icon-tools --no-save --ignore-scripts @resvg/resvg-js@2.6.2
node tools/build-icon.cjs
.\build.bat package
```
