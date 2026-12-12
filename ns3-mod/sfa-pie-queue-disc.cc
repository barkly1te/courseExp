/*
 * Copyright (c) 2016 NITK Surathkal
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Authors: Shravya Ks <shravya.ks0@gmail.com>
 *          Smriti Murali <m.smriti.95@gmail.com>
 *          Mohit P. Tahiliani <tahiliani@nitk.edu.in>
 */

/*
 * PORT NOTE: This code was ported from ns-2.36rc1 (queue/pie.cc).
 * Most of the comments are also ported from the same.
 */

#include "sfa-pie-queue-disc.h"

#include "ns3/abort.h"
#include "ns3/double.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/enum.h"
#include "ns3/log.h"
#include "ns3/simulator.h"
#include "ns3/uinteger.h"

#include <algorithm>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("SfaPieQueueDisc");

NS_OBJECT_ENSURE_REGISTERED(SfaPieQueueDisc);

TypeId
SfaPieQueueDisc::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::SfaPieQueueDisc")
            .SetParent<QueueDisc>()
            .SetGroupName("TrafficControl")
            .AddConstructor<SfaPieQueueDisc>()
            .AddAttribute("MeanPktSize",
                          "Average of packet size",
                          UintegerValue(1000),
                          MakeUintegerAccessor(&SfaPieQueueDisc::m_meanPktSize),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("A",
                          "Value of alpha",
                          DoubleValue(0.125),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_a),
                          MakeDoubleChecker<double>())
            .AddAttribute("B",
                          "Value of beta",
                          DoubleValue(1.25),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_b),
                          MakeDoubleChecker<double>())
            .AddAttribute("Tupdate",
                          "Time period to calculate drop probability",
                          TimeValue(MilliSeconds(15)),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_tUpdate),
                          MakeTimeChecker())
            .AddAttribute("Supdate",
                          "Start time of the update timer",
                          TimeValue(Seconds(0)),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_sUpdate),
                          MakeTimeChecker())
            .AddAttribute("MaxSize",
                          "The maximum number of packets accepted by this queue disc",
                          QueueSizeValue(QueueSize("25p")),
                          MakeQueueSizeAccessor(&QueueDisc::SetMaxSize, &QueueDisc::GetMaxSize),
                          MakeQueueSizeChecker())
            .AddAttribute("DequeueThreshold",
                          "Minimum queue size in bytes before dequeue rate is measured",
                          UintegerValue(16384),
                          MakeUintegerAccessor(&SfaPieQueueDisc::m_dqThreshold),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("QueueDelayReference",
                          "Desired queue delay",
                          TimeValue(MilliSeconds(15)),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_qDelayRef),
                          MakeTimeChecker())
            .AddAttribute("MaxBurstAllowance",
                          "Current max burst allowance before random drop",
                          TimeValue(MilliSeconds(150)),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_maxBurst),
                          MakeTimeChecker())
            .AddAttribute("UseDequeueRateEstimator",
                          "Enable/Disable usage of Dequeue Rate Estimator",
                          BooleanValue(false),
                          MakeBooleanAccessor(&SfaPieQueueDisc::m_useDqRateEstimator),
                          MakeBooleanChecker())
            .AddAttribute("UseCapDropAdjustment",
                          "Enable/Disable Cap Drop Adjustment feature mentioned in RFC 8033",
                          BooleanValue(true),
                          MakeBooleanAccessor(&SfaPieQueueDisc::m_isCapDropAdjustment),
                          MakeBooleanChecker())
            .AddAttribute("UseEcn",
                          "True to use ECN (packets are marked instead of being dropped)",
                          BooleanValue(false),
                          MakeBooleanAccessor(&SfaPieQueueDisc::m_useEcn),
                          MakeBooleanChecker())
            .AddAttribute("MarkEcnThreshold",
                          "ECN marking threshold (RFC 8033 suggests 0.1 (i.e., 10%) default)",
                          DoubleValue(0.1),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_markEcnTh),
                          MakeDoubleChecker<double>(0, 1))
            .AddAttribute("UseDerandomization",
                          "Enable/Disable Derandomization feature mentioned in RFC 8033",
                          BooleanValue(false),
                          MakeBooleanAccessor(&SfaPieQueueDisc::m_useDerandomization),
                          MakeBooleanChecker())
            .AddAttribute("ActiveThreshold",
                          "Threshold for activating PIE (disabled by default)",
                          TimeValue(Time::Max()),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_activeThreshold),
                          MakeTimeChecker())
            .AddAttribute("CeThreshold",
                          "The FqPie CE threshold for marking packets",
                          TimeValue(Time::Max()),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_ceThreshold),
                          MakeTimeChecker())
            .AddAttribute("UseL4s",
                          "True to use L4S (only ECT1 packets are marked at CE threshold)",
                          BooleanValue(false),
                          MakeBooleanAccessor(&SfaPieQueueDisc::m_useL4s),
                          MakeBooleanChecker())
            .AddAttribute("KThreshold",
                          "Packets per flow eligible for short-flow protection",
                          UintegerValue(45),
                          MakeUintegerAccessor(&SfaPieQueueDisc::m_kThreshold),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("SketchDepth",
                          "Number of independent sketch rows",
                          UintegerValue(3),
                          MakeUintegerAccessor(&SfaPieQueueDisc::m_sketchDepth),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("SketchWidth",
                          "Counters per sketch row",
                          UintegerValue(1024),
                          MakeUintegerAccessor(&SfaPieQueueDisc::m_sketchWidth),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("AgingInterval",
                          "Interval between counter halvings (zero disables aging)",
                          TimeValue(MilliSeconds(1500)),
                          MakeTimeAccessor(&SfaPieQueueDisc::m_agingInterval),
                          MakeTimeChecker(Seconds(0)))
            .AddAttribute("CompensationMode",
                          "Elephant drop probability compensation",
                          EnumValue<CompensationMode>(COMP_ADAPTIVE),
                          MakeEnumAccessor<CompensationMode>(&SfaPieQueueDisc::m_compMode),
                          MakeEnumChecker<CompensationMode>(COMP_NONE,
                                                            "none",
                                                            COMP_STATIC,
                                                            "static",
                                                            COMP_ADAPTIVE,
                                                            "adaptive"))
            .AddAttribute("StaticAlpha",
                          "Static elephant probability multiplier",
                          DoubleValue(1.15),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_staticAlpha),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("MaxShortRatio",
                          "Short packet fraction eligible for full exemption",
                          DoubleValue(0.5),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_maxShortRatio),
                          MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("ShortRatioAlpha",
                          "Weight of the newest nonempty sampling window",
                          DoubleValue(0.25),
                          MakeDoubleAccessor(&SfaPieQueueDisc::m_shortRatioAlpha),
                          MakeDoubleChecker<double>(1e-9, 1.0))
            .AddTraceSource("PacketClassified",
                            "Flow classification before the PIE decision",
                            MakeTraceSourceAccessor(&SfaPieQueueDisc::m_classifyTrace),
                            "ns3::SfaPieQueueDisc::PacketClassifiedCallback");

    return tid;
}

SfaPieQueueDisc::SfaPieQueueDisc()
    : QueueDisc(QueueDiscSizePolicy::SINGLE_INTERNAL_QUEUE)
{
    NS_LOG_FUNCTION(this);
    m_uv = CreateObject<UniformRandomVariable>();
}

SfaPieQueueDisc::~SfaPieQueueDisc()
{
    NS_LOG_FUNCTION(this);
}

void
SfaPieQueueDisc::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_uv = nullptr;
    m_rtrsEvent.Cancel();
    QueueDisc::DoDispose();
}

Time
SfaPieQueueDisc::GetQueueDelay()
{
    return m_qDelay;
}

int64_t
SfaPieQueueDisc::AssignStreams(int64_t stream)
{
    NS_LOG_FUNCTION(this << stream);
    m_uv->SetStream(stream);
    return 1;
}

double
SfaPieQueueDisc::GetShortRatio() const
{
    return m_shortRatio;
}

uint64_t
SfaPieQueueDisc::GetShortClassifiedPackets() const
{
    return m_shortClassifiedPkts;
}

uint64_t
SfaPieQueueDisc::GetElephantClassifiedPackets() const
{
    return m_elephantClassifiedPkts;
}

uint64_t
SfaPieQueueDisc::GetShortExemptedChecks() const
{
    return m_shortExemptedChecks;
}

uint64_t
SfaPieQueueDisc::GetQuotaTriggeredChecks() const
{
    return m_quotaTriggeredChecks;
}

std::size_t
SfaPieQueueDisc::GetSketchMemoryBytes() const
{
    return m_sketch.size() * sizeof(uint16_t);
}

void
SfaPieQueueDisc::ResetSketch()
{
    m_sketch.assign(static_cast<std::size_t>(m_sketchDepth) * m_sketchWidth, 0);
    m_hashSalts.resize(m_sketchDepth);
    for (uint32_t r = 0; r < m_sketchDepth; ++r)
    {
        // Multiplication by an odd number permutes the 32-bit values.
        m_hashSalts[r] = 0x9e3779b9u * (r + 1);
    }
}

bool
SfaPieQueueDisc::SketchReady() const
{
    return !m_sketch.empty() && m_hashSalts.size() == m_sketchDepth &&
           m_sketch.size() == static_cast<std::size_t>(m_sketchDepth) * m_sketchWidth;
}

std::size_t
SfaPieQueueDisc::SketchIndex(Ptr<const QueueDiscItem> item, uint32_t row) const
{
    const uint32_t col = item->Hash(m_hashSalts[row]) % m_sketchWidth;
    return static_cast<std::size_t>(row) * m_sketchWidth + col;
}

uint16_t
SfaPieQueueDisc::UpdateSketch(Ptr<const QueueDiscItem> item)
{
    if (!SketchReady())
    {
        ResetSketch();
    }
    uint16_t estimate = std::numeric_limits<uint16_t>::max();
    for (uint32_t r = 0; r < m_sketchDepth; ++r)
    {
        auto& cell = m_sketch[SketchIndex(item, r)];
        if (cell < std::numeric_limits<uint16_t>::max())
        {
            ++cell;
        }
        estimate = std::min(estimate, cell);
    }
    return estimate;
}

uint16_t
SfaPieQueueDisc::QueryFlowCount(Ptr<const QueueDiscItem> item) const
{
    if (!SketchReady())
    {
        return 0;
    }
    uint16_t estimate = std::numeric_limits<uint16_t>::max();
    for (uint32_t r = 0; r < m_sketchDepth; ++r)
    {
        estimate = std::min(estimate, m_sketch[SketchIndex(item, r)]);
    }
    return estimate;
}

bool
SfaPieQueueDisc::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);

    QueueSize nQueued = GetCurrentSize();
    if (nQueued + item > GetMaxSize())
    {
        // Drops due to queue limit: reactive
        DropBeforeEnqueue(item, FORCED_DROP);
        m_accuProb = 0;
        return false;
    }

    const uint16_t estCount = UpdateSketch(item);
    const bool isShort = m_kThreshold > 0 && estCount <= m_kThreshold;
    ++m_windowTotalPkts;
    if (isShort)
    {
        ++m_windowShortPkts;
        ++m_shortClassifiedPkts;
    }
    else
    {
        ++m_elephantClassifiedPkts;
    }
    m_classifyTrace(item, isShort, estCount);

    // If L4S is enabled, then check if the packet is ECT1, and if it is then set isEct true
    bool isEct1 = false;
    if (item && m_useL4s)
    {
        uint8_t tosByte = 0;
        if (item->GetUint8Value(QueueItem::IP_DSFIELD, tosByte) &&
            (((tosByte & 0x3) == 1) || (tosByte & 0x3) == 3))
        {
            if ((tosByte & 0x3) == 1)
            {
                NS_LOG_DEBUG("Enqueueing ECT1 packet " << static_cast<uint16_t>(tosByte & 0x3));
            }
            else
            {
                NS_LOG_DEBUG("Enqueueing CE packet " << static_cast<uint16_t>(tosByte & 0x3));
            }
            isEct1 = true;
        }
    }

    // isEct1 will be true only if L4S enabled as well as the packet is ECT1.
    // If L4S is enabled and packet is ECT1 then directly enqueue the packet.
    if ((m_activeThreshold == Time::Max() || m_active) && !isEct1 &&
        DropEarly(item, nQueued.GetValue(), isShort))
    {
        if (!m_useEcn || m_dropProb >= m_markEcnTh || !Mark(item, UNFORCED_MARK))
        {
            // Early probability drop: proactive
            DropBeforeEnqueue(item, UNFORCED_DROP);
            m_accuProb = 0;
            return false;
        }
    }

    // No drop
    bool retval = GetInternalQueue(0)->Enqueue(item);

    // If the queue is over a certain threshold, Turn ON PIE
    if (m_activeThreshold != Time::Max() && !m_active && m_qDelay >= m_activeThreshold)
    {
        m_active = true;
        m_qDelayOld = Seconds(0);
        m_dropProb = 0;
        m_inMeasurement = true;
        m_dqCount = 0;
        m_avgDqRate = 0;
        m_burstAllowance = m_maxBurst;
        m_accuProb = 0;
        m_dqStart = Now();
    }

    // If queue has been Idle for a while, Turn OFF PIE
    // Reset Counters when accessing the queue after some idle period if PIE was active before
    if (m_activeThreshold != Time::Max() && m_dropProb == 0 && m_qDelayOld.GetMilliSeconds() == 0 &&
        m_qDelay.GetMilliSeconds() == 0)
    {
        m_active = false;
        m_inMeasurement = false;
    }

    // If Queue::Enqueue fails, QueueDisc::DropBeforeEnqueue is called by the
    // internal queue because QueueDisc::AddInternalQueue sets the trace callback

    NS_LOG_LOGIC("\t bytesInQueue  " << GetInternalQueue(0)->GetNBytes());
    NS_LOG_LOGIC("\t packetsInQueue  " << GetInternalQueue(0)->GetNPackets());

    return retval;
}

void
SfaPieQueueDisc::InitializeParams()
{
    ResetSketch();
    m_rtrsEvent = Simulator::Schedule(m_sUpdate, &SfaPieQueueDisc::CalculateP, this);

    // Initially queue is empty so variables are initialize to zero except m_dqCount
    m_inMeasurement = false;
    m_dqCount = DQCOUNT_INVALID;
    m_dropProb = 0;
    m_avgDqRate = 0.0;
    m_dqStart = Seconds(0);
    m_burstState = NO_BURST;
    m_qDelayOld = Seconds(0);
    m_accuProb = 0.0;
    m_active = false;
}

bool
SfaPieQueueDisc::DropEarly(Ptr<QueueDiscItem> item, uint32_t qSize, bool isShort)
{
    NS_LOG_FUNCTION(this << item << qSize);
    if (m_burstAllowance.GetSeconds() > 0)
    {
        // If there is still burst_allowance left, skip random early drop.
        return false;
    }

    if (m_burstState == NO_BURST)
    {
        m_burstState = IN_BURST_PROTECTING;
        m_burstAllowance = m_maxBurst;
    }

    double p = m_dropProb;

    uint32_t packetSize = item->GetSize();

    if (GetMaxSize().GetUnit() == QueueSizeUnit::BYTES)
    {
        p = p * packetSize / m_meanPktSize;
    }

    // Safeguard PIE to be work conserving (Section 4.1 of RFC 8033)
    if ((m_qDelayOld.GetSeconds() < (0.5 * m_qDelayRef.GetSeconds()) && m_dropProb < 0.2) ||
        (GetMaxSize().GetUnit() == QueueSizeUnit::BYTES && qSize <= 2 * m_meanPktSize) ||
        (GetMaxSize().GetUnit() == QueueSizeUnit::PACKETS && qSize <= 2))
    {
        return false;
    }

    double pEff = p;
    if (isShort)
    {
        if (m_shortRatio <= m_maxShortRatio)
        {
            if (p > 0.0)
            {
                ++m_shortExemptedChecks;
            }
            return false;
        }

        ++m_quotaTriggeredChecks;
        const double denom = m_shortRatio * (1.0 - m_maxShortRatio);
        pEff = denom <= 1e-9
                   ? p
                   : std::clamp(p * (m_shortRatio - m_maxShortRatio) / denom, 0.0, 1.0);
    }
    else
    {
        switch (m_compMode)
        {
        case COMP_NONE:
            break;
        case COMP_STATIC:
            pEff = std::min(1.0, p * m_staticAlpha);
            break;
        case COMP_ADAPTIVE: {
            const double capped = std::min(m_shortRatio, m_maxShortRatio);
            const double denom = 1.0 - capped;
            pEff = denom <= 1e-9 ? (p > 0.0 ? 1.0 : 0.0) : std::min(1.0, p / denom);
            break;
        }
        }
    }

    if (m_useDerandomization)
    {
        if (pEff == 0)
        {
            m_accuProb = 0;
        }
        m_accuProb += pEff;
        if (m_accuProb < 0.85)
        {
            return false;
        }
        else if (m_accuProb >= 8.5)
        {
            return true;
        }
    }

    double u = m_uv->GetValue();
    return u <= pEff;
}

void
SfaPieQueueDisc::CalculateP()
{
    NS_LOG_FUNCTION(this);

    if (m_windowTotalPkts > 0)
    {
        const double sampleRs = static_cast<double>(m_windowShortPkts) / m_windowTotalPkts;
        if (!m_shortRatioInitialized)
        {
            m_shortRatio = sampleRs;
            m_shortRatioInitialized = true;
        }
        else
        {
            m_shortRatio = (1.0 - m_shortRatioAlpha) * m_shortRatio + m_shortRatioAlpha * sampleRs;
        }
    }
    m_windowShortPkts = 0;
    m_windowTotalPkts = 0;

    if (m_agingInterval.IsStrictlyPositive())
    {
        m_agingElapsed += m_tUpdate;
        while (m_agingElapsed >= m_agingInterval)
        {
            for (auto& cell : m_sketch)
            {
                cell >>= 1;
            }
            m_agingElapsed -= m_agingInterval;
        }
    }

    Time qDelay;
    double p = 0.0;
    bool missingInitFlag = false;

    if (m_useDqRateEstimator)
    {
        if (m_avgDqRate > 0)
        {
            qDelay = Seconds(GetInternalQueue(0)->GetNBytes() / m_avgDqRate);
        }
        else
        {
            qDelay = Seconds(0);
            missingInitFlag = true;
        }
        m_qDelay = qDelay;
    }
    else
    {
        qDelay = m_qDelay;
    }
    NS_LOG_DEBUG("Queue delay while calculating probability: " << qDelay.GetMilliSeconds() << "ms");

    if (m_burstAllowance.GetSeconds() > 0)
    {
        m_dropProb = 0;
    }
    else
    {
        p = m_a * (qDelay.GetSeconds() - m_qDelayRef.GetSeconds()) +
            m_b * (qDelay.GetSeconds() - m_qDelayOld.GetSeconds());
        if (m_dropProb < 0.000001)
        {
            p /= 2048;
        }
        else if (m_dropProb < 0.00001)
        {
            p /= 512;
        }
        else if (m_dropProb < 0.0001)
        {
            p /= 128;
        }
        else if (m_dropProb < 0.001)
        {
            p /= 32;
        }
        else if (m_dropProb < 0.01)
        {
            p /= 8;
        }
        else if (m_dropProb < 0.1)
        {
            p /= 2;
        }
        else
        {
            // The pseudocode in Section 4.2 of RFC 8033 suggests to use this for
            // assignment of p, but this assignment causes build failure on Mac OS
            // p = p;
        }

        // Cap Drop Adjustment (Section 5.5 of RFC 8033)
        if (m_isCapDropAdjustment && (m_dropProb >= 0.1) && (p > 0.02))
        {
            p = 0.02;
        }
    }

    p += m_dropProb;

    // For non-linear drop in prob
    // Decay the drop probability exponentially (Section 4.2 of RFC 8033)
    if (qDelay.GetSeconds() == 0 && m_qDelayOld.GetSeconds() == 0)
    {
        p *= 0.98;
    }

    // bound the drop probability (Section 4.2 of RFC 8033)
    if (p < 0)
    {
        m_dropProb = 0;
    }
    else if (p > 1)
    {
        m_dropProb = 1;
    }
    else
    {
        m_dropProb = p;
    }

    // Section 4.4 #2
    if (m_burstAllowance < m_tUpdate)
    {
        m_burstAllowance = Seconds(0);
    }
    else
    {
        m_burstAllowance -= m_tUpdate;
    }

    auto burstResetLimit = static_cast<uint32_t>(BURST_RESET_SECONDS / m_tUpdate.GetSeconds());
    if ((qDelay.GetSeconds() < 0.5 * m_qDelayRef.GetSeconds()) &&
        (m_qDelayOld.GetSeconds() < (0.5 * m_qDelayRef.GetSeconds())) && (m_dropProb == 0) &&
        !missingInitFlag)
    {
        m_dqCount = DQCOUNT_INVALID;
        m_avgDqRate = 0.0;
    }
    if ((qDelay.GetSeconds() < 0.5 * m_qDelayRef.GetSeconds()) &&
        (m_qDelayOld.GetSeconds() < (0.5 * m_qDelayRef.GetSeconds())) && (m_dropProb == 0) &&
        (m_burstAllowance.GetSeconds() == 0))
    {
        if (m_burstState == IN_BURST_PROTECTING)
        {
            m_burstState = IN_BURST;
            m_burstReset = 0;
        }
        else if (m_burstState == IN_BURST)
        {
            m_burstReset++;
            if (m_burstReset > burstResetLimit)
            {
                m_burstReset = 0;
                m_burstState = NO_BURST;
            }
        }
    }
    else if (m_burstState == IN_BURST)
    {
        m_burstReset = 0;
    }

    m_qDelayOld = qDelay;
    m_rtrsEvent = Simulator::Schedule(m_tUpdate, &SfaPieQueueDisc::CalculateP, this);
}

Ptr<QueueDiscItem>
SfaPieQueueDisc::DoDequeue()
{
    NS_LOG_FUNCTION(this);

    if (GetInternalQueue(0)->IsEmpty())
    {
        NS_LOG_LOGIC("Queue empty");
        return nullptr;
    }

    Ptr<QueueDiscItem> item = GetInternalQueue(0)->Dequeue();
    NS_ASSERT_MSG(item, "Dequeue null, but internal queue not empty");

    // If L4S is enabled and packet is ECT1, then check if delay is greater
    // than CE threshold and if it is then mark the packet,
    // skip PIE steps, and return the item.
    if (m_useL4s)
    {
        uint8_t tosByte = 0;
        if (item->GetUint8Value(QueueItem::IP_DSFIELD, tosByte) &&
            (((tosByte & 0x3) == 1) || (tosByte & 0x3) == 3))
        {
            if ((tosByte & 0x3) == 1)
            {
                NS_LOG_DEBUG("ECT1 packet " << static_cast<uint16_t>(tosByte & 0x3));
            }
            else
            {
                NS_LOG_DEBUG("CE packet " << static_cast<uint16_t>(tosByte & 0x3));
            }
            if ((Now() - item->GetTimeStamp() > m_ceThreshold) &&
                Mark(item, CE_THRESHOLD_EXCEEDED_MARK))
            {
                NS_LOG_LOGIC("Marking due to CeThreshold " << m_ceThreshold.GetSeconds());
            }
            return item;
        }
    }

    // if not in a measurement cycle and the queue has built up to dq_threshold,
    // start the measurement cycle
    if (m_useDqRateEstimator)
    {
        if ((GetInternalQueue(0)->GetNBytes() >= m_dqThreshold) && (!m_inMeasurement))
        {
            m_dqStart = Now();
            m_dqCount = 0;
            m_inMeasurement = true;
        }

        if (m_inMeasurement)
        {
            m_dqCount += item->GetSize();

            // done with a measurement cycle
            if (m_dqCount >= m_dqThreshold)
            {
                Time dqTime = Now() - m_dqStart;
                if (dqTime.IsStrictlyPositive())
                {
                    if (m_avgDqRate == 0)
                    {
                        m_avgDqRate = m_dqCount / dqTime.GetSeconds();
                    }
                    else
                    {
                        m_avgDqRate =
                            (0.5 * m_avgDqRate) + (0.5 * (m_dqCount / dqTime.GetSeconds()));
                    }
                }
                NS_LOG_DEBUG("Average Dequeue Rate after Dequeue: " << m_avgDqRate);

                // restart a measurement cycle if there is enough data
                if (GetInternalQueue(0)->GetNBytes() > m_dqThreshold)
                {
                    m_dqStart = Now();
                    m_dqCount = 0;
                    m_inMeasurement = true;
                }
                else
                {
                    m_dqCount = 0;
                    m_inMeasurement = false;
                }
            }
        }
    }
    else
    {
        m_qDelay = Now() - item->GetTimeStamp();

        if (GetInternalQueue(0)->GetNBytes() == 0)
        {
            m_qDelay = Seconds(0);
        }
    }
    return item;
}

bool
SfaPieQueueDisc::CheckConfig()
{
    NS_LOG_FUNCTION(this);
    if (GetNQueueDiscClasses() > 0)
    {
        NS_LOG_ERROR("SfaPieQueueDisc cannot have classes");
        return false;
    }

    if (GetNPacketFilters() > 0)
    {
        NS_LOG_ERROR("SfaPieQueueDisc cannot have packet filters");
        return false;
    }

    if (GetNInternalQueues() == 0)
    {
        // add  a DropTail queue
        AddInternalQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    if (GetNInternalQueues() != 1)
    {
        NS_LOG_ERROR("SfaPieQueueDisc needs 1 internal queue");
        return false;
    }

    return true;
}

} // namespace ns3
