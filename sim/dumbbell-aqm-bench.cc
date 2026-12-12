/*
 * Dumbbell AQM Benchmark for Short-Flow vs. Elephant-Flow Evaluation
 *
 * Supports: DropTail, RED, CoDel, PIE, FQ-PIE, FQ-CoDel, SFA-PIE.
 * Outputs 4 standardized CSV files into --outDir:
 *   1. short_flows.csv
 *   2. elephant_flows.csv
 *   3. queue_trace.csv
 *   4. summary.csv
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("DumbbellAqmBench");

// ---------------------------------------------------------------------------
// Data Structures for Exact Per-Flow & Queue Accounting
// ---------------------------------------------------------------------------

struct ShortFlowRecord
{
    uint32_t flowId{0};
    double startSec{0.0};
    double endSec{-1.0};
    uint32_t sizeBytes{0};
    bool completed{false};
    uint32_t rtoCount{0};
    uint32_t synRtoCount{0};
    uint32_t retxCount{0};
    bool synSeen{false};
};

struct ElephantFlowRecord
{
    uint32_t flowId{0};
    double startSec{0.0};
    uint64_t rxBytesAtWarmup{0};
    uint64_t rxBytesAtEnd{0};
    uint32_t rtoCount{0};
    uint32_t retxCount{0};
};

struct QueueStatsCollector
{
    Ipv4Address shortSenderIp;
    double warmupSec{5.0};
    double simDurationSec{35.0};

    uint64_t trueShortClassified{0};
    uint64_t shortAsElephant{0};
    uint64_t shortEnqueued{0};
    uint64_t shortDroppedBefore{0};
    uint64_t shortDroppedAfter{0};

    uint64_t elephantEnqueued{0};
    uint64_t elephantDroppedBefore{0};
    uint64_t elephantDroppedAfter{0};

    uint64_t totalTxBytes{0};
    double lastSojournMs{0.0};
    std::vector<double> sojournSamplesMs;

    bool IsShortFlowPacket(Ptr<const QueueDiscItem> item) const
    {
        Ptr<const Ipv4QueueDiscItem> ipv4Item = DynamicCast<const Ipv4QueueDiscItem>(item);
        if (!ipv4Item)
        {
            return false;
        }
        return ipv4Item->GetHeader().GetSource() == shortSenderIp;
    }

    bool InWindow() const
    {
        double now = Simulator::Now().GetSeconds();
        return now >= warmupSec && now <= simDurationSec;
    }

    void OnClassified(Ptr<const QueueDiscItem> item, bool isShort, uint16_t /*estCount*/)
    {
        if (InWindow() && IsShortFlowPacket(item))
        {
            ++trueShortClassified;
            if (!isShort)
            {
                ++shortAsElephant;
            }
        }
    }

    void OnEnqueue(Ptr<const QueueDiscItem> item)
    {
        if (!InWindow())
        {
            return;
        }
        if (IsShortFlowPacket(item))
        {
            shortEnqueued++;
        }
        else
        {
            elephantEnqueued++;
        }
    }

    void OnPhyTxEnd(Ptr<const Packet> pkt)
    {
        if (!InWindow())
        {
            return;
        }
        totalTxBytes += pkt->GetSize();
    }

    void OnDropBeforeEnqueue(Ptr<const QueueDiscItem> item, const char* /*reason*/)
    {
        if (!InWindow())
        {
            return;
        }
        if (IsShortFlowPacket(item))
        {
            shortDroppedBefore++;
        }
        else
        {
            elephantDroppedBefore++;
        }
    }

    void OnDropAfterDequeue(Ptr<const QueueDiscItem> item, const char* /*reason*/)
    {
        if (!InWindow())
        {
            return;
        }
        if (IsShortFlowPacket(item))
        {
            shortDroppedAfter++;
        }
        else
        {
            elephantDroppedAfter++;
        }
    }

    void OnSojournTime(Time sojourn)
    {
        double ms = sojourn.GetSeconds() * 1000.0;
        lastSojournMs = ms;
        if (InWindow())
        {
            sojournSamplesMs.push_back(ms);
        }
    }
};

// ---------------------------------------------------------------------------
// Custom Short-Flow Sender (Exact Start Time, Header Tagging, RTO/Retx Trace)
// ---------------------------------------------------------------------------

class ShortFlowSender : public SimpleRefCount<ShortFlowSender>
{
  public:
    ShortFlowSender(Ptr<Node> node,
                    Address peerAddr,
                    ShortFlowRecord* record,
                    uint32_t totalBytes)
        : m_node(node),
          m_peerAddr(peerAddr),
          m_record(record),
          m_totalBytes(totalBytes)
    {
    }

    void Start()
    {
        m_socket = Socket::CreateSocket(m_node, TcpSocketFactory::GetTypeId());
        m_socket->SetAttribute("SndBufSize", UintegerValue(262144));
        m_socket->SetAttribute("RcvBufSize", UintegerValue(262144));
        m_socket->Bind();

        // Attach TCP traces for exact RTO & retransmission accounting
        m_socket->TraceConnectWithoutContext(
            "CongState",
            MakeCallback(&ShortFlowSender::OnCongState, this));
        m_socket->TraceConnectWithoutContext(
            "Tx",
            MakeCallback(&ShortFlowSender::OnTx, this));
        m_socket->TraceConnectWithoutContext(
            "Retransmission",
            MakeCallback(&ShortFlowSender::OnRetransmission, this));

        m_socket->SetConnectCallback(
            MakeCallback(&ShortFlowSender::OnConnectSucceeded, this),
            MakeCallback(&ShortFlowSender::OnConnectFailed, this));
        m_socket->SetSendCallback(MakeCallback(&ShortFlowSender::OnSendAvailable, this));

        m_record->startSec = Simulator::Now().GetSeconds();
        m_socket->Connect(m_peerAddr);
    }

  private:
    void OnCongState(const TcpSocketState::TcpCongState_t oldVal,
                     const TcpSocketState::TcpCongState_t newVal)
    {
        if (newVal == TcpSocketState::CA_LOSS && oldVal != TcpSocketState::CA_LOSS)
        {
            m_record->rtoCount++;
        }
    }

    void OnTx(Ptr<const Packet> /*pkt*/,
              const TcpHeader& header,
              Ptr<const TcpSocketBase> /*sock*/)
    {
        if (header.GetFlags() & TcpHeader::SYN)
        {
            if (m_record->synSeen)
            {
                m_record->synRtoCount++;
                m_record->rtoCount++;
            }
            else
            {
                m_record->synSeen = true;
            }
        }
    }

    void OnRetransmission(Ptr<const Packet> /*pkt*/,
                          const TcpHeader& /*header*/,
                          const Address& /*local*/,
                          const Address& /*peer*/,
                          Ptr<const TcpSocketBase> /*sock*/)
    {
        m_record->retxCount++;
    }

    void OnConnectSucceeded(Ptr<Socket> socket)
    {
        m_connected = true;
        TrySend(socket);
    }

    void OnConnectFailed(Ptr<Socket> /*socket*/)
    {
    }

    void OnSendAvailable(Ptr<Socket> socket, uint32_t /*txSpace*/)
    {
        if (m_connected)
        {
            TrySend(socket);
        }
    }

    void TrySend(Ptr<Socket> socket)
    {
        while (m_bytesSent < m_totalBytes)
        {
            uint32_t avail = socket->GetTxAvailable();
            if (avail == 0)
            {
                break;
            }
            uint32_t remaining = m_totalBytes - m_bytesSent;
            uint32_t toSend = std::min({avail, remaining, 1448u});

            Ptr<Packet> pkt;
            if (m_bytesSent == 0)
            {
                // Embed 8-byte header: [flowId, totalBytes]
                toSend = std::max(toSend, 8u);
                if (toSend > avail)
                {
                    break;
                }
                std::vector<uint8_t> buf(toSend, 0);
                std::memcpy(buf.data(), &m_record->flowId, sizeof(uint32_t));
                std::memcpy(buf.data() + 4, &m_totalBytes, sizeof(uint32_t));
                pkt = Create<Packet>(buf.data(), toSend);
            }
            else
            {
                pkt = Create<Packet>(toSend);
            }

            int actual = socket->Send(pkt);
            if (actual <= 0)
            {
                break;
            }
            m_bytesSent += static_cast<uint32_t>(actual);
        }

        if (m_bytesSent >= m_totalBytes && !m_closed)
        {
            m_closed = true;
            socket->Close();
        }
    }

    Ptr<Node> m_node;
    Address m_peerAddr;
    ShortFlowRecord* m_record;
    uint32_t m_totalBytes{0};
    uint32_t m_bytesSent{0};
    bool m_connected{false};
    bool m_closed{false};
    Ptr<Socket> m_socket;
};

// ---------------------------------------------------------------------------
// Custom Short-Flow Receiver Server (Exact End Time upon Final Byte Arrival)
// ---------------------------------------------------------------------------

class ShortFlowServer : public SimpleRefCount<ShortFlowServer>
{
  public:
    ShortFlowServer(Ptr<Node> node,
                    uint16_t port,
                    std::vector<ShortFlowRecord>* records)
        : m_node(node),
          m_port(port),
          m_records(records)
    {
    }

    void Start()
    {
        m_listenSocket = Socket::CreateSocket(m_node, TcpSocketFactory::GetTypeId());
        m_listenSocket->SetAttribute("RcvBufSize", UintegerValue(262144));
        m_listenSocket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_port));
        m_listenSocket->Listen();
        m_listenSocket->SetAcceptCallback(
            MakeNullCallback<bool, Ptr<Socket>, const Address&>(),
            MakeCallback(&ShortFlowServer::OnAccept, this));
    }

  private:
    struct ConnState
    {
        uint32_t flowId{0};
        uint32_t expectedBytes{0};
        uint32_t receivedBytes{0};
        bool headerParsed{false};
        std::vector<uint8_t> headerBuf;
    };

    void OnAccept(Ptr<Socket> socket, const Address& /*from*/)
    {
        m_conns[socket] = ConnState{};
        socket->SetRecvCallback(MakeCallback(&ShortFlowServer::OnRecv, this));
        socket->SetCloseCallbacks(
            MakeCallback(&ShortFlowServer::OnPeerClose, this),
            MakeCallback(&ShortFlowServer::OnPeerClose, this));
    }

    void OnRecv(Ptr<Socket> socket)
    {
        auto it = m_conns.find(socket);
        if (it == m_conns.end())
        {
            return;
        }
        ConnState& st = it->second;

        Ptr<Packet> pkt;
        while ((pkt = socket->Recv()) && pkt->GetSize() > 0)
        {
            uint32_t sz = pkt->GetSize();
            if (!st.headerParsed)
            {
                std::vector<uint8_t> tmp(sz);
                pkt->CopyData(tmp.data(), sz);
                for (uint32_t i = 0; i < sz && st.headerBuf.size() < 8; ++i)
                {
                    st.headerBuf.push_back(tmp[i]);
                }
                if (st.headerBuf.size() == 8)
                {
                    std::memcpy(&st.flowId, st.headerBuf.data(), sizeof(uint32_t));
                    std::memcpy(&st.expectedBytes, st.headerBuf.data() + 4, sizeof(uint32_t));
                    st.headerParsed = true;
                }
            }
            st.receivedBytes += sz;

            if (st.headerParsed && st.receivedBytes >= st.expectedBytes)
            {
                if (st.flowId < m_records->size() && !(*m_records)[st.flowId].completed)
                {
                    (*m_records)[st.flowId].endSec = Simulator::Now().GetSeconds();
                    (*m_records)[st.flowId].completed = true;
                }
            }
        }
    }

    void OnPeerClose(Ptr<Socket> socket)
    {
        m_conns.erase(socket);
    }

    Ptr<Node> m_node;
    uint16_t m_port{6000};
    std::vector<ShortFlowRecord>* m_records;
    Ptr<Socket> m_listenSocket;
    std::map<Ptr<Socket>, ConnState> m_conns;
};

// ---------------------------------------------------------------------------
// Custom Elephant-Flow Sender (Bulk Send with Exact RTO & Retx Tracking)
// ---------------------------------------------------------------------------

class ElephantFlowSender : public Application
{
  public:
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::ElephantFlowSender").SetParent<Application>();
        return tid;
    }

    ElephantFlowSender(Address peerAddr, ElephantFlowRecord* record, double warmupSec)
        : m_peerAddr(peerAddr),
          m_record(record),
          m_warmupSec(warmupSec)
    {
    }

  private:
    void StartApplication() override
    {
        m_running = true;
        m_socket = Socket::CreateSocket(GetNode(), TcpSocketFactory::GetTypeId());
        m_socket->SetAttribute("SndBufSize", UintegerValue(524288));
        m_socket->SetAttribute("RcvBufSize", UintegerValue(524288));
        m_socket->Bind();

        m_socket->TraceConnectWithoutContext(
            "CongState",
            MakeCallback(&ElephantFlowSender::OnCongState, this));
        m_socket->TraceConnectWithoutContext(
            "Retransmission",
            MakeCallback(&ElephantFlowSender::OnRetransmission, this));
        m_socket->SetSendCallback(MakeCallback(&ElephantFlowSender::OnSendAvailable, this));
        m_socket->SetConnectCallback(
            MakeCallback(&ElephantFlowSender::OnConnectSucceeded, this),
            MakeNullCallback<void, Ptr<Socket>>());

        m_socket->Connect(m_peerAddr);
    }

    void StopApplication() override
    {
        m_running = false;
        if (m_socket)
        {
            m_socket->Close();
        }
    }

    void OnCongState(const TcpSocketState::TcpCongState_t oldVal,
                     const TcpSocketState::TcpCongState_t newVal)
    {
        if (Simulator::Now().GetSeconds() >= m_warmupSec &&
            newVal == TcpSocketState::CA_LOSS && oldVal != TcpSocketState::CA_LOSS)
        {
            m_record->rtoCount++;
        }
    }

    void OnRetransmission(Ptr<const Packet> /*pkt*/,
                          const TcpHeader& /*header*/,
                          const Address& /*local*/,
                          const Address& /*peer*/,
                          Ptr<const TcpSocketBase> /*sock*/)
    {
        if (Simulator::Now().GetSeconds() >= m_warmupSec)
        {
            m_record->retxCount++;
        }
    }

    void OnConnectSucceeded(Ptr<Socket> socket)
    {
        m_connected = true;
        FillBuffer(socket);
    }

    void OnSendAvailable(Ptr<Socket> socket, uint32_t /*txSpace*/)
    {
        if (m_running && m_connected)
        {
            FillBuffer(socket);
        }
    }

    void FillBuffer(Ptr<Socket> socket)
    {
        while (m_running)
        {
            uint32_t avail = socket->GetTxAvailable();
            if (avail < 1448)
            {
                break;
            }
            Ptr<Packet> pkt = Create<Packet>(1448);
            int actual = socket->Send(pkt);
            if (actual <= 0)
            {
                break;
            }
        }
    }

    Address m_peerAddr;
    ElephantFlowRecord* m_record;
    double m_warmupSec{5.0};
    Ptr<Socket> m_socket;
    bool m_running{false};
    bool m_connected{false};
};

// ---------------------------------------------------------------------------
// Utility Functions
// ---------------------------------------------------------------------------

static double
Percentile(std::vector<double> vals, double p)
{
    if (vals.empty())
    {
        return 0.0;
    }
    std::sort(vals.begin(), vals.end());
    double idx = (p / 100.0) * (vals.size() - 1);
    size_t lo = static_cast<size_t>(std::floor(idx));
    size_t hi = static_cast<size_t>(std::ceil(idx));
    if (lo == hi)
    {
        return vals[lo];
    }
    double frac = idx - lo;
    return vals[lo] * (1.0 - frac) + vals[hi] * frac;
}

static uint32_t
SampleWebObjectBytes(Ptr<UniformRandomVariable> uv, const std::string& mode)
{
    double u = uv->GetValue(0.0, 1.0);
    if (mode == "flood")
    {
        // Short-flow flooding stress mode: mostly 20-45 KB connections
        return static_cast<uint32_t>(uv->GetValue(20000.0, 45000.0));
    }
    // Realistic Web short-flow distribution (15 KB - 75 KB, ~10-50 packets, mean ~35 KB)
    if (u < 0.40)
    {
        return static_cast<uint32_t>(uv->GetValue(15000.0, 28000.0));
    }
    else if (u < 0.80)
    {
        return static_cast<uint32_t>(uv->GetValue(28000.0, 50000.0));
    }
    else
    {
        return static_cast<uint32_t>(uv->GetValue(50000.0, 75000.0));
    }
}

static void
SampleQueuePeriodic(Ptr<QueueDisc> qdisc,
                    QueueStatsCollector* collector,
                    std::ofstream* out,
                    Time interval,
                    double stopSec)
{
    double now = Simulator::Now().GetSeconds();
    if (now > stopSec)
    {
        return;
    }
    *out << std::fixed << std::setprecision(4) << now << "," << qdisc->GetNPackets() << ","
         << qdisc->GetNBytes() << "," << collector->lastSojournMs << "\n";
    Simulator::Schedule(interval, &SampleQueuePeriodic, qdisc, collector, out, interval, stopSec);
}

// ---------------------------------------------------------------------------
// Main Benchmark Entry
// ---------------------------------------------------------------------------

int
main(int argc, char* argv[])
{
    std::string queueDisc = "PIE";
    std::string bandwidth = "10Mbps";
    std::string bottleneckDelay = "10ms";
    std::string accessDelay = "5ms";
    uint32_t queueSizePkts = 200;
    std::string pieTargetDelay = "15ms";
    uint32_t numElephants = 6;
    double shortFlowInterval = 0.08; // mean Poisson interval (s) -> ~12.5 flows/s
    std::string shortFlowMode = "web";
    double simDuration = 35.0;
    double warmup = 5.0;
    double drainTail = 3.0; // stop spawning new short flows drainTail seconds before end
    uint32_t queueSampleMs = 20;
    uint32_t rngRun = 1;
    std::string outDir = "out";

    // SFA-PIE parameters
    uint32_t kThreshold = 45;
    uint32_t sketchDepth = 3;
    uint32_t sketchWidth = 1024;
    uint32_t agingMs = 1500;
    std::string compMode = "adaptive";
    double staticAlpha = 1.15;
    double maxShortRatio = 0.5;

    CommandLine cmd(__FILE__);
    cmd.AddValue("queueDisc",
                 "QueueDisc: DropTail, RED, CoDel, PIE, FQ-PIE, FQ-CoDel, SFA-PIE",
                 queueDisc);
    cmd.AddValue("bandwidth", "Bottleneck link bandwidth (e.g. 10Mbps, 100Mbps)", bandwidth);
    cmd.AddValue("bottleneckDelay", "Bottleneck one-way propagation delay", bottleneckDelay);
    cmd.AddValue("accessDelay", "Access link one-way propagation delay", accessDelay);
    cmd.AddValue("queueSizePkts", "Bottleneck queue buffer limit in packets", queueSizePkts);
    cmd.AddValue("pieTargetDelay", "Target queue delay for PIE/FQ-PIE/SFA-PIE", pieTargetDelay);
    cmd.AddValue("numElephants", "Number of background elephant TCP flows", numElephants);
    cmd.AddValue("shortFlowInterval",
                 "Mean Poisson inter-arrival time for Web short flows (s)",
                 shortFlowInterval);
    cmd.AddValue("shortFlowMode", "Short flow size mode: web or flood", shortFlowMode);
    cmd.AddValue("simDuration", "Total simulation duration (s)", simDuration);
    cmd.AddValue("warmup", "Warmup period before collecting metrics (s)", warmup);
    cmd.AddValue("drainTail", "Stop launching short flows this many seconds before end", drainTail);
    cmd.AddValue("queueSampleMs", "Queue trace sampling period (ms)", queueSampleMs);
    cmd.AddValue("rngRun", "RNG run index for reproducible multi-seed runs", rngRun);
    cmd.AddValue("outDir", "Output directory for CSV results", outDir);
    cmd.AddValue("kThreshold", "SFA-PIE short flow threshold K (packets)", kThreshold);
    cmd.AddValue("sketchDepth", "SFA-PIE Count-Min Sketch depth d", sketchDepth);
    cmd.AddValue("sketchWidth", "SFA-PIE Count-Min Sketch width W", sketchWidth);
    cmd.AddValue("agingMs", "SFA-PIE aging interval (ms)", agingMs);
    cmd.AddValue("compMode", "SFA-PIE compensation mode: none, static, adaptive", compMode);
    cmd.AddValue("staticAlpha", "SFA-PIE static compensation alpha", staticAlpha);
    cmd.AddValue("maxShortRatio", "SFA-PIE max short-flow exemption ratio", maxShortRatio);
    cmd.Parse(argc, argv);

    RngSeedManager::SetSeed(12345);
    RngSeedManager::SetRun(rngRun);

    std::filesystem::create_directories(outDir);

    // -----------------------------------------------------------------------
    // 1. Modern TCP Stack Configuration (Fixed & Explicit)
    // -----------------------------------------------------------------------
    Config::SetDefault("ns3::TcpL4Protocol::SocketType", TypeIdValue(TcpCubic::GetTypeId()));
    Config::SetDefault("ns3::TcpSocket::InitialCwnd", UintegerValue(10));
    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));
    Config::SetDefault("ns3::TcpSocket::DelAckCount", UintegerValue(2));
    Config::SetDefault("ns3::TcpSocketBase::Sack", BooleanValue(true));
    Config::SetDefault("ns3::TcpSocketBase::MinRto", TimeValue(MilliSeconds(200)));
    Config::SetDefault("ns3::TcpSocket::ConnTimeout", TimeValue(Seconds(1.0)));
    Config::SetDefault("ns3::TcpSocketBase::UseEcn", EnumValue(TcpSocketState::Off));

    // -----------------------------------------------------------------------
    // 2. Build Dumbbell Topology
    //    Left:  [0] shortSender, [1..numElephants] elephantSenders
    //    Core:  r0 ---(bottleneck)--- r1
    //    Right: [0] shortReceiver, [1..numElephants] elephantReceivers
    // -----------------------------------------------------------------------
    uint32_t numLeafPerSide = 1 + numElephants;
    NodeContainer leftNodes;
    leftNodes.Create(numLeafPerSide);
    NodeContainer rightNodes;
    rightNodes.Create(numLeafPerSide);
    NodeContainer routers;
    routers.Create(2);

    InternetStackHelper internet;
    internet.Install(leftNodes);
    internet.Install(rightNodes);
    internet.Install(routers);

    PointToPointHelper accessLink;
    accessLink.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    accessLink.SetChannelAttribute("Delay", StringValue(accessDelay));
    accessLink.SetQueue("ns3::DropTailQueue", "MaxSize", StringValue("100p"));

    PointToPointHelper bottleneckLink;
    bottleneckLink.SetDeviceAttribute("DataRate", StringValue(bandwidth));
    bottleneckLink.SetChannelAttribute("Delay", StringValue(bottleneckDelay));
    // Keep NIC TX queue at 1 packet so all queuing & AQM happen inside QueueDisc
    bottleneckLink.SetQueue("ns3::DropTailQueue", "MaxSize", StringValue("1p"));

    // Install links
    std::vector<NetDeviceContainer> leftDevs(numLeafPerSide);
    std::vector<NetDeviceContainer> rightDevs(numLeafPerSide);
    for (uint32_t i = 0; i < numLeafPerSide; ++i)
    {
        leftDevs[i] = accessLink.Install(leftNodes.Get(i), routers.Get(0));
        rightDevs[i] = accessLink.Install(routers.Get(1), rightNodes.Get(i));
    }
    NetDeviceContainer bottleneckDevs = bottleneckLink.Install(routers.Get(0), routers.Get(1));

    // -----------------------------------------------------------------------
    // 3. Configure Traffic Control (Bottleneck Forward QueueDisc)
    // -----------------------------------------------------------------------
    TrafficControlHelper tchDefault;
    tchDefault.SetRootQueueDisc("ns3::FifoQueueDisc", "MaxSize", StringValue("1000p"));
    for (uint32_t i = 0; i < numLeafPerSide; ++i)
    {
        tchDefault.Install(leftDevs[i]);
        tchDefault.Install(rightDevs[i]);
    }
    // Reverse path R1 -> R0 uses large FIFO so ACK path does not drop
    tchDefault.Install(bottleneckDevs.Get(1));

    TrafficControlHelper tchBottleneck;
    std::string maxSizePktsStr = std::to_string(queueSizePkts) + "p";
    std::string maxSizeBytesStr = std::to_string(queueSizePkts * 1500) + "B";

    if (queueDisc == "DropTail")
    {
        tchBottleneck.SetRootQueueDisc("ns3::FifoQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)));
    }
    else if (queueDisc == "RED")
    {
        tchBottleneck.SetRootQueueDisc("ns3::RedQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)),
                                       "MeanPktSize",
                                       UintegerValue(1500),
                                       "MinTh",
                                       DoubleValue(15.0),
                                       "MaxTh",
                                       DoubleValue(45.0),
                                       "Gentle",
                                       BooleanValue(true),
                                       "UseEcn",
                                       BooleanValue(false));
    }
    else if (queueDisc == "CoDel")
    {
        tchBottleneck.SetRootQueueDisc("ns3::CoDelQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizeBytesStr)),
                                       "Target",
                                       StringValue("5ms"),
                                       "Interval",
                                       StringValue("100ms"),
                                       "UseEcn",
                                       BooleanValue(false));
    }
    else if (queueDisc == "PIE")
    {
        tchBottleneck.SetRootQueueDisc("ns3::PieQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)),
                                       "MeanPktSize",
                                       UintegerValue(1500),
                                       "QueueDelayReference",
                                       TimeValue(Time(pieTargetDelay)),
                                       "UseEcn",
                                       BooleanValue(false));
    }
    else if (queueDisc == "SFA-PIE")
    {
        tchBottleneck.SetRootQueueDisc("ns3::SfaPieQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)),
                                       "MeanPktSize",
                                       UintegerValue(1500),
                                       "QueueDelayReference",
                                       TimeValue(Time(pieTargetDelay)),
                                       "UseEcn",
                                       BooleanValue(false),
                                       "KThreshold",
                                       UintegerValue(kThreshold),
                                       "SketchDepth",
                                       UintegerValue(sketchDepth),
                                       "SketchWidth",
                                       UintegerValue(sketchWidth),
                                       "AgingInterval",
                                       TimeValue(MilliSeconds(agingMs)),
                                       "CompensationMode",
                                       StringValue(compMode),
                                       "StaticAlpha",
                                       DoubleValue(staticAlpha),
                                       "MaxShortRatio",
                                       DoubleValue(maxShortRatio));
    }
    else if (queueDisc == "FQ-PIE")
    {
        tchBottleneck.SetRootQueueDisc("ns3::FqPieQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)),
                                       "MeanPktSize",
                                       UintegerValue(1500),
                                       "QueueDelayReference",
                                       TimeValue(Time(pieTargetDelay)),
                                       "Flows",
                                       UintegerValue(1024),
                                       "UseEcn",
                                       BooleanValue(false));
    }
    else if (queueDisc == "FQ-CoDel")
    {
        tchBottleneck.SetRootQueueDisc("ns3::FqCoDelQueueDisc",
                                       "MaxSize",
                                       QueueSizeValue(QueueSize(maxSizePktsStr)),
                                       "Target",
                                       StringValue("5ms"),
                                       "Interval",
                                       StringValue("100ms"),
                                       "Flows",
                                       UintegerValue(1024),
                                       "UseEcn",
                                       BooleanValue(false));
    }
    else
    {
        NS_ABORT_MSG("Unsupported queueDisc: " << queueDisc);
    }

    QueueDiscContainer bottleneckQdiscs = tchBottleneck.Install(bottleneckDevs.Get(0));
    Ptr<QueueDisc> bottleneckQdisc = bottleneckQdiscs.Get(0);

    // -----------------------------------------------------------------------
    // 4. Assign IPv4 Addresses & Build Routing Tables
    // -----------------------------------------------------------------------
    Ipv4AddressHelper ipv4;
    std::vector<Ipv4InterfaceContainer> leftIfaces(numLeafPerSide);
    std::vector<Ipv4InterfaceContainer> rightIfaces(numLeafPerSide);

    for (uint32_t i = 0; i < numLeafPerSide; ++i)
    {
        std::string leftNet = "10.1." + std::to_string(i) + ".0";
        ipv4.SetBase(leftNet.c_str(), "255.255.255.0");
        leftIfaces[i] = ipv4.Assign(leftDevs[i]);

        std::string rightNet = "10.3." + std::to_string(i) + ".0";
        ipv4.SetBase(rightNet.c_str(), "255.255.255.0");
        rightIfaces[i] = ipv4.Assign(rightDevs[i]);
    }
    ipv4.SetBase("10.2.0.0", "255.255.255.0");
    ipv4.Assign(bottleneckDevs);

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    Ipv4Address shortSenderIp = leftIfaces[0].GetAddress(0);
    Ipv4Address shortReceiverIp = rightIfaces[0].GetAddress(1);

    // -----------------------------------------------------------------------
    // 5. Attach Queue Monitoring Traces
    // -----------------------------------------------------------------------
    QueueStatsCollector queueStats;
    queueStats.shortSenderIp = shortSenderIp;
    queueStats.warmupSec = warmup;
    queueStats.simDurationSec = simDuration;

    if (queueDisc == "SFA-PIE")
    {
        bool connected = bottleneckQdisc->TraceConnectWithoutContext(
            "PacketClassified",
            MakeCallback(&QueueStatsCollector::OnClassified, &queueStats));
        NS_ABORT_MSG_IF(!connected, "SFA-PIE PacketClassified trace unavailable");
    }
    bottleneckQdisc->TraceConnectWithoutContext(
        "Enqueue",
        MakeCallback(&QueueStatsCollector::OnEnqueue, &queueStats));
    bottleneckDevs.Get(0)->TraceConnectWithoutContext(
        "PhyTxEnd",
        MakeCallback(&QueueStatsCollector::OnPhyTxEnd, &queueStats));
    bottleneckQdisc->TraceConnectWithoutContext(
        "DropBeforeEnqueue",
        MakeCallback(&QueueStatsCollector::OnDropBeforeEnqueue, &queueStats));
    bottleneckQdisc->TraceConnectWithoutContext(
        "DropAfterDequeue",
        MakeCallback(&QueueStatsCollector::OnDropAfterDequeue, &queueStats));
    bottleneckQdisc->TraceConnectWithoutContext(
        "SojournTime",
        MakeCallback(&QueueStatsCollector::OnSojournTime, &queueStats));

    std::ofstream queueTraceFile(outDir + "/queue_trace.csv");
    queueTraceFile << "time_s,packets_in_queue,bytes_in_queue,sojourn_ms\n";
    Simulator::Schedule(Seconds(warmup),
                        &SampleQueuePeriodic,
                        bottleneckQdisc,
                        &queueStats,
                        &queueTraceFile,
                        MilliSeconds(queueSampleMs),
                        simDuration);

    // -----------------------------------------------------------------------
    // 6. Setup Background Elephant Flows
    // -----------------------------------------------------------------------
    std::vector<ElephantFlowRecord> elephantRecords(numElephants);
    std::vector<Ptr<PacketSink>> elephantSinks(numElephants);

    for (uint32_t i = 0; i < numElephants; ++i)
    {
        uint16_t port = 5000 + i;
        Ipv4Address dstIp = rightIfaces[i + 1].GetAddress(1);

        PacketSinkHelper sinkHelper("ns3::TcpSocketFactory",
                                    InetSocketAddress(Ipv4Address::GetAny(), port));
        ApplicationContainer sinkApp = sinkHelper.Install(rightNodes.Get(i + 1));
        sinkApp.Start(Seconds(0.0));
        sinkApp.Stop(Seconds(simDuration + 0.5));
        elephantSinks[i] = DynamicCast<PacketSink>(sinkApp.Get(0));

        elephantRecords[i].flowId = i;
        elephantRecords[i].startSec = 0.2 + i * 0.15;

        Ptr<ElephantFlowSender> senderApp =
            CreateObject<ElephantFlowSender>(InetSocketAddress(dstIp, port),
                                             &elephantRecords[i],
                                             warmup);
        leftNodes.Get(i + 1)->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(elephantRecords[i].startSec));
        senderApp->SetStopTime(Seconds(simDuration));
    }

    // Snapshot elephant rx bytes at warmup & simDuration for exact window throughput
    Simulator::Schedule(Seconds(warmup), [&]() {
        for (uint32_t i = 0; i < numElephants; ++i)
        {
            elephantRecords[i].rxBytesAtWarmup = elephantSinks[i]->GetTotalRx();
        }
    });
    Simulator::Schedule(Seconds(simDuration), [&]() {
        for (uint32_t i = 0; i < numElephants; ++i)
        {
            elephantRecords[i].rxBytesAtEnd = elephantSinks[i]->GetTotalRx();
        }
    });

    // -----------------------------------------------------------------------
    // 7. Setup Foreground Web Short Flows (Poisson Arrivals)
    // -----------------------------------------------------------------------
    std::vector<ShortFlowRecord> shortRecords;
    std::vector<Ptr<ShortFlowSender>> shortSenders;

    const uint16_t shortServerPort = 6000;
    Ptr<ShortFlowServer> shortServer =
        Create<ShortFlowServer>(rightNodes.Get(0), shortServerPort, &shortRecords);
    Simulator::Schedule(Seconds(0.1), &ShortFlowServer::Start, shortServer);

    Ptr<ExponentialRandomVariable> expRv = CreateObject<ExponentialRandomVariable>();
    expRv->SetAttribute("Mean", DoubleValue(shortFlowInterval));
    Ptr<UniformRandomVariable> uniRv = CreateObject<UniformRandomVariable>();

    // Generate flow arrival schedule & Web object sizes in [warmup, simDuration - drainTail]
    std::vector<double> spawnTimes;
    double tSpawn = warmup + expRv->GetValue();
    double spawnEnd = std::max(warmup + 1.0, simDuration - drainTail);
    while (tSpawn < spawnEnd)
    {
        ShortFlowRecord rec;
        rec.flowId = static_cast<uint32_t>(shortRecords.size());
        rec.sizeBytes = SampleWebObjectBytes(uniRv, shortFlowMode);
        shortRecords.push_back(rec);
        spawnTimes.push_back(tSpawn);
        tSpawn += expRv->GetValue();
    }

    shortSenders.reserve(shortRecords.size());
    for (size_t i = 0; i < shortRecords.size(); ++i)
    {
        Ptr<ShortFlowSender> sender = Create<ShortFlowSender>(
            leftNodes.Get(0),
            InetSocketAddress(shortReceiverIp, shortServerPort),
            &shortRecords[i],
            shortRecords[i].sizeBytes);
        shortSenders.push_back(sender);
        Simulator::Schedule(Seconds(spawnTimes[i]), &ShortFlowSender::Start, sender);
    }

    // -----------------------------------------------------------------------
    // 8. Run Simulation
    // -----------------------------------------------------------------------
    Simulator::Stop(Seconds(simDuration + 0.05));
    Simulator::Run();
    queueTraceFile.close();

    // -----------------------------------------------------------------------
    // 9. Export Standardized CSV Outputs
    // -----------------------------------------------------------------------
    double windowSec = simDuration - warmup;
    DataRate bwRate(bandwidth);
    double bwMbps = bwRate.GetBitRate() / 1e6;

    // 9a. short_flows.csv
    std::ofstream sfFile(outDir + "/short_flows.csv");
    sfFile << "flow_id,start_s,end_s,fct_ms,size_bytes,completed,rto_count,syn_rto_count,retx_count\n";
    std::vector<double> completedFctsMs;
    uint32_t shortCompleted = 0;
    uint32_t shortRtoTotal = 0;
    uint32_t shortFlowsWithRto = 0;

    for (const auto& rec : shortRecords)
    {
        double fctMs = rec.completed ? (rec.endSec - rec.startSec) * 1000.0 : -1.0;
        sfFile << rec.flowId << "," << std::fixed << std::setprecision(6) << rec.startSec << ","
               << rec.endSec << "," << std::setprecision(3) << fctMs << "," << rec.sizeBytes << ","
               << (rec.completed ? 1 : 0) << "," << rec.rtoCount << "," << rec.synRtoCount << ","
               << rec.retxCount << "\n";
        if (rec.completed)
        {
            shortCompleted++;
            completedFctsMs.push_back(fctMs);
        }
        shortRtoTotal += rec.rtoCount;
        if (rec.rtoCount > 0)
        {
            shortFlowsWithRto++;
        }
    }
    sfFile.close();

    // 9b. elephant_flows.csv
    std::ofstream efFile(outDir + "/elephant_flows.csv");
    efFile << "flow_id,start_s,rx_bytes_window,throughput_mbps,rto_count,retx_count\n";
    double sumTput = 0.0;
    double sumTputSq = 0.0;
    uint32_t elephantRtoTotal = 0;

    for (const auto& rec : elephantRecords)
    {
        uint64_t rxWin =
            (rec.rxBytesAtEnd >= rec.rxBytesAtWarmup) ? (rec.rxBytesAtEnd - rec.rxBytesAtWarmup) : 0;
        double tputMbps = (rxWin * 8.0) / (windowSec * 1e6);
        sumTput += tputMbps;
        sumTputSq += tputMbps * tputMbps;
        elephantRtoTotal += rec.rtoCount;

        efFile << rec.flowId << "," << std::fixed << std::setprecision(3) << rec.startSec << ","
               << rxWin << "," << std::setprecision(4) << tputMbps << "," << rec.rtoCount << ","
               << rec.retxCount << "\n";
    }
    efFile.close();

    double jainFairness =
        (numElephants > 0 && sumTputSq > 0.0) ? ((sumTput * sumTput) / (numElephants * sumTputSq)) : 0.0;
    double linkUtilPct =
        (bwMbps > 0.0) ? ((queueStats.totalTxBytes * 8.0) / (windowSec * bwMbps * 1e6) * 100.0) : 0.0;

    // 9c. Aggregate Short & Queue metrics
    double fctMean = 0.0;
    if (!completedFctsMs.empty())
    {
        fctMean = std::accumulate(completedFctsMs.begin(), completedFctsMs.end(), 0.0) /
                  completedFctsMs.size();
    }
    double fctP50 = Percentile(completedFctsMs, 50.0);
    double fctP95 = Percentile(completedFctsMs, 95.0);
    double fctP99 = Percentile(completedFctsMs, 99.0);

    double qDelayMean = 0.0;
    if (!queueStats.sojournSamplesMs.empty())
    {
        qDelayMean =
            std::accumulate(queueStats.sojournSamplesMs.begin(), queueStats.sojournSamplesMs.end(), 0.0) /
            queueStats.sojournSamplesMs.size();
    }
    double qDelayP95 = Percentile(queueStats.sojournSamplesMs, 95.0);
    double qDelayP99 = Percentile(queueStats.sojournSamplesMs, 99.0);

    uint64_t shortArrived = queueStats.shortEnqueued + queueStats.shortDroppedBefore;
    uint64_t shortDropped = queueStats.shortDroppedBefore + queueStats.shortDroppedAfter;
    double shortDropPct = (shortArrived > 0) ? (100.0 * shortDropped / shortArrived) : 0.0;

    uint64_t eleArrived = queueStats.elephantEnqueued + queueStats.elephantDroppedBefore;
    uint64_t eleDropped = queueStats.elephantDroppedBefore + queueStats.elephantDroppedAfter;
    double eleDropPct = (eleArrived > 0) ? (100.0 * eleDropped / eleArrived) : 0.0;

    double shortRtoFlowPct =
        (!shortRecords.empty()) ? (100.0 * shortFlowsWithRto / shortRecords.size()) : 0.0;

    // 9d. summary.csv
    std::ofstream sumFile(outDir + "/summary.csv");
    sumFile << "queue_disc,rng_run,bandwidth_mbps,warmup_s,sim_duration_s,link_util_pct,"
            << "elephant_total_mbps,jain_fairness,short_flows_total,short_flows_completed,"
            << "short_fct_mean_ms,short_fct_p50_ms,short_fct_p95_ms,short_fct_p99_ms,"
            << "short_rto_total,short_flows_with_rto_pct,elephant_rto_total,"
            << "short_arrived_pkts,short_dropped_pkts,short_drop_rate_pct,"
            << "elephant_arrived_pkts,elephant_dropped_pkts,elephant_drop_rate_pct,"
            << "queue_delay_mean_ms,queue_delay_p95_ms,queue_delay_p99_ms\n";
    sumFile << queueDisc << "," << rngRun << "," << std::fixed << std::setprecision(2) << bwMbps
            << "," << warmup << "," << simDuration << "," << linkUtilPct << ","
            << std::setprecision(4) << sumTput << "," << jainFairness << ","
            << shortRecords.size() << "," << shortCompleted << "," << std::setprecision(3)
            << fctMean << "," << fctP50 << "," << fctP95 << "," << fctP99 << "," << shortRtoTotal
            << "," << std::setprecision(2) << shortRtoFlowPct << "," << elephantRtoTotal << ","
            << shortArrived << "," << shortDropped << "," << std::setprecision(3) << shortDropPct
            << "," << eleArrived << "," << eleDropped << "," << eleDropPct << "," << qDelayMean
            << "," << qDelayP95 << "," << qDelayP99 << "\n";
    sumFile.close();

    std::cout << "[" << queueDisc << " | run=" << rngRun << "] "
              << "Util=" << std::fixed << std::setprecision(1) << linkUtilPct << "% | "
              << "QDelay=" << qDelayMean << "ms | "
              << "Short(" << shortCompleted << "/" << shortRecords.size() << ") "
              << "Mean=" << fctMean << "ms P50=" << fctP50 << "ms P95=" << fctP95
              << "ms P99=" << fctP99 << "ms | "
              << "ShortDrop=" << std::setprecision(2) << shortDropPct << "% "
              << "ShortRTO=" << shortRtoTotal << " | "
              << "Jain=" << std::setprecision(3) << jainFairness;
    if (queueDisc == "SFA-PIE")
    {
        std::cout << " | ShortAsElephant=" << queueStats.shortAsElephant << "/"
                  << queueStats.trueShortClassified;
    }
    std::cout << std::endl;

    Simulator::Destroy();
    return 0;
}
