# PPT倒计时

在 PowerPoint / WPS 放映画面上叠加一个轻量倒计时窗口，帮助演讲者控制陈述时长。纯本地运行，单文件，无第三方运行时依赖。

## 功能

- 跟随放映状态自动启停：进入放映且前台时开始，失去前台时暂停，回到前台续计。
- 到点三选一：退出放映 / 停在 0 闪烁 / 转入负数继续计时（下限 -10:00）。
- 到点可叠加系统提示音（3 组 × 3 声）。
- 内置 6 组透明底字体色（带描边），自定义可选透明背景或彩色背景；整体透明度可调。
- 时长 1–240 分钟，下拉选择与自定义输入；超过 60 分钟按 `H:MM:SS` 显示。
- 多屏各一个窗口，拖动后自动贴顶；右键可唤起设置、重置或退出。
- 非激活悬浮窗，不抢演示软件焦点；设置窗口底部提供“关于”，显示版本和版权信息。
- 设置只写入临时文件，程序退出时清理。

全局热键：

| 操作 | Windows | macOS |
| --- | --- | --- |
| 打开设置 | `Ctrl+Alt+S` | `⌘⌥S` |
| 重置 | `Ctrl+Alt+R` | `⌘⌥R` |
| 退出 | `Ctrl+Alt+Q` | `⌘⌥Q` |

## 支持范围

| 平台 | 演示软件 | 说明 |
| --- | --- | --- |
| Windows 10/11 | Microsoft PowerPoint 桌面版、WPS 演示 | WPS 通过 COM 接入 |
| macOS 12+ | Microsoft PowerPoint 桌面版 | 通过 AppleScript 接入；macOS WPS 暂不支持 |

## 下载

请从 [Releases](../../releases) 下载对应平台的 zip：

- `pptcountdown_win_<版本>.zip`：Windows x86-64 可执行程序
- `pptcountdown_mac_<版本>.zip`：macOS arm64 应用包

所有发布程序均由 GitHub Actions 从源码自动构建，未经本地修改。macOS 应用为 ad-hoc 签名，首次打开可能需要在“系统设置 → 隐私与安全性”中允许；Windows 程序未做代码签名，SmartScreen 可能提示。

## 许可

MIT License，版权所有 © 2026 新手村。详见 [LICENSE](LICENSE)。
