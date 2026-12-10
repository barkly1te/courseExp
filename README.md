# SFA-PIE 路由器排队优化课程项目

本项目基于网络仿真软件 **NS-3（ns-3.49）**，研究大文件下载（长连接）与小网页请求（短连接）混跑时，传统单队列算法（PIE）随机丢包导致小网页严重卡顿的问题，并设计改进算法 **SFA-PIE** 进行对比验证。

## 从零开始配置环境（Ubuntu / WSL2）

> 提示：NS-3 在 Windows 原生环境下编译困难，建议全程在 **WSL2（Ubuntu）** 或 Linux 环境下操作。

### 第 1 步：安装 C++ 编译工具链
```bash
sudo apt update
sudo apt install -y make g++ cmake ninja-build ccache pkg-config bzip2 python3 python3-venv curl
```

### 第 2 步：下载并编译 NS-3（推荐放在 Linux 主目录 `~/` 下，编译更快）
```bash
cd ~
curl -fL https://www.nsnam.org/releases/ns-3.49.tar.bz2 -o ns-3.49.tar.bz2
tar -xjf ns-3.49.tar.bz2
cd ~/ns-3.49

# 只编译本项目需要的网络模块（约 2-3 分钟）
./ns3 configure \
  --enable-modules="core;network;internet;point-to-point;point-to-point-layout;applications;traffic-control;flow-monitor;stats" \
  --enable-tests --enable-examples
./ns3 build
```

验证 NS-3 是否正常：
```bash
./test.py -s pie-queue-disc
```
看到 `PASS` 即说明安装成功。

### 第 3 步：配置 Python 虚拟环境（用于整理数据和画图）
回到本项目目录：
```bash
cd /path/to/courseExp
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
```
（如果装了 `uv`，也可以用 `uv pip install --python .venv/bin/python3 -r requirements.txt`，速度更快。）

---

## 运行与核查

```bash
make check
make reproduce
make evidence
```

- `make check` 校验实验配置中的参数名、变体 ID 和扫参值，列出仿真器中已有队列实现的变体，并运行配置回归测试。
- `make reproduce` 默认运行基线，每种算法使用 3 个随机种子。原始数据写到 `data/exp1_baseline/`，图和汇总表写到 `figures/exp1_baseline/`。
- `make evidence` 核对配置、种子和每次仿真的 CSV，再用原始数据计算完成时间 P99、重传超时、排队延迟及链路利用率。正式实验用 `make evidence EVIDENCE_FLAGS=--formal` 核对每种算法至少有 5 个种子。

用 `NS3_DIR` 指定 ns-3 路径，用 `EXP`、`RUNS` 和 `JOBS` 选择实验、种子数和并发数。要并排保存不同批次，用 `DATA_DIR` 和 `FIG_DIR` 指定新目录。

实验矩阵在 [sim/experiments.json](sim/experiments.json)。已提交的基线结果在 [基线汇总表](figures/exp1_baseline/summary_table.md)。
