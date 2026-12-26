# Nil

**Windows x64 · C++17 · DeepSeek · v0.9.4 开发版**

Nil 是在项目目录里运行的终端编程助手。它能读改文件、调用 Git Bash、查询网页、派发子任务，把重复流程保存成独立的 Git 仓库。你可以在同一会话里测试、加载或回退自己写的 Skill。

核心只有八个入口，分别是 `read`、`bash`、`edit`、`write`、`websearch`、`webfetch`、`subagent` 和 `skill`。只接 DeepSeek。扩展能力统一由 Skill 提供，没有 MCP、插件市场或多供应商路由。

[快速构建](#从源码开始) · [使用手册](docs/Usage.md) · [开发交接](AGENTS.md) · [已知限制](docs/Nil-Status.md) · [安全边界](SECURITY.md) · [许可证](LICENSE)

## v0.9.4 更新

- 运行长命令后可以切换会话。回到发起会话时，Nil 检查实际状态并补发尚未显示的[后台任务通知](docs/Usage.md#接收后台任务通知)。分叉和克隆不会重新执行命令。
- 全屏工作台重新排列了项目、模型、输入和快捷键。流式回答与思考按帧逐步显示，突发输出会加快追赶。`/usage` 分开显示首块和首字耗时。[查看测量方法与限制](docs/Performance.md)

## 从源码开始

准备 Windows x64、Visual Studio 2022 的 C++ 桌面开发工具、Windows SDK、CMake 3.20 及以上版本，以及一份干净的完整 [Git for Windows](https://gitforwindows.org/)。仓库已包含 nlohmann/json 头文件。无需安装 Node.js 或 Python 来运行核心。

在仓库根目录执行以下命令。最后两条命令可以离线运行，不需要 API Key。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DNIL_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\nil.exe doctor
```

默认从 `C:\Program Files\Git` 准备运行目录。如果使用其他位置，在第一条命令后加 `-DNIL_GIT_SOURCE="D:/Tools/Git"`，替换为实际路径。构建需要 Windows 自带的 Robocopy。首次复制完整运行环境可能需要一些时间。

**这是源码仓库。** 构建后运行 `build\Release\nil.exe`，并保留同级的 `runtime\git\`。如果要单独使用，可将这两项复制到一个可写的新目录。程序在自己的目录内建立 `data\`，将其与源码、测试和公开发布内容分开。不要把日常使用的目录直接打包上传。

## 从项目目录启动

在要处理的项目目录打开终端，用可执行文件的实际绝对路径启动。例如把程序和运行环境放在 `D:\Tools\Nil` 后，在 PowerShell 中执行以下命令。若已自行加入 PATH，直接输入 `nil` 即可。

```powershell
& "D:\Tools\Nil\nil.exe"
```

1. 输入 `/pwd`、`/rules` 确认当前目录与规则。先检查项目，再决定是否用 `/permissions trust` 信任。信任后程序可按当前用户的权限直接执行工具。
2. 首次使用时输入 `/auth` 并回车，等遮罩输入框出现后再粘贴官方 API Key。保存成功后，在同一台电脑用同一 Windows 账户再次启动这份 Nil 会自动读取。可以用 `/auth status` 检查保存状态。
3. 输入 `/model` 回车，用 ↑ / ↓ 选择 Flash 或 Pro，回车应用。输入 `/thinking` 回车，用同样的方式选择关闭、低、高或最高。当前选项已标出，Esc 取消。默认 Pro 和高。仍可直接用 `/model deepseek-flash` 或 `/thinking off`。
   - `/models` 查看本地模型能力。需要时输入 `/models refresh`，使用当前密钥向 DeepSeek 请求模型清单。启动时不联网刷新。
   - `/child-model`、`/child-thinking` 单独选择新子任务的模型和思考强度。`/usage` 看费用，`/cache` 看最近请求的工具加载方式与实际命中统计。
   - 可选用 `/budget requests 20` 限制当前会话的模型调用次数。主、子任务共享，默认关闭。见[预算说明](docs/Usage.md#设置会话预算)。
4. 输入任务。发给模型的对话、相关规则和工具结果将离开本机。联网搜索与抓取也会将查询或 URL 发送给 DeepSeek。仅在允许发送这些内容时使用。
5. 用 `/session` 看当前会话，`/quit` 退出。下次在相同目录给启动命令加 `--continue`。更多参数见 `nil.exe --help`。

程序目录内的 `runtime\git\` 和 `nil.exe` 要一起保留。运行后会产生 `data\`，它可能包含敏感的历史、代码片段和命令日志。迁移时先停止在运行的任务并退出，再复制整个目录。不要只复制 exe。

## 常用操作

| 想做什么 | 在 Nil 中操作 |
|---|---|
| 找文件和上一条提问 | `@` 按名称补全路径，Ctrl+R 搜索当前项目的输入历史。选中后仍可编辑 |
| 查看过程与费用 | Ctrl+T 切换思考，Ctrl+O 切换工具详情，`/usage` 查看用量和估价 |
| 排查上下文消耗 | `/context` 看各部分占用，`/prompt` 预览指令，`/prompt full` 同时显示工具定义 |
| 查看本体目录用量 | `nil --storage` 或会话内 `/storage`，按目录汇总文件数和逻辑大小 |
| 跨窗口继续运行命令 | 退出前用 `/jobs keep <ID>` 保留独立后台命令。重开同一项目后按提示[查看日志和接管](docs/Usage.md#跨窗口接管后台命令) |
| 留下一条可复用流程 | `/skills` 打开管理器，Ctrl+N 新建提示词，检查并应用后用 `/skill <名称>` 预览 |

**信任边界**　Nil 在受信任项目中可以直接执行命令。任务、工具结果和项目规则可能包含敏感内容。路径限制、终端工作目录及 Skill 的权限说明无法替代操作系统隔离。真实的模型请求会消耗 DeepSeek 额度。请先阅读[安全说明](SECURITY.md)。

## 版本与开发

当前版本支持会话分支、上下文压缩、子 Agent、后台命令及 Skill 的本地版本管理。自动化测试使用本地回放。真实服务下的长任务、费用对账和极限性能仍需验证。

在可信项目的全屏模式按 `F6` 选择界面，或输入 `/ui nil-focus`。按 `F12` 回到内置界面。原生界面能读取未发送草稿，只运行可信版本。详见[界面 Skill](docs/UI-Skills.md)。

| 文档 | 适合什么情况 |
|---|---|
| [性能与复测](docs/Performance.md) | 启动、备用 Skill、历史、输入与空闲开销 |
| [模型协议](docs/DeepSeek.md) | 能力清单、增量加载、计量及离线验证 |
| [使用手册](docs/Usage.md) | 快捷键、密钥、会话、后台任务、子 Agent、计费和 Skill 管理 |
| [AGENTS.md](AGENTS.md) | 新对话接手、产品取舍、开发约束和下一步 |
| [开发与测试](CONTRIBUTING.md) | 目录布局、编译、测试、更新本地运行副本 |
| [实现进度](docs/Nil-Status.md) · [更新日志](CHANGELOG.md) | 已交付、已验证和已知限制 |
| [需求](docs/Nil-PRD.md) · [日常验收](docs/Nil-Daily.md) · [工具与提示词](docs/Nil-Prompts.md) | 目标行为和设计依据，其中包含尚未实现的功能 |

## 许可与致谢

Nil 原创代码和文档采用 [MIT 许可证](LICENSE)。随库提供的 nlohmann/json 保留其 MIT 许可。Git for Windows、Bash 和其中的其他组件由本地构建准备，分别遵守自己的许可。若准备分发包含运行环境的二进制，请先阅读[第三方声明与分发检查](THIRD_PARTY_NOTICES.md)。

设计参考了 [Pi](https://github.com/earendil-works/pi) 的精简编程工具与会话树，以及 [DeepSeek Harness](https://github.com/deepseek-ai/deepseek-harness) 的模型接入、任务和工具管理。Nil 是独立项目。
