#include "test_helpers.h"

using namespace prismaui;
using namespace prismaui::test_support;

namespace {

struct LayerThumbModel {
    std::string name;
    int version = 0;
    bool thumb_ready = false;
};

struct LayerSavedEvent {
    std::string path;
    size_t bytes = 0;
};

struct LayerErrorEvent {
    std::string reason;
};


} // namespace

TEST_CASE("FrameArena bump allocation and reset", "[core][arena]") {
    FrameArena arena(256);
    int* a = arena.create<int>(42);
    double* b = arena.create<double>(3.14);
    CHECK(*a == 42);
    CHECK_NEAR(*b, 3.14, 1e-6);
    CHECK(arena.bytes_used() >= sizeof(int) + sizeof(double));
    arena.reset();
    CHECK(arena.bytes_used() == 0);
}

TEST_CASE("Status codes and scoped log callback", "[core][status]") {
    Status ok = Status::Ok();
    CHECK(ok.ok());
    CHECK(static_cast<bool>(ok));
    CHECK(ok.code == StatusCode::Ok);

    Status lost = Status::error(StatusCode::DeviceLost, "D3D11 device reset");
    CHECK(!lost.ok());
    CHECK(lost.code == StatusCode::DeviceLost);
    CHECK(lost.message == "D3D11 device reset");

    // Per-instance log callback (zero globals) + opt-in WinTab defaults to false
    WindowOptions opts{};
    CHECK(opts.enable_wintab == false);
    int log_hits = 0;
    LogLevel last_lvl = LogLevel::Debug;
    std::string last_msg;
    opts.log_callback = [&](LogLevel lvl, std::string_view msg) {
        ++log_hits;
        last_lvl = lvl;
        last_msg = std::string(msg);
    };
    opts.log_callback(LogLevel::Warning, "Degrading to Software");
    CHECK(log_hits == 1);
    CHECK(last_lvl == LogLevel::Warning);
    CHECK(last_msg == "Degrading to Software");

    // SoftwareBackend::present returns Status::Ok()
    SoftwareBackend backend;
    backend.resize(32, 32);
    CHECK(backend.present(false).ok());
}

TEST_CASE("FrameArena destructors, StateStore, EntityStore, FocusHandle and capture/bubble", "[core][state][focus]") {
    SoftwareBackend backend;
    backend.resize(200, 160);
    HeadlessWindow win(backend);

    // 1) FrameArena non-trivial LIFO destructors + STL ArenaAllocator
    {
        FrameArena arena(512);
        std::vector<int> order;
        struct Probe {
            std::vector<int>* log;
            int id;
            std::string heap_payload;
            Probe(std::vector<int>* l, int i) : log(l), id(i), heap_payload(64, 'x') {}
            ~Probe() { log->push_back(id); }
        };
        arena.create<Probe>(&order, 1);
        arena.create<Probe>(&order, 2);
        arena.create<Probe>(&order, 3);
        CHECK(arena.pending_destructor_count() == 3);

        std::vector<int, ArenaAllocator<int>> a_vec{ArenaAllocator<int>(arena)};
        for (int i = 0; i < 32; ++i) a_vec.push_back(i * 2);
        CHECK(a_vec[15] == 30);

        arena.reset();
        CHECK(arena.pending_destructor_count() == 0);
        REQUIRE(order.size() == 3);
        REQUIRE(order[0] == 3);
        REQUIRE(order[1] == 2);
        CHECK(order[2] == 1);
    }

    // 2) Zero-heap arena-allocated Element tree (Div + TextElement inside FrameArena)
    {
        win.frame_arena().reset();
        {
            ElementPtr root = div().w(200).h(160).bg(rgb(0x181818))
                .child_in(win.frame_arena(), div().w(100).h(50).bg(rgb(0x2288FF)))
                .child_in(win.frame_arena(), "Arena Label")
                .into_any_in(win.frame_arena());
            CHECK(win.frame_arena().bytes_used() >= sizeof(Div) * 2);

            LayoutTree layout;
            LayoutContext lcx{layout};
            auto rid = root->request_layout(kInvalidLayoutNode, lcx);
            layout.compute(rid, {200, 160});
            HitboxRegistry hb;
            PrepaintContext pcx{layout, hb, {}, 0, 0, false, {0, 0, 200, 160}};
            root->prepaint(layout.bounds(rid), win, pcx);
            Scene sc;
            sc.clear({0, 0, 200, 160});
            PaintContext paint_cx{layout, backend.gpu(), 1.0f, {}, 0.016f, nullptr, nullptr, {}, &hb};
            root->paint(layout.bounds(rid), sc, paint_cx);
            backend.invalidate_all();
            backend.render(sc, rgb(0x181818), 1.0f);
            CHECK(backend.pixel_bgra(20, 20) == 0xFF2288FFu);
        }
        win.frame_arena().reset();
    }

    // 3) StateStore: retained use_state<T> across frames + automatic GC on unmount + persisted state
    {
        win.state_store().clear();
        win.state_store().begin_frame();
        int& counter = win.use_state<int>("my-counter", 10);
        int& saved   = win.use_persisted_state<int>("my-saved", 500);
        REQUIRE(counter == 10);
        CHECK(saved == 500);
        counter = 42;
        saved = 777;
        win.state_store().end_frame();

        // Frame 2: counter still mounted -> retains 42
        win.state_store().begin_frame();
        CHECK(win.use_state<int>("my-counter", 10) == 42);
        win.state_store().end_frame();

        // Frame 3: neither visited -> ephemeral counter swept by GC, persisted state survives!
        win.state_store().begin_frame();
        win.state_store().end_frame();
        CHECK(win.state_store().size() == 1);

        // Frame 4: remounting counter re-initializes to 10; persisted state is still 777
        win.state_store().begin_frame();
        CHECK(win.use_state<int>("my-counter", 10) == 10);
        CHECK(win.use_persisted_state<int>("my-saved", 500) == 777);
        win.state_store().end_frame();
    }

    // 4) EntityStore: Entity<T>, observe, update_entity, unobserve, destroy_entity
    {
        struct DocModel {
            int zoom_pct = 100;
            std::string name = "Untitled";
        };
        Entity<DocModel> doc = win.create_entity<DocModel>();
        CHECK(doc.valid());
        REQUIRE(win.read_entity(doc) != nullptr);
        CHECK(win.read_entity(doc)->zoom_pct == 100);

        int obs_calls = 0;
        int last_zoom = 0;
        Subscription sub = win.observe<DocModel>(doc, [&](const DocModel& m, Window&) {
            ++obs_calls;
            last_zoom = m.zoom_pct;
        });
        CHECK(sub.valid());

        CHECK(win.update_entity<DocModel>(doc, [](DocModel& m) {
            m.zoom_pct = 250;
            m.name = "MixBus";
        }));
        REQUIRE(obs_calls == 1);
        CHECK(last_zoom == 250);
        CHECK(win.read_entity(doc)->name == "MixBus");

        sub.cancel();
        CHECK(!sub.valid());
        win.update_entity<DocModel>(doc, [](DocModel& m) { m.zoom_pct = 300; });
        CHECK(obs_calls == 1); // observer detached cleanly

        CHECK(win.destroy_entity(doc));
        CHECK(win.read_entity(doc) == nullptr);
    }

    // 5) FocusHandle + hierarchical key_context_chain + Capture/Bubble ancestor chain
    {
        FocusHandle fh_a = win.create_focus_handle();
        FocusHandle fh_b = win.create_focus_handle();
        REQUIRE(fh_a.valid());
        REQUIRE(fh_b.valid());
        CHECK(fh_a != fh_b);
        fh_b.focus(win);
        REQUIRE(fh_b.is_focused(win));
        CHECK(!fh_a.is_focused(win));

        std::vector<std::string> phases;
        auto root = div().id("workspace").w(200).h(160).key_context("Workspace")
            .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("workspace:capture"); })
            .on_key([&](KeyEvent&, Window&) { phases.push_back("workspace:bubble"); })
            .child(
                div().id("editor").w(180).h(120).key_context("Editor")
                    .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("editor:capture"); })
                    .on_key([&](KeyEvent&, Window&) { phases.push_back("editor:bubble"); })
                    .child(
                        div().track_focus(fh_b).w(100).h(40).key_context("Input")
                            .on_key_capture([&](KeyEvent&, Window&) { phases.push_back("input:capture"); })
                            .on_key([&](KeyEvent&, Window&) { phases.push_back("input:bubble"); })
                    )
            );

        LayoutTree layout;
        LayoutContext lcx{layout};
        auto rid = root.request_layout(kInvalidLayoutNode, lcx);
        layout.compute(rid, {200, 160});
        HitboxRegistry hb;
        PrepaintContext pcx{layout, hb, {}, 0, win.focused_id(), true, {0, 0, 200, 160}};
        root.prepaint(layout.bounds(rid), win, pcx);

        const Hitbox* target = hb.find_by_id(fh_b.id);
        CHECK(target != nullptr);
        CHECK(target->key_context_chain.size() == 3);
        CHECK(target->key_context_chain[0] == "Workspace");
        CHECK(target->key_context_chain[1] == "Editor");
        CHECK(target->key_context_chain[2] == "Input");

        // Verify hierarchical ActionRegistry resolution: Input overrides Editor, Workspace still reachable!
        ActionRegistry reg;
        std::string action_hit;
        reg.on_action("ws.save", [&](Window&) { action_hit = "ws.save"; });
        reg.on_action("ed.undo", [&](Window&) { action_hit = "ed.undo"; });
        reg.on_action("in.undo", [&](Window&) { action_hit = "in.undo"; });
        reg.bind_key({"ctrl-s", "ws.save", "Workspace"});
        reg.bind_key({"ctrl-z", "ed.undo", "Editor"});
        reg.bind_key({"ctrl-z", "in.undo", "Input"});

        Modifiers ctrl_m{}; ctrl_m.ctrl = true;
        CHECK(reg.handle_key_chain(KeyEvent{'Z', true, ctrl_m, false}, win, target->key_context_chain));
        CHECK(action_hit == "in.undo");
        CHECK(reg.handle_key_chain(KeyEvent{'S', true, ctrl_m, false}, win, target->key_context_chain));
        CHECK(action_hit == "ws.save");

        // Verify Capture -> Bubble ancestor dispatch order
        std::vector<const Hitbox*> chain;
        hb.ancestor_chain(fh_b.id, chain);
        CHECK(chain.size() == 3);
        KeyEvent kev{'X', true, {}, false, EventPhase::Capture};
        for (const Hitbox* h : chain) {
            if (h->on_key_capture) h->on_key_capture(kev, win);
        }
        kev.phase = EventPhase::Bubble;
        for (int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
            if (chain[static_cast<size_t>(i)]->on_key) chain[static_cast<size_t>(i)]->on_key(kev, win);
        }
        CHECK(phases.size() == 6);
        REQUIRE(phases[0] == "workspace:capture");
        REQUIRE(phases[1] == "editor:capture");
        CHECK(phases[2] == "input:capture");
        REQUIRE(phases[3] == "input:bubble");
        REQUIRE(phases[4] == "editor:bubble");
        CHECK(phases[5] == "workspace:bubble");
    }
}


#ifdef _WIN32
TEST_CASE("UiSurface post_to_ui from worker thread on Win32", "[core][win32][async]") {
    HWND host = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 120, 80, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(host != nullptr);
    UiSurface surface;
    WindowOptions opts{};
    opts.width = 120;
    opts.height = 80;
    opts.backend = PreferredBackend::Software;
    bool attached = surface.attach_to_parent(host, opts, [](Window&) {
        return div().size_full().bg(rgb(0x141414)).into_any();
    });
    REQUIRE(attached);
    CHECK(surface.window() != nullptr);

    int counter = 0;
    std::thread worker([&]() {
        surface.window()->post_to_ui([&]() { counter += 42; });
    });
    worker.join();
    surface.drain_tasks();
    CHECK(counter == 42);
    DestroyWindow(host);
}
#endif
TEST_CASE("Async executors, RAII Task cancellation, WeakEntity, Subscription and EventEmitter", "[core][async][state]") {
    SoftwareBackend backend;
    backend.resize(240, 160);

    // 1) WeakEntity<T>, RAII Subscription auto-unsubscribe, safe outliving, and typed EventEmitter<E>
    {
        Subscription outliving_sub;
        {
            HeadlessWindow win(backend.gpu());
            auto ent = win.create_entity<LayerThumbModel>(LayerThumbModel{"Base", 1, false});
            WeakEntity<LayerThumbModel> weak = win.downgrade_entity(ent);
            REQUIRE(!weak.expired());
            REQUIRE(weak.upgrade().has_value());
            CHECK(*weak.upgrade() == ent);

            int obs_count = 0;
            {
                Subscription scoped_sub = win.observe<LayerThumbModel>(ent, [&](const LayerThumbModel&, Window&) {
                    ++obs_count;
                });
                CHECK(scoped_sub.valid());
                CHECK(win.update_entity(ent, [](LayerThumbModel& m) { m.version = 2; }));
                CHECK(obs_count == 1);
            }
            // `scoped_sub` dropped -> observer automatically unsubscribed!
            CHECK(win.update_entity(ent, [](LayerThumbModel& m) { m.version = 3; }));
            CHECK(obs_count == 1);

            // Typed EventEmitter: distinct event types route independently
            int saved_hits = 0;
            size_t saved_bytes = 0;
            int err_hits = 0;
            Subscription saved_sub = win.subscribe_event<LayerThumbModel, LayerSavedEvent>(
                ent, [&](const LayerThumbModel& m, const LayerSavedEvent& ev, Window&) {
                    CHECK(m.name == "Base");
                    ++saved_hits;
                    saved_bytes = ev.bytes;
                });
            Subscription err_sub = win.subscribe_event<LayerThumbModel, LayerErrorEvent>(
                ent, [&](const LayerThumbModel&, const LayerErrorEvent&, Window&) {
                    ++err_hits;
                });

            CHECK(win.emit_event(ent, LayerSavedEvent{"/tmp/base.png", 4096}));
            REQUIRE(saved_hits == 1);
            REQUIRE(saved_bytes == 4096);
            CHECK(err_hits == 0);
            CHECK(win.emit_event(ent, LayerErrorEvent{"disk full"}));
            REQUIRE(err_hits == 1);
            CHECK(saved_hits == 1);

            // Store a subscription that intentionally outlives `win` to verify zero UAF on teardown
            outliving_sub = win.observe<LayerThumbModel>(ent, [](const LayerThumbModel&, Window&) {});
            CHECK(outliving_sub.valid());

            // Destroying the entity expires `WeakEntity` immediately
            CHECK(win.destroy_entity(ent));
            REQUIRE(weak.expired());
            CHECK(!weak.upgrade().has_value());
        }
        // `win` is now destroyed; `outliving_sub` must be expired and cancel cleanly with zero UAF
        CHECK(!outliving_sub.valid());
        outliving_sub.cancel();
    }

    // 2) BackgroundExecutor priority scheduling, cooperative CancelToken, RAII Task drop, detach & FallibleTask
    {
        BackgroundExecutor pool(1); // 1 worker makes priority ordering 100% deterministic
        CHECK(pool.active_worker_count() == 0); // Lazy spawn: 0 threads until first spawn

        std::atomic<bool> gate_release{false};
        std::atomic<bool> gate_entered{false};
        std::vector<int> order;
        std::mutex order_mtx;

        // Hold the single worker on a gate while enqueueing Low, Normal, and High jobs
        Task<void> blocker = pool.spawn([&]() {
            gate_entered.store(true, std::memory_order_release);
            while (!gate_release.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }, TaskPriority::High);

        while (!gate_entered.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(pool.active_worker_count() == 1);

        Task<void> t_low = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(1);
        }, TaskPriority::Low);
        Task<void> t_norm = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(2);
        }, TaskPriority::Normal);
        Task<void> t_high = pool.spawn([&]() {
            std::lock_guard<std::mutex> lk(order_mtx);
            order.push_back(3);
        }, TaskPriority::High);

        gate_release.store(true, std::memory_order_release);
        CHECK(blocker.wait());
        CHECK(t_high.wait());
        CHECK(t_norm.wait());
        CHECK(t_low.wait());
        REQUIRE(order.size() == 3);
        REQUIRE(order[0] == 3);
        REQUIRE(order[1] == 2);
        CHECK(order[2] == 1);

        // Cooperative cancellation when RAII `Task` is dropped
        std::atomic<bool> saw_cancel{false};
        std::atomic<bool> started{false};
        {
            Task<int> cancellable = pool.spawn([&](CancelToken tok) -> int {
                started.store(true, std::memory_order_release);
                for (int i = 0; i < 200; ++i) {
                    if (tok.is_cancelled()) {
                        saw_cancel.store(true, std::memory_order_release);
                        return -1;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                return 42;
            });
            while (!started.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            // Dropping `cancellable` here triggers `tok.cancel()` automatically
        }
        for (int i = 0; i < 100 && !saw_cancel.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(saw_cancel.load(std::memory_order_acquire));

        // Detached task runs to completion even after handle is released
        std::atomic<int> detached_done{0};
        pool.spawn([&]() {
            detached_done.store(77, std::memory_order_release);
        }).detach();
        for (int i = 0; i < 100 && detached_done.load(std::memory_order_acquire) == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(detached_done.load(std::memory_order_acquire) == 77);

        // FallibleTask<int> (`Task<StatusOr<int>>`) success and error propagation
        FallibleTask<int> ok_task = pool.spawn([]() -> StatusOr<int> { return 123; });
        auto ok_res = ok_task.wait();
        REQUIRE(ok_res.has_value());
        REQUIRE(ok_res->ok());
        CHECK(ok_res->value() == 123);

        FallibleTask<int> err_task = pool.spawn([]() -> StatusOr<int> {
            return Status::error(StatusCode::InvalidArgument, "bad brush preset");
        });
        auto err_res = err_task.wait();
        REQUIRE(err_res.has_value());
        REQUIRE(!err_res->ok());
        CHECK(err_res->status().code == StatusCode::InvalidArgument);

        // Timed background task (`spawn_after`)
        Task<int> delayed = pool.spawn_after(std::chrono::milliseconds(10), []() { return 99; });
        auto delayed_res = delayed.wait_for(std::chrono::milliseconds(500));
        REQUIRE(delayed_res.has_value());
        CHECK(*delayed_res == 99);
    }

    // 3) DedicatedExecutor strict FIFO serialized execution on a single thread
    {
        DedicatedExecutor io_worker;
        std::vector<int> seq;
        std::vector<Task<void>> tasks;
        for (int i = 0; i < 8; ++i) {
            tasks.push_back(io_worker.spawn([&, i]() {
                seq.push_back(i);
            }));
        }
        for (auto& t : tasks) CHECK(t.wait());
        CHECK(seq.size() == 8);
        for (int i = 0; i < 8; ++i) CHECK(seq[static_cast<size_t>(i)] == i);
    }

    // 4) Background -> UI continuation (`then_on_window`), `AsyncWindowContext`, and safe window close
    {
        auto shared_pool = std::make_shared<BackgroundExecutor>(2);
        AsyncWindowContext dangling_ctx;
        std::atomic<int> ui_continuation_runs{0};

        {
            HeadlessWindow win(backend.gpu());
            win.set_background_executor(shared_pool);
            dangling_ctx = win.async_context();
            CHECK(dangling_ctx.is_alive());

            auto layer_ent = win.create_entity<LayerThumbModel>(LayerThumbModel{"Sketch", 1, false});
            WeakEntity<LayerThumbModel> weak_layer = win.downgrade_entity(layer_ent);

            int saved_events = 0;
            Subscription ev_sub = win.subscribe_event<LayerThumbModel, LayerSavedEvent>(
                layer_ent, [&](const LayerThumbModel&, const LayerSavedEvent&, Window&) {
                    ++saved_events;
                });

            // Chain background computation directly onto UI thread via `.then_on_window(...)`
            Task<int> pipeline = win.spawn_background([]() -> int {
                return 256 * 256;
            }).then_on_window(win.async_context(), [weak_layer, &ui_continuation_runs](int pixels, Window& w) -> int {
                ++ui_continuation_runs;
                if (auto live = weak_layer.upgrade()) {
                    w.update_entity(*live, [](LayerThumbModel& m) { m.thumb_ready = true; });
                }
                return pixels;
            });

            // Wait for background step to post to UI queue, then drain UI tasks
            for (int i = 0; i < 100 && !pipeline.is_ready(); ++i) {
                win.drain_ui_tasks();
                if (!pipeline.is_ready()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            auto piped = pipeline.wait_for(std::chrono::milliseconds(200));
            REQUIRE(piped.has_value());
            CHECK(*piped == 65536);
            CHECK(ui_continuation_runs.load() == 1);
            CHECK(win.read_entity(layer_ent)->thumb_ready);

            // Background worker mutating WeakEntity and emitting typed event via AsyncWindowContext
            Task<void> bg_emit = win.spawn_background([ctx = win.async_context(), weak_layer]() {
                ctx.update_entity(weak_layer, [](LayerThumbModel& m) { m.version = 9; });
                ctx.emit_event(weak_layer, LayerSavedEvent{"/tmp/sketch.png", 1024});
            });
            CHECK(bg_emit.wait());
            win.drain_ui_tasks();
            CHECK(win.read_entity(layer_ent)->version == 9);
            CHECK(saved_events == 1);

            // ForegroundExecutor::spawn_after cancels its timer cleanly when dropped
            int timer_fired = 0;
            {
                Task<void> ui_timer = win.spawn_after_ui(5, [&](Window&) { ++timer_fired; });
                win.drain_ui_tasks(); // registers timer
            }
            win.drain_ui_tasks(); // processes cancel_timer posted by ~Task()
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            win.fire_due_timers();
            CHECK(timer_fired == 0);
        }

        // Window is now destroyed: `dangling_ctx` must report dead and reject updates cleanly
        CHECK(!dangling_ctx.is_alive());
        CHECK(!dangling_ctx.update([&](Window&) { ++ui_continuation_runs; }));
        CHECK(ui_continuation_runs.load() == 1);
    }
}

