// AgHostSvcs.dll for an app of Windows Phone that WinDroid has made a package of: one with a program of its own, or a game made with XNA
// (Xap.kt puts it into the app's folder, where the loader looks before System32). For ARM32 programs; there are no others of that time.
//
// An app with a program of its own asks Windows who it is with emclient.dll's GetTaskHostInfo, and Windows.Phone.Devices.dll does so for it
// before it asks for the phone's id. emclient.dll goes to the execution manager only for an app that this has started. For others it asks
// AgHostSvcs.dll, and that knows the answer only in AgHost.exe, the host of Silverlight apps. In an app with a program of its own it gives
// zeros and says S_OK, the id of the phone is then refused (E_INVALIDARG), and a game that does not expect that ends. [read and measured]
//
// So this one asks Windows' own AgHostSvcs.dll, and if that gives no product, it writes down that of the package this program runs in:
// its name is the product id, as Windows itself names such packages. Everything else goes to Windows' own file (build.sh).
//
// And it gets the whole screen, as every game had it on Windows Phone 8. It asks for the size of its window once, when it starts,
// since there a window never changed. Here Windows makes the window smaller afterwards, by the height of the navigation bar: the picture is
// then squeezed, and a touch counts for a place that lies up to 6% of the screen beside the finger. [measured with a game of 2015]
//
// What a game made with XNA needs is further down. docs/research/11-apps.md, section 8, has the whole story.
#include <windows.h>

extern "C" LONG WINAPI GetCurrentPackageId(UINT32* size, BYTE* to);

struct PackageId { UINT32 reserved, architecture; UINT64 version; const WCHAR *name, *publisher, *resource, *hash; };
struct TaskHostInfo { UINT32 first; GUID product; BYTE more[0xC7C - 4 - sizeof(GUID)]; };
static_assert(sizeof(TaskHostInfo) == 0xC7C);
struct TaskInfo { BYTE before[0x18]; DWORD kind; };  // and more

// ---- the whole screen ----
// The interfaces of Windows by the numbers of their methods, in the order of Windows.WinMD; the first six are those of IInspectable.
template <typename... A> static HRESULT call(void* object, int method, A... a) {
    return (*reinterpret_cast<HRESULT(WINAPI***)(void*, A...)>(object))[method](object, a...);
}
static void release(void* object) {
    if (object) call(object, 2);
}
constexpr GUID kUnknown{0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
constexpr GUID kAgileObject{0x94EA2B94, 0xE9CC, 0x49E0, {0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90}};
constexpr GUID kCoreImmersiveApplication{0x1ADA0E3E, 0xE4A2, 0x4123, {0xB4, 0x51, 0xDC, 0x96, 0xBF, 0x80, 0x04, 0x19}};
constexpr GUID kDispatchedHandler{0xD1F276C4, 0x98D8, 0x4636, {0xBF, 0x49, 0xEB, 0x79, 0x50, 0x75, 0x48, 0xE9}};
constexpr GUID kApplicationViewStatics2{0xAF338AE5, 0xCF64, 0x423C, {0x85, 0xE5, 0xF3, 0xE7, 0x24, 0x48, 0xFB, 0x23}};
constexpr GUID kApplicationView3{0x903C9CE5, 0x793A, 0x4FDF, {0xA2, 0xB2, 0xAF, 0x1A, 0xC2, 0x1E, 0x31, 0x08}};

static void* statics(const WCHAR* name, const GUID& iid) {
    struct Header { void* of[5]; } header;
    void *text = nullptr, *result = nullptr;
    const HMODULE m = GetModuleHandleW(L"combase.dll");
    if (!m) return nullptr;
    const auto refer = reinterpret_cast<HRESULT(WINAPI*)(const WCHAR*, UINT32, Header*, void**)>(GetProcAddress(m, "WindowsCreateStringReference"));
    const auto factory = reinterpret_cast<HRESULT(WINAPI*)(void*, const GUID*, void**)>(GetProcAddress(m, "RoGetActivationFactory"));
    if (!refer || !factory || FAILED(refer(name, lstrlenW(name), &header, &text))) return nullptr;
    return SUCCEEDED(factory(text, &iid, &result)) ? result : nullptr;
}

static HRESULT WINAPI invoke(void*) {  // on the thread of the app's window
    if (void* views = statics(L"Windows.UI.ViewManagement.ApplicationView", kApplicationViewStatics2)) {
        void *view = nullptr, *view3 = nullptr;
        BYTE entered = 0;
        if (SUCCEEDED(call(views, 6 /*GetForCurrentView*/, &view)) && SUCCEEDED(call(view, 0, &kApplicationView3, &view3)))
            call(view3, 10 /*TryEnterFullScreenMode*/, &entered);
        release(view3), release(view), release(views);
    }
    return S_OK;
}
static bool is(const GUID& a, const GUID& b) {  // IsEqualGUID needs a memcmp
    const auto *x = reinterpret_cast<const DWORD*>(&a), *y = reinterpret_cast<const DWORD*>(&b);
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}
static ULONG WINAPI count(void*) { return 1; }
static HRESULT WINAPI query(void* self, const GUID* iid, void** to) {
    const bool ours = is(*iid, kUnknown) || is(*iid, kAgileObject) || is(*iid, kDispatchedHandler);
    *to = ours ? self : nullptr;
    return ours ? S_OK : E_NOINTERFACE;
}
static const void* const kMethods[] = {(void*)query, (void*)count, (void*)count, (void*)invoke};
static const void* const* g_handler = kMethods;  // a DispatchedHandler

// Has a thread of its own: the app may ask on one for which the thread of its window waits, and this waits for that one.
static DWORD WINAPI take_whole_screen(void*) {
    const auto enter = reinterpret_cast<HRESULT(WINAPI*)(int)>(GetProcAddress(GetModuleHandleW(L"combase.dll"), "RoInitialize"));
    if (!enter || FAILED(enter(1 /*multithreaded*/))) return 0;
    void* app = statics(L"Windows.ApplicationModel.Core.CoreApplication", kCoreImmersiveApplication);
    void *view = nullptr, *window = nullptr, *dispatcher = nullptr, *action = nullptr;
    if (app && SUCCEEDED(call(app, 8 /*get_MainView*/, &view)) && view && SUCCEEDED(call(view, 6 /*get_CoreWindow*/, &window)) && window &&
        SUCCEEDED(call(window, 9 /*get_Dispatcher*/, &dispatcher)) && dispatcher)
        call(dispatcher, 8 /*RunAsync*/, 0 /*normal*/, static_cast<void*>(&g_handler), &action);
    release(action), release(dispatcher), release(window), release(view), release(app);
    return 0;
}

static void whole_screen_once() {
    static LONG done;
    if (!InterlockedExchange(&done, 1))
        if (const HANDLE t = CreateThread(nullptr, 0, take_whole_screen, nullptr, 0, nullptr)) CloseHandle(t);
}

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD, void*) { return TRUE; }

// 9168c4f3-217b-4a29-b543-7513bb4ae2ed and nothing else
static bool parse(const WCHAR* s, GUID& id) {
    BYTE b[16];
    int n = 0;
    for (int i = 0; i < 36; ++i) {
        const WCHAR c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
            continue;
        }
        const int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (v < 0) return false;
        b[n / 2] = BYTE(n % 2 ? b[n / 2] | v : v << 4);
        ++n;
    }
    if (s[36]) return false;
    id.Data1 = DWORD(b[0]) << 24 | DWORD(b[1]) << 16 | DWORD(b[2]) << 8 | b[3];
    id.Data2 = WORD(b[4] << 8 | b[5]);
    id.Data3 = WORD(b[6] << 8 | b[7]);
    for (int i = 0; i < 8; ++i) id.Data4[i] = b[8 + i];
    return true;
}

// Windows' own function of that name. By the whole path: by its name alone the loader would find this file.
static FARPROC theirs(const char* name) {
    const HMODULE m = LoadLibraryExW(L"C:\\Windows\\System32\\AgHostSvcs.dll", nullptr, 0);
    return m ? GetProcAddress(m, name) : nullptr;
}

extern "C" HRESULT WINAPI OurGetTaskHostInfo(TaskHostInfo* info) {
    static HRESULT(WINAPI* windows)(TaskHostInfo*);
    if (!windows && !(windows = reinterpret_cast<decltype(windows)>(theirs("GetTaskHostInfo")))) return E_NOTIMPL;
    const HRESULT hr = windows(info);
    if (FAILED(hr)) return hr;
    const DWORD* given = reinterpret_cast<const DWORD*>(&info->product);
    if (given[0] | given[1] | given[2] | given[3]) return hr;
    alignas(8) BYTE room[1024];
    UINT32 size = sizeof room;
    GUID id;
    if (GetCurrentPackageId(&size, room) == ERROR_SUCCESS && parse(reinterpret_cast<PackageId*>(room)->name, id)) {
        info->product = id;
        whole_screen_once();
    }
    return hr;
}

// ---- games made with XNA ----
// Windows draws such a game at the top of a screen with a navigation bar, and beneath it stays black what a long screen has too much. But
// it takes a touch for one on a picture in the middle, if the app is not for a version before 8.0; and Xap.kt has to say 8.1 of every app.
// Without the navigation bar both are in the middle. So nothing in this program hears of the bar; PlatformInterop.dll is where all of
// Windows' parts ask for it. [read and measured: a touch counted for a place 267 pixels too high]
static LSTATUS WINAPI no_bar(HKEY key, LPCWSTR path, LPCWSTR value, DWORD flags, DWORD* type, void* data, DWORD* size) {
    if (value && !lstrcmpiW(value, L"IsUserManaged")) return ERROR_FILE_NOT_FOUND;
    return RegGetValueW(key, path, value, flags, type, data, size);
}
static void hide_bar() {
    BYTE* const image = reinterpret_cast<BYTE*>(LoadLibraryExW(L"PlatformInterop.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!image) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
    const DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!at) return;
    for (auto* from = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(image + at); from->Name; ++from) {
        const auto* name = reinterpret_cast<const IMAGE_THUNK_DATA32*>(image + from->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA32*>(image + from->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot) {
            if (name->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            if (lstrcmpA(reinterpret_cast<const char*>(image + name->u1.AddressOfData + 2), "RegGetValueW")) continue;
            DWORD old;
            if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return;
            slot->u1.Function = reinterpret_cast<DWORD>(no_bar);
            VirtualProtect(slot, sizeof *slot, old, &old);
        }
    }
}

// AgHost.exe runs these games as well. TaskHostCore.dll has all that is needed for it, and decides by this number. Windows' own file says
// "Silverlight" of every app; the other answer was only for those that the execution manager started.
extern "C" HRESULT WINAPI OurGetTaskInstanceInformation(DWORD task, TaskInfo* info) {
    static HRESULT(WINAPI* windows)(DWORD, TaskInfo*);
    if (!windows && !(windows = reinterpret_cast<decltype(windows)>(theirs("GetTaskInstanceInformation")))) return E_NOTIMPL;
    const HRESULT hr = windows(task, info);
    WCHAR program[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, program, MAX_PATH);
    if (SUCCEEDED(hr) && n > 10 && n < MAX_PATH && !lstrcmpiW(program + n - 10, L"AgHost.exe")) {
        info->kind = 3 /*XNA*/;
        static LONG done;
        if (!InterlockedExchange(&done, 1)) hide_bar();
    }
    return hr;
}
