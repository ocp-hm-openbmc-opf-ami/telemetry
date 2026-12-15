#pragma once

#include <systemd/sd-bus.h>

#include <atomic>
#include <future>
#include <string>
#include <thread>
#include <vector>

// Fake xyz.openbmc_project.ObjectMapper answering GetSubTree. It runs on its
// own thread with the raw sd-bus API so that blocking synchronous calls made
// from the test thread can be served.
class ObjectMapperService
{
  public:
    struct Entry
    {
        std::string path;
        std::vector<std::string> services;
    };

    explicit ObjectMapperService(std::vector<Entry> treeIn) :
        tree(std::move(treeIn))
    {
        std::promise<bool> ready;
        auto readyFuture = ready.get_future();
        worker = std::thread([this, &ready] { run(ready); });
        started = readyFuture.get();
    }

    ObjectMapperService(const ObjectMapperService&) = delete;
    ObjectMapperService& operator=(const ObjectMapperService&) = delete;

    ~ObjectMapperService()
    {
        stop = true;
        if (worker.joinable())
        {
            worker.join();
        }
    }

    bool isStarted() const
    {
        return started;
    }

  private:
    static int getSubTreeHandler(sd_bus_message* msg, void* userdata,
                                 sd_bus_error*)
    {
        const auto* entries = static_cast<const std::vector<Entry>*>(userdata);

        sd_bus_message* reply = nullptr;
        int r = sd_bus_message_new_method_return(msg, &reply);
        if (r < 0)
        {
            return r;
        }

        sd_bus_message_open_container(reply, 'a', "{sa{sas}}");
        for (const auto& entry : *entries)
        {
            sd_bus_message_open_container(reply, 'e', "sa{sas}");
            sd_bus_message_append(reply, "s", entry.path.c_str());
            sd_bus_message_open_container(reply, 'a', "{sas}");
            for (const auto& service : entry.services)
            {
                sd_bus_message_open_container(reply, 'e', "sas");
                sd_bus_message_append(reply, "s", service.c_str());
                sd_bus_message_open_container(reply, 'a', "s");
                sd_bus_message_append(reply, "s",
                                      "xyz.openbmc_project.Sensor.Value");
                sd_bus_message_close_container(reply);
                sd_bus_message_close_container(reply);
            }
            sd_bus_message_close_container(reply);
            sd_bus_message_close_container(reply);
        }
        sd_bus_message_close_container(reply);

        r = sd_bus_send(nullptr, reply, nullptr);
        sd_bus_message_unref(reply);
        return r;
    }

    void run(std::promise<bool>& ready)
    {
        static const sd_bus_vtable vtable[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("GetSubTree", "sias", "a{sa{sas}}", getSubTreeHandler,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END};

        sd_bus* bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
        {
            ready.set_value(false);
            return;
        }

        sd_bus_slot* slot = nullptr;
        if (sd_bus_add_object_vtable(
                bus, &slot, "/xyz/openbmc_project/object_mapper",
                "xyz.openbmc_project.ObjectMapper", vtable, &tree) < 0 ||
            sd_bus_request_name(bus, "xyz.openbmc_project.ObjectMapper", 0) < 0)
        {
            sd_bus_slot_unref(slot);
            sd_bus_flush_close_unref(bus);
            ready.set_value(false);
            return;
        }

        ready.set_value(true);

        while (!stop)
        {
            while (sd_bus_process(bus, nullptr) > 0)
            {}
            sd_bus_wait(bus, 10'000);
        }

        sd_bus_slot_unref(slot);
        sd_bus_flush_close_unref(bus);
    }

    std::vector<Entry> tree;
    std::atomic<bool> stop{false};
    bool started = false;
    std::thread worker;
};
