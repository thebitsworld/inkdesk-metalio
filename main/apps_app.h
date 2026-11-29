#pragma once

// Thêm › Ứng dụng: the Lua apps on the card (lua_apps.h) as one piece of the
// app, like PokemonApp: the list (icon, name, a line of description, "?" for
// the guide), an app's page (open, guide, how it is shown), its guide, the
// app running (LuaRunner on LuaCanvas), the message when it fails, and the
// screen that pairs two readers (smudge.link_pair). The device (app_main.cc)
// and the simulator (tools/sim) both run this class with a Host of their own.
//
// Keys while an app runs: BOOT and the left touch key = "back"; Vol+ / Vol− =
// "up" / "down"; the middle and right touch keys = "left" / "right", the
// right one held = "confirm". Holding BOOT (or the left touch key) leaves the
// app whatever it does.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app_store.h"
#include "gesture.h"
#include "lua_apps.h"
#include "lua_canvas.h"
#include "lua_runner.h"
#include "peer_link.h"
#include "ui.h"

class AppsApp {
public:
    class Host {
    public:
        virtual ~Host() = default;
        /** Back to the Thêm tab. */
        virtual void AppsExit() = 0;
        virtual uint32_t AppsMillis() = 0;
        /** The radio for two-device play, or nullptr (then apps have no smudge.link_*). */
        virtual peer_link::Transport* AppsRadio() { return nullptr; }
        /** Run `fn` on a stack big enough for Lua (the device: a task with 48 KB in PSRAM). */
        virtual void AppsRun(const std::function<void()>& fn) { fn(); }
        /** Called inside AppsRun: run `fn` where the panel may be refreshed (the main task). */
        virtual void AppsOnMain(const std::function<void()>& fn) { fn(); }
        /** A long callback lets the rest of the firmware run. */
        virtual void AppsYield() {}
        virtual int AppsBattery() { return 100; }
        /**
         * Wi-Fi for the store: true when online now. Otherwise the host shows
         * its network list and calls `retry` once joined (or `cancel`).
         */
        virtual bool AppsOnline(std::function<void()> retry, std::function<void()> cancel) {
            (void)retry;
            (void)cancel;
            return false;
        }
        /** GET `url` (the store's catalog and files). */
        virtual bool AppsFetch(const std::string& url, std::string* body, std::string* error) {
            (void)url;
            (void)body;
            *error = "không có mạng";
            return false;
        }
        /** The store is left: Wi-Fi may go off. */
        virtual void AppsOffline() {}
    };

    explicit AppsApp(Host& host);
    ~AppsApp();

    /** Enter from Thêm: the list, read from the card again. */
    void Open();
    /** Draw the current screen again (after standby, the quick panel). */
    void Redraw();
    void Touch(int x, int y, Gesture g);
    /** BOOT: one step up; in an app, its "back". */
    void Back();
    /** A key for the running app: "up", "down", "left", "right", "confirm". */
    void Key(const char* name);
    /** BOOT held: out of the running app whatever it does. */
    void ForceQuit();
    /** Every pass of the main loop: on_update, the link, a redraw the app asked for. */
    void Tick();
    /** Before standby: the link closes (the radio off); the app stays. */
    void Suspend();
    /** Leave everything (the tab is left another way). */
    void Close();

    bool Running() const { return runner_ != nullptr; }
    bool KeepAwake() const;
    /** The store (Cửa hàng): Wi-Fi first, then the catalog. */
    void OpenStore();
    /** For tests: open an app by id (as tapping its row). */
    bool OpenApp(const std::string& id);
    /** For tests: the running app's error, "" if none. */
    std::string Error() const { return error_; }
    enum class Screen { kList, kInfo, kGuide, kRun, kError, kPair, kStore, kStoreItem };
    Screen screen() const { return screen_; }
    const std::vector<lua_apps::App>& apps() const { return apps_; }
    peer_link::PeerLink* link() { return link_.get(); }

private:
    struct RunnerHost : LuaRunner::Host {
        explicit RunnerHost(AppsApp& a) : app(a) {}
        uint32_t Millis() override { return app.host_.AppsMillis(); }
        void Present(LuaRunner::Refresh kind) override;
        void Yield() override { app.host_.AppsYield(); }
        int Battery() override { return app.host_.AppsBattery(); }
        AppsApp& app;
    };

    // Screens
    void ShowStore();
    void ShowStoreItem();
    void StoreTouch(int x, int y, Gesture g);
    void StoreProgress(const std::string& title, int done, int total, const std::string& file);
    void LeaveStore();
    void ShowList();
    void ShowInfo();
    void ShowGuide(Screen back_to);
    void DrawGuidePage();
    void ShowError(const std::string& message);
    void ShowPair();
    void DrawPair(bool fast);
    // Running
    void Start(const lua_apps::App& app);
    void Stop(bool to_list);
    void RunDraw(bool clean);
    void Present(LuaRunner::Refresh kind);
    void Settle(); // the requests of the last callback
    void FastSession(bool on); // panel rails kept up between updates while an app's picture shows
    void Run(const std::function<void()>& fn);
    void PollLink();
    void PairTouch(int x, int y);
    void EndPair(bool paired);

    Host& host_;
    RunnerHost runner_host_{*this};
    Screen screen_ = Screen::kList;
    std::vector<lua_apps::App> apps_;
    int page_ = 0, selected_ = -1;
    std::vector<std::pair<ui::Rect, int>> rows_, guide_buttons_;
    ui::Rect open_btn_, guide_btn_, fit_seg_, retry_btn_, close_btn_;

    // The guide: laid out lines, paged.
    struct GuideLine {
        std::string text;
        UiSize size;
        int indent;
        int gap_before;
    };
    std::vector<GuideLine> guide_lines_;
    std::vector<size_t> guide_pages_;
    std::string guide_title_;
    int guide_page_ = 0;
    Screen guide_back_ = Screen::kList;

    // The running app
    LuaCanvas canvas_;
    std::unique_ptr<LuaRunner> runner_;
    lua_apps::App running_;
    std::string error_;
    int partials_ = 0;          // partial refreshes since the last full one
    bool polish_due_ = false;   // game-speed updates (4 grays) shown since the last full GL16 one
    uint32_t last_present_ = 0; // when the app's picture was last put on the panel
    bool fast_ = false;         // the panel's fast session (rails kept up between updates) is ours
    uint32_t last_update_ = 0;
    bool clean_next_ = true;
    bool clean_pending_ = false; // the next draw ends with a clean refresh (a turn)
    bool pending_draw_ = false;  // the app asked for a redraw while drawing: at the next Tick
    bool in_draw_ = false;

    // The store
    app_store::Catalog catalog_;
    std::string store_error_, store_note_;
    int store_page_ = 0, store_sel_ = -1;
    bool remove_armed_ = false;
    std::vector<std::pair<ui::Rect, int>> store_rows_;
    ui::Rect store_btn_, install_btn_, remove_btn_;

    // Two-device play
    std::unique_ptr<peer_link::PeerLink> link_;
    int pair_mode_ = 0;          // 0 choose, 1 hosting (code shown), 2 joining (typing the code)
    std::string typed_;
    std::string pair_status_;
    peer_link::PeerLink::State shown_state_ = peer_link::PeerLink::State::kOff;
    std::vector<std::pair<ui::Rect, int>> pair_keys_;
    ui::Rect host_btn_, join_btn_, cancel_btn_;
};
