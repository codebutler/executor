/* The clipboard of the front end `wayland-windows`, with a small compositor
 * that can be told what to do with the program's copies. */

#include <clipboard.h>

#include <gtest/gtest.h>
#include <wayland-client.h>
#include <wayland-server.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace
{
const char kind[] = "text/plain;charset=utf-8";

/* What it does with a copy of the program's. */
enum class Takes
{
    andTells,
    andSaysNothing, /* as to a program in a sandbox */
    notAndCancels,
    notAndSaysNothing
};

/* The compositor and the program's end of the connection, on one thread. */
class Desk
{
public:
    Takes takes = Takes::andTells;
    int copies = 0; /* that the program asked for */
    std::unique_ptr<Clipboard> clipboard;

    Desk()
    {
        int ends[2];
        if(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) < 0)
            abort();
        server = wl_display_create();
        wl_global_create(server, &wl_data_device_manager_interface, 1, this, bindManager);
        wl_global_create(server, &wl_seat_interface, 1, this, bindSeat);
        client = wl_client_create(server, ends[0]);
        display = wl_display_connect_to_fd(ends[1]);

        static const wl_registry_listener listener = {
            [](void *data, wl_registry *registry, uint32_t number, const char *name, uint32_t) {
                Desk& desk = *static_cast<Desk *>(data);
                if(name == std::string(wl_seat_interface.name))
                    desk.seat = static_cast<wl_seat *>(
                        wl_registry_bind(registry, number, &wl_seat_interface, 1));
                else if(name == std::string(wl_data_device_manager_interface.name))
                    desk.manager = static_cast<wl_data_device_manager *>(
                        wl_registry_bind(registry, number, &wl_data_device_manager_interface, 1));
            },
            [](void *, wl_registry *, uint32_t) {}
        };
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &listener, this);
        turns();
        clipboard = std::make_unique<Clipboard>(display, manager, seat,
                                                [this](auto task) { post(std::move(task)); });
        clipboard->focused = true;
        turns();
        thread = std::thread([this] {
            while(!ending)
            {
                turn();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }

    ~Desk()
    {
        ending = true;
        thread.join();
        clipboard.reset();
        wl_data_device_manager_destroy(manager);
        wl_seat_destroy(seat);
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        wl_display_destroy_clients(server);
        wl_display_destroy(server);
    }

    /* Runs it on the connection's thread, and lets everything that follows
     * from it happen. */
    void there(std::function<void()> task)
    {
        std::mutex m;
        std::condition_variable done;
        bool is = false;
        post([&] {
            task();
            turns();
            std::lock_guard lk(m);
            is = true;
            done.notify_one();
        });
        std::unique_lock lk(m);
        done.wait(lk, [&] { return is; });
    }

    /* Another program copies, and the program is told of it. */
    void otherCopies(std::string text)
    {
        there([this, text] {
            selected = text;
            tell(nullptr);
        });
    }

    /* Whether the program is given something new. */
    bool pastes()
    {
        const bool news = clipboard->news();
        there([] {});
        return news;
    }

    void copy(std::string text)
    {
        clipboard->copy(std::move(text));
        there([] {});
    }

private:
    wl_display *server;
    wl_client *client;
    wl_resource *device = nullptr;
    std::string selected; /* what others copied */
    std::vector<std::string> kinds; /* of the program's last source */

    wl_display *display;
    wl_registry *registry;
    wl_seat *seat = nullptr;
    wl_data_device_manager *manager = nullptr;

    std::mutex tasksMutex;
    std::deque<std::function<void()>> tasks;
    std::atomic<bool> ending = false;
    std::thread thread;

    static Desk& of(wl_resource *resource)
    {
        return *static_cast<Desk *>(wl_resource_get_user_data(resource));
    }

    void post(std::function<void()> task)
    {
        std::lock_guard lk(tasksMutex);
        tasks.push_back(std::move(task));
    }

    void turn()
    {
        std::deque<std::function<void()>> now;
        {
            std::lock_guard lk(tasksMutex);
            now.swap(tasks);
        }
        for(auto& task : now)
            task();
        wl_display_flush(display);
        wl_event_loop_dispatch(wl_display_get_event_loop(server), 0);
        wl_display_flush_clients(server);
        while(wl_display_prepare_read(display) != 0)
            wl_display_dispatch_pending(display);
        pollfd p = { wl_display_get_fd(display), POLLIN, 0 };
        if(poll(&p, 1, 0) > 0)
            wl_display_read_events(display);
        else
            wl_display_cancel_read(display);
        wl_display_dispatch_pending(display);
    }

    void turns()
    {
        for(int i = 0; i < 5; i++)
            turn();
    }

    /* Tells of what others copied, or of the program's own. */
    void tell(const std::vector<std::string> *own)
    {
        static const struct wl_data_offer_interface requests = {
            [](wl_client *, wl_resource *, uint32_t, const char *) {},
            [](wl_client *, wl_resource *offer, const char *, int32_t file) {
                const std::string& text = of(offer).selected;
                EXPECT_EQ(write(file, text.data(), text.size()), (ssize_t)text.size());
                close(file);
            },
            [](wl_client *, wl_resource *offer) { wl_resource_destroy(offer); },
            nullptr, nullptr
        };
        wl_resource *offer = wl_resource_create(client, &wl_data_offer_interface, 1, 0);
        wl_resource_set_implementation(offer, &requests, this, nullptr);
        wl_data_device_send_data_offer(device, offer);
        if(own)
            for(const auto& each : *own)
                wl_data_offer_send_offer(offer, each.c_str());
        else
            wl_data_offer_send_offer(offer, kind);
        wl_data_device_send_selection(device, offer);
    }

    static void bindManager(wl_client *client, void *data, uint32_t version, uint32_t id)
    {
        static const struct wl_data_device_manager_interface requests = {
            [](wl_client *client, wl_resource *manager, uint32_t id) {
                static const struct wl_data_source_interface requests = {
                    [](wl_client *, wl_resource *source, const char *kind) {
                        of(source).kinds.push_back(kind);
                    },
                    [](wl_client *, wl_resource *source) { wl_resource_destroy(source); },
                    nullptr
                };
                wl_resource *source = wl_resource_create(client, &wl_data_source_interface, 1, id);
                wl_resource_set_implementation(source, &requests, &of(manager), nullptr);
                of(manager).kinds.clear();
            },
            [](wl_client *client, wl_resource *manager, uint32_t id, wl_resource *) {
                static const struct wl_data_device_interface requests = {
                    nullptr,
                    [](wl_client *, wl_resource *device, wl_resource *source, uint32_t) {
                        Desk& desk = of(device);
                        desk.copies++;
                        if(desk.takes == Takes::notAndCancels)
                            wl_data_source_send_cancelled(source);
                        else if(desk.takes == Takes::andTells)
                            desk.tell(&desk.kinds);
                    },
                    nullptr
                };
                Desk& desk = of(manager);
                desk.device = wl_resource_create(client, &wl_data_device_interface, 1, id);
                wl_resource_set_implementation(desk.device, &requests, &desk, nullptr);
            },
        };
        wl_resource *resource
            = wl_resource_create(client, &wl_data_device_manager_interface, version, id);
        wl_resource_set_implementation(resource, &requests, data, nullptr);
    }

    static void bindSeat(wl_client *client, void *data, uint32_t version, uint32_t id)
    {
        wl_resource *resource = wl_resource_create(client, &wl_seat_interface, version, id);
        wl_resource_set_implementation(resource, nullptr, data, nullptr);
    }
};

using Text = std::optional<std::string>;
}

TEST(Clipboard, what_another_program_copies_again_is_news)
{
    for(Takes takes : { Takes::andTells, Takes::andSaysNothing })
    {
        Desk desk;
        desk.takes = takes;
        desk.otherCopies("theirs");
        EXPECT_TRUE(desk.pastes());
        EXPECT_FALSE(desk.pastes());
        desk.copy("mine");
        desk.otherCopies("theirs");
        EXPECT_TRUE(desk.pastes());
        EXPECT_EQ(desk.clipboard->text(), Text("theirs"));
        /* The program's older copy does not take its place. */
        EXPECT_EQ(desk.copies, 1);
    }
}

TEST(Clipboard, a_copy_that_was_cancelled_is_made_again)
{
    Desk desk;
    desk.otherCopies("theirs");
    EXPECT_TRUE(desk.pastes());
    desk.takes = Takes::notAndCancels;
    desk.copy("mine");
    desk.takes = Takes::andTells;
    desk.otherCopies("theirs");
    EXPECT_FALSE(desk.pastes());
    EXPECT_EQ(desk.clipboard->text(), Text());
    EXPECT_EQ(desk.copies, 2);
}

TEST(Clipboard, a_copy_made_as_the_keyboard_leaves_is_made_again)
{
    Desk desk;
    desk.otherCopies("theirs");
    EXPECT_TRUE(desk.pastes());
    desk.takes = Takes::notAndSaysNothing;
    desk.there([&] { desk.clipboard->focused = false; });
    desk.copy("mine");
    desk.takes = Takes::andTells;
    desk.there([&] { desk.clipboard->focused = true; });
    desk.otherCopies("theirs");
    EXPECT_FALSE(desk.pastes());
    EXPECT_EQ(desk.copies, 2);
}
