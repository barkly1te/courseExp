// SPDX-License-Identifier: GPL-2.0-only

#include "ns3/double.h"
#include "ns3/hash.h"
#include "ns3/packet.h"
#include "ns3/pie-queue-disc.h"
#include "ns3/sfa-pie-queue-disc.h"
#include "ns3/simulator.h"
#include "ns3/string.h"
#include "ns3/test.h"
#include "ns3/uinteger.h"

#include <cmath>

using namespace ns3;

class SfaPieTestItem : public QueueDiscItem
{
  public:
    explicit SfaPieTestItem(uint32_t flowId)
        : QueueDiscItem(Create<Packet>(1000), Address(), 0),
          m_flowId(flowId)
    {
    }

    void AddHeader() override {}
    bool Mark() override
    {
        return false;
    }

    uint32_t Hash(uint32_t perturbation) const override
    {
        const uint32_t key[] = {m_flowId, perturbation};
        return Hash32(reinterpret_cast<const char*>(key), sizeof(key));
    }

  private:
    uint32_t m_flowId;
};

class SfaPieQueueDiscTestCase : public TestCase
{
  public:
    using Scenario = void (SfaPieQueueDiscTestCase::*)();

    SfaPieQueueDiscTestCase(const std::string& name, Scenario scenario)
        : TestCase(name),
          m_scenario(scenario)
    {
    }

    void Capacity()
    {
        auto q = MakeQueue("3p");
        Send(q, 1, 3);
        auto item = Create<SfaPieTestItem>(2);
        const auto before = q->QueryFlowCount(item);
        const bool accepted = q->Enqueue(item);
        NS_TEST_ASSERT_MSG_EQ(accepted, false, "Short packet exceeded capacity");
        NS_TEST_ASSERT_MSG_EQ(q->GetStats().GetNDroppedPackets(q->FORCED_DROP), 1, "Forced drop");
        NS_TEST_ASSERT_MSG_EQ(q->QueryFlowCount(item), before, "Overflow updated sketch");
        NS_TEST_ASSERT_MSG_EQ(q->GetShortClassifiedPackets(), 3, "Overflow was classified");
    }

    void Boundary()
    {
        auto q = MakeQueue();
        Send(q, 1, 3);
        q->m_dropProb = 1.0;
        q->TraceConnectWithoutContext("PacketClassified",
                                      MakeCallback(&SfaPieQueueDiscTestCase::Classified, this));
        Send(q, 2, 4);
        NS_TEST_ASSERT_MSG_EQ(Early(q), 0, "First K packets must be protected");
        NS_TEST_ASSERT_MSG_EQ(q->GetShortExemptedChecks(), 4, "Expected four exemptions");
        Send(q, 2, 3);
        NS_TEST_ASSERT_MSG_EQ(Early(q), 3, "K+1 and subsequent packets should drop");
        NS_TEST_ASSERT_MSG_EQ(m_traceCount, 7, "Trace must include early drops");
        NS_TEST_ASSERT_MSG_EQ(q->GetElephantClassifiedPackets(), 3, "Wrong elephant count");
    }

    void Saturation()
    {
        auto q = MakeQueue();
        q->SetAttribute("AgingInterval", TimeValue(Seconds(0)));
        auto item = Create<SfaPieTestItem>(1);
        NS_TEST_ASSERT_MSG_EQ(q->GetSketchMemoryBytes(), 6144, "Wrong sketch size");
        for (uint32_t i = 0; i < 65540; ++i)
        {
            q->Enqueue(Create<SfaPieTestItem>(1));
            q->Dequeue();
        }
        NS_TEST_ASSERT_MSG_EQ(q->QueryFlowCount(item), 65535, "Counter wrapped");
    }

    void Aging()
    {
        auto q = MakeQueue();
        q->SetAttribute("AgingInterval", TimeValue(MilliSeconds(30)));
        Send(q, 1, 100);
        auto item = Create<SfaPieTestItem>(1);
        RunFor(16);
        NS_TEST_ASSERT_MSG_EQ(q->QueryFlowCount(item), 100, "Premature aging");
        RunFor(15);
        NS_TEST_ASSERT_MSG_EQ(q->QueryFlowCount(item), 50, "First halving");
        RunFor(30);
        NS_TEST_ASSERT_MSG_EQ(q->QueryFlowCount(item), 25, "Second halving");
    }

    void Quota()
    {
        auto q = MakeQueue();
        q->SetAttribute("MaxShortRatio", DoubleValue(1.0));
        for (uint32_t flow = 1; flow <= 16; ++flow)
        {
            Send(q, flow, 4);
        }
        RunFor(16);
        NS_TEST_ASSERT_MSG_EQ(q->GetShortRatio(), 1.0, "First sample should be unfiltered");
        q->m_dropProb = 0.25;
        Send(q, 17, 4);
        NS_TEST_ASSERT_MSG_EQ(q->GetShortExemptedChecks(), 4, "Full quota protects shorts");
        Send(q, 17, 1);
        NS_TEST_ASSERT_MSG_EQ(Early(q), 1, "Elephant should drop at unit short ratio");
        NS_TEST_ASSERT_MSG_EQ(std::isfinite(q->m_dropProb), true, "Invalid probability");

        q->SetAttribute("MaxShortRatio", DoubleValue(0.5));
        q->m_dropProb = 1.0;
        Send(q, 18, 4);
        NS_TEST_ASSERT_MSG_EQ(q->GetQuotaTriggeredChecks(), 4, "Quota should apply");
        NS_TEST_ASSERT_MSG_EQ(Early(q), 5, "All-short flood should see full PIE probability");
        RunFor(15);
        NS_TEST_ASSERT_MSG_EQ_TOL(q->GetShortRatio(), 0.75 + 0.25 * 8 / 9, 1e-12, "EWMA");
    }

    void Compensation()
    {
        auto none = ModeDrops("none");
        auto fixed = ModeDrops("static");
        auto adaptive = ModeDrops("adaptive");
        NS_TEST_ASSERT_MSG_GT(none, 0, "No baseline early drops");
        NS_TEST_ASSERT_MSG_GT(fixed, none, "Static compensation did not raise drop rate");
        NS_TEST_ASSERT_MSG_GT(adaptive, none, "Adaptive compensation did not raise drop rate");
    }

    void Equivalence()
    {
        auto pie = CreateObject<PieQueueDisc>();
        auto sfa = CreateObject<SfaPieQueueDisc>();
        sfa->SetAttribute("KThreshold", UintegerValue(0));
        pie->AssignStreams(1);
        sfa->AssignStreams(1);
        pie->Initialize();
        sfa->Initialize();
        for (uint32_t i = 0; i < 600; ++i)
        {
            Simulator::Schedule(MilliSeconds(10 * i), [pie, sfa]() {
                pie->Dequeue();
                sfa->Dequeue();
                Send(pie, 1, 3);
                Send(sfa, 1, 3);
            });
        }
        RunFor(6000);
        const auto forced = pie->GetStats().GetNDroppedPackets(pie->FORCED_DROP);
        NS_TEST_ASSERT_MSG_GT(forced, 0, "Schedule must exercise capacity drops");
        NS_TEST_ASSERT_MSG_GT(Early(pie), 0, "Schedule must exercise random drops");
        NS_TEST_ASSERT_MSG_EQ(Early(sfa), Early(pie), "Random drop sequence diverged");
        NS_TEST_ASSERT_MSG_EQ(sfa->GetStats().GetNDroppedPackets(sfa->FORCED_DROP),
                              forced,
                              "Capacity drops diverged");
        NS_TEST_ASSERT_MSG_EQ(sfa->GetCurrentSize(), pie->GetCurrentSize(), "Final queue size");
        NS_TEST_ASSERT_MSG_EQ(sfa->GetShortRatio(), 0.0, "K zero must disable protection");
    }

  private:
    void DoRun() override
    {
        (this->*m_scenario)();
        Simulator::Destroy();
    }

    static Ptr<SfaPieQueueDisc> MakeQueue(const std::string& limit = "5000p")
    {
        auto q = CreateObject<SfaPieQueueDisc>();
        q->SetAttribute("MaxSize", QueueSizeValue(QueueSize(limit)));
        q->SetAttribute("KThreshold", UintegerValue(4));
        q->SetAttribute("MaxBurstAllowance", TimeValue(Seconds(0)));
        q->SetAttribute("Supdate", TimeValue(MilliSeconds(15)));
        q->AssignStreams(1);
        q->Initialize();
        return q;
    }

    static void Send(Ptr<QueueDisc> q, uint32_t flow, uint32_t count)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            q->Enqueue(Create<SfaPieTestItem>(flow));
        }
    }

    static void RunFor(uint32_t ms)
    {
        Simulator::Stop(MilliSeconds(ms));
        Simulator::Run();
    }

    static uint32_t Early(Ptr<QueueDisc> q)
    {
        return q->GetStats().GetNDroppedPackets(SfaPieQueueDisc::UNFORCED_DROP);
    }

    static uint32_t ModeDrops(const std::string& mode)
    {
        auto q = MakeQueue();
        q->SetAttribute("CompensationMode", StringValue(mode));
        Send(q, 1, 8); // Four short packets and four elephant packets.
        RunFor(16);
        q->m_dropProb = 0.25;
        Send(q, 1, 4000);
        const auto drops = Early(q);
        q->Dispose();
        return drops;
    }

    void Classified(Ptr<const QueueDiscItem> item, bool isShort, uint16_t count)
    {
        ++m_traceCount;
        NS_TEST_ASSERT_MSG_EQ(item->GetSize(), 1000, "Unexpected traced packet");
        NS_TEST_ASSERT_MSG_EQ(count, m_traceCount, "Wrong sketch estimate");
        NS_TEST_ASSERT_MSG_EQ(isShort, (count <= 4), "Wrong threshold decision");
    }

    Scenario m_scenario;
    uint16_t m_traceCount{0};
};

static class SfaPieQueueDiscTestSuite : public TestSuite
{
  public:
    SfaPieQueueDiscTestSuite()
        : TestSuite("sfa-pie-queue-disc", Type::UNIT)
    {
        using Case = SfaPieQueueDiscTestCase;
        AddTestCase(new Case("Physical capacity", &Case::Capacity), TestCase::Duration::QUICK);
        AddTestCase(new Case("Threshold boundary", &Case::Boundary), TestCase::Duration::QUICK);
        AddTestCase(new Case("Sketch saturation", &Case::Saturation), TestCase::Duration::QUICK);
        AddTestCase(new Case("Periodic aging", &Case::Aging), TestCase::Duration::QUICK);
        AddTestCase(new Case("Quota boundaries", &Case::Quota), TestCase::Duration::QUICK);
        AddTestCase(new Case("Compensation modes", &Case::Compensation), TestCase::Duration::QUICK);
        AddTestCase(new Case("Zero K PIE equivalence", &Case::Equivalence), TestCase::Duration::QUICK);
    }
} g_sfaPieQueueDiscTestSuite;
