#ifndef INC_TASKSENDNODEPORTLIST_HPP_
#define INC_TASKSENDNODEPORTLIST_HPP_

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

#include "Task.hpp"
#include "task_traits.hpp"
#include "RegistrationManager.hpp"
#include "Logger.hpp"

#include "cyphal_subscriptions.hpp"
#include "nunavut_assert.h"
#include "uavcan/node/port/List_1_0.h"

template <typename... Adapters>
class TaskSendNodePortList : public TaskWithPublication<Adapters...>
{
public:
    static constexpr std::array<CyphalPortID, 1> publications{
        uavcan_node_port_List_1_0_FIXED_PORT_ID_
    };

    TaskSendNodePortList() = delete;

    // Legacy constructor (remove in Commit 8)
    TaskSendNodePortList(const RegistrationManager *registration_manager,
                         uint32_t interval,
                         uint32_t tick,
                         CyphalTransferID transfer_id,
                         std::tuple<Adapters...> &adapters)
        : TaskWithPublication<Adapters...>(interval, tick, transfer_id, adapters),
          registration_manager_(registration_manager)
    {
    }

    // Compile-time NodePortView constructor
    TaskSendNodePortList(NodePortView ports,
                         uint32_t interval,
                         uint32_t tick,
                         CyphalTransferID transfer_id,
                         std::tuple<Adapters...> &adapters)
        : TaskWithPublication<Adapters...>(interval, tick, transfer_id, adapters),
          registration_manager_(nullptr),
          ports_(ports)
    {
    }

    TaskSendNodePortList(uint32_t interval,
                        uint32_t tick,
                        CyphalTransferID transfer_id,
                        std::tuple<Adapters...> &adapters)
        : TaskWithPublication<Adapters...>(interval, tick, transfer_id, adapters),
        registration_manager_(nullptr)
    {
    }

    void setNodePorts(NodePortView ports) { ports_ = ports; }

    virtual void registerTask(RegistrationManager *manager, std::shared_ptr<Task> task) override;
    virtual void unregisterTask(RegistrationManager *manager, std::shared_ptr<Task> task) override;
    virtual void handleTaskImpl() override;
    virtual void handleMessage(std::shared_ptr<CyphalTransfer> /*transfer*/) override {}

private:
    static void populateFromPortView(uavcan_node_port_List_1_0 &data, NodePortView ports)
    {
        const size_t sub_count = std::min<size_t>(
            ports.subscriptions.size(),
            uavcan_node_port_SubjectIDList_1_0_sparse_list_ARRAY_CAPACITY_);
        data.subscribers.sparse_list.count = sub_count;
        for (size_t i = 0; i < sub_count; ++i)
        {
            data.subscribers.sparse_list.elements[i].value = ports.subscriptions[i];
        }
        uavcan_node_port_SubjectIDList_1_0_select_sparse_list_(&data.subscribers);

        const size_t pub_count = std::min<size_t>(
            ports.publications.size(),
            uavcan_node_port_SubjectIDList_1_0_sparse_list_ARRAY_CAPACITY_);
        data.publishers.sparse_list.count = pub_count;
        for (size_t i = 0; i < pub_count; ++i)
        {
            data.publishers.sparse_list.elements[i].value = ports.publications[i];
        }
        uavcan_node_port_SubjectIDList_1_0_select_sparse_list_(&data.publishers);

        std::memset(data.clients.mask_bitpacked_, 0, sizeof(data.clients.mask_bitpacked_));
        for (CyphalPortID id : ports.clients)
        {
            nunavutSetBit(data.clients.mask_bitpacked_, sizeof(data.clients.mask_bitpacked_), static_cast<size_t>(id), true);
        }

        std::memset(data.servers.mask_bitpacked_, 0, sizeof(data.servers.mask_bitpacked_));
        for (CyphalPortID id : ports.servers)
        {
            nunavutSetBit(data.servers.mask_bitpacked_, sizeof(data.servers.mask_bitpacked_), static_cast<size_t>(id), true);
        }
    }

private:
    const RegistrationManager *registration_manager_;
    NodePortView ports_{};
};

template <typename... Adapters>
void TaskSendNodePortList<Adapters...>::handleTaskImpl()
{
    uavcan_node_port_List_1_0 data{};

    if (registration_manager_ != nullptr)
    {
        size_t subscription_size = registration_manager_->getSubscriptions().size();
        data.subscribers.sparse_list.count = subscription_size;
        for (uint16_t i = 0; i < subscription_size; ++i)
        {
            data.subscribers.sparse_list.elements[i].value = registration_manager_->getSubscriptions()[i];
        }
        uavcan_node_port_SubjectIDList_1_0_select_sparse_list_(&data.subscribers);

        size_t publication_size = registration_manager_->getPublications().size();
        data.publishers.sparse_list.count = publication_size;
        for (uint16_t i = 0; i < publication_size; ++i)
        {
            data.publishers.sparse_list.elements[i].value = registration_manager_->getPublications()[i];
        }
        uavcan_node_port_SubjectIDList_1_0_select_sparse_list_(&data.publishers);

        std::memset(data.clients.mask_bitpacked_, 0, sizeof(data.clients.mask_bitpacked_));
        size_t client_size = registration_manager_->getClients().size();
        for (uint16_t i = 0; i < client_size; ++i)
        {
            nunavutSetBit(data.clients.mask_bitpacked_, sizeof(data.clients.mask_bitpacked_), registration_manager_->getClients()[i], true);
        }

        std::memset(data.servers.mask_bitpacked_, 0, sizeof(data.servers.mask_bitpacked_));
        size_t server_size = registration_manager_->getServers().size();
        for (uint16_t i = 0; i < server_size; ++i)
        {
            nunavutSetBit(data.servers.mask_bitpacked_, sizeof(data.servers.mask_bitpacked_), registration_manager_->getServers()[i], true);
        }
    }
    else
    {
        populateFromPortView(data, ports_);
    }

    log(LOG_LEVEL_DEBUG, "TaskSendNodePortList \r\n");

    constexpr size_t PAYLOAD_SIZE = uavcan_node_port_List_1_0_SERIALIZATION_BUFFER_SIZE_BYTES_;
    uint8_t payload[PAYLOAD_SIZE];

    TaskWithPublication<Adapters...>::publish(
        PAYLOAD_SIZE, payload, &data,
        reinterpret_cast<int8_t (*)(const void *const, uint8_t *const, size_t *const)>(uavcan_node_port_List_1_0_serialize_),
        publications[0]);
}

template <typename... Adapters>
void TaskSendNodePortList<Adapters...>::registerTask(RegistrationManager *manager, std::shared_ptr<Task> task)
{
    manager->publish(publications[0], task);
}

template <typename... Adapters>
void TaskSendNodePortList<Adapters...>::unregisterTask(RegistrationManager *manager, std::shared_ptr<Task> task)
{
    manager->unpublish(publications[0], task);
}

static_assert(containsMessageByPortIdCompileTime<uavcan_node_port_List_1_0_FIXED_PORT_ID_>(),
              "uavcan_node_port_List_1_0_FIXED_PORT_ID_ must be in CYPHAL_MESSAGES");

#endif /* INC_TASKSENDNODEPORTLIST_HPP_ */
