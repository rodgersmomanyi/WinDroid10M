// webapp.exe: lightweight native ARM64 Windows 10 Mobile UWP bridge app for WinDroid10M.
// Reads app.cfg next to webapp.exe (id, url, title, subtitle, verb) and asks the Android host
// via \\.\PNTANDROID (IOCTL 0x222000) to open the matching Chromium WebApp or App Store+.
// Also registers as an http/https protocol handler so links clicked in W10M open in Chromium.
#include "app.hpp"
#include "xaml.gen.h"

extern "C" __attribute__((used)) int atexit(void (*)()) { return 0; }

IMPORT HANDLE CreateFileW(const char16_t*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT u32 GetModuleFileNameW(void*, char16_t*, u32);

static Text exe_dir() {
    char16_t buf[520];
    u32 n = GetModuleFileNameW(nullptr, buf, 519);
    buf[n] = 0;
    Text t(buf, n);
    int slash = t.rfind(u'\\');
    return slash >= 0 ? t.mid(0, (u32)slash + 1) : Text(u".\\");
}

static Text trim_ws(const Text& t) {
    u32 a = 0, b = t.size();
    while (a < b && (t[a] == u' ' || t[a] == u'\t' || t[a] == u'\r' || t[a] == u'\n')) ++a;
    while (b > a && (t[b - 1] == u' ' || t[b - 1] == u'\t' || t[b - 1] == u'\r' || t[b - 1] == u'\n')) --b;
    return t.mid(a, b - a);
}

static bool send_android(const Text& payload) {
    HANDLE h = CreateFileW(u"\\\\.\\PNTANDROID", 0xC0000000u /*GENERIC_READ|WRITE*/, 0, nullptr, 3 /*OPEN_EXISTING*/, 0, nullptr);
    if (h == (HANDLE)-1 || !h) return false;
    u32 returned = 0;
    int ok = DeviceIoControl(h, 0x222000u, payload.data(), payload.size() * 2, nullptr, 0, &returned, nullptr);
    CloseHandle(h);
    return ok != 0;
}

struct WebAppBridge : App {
    Page p;
    Text app_id = u"chromium";
    Text app_url;
    Text app_title = u"Chromium";
    Text app_subtitle = u"WinDroid10M Chromium Engine";
    Text app_verb = u"webapp";
    bool triggered_on_launch = false;

    void load_config() {
        List<u8> raw;
        if (!read_file(exe_dir() + u"app.cfg", raw)) return;
        Text all = from_utf8(raw.p, raw.n);
        u32 at = 0;
        while (at < all.size()) {
            int end = all.find(u"\n", at);
            u32 e = end < 0 ? all.size() : (u32)end;
            Text line = trim_ws(all.mid(at, e - at));
            at = e + 1;
            if (!line.size() || line[0] == u'#') continue;
            int eq = line.find(u"=");
            if (eq <= 0) continue;
            Text k = trim_ws(line.mid(0, (u32)eq)).lower();
            Text v = trim_ws(line.mid((u32)eq + 1));
            if (k == u"id") app_id = v;
            else if (k == u"url") app_url = v;
            else if (k == u"title") app_title = v;
            else if (k == u"subtitle") app_subtitle = v;
            else if (k == u"verb") app_verb = v.lower();
        }
    }

    void report_bounds() {
        auto win = ask(statics<IWindowStatics>(u"Windows.UI.Xaml.Window"), &IWindowStatics::get_Current);
        auto view = ask(statics<IApplicationViewStatics2>(u"Windows.UI.ViewManagement.ApplicationView"), &IApplicationViewStatics2::GetForCurrentView);
        if (!win || !view) return;
        Rect w = ask(win, &IWindow::get_Bounds);
        Rect v = ask(view, &IApplicationView2::get_VisibleBounds);
        if (w.Height <= 1.0f || v.Height <= 1.0f) return;
        float top_px = max(v.Y - w.Y, 0.0f);
        float bottom_px = max((w.Y + w.Height) - (v.Y + v.Height), 0.0f);
        int top_pm = (int)((top_px * 1000.0f) / w.Height + 0.5f);
        int bottom_pm = (int)((bottom_px * 1000.0f) / w.Height + 0.5f);
        if (top_pm < 0) top_pm = 0;
        if (top_pm > 400) top_pm = 400;
        if (bottom_pm < 0) bottom_pm = 0;
        if (bottom_pm > 400) bottom_pm = 400;
        send_android(Text(u"webapp_bounds\t") + Text::of((i64)top_pm) + u"\t" + Text::of((i64)bottom_pm));
    }

    void trigger(const Text& target_id, const Text& target_url) {
        if (app_verb != u"store") report_bounds();
        Text payload;
        if (app_verb == u"store") {
            payload = Text(u"store\t") + target_url;
        } else {
            payload = Text(u"webapp\t") + target_id + u"\t" + target_url;
        }
        bool ok = send_android(payload);
        auto st = p.find<ITextBlock>(u"status");
        if (st) {
            write(st, ok
                ? Text(tr(u"Opened in WinDroid10M. Tap Open / Resume to switch back.", u"已在 WinDroid10M 中打开。点击“打开 / 继续”可切回。"))
                : Text(tr(u"Could not reach WinDroid10M bridge (PNTANDROID).", u"无法连接 WinDroid10M 桥接服务 (PNTANDROID)。")));
        }
    }

    Job<> auto_open() {
        co_await Shown();
        if (triggered_on_launch) co_return;
        triggered_on_launch = true;
        trigger(app_id, app_url);
    }

    Page start() override {
        load_config();
        p = page(xaml_main);
        write(p.find<ITextBlock>(u"title"), app_title);
        write(p.find<ITextBlock>(u"subtitle"), app_subtitle);
        on(p.find<IButtonBase>(u"open_btn"), &IButtonBase::add_Click, [this] {
            trigger(app_id, app_url);
        });
        on(p.find<IButtonBase>(u"close_btn"), &IButtonBase::add_Click, [] {
            ExitProcess(0);
        });
        auto_open().leave();
        return p;
    }

    void again() override {
        trigger(app_id, app_url);
    }

    void seen(bool visible) override {
        if (app_verb == u"store") return;
        if (!visible) {
            send_android(Text(u"webapp_hide\t") + app_id);
        } else if (triggered_on_launch) {
            trigger(app_id, app_url);
        }
    }

    bool back() override {
        if (app_verb == u"store") return false;
        send_android(Text(u"webapp_back\t") + app_id);
        return true;
    }

    using App::open;
    void open(IUriRuntimeClass* u) override {
        if (!u) return;
        Text a = ask(u, &IUriRuntimeClass::get_AbsoluteUri);
        Text l = a.lower();
        if (l.starts(u"http://") || l.starts(u"https://")) {
            triggered_on_launch = true;
            trigger(u"chromium", a);
        }
    }
};

APP(WebAppBridge)
