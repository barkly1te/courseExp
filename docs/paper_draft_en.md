# SFA-PIE: Lightweight Single-Queue Active Queue Management for Short-Flow Tail Latency Optimization

---

## Abstract

When long-lived bulk transfers (elephant flows) coexist with latency-sensitive Web transfers (short flows) over a shared bottleneck link, traditional DropTail buffers suffer from severe bufferbloat, whereas conventional single-queue Active Queue Management (AQM) schemes (such as RED, CoDel, and PIE) inadvertently penalize short flows via flow-agnostic random early drops. Because short flows contain only tens of packets, a single dropped packet frequently triggers costly TCP Retransmission Timeouts (RTOs), inflating the 99th-percentile Flow Completion Time (P99 FCT) into the sub-second to multi-second regime. Multi-queue flow-isolation schedulers such as FQ-CoDel and FQ-PIE eliminate this tail latency inflation, but at the cost of maintaining large numbers of per-flow queues and deficit round-robin scheduling state.

To bridge this gap, we propose **SFA-PIE (Short-Flow-Aware PIE)**, a lightweight single-queue AQM algorithm. Retaining a single First-In-First-Out (FIFO) queue and PIE's Proportional-Integral (PI) delay controller, SFA-PIE augments the enqueue path with three bounded-overhead components: (1) a fixed 6 KB Count-Min Sketch (CMS) with saturating 16-bit unsigned counters and periodic right-shift halving aging piggybacked on PIE's control timer to estimate cumulative packet counts per 5-tuple; (2) random early drop exemption for short flows within packet threshold $K$, paired with configurable elephant-flow drop-probability compensation (none, static, and adaptive $1/(1 - r_s)$); and (3) a smooth quota-degradation rule bounded by a maximum short-flow exemption share $r_{\max}$ that preserves aggregate drop-rate conservation under heavy short-flow arrivals.

Extensive 5-seed evaluations (150 simulation runs across 6 experiment groups) in NS-3 show that on a 20 Mbps bottleneck with mixed TCP CUBIC traffic, SFA-PIE reduces short-flow packet loss from **1.27%** to **0.04%**, cuts short-flow RTOs from **15.8** to **2.0 per run**, and lowers short-flow **P99 FCT by 70.2% (from 1154.2 ms to 343.8 ms)** relative to standard PIE—matching multi-queue FQ-PIE (361.7 ms) and FQ-CoDel (410.1 ms)—while sustaining **99.3%** link utilization and a **19.0 ms** mean queuing delay. Per-flow analysis confirms **zero RTOs** across all short flows covered within $K = 45$ packets. Under doubled short-flow arrival stress, enabling the quota $r_{\max} = 0.5$ reduces elephant-flow RTOs by **91.4%** (from 34.8 to 3.0 per run) and restores Jain's fairness index from 0.962 to **0.995** at a minimal +5.9 ms cost to short-flow P99 FCT. We also candidly characterize the median (P50) floor inherent to single-FIFO queuing and the trade-offs of explicit drop compensation under light short-flow loads.

**Keywords**: Active Queue Management; Short-Flow Tail Latency; PIE; Count-Min Sketch; TCP RTO; Network Simulation

---

## 1. Introduction

In enterprise edge gateways, campus access routers, and data-center border switches, throughput-oriented long-lived transfers (such as bulk file downloads, video streams, and backup synchronization, hereafter *elephant flows*) routinely share bottleneck links with latency-sensitive transient transfers (such as Web object fetches, RPC calls, and API responses, hereafter *short flows*). Multiplexing these two traffic classes in a single router buffer exposes a classic dilemma in queue management.

On the one hand, under traditional **DropTail** queuing, greedy elephant flows continuously expand their congestion windows until the buffer remains persistently full, creating severe **bufferbloat** that forces even un-dropped short flows to suffer over a hundred milliseconds of queuing delay. On the other hand, while single-queue Active Queue Management (AQM) schemes—represented by **RED [1], CoDel [2], and PIE [3]**—successfully regulate average queuing delay around a low target (e.g., 15 ms) via proactive early dropping, their drop decisions are completely **flow-agnostic**. An elephant flow maintains hundreds or thousands of packets in flight, so losing one or two packets is readily repaired by duplicate acknowledgments (DupAcks) and Selective Acknowledgments (SACK) via fast recovery. By contrast, a typical Web short flow comprises only ten to fifty packets. Losing a SYN packet, a trailing packet in the flight, or a packet when the congestion window is small frequently prevents the sender from receiving three DupAcks, leaving no recourse other than waiting for at least one minimum Retransmission Timeout (200 ms in our setup) or exponentially backed-off **TCP RTOs**, which severely inflates tail Flow Completion Time (P99 FCT).

Figures 1 and 2 illustrate this empirical gap across a 5-seed baseline evaluation. Under `DropTail`, mean queuing delay reaches **146.9 ms** and short-flow P99 FCT climbs to **2095.1 ms**. Single-queue `PIE` lowers mean queuing delay to **18.3 ms** and cuts median completion time (P50 FCT) from 604.7 ms to **196.2 ms**, yet still drops **1.27%** of short-flow packets and triggers **15.8 short-flow RTOs per run**, driving P99 FCT to **1154.2 ms** (nearly six times the median). By contrast, multi-queue flow-isolation schedulers `FQ-PIE` and `FQ-CoDel` hash flows into separate sub-queues served by deficit round-robin (DRR), enabling `FQ-PIE` to achieve **0.0** short-flow RTOs and a **361.7 ms** P99 FCT.

![Figure 1 Short-flow FCT CDF across baseline AQM algorithms](../figures/exp1_baseline/fig1_fct_cdf.png)

![Figure 2 Packet drop rates and short-flow RTO breakdown across baseline algorithms](../figures/exp1_baseline/fig3_drop_and_rto.png)

Although `FQ-PIE` and `FQ-CoDel` deliver strong short-flow protection, maintaining thousands of per-flow queues, flow hash tables, and DRR scheduling state imposes non-trivial implementation overhead in strictly single-FIFO hardware pipelines or resource-constrained buffers. This motivates our central research question: **Can a single-FIFO AQM scheme, augmented solely with bounded-memory flow-length estimation and differential drop control, eliminate the RTO-induced short-flow tail latency of flow-agnostic AQM—matching the P99 FCT of multi-queue isolation—while preserving target queuing delay, near-full link utilization, and robustness against short-flow flooding?**

Achieving this goal is not a matter of naively grafting packet counting onto an existing AQM; three coupled technical challenges must be resolved simultaneously:

1. **Online flow-length tracking and reset-free aging in minimal fixed memory**: Routers cannot observe total flow sizes a priori, nor can they allocate unbounded per-flow state. Periodically zeroing the sketch to reclaim space would abruptly misclassify active elephant flows as "new short flows" and grant them repeated unwarranted exemptions, whereas omitting aging allows stale counters from completed short flows to accumulate and inflate hash collisions against newly arriving short flows.
2. **Coupling short-flow exemption with single-queue delay feedback**: Exempting short flows inside a single FIFO queue reduces aggregate dropping authority. Coordinating elephant-flow drop compensation with PIE's native Proportional-Integral (PI) delay controller—without destabilizing queuing delay or amplifying loop jitter under light short-flow shares—requires careful control-loop analysis.
3. **Abuse resistance and smooth degradation under short-flow flooding**: Under heavy short-flow concurrency or connection-splitting attacks (breaking bulk traffic into many short connections), unbounded exemption pushes the entire congestion burden onto elephant flows and risks starving them. Conversely, a naive binary on/off quota threshold can induce abrupt control oscillations near the boundary.

To address these challenges without requiring end-host modifications (such as ECN or multi-priority queues), we design and evaluate **SFA-PIE (Short-Flow-Aware PIE)**. Our main contributions and innovations are:

1. **Fixed-memory flow estimation with reset-free periodic halving**: Retaining a single FIFO queue and PIE's delay controller, SFA-PIE employs a fixed 6 KB ($d=3, W=1024$) Count-Min Sketch with 16-bit saturating counters to estimate cumulative 5-tuple packet counts, coupled with periodic right-shift halving ($c \leftarrow c \gg 1$) driven by PIE's control timer. This decays finished short flows smoothly while keeping active elephants safely above the classification threshold.
2. **Drop-rate-conserving smooth quota degradation and differential compensation**: After enforcing physical buffer capacity drops, SFA-PIE exempts short flows within packet threshold $K$ and exemption quota $r_{\max}$, while applying a continuous, total-drop-rate-conserving smooth degradation rule when the short-flow fraction exceeds $r_{\max}$ (gracefully collapsing to standard PIE as $r_s \to 1$). For elephant flows, it supports `none`, `static`, and `adaptive` $1/(1 - r_s)$ compensation with zero-denominator protection and strict equivalence to PIE at $K = 0$.
3. **Mechanistic attribution and multi-dimensional ablation evaluation**: Across 150 simulation runs (5 random seeds across 6 experiment groups), we demonstrate a 70.2% reduction in P99 FCT with **zero RTOs** for all short flows within $K=45$, and empirically uncover the U-shaped inflection of threshold $K$, the collision-elimination knee at 6 KB CMS memory, and the loop-gain trade-off between explicit compensation and PIE's closed-loop controller under light short-flow loads.

---

## 2. Related Work

Prior efforts to balance router state overhead, queuing latency, bandwidth fairness, and short-flow completion time fall into four broad categories, summarized in Table 1.

### 2.1 Flow-Agnostic Single-Queue AQM

**RED [1]** pioneered proactive probabilistic dropping based on an exponentially weighted moving average of queue length to mitigate global TCP synchronization and tail-drop bufferbloat, though its static thresholds remain sensitive to link load. To eliminate queue-length tuning, **CoDel [2]** directly tracks packet sojourn time in the queue and triggers dropping on a square-root schedule whenever minimum sojourn delay stays above a target (e.g., 5 ms) over an interval. **PIE (RFC 8033) [3]** instead uses a periodic Proportional-Integral (PI) controller to update the baseline drop probability $p$ from queuing delay deviations relative to a target reference (default 15 ms) and delay trends, incorporating burst allowance and derandomization without requiring per-packet timestamping. Because RED, CoDel, and PIE treat all flows identically, short flows remain vulnerable to random early drops and ensuing RTOs.

### 2.2 Lightweight Flow-State Single-Queue Schemes

Several single-queue designs introduce compact state to differentiate flows without full per-flow queuing. **CHOKe [4]** randomly draws a queued packet upon arrival and drops both if their flow identifiers match, penalizing high-rate or unresponsive flows. **RED-PD [5]** tracks recently dropped high-bandwidth flows in a "penalty box" for preferential dropping. **SFB [6]** uses multi-level Bloom-filter-like hash bins to rate-limit non-responsive flows in compact memory, while **AFD [7]** combines lightweight arrival-rate estimation with differential dropping to approximate fair sharing. However, all of these schemes primarily target **throughput fairness and throttling aggressive or unresponsive elephant flows**, rather than protecting short TCP flows from early-stage RTO fragility. Inspired by sublinear stream summarization via **Count-Min Sketch [13]**, SFA-PIE adapts compact frequency tracking to **RFC 8033 PIE** and unifies **reset-free periodic halving aging, continuous drop-rate-conserving quota degradation, and elephant compensation** within a single FIFO queue, evaluating each component via controlled ablations under mixed TCP CUBIC + SACK traffic.

### 2.3 Information-Agnostic Scheduling and Dual-Queue Architectures

In data centers, **PIAS [8]** observes that switches lack prior knowledge of flow sizes and therefore emulates Shortest Job First (SJF) via a Multi-Level Feedback Queue (MLFQ) built atop commodity strict-priority queues, demoting flows as their transmitted bytes cross thresholds. PIAS reduces both median and tail FCT, but requires multiple hardware priority queues and careful threshold tuning. For wide-area low latency, the **L4S architecture (RFC 9330) [9]** and **DualPI2 (RFC 9332) [10]** isolate scalable L4S congestion controls (e.g., DCTCP or Prague) from classic TCP in coupled dual queues using Explicit Congestion Notification (ECN) marking. In contrast, SFA-PIE targets **legacy single-FIFO deployments with standard TCP and no end-host ECN/L4S cooperation**, operating purely via router-side drop selection.

### 2.4 Multi-Queue Flow Isolation

**FQ-CoDel (RFC 8290) [11]** and **FQ-PIE [12]** combine stochastic flow hashing, DRR scheduling, per-flow CoDel/PIE instances, and sparse-flow prioritization so newly arriving short flows bypass heavy elephant queues altogether. While representing a practical upper bound on isolation, they require maintaining thousands of flow queues and scheduler lists. SFA-PIE does not aim to match the P50 queuing advantage of DRR scheduling; instead, it trades per-flow isolation complexity for a single FIFO plus 6 KB of memory to achieve comparable P99 tail latency.

| Scheme | Queues | State / Memory Overhead | Differentiation Signal | Flooding Resistance | Primary Short-Flow Benefit | Relationship to SFA-PIE |
| --- | --- | --- | --- | --- | --- | --- |
| **DropTail** | 1 (FIFO) | $O(1)$ | None | None | None (severe bufferbloat) | Legacy baseline |
| **RED / CoDel / PIE [1–3]** | 1 (FIFO) | $O(1)$ | None | None | Bounds delay, but hurts short flows | Direct single-queue baselines |
| **CHOKe / RED-PD / SFB / AFD [4–7]** | 1 (FIFO) | Minimal (sampling / small table) | Queue share / rate / loss history | Targets heavy flows | Throughput fairness | Inspiration for lightweight flow tracking |
| **PIAS [8]** | Multi-priority queues | Host/switch thresholds + priority queues | Cumulative bytes | Relies on priority queues | Lowers both P50 and P99 | Data-center multi-priority scheduling |
| **DualPI2 / L4S [9, 10]** | 2 (coupled) | 2 queue states | ECN / L4S marking | Coupled classic controller | Ultra-low latency & zero loss for L4S | Requires end-host ECN/L4S support |
| **FQ-CoDel / FQ-PIE [11, 12]** | $N$ (1024 default) | High ($N$ queues + DRR state) | 5-tuple hash isolation | Per-flow isolation | Lowers both P50 and P99 | Multi-queue upper-bound reference |
| **SFA-PIE (Ours)** | **1 (FIFO)** | **Fixed 6 KB ($3\times 1024$ CMS)** | **5-tuple cumulative packets $\le K$** | **Smooth quota $r_{\max}$ degradation** | **Eliminates drop RTOs in 1 FIFO; FQ-level P99** | **Proposed algorithm** |

**Table 1 Design-space comparison of queue management and flow scheduling schemes**

---

## 3. SFA-PIE Algorithm Design

SFA-PIE preserves the physical single-FIFO buffer and PIE's PI delay control loop while augmenting the enqueue path to identify early-stage short flows, shield them from random early drops within a bounded quota, and prevent elephant starvation or flooding abuse. Figure 3 illustrates the complete packet-arrival decision pipeline.

```mermaid
flowchart TD
    A["Packet Arrival at Enqueue"] --> B{"Physical Queue Full?<br/>Queued + Packet > Buffer Limit"}
    B -- "Yes" --> C["Execute Tail/Forced Drop<br/>Skip Sketch Update; Reset AccuProb"]
    B -- "No" --> D["Update Count-Min Sketch<br/>d-row 5-tuple Hash & Saturating Increment<br/>Estimate c_hat = min_r CMS[r][h_r(pkt)]"]
    D --> E{"Flow Classification:<br/>K > 0 and c_hat <= K ?"}
    E -- "Yes (Short Flow)" --> F["Increment Window Short Counter<br/>Check PIE Burst & Min-Queue Safeguards"]
    E -- "No (Elephant Flow)" --> G["Increment Window Elephant Counter<br/>Check PIE Burst & Min-Queue Safeguards"]
    F --> H{"Short-Flow Share r_s <= r_max ?"}
    H -- "Yes (Within Quota)" --> I["Exempt from Early Drop (p_eff = 0)"]
    H -- "No (Quota Exceeded)" --> J["Smooth Degradation:<br/>p_eff = p * (r_s - r_max) / (r_s * (1 - r_max))"]
    G --> K["Compute Elephant p_eff:<br/>none: p<br/>static: min(1, alpha * p)<br/>adaptive: min(1, p / (1 - min(r_s, r_max)))"]
    I --> L["Enqueue into Single FIFO Queue"]
    J --> M{"Random Draw u <= p_eff ?"}
    K --> M
    M -- "Yes" --> N["Execute Proactive Early Drop"]
    M -- "No" --> L
```

**Figure 3 Enqueue decision and differential drop-control workflow of SFA-PIE**

### 3.1 Count-Min Sketch Flow Estimation and Periodic Halving Aging

To avoid dynamic memory allocation or linked-list lookups, SFA-PIE maintains a pre-allocated flat 2D array of 16-bit unsigned (`uint16_t`) counters, forming a **Count-Min Sketch (CMS) [13]** of depth $d$ (default $d=3$) and width $W$ (default $W=1024$), consuming a fixed $2 \times d \times W = 6144$ bytes (6 KB).

Each arriving packet $x$ is first checked against the physical queue limit. If admitting $x$ exceeds the buffer capacity, it undergoes a forced drop immediately **without updating the sketch**—ensuring short flows cannot bypass physical limits and dropped overflow packets do not pollute flow estimates. Otherwise, SFA-PIE computes $d$ independent 5-tuple (source/destination IP, protocol, source/destination ports) Murmur3 hash indices:
$$j_r = \operatorname{Hash}_5(x, s_r) \bmod W, \quad r \in \{0, 1, \dots, d-1\}$$
using distinct 32-bit odd perturbation salts $s_r = \text{0x9e3779b9} \cdot (r + 1)$. The $d$ indexed cells undergo a **saturating increment** (clamped at $65535$ to prevent counter wrap-around from reclassifying long elephants as short flows), and the estimated cumulative flow count is taken as the minimum across rows:
$$\hat{c}(x) = \min_{0 \le r < d} \text{CMS}[r][j_r]$$
Because CMS admits only one-sided overestimation errors from hash collisions ($\hat{c} \ge c_{\text{true}}$), sufficiently wide rows prevent short flows from colliding with elephants across all $d$ rows simultaneously. A packet is classified as belonging to a short flow if $K > 0$ and $\hat{c}(x) \le K$, and to an elephant flow otherwise. Notably, setting $K = 0$ routes all packets through the unmodified elephant branch with zero exemption, strictly degenerating SFA-PIE to standard PIE.

To prevent stale counts from finished short flows from saturating the sketch over time, SFA-PIE avoids periodic zeroing—which would erase active elephant history and repeatedly grant them $K$ free packets—and instead piggybacks on PIE's control update timer $\Delta t$ (default 15 ms). Whenever elapsed time reaches the aging interval $T_{\text{age}}$ (default 1500 ms), every cell is halved via a single bit-shift:
$$\text{CMS}[r][j] \leftarrow \text{CMS}[r][j] \gg 1$$
Active elephant flows transmit hundreds to thousands of packets per 1.5 s and remain well above $K$ after halving (e.g., $65535 \gg 1 = 32767 \gg K$), whereas inactive short flows decay exponentially to zero.

### 3.2 Short-Flow Ratio Tracking and Elephant-Flow Drop Compensation

Every control interval $\Delta t$, PIE updates its baseline drop probability $p$ via its PI controller. Over each $\Delta t$ window, SFA-PIE counts arriving short-flow packets $n_s$ and total packets $n_{\text{tot}}$; whenever $n_{\text{tot}} > 0$, it updates an exponentially weighted moving average (EWMA, $\alpha_r = 0.25$) of the short-flow traffic share $r_s \in [0, 1]$:
$$r_s \leftarrow (1 - \alpha_r) r_s + \alpha_r \cdot \frac{n_s}{n_{\text{tot}}}$$
Before probabilistic dropping, SFA-PIE retains all RFC 8033 burst-allowance and work-conserving safeguards (skipping early drops when prior delay is below half the reference and $p < 0.2$, or when fewer than 2 packets are queued). Thereafter, for an elephant packet ($\hat{c} > K$), three configurable compensation modes determine the effective drop probability $p_{\text{eff}}$:
- **None**: $p_{\text{eff}} = p$, relying on PIE's outer PI integral loop to raise $p$ gradually;
- **Static**: $p_{\text{eff}} = \min(1,\, \alpha_{\text{static}} \cdot p)$, scaling by a fixed multiplier (default $\alpha_{\text{static}} = 1.15$);
- **Adaptive**: Bounded by the maximum exemption quota $r_{\max} \in [0, 1]$, let $\tilde{r}_s = \min(r_s, r_{\max})$. To preserve aggregate drop rate, elephant drop probability is scaled as:
$$p_{\text{eff}} = \begin{cases} \mathbb{I}(p > 0), & \text{if } 1 - \tilde{r}_s \le 10^{-9} \\ \min\left(1,\; \dfrac{p}{1 - \tilde{r}_s}\right), & \text{otherwise} \end{cases}$$
explicitly guarding against division by zero when $r_s = r_{\max} = 1.0$.

### 3.3 Smooth Quota Degradation for Short-Flow Flooding

If short flows surge concurrently—or if a sender splits bulk data across many short connections to evade drops—unbounded exemption concentrates all congestion signaling onto elephant flows and degrades queue stability. SFA-PIE therefore enforces a short-flow exemption quota $r_{\max}$ (default $0.5$):

- When $r_s \le r_{\max}$, short flows receive full random-drop exemption ($p_{\text{short}} = 0$);
- When $r_s > r_{\max}$, **smooth quota degradation** assigns short flows a proportional share of the excess drop burden:
$$p_{\text{short}} = \operatorname{clamp}\!\left(p \cdot \frac{r_s - r_{\max}}{r_s (1 - r_{\max})},\; 0,\; 1\right)$$
falling back to $p_{\text{short}} = p$ if $r_s(1 - r_{\max}) \le 10^{-9}$.

This formulation guarantees three analytical properties: (1) **Continuity at the threshold**, since $p_{\text{short}} = 0$ at $r_s = r_{\max}$, avoiding bang-bang oscillations; (2) **Exact aggregate drop-rate conservation** (away from probability clipping at 1):
$$r_s \cdot p_{\text{short}} + (1 - r_s) \cdot p_{\text{elephant}} = r_s \cdot p \frac{r_s - r_{\max}}{r_s(1 - r_{\max})} + (1 - r_s) \cdot \frac{p}{1 - r_{\max}} = p$$
matching PIE's target aggregate drop rate $p$; and (3) **Graceful collapse**, as $r_s \to 1$ yields $p_{\text{short}} \to p$, seamlessly reducing SFA-PIE to standard PIE under 100% short-flow flooding.

### 3.4 Pseudocode and Complexity Analysis

```text
Algorithm 1: SFA-PIE Enqueue Control and Periodic Update
--------------------------------------------------------------------
Input: Arriving packet pkt, threshold K, CMS dimensions (d, W), quota r_max, Mode

On Packet Arrival (pkt):
  1. if CurrentQueueSize + Size(pkt) > BufferLimit:
       Drop(pkt, TailDrop); ResetAccuProb(); return false
  2. estCount <- 65535
     for r = 0 to d - 1:
       idx <- Hash5Tuple(pkt, salt[r]) mod W
       if CMS[r][idx] < 65535: CMS[r][idx] <- CMS[r][idx] + 1
       estCount <- min(estCount, CMS[r][idx])
  3. isShort <- (K > 0) and (estCount <= K)
     n_tot <- n_tot + 1; if isShort: n_s <- n_s + 1
  4. if PIE_Active and Pass_PIE_Safeguards(pkt):
       p <- BaseDropProb (scaled by Size(pkt)/MeanPktSize in byte mode)
       if isShort:
         if r_s <= r_max: p_eff <- 0            // Exempt within quota
         else: p_eff <- clamp(p * (r_s - r_max) / (r_s * (1 - r_max)), 0, 1)
       else:
         p_eff <- Compensate(p, Mode, min(r_s, r_max), alpha_static)
       if Uniform(0, 1) <= p_eff:
         Drop(pkt, EarlyDrop); ResetAccuProb(); return false
  5. Enqueue(pkt, SingleFIFO); return true

On Control Timer (every Delta_t = 15 ms):
  1. if n_tot > 0:
       r_s <- (1 - alpha_r) * r_s + alpha_r * (n_s / n_tot)
       n_s <- 0; n_tot <- 0
  2. agingElapsed <- agingElapsed + Delta_t
     while agingElapsed >= T_age:
       for all cell in CMS: cell <- cell >> 1
       agingElapsed <- agingElapsed - T_age
  3. Update BaseDropProb p via RFC 8033 PI controller
```

**Complexity Analysis**: Enqueue processing performs $d$ (default 3) 5-tuple hashes and $O(1)$ arithmetic operations per packet, yielding strict $O(d) = O(1)$ per-packet complexity; dequeue remains a plain $O(1)$ FIFO pop without multi-queue arbitration. Periodic aging scans a contiguous $3 \times 1024$ array (3,072 16-bit entries) once every 1.5 s, incurring negligible data-plane overhead. Memory footprint is strictly constant at $2dW$ bytes (6 KB by default), independent of active flow concurrency.

---

## 4. Experimental Setup and Baseline Verification

### 4.1 Simulation Implementation and Correctness Verification

We implement SFA-PIE in the **NS-3 (ns-3.49)** discrete-event network simulator and evaluate it against built-in DropTail, RED, CoDel, PIE, FQ-PIE, and FQ-CoDel queue disciplines under identical topologies, transport stacks, and traffic generators. SFA-PIE relies solely on 5-tuple packet hashing to estimate cumulative packet counts without inspecting transport payload state or maintaining per-flow queues.

Prior to full-scale experiments, we verified boundary and degeneration correctness: confirming that short-flow packets remain strictly bounded by physical queue capacity, sketch counters saturate safely at 65,535 without wrap-around, periodic halving halves counts accurately over aging intervals, and `r_max = 1.0` exhibits zero numerical division-by-zero anomalies. Moreover, in a zero-short-flow control scenario with $K = 0$ and compensation disabled, SFA-PIE produced an identical packet-drop sequence, elephant throughput, and mean queuing delay to standard PIE, confirming that all observed performance differences stem purely from short-flow awareness and differential dropping.

### 4.2 Topology, Traffic Model, and Experiment Matrix

Experiments employ a standard single-bottleneck dumbbell topology: on the sender side, 1 foreground short-flow source and 6 background elephant-flow sources connect via 100 Mbps access links to bottleneck router $R_0$, traverse a single 20 Mbps bottleneck link (10 ms one-way propagation delay) to $R_1$, and fan out to symmetric receivers. Access links have 5 ms one-way delay, yielding a 40 ms base RTT. The reverse ACK path uses an amply provisioned FIFO buffer to prevent reverse-path drops, and the bottleneck link's NIC transmission queue is capped at 1 packet so all queuing and AQM actions occur inside the tested queue discipline. Tables 2 and 3 summarize the configuration and experiment suite.

| Category | Parameter | Value | Notes |
| --- | --- | --- | --- |
| **Bottleneck** | Link Bandwidth / One-Way Delay | 20 Mbps / 10 ms | Base RTT = 40 ms (5 ms one-way access) |
| **Buffer** | Queue Capacity / Target Delay | 300 packets / 15 ms | 300 packets $\approx$ 180 ms max buffer |
| **TCP Stack** | Congestion Control / ICW / MSS | TCP CUBIC / 10 / 1448 B | SACK enabled, ECN disabled, Min RTO = 200 ms |
| **Background** | Concurrent Elephant Flows | 6 persistent flows | Continuously saturated across the run |
| **Foreground** | Short-Flow Size / Arrival Interval | Web (15–75 KB) / 0.08 s mean | Poisson arrivals (~12.5 flows/s); flooding test: 0.04 s (20–45 KB) |
| **Time Window** | Duration / Warmup / Drain Tail | 35 s / 5 s / 3 s | First 5 s excluded; arrivals stop 3 s before end for complete FCTs |
| **SFA-PIE Defaults** | $K$ / Sketch / Aging / Quota / Comp. | 45 / $3\times 1024$ / 1500 ms / 0.5 / Adaptive | Fixed sketch footprint: 6,144 B |

**Table 2 Simulation topology, transport stack, and default parameter configuration**

| Experiment Group | Objective | Evaluated Variants | Seeds × Variants |
| --- | --- | --- | --- |
| **1. Baseline Comparison** | Reproduce single-queue RTO tail vs. multi-queue isolation | DropTail, RED, CoDel, PIE, FQ-PIE, FQ-CoDel | 5 × 6 = 30 |
| **2. Main Evaluation** | 7-way comparison of SFA-PIE vs. single- & multi-queue AQM | 6 baselines + SFA-PIE | 5 × 7 = 35 |
| **3. Threshold $K$ Sweep** | Identify inflection point between leakage and elephant cost | $K \in \{15, 30, 45, 70, 100\}$ | 5 × 5 = 25 |
| **4. Flow Table Ablation** | Quantify collision misclassification vs. memory footprint | Single array $d=1$ ($W=64, 256, 1024$) vs. CMS ($d=3, W=1024$) | 5 × 4 = 20 |
| **5. Compensation Ablation** | Compare steady-state effect of elephant drop compensation | PIE baseline, None, Static ($\alpha=1.15$), Adaptive $1/(1-r_s)$ | 5 × 4 = 20 |
| **6. Flooding Stress Test** | Validate quota $r_{\max}$ protection under doubled arrival rate | PIE, SFA-PIE (No Quota), SFA-PIE ($r_{\max}=0.5$), FQ-PIE | 5 × 4 = 20 |

**Table 3 Overview of the 6 formal experiment groups (150 independent simulation runs)**

Every configuration is executed across 5 independent random seeds and verified for output completeness. Short-flow FCT percentiles (P50/P95/P99) are computed by pooling all completed short flows across the 5 seeds for stable tail estimation, while per-run metrics and error bars represent cross-seed means and standard deviations.

---

## 5. Evaluation

### 5.1 Main Comparison

Table 4 reports the 5-seed summary across all 7 schemes in the main evaluation (all algorithms achieved a **100%** short-flow completion rate), and Figures 4–8 present the corresponding FCT CDF, percentile bars, drop/RTO breakdown, queue delay time series, and utilization/fairness trade-offs.

| Algorithm | FCT Mean (ms) | FCT P50 (ms) | FCT P95 (ms) | FCT P99 ± std (ms) | Short Drop (%) | Short RTOs/Run | QDelay Mean (ms) | Link Util (%) | Jain Fairness |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `DropTail` | 757.0 | 604.7 | 1524.6 | 2095.1 ± 270.6 | 4.06 | 34.6 | 146.9 | 100.0 | 0.872 |
| `RED` | 223.3 | 193.9 | 410.2 | 645.2 ± 270.4 | 1.38 | 16.8 | 18.3 | 99.6 | 0.965 |
| `CoDel` | 211.0 | 184.1 | 401.4 | 790.5 ± 255.9 | 1.12 | 18.2 | 13.5 | 99.5 | 0.993 |
| `PIE` | 225.1 | 196.2 | 398.8 | 1154.2 ± 298.5 | 1.27 | 15.8 | 18.3 | 99.4 | 0.965 |
| **`SFA-PIE (Ours)`** | **197.8** | **190.2** | **286.8** | **343.8 ± 90.3** | **0.04** | **2.0** | **19.0** | **99.3** | **0.995** |
| `FQ-PIE` | 188.1 | 175.0 | 298.7 | 361.7 ± 33.0 | 0.04 | 0.0 | 19.7 | 99.8 | 0.968 |
| `FQ-CoDel` | 191.3 | 169.9 | 319.1 | 410.1 ± 6.6 | 1.51 | 6.8 | 10.4 | 96.8 | 1.000 |

**Table 4 Main 5-seed evaluation summary across single-queue and multi-queue schemes**

![Figure 4 Short-flow FCT CDF and tail zoom in the main evaluation](../figures/exp2_main/fig1_fct_cdf.png)

![Figure 5 Short-flow FCT percentile comparison with cross-seed standard deviations](../figures/exp2_main/fig2_fct_percentiles.png)

![Figure 6 Short vs. elephant drop rates and short-flow RTO root-cause breakdown](../figures/exp2_main/fig3_drop_and_rto.png)

![Figure 7 Bottleneck queuing delay time series and steady-state summary](../figures/exp2_main/fig4_queue_delay.png)

![Figure 8 Bottleneck link utilization and elephant-flow Jain fairness trade-off](../figures/exp2_main/fig5_utilization_fairness.png)

Four key observations emerge from Table 4 and Figures 4–8:

1. **Substantial tail-latency and RTO reduction**: Compared directly against `PIE`, `SFA-PIE` slashes short-flow packet drops from **1.27%** to **0.04%** (matching `FQ-PIE`), reduces affected short flows from 4.56% to 0.62% (**2.0** short RTOs/run), and cuts **P99 FCT by 70.2% from 1154.2 ms to 343.8 ms** (with P95 dropping from 398.8 ms to 286.8 ms). In Figure 4(b), `SFA-PIE` closely tracks `FQ-PIE` across $P_{85}$–$P_{99}$, slightly outperforming both `FQ-PIE` (361.7 ms) and `FQ-CoDel` (410.1 ms) on pooled P95 and P99.
2. **Per-flow causal audit (explaining the remaining 2.0 RTOs/run)**: Inspecting every individual short flow across all 5 seeds of `SFA-PIE` (1,698 flows total) reveals that **exactly 10 flows experienced an RTO (1 data RTO each; 0 SYN RTOs)**, and all 10 had payload sizes between **66,605 B and 74,365 B** (~**46.0–51.4** data packets plus TCP handshake/control packets), thereby crossing the $K=45$ threshold naturally. In other words, **every single short flow within $K=45$ achieved zero RTOs**. Overall, 1.19%–1.90% of true short-flow packets crossed $K=45$ into the elephant path; a single seed experiencing retransmissions on those few larger short flows yielded a per-run P99 of 546.1 ms (versus 304.4–380.4 ms in the other 4 seeds), explaining the 90.3 ms cross-seed standard deviation.
3. **Honest single-FIFO median (P50) floor**: On median completion time, `SFA-PIE` (190.2 ms) improves only slightly over `PIE` (196.2 ms) and trails `FQ-PIE` (175.0 ms) and `FQ-CoDel` (169.9 ms) by ~15–20 ms. Because a single FIFO queue cannot reorder packets ahead of queued elephant packets, avoiding drop-induced RTOs eliminates the long tail without removing baseline FIFO queuing delay.
4. **Queue stability and fairness nuance**: `SFA-PIE` maintains a **19.0 ms** mean queuing delay (P95 41.2 ms, P99 52.6 ms) and **99.3%** link utilization, essentially identical to `PIE` (18.3 ms / 99.4%) and higher than `FQ-CoDel` (96.8%). Note that while `SFA-PIE` posts a higher mean Jain fairness (0.995) than `PIE` (0.965) and `FQ-PIE` (0.968), per-elephant inspection shows that both `PIE` and `FQ-PIE` encountered an isolated single-flow stall in Seed 2 (one elephant dropping to 0.046–0.048 Mbps with 118–125 RTOs) caused by TCP CUBIC consecutive-loss backoff without ECN/RACK-TLP. Thus, the fairness gap reflects a single-seed TCP artifact rather than superior fairness scheduling over `FQ-PIE`.

### 5.2 Sensitivity to Packet Threshold $K$

| Threshold | Short Misclassification | FCT Mean (ms) | FCT P50 (ms) | FCT P99 (ms) | Short Drop (%) | Short RTOs/Run | Elephant RTOs/Run | QDelay Mean / P99 (ms) | Jain Fairness |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| $K=15$ | 43.9%–46.5% | 209.9 | 192.8 | 515.7 | 0.68 | 14.4 | 13.4 | 18.8 / 52.7 | 0.982 |
| $K=30$ | 10.9%–12.8% | 201.3 | 187.4 | 510.1 | 0.25 | 6.8 | 25.0 | 18.5 / 50.6 | 0.964 |
| **$K=45$** | **1.19%–1.90%** | **197.8** | **190.2** | **343.8** | **0.04** | **2.0** | **0.4** | **19.0 / 52.6** | **0.995** |
| $K=70$ | 0.00% | 193.7 | 186.8 | 325.2 | 0.004 | 0.2 | 24.8 | 18.4 / 52.3 | 0.964 |
| $K=100$ | 0.00% | 193.9 | 186.3 | 327.6 | 0.006 | 0.2 | 48.8 | 18.3 / 56.6 | 0.932 |

**Table 5 Threshold $K$ sweep 5-seed summary**

![Figure 9 Trade-off between short-flow FCT, queuing delay, and drop protection across threshold K](../figures/exp3_ablation_k/fig_sweep_tradeoff.png)

Table 5 and Figure 9 reveal a clear inflection at $K=45$:
- **Too small ($K=15, 30$)**: Since Web objects span 15–75 KB (~11–52 data packets), $K=15$ exposes **43.9%–46.5%** of short-flow packets to early drops, leaving P99 FCT at 515.7 ms (14.4 short RTOs/run); $K=30$ still leaks 10.9%–12.8% (P99 510.1 ms).
- **Sweet spot ($K=45$)**: Misclassification drops sharply to 1.19%–1.90%, driving P99 down to **343.8 ms** while keeping elephant flows virtually RTO-free (0.4 RTOs/run, Jain = 0.995).
- **Too large ($K=70, 100$)**: Short-flow leakage vanishes (0.00%) and P99 reaches diminishing returns (325.2–327.6 ms), but shielding the first 70–100 packets of starting/aged elephants concentrates drops on remaining elephant traffic—triggering single-elephant stalls (118–119 RTOs) in 1 seed at $K=70$ and 2 seeds at $K=100$, pushing elephant RTOs to **48.8/run**, Jain fairness down to **0.932**, and queue P99 delay up to **56.6 ms**.

### 5.3 Flow Table Structure and Memory Footprint Ablation

| Structure | Memory | Misclassification | FCT Mean (ms) | FCT P99 (ms) | Short Drop (%) | Short RTOs/Run | QDelay Mean (ms) | Link Util (%) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Array ($d=1, W=64$) | 128 B | 21.96%–24.95% | 201.8 | 447.0 | 0.37 | 4.6 | 18.3 | 99.5 |
| Array ($d=1, W=256$) | 512 B | 5.34%–6.83% | 196.1 | 358.2 | 0.08 | 2.8 | 18.4 | 99.3 |
| Array ($d=1, W=1024$) | 2 KB | 2.36%–2.69% | 197.0 | 368.1 | 0.06 | 2.0 | 18.7 | 99.4 |
| **CMS ($d=3, W=1024$)** | **6 KB** | **1.19%–1.90%** | **197.8** | **343.8** | **0.04** | **2.0** | **19.0** | **99.3** |

**Table 6 Flow-table structure and memory footprint ablation (5 seeds)**

![Figure 10 Impact of sketch structure and width on packet drop rate and short-flow RTOs](../figures/exp4_ablation_sketch/fig3_drop_and_rto.png)

As shown in Table 6 and Figure 10, a tiny 64-entry single hash array (128 B) suffers **22%–25%** collision-induced misclassification with active elephants, degrading short-flow loss to 0.37% and P99 FCT to 447.0 ms. Widening the array and adding 3 independent rows (**6 KB CMS**) lowers short-flow loss to **0.04%** and P99 to **343.8 ms**. Cross-referencing $K=70$ in Table 5 (where the exact same 6 KB CMS achieved 0.00% misclassification) confirms that the residual 1.19%–1.90% at $K=45$ stems from >45-packet Web flows rather than hash collisions.

### 5.4 Elephant-Flow Drop Compensation Ablation

| Compensation Mode | FCT P50 (ms) | FCT P99 ± std (ms) | Short Drop (%) | Elephant Drop (%) | QDelay Mean (ms) | QDelay Std (ms) | Share >30 ms | Link Util (%) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `PIE` (Baseline) | 196.2 | 1154.2 ± 298.5 | 1.27 | 0.85 | 18.32 | 11.85 | 16.2% | 99.4 |
| No Compensation | 185.8 | 330.6 ± 34.2 | 0.03 | 0.90 | 18.39 | 11.77 | 16.2% | 99.5 |
| Static ($\alpha=1.15$) | 185.8 | 333.8 ± 19.1 | 0.04 | 0.89 | 18.47 | 11.77 | 15.6% | 99.5 |
| Adaptive $1/(1-r_s)$ | 190.2 | 343.8 ± 90.3 | 0.04 | 0.94 | 18.96 | 12.32 | 18.4% | 99.3 |

**Table 7 Elephant-flow drop compensation ablation (5 seeds)**

![Figure 11 Queueing delay dynamics across drop-compensation modes](../figures/exp5_ablation_comp/fig4_queue_delay.png)

Table 7 surfaces an important control-theoretic finding: **under normal Web loads, explicit adaptive $1/(1 - r_s)$ compensation does not outperform disabling compensation in steady state, and slightly increases queuing-delay variance** (sojourn std 12.32 ms and 18.4% samples >30 ms vs. 11.77 ms and 16.2% for No Compensation; pooled P99 343.8 ms vs. 330.6 ms). Under this workload, short-flow packets constitute only **17.1%–20.1%** of total arrivals. Because PIE is already a closed-loop PI controller, exempting ~18% of packets causes its outer integral loop to raise the baseline $p$ by ~1.2× within several control intervals (raising elephant drops from 0.85% to 0.90% automatically). Multiplying a noisy 15 ms feedforward factor $1/(1-r_s)$ inside the drop gate slightly amplifies loop gain and variance at low $r_s$. Thus, explicit compensation primarily serves rapid transient surges and high-share conservation rather than steady-state light loads.

### 5.5 Short-Flow Flooding Stress Test and Quota Effectiveness

| Variant | FCT Mean (ms) | FCT P50 (ms) | FCT P99 (ms) | Short Drop (%) | Short RTOs/Run | Elephant RTOs/Run | QDelay Mean / P99 (ms) | Link Util (%) | Jain Fairness |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `PIE` | 225.0 | 187.8 | 1172.9 | 1.92 | 47.4 | 32.4 | 18.8 / 61.2 | 97.9 | 0.959 |
| `SFA-PIE` (No Quota, $r_{\max}=1.0$) | 183.8 | 177.6 | 318.4 | 0.00 | 0.0 | **34.8** | 20.2 / 61.7 | 97.3 | 0.962 |
| **`SFA-PIE` (Quota $r_{\max}=0.5$)** | **184.8** | **178.3** | **324.3** | **0.07** | **1.8** | **3.0** | **20.2 / 60.2** | **97.8** | **0.995** |
| `FQ-PIE` | 195.2 | 190.7 | 306.2 | 0.02 | 0.0 | 26.2 | 21.3 / 85.5 | 99.4 | 0.968 |

**Table 8 Short-flow flooding stress test summary (5 seeds)**

![Figure 12 Packet drops and RTOs under doubled short-flow arrival flooding](../figures/exp6_stress_flood/fig3_drop_and_rto.png)

![Figure 13 Link utilization and elephant-flow fairness under short-flow flooding](../figures/exp6_stress_flood/fig5_utilization_fairness.png)

When short-flow arrival rate is doubled (0.04 s mean interval, ~663–718 flows/run, averaging **32.2%–35.4%** of total bottleneck packets with Poisson bursts exceeding 50%), Table 8 and Figures 12–13 demonstrate:
- Standard `PIE` degrades sharply to **47.4 short RTOs/run** and **1172.9 ms** P99 FCT.
- `SFA-PIE` without a quota cap ($r_{\max}=1.0$) keeps short flows at 0.00% loss (P99 318.4 ms), but transient short-flow spikes drive severe elephant punishment: in Seeds 1 and 2, individual elephant flows suffered **54 and 98 RTOs** (throughput collapsing to 0.99 and 0.42 Mbps), raising elephant RTOs to **34.8/run** and lowering Jain fairness to 0.962 (0.883 in Seed 2).
- Enabling smooth quota degradation at **$r_{\max}=0.5$** shares a negligible 0.07% drop rate with short flows during burst windows (1.8 short RTOs/run, +5.9 ms P99 to **324.3 ms**), while slashing **elephant RTOs by 91.4% (from 34.8 to 3.0/run)**, stabilizing every individual elephant across all 5 seeds between 1.89 and 2.55 Mbps, and restoring Jain fairness to **0.995 ± 0.002**.

We note transparently that because the average short-packet share under this preset workload is 32%–35% (crossing 50% only during bursts), mean queuing delay remains 20.2 ms for both capped and uncapped variants; sustained >60% short-flow flooding remains to be stress-tested at higher arrival rates.

---

## 6. Discussion and Limitations

### 6.1 Core Design Trade-offs

Table 9 synthesizes the five fundamental engineering trade-offs governing SFA-PIE.

| Trade-off Dimension | Benefit Achieved | Cost / Limitation | Empirical Basis |
| --- | --- | --- | --- |
| **1. Single FIFO vs. Multi-Queue FQ** | Matches multi-queue **P99 FCT** (343.8 ms) with 1 FIFO + 6 KB memory | Cannot bypass queued elephant packets; **P50 FCT** (190.2 ms) trails `FQ-PIE` by ~15 ms | Main Evaluation (Table 4) |
| **2. Packet Threshold $K$** | $K=45$ covers Web flows for **0 RTOs** within threshold | Small $K$ leaks short flows (P99 > 510 ms); large $K$ (70/100) raises elephant RTOs (48.8/run) & queue P99 (56.6 ms) | Threshold Sweep (Table 5) |
| **3. Exemption Quota $r_{\max}$** | $r_{\max}=0.5$ cuts flooding elephant RTOs by **91.4%** & restores fairness to **0.995** | Short flows absorb slight loss (0.07%, +5.9 ms P99) when $r_s > r_{\max}$ | Flooding Test (Table 8) |
| **4. Sketch Memory Footprint** | 6 KB ($3\times 1024$) CMS virtually eliminates collision drops vs. 128 B (+103 ms P99) | Requires 6 KB static SRAM and 3 hashes/enqueue vs. $O(1)$ zero-table PIE | Structure Ablation (Table 6) |
| **5. Explicit Drop Compensation** | Preserves total drop budget $p$ analytically during rapid high-$r_s$ surges | Adds slight loop-gain jitter (+0.55 ms sojourn std) under ~18% steady-state short load | Comp. Ablation (Table 7) |

**Table 9 Summary of SFA-PIE core design trade-offs**

### 6.2 Key Limitations and Unverified Boundaries

We explicitly distinguish verified findings from boundaries requiring future experimental validation:

1. **Median latency floor of single-FIFO queuing**: SFA-PIE eliminates loss-induced RTO tails but cannot reorder packets around in-flight elephant packets; as long as the queue targets a 15–20 ms backlog, P50 FCT improvement remains fundamentally bounded.
2. **Sensitivity of fixed $K$ to bandwidth/BDP and workload shifts**: Our $K=45$ setting matches a 20 Mbps bottleneck and 15–75 KB Web flows. At higher link speeds (e.g., 100 Mbps/1 Gbps) or larger RPC/chunked objects, a fixed packet count may under-cover flows (cross-bandwidth and cross-RTT sensitivity have not yet been evaluated). Moreover, if an adversary splits bulk traffic into many $<K$-packet connections, $r_{\max}$ bounds queue delay and protects elephants at the cost of partially reducing protection for concurrent legitimate short flows.
3. **Sustained >60% short-flow flooding**: Our flooding stress test averaged 32%–35% short-flow packets with transient bursts exceeding 50%; higher arrival intensities sustaining $r_s > 60\%$ remain to be evaluated.
4. **Interaction with RACK-TLP and ECN**: Our evaluation disables ECN and uses DupAck/SACK loss recovery without RACK-TLP. Per **RFC 8985 [14]**, RACK-TLP mitigates tail-loss RTOs via time-based detection and Tail Loss Probes, which would improve standard PIE's baseline P99 FCT and potentially narrow SFA-PIE's relative margin in fully modernized end-host deployments.

---

## 7. Conclusion and Future Work

To eliminate short-flow RTO tail latency in single-queue AQM without sacrificing hardware simplicity, we designed, implemented, and evaluated **SFA-PIE**. By combining a fixed 6 KB Count-Min Sketch, reset-free periodic halving aging, threshold-based drop exemption, elephant compensation, and smooth quota degradation within RFC 8033 PIE, SFA-PIE reduces short-flow P99 FCT by **70.2%** (from 1154.2 ms to **343.8 ms**) while maintaining **99.3%** link utilization and a **19.0 ms** mean queuing delay—achieving multi-queue-level tail latency with a single FIFO queue—and cuts elephant RTOs by **91.4%** under short-flow flooding bursts.

Future work will proceed along three directions: (1) evaluating higher link capacities (100 Mbps+), varying RTTs, and sustained >60% short-flow flooding while investigating BDP-adaptive or byte-based thresholds; (2) quantifying SFA-PIE's residual gains when end hosts enable **RACK-TLP** and **ECN**; and (3) designing deadband-gated compensation that activates feedforward scaling only during significant short-flow traffic surges to avoid low-load loop-gain jitter.

---

## References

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
