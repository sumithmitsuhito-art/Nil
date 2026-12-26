# Nil 开发手册

[项目首页](README.md) · [接手开发](AGENTS.md) · [验收场景](docs/Nil-Daily.md) · [安全边界](SECURITY.md)

## 在干净的 Windows 环境构建

需要 x64 Windows、CMake 3.20 或更高版本、Visual Studio 2022 的 C++ 桌面开发工具、Windows SDK、Robocopy 和完整的 Git for Windows。代码采用 C++17。依赖头文件随库提供。构建不需要 DeepSeek API Key，也不需要本地参考仓库。

在仓库根目录执行以下命令。第二种 Git 路径仅在默认路径不适用时指定。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DNIL_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\nil.exe --version
.\build\Release\nil.exe doctor
```

若 Git 目录不同，可在配置命令后增加 `-DNIL_GIT_SOURCE="D:/Tools/Git"`。应使用干净、未植入个性化脚本的完整 Git for Windows 目录。构建后处理会把运行组件复制到 `build/Release/runtime/git`。这一步可能耗时，不能把它计入正常启动时间。遇到副本残留或源版本变化，换一个新的构建目录验证。

## 代码地图

| 位置 | 改动切入点 |
|---|---|
| `CMakeLists.txt`、`cmake/Runtime.cmake` | 版本、Windows 构建、测试注册、运行目录复制 |
| `src/main.cpp`、`src/nil.hpp` | CLI、命令分发、主循环、共享接口 |
| `src/model.cpp`、`src/models.inc`、`src/prefix.inc`、`src/usage.inc`、`src/budget.hpp` | DeepSeek 流式协议、工具调用、用量与估价 |
| `src/conversation.inc`、`src/auth.hpp` | 会话、历史与上下文、凭据持久化 |
| `src/runtime.cpp` | 文件工具、数据根、受管进程、Git Bash 和联网工具 |
| `src/skills.cpp`、`src/skills.hpp`、`src/subagent.cpp` | Skill 生命周期和子任务调度 |
| `src/tui.cpp`、`src/tui.hpp`、`src/skill_panel.hpp` | 终端输入、布局、Skill 管理器 |
| `src/workflow.cpp`、`src/workflow.hpp`、`src/richtext.hpp` | 路径与历史检索、富文本显示 |
| `third_party/nlohmann/` | 从上游引入的 JSON 单头与许可。升级单独处理，保留上游标记 |
| `tests/` | 小型原生程序与离线场景。以 CTest 实际注册项为准 |

## 改动怎么验收

`NIL_TESTS` 默认关闭。先确认 `ctest --test-dir build -C Release -N` 能列出测试。只运行相关组可附加 `-R "skills|skill_loop|agents"`，合并前跑全量。

| 变更 | 对应 CTest | 额外需要验证 |
|---|---|---|
| 模型、协议、会话、计量 | `stream_replay`、`usage_replay`、`model_capabilities`、`budget_replay`、`rules_and_context` | 断流、工具结果配对、预算、压缩失败、日志恢复 |
| 密钥与数据根 | `credentials`、`cache_alias`、`doctor` | 虚构凭据、无明文、外部联接和只读路径 |
| Git Bash 与任务接管 | `runtime`、`job_recovery` | 普通命令隔离、硬时限、进程树、正常和异常退出、跨窗口接管、旧记录拒绝控制 |
| 主子任务与 Skill | `agents`、`skills`、`skill_loop` | 冲突、禁用、预算、版本失败回退，下一轮与新会话复用 |
| 任务与会话 | `job_session_cli`、`job_session_replay` | 分叉、压缩、回退、重启、重复通知、日志边界和跨本体隔离 |
| 界面与检索 | `tui`、`workflow`、`richtext`、`stream_pacing`、可选 `console_ui` | 中文输入、滚动、粘贴、退出、窗口变化、突发文字的首帧和尾帧 |

v0.9.4 默认注册 20 项。配置时追加 `-DNIL_UI_EXAMPLE=ON` 并重新构建，启用第 21 项 `console_ui`。在 build 目录运行 `.\Release\nil_console_test.exe (Resolve-Path .\Release\nil.exe).Path --bench` 可测量伪终端回显。模型回放只验证协议与本地逻辑，不能说明远端响应质量或实际费用。

用 `ctest --test-dir build -C Release -R "^(runtime|job_recovery)$" --output-on-failure` 复测 D05–D08。`job_recovery` 在构建目录生成隔离副本，通过管道操作真实 CLI，异常退出仅强制结束自己启动的测试窗口进程。测试用的后台命令有独立硬时限，后代进程也会自行到期。

用 `ctest --test-dir build -C Release -R "job_session|stream_pacing|console_ui" -V` 查看会话恢复和流式显示回归。启用示例时，`console_ui` 还会显示一次本地合成回复的首字及收尾耗时。该测试不会发送模型请求。

[性能测量说明](docs/Performance.md)列出 `--prepare`、`--workload`、`--frames` 和 `--idle` 的测量边界及复现命令。始终从隔离构建目录运行这些测试。

### 手动回归

用一份隔离的 exe 与随附 runtime。不要指向日用目录，测试进程不继承真实 API Key。项目文件采用自建的临时样例。

1. 在含空格和中文的子目录启动。用 `/pwd`、`/rules` 核对实际位置。试 `@` 选择文件，Esc 退出，确认没发消息。
2. 输入多行并折叠、恢复，使用 Ctrl+R 搜索及取消。检查光标、草稿、宽字符和窄窗口。
3. 用 `/skills` 在样例项目中创建提示词，检查、应用、加载、禁用和回滚。离线流程不得请求模型。
4. 在受信任的测试目录短暂运行后台命令。确认能看输出、停止、退出还原。保留与接管只对专用测试任务验证。
5. 另外检查 `--plain`、`--safe` 和管道模式。真实模型、真实联网与包含私有项目数据的用例需要独立授权。

## 更新本地运行副本

构建产物 `build/Release` 和用户选择的日常运行目录是两份独立副本。先用 `where.exe nil` 确认 PATH 指向的程序。用户可能已把副本放在仓库外，不要默认覆盖。

- 更新前确认目标、旧版本和正在运行的实例。保留正在运行的任务。需要退出时由使用者在界面中自行决定。
- 只更新本次产物和确实发生变化的运行依赖。日常 `data/` 保持原样，禁止从编译或测试目录复制数据、密钥和日志。
- 用目标副本的 `--version` 和 `doctor` 验证。数据库或配置格式变化应保留旧格式读取路径和可恢复备份。
- 若要发给其他人，先阅读[第三方声明与分发检查](THIRD_PARTY_NOTICES.md)。自用副本不可直接作为公开压缩包。

## 提交与阶段收尾

保持一次提交只涉及一个明确目标。同步说明实际行为和限制，标明哪些步骤只用模拟数据测过。贡献者保留其作品权利，提交到本项目的原创改动按仓库的 MIT 许可提供；引入第三方代码须同时提交来源、版本和相应许可。

发布前至少检查 `git status --short`、`git diff --cached --name-status`、`git diff --cached --check` 和预期发布的提交范围。检查提交作者、历史文件路径与敏感内容。仅推明确的已检查分支。不要直接推所有分支或镜像整个仓库。
