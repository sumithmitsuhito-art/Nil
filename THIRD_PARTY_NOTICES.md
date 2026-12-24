# Third-party notices ／ 第三方声明

## 源码仓库的许可范围

[MIT](LICENSE) 适用于 Nil 的原创代码、测试和文档。第三方文件保留各自版权声明及许可证。Nil 独立开发，未取得任何第三方品牌授权，也不代表下列项目或服务。

| 组件 | 来源与版本 | 本仓库如何使用 |
|---|---|---|
| JSON for Modern C++ | [nlohmann/json v3.11.3](https://github.com/nlohmann/json/tree/v3.11.3)，Niels Lohmann 及贡献者 | 仓库包含 [json.hpp](third_party/nlohmann/json.hpp) 和上游 [MIT 许可](third_party/nlohmann/LICENSE.MIT)。分发包含它的程序时也应随附该声明 |
| Git for Windows | [源码与发行版](https://github.com/git-for-windows/git)，[打包工程](https://github.com/git-for-windows/build-extra) | 构建时从使用者提供的本地发行目录准备独立运行副本。仓库不含该发行目录。Git 主体见 [COPYING](https://github.com/git-for-windows/git/blob/main/COPYING)，主要采用 GPL-2.0，个别文件另有声明 |
| GNU Bash | [GNU Bash](https://www.gnu.org/software/bash/)，随 Git for Windows 提供 | 由 Nil 启动为独立进程。开发验证使用的 Bash 5.3.9 标明 GPL-3.0-or-later，实际分发须以所用版本的许可为准 |
| MSYS2 与运行组件 | [MSYS2](https://www.msys2.org/)、[Git for Windows 技术概览](https://gitforwindows.org/Technical-overview) | Git for Windows 还包含其他程序、库、文档及数据。每项许可可能不同，不能用单一 Git 许可证代替所有组件的声明 |

版本说明仅针对开发验证环境。构建变量 `NIL_GIT_SOURCE` 决定实际复制的内容。构建工具、系统库和 Windows SDK 也有各自的使用及再分发条款。

## 设计参考与在线服务

[Pi](https://github.com/earendil-works/pi) 与 [DeepSeek Harness](https://github.com/deepseek-ai/deepseek-harness) 是产品行为和设计参考。其本地检出目录不作为源码依赖发布。若以后直接复制代码、资源或文档，应先核对具体版本和文件许可并保留所需声明。DeepSeek 在线服务依其自身条款使用，MIT 许可不包含模型访问权、API Key 或服务额度。

## 将来分发 Windows 二进制前

当前发布范围仅为 Git 仓库源码。Nil 采用单独启动程序的方式调用 Git 和 Bash。独立作品的聚合与将 GPL 代码纳入同一作品是不同的许可问题。当前 MIT 选择基于这种边界；如改为链接、嵌入或改编第三方实现，需要重新评估。

1. **先确定交付物。** 只发布 Nil 时随附本项目许可与 nlohmann/json 声明。若同时提供 `runtime/git`，先记录完整文件清单、准确组件版本、上游来源、构建方式和修改记录。不要使用日常操作的运行目录。
2. **逐组件保留许可。** 核对 Git、Bash、MSYS2、MinGW、终端工具、DLL 等，随附适用的完整许可、版权、免责声明及修改通知。不能只复制 Git 的 `LICENSE.txt`。
3. **落实对应源码义务。** 为每个有要求的二进制准备相匹配的完整对应源码、补丁及构建和安装脚本。采用适用版本允许的方式提供。在线发布时，一个便于核验的做法是在同一下载位置并列提供版本匹配的源码归档和说明。普通上游首页或最新版下载链接不能证明这一点。
4. **发布前复查。** 核对适用的 [GPLv2 第 2、3 节](https://spdx.org/licenses/GPL-2.0-only.html)、[GPLv3 第 5、6 节](https://spdx.org/licenses/GPL-3.0-or-later.html) 及其他组件条款。清单和对应源码未准备好时只提供源码构建说明，不上传整套运行包。
5. **排除用户内容。** 不含 `data/`、密钥、Git 个人配置、代理、历史、测试产物或任何工作区文件。当前构建步骤只负责准备本地运行环境，不自动生成经过合规复核的发行包。
