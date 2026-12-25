# Nil 的 DeepSeek 请求与回放

[使用手册](Usage.md) · [测试入口](../CONTRIBUTING.md) · [需求第 2 节](Nil-PRD.md)

## 模型能力

`src/models.inc` 解析[模型清单](https://api-docs.deepseek.com/zh-cn/api/list-models/)。启动读取上次的本地快照，只有用户输入 `/models refresh` 才发起 GET。刷新占用当前命令，终端仍处理取消。WinHTTP 连接固定到官方主机，禁止重定向，和对话传输共享取消、超时与限流处理。清单最多 256 KiB、128 项，校验后通过同目录树内的临时文件原子替换。不同密钥共用清单，更换账户后建议手动刷新。

- 窗口与输出限制来自 `context_window` 和 `max_output_tokens`。配置缺失时沿用内置值。窗口还要扣掉系统、工具、历史和 8,192 Token 预留。自动压缩另外预留 8,192 Token。实际消耗由服务端报告。
- 只读取 `api_capabilities.anthropic_messages`。缺失、过期或未知值不能启用增量路径。未识别的推理强度不会传给模型。刷新失败不会切换模型或端点。
- 子任务从派发时的配置快照解析模型和推理。用户固定优先。已有的写入范围、角色、超时与 Token 预算仍然适用。

## 工具变更

`src/prefix.inc` 按当前模型、权限和有效版本为[Messages 请求](https://api-docs.deepseek.com/zh-cn/guides/anthropic_api/)组装前缀。只有声明 `in-history` 和 `addition-only` 的主对话才用[延迟加载](https://api-docs.deepseek.com/zh-cn/guides/tool_calls/)。传输始终包含当前请求所需的历史，客户端没有持有服务端会话句柄。

1. 首次发送完整有效工具。P1 的短目录和已加载说明分别比较，界面和挂件不加入提示词。
2. 只增加能力时保留原先的系统文本和工具顺序。将新增工具以 `defer_loading` 追加在顶层，用历史中的 system 块发送说明与 `tool_addition`。手动载入发生在下条用户消息之前，工具自动载入发生在整组结果之后。不能分开调用和对应结果。
3. 后续请求继续声明并回放加载记录。合成的 system 块只存在进程内，不写回用户历史。工具移除、同名替换、旧说明变化、权限或模型变化、压缩、分支切换和重新启动均可触发完整重建。累计 32 个追加位置后下一次变更也重建。
4. 本地执行再次检查授权。模型在同批调用中改动了 Skill 版本后，后续自定义工具须等下一轮重新选用。若 HTTP 400 明确拒绝延迟加载且尚未开始接收模型内容，该模型在当前进程停用追加，改用完整工具表重试一次。重新刷新清单可恢复能力。不会重放已执行的工具。

## 怎样验证

`model_capabilities` 用模拟清单检查解析、过期、窗口、档位、回放和失效。

`skill_loop` 使用隔离的 Git/Bash 和模拟模型，覆盖直接制作与委派制作，检查新工具下一次可调用、旧版继续可用。

`usage_replay` 验证费用、时段、缓存、缺失用量和子任务合并。`stream_replay` 验证流开始与结束的累计值不会重复计数。

`/cache` 中的前缀信息只描述最近一次本地组装的主对话请求。实际命中依据返回的 `cache_read_input_tokens`，总输入另加 `input_tokens` 与 `cache_creation_input_tokens`。保留前缀无法保证服务端命中。真实命中率、账户可用模型与[账单](https://api-docs.deepseek.com/zh-cn/quick_start/pricing/)仍需获准后单独联网验证。
