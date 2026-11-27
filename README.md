# EntryEvo CarPlay Guidance

面向 2022 MINI F54（EntryNav2／EntryEvo、原厂 6WB 液晶仪表、原厂 HUD、无线 CarPlay）的个人非商业研发工程。

> **重要限制：本项目目前仅支持原厂抬头显示（HUD，`82/00`），不可在仪表（6WB 液晶仪表 / `82/02` / FPK）上运行。**
> 请勿在无 HUD 的车辆上部署或尝试向仪表通道输出，当前版本已明确屏蔽仪表输出。

## 实车已验证功能（2022 MINI F54 EntryNav2 HUD）

- **CarPlay iAP2 RGD 实时导航接入**：通过无损 `LD_PRELOAD` Hook（`libentryevo_guidance.so`）拦截并解析 Apple 地图 / CarPlay 导航数据（转向、距离、单位、将要驶入路名、`0x5204` 车道信息）。
- **原厂风格 HUD 矢量渲染**：通过独立进程 `entryevo-guidance-forwarder` 走 MOST Packetizer（`channel=2` + `vmostMostPacketizerFlush`）输出至 `82/00` HUDTerminal：
  - 原厂三层路口略缩图（外圈高亮镶边 + 灰底路面 + 白色行驶箭头，支持环岛与多岔路口）
  - 左侧原厂竖直胶囊接近倒数条（500m 内平滑缩减）
  - 底部多车道指引箭头（推荐车道亮白、非推荐车道暗灰）
  - 原生调色板索引 `5`（白天自动显示原厂黄绿色，夜间随仪表灯光自动切换为琥珀橙色）
- **无损常驻安装**：位于 [`dist/entryevo-guidance-persist/`](dist/entryevo-guidance-persist/)，复用原厂 `/opt/app/cisu` `UpdateLayer1` 叠层，不修改只读系统分区，支持一键禁用与完整卸载回滚。

---

## 早期研发记录（Phase 14–20）

以下为早期离线骨架与实车只读调研阶段的完整历史记录。当前目标仅限于 Apple 地图导航的转向、距离、路名与车道指引，始终拒绝 `82/02` 仪表输出，不执行任何 NBT Evo 安装器。

## 当前进度

已完成同一车机的四组实车只读采集：原厂基线、CarPlay 待机、Apple 地图导航、原厂导航引导。已确认 EntryEvo 使用 Linux ARMv7，CarPlay 走 Cinemo／NmeIAP2，原厂导航存在 `HUD_Terminal` 与 RIC 输出接口。

已新增本机只读 RGD 客户端骨架：Start／Stop 仅解析消息体中的组件参数 TLV；Update／ManeuverUpdate 接收已经由 SDK 解码的主机结构，深拷贝后校验组件 ID 与声明容量，并可打印所有字段的原始值。它既不是完整 iAP2 链路帧解析器，也不猜测 Update／ManeuverUpdate 的原始 TLV 标签。

Start／Stop 本身是 accessory 向 iPhone 发出的请求；本机骨架不发送这些请求，也不会自行诱导 iPhone 发出导航数据。后续实车验证需要另行评估 Group 30 声明、组件 ID 冲突、Start 请求以及 iPhone 的实际响应，通过后才考虑 HUD 输出实验。

## Phase 14：CarPlay 获取与 F54 输出的混合路线

已固定保存并离线评审 `EntryNav2-CarPlay-Cluster` 提交 `ffee205de7e48e8f72d490932660980b35f077a2`。其 RGD 解析器本机测试为 75 项通过，ASan／UBSan 补跑同为 75 项通过；macOS 上未进行 LeakSanitizer 检查。该项目作者在 BMW G21／EntryNav2／DKOMBI2 上报告方向、距离和路名可用，但这属于上游实车结果，不是本车验证结果。

本车固件反汇编独立确认了 `NmeArray` 布局、Encode／Decode／Send 签名，以及 `Start(iap, int32 count, const uint16_t *ids)`。上游默认 Start 虚表槽位 67、内部实现偏移 `0x1897c0` 与本车完全吻合。该静态匹配很有价值，但不等于已经证明 Hook、对象生命周期或 Start 调用在本车安全。

上游 Shim 暂不能直接安装：静态审计发现重连后陈旧 IAP 指针风险、UDP 长度可能越过栈缓冲区、Identify 旧缓冲区泄漏、重建声明不够 fail-closed，以及线程同步和文本截断等问题。不得运行其部署、持久化或主动配置脚本；75 项解析测试不能替代整套运行时安全验证。

F54 输出端优先参考 `nbtevo-carplay-advanced` 已有 MINI F54 实车记录的 MOST `HUDTerminal` 路线，而不是照搬新项目的 G21 SOME／IP 输出。其 F54 记录包括 82／00 HUD、82／02 仪表终端、120×72 图片缓冲区及从原厂导航学习 handles 的机制。QNX DSI 客户端与 Hook 不能二进制移植到 EntryEvo Linux；需要单独实现或适配传输层。`EntryNav2-Android-Auto` 的 F 系 MOST 模型测试也已通过，但上游明确说明其 F 系输出尚未实车验证，F52／F30 尺寸不能作为本车证据。

推荐架构为：新项目的声明／Start／Decode 知识 → 自有、会话安全的导航状态模型 → NBT 项目的 F54 MOST 协议与布局参考 → EntryEvo 可用的 MOST 传输。后续先完成不碰车机的适配骨架和重连、缓冲区、布局识别回归测试；任何临时实车声明、Start、接收日志或 MOST 输出阶段均需另行明确同意，当前不执行。

详细评审见 `analysis/20261123-160608-04-cinemo-core/phase-14-entrynav2-cluster-reference-review.txt`。本车 Group 30 仍为 `UNVERIFIED`，尚未进行 Hook、Start、MOST 或 HUD 实验，当前仍没有可安装的车机程序。

## Phase 15：EntryNav2 骨干下的 F54 离线适配骨架

已新增 `src/acquisition_session.*`：每次 outgoing Identify 都创建新的会话代际，并重置声明、接受、认证和订阅状态。旧代际不能订阅、注入数据或结束新会话；只有实际绘制输出的代际可以清理自己的画面。该模块不保存 Cinemo／IAP 指针，真实对象所有权和线程停止／join 仍须由后续进程集成证明。

已新增 `src/guidance_datagram.*`：替代上游 `snprintf` 长度直接用于 `sendto` 的危险模式。编码结果显式受容量限制，必填字段不完整则整体失败，可选字段不完整则整个省略；文本使用可反转义，UTF‑8 按完整码点截断，并校验数字范围、重复字段、非法转义和分隔符注入。该格式属于新适配层，不宣称与未实现相同解码规则的上游接收器直接兼容。

已新增 `src/f54_hud.*`：根据原厂 `FrameAddItem` 角色学习 handles，支持图片优先和文本优先两类帧；结合 C04 形式与图片尺寸识别布局。只有完整且不重复的 handles、handle-only C04 和 120×72 证据一致时，才启用 MINI F54 的 `(35,15)–(85,65)` 输出模型。BMW 6WB、未知尺寸、证据冲突或缺失均关闭输出。`F54FrameSink` 只生成带会话代际的传输中立显示帧，并不是 HUDTerminal 报文编码器或真实 MOST 客户端。

输出门控已覆盖旧会话拒绝、所有权清理、原厂导航优先、布局禁用和发送失败重试。`make check` 全部通过；新增两个测试组也分别通过 ASan／UBSan，macOS 上仍未进行 LeakSanitizer 检查。最终日志为 `analysis/20261123-160608-04-cinemo-core/phase-15-final-test.txt`，阶段说明为同目录 `phase-15-f54-offline-adapter.txt`。

本阶段没有修改上游 Shim，没有实现真实 Cinemo Hook、Identify 缓冲区所有权、工作线程 join、CinemoCreateIAP 状态检查或 EntryEvo MOST 传输；也没有连接车机、发送 Start 或 HUD 数据。下一阶段仍先离线完成上游解析器到会话模型的合成报文适配，以及严格 Identify 重建／所有权测试。

## Phase 16：RGD→F54 合成链路与严格 Identify 重建

已新增 `src/rgd_guidance_adapter.*`，将固定上游提交的 `iap2_rgd.c` 作为解析依赖接入会话模型。输入严格限定为 `0x5201`／`0x5202` 参数 payload，而不是完整链路帧；在进入上游解析器前检查完整 TLV 边界、已知字段长度与重复字段、UTF‑8、嵌入 NUL 和固定缓冲区上限。`0x5202` 只按索引缓存，`0x5201` 必须指定当前转向后才生成显示状态，不回退到最近一条转向；路线结束和会话重连都会清除模型及缓存。

合成端到端测试已覆盖中文路名、米／十分位公里显示、下一转向、路线结束清屏、旧代际隔离、异常报文与全部截断前缀，并将结果送入 Phase 15 的 F54 抽象输出帧。这里的 F54 输出仍是传输中立模型，不是真实 MOST／HUD 报文。

已新增 `src/identify_rgd_builder.*`：以独立拥有的输出重建 `IdentificationInformation`，补齐 `0x0006`／`0x0007` 中的 RGD 消息声明和 Group 30。已有 Group 30 必须与上游构造器生成的预期声明逐字节一致；重复、冲突、畸形 TLV、错误帧长度、尾随字节和容量不足均整体失败并返回空结果，源报文不被修改或释放。该接口只构造本机字节，不修改 Cinemo 内存，也不发送 Identify 或 Start。

`make check`、两组新增测试的 ASan／UBSan 均已通过；macOS 上未进行 LeakSanitizer 检查。最终日志为 `analysis/20261123-160608-04-cinemo-core/phase-16-final-test.txt`，阶段说明为同目录 `phase-16-rgd-f54-and-identify.txt`。真实 Cinemo Hook／内存替换、可 join 工作线程、`NmeArray` 原生所有权、MOST 传输和实车显示仍未实现或验证。

## Phase 17：NmeArray 所有权与可 join 原生工作线程

已新增 `src/nme_array_owner.*`：适配器强制要求同一原生分配域的匹配函数，不静默使用猜测的 `malloc/free` 默认值；只有严格 Identify 重建和新缓冲区分配都成功后才执行单向交接，旧缓冲区仅释放一次。已声明、畸形输入、非法数组视图、容量不足或分配失败均不改写原数组。该模块是主机侧语义模型，不是 ARM32 ABI 强制转换，也没有直接调用真实 Cinemo 分配器。Phase 18 已从本车反汇编确认 `NmeAllocator` 与后续 Encode／析构路径使用 `malloc/realloc/free`，但真实 Hook 后的生命周期仍未实车验证。

已新增 `src/joinable_native_worker.*` 与 `src/native_subscription_pump.*`：工作线程不再 detach；停止信号可唤醒长时间等待，join 会等待正在执行的原生调用返回，析构自动停止并 join。回调异常被限制在线程边界内，self‑join 在不获取生命周期锁的情况下拒绝，避免与外部 join 形成锁竞争。订阅泵每次尝试都取得独立的原生对象租约，不跨代际缓存 IAP 裸指针；原生调用返回值仅被记录，不能当作 iPhone 已开始导航的证明，订阅完成标记仍受会话代际检查。

主机测试覆盖旧缓冲区释放次数、分配失败回滚、重连期间调用、租约保活、重试退避、回调异常、停止时正在执行的调用、析构清理和重复启动；self‑join 测试曾发现生命周期锁竞争，修复后保留回归。两组测试连续重复 50 轮通过，`make check` 与 ASan／UBSan 均通过；macOS 上未进行 LeakSanitizer 检查。最终日志为 `analysis/20261123-160608-04-cinemo-core/phase-17-final-test.txt`，阶段说明为同目录 `phase-17-native-lifetime.txt`。

Phase 17 当时尚未实现真实原生会话管理器、CinemoCreateIAP 状态检查或 Hook，也没有连接车机、发送 Start、写车机或输出 HUD。其“真实分配域尚未证明”和“会话管理器尚未实现”的历史口径已由 Phase 18 的静态证据和主机侧实现更新，但不代表真实 Hook 已验证。

## Phase 18：最小候选核心与线程安全原生会话管理

本车 `libNmeBaseClasses` 反汇编确认：`NmeAllocator::Malloc`（`0xa093c`）、`Free`（`0xa0944`）、`Realloc`（`0xa094c`）分别直达对应 C 库 PLT；`NmeIAP2Message::Encode` 在 `0x15bb70–0x15bb88` 对数组数据 `realloc` 并回写指针和容量；`NmeIAP2MessageGroup` 的 Delete／析构路径对参数数组和嵌套数据调用 `free`。这支持替换缓冲区与后续 `realloc/free` 的分配域兼容性，但不是实车 Hook 生命周期证明。

已新增 `src/native_session_manager.*`：按真实 `CinemoCreateIAP` 的整数状态语义登记对象，只有状态为 0 且输出非空才成功；无效参数返回静态证据值 11。管理器分配全局单调代际，创建新对象或新 Identify 立即使旧租约失效；每次 Start 持有租约，旧对象延迟到最后一个租约结束后才经过 release 边界释放。teardown 拒绝新工作、等待进行中调用并可重复执行。不同 IAP 对象不会再从相同代际 1 开始。

已新增 `src/guidance_candidate.*`，串起严格 Identify → 会话管理／订阅泵 → RGD 适配 → F54 抽象输出。四级模式为：默认 `kObserveOnly`（不声明、不 Start、不输出）、`kDeclareOnly`、`kReceiveOnly`（声明＋Start，无 HUD）、`kHudOutput`（另需有效 F54 布局和 sink）。仅接受精确的 `0x40 0x40` 会话消息体，处理 `0x1d02／0x1d03／0xaa05／0x5201／0x5202`，明确忽略 `0x5204`。同一 IAP 连续 Identify 只重置导航代际，不错误释放原生对象；Create 失败、无原生会话或分配失败均不改写源 Identify。

`make check` 全部通过；会话管理器与候选核心分别通过 ASan／UBSan，普通模式重复 50 轮、Sanitizer 模式重复 10 轮通过。macOS 上未启用 LeakSanitizer，也未进行 ThreadSanitizer 或真实 Cinemo 验证。日志为 `phase-18-final-test.txt`、`phase-18-sanitizer.txt`、`phase-18-repeat-test.txt`，阶段说明为 `phase-18-minimal-guidance-candidate.txt`，均位于 `analysis/20261123-160608-04-cinemo-core/`。

**Phase 18 当时完成的是最小候选核心，尚不是可安装程序。** 该阶段列出的真实符号 Hook、ARM32 NmeArray 视图、Cinemo vtable 接入、ARMv7 Linux 构建、真实 MOST 传输和 HUDTerminal 编码缺口，已由 Phase 19 补齐代码与主机测试，但不代表实车验证完成。

## Phase 19：真实 Hook、EntryEvo MOST 与临时四级试装包

已新增真实 `CinemoCreateIAP`、Encode、Decode 符号 interposition、ARM32 NmeArray 视图和 Cinemo vtable 接入，并以 Zig `0.17.1` 构建 `arm-linux-gnueabihf.2.17` 目标库。Cinemo 回调线程只保留最新显示帧；独立可 join 的 MOST 工作线程负责传输和最长约 1800 ms 的所有权清屏窗口，回调异常不会进入原厂进程。

已新增 `src/entryevo_vmost.*`、`src/f54_most.*`、`src/f54_most_controller.*`、`src/f54_most_sink.*`：使用 EntryEvo 自有 `libvmostclient`／`vmostd`，实现 Registry／C04 探测、handles 学习、ACK 与超时、原厂导航优先和失败关闭。只允许 `82/00`，拒绝 `82/02`；F54 C04 只接受两字节 handle，扩展形式被接受时会禁用输出。HUD 模式先以无绘制所有权的 Clear 触发布局探测，避免布局与首帧互相等待。

候选包位于 `dist/entryevo-guidance-candidate/`。电脑端 `deploy.sh` 校验 SHA-256 后上传至 `/tmp/entryevo-guidance/`，车机端通过 `/run/systemd/system/CARPLAY.service.d/zz-entryevo-guidance.conf` 临时激活 `observe`、`declare`、`receive`、`hud`。后三级分别需要前一级的人工确认标记；启动后约 12 秒服务状态与 PID 稳定检查失败会自动恢复原厂。 rollback 删除 drop-in 和确认标记并重启未修改的原厂 CARPLAY；不替换二进制、不写持久化分区，重启也会清除临时激活。

完整 `make check`、目标 ELF 静态检查及最终候选核心／Hook 桥接 ASan／UBSan 已通过；四组 MOST 测试、Sanitizer、重复故障注入和帧替换回归通过。安装脚本另以假的 `systemctl` 覆盖默认激活、阶段门控、启动失败回退、PID 不稳定、服务异常和重复 rollback。macOS 不支持本环境的 LeakSanitizer，因此未执行该项。最终库 SHA-256 为 `4713d028a6e189bb583522e629bd89664aa07aafad40d2d2b82a0227eb08c881`。

**Phase 19 交付时是待实车验证候选，不是已验证可用版本。** 当时车辆未在线，真实 Hook 生命周期、C04、handles、HUD 显示、原厂导航优先及断连清屏均未验证。其构建假设和首次实车结果已由 Phase 20 更正。

## Phase 20：首次激活失败证据与 GLIBC 2.15 修正版

首次仅尝试 `observe`，CARPLAY 启动失败并产生两个 SIGABRT Core Dump，随后车机重启，tmpfs 中的候选文件自然清除。检查后确认原厂 CARPLAY 已恢复 `active/running`，当前进程未映射候选库；没有进入声明、Start、MOST 或 HUD 阶段，也没有产生候选运行日志。

本机读取转储和原厂服务单元后发现三个确定的部署错误：车机实际加载 `/lib/libc-2.15.so`，第一版却按 GLIBC 2.17 构建；CARPLAY 使用 `User=carplay`／`Group=carplay`，第一版库目录 `0700` 和库文件 `0600` 仅 root 可访问；车机旧版 `systemctl` 不支持 `show --value`。这些问题足以阻止候选加载，但不能把首次失败解释为真实 Hook 已通过或已执行到 Decode。

v2 将目标改为 `arm-linux-gnueabihf.2.15`，静态门禁拒绝任何高于 GLIBC 2.15 的符号版本；实际重建结果的符号版本最高为 GLIBC 2.4，并按旧版 glibc 依赖本车已有的 `librt.so.1`。库目录改为 `0755`、库文件改为 `0644`，阶段标记仍由 root 管理；PID 查询改为兼容的 `MainPID=` 输出解析，失败回退同时清理 `current-mode`。

完整 `make check`、六组安装脚本模拟和强制目标重建均通过。v2 库 SHA-256 为 `8c5e4c97894e2240407120f4ed7f3e6b9dfb8d223544e5bac59418e3a5f68ccb`，交付文件为 `dist/entryevo-guidance-candidate-v2.tar.gz`。第一版作废，不能继续部署。详细证据见 `analysis/20261123-160608-04-cinemo-core/phase20-v2-candidate.txt`。

**v2 仍须从 `observe` 开始实车验证，以上修正不代表 Hook、RGD 或 HUD 已成功。** 当前没有自动重试或持久化安装。

## 当前组成

- `tools/entryevo_readonly_survey.sh`：通过 SSH stdin 运行，只读取版本、进程、库、Socket 和导航相关字符串。
- `tools/collect_survey_macos.sh`：macOS／Linux 电脑端通用采集入口，结果只写入本机 `surveys/`。
- `tools/entryevo_oem_nav_survey.sh`：动态定位 `apnnavc`／`navistarter`，读取其可执行文件、映射库和文件描述符。
- `tools/collect_analysis_macos.sh`：复用一次 SSH 登录，完成原厂导航补采，并只读复制四个待离线分析的原厂组件到本机 `analysis/`。
- `tools/redact_survey.py`：生成脱敏副本，不覆盖原文件；自动脱敏后仍需人工检查，尤其要检查定位数据。
- `tools/entryevo_rgd_preflight_survey.sh`：窄范围只读检查 CarPlay 进程、候选配置文件和现有查询工具，并定向提取 CarPlay 文本日志中的 RGD／Identification 相关行，不转储整份日志，不调用运行时服务。
- `tools/collect_rgd_preflight_macos.sh`：执行上述预检并只在本机保存结果。
- `tools/entryevo_rgd_identification_survey.sh`：从车机现有的 CarPlay 日志只筛选 outgoing IdentificationInformation（消息 ID `0x1D01`）候选行，包含已轮换但仍保留的日志，不读取或转储其他报文。
- `tools/collect_rgd_identification_macos.sh`：通过一次 SSH 将候选行直接送入本机解析器，只保存脱敏结果，不保存原始报文。
- `tools/rgd_identification_preflight.py`：离线解析完整 IdentificationInformation 消息体中的 Group 30，检查组件 ID 与容量。
- `tools/rgd_log_identification.py`：校验 iAP2 文本报文的帧头、总长度和消息 ID，解析 Group 30，并区分“未捕获 IdentificationInformation”和“已捕获但未声明 Group 30”。
- `src/guidance_model.*`：协议无关的导航显示状态模型。
- `src/rgd_client.*`：本机只读 RGD 接收、深拷贝、校验和日志骨架；无发送、注入或 HUD 接口。
- `src/acquisition_session.*`：CarPlay 重连代际、声明／认证／订阅门控和旧会话隔离。
- `src/guidance_datagram.*`：容量受限、UTF‑8 安全且可严格解码的新适配层数据报。
- `src/f54_hud.*`：原厂 handles 学习、F54 布局证据识别、原厂导航优先和传输中立输出帧。
- `src/rgd_guidance_adapter.*`：固定上游 RGD 解析器的会话化封装、当前转向精确选择和路线状态管理。
- `src/identify_rgd_builder.*`：源缓冲区独立的严格 Identify 声明重建，不触碰 Cinemo 或车机。
- `src/nme_array_owner.*`：显式原生分配域、Identify 缓冲区单向所有权交接和失败不改写契约。
- `src/joinable_native_worker.*`：可唤醒停止、等待进行中调用、可重复 join 的无线程 detach 工作器。
- `src/native_subscription_pump.*`：按次获取原生对象租约、带退避且受代际约束的订阅策略。
- `src/native_session_manager.*`：原生 Create 状态检查、全局代际、线程安全 Start 租约、延迟释放与 teardown 等待。
- `src/guidance_candidate.*`：默认关闭、仅声明、接收无 HUD、HUD 抽象输出四级最小候选编排。
- `abi/cinemo_rgd_*`：已还原 ARM32 内存前缀与 IdentificationInformation Group 30 的主机侧参考模型。
- `tests/rgd_client_test.cpp`：四类事件、异常 TLV、组件匹配、容量边界和深拷贝模拟测试。
- `tests/acquisition_safety_test.cpp`、`tests/f54_adapter_test.cpp`：重连、缓冲区、非法输入、布局冲突、输出所有权和失败重试回归。
- `tests/rgd_f54_end_to_end_test.cpp`：合成 RGD 到 F54 抽象帧、中文文本、路线结束、重连和截断输入端到端回归。
- `tests/identify_rebuild_test.cpp`：Identify 声明幂等、源所有权、Group 30 冲突、异常 TLV、容量和截断输入回归。
- `tests/nme_array_owner_test.cpp`：原生分配域、旧缓冲区单次释放、幂等和失败不改写回归。
- `tests/native_worker_test.cpp`：租约保活、重连、退避、停止／join、析构、异常与 self‑join 并发回归。
- `tests/native_session_manager_test.cpp`：Create 失败、跨对象代际、延迟释放、teardown 与析构竞态回归。
- `tests/guidance_candidate_test.cpp`：四级模式、合成中文导航、失败关闭、连续 Identify、异常帧与停止回归。
- `reference/`：三个上游项目的本地只读参考源码；分别覆盖 EntryEvo CarPlay RGD 获取、EntryEvo MOST 传输模型，以及已有 MINI F54 实车证据的 NBT Evo MOST HUD 输出。

## 电脑端验证

无需 CMake：

```sh
make check
```

## IdentificationInformation 实车结果与当前阻塞

最终采集已经取得一条真实的 outgoing IdentificationInformation（`0x1D01`），但 Cinemo 日志只记录了声明长度 780 字节消息体中的前 637 字节，截断发生在 Group 10。完整前缀中没有 Group 30，因此当前状态仍为 `UNVERIFIED`，不能据此判断“不支持 RGD”。继续重连 CarPlay 无法补回未记录的尾部，不再要求重复采集。

随后从 `libNmeSDK.so` 的 ELF32 `PT_LOAD` 段中提取了内嵌 `cinemo_mm.xml` 和语言资源。两者均没有 RGD／RouteGuidance 声明；前者是多媒体索引类、字段和层级配置，不是当前 CarPlay 会话的组件声明。这排除了一个静态检查盲点，但仍不能替代活动 metapool 证据。

详细证据见 `analysis/20261123-160608-04-cinemo-core/phase-12-runtime-evidence-boundary.txt`。后续离线评审已经否决“独立 `NmeClient` 附着活动会话”的假设：`NmeCreateClient` 直接创建新引擎对象，命令 88／92 只能查询该新客户端，不能据此回答当前 CarPlay 会话是否声明 RGD。

与此同时，在原厂 IAP Open 路径中确认了对当前 IAP 实例 metapool 的 `NmeDumpMetapool` 调用。空调用会遍历全部条目，但只在 `CinemoIAPEAPAnnounce` 为 VERBOSE 时进入 Cinemo 日志；不能为制造证据而修改日志级别或重启 CarPlay。完整评审见 `analysis/20261123-160608-04-cinemo-core/phase-13-existing-metapool-log-review.txt`。

已准备 `tools/entryevo_rgd_metapool_log_survey.sh`、`tools/collect_rgd_metapool_log_macos.sh` 和 `tools/rgd_log_metapool.py`：只补扫现存 CarPlay 日志中的转储头及六个 RGD 字段，每文件最多输出 500 条窄匹配，不等待、不重连、不调用活动 metapool；电脑端只保存脱敏结论，不保存原始匹配行。组件 ID 仅在 `title=0` 时取 `index`，禁止跨文件或跨转储拼合字段。

**该阶段仅完成工具与离线测试，未执行实车补扫，Group 30 仍为 `UNVERIFIED`。** Phase 14 已确定新的混合研发路线，当前不再把这项补扫作为下一步或前置条件。以下仅保留历史只读工具的手动用法，不代表建议现在执行：

```sh
sh tools/collect_rgd_metapool_log_macos.sh root@169.254.1.0 08-rgd-metapool-existing-logs
```

若现存日志仍没有可用转储，结论继续保持 `UNVERIFIED`；当前没有已证明可行的非侵入式活动 metapool 查询路线，不得通过改级别、重启、注入或新建独立引擎绕过。当前不执行 Start、Hook／注入、写车机或 HUD 输出。

资源提取工具为 `tools/extract_elf32_resource.py`，仅处理本机 ELF32 little-endian 文件；提取出的原厂资源与二进制一样，只保留本机个人研究，不公开分享。

## TLV 格式纠错

EntryEvo 的 `NmeIAP2MessageGroup::AddGroup` 反汇编确认参数编码为 `uint16 total_length / uint16 parameter_id / payload`，其中总长度包含 4 字节头，多字节整数均为大端。此前长度与 ID 顺序相反的离线模型已统一纠正，覆盖 IdentificationInformation 和 Start／Stop；合成报文、边界与异常输入测试已加入回归。该结果不等于任何实车 Start 请求已经验证。

若后续另行取得完整 IdentificationInformation 消息体，可离线执行：

```sh
python3 tools/rgd_identification_preflight.py --hex '<完整消息体十六进制>' --candidate-id 0x0f0e
```

`0x0f0e` 仅是命令示例，不是 EntryEvo 固定值或生产推荐值。自动冲突检查覆盖消息中的 Group 30；其他已知占用 ID 需通过重复的 `--occupied-id` 参数显式提供。返回码 `0` 表示解析及候选检查通过，`1` 表示候选冲突，`2` 表示输入错误，`3` 表示输入中没有 Group 30、证据仍不足。

## 第一轮采集（已完成）

车辆静止，不要边驾驶边操作 Shell。不要运行任何 `carplay-advanced.sh install`，也不要执行 EntryNav2 Android Auto 安装步骤。

通用采集命令为：

```sh
sh tools/collect_survey_macos.sh root@169.254.1.0 00-stock
```

四种状态名分别为 `00-stock`、`01-carplay-idle`、`02-apple-maps-nav`、`03-oem-nav`。原始结果保存在电脑端 `surveys/`，可能包含车辆标识、无线连接信息或精确位置，不应直接分享。

## 第二轮原厂导航补采与组件复制

在原厂导航正在引导、仪表／HUD 确实显示导航信息时执行：

```sh
sh tools/collect_analysis_macos.sh root@169.254.1.0 03-oem-nav-detail
```

脚本只为本次分析读取车机文件，不修改车机；所有结果和 SHA-256 清单写入本机带时间戳的 `analysis/` 子目录。原厂二进制仅用于本车个人研究，不提交到参考仓库，也不公开分享。

当前工具不连接仪表服务、不发送 HUD 数据、不清屏、不改编码、不写车机文件。后续是否进入 Hook 或输出实验，要根据离线分析结果另行评估。

## 许可与限制

参考项目均为 PolyForm Noncommercial 1.0.0；个人研究、实验和非商业修改属于许可范围。后续若复制或改写其代码，需要保留对应许可和 Required Notice。详见 `THIRD_PARTY_NOTICES.md` 与 `reference/` 中各上游文件。
