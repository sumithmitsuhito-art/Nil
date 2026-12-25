# Nil 使用手册

[首页](../README.md) · [当前版本与限制](Nil-Status.md) · [安全说明](../SECURITY.md)

本篇面向 0.9.0。文中的 `/命令` 在 Nil 内输入，`nil --参数` 在终端中运行。尖括号表示需要替换的值，方括号表示可选参数。按 `/` 打开内置命令选择，当前程序的 `--help` 是启动参数的直接依据。

## 启动与工作目录

在要处理的目录打开 Nil。即使上层有 Git 仓库，相对路径仍从启动目录解析。`/pwd` 查看位置，`/rules` 检查从本体和项目各层加载的规则。`/permissions` 查看信任状态。需要明确指定目录时可用 `nil --cwd "D:\Projects\Example"`。

| 终端命令 | 用途 |
|---|---|
| `nil doctor` | 检查数据目录和自带的 Git 与 Bash |
| `nil --continue`、`nil --resume` | 继续最近会话、选择已有会话 |
| `nil --no-session` | 不保存对话。它不能阻止命令写入文件 |
| `nil --plain`、`nil --safe` | 前者改用逐行交互，后者用逐行应急界面并禁用自动加载和模型工具 |
| `nil -p "任务"`、`nil --json "任务"` | 非交互回答、逐行事件。会向 DeepSeek 发送允许的上下文并消耗额度 |

## 保存和更换密钥

| 命令 | 用途 |
|---|---|
| `/auth` | 输入并保存，或替换已保存的 Key |
| `/auth status` | 查看当前凭据来源及保存状态，不显示密钥，也不请求 DeepSeek |
| `/auth temp` | 仅本次使用另一把 Key，保留磁盘上原来的密钥 |
| `/auth clear` | 清除当前进程中的密钥和本体内保存的密钥。不会撤销 DeepSeek 平台上的 Key，也不改变外部环境变量 |

启动时，显式传入进程的 `DEEPSEEK_API_KEY` 优先于本体内保存的值，环境变量本身不会被自动保存。如果换了 Key 后重启仍然使用旧值，先看 `/auth status`。不要在 `/auth` 后直接拼接密钥，避免它出现在普通输入记录中。

密文位于 `nil.exe` 旁的 `data\credentials\deepseek.dpapi`。Nil 使用 [Windows DPAPI](https://learn.microsoft.com/zh-cn/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata) 的当前用户保护。换电脑或 Windows 账户后通常需要重新输入。若提示文件损坏或不可解密，确认自己能重新获取 Key 后，先用 `/auth clear` 清除旧密文，再执行 `/auth`。此机制不能防止以同一账户运行的其他程序解密文件，仍应保护好运行目录。

## 全屏操作

在可信项目的全屏模式按 `F6` 选择界面，或输入 `/ui nil-focus`。按 `F12` 回到内置界面。原生界面能读取未发送草稿，只运行可信版本。详见[界面 Skill](UI-Skills.md)。

用 Windows Terminal 打开项目后直接启动即可。终端显示异常时，启动命令末尾加 `--plain` 切回逐行交互，此时模型和思考强度可按编号选择。标准输入或输出重定向时自动使用逐行模式，无参查询不会等待选择。

想先试界面，可以输入 `/`，按上下键选命令，再用 Tab 补全。试试 `/pwd`、`/context` 和 `/sessions`，都不需要调用模型。多行输入优先用 Ctrl+J，有些终端会把 Shift+Enter 当成普通回车。

| 操作 | 键位 |
|---|---|
| 发送、多行换行 | Enter 发送，Ctrl+J 或 Shift+Enter 换行 |
| 编辑草稿 | 左右移动，Home / End 到行首或行尾，Ctrl+A / Ctrl+E 到全文首尾，Ctrl+U 清空 |
| 按词编辑 | Ctrl+← / Ctrl+→ 按词移动。Ctrl+W 或 Ctrl+Backspace 删除前一个词，Ctrl+Delete 删除后一个词 |
| 找回之前的输入 | Ctrl+R 搜索。↑ / ↓ 先在多行间移动，到了边界按前缀切换历史。Ctrl+↑ / Ctrl+↓ 直接切换 |
| 插入项目路径 | `@` 后输入关键词，↑ / ↓ 或滚轮选择，Tab 或 Enter 补全，Esc 退出 |
| 粘贴长文本 | Ctrl+V 或 Shift+Insert 粘贴。Ctrl+P 展开或收起最近的大段粘贴 |
| 浏览长输出 | 滚轮或 PageUp / PageDown，End 回到最新输出并恢复跟随 |
| 找命令 | `/` 后输入名称或中文关键词，↑ / ↓ 选择，Tab 补全，Enter 补全或执行已完整的命令，Esc 关闭菜单 |
| 查看思考 | Ctrl+T 展开或收起模型返回的思考内容。是否请求模型思考由 `/thinking` 控制 |
| 查看工具 | Ctrl+O 展开或收起工具调用详情，不会重新执行命令 |
| 正在执行时继续输入 | Enter 将普通消息排队，最多 8 条。需要打断当前操作时用 Esc，有菜单时先关闭菜单 |
| 退出 | 输入 `/quit` 或在输入框为空时按 Ctrl+D |

### 写一条带文件和日志的消息

1. 输入“帮我看看 @报告”。用方向键选目录，按 Tab 进入，选文件后按 Enter。补全会把带空格的路径作为 `@"中文 目录/文件.txt"` 插入草稿。此时不会提交消息或自动读取文件内容。
2. 粘贴错误日志。最近一次粘贴达到 8 行或 800 个 UTF-16 单元时自动折叠。缩进、制表符与换行保留。用 Ctrl+P 展开检查，移动光标进入片段也会展开。修改片段后按普通文本编辑。
3. 想借用之前的问题时按 Ctrl+R，输入关键词。再按 Ctrl+R、方向键或滚轮切换结果。Tab 或 Enter 将选中内容放回编辑框，不直接发送。Esc 放弃搜索，恢复搜索前的草稿和光标。
4. 检查好内容后按 Enter 发送。折叠只影响显示，发送时仍会包含粘贴的完整文字。终端若截获了粘贴快捷键，请先确认多行内容完整落在编辑框中。

### 阅读回答和改动

回答中的标题、列表、引用、粗体和行内代码会用不同样式显示。围栏代码块在宽屏下显示行号，长行折到下一行时保留缩进。查看 diff 时，绿色标出新增内容，红色标出删除内容。命令结果保留原始文本，方便与实际程序输出比对。

代码着色使用轻量规则。特别长的单行会跳过语法着色，内容仍按终端宽度换行显示。用 PageUp 翻回前文，按 End 恢复跟随。

启动时在后台读取近期历史。刚出现输入框时，Ctrl+R 的结果可能仍在加载，已经输入的内容保持不变。使用 `--no-session` 时不读取磁盘历史。路径补全从项目遍历到本体目录时跳过本体的 `data/` 和 `runtime/`。这只限制补全建议，不能隔离外部进程。

### 不用 API Key 的本地操作

| 需求 | 操作 |
|---|---|
| 检查本体环境 | 启动命令后加 `doctor`，查看随附 Git 与 Bash 是否可用 |
| 安全启动 | 启动参数 `--safe` 关闭 Skill 自动加载。它不提供系统沙箱 |
| 运行本地命令 | 在已信任的测试项目中输入 `!git status --short` |
| 运行后台任务 | `/jobs run --background --timeout 20 -- sleep 10`，示例里的时限单位是秒 |
| 保留、接管、停止 | `/jobs keep <ID>`、`/jobs attach <ID>`、`/jobs stop <ID>`。保留仅针对选定的命令 |
| 复用 Bash 环境 | `/terminal new build`、`/terminal use build`、`/terminal reset build`、`/terminal close build`。支持保留目录与变量，交互式全屏应用不在本轮范围内 |

### 模型选择与能力更新

| 操作 | 行为 |
|---|---|
| `/models` | 只读本地清单。星号表示主模型。图片能力仅供查看，当前客户端只发送文本 |
| `/models refresh` | 当前 API Key 鉴权，向官方 `GET /models` 请求清单。请求不附加对话、项目文件或工具。Esc 可取消。失败保留旧配置，安全模式下禁用 |
| `/model`、`/thinking` | 全屏用方向键选，Enter 确认，Esc 取消。逐行终端按编号选。管道中不带参数时只查询 |
| `/child-model`、`/child-thinking` | 分别选择后续子任务的固定模型和推理强度。每一项选 `auto` 时先使用该次委派指定的值，未指定则继承主任务。已有任务与续做保持原选择 |
| `/window auto` | 取消手动窗口，恢复按当前模型设置。换模型时手动窗口不能超过模型上限 |
| `/cache` | 查看最近一次主对话请求构造前缀的方式、声明的工具数和用量。恢复会话后先显示历史用量，发出新请求后才有前缀信息 |

例如主任务用 Pro，子任务用 Flash。先用 `/model` 选 Pro，再用 `/child-model` 选 Flash，最后在 `/child-thinking` 中选 low。选择随会话节点保存，`/new` 重置子任务两项为 auto。切换模型后若原档位不兼容，需重新选择。子任务默认另有 30,000 Token 预算。

清单位于本体的 `data/cache/models.json`，仅保留筛选后的能力字段和时间。无清单的模型使用内置窗口、输出和档位，采用完整工具表。清单超过 7 天或时间异常时保留已知限制，停止增量更新。更新清单不会自动换模型。详见[模型与工具回放](DeepSeek.md)。

### 管理会话和长对话

| 需要做的事 | 在 Nil 中输入 |
|---|---|
| 找回昨天的对话 | `/sessions [搜索词]` 搜索，`/view <ID>` 查看，`/resume <ID>` 继续 |
| 给当前任务命名，另开对话 | `/name 支付重构`、`/new` |
| 查看与选择历史 | `/tree` 看节点，`/show <节点>` 读原消息，`/tree <节点>` 回到对应位置 |
| 试另一条方案 | `/fork <节点>` 从该节点分叉，`/clone` 复制当前路径，`/fork-from <ID>` 从指定会话分叉。切换历史不会把磁盘文件还原 |
| 整理旧会话 | `/archive <ID>` 归档，`/restore <ID>` 复原。删除前先归档，用 `/delete <ID>` 检查影响，确定后再加 `confirm` |
| 本地导出 | `/export notes.md` 或 `/export notes.jsonl`。按提示检查目标，再用 `/export confirm notes.md` 确认。导出内容可能含项目资料 |
| 长对话续做 | `/window` 查看上下文窗口，`/window <tokens>` 调整。`/compact 保留失败的测试和当前假设` 主动压缩并指定重点 |

Flash 和 Pro 的默认上下文窗口为 1,048,576 Token，单次对话输出上限为 393,216 Token（384K）。两者是不同的限制。模型可能提前正常结束，历史消息、工具结果和思考也会占用预算。摘要会消耗模型额度。查看历史或分叉时，应以当前项目文件和任务的实际状态为准。详见 [DeepSeek 模型能力](https://api-docs.deepseek.com/zh-cn/api/list-models/)。

### 怎样读用量和估算费用

- **输出速度**以服务端报告的输出 Token 数除以本次模型请求耗时，单位为 tok/s。它包含首字等待时间，不计本地工具执行时间。短回复容易受网络延迟影响。
- **首块耗时**从发起请求到第一个内容块开始，可能是思考、文字或工具，并不等于首个可见汉字的时间。
- **模型用量**由 `/usage` 按模型与时段拆分。子任务的用量会随结果报告到达，不要把同一份报告反复累加。
- **联网费用**独立计费。官方 Search 和 Fetch 每次成功请求估算 ¥0.005，复用缓存翻页不重复计价。

使用 `/usage` 查看最近请求、本轮、分支累计和已交回的子任务。合计按子会话 ID 取最新一份，正在执行的任务可能还未计入。独立执行 `/compact` 会开启新的统计轮次。缓存字段缺失时费用与命中率标为未知。缓存命中率按命中的输入 Token 除以全部输入 Token 计算。汇总多次请求时按 Token 数加权。例如两次请求分别命中 900 / 1,000 和 0 / 100，合计命中率为 900 / 1,100，约 81.8%。按 [DeepSeek Messages 用量口径](https://api-docs.deepseek.com/zh-cn/guides/anthropic_api/)，流式请求的开始和结束用量不能相加。

模型估算费用按缓存命中输入、未命中输入、输出三类分别计价后相加。下表为每百万 Token 的人民币单价，数据来自 [DeepSeek 模型与价格](https://api-docs.deepseek.com/zh-cn/quick_start/pricing/)，核对日期为 2026-12-25。

| 模型和时段 | 命中输入 | 未命中输入 | 输出 |
|---|---:|---:|---:|
| Flash 空闲 | 0.02 | 1.00 | 4.00 |
| Flash 高峰 | 0.04 | 2.00 | 8.00 |
| Pro 空闲 | 0.15 | 4.50 | 13.50 |
| Pro 高峰 | 0.30 | 9.00 | 27.00 |

官方高峰为北京时间周一至周五的 09:00–12:00、14:00–18:00，中国法定节假日除外。Nil 目前按星期和时钟估算，未自动排除法定节假日，相关日期可能高估。价格变化或流中断造成的用量缺失也会影响估算。实际扣费以 DeepSeek 账单为准。

### 控制子 Agent

`/agents` 查看任务。可用 `/agents settings {"enabled":true,"parallel":2,"timeoutMs":300000,"tokenBudget":30000}` 调整设置。子任务使用同一 DeepSeek 账户，实际运行会额外消耗额度。用 `/agents settings {"enabled":false}` 关闭委派。还可通过 `/agents status <ID>`、`/agents wait <ID>`、`/agents cancel <ID>` 查询、等待和停止。

角色可以选调查 `research`、改代码 `code`、测试 `test` 和制作工具 `skill`。用 `/agents open <ID>` 查看记录。给正在工作的子任务追加说明用 `send`。在同一进程的原会话里，可用 `resume` 让已结束的子任务继续。切换会话不会把旧任务的消息投递到新对话。

**让测试角色实际执行命令**　由你先登记允许执行的命令，模型只能选择登记的测试 ID。下面的示例适合含 `CMakeLists.txt` 的项目，只打印一行来演示调度。要跑真实测试，先把 `command` 换成你确认过的项目测试命令，并填好相关源文件与输出路径。

```text
/agents settings {"roles":["code","research","skill","test"],"readPaths":["."],"writePaths":["out"],"parallel":2,"tests":{"smoke":{"cwd":".","command":"echo TEST-PASS","sources":["CMakeLists.txt"],"outputs":["out"]}}}
/agents new {"role":"test","task":"检查","acceptance":"报告退出码","testId":"smoke"}
```

这些设置只在当前进程的原会话生效。没有选择测试 ID 时只做静态检查。`sources` 决定检查哪些源文件在测试期间有变化，`outputs` 用来安排写入冲突。Bash 程序仍能以当前 Windows 用户的权限工作，请只登记可信命令。测试输出较长时会截取首尾。

## 自己管理 Skill

### 在终端里创建一个可重复使用的提示词

输入 `/skills` 并回车打开管理器。新建和管理本地 Skill 无需 API Key。以下用一个“检查本次改动”的提示词举例。

1. 按 Ctrl+N 或 F2，输入 `daily-review`，回车后选“提示词”模板。还可以选说明、工具或界面模板。
2. 在用途里写“提交前检查本次修改”。用 Tab 切换说明和提示词字段。提示词可以写“只读检查这次修改，按影响程度列出问题、涉及文件、复现步骤和缺失的测试。”Ctrl+U 清空当前字段。
3. 按 Ctrl+S 保存，检查确认页后回车。新建的是草稿。通过操作菜单检查内容和差异，确认后应用。带可执行程序的工具应先检查实现，再运行测试。
4. 选中 `daily-review` 查看当前状态。需要时加载，用 `/skill daily-review` 预览。想让它下次立即可用，在操作菜单中固定为 P0。

管理器支持直接输入关键词筛选，↑ / ↓、翻页键和滚轮移动，Enter 进入操作，Esc 逐级返回。在列表按 Tab 可找到导入和自动管理设置。要找回旧版本，选中 Skill 后进入历史，选版本并确认回滚。内置编辑覆盖用途、说明和提示词，脚本及工具清单用本地编辑器修改。

### 哪些 Skill 会自动加载

| 等级 | 新会话中的表现 |
|---|---|
| P0 | 自动加载已通过验收的版本。自动提升时考虑加载开销和说明长度，手动固定优先 |
| P1 | 只把精简目录交给模型，按需加载 |
| P2 | 留在本地供查找，不占默认模型上下文 |

最近 10 个相关会话中有 3 个实际使用就可以升为 P0。连续 10 个相关会话未用降至 P1，连续 30 个未用降至 P2。重新使用的 P2 回到 P1。只打开后退出不会增加使用次数，同一会话重复调用只记一次。固定等级与锁定版本是两件事。想保留一项工具但禁止 AI 更新它，可以锁定版本，不必禁用工具。

### 用命令管理

逐行模式和熟悉命令的用户也可以使用以下步骤。

1. 输入 `/skills new daily-review`，在提示的候选目录填写 `SKILL.md`。修改已有版本时用 `/skills edit daily-review`。
2. 用 `/skills check daily-review` 检查清单，`/skills diff daily-review` 查看差异。有自测的可信工具可用 `/skills test daily-review`。
3. 用 `/skills apply daily-review` 应用候选版本，`/skills load daily-review` 加载，`/skills inspect daily-review` 确认当前状态。
4. 用 `/skill daily-review` 预览提示词。想以后自动加载，可用 `/skills pin daily-review P0`。恢复自动分级用 `/skills auto daily-review`。
5. 版本有问题时先看 `/skills history daily-review`，再用 `/skills rollback daily-review <完整提交号>`。暂时不用可 `unload`，禁止自动启用可 `disable`。

### 更多管理动作

| 操作 | 入口 |
|---|---|
| 从本地导入 | `/skills import <目录>`，按内容导入，不复制原有 Git 历史 |
| 更换作用域 | `/skills scope <id> project` 或 `global` |
| 固定、解锁版本 | `/skills lock <id>`、`/skills unlock <id>` |
| 手动调用已加载的工具 | `/skills call <工具名> <JSON参数>` |
| 从本地来源检查更新 | `/skills update <id>`，核对候选差异和测试结果后再应用 |
| 解除登记 | `/skills remove <id>`，保留仓库文件 |
| 调整自动创建、改版、保存和分级 | `/skills settings create off`、`/skills settings update off`、`/skills settings persist off`、`/skills settings grading off`，改用 `on` 恢复 |

关闭自动持久化后，AI 自动应用的版本只在当前会话激活。候选目录与本地验收快照仍可保留，需要长期使用时手动执行 `/skills apply <id>`。

## 常见问题

| 现象 | 排查步骤 |
|---|---|
| 找不到 `nil` | 先用绝对路径执行 `nil.exe --version`。把含 exe 的文件夹加入 PATH 后重新打开终端。Windows 可用 `where.exe nil` 检查实际命中的副本 |
| 更新后仍是旧版本 | 检查命中的是构建目录还是单独运行的副本。两份程序分别使用自己的 `data` |
| 找不到 Git Bash | 用 `doctor` 检查 `runtime/git`。用完整 Git for Windows 重新构建，保留配套运行目录 |
| 提示数据目录禁止链接 | 查看报错路径和联接目标，不删除凭据或缓存。0.4.3 起支持受验证的系统缓存联接，其他重解析点仍可能被拒绝 |
| 输出中断 | 检查截断原因、`/window` 和 `/usage`。先核对已落地的文件与命令状态，不盲目重跑 |
| 界面无法正常打开 | 先用 `nil --safe --plain`，检查项目路径、权限和最近启用的 Skill |
| 旧会话与当前代码不一致 | 分支切换只改变模型历史，先检查磁盘与 Git 差异，再决定如何继续 |
