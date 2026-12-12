# 论文写作风格规范与修改清单

> 用途：记录 `paper_draft.md` 在学术化润色阶段需要遵循的文风规则与具体替换对照，面向审稿人与课程评审视角，剥离软件工程开发日志感，聚焦**问题定义、算法机理、实验设计与科学结论**。

---

## 规则 1：剥离工程实现与实验环境细节（去“开发日志味”）

审稿人关心的是**协议/算法在网络层面的行为与评估逻辑**，而非代码仓库里的文件命名、C++ 类继承关系、构建约束或自动化脚本调用方式。

### 1.1 禁止出现仓库文件、脚本与内部路径
- **不得出现**：`.cc`、`.h`、`.py`、`.csv`、`.md` 文件名或相对路径文本（正文中不要写 `[sfa-pie-queue-disc.h](...)`、`run_experiment.py`、`dumbbell-aqm-bench.cc`、`short_flows.csv`、`elephant_flows.csv`、`summary_table.md`、`checks/experiment_evidence.py --formal` 等）。
  - *注：图表的 Markdown 图片引用 `![图题](../figures/.../*.png)` 属于排版引用，保留。*
- **改写原则**：
  - `通过 run_experiment.py 使用 5 个独立随机种子...并通过 checks/experiment_evidence.py --formal 核验` → `每组实验均在 5 个独立随机种子下重复运行并交叉核验完整性`
  - `核查原始 short_flows.csv / elephant_flows.csv` → `对实验记录的逐流明细进行统计分析`

### 1.2 禁止出现仿真器内部类名、成员变量、回调与构建细节
- **不得出现**：
  - C++ 类名与命名空间：`ns3::SfaPieQueueDisc`、`PieQueueDisc`、`QueueDiscItem`、`Ipv4QueueDiscItem`、`TcpCubic` 等代码标识符；
  - 成员变量与内部状态常量：`m_burstAllowance`、`accuProb`、`FORCED_DROP`、`UNFORCED_DROP`、`PacketClassified`、`QueryFlowCount`、`GetShortRatio`、`GetSketchMemoryBytes`、`DoEnqueue`、`DropEarly` 等；
  - 仿真器模块构建约束：`traffic-control` 仅链接 `network` 而不依赖 `internet`、`sync_ns3_mod.py` 同步构建等工程实现细节。
- **改写原则**：
  - 用标准学术术语替代代码符号（例如：`ns-3.49` 仿真平台本身在实验设置中提一句“基于 NS-3（ns-3.49）网络仿真器实现并评估”即可，不展开 C++ 类名和模块依赖）。
  - 若需要说明“不解析应用层/传输层内部缓存、仅依靠五元组哈希”，用算法语言表达（“仅基于数据包五元组计算哈希索引，不维护每流完整上下文”），不提 `QueueDiscItem::Hash` 或模块链接边界。

### 1.3 禁止出现命令行参数、配置键名、内部实验 ID 与日志标签
- **不得出现**：
  - CLI 参数/配置键：`shortFlowInterval=999`、`compMode=none`、`KThreshold`、`MaxShortRatio`、`AgingInterval`、`QueueDelayReference`、`queueSizePkts`、`numElephants`、`simDuration`、`warmup`、`drainTail`、`rngRun=1..5`、`MinRto`、`Tupdate`（正文中可用数学符号 $T_{\text{update}}$、$T_{\text{age}}$、$K$、$r_{\max}$、$\alpha_{\text{static}}$ 替代）；
  - 实验组/变体/日志内部 ID：`exp1_baseline`～`exp6_stress_flood`、`PIE_ref`、`comp_none`、`comp_static`、`comp_adaptive`、`d1_W64`、`d1_W256`、`d1_W1024`、`d3_W1024`、`SFA_no_cap`、`SFA_capped`、`ShortAsElephant`。
- **改写原则**：
  - 实验组名称统一改为可读学术命名：如“基线对比实验”“主对比实验”“阈值 $K$ 敏感性实验”“流表结构消融实验”“概率补偿机制消融实验”“短流洪泛压测”。
  - 变体名称统一用人类可读描述：如“无补偿模式”“静态补偿（$\alpha=1.15$）”“自适应补偿”“无配额限制（$r_{\max}=1.0$）”“启用配额（$r_{\max}=0.5$）”“单哈希数组（$d=1, W=64$）”。
  - 日志字段 `ShortAsElephant` 改为“真短流越界/误判比例”。

### 1.4 精简软件工程测试流水账（保留方法级验证结论，删去过细实现步骤）
- **问题所在**：逐条罗列 7 项单元测试、输出 `PASS`、以及 15 秒无短流工况下 `16,742 包 / 103 丢包 / 0.615% / 19.2433 Mbps / 15.342 ms` 的对账流水账，在学术论文中显得冗杂且偏离主题。
- **改写原则**：在“实验设置”中用 **1 段精炼的话（2–3 句）**概括算法正确性校验即可，例如说明已通过边界条件校验与零短流退化等价验证（确认在 $K=0$ 且关闭补偿时行为与标准 PIE 一致），重点篇幅留给核心方法推导与科学评估。

### 1.5 去除面向项目协作/汇报流程的元叙事
- **不得出现**：“结合研究路线图与答辩中的核心关注点”“根据研究路线图”等带有课程作业内部协作痕迹的表述，统一改写为客观的学术讨论口吻（如“针对实际部署中可能面临的关键边界条件，本节讨论……”）。

---

## 常见表达替换速查表

| 工程/代码表述（应删除） | 学术论文表述（推荐） |
| --- | --- |
| `ns3::SfaPieQueueDisc` 类 / 队列盘 | SFA-PIE 队列管理算法 |
| `FORCED_DROP` / `UNFORCED_DROP` | 队满强制丢包 / 主动早期概率丢包 |
| `m_burstAllowance` / `Tupdate` / `AgingInterval` | 突发保护窗口 / 控制周期 $\Delta t$ / 老化周期 $T_{\text{age}}$ |
| `KThreshold` / `MaxShortRatio` / `compMode` | 短流阈值 $K$ / 短流豁免配额上限 $r_{\max}$ / 大流补偿策略 |
| `exp2_main` / `exp6_stress_flood` | 主对比实验 / 短流洪泛压力测试 |
| `SFA_no_cap` / `SFA_capped` | SFA-PIE（无配额限制）/ SFA-PIE（配额 $r_{\max}=0.5$） |
| `ShortAsElephant` 越界率 | 真短流误分类（或越界）比例 |
| `run_experiment.py` / `short_flows.csv` | 多随机种子重复仿真 / 逐流统计记录 |

---

## 反例 → 正例改写示范

### 示范 1：实现与校验段落（第 4.1 节）
- **修改前（偏开发日志）**：
  > 我们在 **ns-3.49** 中新建独立的 `ns3::SfaPieQueueDisc` 类（位于 `sfa-pie-queue-disc.h` 与 `sfa-pie-queue-disc.cc`），并通过 `sync_ns3_mod.py` 幂等同步至 `traffic-control` 模块构建……上述测试集连同原版 `pie-queue-disc`、`fq-pie-queue-disc` 在 `ns-3.49` 中全部通过（`PASS`）。在完整哑铃型基准脚本中以 15 秒无短流工况（`shortFlowInterval=999`）验证 `PIE` 与 `SFA-PIE (K=0, compMode=none)`，两者在相同种子下输出了完全一致的统计指标（大流总到达 16,742 包、丢包 103 包、丢包率 0.615%、吞吐 19.2433 Mbps、平均排队延迟 15.342 ms）。
- **修改后（学术化表达）**：
  > 本文在 NS-3（ns-3.49）网络仿真器中实现了 SFA-PIE 算法，并与平台内置的 DropTail、RED、CoDel、PIE、FQ-PIE 及 FQ-CoDel 算法在完全相同的拓扑与协议栈配置下开展对比评估。在正式实验前，我们通过队列边界测试（包括物理缓冲区上限、计数饱和与周期减半老化）以及零短流退化实验确认：当阈值设为 $K=0$ 且关闭概率补偿时，SFA-PIE 的队列演化、丢包序列及排队延迟与标准 PIE 完全一致，验证了控制器实现的正确性。

### 示范 2：实验方法与数据来源描述（第 4.2 / 5.1 节）
- **修改前（偏脚本日志）**：
  > 所有实验均由 `run_experiment.py` 使用 5 个独立随机种子（`rngRun=1..5`）执行，并通过 `checks/experiment_evidence.py --formal` 对全部原始 CSV 进行自动化核验。……对 `exp2_main/SFA-PIE` 全部 5 个种子共计 1,698 条短流的原始 `short_flows.csv` 进行逐条核查……各轮日志中观测到 `ShortAsElephant` 为 1.19%–1.90%。
- **修改后（学术化表达）**：
  > 为消除单次随机波动的影响，所有实验配置均在 5 组独立随机种子下重复仿真，各分位数指标汇聚全部已完成短流计算，其余吞吐、丢包率与时延均值先按单轮统计再跨种子计算均值与标准差。……对主对比实验中 SFA-PIE 全部 1,698 条短流的逐流统计进一步分析表明……因此，仅占总短流数据包 1.19%–1.90% 的尾段流越过阈值并触发大流判定。

---

## 待补充条目

*（后续如有其他文风、结构或格式要求，继续追加在此处，全部确认后再统一据此修订 `docs/paper_draft.md`。）*
