# 言舟 · YANVY

[官方产品页 / Official website](https://ideorin.com/software/yanvy/) · [使用教程：修正一个经常打错的常用词](https://ideorin.com/help/yanvy/)

**免费、开源、离线优先的五笔与拼音输入法。**

<img src="assets/brand/yanvy-icon-256.png" alt="YANVY 图标" width="128" height="128">

让文字顺畅落下，让表达有自己的空间。

## 当前阶段

处于维护阶段：处理缺陷、安全、无障碍与兼容性更新。各版本变化见 [更新记录](CHANGELOG.md)。

**Windows 11 x64 正式版 0.2.3**

[下载 0.2.3 安装包](https://github.com/fengyuan0601-prog/yanvy-ime/releases/download/v0.2.3/YANVY-0.2.3-windows-x64-setup.exe) · [对应源码、校验与验证记录](https://github.com/fengyuan0601-prog/yanvy-ime/releases/tag/v0.2.3)

0.2.3 是全面审计后的收尾版本：修复候选错位、学习文件损坏时的回退、设置多开覆盖等问题；本地学习可选覆盖普通输入框；新增“单按 Shift 切换中英”选项；候选窗更紧凑，并支持读屏软件、高对比度和 Windows 文字大小。

0.2.2 在设置中加入本地词句总览和原位编辑。保存后保留搜索、筛选和列表位置，词句继续在本机加密保存。

0.2.0 支持本地词频、整句记忆和手动短语。应用确认上屏后才学习词句，默认关闭，数据在本机加密保存。使用方法及范围见 [本地词句学习](docs/LOCAL-LEARNING.md)。

**上一正式版 0.1.6 的安装权限修复。** [0.1.6 安装包](https://github.com/fengyuan0601-prog/yanvy-ime/releases/download/v0.1.6/YANVY-0.1.6-windows-x64-setup.exe) · [对应源码、校验与验证摘要](https://github.com/fengyuan0601-prog/yanvy-ime/releases/tag/v0.1.6)。处理意外继承管理员权限的启动环境，补充明确的阶段、进程/桌面权限与 UAC 本机诊断。发行源码的 Windows/Linux Actions 已实际通过，本机最终包窗口与词库准备、同包重用、安全清理通过。另一台设备的具体权限来源与安装结果仍待确认；关闭 UAC 的全管理员桌面无法提供普通用户环境，软件会在写入前说明限制。见 [安装修复记录](docs/INSTALLER-0.1.6.md)。

沿用 0.1.5 已获用户认可的设置、安装与候选界面。0.1.5 的本机 74 项文件和用户总体确认继续作为历史验收保留，见 [正式交付确认](docs/RELEASE-0.1.5-ACCEPTANCE.md) 与 [界面记录](docs/UI-0.1.5.md)；不能替代 0.1.6 的目标设备验收。

面向 Windows 11 x64 桌面，支持五笔86、全拼、小鹤双拼、自然码双拼和微软双拼，随包提供 x64/x86 TSF 组件。可选本地词库位置，系统程序安装在受保护目录，设置和缓存单独保存。0.2.1 已在 Windows 11 实机验证预发行升级、应用保持打开时卸载、立即重装、重启清理和本地词句保留。安装包未签名，尚无 Android 或 iPhone 安装包。

| 能力 | 当前状态 |
| --- | --- |
| 名称与图标 | 沿用言舟 · YANVY 和现有图标 |
| 产品规划与开发路线 | 见 `docs/PRD.md`、`docs/ROADMAP.md` |
| 原生 C++ / librime 核心 | 已实现；当前 Linux 构建 42 项集成检查通过 |
| 五笔86、全拼与三种双拼候选、提交 | 已实现；本轮 Windows 核心 68 PASS、1 SKIP，原始 Linux 报告另行保留 |
| 默认不学习与配置保护 | 本轮功能与反例检查通过；原两项绕过及相邻缓存入口已独立复核 |
| Windows 系统输入法 / 安装包 | 0.2.3 正式版。验证范围见该版本发行页的验证记录 |
| Android / iOS 原生键盘 | 后续阶段 |
| 本地词频、词句记忆、手动短语 | 0.2.0 支持，默认关闭，见本地学习说明 |
| 九宫格、成熟整句纠错 | 后续阶段，不属于当前核心已验证功能 |
| GitHub 官方仓库 | 已公开 [fengyuan0601-prog/yanvy-ime](https://github.com/fengyuan0601-prog/yanvy-ime)，[发行页](https://github.com/fengyuan0601-prog/yanvy-ime/releases) |

远程源码以官方仓库 `main` 的实际内容为准；CI 结果以 [GitHub Actions](https://github.com/fengyuan0601-prog/yanvy-ime/actions) 的实际运行记录为准。上面的42项来自原始 Linux 报告；GitHub Linux/Windows CI 的通过记录和实际边界另见发布与 Windows 接续记录。

Windows 新安装默认全拼；安装向导和设置中可选择其他方案。开发诊断程序初始使用五笔86。五笔98、新世纪方案按后续需求与许可核查分别加入。

## 产品原则

- 官方发行版免费使用、无广告，不要求登录。
- 输入转换和候选生成在本机完成，不上传输入内容，不做行为追踪。
- 默认不学习。0.2.0 可自愿开启本地词句学习，保存词句、编码与聚合次数，不保存逐键或按时间排列的输入历史，不上传。
- 不加入广告、遥测、自动崩溃上传、云候选、后台剪贴板历史或运行期词库下载。
- 自愿赞助支持维护，不影响功能和更新资格；赞助入口在 GitHub/官网核实后配置。
- 一念开物 · IDEORIN 作为开发者品牌在项目页和关于页署名，输入过程不插入推广。

上述是官方产品原则；当前实际实现与未验证边界见 [隐私说明](PRIVACY.md)。第三方修改版由其发布者负责。

本轮完成内容、发现后修复的问题与证据范围见 [执行记录](docs/EXECUTION-REPORT.md)。GitHub 首次上传与维护安排见 [发布说明](docs/GITHUB-PUBLISH.md)。

## 开发者快速开始

当前已验证环境：Ubuntu 24.04 / x86_64，C++17，librime 1.10.0（Ubuntu 包 `1.10.0+dfsg1-2build2`）。构建依赖下载发生在开发环境，不是输入法运行功能。

```bash
sudo apt-get update
sudo apt-get install --no-install-recommends g++ librime-dev strace
python3 scripts/build_core.py
python3 tests/test_core.py
```

若使用解包的 Rime SDK，可传 `--rime-root /path/to/sdk-root`；执行程序时按脚本提示设置动态库搜索路径。测试环境和依赖来源见 `third_party/manifest.lock.json`。

准备一组全新的隔离数据目录：

```bash
python3 scripts/stage_data.py --shared-dir /tmp/yanvy-shared --user-dir /tmp/yanvy-user
core/build/ime-core /tmp/yanvy-shared /tmp/yanvy-user
```

诊断命令示例：

```text
schema pinyin_simp
keys nihao
key space
schema wubi86
keys wqvb
key space
quit
```

诊断程序会将当前编码、候选和提交结果写到标准输出，便于验证协议。**只用合成测试文本运行演示，不输入真实密码、聊天或个人资料，不把诊断输出当作正式产品日志保存。**

## 工程结构

| 目录 | 用途 |
| --- | --- |
| `core/` | 真实 librime 原生适配器与诊断程序 |
| `schemas/` | 固定输入方案与默认无学习补丁 |
| `third_party/` | 外部词库原始文件、许可证和版本锁 |
| `tests/` | 真实引擎、持久化与配置保护验证 |
| `scripts/` | 构建、隔离部署和资源导出工具 |
| `platforms/windows/` | 原生 TSF、Win32 候选窗、受限设置、离线引擎进程与安装包 |
| `platforms/android/`、`platforms/ios/` | 后续平台范围与限制 |
| `assets/brand/` | 生成的图标母版和确定尺寸导出 |
| `docs/` | 产品、路线、命名、品牌及开发交接文件 |

## 下一批工作

继续验证已有 Windows TSF 和安装包在记事本、浏览器、微信、Office/WPS 中的输入、取消组合、切换焦点、快捷键、不同 DPI，以及升级卸载行为。不要用网页输入框或诊断 CLI 代替系统输入法交付。

完整任务在 [开发交接](docs/CODEX-HANDOFF.md)。

## Windows 使用与开发

安装、输入方案、快捷键和卸载操作见 [使用说明](platforms/windows/TESTING.txt)。Windows 构建与验证范围见 [Windows 说明](platforms/windows/README.md)；历史首次源码发布与 Actions 记录见 [发布结果](docs/PUBLISH-RESULT.md)。下载时请以官方发行页的实际版本、哈希和验证说明为准。

### 不支持的环境

当前面向 Windows 11 x64 桌面应用。言舟没有注册应用容器（AppContainer）可用的类别，安装目录也不对应用容器开放，因此开始菜单搜索、系统设置搜索框和应用商店（UWP）应用中不可用，请在这些位置使用系统输入法。言舟需要启用 UAC 并可取得普通用户桌面令牌。使用内置 Administrator 或关闭 UAC 且无法取得该令牌的账户超出支持范围。未签名安装包可能触发 SmartScreen 提示。操作细节见随包使用说明。[Windows 使用说明](platforms/windows/TESTING.txt)

## 参与与维护

主要维护者：GitHub 用户 `fengyuan0601-prog`。社区通过 Issue 和 Pull Request 参与；维护者决定官方版本方向。请先阅读 [贡献说明](CONTRIBUTING.md) 和 [安全报告说明](SECURITY.md)。

## 许可证

本仓库原创代码和文档采用 BSD-3-Clause，第三方资料保留各自许可证。**根目录许可不覆盖 `third_party/` 的上游文件，也不预先决定未来 GPL 平台前端的许可。** 见 [LICENSE](LICENSE) 和 [许可证索引](LICENSING.md)。

中文名“言舟”已检出其他软件生态中的数据库驱动用途；YANVY 也存在其他领域的使用。名称目前只是开发选定方案，未完成商标核准或域名注册。
