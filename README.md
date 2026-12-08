# FocusGuard Lite

Windows 单线程纯网页专注管控工具（C++20 + Win32 + WebView2 + 原生 HTML/CSS/JS）。

专为「只管分心网页、不碰桌面软件」的轻量学习与工作场景设计：**免管理员权限、零注册表写入、零 `hosts` 修改、不强杀进程**，命中分心网页时仅关闭当前分心标签页，保留浏览器其余工作标签与全部桌面软件正常使用。

---

## 核心特性

- **纯网页定向管控**：只监测浏览器前景窗口（Edge / Chrome / Firefox / Brave / Opera / Vivaldi / Arc / Chromium / 360 极速 / QQ 浏览器），IDE、终端、笔记等非浏览器应用一律直接放行。
- **温和关闭单标签页**：命中分心网页后通过 `SendInput` 原子发送 `Ctrl+W` 关闭当前标签页，不关整个浏览器；若用户正按住修饰键则延后一个节拍防误触 `Ctrl+Shift+W`；仅当同一标签页连续 2 次关闭失败（如页面弹出离开确认框或权限隔离）时才降级最小化窗口。
- **精准网址感知与匹配**：
  - 基于 Windows UI Automation（`IUIAutomationTreeWalker` 有界 BFS，遇 `Document`/`Tab` 节点立即剪枝，不深入网页 DOM）读取地址栏真实 URL。
  - 支持 **整站（含子域名向下包含）**、**路径前缀**、**精确页** 三级粒度，兼容裸 IPv4 主机与端口。
  - 全屏或特殊内核未读到 URL 时，仅对整站规则安全降级至去后缀窗口标题/站点别名匹配，具备边界防误伤保护。
- **黑白名单独立管理 & 防误伤**：
  - 黑名单与白名单开关独立持久化，一键切换预设场景（深度查资料 / 防摸鱼黑名单 / 考前硬核闭关）。
  - 正在地址栏输入或自动补全时自动放行，不误关当前工作标签页；黑白名单均自动放行浏览器打开的本地文件（兼容 `file://`、Edge/Chrome 隐藏前缀后的 `C:/...` 裸盘符路径及含空格/中文路径，如本地 HTML 与 PDF），白名单模式同时自动豁免新标签页与 `edge://`、`chrome://`、`about:` 等浏览器内置页面（`localhost` / `127.0.0.1` 本地服务仍可按需配置规则）。
  - 支持**不可取消锁定**模式与系统托盘安静驻留。
- **零外部 DLL 静态单 EXE**：单线程 STA 架构（零后台线程、零互斥锁），静态链接编译产物约 1.57 MB，运行时直接复用 Windows 系统自带 Edge WebView2 Runtime。
- **轻量响应式界面**：原生 HTML/CSS/JS（零前端构建依赖），支持浅色 / 暗夜 / 跟随系统外观与 4 套棱镜色调，适配标准屏至 2K/4K 高分屏。

---

## 安全与隐私承诺

| 原则 | 实现说明 |
| --- | --- |
| **免管理员权限** | 清单声明 `asInvoker`，全程用户态运行，不申请提权 |
| **零系统侵入** | 不写入注册表（仅只读查询深浅主题与 WebView2 路径）、不修改 `drivers\etc\hosts` |
| **零进程强杀 / 零注入** | 不使用 `TerminateProcess`、`SetWindowsHookEx`、DLL 注入或 `WINEVENT_INCONTEXT` |
| **纯本地离线存储** | 配置与专注统计以原子替换方式保存在 `%LOCALAPPDATA%\FocusGuardLite\config.json`，无任何联网遥测 |

---

## 环境要求与构建

### 运行环境
- Windows 10 / 11（64 位）
- 系统自带 **Microsoft Edge WebView2 Runtime**（Windows 11 默认预装）

### 编译环境
- [MSYS2](https://www.msys2.org/) **UCRT64** 工具链（`g++` 支持 C++20 及 `windres`）
- PowerShell 5.1+

### 一键构建与自检

**方式一：直接双击 `build.bat`（推荐，无需配置 PowerShell 执行策略）**
- 双击 `build.bat`：自动探测 MSYS2 UCRT64 工具链，一键编译并启动 `build\FocusGuardLite.exe`
- 命令行参数：`build.bat build`（仅编译）/ `build.bat test`（编译并自检）/ `build.bat run`（编译并启动）

**方式二：在项目根目录使用 PowerShell 执行 `build.ps1`**

```powershell
# 仅编译，生成 build\FocusGuardLite.exe
.\build.ps1

# 编译并运行内置 38 项 --self-test 回归自检
.\build.ps1 -Test

# 编译并启动程序
.\build.ps1 -Run
```

> 说明：发布或直接运行 `build\FocusGuardLite.exe` 时，需确保可执行文件同级目录或上一级目录存在 `ui/` 文件夹（开发目录结构下 `build\FocusGuardLite.exe` 会自动定位上一级的 `ui/`）。

---

## 快捷键与交互

| 操作 | 效果 |
| --- | --- |
| `Space`（专注页） | 快捷开始 / 结束专注 |
| `↑` / `↓`（专注页） | 切换左侧快捷场景（聚焦时长滑块时为 ±5 分钟微调） |
| 点击大时钟数字 | 直接输入 `HH:MM` 自定义时长（`Enter` 确认 / `Esc` 取消） |
| `Tab` 聚焦场景条目 + `Enter` | 键盘切换快捷场景 |
| 专注进行中点击窗口关闭 `×` | 最小化到系统托盘继续后台守护 |

---

## 目录结构

```text
FocusGuard_Lite/
├── build.bat                         # 双击一键编译/自检/启动批处理（自动探测 MSYS2 UCRT64）
├── build.ps1                         # PowerShell 编译与自检脚本（严格告警 -Werror）
├── LICENSE                           # MIT 开源协议
├── README.md                         # 项目说明
├── src/
│   ├── main.cpp                      # 入口、单实例桌面隔离与 38 项内置 --self-test
│   ├── app.manifest                  # DPI PerMonitorV2 与 asInvoker 清单
│   ├── app.rc / focusguard.ico       # 版本信息与图标资源
│   ├── common/
│   │   ├── types.h                   # 领域模型（规则、配置、状态、拦截事件）
│   │   └── util.{h,cpp}              # UTF-8 编解码、原子读写、安全 JSON 取值、RAII 句柄
│   ├── core/
│   │   ├── rule_matcher.{h,cpp}      # RFC 主机名/IPv4 校验、URL 规范化、规则与标题兜底匹配
│   │   ├── web_inspector.{h,cpp}     # UIA 有界剪枝 BFS 网址读取与同标题缓存
│   │   ├── focus_engine.{h,cpp}      # WinEventHook + 1s 节拍状态机、单标签关闭与降级策略
│   │   └── config_store.{h,cpp}      # 配置与历史记录 JSON 持久化
│   └── ui/
│       └── main_window.{h,cpp}       # Win32 宿主窗口、托盘管理与 WebView2 IPC 桥接
├── third_party/
│   ├── nlohmann/json.hpp             # nlohmann/json（MIT License）
│   └── webview2/webview2_min.h       # 精简 WebView2 COM 接口声明（动态加载系统 Runtime）
└── ui/
    ├── index.html                    # 三视图主界面（专注 / 网站规则 / 守护与设置）
    ├── css/app.css                   # 响应式样式与深浅/棱镜主题令牌
    └── js/app.js                     # 前端交互状态机与宿主 IPC 通信（含离线预览 Mock）
```

---

## 开源协议与致谢

- 本项目基于 [MIT License](LICENSE) 开源。
- 第三方依赖：[nlohmann/json](https://github.com/nlohmann/json)（MIT License）。
