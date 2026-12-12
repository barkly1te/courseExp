# SFA-PIE：面向短流尾延迟优化的轻量级单队列主动队列管理算法

*SFA-PIE: Lightweight Single-Queue Active Queue Management for Short-Flow Tail Latency Optimization*

---

## 摘要

在企业出口与接入路由器中，大规模文件传输（大流）与 Web 请求（短流）混跑在同一瓶颈链路上时，传统去尾队列（DropTail）极易引发缓冲膨胀（Bufferbloat），而现有单队列主动队列管理（AQM）算法（如 RED、CoDel、PIE）虽能将平均排队延迟控制到 15–20 ms 量级，却因无差别随机早期丢包频繁击中仅有数十个数据包的短流，诱发高代价的 TCP 重传超时（RTO），导致短流第 99 百分位完成时间（P99 FCT）恶化至秒级。相比之下，以 FQ-CoDel 和 FQ-PIE 为代表的多队列流隔离方案虽能有效抑制长尾延迟，却需要维护大量子队列及轮询调度状态。

针对上述“低状态开销”与“低短流尾延迟”难以兼得的矛盾，本文设计并评估了一种轻量级单队列主动队列管理算法 **SFA-PIE（Short-Flow-Aware PIE）**。SFA-PIE 保留单一先进先出（FIFO）队列架构与 PIE 比例积分（PI）延迟控制器，仅在入队路径引入三项低开销机制：（1）基于固定 6 KB 内存的 Count-Min Sketch（CMS）与 16 位无符号饱和计数器估算五元组累计包数，并结合复用 PIE 控制周期的定期右移减半老化机制清理陈旧流状态；（2）对累计包数不超过阈值 $K$ 的短流豁免随机早期丢包，同时为大流提供无补偿、静态及自适应 $1/(1 - r_s)$ 丢包概率补偿；（3）引入短流豁免配额上限 $r_{\max}$ 与连续平滑降级机制，在维持全队列目标丢包率守恒的前提下防止短流洪泛挤垮大流。

基于 NS-3 网络仿真平台的 5 随机种子系统评估表明：在 20 Mbps 瓶颈链路与混合 Web 流量场景下，相比基准算法 PIE，SFA-PIE 将短流丢包率从 **1.27%** 降至 **0.04%**、短流 RTO 从 **15.8 次/轮**降至 **2.0 次/轮**、**P99 FCT 从 1154.2 ms 降至 343.8 ms（降幅 70.2%）**，尾延迟表现追平甚至略优于多队列方案 FQ-PIE（361.7 ms）与 FQ-CoDel（410.1 ms），同时保持 **99.3%** 的链路利用率与 **19.0 ms** 的平均排队延迟；逐流统计证实，在阈值 $K=45$ 覆盖范围内的全部短流实现了 **0 次 RTO**。在短流到达速率翻倍的洪泛压力测试中，启用配额 $r_{\max}=0.5$ 仅以短流 P99 增加 5.9 ms 的代价，将大流 RTO 从 34.8 次/轮降至 **3.0 次/轮（降幅 91.4%）**，并将大流 Jain 公平性指数由 0.962 恢复至 **0.995**。

**关键词**：主动队列管理；短流尾延迟；PIE；Count-Min Sketch；重传超时；网络仿真

---

## Abstract

When long-lived bulk transfers (elephant flows) coexist with latency-sensitive Web transfers (short flows) over a shared bottleneck link, traditional DropTail buffers suffer from severe bufferbloat, whereas conventional single-queue Active Queue Management (AQM) schemes (such as RED, CoDel, and PIE) inadvertently penalize short flows via flow-agnostic random early drops. Because short flows contain only tens of packets, a single dropped packet frequently triggers costly TCP Retransmission Timeouts (RTOs), inflating the 99th-percentile Flow Completion Time (P99 FCT) into the sub-second to multi-second regime. Multi-queue flow-isolation schedulers such as FQ-CoDel and FQ-PIE eliminate this tail latency inflation, but at the cost of maintaining large numbers of per-flow queues and deficit round-robin scheduling state.

To bridge this gap, we propose **SFA-PIE (Short-Flow-Aware PIE)**, a lightweight single-queue AQM algorithm. Retaining a single FIFO queue and PIE's Proportional-Integral (PI) delay controller, SFA-PIE augments the enqueue path with three bounded-overhead components: (1) a fixed 6 KB Count-Min Sketch (CMS) with saturating 16-bit counters and periodic halving aging piggybacked on PIE's control timer to estimate cumulative packet counts per 5-tuple; (2) random early drop exemption for flows within packet threshold $K$, paired with configurable elephant-flow drop-probability compensation (none, static, and adaptive $1/(1 - r_s)$); and (3) a smooth quota-degradation rule bounded by a maximum short-flow exemption share $r_{\max}$ that preserves aggregate drop-rate conservation under heavy short-flow arrivals.

Extensive 5-seed evaluations (150 simulation runs across 6 experiment groups) show that on a 20 Mbps bottleneck with mixed TCP CUBIC traffic, SFA-PIE reduces short-flow packet loss from **1.27%** to **0.04%**, cuts short-flow RTOs from **15.8** to **2.0 per run**, and lowers short-flow **P99 FCT by 70.2% (from 1154.2 ms to 343.8 ms)** relative to standard PIE—matching multi-queue FQ-PIE (361.7 ms) and FQ-CoDel (410.1 ms)—while sustaining **99.3%** link utilization and a **19.0 ms** mean queuing delay. Per-flow analysis confirms **zero RTOs** across all short flows covered within $K = 45$ packets. Under doubled short-flow arrival stress, enabling the quota $r_{\max} = 0.5$ reduces elephant-flow RTOs by **91.4%** (from 34.8 to 3.0 per run) and restores Jain's fairness index from 0.962 to **0.995** at a minimal +5.9 ms cost to short-flow P99 FCT. We also candidly characterize the median (P50) floor inherent to single-FIFO queuing and the trade-offs of explicit drop compensation under light short-flow loads.

**Keywords**: Active Queue Management; Short-Flow Tail Latency; PIE; Count-Min Sketch; TCP RTO; Network Simulation

---

## 1. 引言

在互联网接入网关、校园网出口及数据中心边缘路由器中，吞吐导向的长连接（如大文件下载、视频流、备份同步，常称为大流 / Elephant Flow）与延迟敏感的短连接（如网页对象请求、RPC 调用、API 响应，常称为短流 / Short Flow）长期共享同一瓶颈链路。两类流量的混合转发使路由器队列管理面临一组经典矛盾：

一方面，若路由器采用传统的 **DropTail（队尾丢包）** 策略，持续贪婪扩张发送窗口的大流会将缓冲区长期填满，造成严重的**缓冲膨胀（Bufferbloat）**，使混跑其中的短流即便不丢包也要承受上百毫秒的排队延迟；另一方面，虽然以 **RED [1]、CoDel [2]、PIE [3]** 为代表的单队列主动队列管理（Active Queue Management, AQM）算法能够通过提前随机丢包将平均排队延迟稳控在目标值（如 15 ms）附近，但由于它们在队列判决时不区分流长度，每个数据包被随机丢弃的概率几乎相同。大流拥有成百上千个在途数据包，丢一两个包通常能依靠接收端重复确认（DupAck）与选择性确认（SACK）触发快速恢复；而一个 Web 短流往往只有十余至数十个数据包，一旦初始握手包（SYN）、数据飞行窗口尾包或仅剩的少量数据包被随机丢弃，发送端往往无法凑足触发快速重传所需的 3 个重复确认，只能被动等待至少一个最小重传超时（本文中设为 200 ms）乃至退避翻倍的 **TCP 重传超时（RTO）**，从而使短流的尾部完成时间（如 P99 FCT）急剧恶化。

图 1 与图 2 直观呈现了这一问题在 5 组随机种子基线对比实验中的实证表现：`DropTail` 的平均排队延迟高达 **146.9 ms**，短流 P99 FCT 达到 **2095.1 ms**；单队列 AQM 算法 `PIE` 成功将平均排队延迟压低至 **18.3 ms**，中位完成时间（P50 FCT）也从 604.7 ms 降至 **196.2 ms**，但仍对短流造成了 **1.27%** 的丢包率和平均每轮 **15.8 次**的短流 RTO，将其 P99 FCT 推高至 **1154.2 ms**（几乎是中位数的 6 倍）。与之形成鲜明对比的是多队列流隔离方案 `FQ-PIE` 与 `FQ-CoDel`：两者通过哈希分流与赤字轮询（DRR）调度器将短流与大流隔离在不同子队列中，其中 `FQ-PIE` 实现了 **0.0 次**短流 RTO，将 P99 FCT 压低到 **361.7 ms**。

![图 1 基线算法短流 FCT 累积分布函数](../figures/exp1_baseline/fig1_fct_cdf.png)

![图 2 基线算法丢包率与短流 RTO 拆解](../figures/exp1_baseline/fig3_drop_and_rto.png)

尽管 `FQ-PIE` 与 `FQ-CoDel` 在短流保护上表现优异，它们需要维护成百上千个独立的流队列状态、哈希表及赤字轮询调度队列，在纯单队列硬件（或受限于严格 FIFO 存储结构与极小片上缓存的场景）中部署成本较高。这就引出了本文的核心研究问题：**能否在不放弃单 FIFO 队列简单架构的前提下，仅借助固定极小内存的流长估算与差异化丢包控制，消除单队列 AQM 因误伤短流而引起的 RTO 长尾，使单队列方案在 P99 FCT 上逼近多队列隔离方案，同时守住排队延迟目标、高链路利用率与抗短流洪泛稳健性？**

实现上述目标并非简单地把“流计数”拼接进传统 AQM，而需同时克服三项相互掣肘的技术挑战：（1）**固定极小内存下的在线流长识别与状态衰减难题**：路由器无法预知流总大小，也不能随并发流数无限分配内存；若为腾出空间而周期性清零计数表，正在传输的大流会被误判为“新短流”并反复获得不当豁免，而若不衰减，已结束短流的陈旧计数又会推高哈希碰撞率，使新短流反遭大流计数器牵连；（2）**短流豁免与单队列延迟闭环控制的耦合难题**：在唯一 FIFO 队列中直接免除短流丢包会削弱总丢包反馈力度，如何协调大流补偿增益与 PIE 原生比例积分控制器，既避免排队延迟失控，又不引发低负载稳态下的环路振荡，是控制设计的关键；（3）**短流洪泛下的防滥用与平滑退化难题**：当大量短流并发或恶意连接将大流量拆分为短连接时，若无配额约束会瞬间压垮背景大流；但若采用硬切换开关限制豁免，又容易在配额临界点引发控制抖动。

围绕上述问题与挑战，本文设计并验证了一种无需端侧协同（不依赖 ECN 或多优先级队列）的单队列方案 **SFA-PIE（Short-Flow-Aware PIE）**，主要贡献与创新如下：

1. **固定内存流长识别与无重置周期减半老化**：在保持单 FIFO 队列与 PIE 控制器结构不变的前提下，引入基于 6 KB（$d=3, W=1024$）Count-Min Sketch 与 16 位无符号饱和计数器的五元组累计包数估算；复用 PIE 控制周期实现全局右移减半（$c \leftarrow c \gg 1$）老化，在逐步清除已结束短流陈旧状态的同时，保证活跃大流计数持续高于阈值，避免了周期清零导致的误豁免漏洞。
2. **丢包率守恒的平滑配额降级与差异化补偿**：在物理队满强制丢包之后，对累计包数不超过 $K$ 且在短流配额 $r_{\max}$ 内的短流豁免随机早期丢包，并提出在临界点连续、总丢包率严格守恒且在全短流时平滑退化为标准 PIE 的配额降级公式；对大流提供无补偿、静态缩放与自适应 $1/(1-r_s)$ 三种补偿策略（包含分母趋零保护与 $K=0$ 严格退化为标准 PIE 的边界特性）。
3. **机制归因与多维消融评估**：在统一混合流量基准上开展 5 个随机种子、共 150 次仿真实验，不仅验证了短流 P99 降幅 70.2% 与覆盖阈值内 0 RTO 的逐流机制，还系统揭示了阈值 $K$ 的“U 型拐点”、6 KB Sketch 的碰撞消除拐点，以及显式自适应补偿在低短流占比稳态下与 PIE 闭环的增益叠加权衡。

---

## 2. 相关工作

如何以较低的路由器状态开销改善队列延迟、流公平性与短流完成时间，网络拥塞控制与队列管理领域已有大量研究。本节按队列结构与流感知粒度将代表性工作分为四类梳理，并在表 1 中对比各方案的设计空间。

### 2.1 无流感知的单队列 AQM

**RED [1]** 最早提出在队列溢出前基于指数加权平均队列长度按概率提前丢包，以缓解队尾丢包带来的全局同步与满队列延迟，但其最小/最大阈值与权重参数对链路负载高度敏感。为摆脱对静态队列长度阈值的依赖，**CoDel [2]** 转而直接追踪数据包在队列中的驻留时间（Sojourn Time），若最小驻留时间在观测窗口内持续高于目标值（如 5 ms）则进入按平方根间隔递增的丢包周期。**PIE（RFC 8033）[3]** 则采用经典的比例积分（PI）控制器周期性更新基准丢包概率 $p$，通过当前排队延迟相对目标参考延迟（默认 15 ms）的偏差及延迟变化趋势动态调节丢包率，并结合突发保护（Burst Allowance）与反随机化等机制提升稳态表现，且无需为每个数据包打硬件时间戳。然而，RED、CoDel 与 PIE 均对所有流一视同仁，这是导致混合流量中短流频发 RTO 的根本原因。

### 2.2 轻量流状态的单队列方案

为了在不引入完整每流队列的前提下实现流间差异化管理，早期研究探索了多类轻量状态机制。**CHOKe [4]** 在入队时随机从队列缓冲区抽取一个已排队数据包与当前到达包比对流标识，若命中同一流则双双丢弃，以此惩罚占队列比例过高的大流（尤其是无响应 UDP 流）；**RED-PD [5]** 仅对近期发生过丢包的高带宽流建立“惩罚盒（Penalty Box）”并施加更高丢包概率；**SFB [6]** 借用类似布隆过滤器的多级哈希箱结构以低内存识别并限速非响应流；**AFD [7]** 则通过轻量级流速率采样与差分丢包逼近公平带宽分配。然而，上述方案的核心诉求均集中在**带宽公平分配与惩罚高占空比/非响应大流**，并未针对短流在发送早期的 RTO 脆弱性提供保护。受数据流摘要结构 **Count-Min Sketch [13]** 以亚线性固定空间追踪流频次的启发，本文在 **RFC 8033 PIE** 之上引入累计包数短流识别，并区别于既有轻量单队列方案，创新性地将**无重置周期减半老化、临界连续且丢包率守恒的平滑配额降级，以及大流概率补偿**统一进单一 FIFO 控制器中，在完整 TCP CUBIC 与 SACK 混跑环境下对各子机制进行了逐一消融验证。

### 2.3 信息无关流调度与双队列架构

在数据中心网络中，**PIAS [8]** 指出交换机事先并不知道流总大小（信息无关），因此利用商用交换机自带的多级优先级队列构造多级反馈队列（MLFQ）：所有流从最高优先级队列出发，随累计发送字节数超过阈值而逐级降级，从而隐式逼近最短剩余时间优先（SJF）调度。PIAS 能同时大幅压低短流的中位数和尾延迟，但依赖多优先级硬件队列与精确字节阈值调优。另一方面，面向广域网低延迟演进的 **L4S（RFC 9330）[9]** 与 **DualPI2（RFC 9332）[10]** 通过双耦合队列将支持可扩展拥塞控制（如 DCTCP/Prague）的 L4S 流量与传统经典 TCP 流量隔离，并利用显式拥塞通知（ECN）打标取代丢包。相比之下，SFA-PIE 面向**不支持多优先级、也未开启端侧 L4S/ECN 的普通单 FIFO 传统 TCP 环境**，仅通过路由器侧单队列丢包策略选择即可生效。

### 2.4 多队列流隔离

**FQ-CoDel（RFC 8290）[11]** 与 **FQ-PIE [12]** 将随机哈希分流、赤字轮询调度器以及每流 CoDel/PIE 控制器结合起来，并加入对新活跃稀疏流（Sparse Flow）的优先出队优化，从而在队列内部天然实现了短流插队与长短流彻底隔离。这一架构在消除短流丢包与降低排队等待上接近理想上限，但路由器必须维护数以千计的流队列上下文及调度链表。SFA-PIE 并不试图在 P50 排队调度层面取代 FQ 系列，而是用单 FIFO + 6 KB 固定内存以极低代价换取与 FQ 系列相当的 P99 尾延迟。

| 算法/方案 | 队列数量 | 流状态/内存开销 | 流区分依据 | 抗短流洪泛能力 | 短流改善重点 | 与本文 SFA-PIE 定位关系 |
| --- | --- | --- | --- | --- | --- | --- |
| **DropTail** | 1 (FIFO) | $O(1)$ | 无 | 无 | 无（严重缓冲膨胀） | 传统基线 |
| **RED / CoDel / PIE [1–3]** | 1 (FIFO) | $O(1)$ | 无 | 无 | 压低队列延迟，但误伤短流 | 直接对比基线 |
| **CHOKe / RED-PD / SFB / AFD [4–7]** | 1 (FIFO) | 极低（抽样或小表） | 队列占比/速率/丢包记录 | 偏重抑制大流 | 侧重流间吞吐公平 | 启发轻量单队列流识别 |
| **PIAS [8]** | 多级优先级队列 | 端/网阈值 + 优先级队列 | 累计字节数 | 依赖多队列与阈值 | 同时压低 P50 与 P99 | 数据中心多优先级流调度 |
| **DualPI2 / L4S [9, 10]** | 2 (耦合双队列) | 2 个队列状态 | ECN/L4S 标记 | 耦合控制器保障经典流 | 为 L4S 流提供超低时延与零丢包 | 需端侧协同的双队列体系 |
| **FQ-CoDel / FQ-PIE [11, 12]** | $N$（默认 1024） | 高（$N$ 个队列 + DRR 状态） | 五元组哈希分流 | 天然每流隔离 | 同时大幅降低 P50 与 P99 | 性能上界参照系 |
| **SFA-PIE（本文）** | **1 (FIFO)** | **固定 6 KB（$3\times 1024$ CMS）** | **五元组累计包数 $\le K$** | **平滑配额 $r_{\max}$ 降级** | **单队列下消除丢包 RTO，逼近 FQ 的 P99** | **本文提出算法** |

**表 1 典型队列管理与流调度方案设计空间对比**

---

## 3. SFA-PIE 算法设计

SFA-PIE 的设计目标是在**不改变单 FIFO 队列物理结构与 PIE 时延控制框架**的前提下，使路由器能够“识别处于发送早期阶段的短流、保护其免受随机早期丢包冲击，同时防止大流被过度惩罚或短流洪泛造成队列失控”。图 3 展示了 SFA-PIE 在数据包入队路径上的完整决策流程。

```mermaid
flowchart TD
    A["数据包到达入队路径"] --> B{"物理队列已满？<br/>当前队列 + 当前包 > 容量上限"}
    B -- "是" --> C["执行队列满强制丢包<br/>不更新 Sketch，重置累积概率"]
    B -- "否" --> D["更新 Count-Min Sketch<br/>d 行五元组哈希并饱和自增<br/>估测流长 c_hat = min_r CMS[r][h_r(pkt)]"]
    D --> E{"流长判定：<br/>K > 0 且 c_hat <= K ?"}
    E -- "是 (短流)" --> F["累加窗口短流计数<br/>检验 PIE 突发保护与最小队列安全护栏"]
    E -- "否 (大流)" --> G["累加窗口大流计数<br/>检验 PIE 突发保护与最小队列安全护栏"]
    F --> H{"短流占比 r_s <= r_max ?"}
    H -- "是 (配额内)" --> I["豁免随机丢包 (p_eff = 0)"]
    H -- "否 (超配额)" --> J["平滑降级：<br/>p_eff = p * (r_s - r_max) / (r_s * (1 - r_max))"]
    G --> K["按补偿模式计算 p_eff：<br/>无补偿: p<br/>静态: min(1, alpha * p)<br/>自适应: min(1, p / (1 - min(r_s, r_max)))"]
    I --> L["入队进入唯一 FIFO 队列"]
    J --> M{"随机抽样 u <= p_eff ?"}
    K --> M
    M -- "是" --> N["执行主动早期概率丢包"]
    M -- "否" --> L
```

**图 3 SFA-PIE 入队处理与分级丢包控制流程图**

### 3.1 基于 Count-Min Sketch 的流长估算与周期减半老化

为避免给路由器带来动态内存分配或哈希链表查找负担，SFA-PIE 采用一块预分配的扁平二维 16 位无符号整型（`uint16_t`）计数表，即 **Count-Min Sketch（CMS）[13]**，深度为 $d$（默认 $d=3$），每行宽度为 $W$（默认 $W=1024$），总计数存储固定为 $2 \times d \times W = 6144$ 字节（6 KB）。

对于到达的数据包 $x$，首先必须经过物理缓冲区容量检查。若当前队列加上新到包超出缓冲区上限，则立即执行队满强制丢包且**不更新 Sketch**——这一顺序保证了任何短流都无法突破路由器物理队列上限，也避免注定被物理丢弃的数据包污染流计数。随后，SFA-PIE 对各行计算五元组（源/目的 IP 地址、传输层协议号、源/目的端口）Murmur3 哈希索引：
$$j_r = \operatorname{Hash}_5(x, s_r) \bmod W, \quad r \in \{0, 1, \dots, d-1\}$$
其中第 $r$ 行使用互异的 32 位奇数扰动盐值 $s_r = \text{0x9e3779b9} \cdot (r + 1)$ 以保证各行哈希映射相互独立。对命中的 $d$ 个槽位执行**饱和自增**（到达 $65535$ 即停止递增，防止长时大流计数回绕归零触发误豁免），并取最小值作为当前流累计包数估计值：
$$\hat{c}(x) = \min_{0 \le r < d} \text{CMS}[r][j_r]$$
由于 CMS 仅存在哈希碰撞造成的单向高估误差（即 $\hat{c} \ge c_{\text{true}}$），只要 $d$ 与 $W$ 足够大，短流极少与大流在全部 $d$ 行同时碰撞；而当 $K > 0$ 且 $\hat{c}(x) \le K$ 时，该包被判定为短流数据包（反之判定为大流）。特别地，当阈值配置为 $K = 0$ 时，所有数据包均走大流分支且无豁免逻辑，算法严格退化为标准 PIE。

随着业务持续运行，已结束短流留下的历史计数若不清理，将逐渐推高 Sketch 负载并引发碰撞。SFA-PIE 不采用周期清零（清零会瞬间抹除正在传输的大流历史，导致大流每隔一个老化周期又获得 $K$ 个包的错误豁免），而是复用 PIE 原有的控制更新周期 $\Delta t$（默认 15 ms）累加耗时：每经过一个老化周期 $T_{\text{age}}$（默认 1500 ms），对全表计数器统一执行**右移一位减半**操作：
$$\text{CMS}[r][j] \leftarrow \text{CMS}[r][j] \gg 1$$
对持续发送的大流而言，在 1.5 秒内往往发送数百上千个数据包，计数减半后仍远高于阈值 $K$（例如饱和值 $65535$ 减半后仍为 $32767 \gg K$）；而早已结束的短流计数经数次减半后迅速归零，为后续新到达的短流腾出干净槽位。

### 3.2 短流占比追踪与大流概率补偿

PIE 的 PI 控制器每经过一个控制周期 $\Delta t$ 根据排队延迟偏差更新一次全局基准丢包概率 $p$。SFA-PIE 在每个 $\Delta t$ 窗口内统计进入早期丢包判定的短流包数 $n_s$ 与总包数 $n_{\text{tot}}$；当窗口非空（$n_{\text{tot}} > 0$）时，利用指数加权移动平均（EWMA，平滑权重 $\alpha_r = 0.25$）更新短流占比估计 $r_s \in [0, 1]$：
$$r_s \leftarrow (1 - \alpha_r) r_s + \alpha_r \cdot \frac{n_s}{n_{\text{tot}}}$$
在具体执行随机早期丢包判断前，SFA-PIE 完全保留 RFC 8033 的突发允许保护窗口与最小队列工作守恒安全护栏（当上周期排队延迟低于参考值一半且 $p < 0.2$，或队列长度不足 2 个包时不主动丢包）。在此之后，对于大流数据包（$\hat{c} > K$），由于一部分原本可能落在短流身上的随机丢包被豁免，若希望队列总丢包力度保持在 PIE 期望的 $p$ 附近，可通过三种补偿策略计算大流有效丢包概率 $p_{\text{eff}}$：
- **无补偿**：$p_{\text{eff}} = p$，依靠 PIE 外环的积分误差积累自行缓慢抬升 $p$；
- **静态补偿**：$p_{\text{eff}} = \min(1,\, \alpha_{\text{static}} \cdot p)$，以固定倍数放大（默认 $\alpha_{\text{static}} = 1.15$）；
- **自适应补偿**：受限于最大豁免配额 $r_{\max} \in [0, 1]$，有效短流占比为 $\tilde{r}_s = \min(r_s, r_{\max})$，按总丢包守恒关系将大流概率补偿为：
$$p_{\text{eff}} = \begin{cases} \mathbb{I}(p > 0), & \text{if } 1 - \tilde{r}_s \le 10^{-9} \\ \min\left(1,\; \dfrac{p}{1 - \tilde{r}_s}\right), & \text{otherwise} \end{cases}$$
该分支显式覆盖了极端全短流且 $r_{\max} = 1.0$ 时的分母趋零边界，确保数值计算绝对安全。

### 3.3 面向短流洪泛的平滑配额降级

若网络遭遇大量短流并发（或恶意发送端把大文件拆分成大量短连接以逃避拥塞丢包），无限制豁免短流会把全部丢包负担转嫁到少数大流上，甚至使单队列失去总丢包调节能力。为此，SFA-PIE 引入短流豁免配额上限 $r_{\max}$（默认 $0.5$）：

- 当 $r_s \le r_{\max}$ 时，所有短流包享受完全豁免，$p_{\text{short}} = 0$；
- 当 $r_s > r_{\max}$ 时，触发**平滑配额降级**，短流承担超出配额部分的按比例丢包概率：
$$p_{\text{short}} = \operatorname{clamp}\!\left(p \cdot \frac{r_s - r_{\max}}{r_s (1 - r_{\max})},\; 0,\; 1\right)$$
当 $r_s \cdot (1 - r_{\max}) \le 10^{-9}$ 时退化取 $p_{\text{short}} = p$。

这一平滑公式具有三项优良数学性质：（1）**阈值处连续**：在临界点 $r_s = r_{\max}$ 处 $p_{\text{short}} = 0$，避免了硬切换开关在临界点附近反复震荡；（2）**总丢包率严格守恒**：在不考虑上限截断时，全队列期望丢包率为
$$r_s \cdot p_{\text{short}} + (1 - r_s) \cdot p_{\text{elephant}} = r_s \cdot p \frac{r_s - r_{\max}}{r_s(1 - r_{\max})} + (1 - r_s) \cdot \frac{p}{1 - r_{\max}} = p$$
恰好等于 PIE 控制器的目标总丢包率 $p$；（3）**极端退化一致性**：当 $r_s \to 1$（队列全被短流占满）时，$p_{\text{short}} \to p$，算法平滑退化为标准 PIE，彻底堵死“拆短连接绕过 AQM”的漏洞。

### 3.4 核心伪代码与复杂度分析

```text
Algorithm 1: SFA-PIE 入队控制与周期更新流程
--------------------------------------------------------------------
输入: 到达数据包 pkt，阈值 K，CMS 尺寸 (d, W)，配额上限 r_max，补偿模式 Mode

数据包到达事件:
  1. if 当前队列容量 + Size(pkt) > 缓冲区上限:
       执行队满强制丢包; 重置反随机化累积概率; return false
  2. estCount <- 65535
     for r = 0 to d - 1:
       idx <- Hash5Tuple(pkt, salt[r]) mod W
       if CMS[r][idx] < 65535: CMS[r][idx] <- CMS[r][idx] + 1
       estCount <- min(estCount, CMS[r][idx])
  3. isShort <- (K > 0) and (estCount <= K)
     n_tot <- n_tot + 1; if isShort: n_s <- n_s + 1
  4. if PIE 处于激活态 and 通过 PIE 突发与安全队列检查:
       p <- 基准丢包概率 (字节模式下按包长与平均包长缩放)
       if isShort:
         if r_s <= r_max: p_eff <- 0            // 配额内豁免
         else: p_eff <- clamp(p * (r_s - r_max) / (r_s * (1 - r_max)), 0, 1)
       else:
         p_eff <- Compensate(p, Mode, min(r_s, r_max), alpha_static)
       if Uniform(0, 1) <= p_eff:
         执行主动早期概率丢包; 重置累积概率; return false
  5. 将 pkt 写入唯一 FIFO 队列; return true

周期定时器触发 (每 Delta_t = 15 ms):
  1. if n_tot > 0:
       r_s <- (1 - alpha_r) * r_s + alpha_r * (n_s / n_tot)
       n_s <- 0; n_tot <- 0
  2. agingElapsed <- agingElapsed + Delta_t
     while agingElapsed >= T_age:
       对 CMS 全部计数单元执行右移一位 (c <- c >> 1)
       agingElapsed <- agingElapsed - T_age
  3. 调用 RFC 8033 PI 控制器更新基准丢包概率 p
```

**复杂度分析**：在时间复杂度上，每个数据包入队只需执行 $d$（默认 3）次五元组哈希和常数次算术运算，时间复杂度为严格 $O(d) = O(1)$；出队仍为普通 FIFO $O(1)$ 出队，无多队列遍历开销。老化操作每 1.5 秒仅遍历一次 $3 \times 1024$ 连续数组（3072 个 16 位整型单元），对数据面吞吐几乎无影响。在空间复杂度上，仅需 $2dW$ 字节（默认 6 KB）固定静态数组，不随并发流数线性膨胀。

---

## 4. 实验设计与基准校验

### 4.1 仿真实现与正确性校验

本文基于 **NS-3（ns-3.49）** 离散事件网络仿真平台实现 SFA-PIE 算法，并与平台内置的 DropTail、RED、CoDel、PIE、FQ-PIE 及 FQ-CoDel 算法在完全相同的拓扑结构、传输协议栈与流量生成环境下开展对比评估。SFA-PIE 仅依赖数据包五元组哈希接口估算流长，不解析传输层内部状态，也不维护任何每流队列结构。

在正式实验前，我们对算法进行了边界正确性与退化等价性校验：确认在物理队列满时短流包仍严格受限于缓冲区上限、流计数在达到 65535 后安全饱和而不回绕、周期减半老化按设定周期准确衰减历史计数、且在极端 $r_{\max}=1.0$ 边界下不会产生除零异常。进一步在无前景短流的对照工况下将短流阈值设为 $K=0$ 并关闭概率补偿，验证确认此时 SFA-PIE 的逐包丢包序列、大流吞吐及平均排队延迟与标准 PIE 完全重合，确保后续对比中的性能差异完全源于短流感知与差异化丢包机制本身。

### 4.2 拓扑结构、流量模型与实验设计

实验采用标准的哑铃型单瓶颈网络拓扑：发送端一侧包含 1 个前景短流源节点与 6 个背景大流源节点，经由 100 Mbps 接入链路汇聚至核心路由器 $R_0$，跨越单一 20 Mbps 瓶颈链路（单向传播延迟 10 ms）到达对端核心路由器 $R_1$，再经对称接入链路分发至接收端。两侧接入链路单向传播延迟均为 5 ms，对应基础往返时延（Base RTT）为 40 ms。反向确认（ACK）路径配置足够大的 FIFO 缓冲区以消除反向丢包干扰；瓶颈链路底层发送队列限制为 1 个数据包，使全部排队缓冲与主动丢包行为完全由待测队列管理算法控制。表 2 与表 3 汇总了仿真参数与 6 组实验设计。

| 参数类别 | 参数名称 | 设定值 | 说明 |
| --- | --- | --- | --- |
| **瓶颈拓扑** | 瓶颈带宽 / 单向延迟 | 20 Mbps / 10 ms | 基础 RTT = 40 ms（接入单向 5 ms） |
| **缓冲区** | 队列容量上限 / 目标延迟 | 300 包 / 15 ms | 300 包约合 180 ms 满队列缓冲 |
| **TCP 协议栈** | 拥塞控制 / 初始窗口 / MSS | TCP CUBIC / 10 / 1448 B | 开启 SACK，关闭 ECN，最小 RTO = 200 ms |
| **背景大流** | 并发长连接数量 | 6 条持续长连接 | 仿真全程持续满负荷发送 |
| **前景短流** | 流量分布 / 到达间隔 | Web 对象（15–75 KB）/ 均值 0.08 s | 泊松到达（约 12.5 条/秒）；洪泛压测间隔 0.04 s（20–45 KB） |
| **仿真窗口** | 总时长 / 预热 / 排空尾段 | 35 s / 5 s / 3 s | 前 5 s 预热不统计，最后 3 s 停止新建短流以完整测算 FCT |
| **SFA-PIE 默认** | $K$ / Sketch / 老化 / 配额 / 补偿 | 45 / $3\times 1024$ / 1500 ms / 0.5 / 自适应 | 固定内存占用 6144 B |

**表 2 仿真拓扑与协议栈参数配置**

| 实验组 | 实验目的 | 对比配置 | 独立随机种子 × 变体数 |
| --- | --- | --- | --- |
| **1. 基线对照实验** | 复现单队列 AQM 短流 RTO 问题与多队列上界 | DropTail, RED, CoDel, PIE, FQ-PIE, FQ-CoDel | 5 × 6 = 30 |
| **2. 主对比实验** | SFA-PIE 与单队列/多队列方案全维度对比 | 上述 6 种基线 + SFA-PIE | 5 × 7 = 35 |
| **3. 阈值敏感性扫描** | 评估短流阈值 $K$ 对保护效果与大流影响的拐点 | $K \in \{15, 30, 45, 70, 100\}$ | 5 × 5 = 25 |
| **4. 流表结构消融** | 对比单哈希数组与 CMS 的碰撞误判与内存开销 | 单数组 $d=1$（$W=64, 256, 1024$）vs CMS（$d=3, W=1024$） | 5 × 4 = 20 |
| **5. 概率补偿消融** | 验证无补偿、静态补偿与自适应补偿的稳态差异 | PIE 基线, 无补偿, 静态（$\alpha=1.15$）, 自适应 $1/(1-r_s)$ | 5 × 4 = 20 |
| **6. 短流洪泛压测** | 检验高到达率短流冲击下配额 $r_{\max}$ 的保护效果 | PIE, SFA-PIE（无配额）, SFA-PIE（$r_{\max}=0.5$）, FQ-PIE | 5 × 4 = 20 |

**表 3 6 组正式实验矩阵总览（共 150 次独立仿真）**

为消除单次随机波动，每组实验的全部变体均在 5 组独立随机种子下重复运行并校验数据完整性。短流完成时间（FCT）各分位数采用跨 5 个种子的汇聚短流样本计算以获得稳定的尾部估计，其余指标及误差棒均先按单轮汇总再跨 5 个种子计算均值与标准差。

---

## 5. 实验评估与分析

### 5.1 主对比评估

表 4 给出了主对比实验中 7 种队列管理算法在 5 个种子下的完整性能汇总（所有算法的短流完成率均为 **100%**），对应的 CDF 曲线、分位柱状图、丢包与 RTO 拆解、排队延迟时序及利用率/公平性图见图 4 至图 8。

| 算法 | FCT Mean (ms) | FCT P50 (ms) | FCT P95 (ms) | FCT P99 ± std (ms) | 短流丢包 (%) | 短流 RTO (次/轮) | QDelay Mean (ms) | 链路利用率 (%) | Jain 公平性 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `DropTail` | 757.0 | 604.7 | 1524.6 | 2095.1 ± 270.6 | 4.06 | 34.6 | 146.9 | 100.0 | 0.872 |
| `RED` | 223.3 | 193.9 | 410.2 | 645.2 ± 270.4 | 1.38 | 16.8 | 18.3 | 99.6 | 0.965 |
| `CoDel` | 211.0 | 184.1 | 401.4 | 790.5 ± 255.9 | 1.12 | 18.2 | 13.5 | 99.5 | 0.993 |
| `PIE` | 225.1 | 196.2 | 398.8 | 1154.2 ± 298.5 | 1.27 | 15.8 | 18.3 | 99.4 | 0.965 |
| **`SFA-PIE (Ours)`** | **197.8** | **190.2** | **286.8** | **343.8 ± 90.3** | **0.04** | **2.0** | **19.0** | **99.3** | **0.995** |
| `FQ-PIE` | 188.1 | 175.0 | 298.7 | 361.7 ± 33.0 | 0.04 | 0.0 | 19.7 | 99.8 | 0.968 |
| `FQ-CoDel` | 191.3 | 169.9 | 319.1 | 410.1 ± 6.6 | 1.51 | 6.8 | 10.4 | 96.8 | 1.000 |

**表 4 主对比实验 5 种子汇总结果**

![图 4 主对比实验短流 FCT CDF 与尾部放大](../figures/exp2_main/fig1_fct_cdf.png)

![图 5 主对比实验短流 FCT 各分位均值与种子间标准差](../figures/exp2_main/fig2_fct_percentiles.png)

![图 6 主对比实验短流/大流丢包率与短流 RTO 归因拆解](../figures/exp2_main/fig3_drop_and_rto.png)

![图 7 主对比实验瓶颈队列排队延迟时序与稳态分布](../figures/exp2_main/fig4_queue_delay.png)

![图 8 主对比实验链路利用率与大流公平性权衡](../figures/exp2_main/fig5_utilization_fairness.png)

结合表 4 与图 4–图 8 可以得出四点核心观察：

1. **短流尾延迟与 RTO 大幅削减**：相较直接对照组 `PIE`，`SFA-PIE` 将短流丢包率由 **1.27%** 压低至 **0.04%**（与 `FQ-PIE` 完全持平），每轮仿真受 RTO 影响的短流占比从 4.56% 降至 0.62%（每次仿真仅 **2.0 次**短流 RTO），从而将 **P99 FCT 从 1154.2 ms 降至 343.8 ms（降幅 70.2%）**，P95 FCT 也从 398.8 ms 降至 286.8 ms。从图 4(b) 尾部放大曲线可见，`SFA-PIE` 在 $P_{85}\sim P_{99}$ 区间几乎与 `FQ-PIE` 重合，甚至在 P95 与 P99 均值上略低于 `FQ-PIE`（361.7 ms）与 `FQ-CoDel`（410.1 ms）。
2. **逐流机制证据（剩余 2.0 次 RTO/轮的来源）**：对主对比实验中 `SFA-PIE` 全部 5 个种子共计 **1,698 条**短流的逐流完成记录进行统计核查，发现全过程**共有且仅有 10 条短流触发过 RTO（全部为 1 次数据超时，0 次 SYN 超时）**，而这 10 条流的载荷大小均在 **66,605 B 至 74,365 B** 之间（对应约 **46.0 至 51.4 个数据包**，再加上 TCP 握手与控制包，全部跨越了本文设置的阈值 $K=45$）。换言之，**在 $K=45$ 保护边界以内的全部短流实现了 0 次误伤 RTO**。与此同时，由于 Web 流分布尾段（50–75 KB）自然越界，全时段共有 **1.19%–1.90%** 的真实短流数据包被归入大流路径，这也解释了个别越界大短流在某一随机种子中遭遇重传后将单轮 P99 拉高至 546.1 ms（其余 4 个种子分布在 304.4–380.4 ms），使跨种子标准差呈现为 90.3 ms。
3. **如实反映单 FIFO 的中位数上限**：在 P50 中位数指标上，`SFA-PIE`（190.2 ms）相比 `PIE`（196.2 ms）仅快 6 ms，依然落后于多队列方案 `FQ-PIE`（175.0 ms）和 `FQ-CoDel`（169.9 ms）。这是因为单 FIFO 架构无法让短流包越过正在排队的大流在途数据包，保护短流免于丢包 RTO 只能拉平长尾，而无法像 DRR 调度那样缩短短流的正常排队等待时间。
4. **队列控制稳态与大流公平性细节**：`SFA-PIE` 的平均排队延迟为 **19.0 ms**（P95 41.2 ms，P99 52.6 ms），链路利用率 **99.3%**，与 `PIE`（18.3 ms / 99.4%）处于同一水平并显著高于 `FQ-CoDel`（96.8%）。需要严谨说明的是，尽管表 4 中 `SFA-PIE` 的 Jain 公平性均值（0.995）高于 `PIE`（0.965）和 `FQ-PIE`（0.968），但查验大流逐流吞吐明细发现，`PIE` 与 `FQ-PIE` 在第 2 个随机种子中均偶发了 1 条大流在早期重传后陷入慢速退避的现象（单流吞吐跌至 0.046–0.048 Mbps、RTO 达 118–125 次），这是未开启 ECN 与 RACK-TLP 的 TCP CUBIC 在连续丢包下的随机毛刺所致，并非 `SFA-PIE` 在公平性调度上超越了 `FQ-PIE`。

### 5.2 阈值 $K$ 敏感性分析

| 阈值配置 | 短流越界/误判比例 | FCT Mean (ms) | FCT P50 (ms) | FCT P99 (ms) | 短流丢包 (%) | 短流 RTO (次/轮) | 大流 RTO (次/轮) | QDelay Mean / P99 (ms) | Jain 公平性 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| $K=15$ | 43.9%–46.5% | 209.9 | 192.8 | 515.7 | 0.68 | 14.4 | 13.4 | 18.8 / 52.7 | 0.982 |
| $K=30$ | 10.9%–12.8% | 201.3 | 187.4 | 510.1 | 0.25 | 6.8 | 25.0 | 18.5 / 50.6 | 0.964 |
| **$K=45$** | **1.19%–1.90%** | **197.8** | **190.2** | **343.8** | **0.04** | **2.0** | **0.4** | **19.0 / 52.6** | **0.995** |
| $K=70$ | 0.00% | 193.7 | 186.8 | 325.2 | 0.004 | 0.2 | 24.8 | 18.4 / 52.3 | 0.964 |
| $K=100$ | 0.00% | 193.9 | 186.3 | 327.6 | 0.006 | 0.2 | 48.8 | 18.3 / 56.6 | 0.932 |

**表 5 短流包数阈值 $K$ 敏感性扫描 5 种子汇总结果**

![图 9 短流包阈值 K 扫描对 FCT、队列延迟与丢包率的影响](../figures/exp3_ablation_k/fig_sweep_tradeoff.png)

表 5 与图 9 清晰刻画了阈值 $K$ 的“U 型拐点”权衡规律：
- **阈值过小（$K=15, 30$）**：由于本文 Web 短流为 15–75 KB（约 11–52 个数据包），$K=15$ 时有高达 **43.9%–46.5%** 的真短流数据包在尚未完成传输时便越界失去豁免，P99 FCT 停留在 515.7 ms（短流 RTO 14.4 次/轮）；$K=30$ 仍漏出 10.9%–12.8%，P99 仍为 510.1 ms。
- **甜点拐点（$K=45$）**：越界比例骤降至 1.19%–1.90%，短流 P99 FCT 从 510.1 ms 断崖式降至 **343.8 ms**，且大流运行极其平稳（0.4 次 RTO/轮，Jain = 0.995）。
- **阈值过大（$K=70, 100$）**：真短流越界率完全清零（0.00%），短流 RTO 进一步降至 0.2 次/轮（P99 325.2–327.6 ms），但收益已趋近饱和；与此同时，更大的 $K$ 将大流冷启动早期及受老化影响流的前 70–100 个包也纳入免死区，迫使随机丢包更集中地落在剩余大流包上——$K=70$（1 个种子）与 $K=100$（2 个种子）均诱发了单条大流连续丢包锁死（单流 RTO 118–119 次），导致 $K=100$ 下大流平均 RTO 飙升至 **48.8 次/轮**、Jain 公平性降至 **0.932**，队列延迟 P99 也上浮至 **56.6 ms**。

### 5.3 流表结构与内存开销消融

| 结构配置 | 计数内存 | 短流误判比例 | FCT Mean (ms) | FCT P99 (ms) | 短流丢包 (%) | 短流 RTO (次/轮) | QDelay Mean (ms) | 链路利用率 (%) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 单哈希数组（$d=1, W=64$） | 128 B | 21.96%–24.95% | 201.8 | 447.0 | 0.37 | 4.6 | 18.3 | 99.5 |
| 单哈希数组（$d=1, W=256$） | 512 B | 5.34%–6.83% | 196.1 | 358.2 | 0.08 | 2.8 | 18.4 | 99.3 |
| 单哈希数组（$d=1, W=1024$） | 2 KB | 2.36%–2.69% | 197.0 | 368.1 | 0.06 | 2.0 | 18.7 | 99.4 |
| **Count-Min Sketch（$d=3, W=1024$）** | **6 KB** | **1.19%–1.90%** | **197.8** | **343.8** | **0.04** | **2.0** | **19.0** | **99.3** |

**表 6 流表结构与内存开销消融 5 种子汇总结果**

![图 10 流表结构与宽度对短流丢包率与 RTO 的影响](../figures/exp4_ablation_sketch/fig3_drop_and_rto.png)

由表 6 与图 10 可见，流表宽度与多行哈希深度直接决定哈希碰撞导致的“真短流被大流计数器牵连误杀”概率：当仅使用 64 槽位的单哈希数组（128 B）时，约 **22%–25%** 的短流包与活跃大流发生碰撞而提前失去豁免，导致短流丢包率回升至 0.37%、P99 退化至 447.0 ms；宽度扩至 256 与 1024 后，碰撞误判快速收敛；而采用 **3 行 × 1024 槽位（6 KB）Count-Min Sketch** 后，短流丢包率降至 **0.04%**、P99 降至 **343.8 ms**。结合表 5 中同一 CMS 在 $K=70$ 下越界比例归零（0.00%）的观测结果可知，6 KB CMS 下剩余的 1.19%–1.90% 主要来自 Web 大短流本身包数大于 45，由哈希碰撞引起的短流误分类已几乎消除。

### 5.4 大流概率补偿机制消融

| 补偿模式 | FCT P50 (ms) | FCT P99 ± std (ms) | 短流丢包 (%) | 大流丢包 (%) | QDelay Mean (ms) | QDelay Std (ms) | 延迟 >30 ms 占比 | 链路利用率 (%) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 标准 PIE（对照组） | 196.2 | 1154.2 ± 298.5 | 1.27 | 0.85 | 18.32 | 11.85 | 16.2% | 99.4 |
| 无补偿 | 185.8 | 330.6 ± 34.2 | 0.03 | 0.90 | 18.39 | 11.77 | 16.2% | 99.5 |
| 静态补偿（$\alpha=1.15$） | 185.8 | 333.8 ± 19.1 | 0.04 | 0.89 | 18.47 | 11.77 | 15.6% | 99.5 |
| 自适应补偿 $1/(1-r_s)$ | 190.2 | 343.8 ± 90.3 | 0.04 | 0.94 | 18.96 | 12.32 | 18.4% | 99.3 |

**表 7 大流概率补偿模式 5 种子汇总结果**

![图 11 不同补偿模式下瓶颈排队延迟时间序列与稳态分布](../figures/exp5_ablation_comp/fig4_queue_delay.png)

表 7 揭示了一个值得诚实剖析的现象：**在当前正常 Web 负载下，显式自适应 $1/(1-r_s)$ 补偿在稳态指标上并未优于“无补偿”，反而带来了略高的排队延迟抖动与 P99 方差**（自适应模式下的队列停留时间标准差为 12.32 ms、延迟高于 30 ms 的时间占比 18.4%，而无补偿模式为 11.77 ms 与 16.2%；P99 FCT 均值也由 330.6 ms 微升至 343.8 ms）。

造成这一结果的控制论机理十分明确：在正常 Web 混跑工况下，短流数据包仅占瓶颈总到达包数的 **17.1%–20.1%**。由于 PIE 本身是一个基于排队延迟误差的**闭环 PI 反馈控制器**，当约 18% 的包被豁免丢包后，即便不做任何显式补偿，队列延迟的微小抬升也会促使 PIE 外环在数个控制周期内自动把基准概率 $p$ 调高约 1.2 倍，从而把总丢包率自然拉回稳态（大流丢包率从基准 0.85% 升至 0.90%）。相反，当自适应补偿每 15 ms 把瞬时波动的 $1/(1 - r_s)$ 因子直接乘在内环丢包判定上时，相当于叠加了一个时变前馈增益，在低短流占比稳态下反而略微放大了控制环路抖动和大流丢包峰值（0.94%）。因此，显式自适应补偿的价值并非优化低短流占比下的稳态均值，而是在短流占比快速跃升的瞬态与高占比配额守恒场景中提供即时补偿。

### 5.5 短流洪泛压测与配额有效性

| 算法配置 | FCT Mean (ms) | FCT P50 (ms) | FCT P99 (ms) | 短流丢包 (%) | 短流 RTO (次/轮) | 大流 RTO (次/轮) | QDelay Mean / P99 (ms) | 链路利用率 (%) | Jain 公平性 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `PIE` | 225.0 | 187.8 | 1172.9 | 1.92 | 47.4 | 32.4 | 18.8 / 61.2 | 97.9 | 0.959 |
| `SFA-PIE`（无配额限制，$r_{\max}=1.0$） | 183.8 | 177.6 | 318.4 | 0.00 | 0.0 | **34.8** | 20.2 / 61.7 | 97.3 | 0.962 |
| **`SFA-PIE`（启用配额，$r_{\max}=0.5$）** | **184.8** | **178.3** | **324.3** | **0.07** | **1.8** | **3.0** | **20.2 / 60.2** | **97.8** | **0.995** |
| `FQ-PIE` | 195.2 | 190.7 | 306.2 | 0.02 | 0.0 | 26.2 | 21.3 / 85.5 | 99.4 | 0.968 |

**表 8 短流洪泛压测 5 种子汇总结果**

![图 12 短流洪泛压测下的丢包率与 RTO 对比](../figures/exp6_stress_flood/fig3_drop_and_rto.png)

![图 13 短流洪泛压测下的链路利用率与大流公平性](../figures/exp6_stress_flood/fig5_utilization_fairness.png)

在短流到达间隔减半（0.04 s，每轮约 663–718 条短流，短流包平均占瓶颈总到达包的 **32.2%–35.4%**，局部泊松突刺时超越 50%）的洪泛压测中（表 8 与图 12、图 13）：
- 标准 `PIE` 遭受严重冲击，短流每轮触发 **47.4 次 RTO**，P99 FCT 高达 **1172.9 ms**；
- 关闭配额保护的 `SFA-PIE`（$r_{\max}=1.0$）虽然使短流保持了 0.00% 丢包与 0.0 次 RTO（P99 318.4 ms），但当短流窗口占比突刺升高时，无上限的 $1/(1-r_s)$ 惩罚完全砸向大流：逐流核查显示第 1 与第 2 个种子各有 1 条大流承受了 **54 次与 98 次 RTO**（吞吐跌至 0.99 与 0.42 Mbps），使大流平均 RTO 达到 **34.8 次/轮**，Jain 公平性降至 0.962（第 2 个种子跌至 0.883）；
- 开启配额限制与平滑降级的 **`SFA-PIE`（$r_{\max}=0.5$）** 在局部超限窗口将少量丢包平摊给短流（短流丢包仅 0.07%、仅 1.8 次 RTO/轮，P99 仅微增 5.9 ms 至 **324.3 ms**），却换来了**大流 RTO 从 34.8 次/轮骤降至 3.0 次/轮（降幅 91.4%）**的巨大收益，全部 5 个种子中的所有单条大流吞吐均稳定在 1.89–2.55 Mbps 之间，Jain 公平性恢复至 **0.995 ± 0.002**。

同时需诚实指出：本组预设参数下全时段平均短流占比约为 32%–35%，配额主要在局部突刺窗口触发，因此是否启用配额在全时段平均排队延迟上均为 20.2 ms；若要检验“恶意短流长期占据 60% 以上带宽”时队列是否发生持续失控，仍需在更高发流速率下追加压测。

---

## 6. 讨论与局限性

### 6.1 核心设计权衡（Trade-offs）

综合上述 6 组实验，SFA-PIE 并非在所有维度上单调占优，而是在表 9 总结的五组核心权衡中选取了工程性价比极高的折中点。

| 权衡维度 | 得到的收益 | 付出的代价 / 局限 | 对应实验依据 |
| --- | --- | --- | --- |
| **1. 单 FIFO vs. 多队列 FQ** | 仅用单 FIFO + 6 KB 固定内存即获得多队列量级的 **P99 尾延迟**（343.8 ms） | 无法让短流插队，**P50 中位数延迟**（190.2 ms）仍受 FIFO 排队限制，比 FQ-PIE 慢 ~15 ms | 主对比实验（表 4） |
| **2. 短流包数阈值 $K$** | $K=45$ 精确覆盖绝大多数 Web 短流，使覆盖内流实现 **0 RTO** | $K$ 过小导致长短流切错（P99>510 ms）；$K$ 过大（70/100）使大流 RTO 升至 48.8 次、队列 P99 升至 56.6 ms | 阈值扫描实验（表 5） |
| **3. 豁免配额上限 $r_{\max}$** | $r_{\max}=0.5$ 平滑降级将洪泛下大流 RTO 压低 **91.4%**、公平性拉回 **0.995** | 局部超配额时短流失去绝对“零丢包”（丢包 0.07%，P99 +5.9 ms） | 洪泛压测实验（表 8） |
| **4. Sketch 存储开销** | 6 KB（$3\times 1024$）CMS 基本消除哈希碰撞误伤，比 128 B 方案 P99 低 103 ms | 占用 6 KB 固定片上缓存且入队需 3 次哈希运算（高于无流感知 PIE 的零表开销） | 结构消融实验（表 6） |
| **5. 显式大流概率补偿** | 高短流占比突发时从公式上保持总丢包率 $p$ 守恒 | 在 ~18% 轻中度短流占比稳态下，与 PIE 自带的 PI 环叠加反而略增排队延迟方差（12.32 ms vs 11.77 ms） | 补偿消融实验（表 7） |

**表 9 SFA-PIE 核心设计权衡总结**

### 6.2 关键局限性与待验证边界

针对实际网络部署中可能面临的边界条件，本文明确区分“已证实结论”与“尚待进一步实验验证的边界”：

1. **单队列中位数的物理极限**：SFA-PIE 只能消除随机丢包诱发的 RTO 长尾，不能消除“队头大流在途数据包”引起的正常排队等待。因此只要瓶颈队列维持 15–20 ms 的排队目标，单 FIFO 下短流 P50 的改善空间就存在天然上限。
2. **固定包数阈值 $K$ 随链路规模与业务分布的变化**：本文的 $K=45$ 匹配 20 Mbps 链路与 15–75 KB Web 流分布。当链路带宽扩展至 100 Mbps/1 Gbps、或短流变为更大体积的 RPC/分段媒体请求时，固定包数阈值可能过小而失效（已有实验尚未覆盖跨带宽与跨 RTT 敏感性）；此外，若攻击者故意将长连接拆分为多个小于 $K$ 个包的独立短连接并发发送，虽然配额 $r_{\max}$ 能够通过平滑降级避免队列失控和大流饿死，但也会连带使同一窗口内的合法短流失去部分豁免保护。
3. **重度持续洪泛（$r_s > 60\%$）尚未压满**：现有洪泛压测全时段平均短流包占比为 32%–35%，虽已触发局部配额与明显的保护差异，但尚需增加短流并发密度（使 $r_s$ 持续高于 $r_{\max}$）以验证高稳态负载下的延迟收敛性。
4. **端侧现代传输特性（RACK-TLP 与 ECN）的影响**：本文实验固定关闭 ECN 并采用传统 DupAck/SACK 丢包恢复（无 RACK-TLP）。根据 **RFC 8985 [14]**，RACK-TLP 通过基于时间的乱序判断与尾包主动探测（TLP）能够显著减少短流尾包丢失引发的 RTO；若部署在全面开启 RACK-TLP 或 ECN 的端到端生态中，传统 PIE 的短流 P99 基准本身有望改善，SFA-PIE 相对优势的保留幅度仍有待实测验证。

---

## 7. 结论与未来工作

针对混合流量场景下传统单队列 AQM 误伤短流并诱发 TCP RTO 长尾延迟的问题，本文设计并系统评估了轻量级单队列算法 **SFA-PIE**。通过将 6 KB Count-Min Sketch 流长估算、定时右移减半老化、阈值豁免与概率补偿、以及基于 $r_{\max}$ 的平滑配额降级融入 RFC 8033 PIE 框架，SFA-PIE 在保持单 FIFO 架构、99.3% 链路利用率与约 19 ms 平均排队延迟的前提下，将短流 P99 FCT 从 1154.2 ms 降至 **343.8 ms**（降幅 **70.2%**），在 20 Mbps 混合负载下达到了多队列方案 FQ-PIE/FQ-CoDel 同等的尾延迟水平，同时在短流洪泛突刺中凭借配额机制有效保护了大流吞吐与公平性。

围绕本文识别出的局限性，未来工作将在三方面展开：（1）补充 100 Mbps 高带宽、不同 RTT 及 $r_s > 60\%$ 持续重度洪泛下的泛化测试，并探索随链路带宽延迟积（BDP）自适应调整的动态字节/包数阈值；（2）在端侧开启 **RACK-TLP** 与 **ECN** 的条件下重新评估 SFA-PIE 与基准 PIE 的性能差距，验证混合协议部署环境下的收益边界；（3）针对轻度负载下显式补偿带来的轻微环路抖动，研究仅在短流占比变化率或 $r_s$ 超过死区阈值时按需激活的平滑前馈补偿策略。

---

## 参考文献

[1] S. Floyd and V. Jacobson, "Random Early Detection Gateways for Congestion Avoidance," *IEEE/ACM Transactions on Networking*, vol. 1, no. 4, pp. 397–413, Aug. 1993.

[2] K. Nichols and V. Jacobson, "Controlling Queue Delay," *Communications of the ACM*, vol. 55, no. 7, pp. 42–50, Jul. 2012.

[3] R. Pan, P. Natarajan, F. Baker, and G. White, "Proportional Integral Controller Enhanced (PIE): A Lightweight Control Scheme to Address the Bufferbloat Problem," IETF RFC 8033, Feb. 2017.

[4] R. Pan, B. Prabhakar, and K. Psounis, "CHOKe — A Stateless Active Queue Management Scheme for Approximating Fair Bandwidth Allocation," *Proc. IEEE INFOCOM*, 2000.

[5] R. Mahajan, S. Floyd, and D. Wetherall, "Controlling High-Bandwidth Flows at the Congested Router," *Proc. IEEE ICNP*, 2001.

[6] W. Feng, K. G. Shin, D. D. Kandlur, and D. Saha, "Stochastic Fair Blue: A Queue Management Algorithm for Enforcing Fairness," *Proc. IEEE INFOCOM*, 2001.

[7] R. Pan, L. Breslau, B. Prabhakar, and S. Shenker, "Approximate Fairness through Differential Dropping," *ACM SIGCOMM Computer Communication Review*, vol. 33, no. 2, Apr. 2003.

[8] W. Bai, L. Chen, K. Chen, D. Han, C. Tian, and H. Wang, "Information-Agnostic Flow Scheduling for Commodity Data Centers," *Proc. USENIX NSDI*, 2015.

[9] B. Briscoe, K. De Schepper, M. Bagnulo, and G. White, "Low Latency, Low Loss, and Scalable Throughput (L4S) Internet Service: Architecture," IETF RFC 9330, Jan. 2023.

[10] K. De Schepper, B. Briscoe, and G. White, "Dual-Queue Coupled Active Queue Management (AQM) for Low Latency, Low Loss, and Scalable Throughput (L4S)," IETF RFC 9332, Jan. 2023.

[11] T. Høiland-Jørgensen, P. McKenney, D. Taht, J. Gettys, and E. Dumazet, "The Flow Queue CoDel Packet Scheduler and Active Queue Management Algorithm," IETF RFC 8290, Jan. 2018.

[12] G. Ramakrishnan, M. Bhasi, V. Saicharan, L. Monis, S. D. Patil, and M. P. Tahiliani, "FQ-PIE Queue Discipline in the Linux Kernel: Design, Implementation and Challenges," *Proc. IEEE LCN Symposium*, 2019.

[13] G. Cormode and S. Muthukrishnan, "An Improved Data Stream Summary: The Count-Min Sketch and Its Applications," *Journal of Algorithms*, vol. 55, no. 1, pp. 58–75, Apr. 2005.

[14] Y. Cheng, N. Cardwell, N. Dukkipati, and P. Jha, "The RACK-TLP Loss Detection Algorithm for TCP," IETF RFC 8985, Feb. 2021.
