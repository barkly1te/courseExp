# SFA-PIE 路由器排队优化课程项目

本项目基于网络仿真软件 **NS-3（ns-3.49）**，研究大文件下载（长连接）与小网页请求（短连接）混跑时，传统单队列算法（PIE）随机丢包导致小网页严重卡顿的问题，并设计改进算法 **SFA-PIE** 进行对比验证。

---

## 目录说明

- `ns3-mod/`：我们自己编写的 NS-3 路由器算法 C++ 代码
- `sim/`：模拟网络脚本（`dumbbell-aqm-bench.cc`）、分组实验配置（`experiments.json`）与批量运行器（`run_experiment.py`）
- `analysis/`：通用数据统计与画图脚本（`metrics.py`、`plot_lib.py`、`run_plots.py`）
- `figures/`：每组实验最终生成的汇总表（CSV / Markdown）与论文风图表（PNG / PDF）
- `data/`：仿真跑出来的原始数据（已通过 `.gitignore` 忽略，不上传 GitHub，可随时重新运行生成）
- `docs/`：课程报告与笔记
- `requirements.txt`：Python 数据分析与画图依赖清单

---

## 从零开始配置环境（Ubuntu / WSL2）

> 提示：NS-3 在 Windows 原生环境下编译困难，建议全程在 **WSL2（Ubuntu）** 或 Linux 环境下操作。

### 第 1 步：安装 C++ 编译工具链
```bash
sudo apt update
sudo apt install -y g++ cmake ninja-build ccache pkg-config bzip2 python3 python3-venv curl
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

## 如何运行实验与生成图表

### 1. 跑一组仿真实验
```bash
# 例如跑第一组 6 种老算法基线（每组跑 3 轮随机数，6 核并行）
.venv/bin/python3 sim/run_experiment.py --exp exp1_baseline --runs 3 --jobs 6
```
如果 NS-3 不在默认的 `~/ns-3.49`，可以加 `--ns3-dir /你的/ns-3路径`。

### 2. 自动汇总数据并生成全套图表
```bash
.venv/bin/python3 analysis/run_plots.py --exp exp1_baseline
```
结果和图表会自动保存到 `figures/exp1_baseline/` 目录下（包含 `summary_table.md`、`summary_table.csv` 以及 5 张高清 PNG / 矢量 PDF 图）。
