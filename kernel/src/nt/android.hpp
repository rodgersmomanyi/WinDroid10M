// What Windows hands to Android's side: files, by \Device\PntAndroid, and the start of an Android app.
#pragma once
#include "../nt.hpp"

namespace pn {

// The input is "open" or "share", a tab, and a Windows path or an address, in UTF-16. A file must be one that the caller may
// read.
NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len);

// An Android app in Windows' list of apps is an entry of a package that our app has registered. Its program is a placeholder that no
// process is made for: whoever wants to start it gets `answer`, and Android opens the app (docs/research/12-android-apps.md, section 3).
// The same goes for App Settings, by which our app's own settings are opened. False: the image is another one.
bool start_android_app(const std::u16string& image_nt, const std::u16string& cmdline, NTSTATUS& answer);

}  // namespace pn
