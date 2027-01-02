// The media library as an XNA game asks for it: Media_Initialize is what MediaPlayer needs first. MediaDataSvc, an ARM32
// service, does not run before that, and is started by the library's client.
// link: kernelbase.dll sechost.dll
#include "../src/test.h"

IMPORT HANDLE OpenSCManagerW(const u16*, const u16*, u32);
IMPORT HANDLE OpenServiceW(HANDLE, const u16*, u32);
IMPORT int QueryServiceStatusEx(HANDLE, int, void*, u32, u32*);
IMPORT int QueryServiceConfigW(HANDLE, void*, u32, u32*);
IMPORT HANDLE LoadLibraryExW(const u16*, HANDLE, u32);
IMPORT void* GetProcAddress(HANDLE, const char*);
IMPORT void Sleep(u32);

static HANDLE service;
static u32 config[2048];

static void look(const char* when) {
    u32 status[9] = {0}, n;  // SERVICE_STATUS_PROCESS: the state is the second
    QueryServiceStatusEx(service, 0, status, sizeof status, &n);
    say("%s: %s\n", when, status[1] == 4 ? "it runs" : status[1] == 1 ? "it does not run" : "IT IS BETWEEN THE TWO");
}

void start(void) {
    HANDLE manager = 0;
    for (int i = 0; i < 300 && !(manager = OpenSCManagerW(0, 0, 1)); ++i) Sleep(100);
    service = OpenServiceW(manager, L"MediaDataSvc", 5);
    if (!service) { say("THE SERVICE CANNOT BE OPENED: %d\n", GetLastError()); ExitProcess(1); }
    Sleep(8000);  // what starts by itself has started
    u32 n;
    say("start value: %d\n", QueryServiceConfigW(service, config, sizeof config, &n) ? config[1] : 99);
    look("before");
    HANDLE xna = LoadLibraryExW(L"XnaFrameworkCore.dll", 0, 0);
    if (!xna) { say("XnaFrameworkCore.dll CANNOT BE LOADED: %d\n", GetLastError()); ExitProcess(1); }
    say("Media_Initialize: %x\n", ((i32 (*)(void))GetProcAddress(xna, "Media_Initialize"))());
    look("after");
    u32 state = 77, songs = 77;
    i32 r = ((i32 (*)(u32*))GetProcAddress(xna, "Media_Queue_GetPlayState"))(&state);
    say("play state: %x, %d\n", r, state);
    r = ((i32 (*)(u32*))GetProcAddress(xna, "Media_Queue_GetSongCount"))(&songs);
    say("songs in the queue: %x, %d\n", r, songs);
    ExitProcess(0);
}
