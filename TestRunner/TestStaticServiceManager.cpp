#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest/doctest.h"

#include <array>
#include <memory>
#include <tuple>

#include "StaticServiceManager.hpp"
#include "SubscriptionManager.hpp"
#include "Task.hpp"
#include "TaskSubscribeNodePortList.hpp"
#include "cyphal.hpp"
#include "loopard_adapter.hpp"
#include "uavcan/node/GetInfo_1_0.h"
#include "uavcan/node/Heartbeat_1_0.h"
#include "uavcan/node/port/List_1_0.h"

namespace
{
using LoopCyphal = Cyphal<LoopardAdapter>;

// Pure periodic task (no Cyphal ports)
class TestPureTask : public Task
{
public:
    TestPureTask(uint32_t interval, uint32_t shift) : Task(interval, shift) {}

    void registerTask(RegistrationManager*, std::shared_ptr<Task>) override {}
    void unregisterTask(RegistrationManager*, std::shared_ptr<Task>) override {}

    int run_count = 0;

protected:
    void handleTaskImpl() override { ++run_count; }
};

// Message subscriber task
class TestSubTask : public TaskFromBuffer<CyphalBuffer8>
{
public:
    static constexpr std::array<CyphalPortID, 1> subscriptions{
        uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_
    };

    TestSubTask(uint32_t interval, uint32_t shift) : TaskFromBuffer<CyphalBuffer8>(interval, shift) {}

    void registerTask(RegistrationManager*, std::shared_ptr<Task>) override {}
    void unregisterTask(RegistrationManager*, std::shared_ptr<Task>) override {}

    int run_count = 0;
    int rx_count = 0;
    CyphalPortID last_rx_port = 0;

protected:
    void handleTaskImpl() override
    {
        ++run_count;
        while (!buffer_.is_empty())
        {
            auto t = buffer_.pop();
            ++rx_count;
            last_rx_port = t->metadata.port_id;
        }
    }
};

// Server (Request) & Client (Response) sharing the SAME port ID (GetInfo = 430)
class TestServerTask : public TaskFromBuffer<CyphalBuffer8>
{
public:
    static constexpr std::array<CyphalPortID, 1> servers{
        uavcan_node_GetInfo_1_0_FIXED_PORT_ID_
    };

    TestServerTask(uint32_t interval, uint32_t shift) : TaskFromBuffer<CyphalBuffer8>(interval, shift) {}

    void registerTask(RegistrationManager*, std::shared_ptr<Task>) override {}
    void unregisterTask(RegistrationManager*, std::shared_ptr<Task>) override {}

    int rx_count = 0;

protected:
    void handleTaskImpl() override
    {
        while (!buffer_.is_empty())
        {
            (void)buffer_.pop();
            ++rx_count;
        }
    }
};

class TestClientTask : public TaskFromBuffer<CyphalBuffer8>
{
public:
    static constexpr std::array<CyphalPortID, 1> clients{
        uavcan_node_GetInfo_1_0_FIXED_PORT_ID_
    };

    TestClientTask(uint32_t interval, uint32_t shift) : TaskFromBuffer<CyphalBuffer8>(interval, shift) {}

    void registerTask(RegistrationManager*, std::shared_ptr<Task>) override {}
    void unregisterTask(RegistrationManager*, std::shared_ptr<Task>) override {}

    int rx_count = 0;

protected:
    void handleTaskImpl() override
    {
        while (!buffer_.is_empty())
        {
            (void)buffer_.pop();
            ++rx_count;
        }
    }
};

std::shared_ptr<CyphalTransfer> makeTransfer(CyphalTransferKind kind, CyphalPortID port_id)
{
    auto t = std::make_shared<CyphalTransfer>();
    t->metadata.transfer_kind = kind;
    t->metadata.port_id = port_id;
    t->payload_size = 0;
    t->payload = nullptr;
    return t;
}
} // namespace

TEST_CASE("StaticServiceManager: kNodePorts collects and deduplicates compile-time ports")
{
    LoopardAdapter loop_adapter{};
    std::tuple<LoopCyphal> adapters{LoopCyphal{&loop_adapter}};
    SubscriptionManager sub_mgr;

    using Mgr = StaticServiceManager<
        TestPureTask,
        TestSubTask,
        TestServerTask,
        TestClientTask,
        TaskSubscribeNodePortList<LoopCyphal>>;

    static_assert(Mgr::kNodePorts.subscriptions.size() == 2);
    static_assert(Mgr::kNodePorts.publications.empty());
    static_assert(Mgr::kNodePorts.servers.size() == 1);
    static_assert(Mgr::kNodePorts.clients.size() == 1);

    CHECK(containsPort(Mgr::kNodePorts.subscriptions, uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_));
    CHECK(containsPort(Mgr::kNodePorts.subscriptions, uavcan_node_port_List_1_0_FIXED_PORT_ID_));
    CHECK(Mgr::kNodePorts.servers[0] == uavcan_node_GetInfo_1_0_FIXED_PORT_ID_);
    CHECK(Mgr::kNodePorts.clients[0] == uavcan_node_GetInfo_1_0_FIXED_PORT_ID_);

    Mgr sm{
        emplace_task<TestPureTask>(100u, 10u),
        emplace_task<TestSubTask>(100u, 20u),
        emplace_task<TestServerTask>(100u, 0u),
        emplace_task<TestClientTask>(100u, 0u),
        emplace_task<TaskSubscribeNodePortList<LoopCyphal>>(&sub_mgr, 100u, 0u, adapters)
    };

    sub_mgr.subscribeAll(sm, adapters);
    CHECK(sub_mgr.getSubscriptions().size() == 4);
}

TEST_CASE("StaticServiceManager: initializeServices sets last_tick_ = now + shift")
{
    StaticServiceManager sm{
        emplace_task<TestPureTask>(100u, 10u),
        emplace_task<TestSubTask>(200u, 25u)
    };

    sm.initializeServices(1000u);

    CHECK(sm.getTask<TestPureTask>().getLastTick() == 1010u);
    CHECK(sm.getTask<TestSubTask>().getLastTick() == 1025u);
}

TEST_CASE("StaticServiceManager: handleServices steps tasks once according to interval")
{
    const uint32_t now = HAL_GetTick();

    StaticServiceManager sm{
        emplace_task<TestPureTask>(0u, 0u),
        emplace_task<TestSubTask>(100000u, 0u)
    };

    sm.initializeServices(now);
    sm.handleServices();

    CHECK(sm.getTask<TestPureTask>().run_count == 1);
    CHECK(sm.getTask<TestSubTask>().run_count == 0);
}

TEST_CASE("StaticServiceManager: handleMessage routes by both transfer_kind and port_id")
{
    StaticServiceManager sm{
        emplace_task<TestPureTask>(0u, 0u),
        emplace_task<TestSubTask>(0u, 0u),
        emplace_task<TestServerTask>(0u, 0u),
        emplace_task<TestClientTask>(0u, 0u)
    };

    sm.initializeServices(HAL_GetTick());

    // 1. Message -> only TestSubTask receives it
    sm.handleMessage(makeTransfer(CyphalTransferKindMessage, uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_));

    // 2. Request on GetInfo -> only TestServerTask receives it (NOT TestClientTask)
    sm.handleMessage(makeTransfer(CyphalTransferKindRequest, uavcan_node_GetInfo_1_0_FIXED_PORT_ID_));

    // 3. Response on GetInfo -> only TestClientTask receives it (NOT TestServerTask)
    sm.handleMessage(makeTransfer(CyphalTransferKindResponse, uavcan_node_GetInfo_1_0_FIXED_PORT_ID_));

    // 4. Unrelated port & mismatched transfer kind -> ignored by all
    sm.handleMessage(makeTransfer(CyphalTransferKindMessage, static_cast<CyphalPortID>(9999)));
    sm.handleMessage(makeTransfer(CyphalTransferKindRequest, uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_));

    // Drain buffers via handleServices()
    sm.handleServices();

    CHECK(sm.getTask<TestPureTask>().run_count == 1);
    CHECK(sm.getTask<TestSubTask>().rx_count == 1);
    CHECK(sm.getTask<TestSubTask>().last_rx_port == uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_);
    CHECK(sm.getTask<TestServerTask>().rx_count == 1);
    CHECK(sm.getTask<TestClientTask>().rx_count == 1);
}