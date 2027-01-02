// The phone's microphone: a device for recording that Windows' audio service finds, and the memory in which our endpoint
// plugin (driver/microphone) gets what the app has heard (driver/common/microphone.hpp).
#pragma once
#include "../nt.hpp"

namespace pn {

namespace microphone_plugin {  // our endpoint plugin
constexpr char16_t kFile[] = u"pntmic.dll";
constexpr char16_t kClass[] = u"{8D1E4C37-5A92-4F6B-B308-E64F217C905D}";
constexpr char16_t kEndpoint[] = u"{3c5f0a86-71d4-4b2e-9e63-0d8a5b17c2f4}";  // below MMDevices\\Audio\\Capture
constexpr char16_t kDevice[] = u"ROOT\\PNTMICROPHONE\\0000";
}  // namespace microphone_plugin

bool microphone_is_on_the_drive();
void microphone_init();       // in a session's first process, after sound_init()
void microphone_host_init();  // in the host
bool microphone_records();    // a program records: the app is to open the phone's microphone
NTSTATUS microphone_ioctl(u32 code, u64 out, u32 out_len, u64& info);  // \Device\PntMicrophone, for the plugin

}  // namespace pn
