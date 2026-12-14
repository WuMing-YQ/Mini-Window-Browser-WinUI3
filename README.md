<p align="center">
  <img src="assets/MiniWindow.png" width="128" height="128" alt="小窗浏览器图标">
</p>

# 小窗浏览器 · WinUI 3 衍生版

Windows 上的置顶小窗浏览器，支持两种使用方式。**本机模式**用 WebView2 显示网页。**ADB 手机第二屏**让 Android 手机加载网页、播放视频，电脑保留地址栏、标签页和快捷键。

[下载 v0.2.0 精简预览版](https://github.com/WuMing-YQ/Mini-Window-Browser-WinUI3/releases/download/v0.2.0/MiniWindow-WinUI3-x64-Lite.zip) · [安装要求](#便携运行) · [使用说明](docs/usage.md)

## ADB 手机第二屏

1. 准备 Android 8.0 或更高版本的手机，在电脑上安装 Android SDK Platform-Tools。确认 `adb devices` 能列出状态为 `device` 的手机。
2. 点击工具栏的 **Android 机器人**，选择 USB 或 Wi-Fi 设备。程序会安装或更新随包的“小窗第二屏”。若手机弹出安装请求，请核对后确认。
3. 在电脑输入网址或打开书签。手机默认请求桌面网页。请在手机网页上完成首次登录，电脑和手机各自保存登录状态。

| 常用操作 | 效果 |
| --- | --- |
| 单击机器人 | 展开或收起手机截图和下方的快捷键按钮 |
| 右键单击机器人 | 切换设备、重连、设置桌面网页模式、清除手机端 Cookie 或切回本机 |
| 点按截图 | 在手机对应位置点击，命令完成 1 秒后重新截图 |
| 按 `0`（默认沉浸键） | 隐藏或恢复电脑窗口，手机继续播放 |
| 退出程序或切回本机 | 关闭手机端应用，保留其数据 |

预览是整屏截图，可能包含通知，显示速度取决于连接质量。收起预览、最小化或隐藏窗口时停止截图。详见[手机第二屏使用与排错](docs/usage.md#adb-手机第二屏)。

## 项目来源与关系

本项目基于 **[azurplain / Mini-Window-Browser](https://github.com/azurplain/Mini-Window-Browser)** 修改，是围绕个人使用需求制作的衍生版本。窗口控制、媒体操作、快捷键、配置等实现继续使用或改造了原项目代码；当前版主要重做了 WinUI 3 界面，并调整部分交互和窗口行为。界面重做不等于全部代码从零原创。

原项目及其已有贡献的署名与许可证保留。本版的修改、说明及交付由本版维护者负责，不代表原作者发布、审核或认可了这些改动。本版问题请向提供本版的人反馈，避免把本版新增的问题归到原项目。

## 本机模式界面预览

主窗口

<img src="https://raw.githubusercontent.com/WuMing-YQ/Mini-Window-Browser-WinUI3/main/docs/images/main-window.png" width="960" alt="小窗浏览器主窗口，显示标签栏、地址栏与网页内容">

沉浸设置

<img src="https://raw.githubusercontent.com/WuMing-YQ/Mini-Window-Browser-WinUI3/main/docs/images/immersion-settings.png" width="960" alt="沉浸设置页面，提供显示方式、不透明度、移入减淡比例与挖孔半径滑动条">

## 致谢

诚挚感谢 **azurplain** 以及原项目的贡献者。感谢你们投入时间，把小窗浏览器的想法落实为可以使用、阅读和继续修改的开源代码，也感谢你们通过开源许可让像我这样能力有限的使用者，有机会学习并调整工具以满足自己的需求。

这份修改建立在你们已经完成的工作之上。原项目的设计、实现和维护付出应当被看见；本版新增的界面与调整不能替代或掩盖这些贡献。也感谢 WinUI 3、WebView2 及相关依赖的开发与维护者。

## 本人的能力与 AI 辅助开发声明

我想诚实说明：**本人目前的代码能力严重不足，尚不足以独立完成这次重构，也无法独立、充分地审查全部实现。** 为了实现自己的使用需求，我主要借助大模型编程软件，通过描述需求、讨论方案、运行软件和反馈问题，逐步完成这些修改。

本版属于大量依赖 AI 辅助的开发实践，也可以称为 **vibe coding**。其中的界面重构、代码修改、排错和文档整理都有 AI 的实质参与。我的主要参与是提出需求、作出取舍以及进行实际使用反馈；我不会把模型生成或协助完成的代码表述为完全由本人独立编写。

我也清楚，代码能编译、程序能运行，以及 AI 给出的审查结论，都不能证明实现没有缺陷。本人的测试和理解能力有限，仍可能遗漏兼容性、稳定性或安全问题，因此我无法承诺本版已经经过全面、专业的验证。本文如有表达或技术判断不准确之处，同样欢迎指出。

使用 AI 不是推卸责任的理由。我愿意如实说明已知问题，在能力和时间允许的范围内继续修正，并尊重原项目的署名和许可要求。也恳请大家将本版的问题与原作者的工作区分开来，不要因为本版修改带来的问题而责怪原作者。感谢原作者的开放与付出，也感谢愿意试用、反馈和帮助改进的人。

## 个人修改动机与范围

这些修改主要围绕我的个人使用需求，由我描述需求并借助 AI Agent 逐步完成：

1. **修改的起点**：我在《明日方舟》PC 端全屏运行时，遇到小窗整体隐藏没有触发的情况，因此产生了针对自己使用环境进行修改的想法。
2. **常驻显示的不透明度**：希望小窗整体常驻显示时，可以按个人观看需要调整不透明度。
3. **快捷键调窗**：希望通过组合键配合方向键，快速调整窗口大小和沉浸状态的常驻不透明度。
4. **个人需求的贴边处理**：根据自己的窗口摆放习惯，调整贴边时的缩放锚点和屏幕边界处理。

在这一过程中，也借助 Agent 将整个应用界面重构为 WinUI 3。上述选择出于我的个人需求和使用偏好，具体操作见[当前版使用说明](docs/usage.md)。

## 便携运行

[v0.2.0 预览版](https://github.com/WuMing-YQ/Mini-Window-Browser-WinUI3/releases/tag/v0.2.0) 提供 `MiniWindow-WinUI3-x64-Lite.zip` 精简便携包，不附带 WinUI 运行库。对应构建源码为 `MiniWindow-WinUI3-Lite-Source.zip`，文件校验值见 `MiniWindow-Lite-SHA256.txt`。构建脚本仍支持自行生成携带运行库的完整便携包。

**精简版首次使用前，需安装 Windows App Runtime 1.8.12（x64），或更新的 1.8 修订版。** 从[微软官方下载页](https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/downloads-archive#windows-app-sdk-18)选择 1.8.12 的 **Installer (x64)**；安装 2.x 不能替代本程序要求的 1.8。通常每台电脑、每个使用账户只需安装一次，后续更新程序无需重复携带运行库。只装 WebView2 不够；缺少匹配运行库时精简版无法启动。

1. 完整解压 ZIP 到可写目录。使用手机第二屏时，请将 `MiniWindowScreen.apk` 和 `MiniWindowScreen.version` 与主程序放在同一目录。
2. 进入 `app/`，双击真正的主程序 `MiniWindow.exe`。保留完整目录，不要只复制 EXE；可自行为它创建桌面快捷方式。发布包不包含额外启动器。
3. 本版沿用原项目的管理员权限启动策略，会显示 UAC 提示。

构建目标为 Windows 10 2004 或更新版本、x64。需要已安装的 Microsoft Edge WebView2 Runtime；界面仅支持简体中文。完整便携包带有 WinUI 必需的 Windows App SDK 组件；精简版改用已安装的共享运行库。两者均携带原生 VC 运行库，不包含 AI／机器学习／Widgets 组件，也不包含 WebView2 浏览器内核。缺少 WebView2 时程序会报告错误，不自动下载安装。

程序配置保存在 `app/config.winui.ini`，网页资料保存在 `app/data/webview-profile`。升级前先退出旧版本、备份配置及网页资料；不要把自己的资料打进公开分发包。旧版配置迁移方式见[使用说明](docs/usage.md)。

## 源码目录

- `android/`：手机第二屏的原生 WebView 应用。
- `winui/`：当前 WinUI 3 应用、网页宿主、设置界面和应用层测试。
- `src/`：当前应用仍在复用的配置、窗口、快捷键和媒体等原生核心。
- `tests/`：共享核心测试。
- `assets/`：当前图标资源与生成说明。
- `tools/`：源码同步、构建及打包工具。
- `docs/usage.md`：当前使用与构建说明。

旧 Win32 界面工程、弃用资源和开发草稿不再保留在当前目录，需要追溯时查看 Git 历史及上游项目。

## 构建与验证范围

开发环境：Visual Studio 2026、C++ 桌面开发及 C++ WinUI 工具、MSVC v145、Windows SDK 10.0.26100.0。依赖版本固定在源码中的 `winui/packages.config`。

```powershell
# 构建含手机端的精简版并运行测试
./tools/windows/build_winui.ps1 -SharedRuntime -WithAndroid
# 不需要手机端时省略 -WithAndroid。完整便携版省略 -SharedRuntime。
```

构建手机端还需要 JDK 17、Android SDK Platform 35、Build Tools 35.0.1 及 Platform-Tools。打包及签名步骤见[从源码构建](docs/usage.md#从源码构建)。

测试覆盖共享核心、WinUI 应用逻辑、模拟 ADB 连接和 Android 网页规则。不同机型的安装授权、网站播放兼容性、游戏独占全屏、DPI 和多显示器表现仍需按实际环境验证。

## 许可证与依赖

保留原项目的 **GPL-3.0** 许可证，见 [LICENSE.txt](LICENSE.txt)，具体授权条款以该文件及源码中的原有声明为准。本声明不替代许可证，也不改变原作者或其他贡献者的权利。

便携包的 `docs/LICENSE.txt` 保留项目许可证，`docs/THIRD-PARTY-NOTICES.txt` 汇总去重后的依赖许可与声明；随包提供对应源码包。WebView2 Runtime 由微软单独提供。AI 辅助开发声明说明的是本版的制作方式，不意味着原项目也采用同样的开发方式。
