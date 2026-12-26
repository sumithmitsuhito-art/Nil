# 用 Skill 更换 Nil 界面

v0.7.0 支持两种主界面实现。普通布局由 `skill.json` 定义，宿主直接绘制。更复杂的显示可以在同一清单中指定独立的原生渲染进程。两种方式都走原有 Skill 草稿、校验、Git 提交和回滚流程，无需为每次调整重编译 Nil。

## 先试两套预设

v0.9.4 的默认工作台在可用宽度达到 84 列、空间充足时把常用操作排成两列。紧凑布局保留单列。全屏流式显示由核心按帧处理，主题仍控制配色、标签和区域顺序。已安装的界面仓库不会被新版本自动覆盖，因此旧版欢迎语可能与新安装不同。

在**已信任的项目**中全屏启动 Nil。首次使用会在程序自己的数据目录中建立两套本地 Git 版本。首次安装需要准备仓库，之后使用已保存的版本。不会联网检查更新，也不会覆盖已有版本。

| 操作 | 效果 |
|---|---|
| 输入 `/ui` 回车，或按 F6 | 预览当前可用的布局，左右、上下、Tab 或滚轮切换，Esc 取消 |
| 空闲时按 Enter 确认 | 保存为主界面。已输入的草稿保留。新开会话按选择加载 |
| 执行中按 F6，选中后回车 | 立即临时切换声明式布局，任务继续。要长期使用，空闲时再按 F6 确认 |
| `/ui list` | 查看已校验的界面 ID、版本与错误 |
| `/ui nil-default` | 工作台。顶部项目信息，底部输入框，F2 历史、F3 工具 |
| `/ui nil-focus` | 聚焦视图。顶部输入，紧凑消息，宽窗口右侧显示项目、模型和用量。F4 可切换思考 |
| `/ui back` | 切换到上一个已选择的界面。涉及可执行程序时需要明确运行 |
| F12 | 在普通工作界面立即退回应急布局，保留任务、草稿与历史。受保护的提示框请先用 Esc 退出 |
| `/ui reset` | 保存为应急视图。用 `/ui nil-default` 选回默认工作台 |

全局界面供各项目共用。项目级界面只供相应项目选择。当前主界面固定加载，禁用、卸载或解除登记前先切换到另一套。主界面与状态挂件不向模型增加工具定义和提示词。

## 不写程序，自定义一套布局

1. `/skills` → Ctrl+N → 输入 `my-layout` → 选“界面”。也可以选一个已安装的界面，进入“编辑 · 创建草稿”。
2. 打开草稿编辑器，按 Tab 到“界面 JSON”。这里编辑的是 `skill.json` 里的 `ui` 对象。Ctrl+U 清空当前字段后，可粘贴下面的例子。
3. F5 用示例对话试绘，Esc 返回继续编辑。预览不会运行可执行程序。Ctrl+S 保存草稿。查看差异、检查、应用后，再用 F6 选择。
4. 修改已选中的声明式界面后，应用新版本即可生效。用“历史与回滚”选择旧提交。校验失败时旧版本仍可用。

```json
{
  "apiVersion": 1,
  "role": "main",
  "title": "Desk",
  "prompt": "› ",
  "greeting": "今天先做什么？",
  "layout": ["header", "input", "history", "status", "keys"],
  "compact": true,
  "inputRows": 4,
  "labels": {"user": "我", "assistant": "助手", "tool": "动作"},
  "theme": {"accent": "#73DACA", "panel": "#20283B"},
  "sidebar": {"side": "left", "width": 24, "minColumns": 90, "fields": ["project", "model", "activity", "clock"]},
  "bindings": {"F2": "history", "F5": "follow"}
}
```

- `layout` 从上至下排列。五个区域各出现一次。输入行数还受窗口高度限制。窄屏自动收起侧栏。
- 颜色采用 `#RRGGBB`。键名、欢迎页和两套示例见 [默认](../ui/nil-default/skill.json)、[聚焦](../ui/nil-focus/skill.json)。v0.6 只含提示符与欢迎语的旧清单仍可加载。
- 可重新绑定 F2–F5 和 F7–F11，允许的动作有 `history`、`thinking`、`tools`、`follow`、`pageUp`、`pageDown`、`commands`、`lineBreak`。F6、F12 和安全提示由核心保留。不能用配置发起命令或代替用户同意。
- 状态挂件用 `/skills new my-clock widget` 创建，或在新建菜单选“挂件”。`ui` 示例为 `{"apiVersion":1,"role":"widget","slot":"status","title":"时间","field":"clock"}`。可以用 `text` 替换 `field` 显示固定文字。也可以展示 `project`、`model`、`thinking`、`activity`、`queue`、`session` 或 `usage`。应用后用 `/skills pin my-clock P0` 固定。小窗口会限制可见状态栏内容。

## 可选的原生渲染程序

仅对确认来源、已检查实现的本机程序使用。**原生界面拥有当前用户权限，可以看到普通屏幕内容，包括未发送的草稿。** 管道协议限制 Nil 接受的结果，不构成操作系统隔离。登录、密钥输入、信任确认、管理菜单和应急操作由核心处理。不要把密钥当普通消息输入。

构建时在 [CMake 配置命令](../CONTRIBUTING.md) 末尾加 `-DNIL_UI_EXAMPLE=ON`，然后重新构建。示例源码见 [Pulse](../examples/ui-pulse/pulse.cpp)。在已信任的测试项目内，用以下命令操作。导入路径替换为实际绝对路径。

```text
/skills import "D:\Projects\Nil\build\examples\ui-pulse"
/skills check ui-pulse
/skills apply ui-pulse
/ui run ui-pulse
```

F4 切换示例状态栏，F12 停止外部绘制并退回应急布局。仅预览或应用草稿不启动程序。`/ui run` 表示允许当前版本运行并在下次受信任的全屏会话中加载。改版前先切换到其他界面，应用新版本后需要重新授权。执行程序的普通 `/ui <ID>` 切换会被拒绝。

### 本机协议 v1

标准输入输出使用 UTF-8 JSON，每次一行，请及时刷新输出。第一条 `open` 携带 `protocol`、`id`、`revision` 和 `seq`。返回相同的 `seq` 和 `protocol: 1`。随后由核心发送 `snapshot` 或 `patch`。第一次试绘用合成数据，`trial` 为真。

帧含 `width`、`height`、`cursor`、`running`、`model`、`rows`、`keys` 和序号。`rows` 是从 0 开始的行号与纯文本对。快照替换全部行，增量只给变化行。只有显式绑定为 `native` 的功能键编号会发给渲染器。返回示例为 `{"seq":2,"draw":[{"row":0,"text":"Pulse","style":"accent"}]}`。可附加 `cursor` 坐标。每次返回的覆盖行以当前基础画面为准，未覆盖行保留原样；核心保留原生程序提示和紧急按键。

启动握手、试绘和正常帧分别限时 1500、1200 和 180 毫秒。请求与响应各限 1 MiB。失效、越界、控制字符、非绘制动作或错误帧号会触发拒绝或回退。外部进程错过时限会被终止。不要在逐帧回调里执行网络或构建任务。

## 恢复

正常界面无法使用时，在终端运行 `nil --safe`。它以逐行方式启动，跳过界面和其他 Skill 自动加载。确认项目后输入 `/ui reset`，用 `/quit` 退出，重新运行 `nil`。在管理器里检查损坏版本，选择能通过验证的提交回滚。不要为恢复界面删除整个 `data`。
