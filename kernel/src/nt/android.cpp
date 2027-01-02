#include "android.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <string>

#include "../fs.hpp"
#include "../log.hpp"
#include "../win32k/host.hpp"
#include "security.hpp"

namespace pn {

namespace {

bool valid_app_id(const std::string& id) {
    if (id.empty() || id.size() > 48) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}

bool has_ctrl_nl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r'; });
}

bool valid_web_url(const std::string& u) {
    return u.empty() || u.compare(0, 7, "http://") == 0 || u.compare(0, 8, "https://") == 0 || u == "about:blank";
}

bool parse_permille(const std::string& s, int& out) {
    if (s.empty() || s.size() > 3) return false;
    int v = 0;
    for (unsigned char c : s) {
        if (!std::isdigit(c)) return false;
        v = v * 10 + (c - '0');
    }
    if (v < 0 || v > 400) return false;
    out = v;
    return true;
}

// Where our app puts the packages (AndroidApps.kt), one folder each, and the name that the placeholder has in all of them.
constexpr std::u16string_view kFolder = u"\\??\\C:\\Data\\Programs\\W10MAndroid\\", kPlaceholder = u"\\android.exe";

// App Settings, which is one of our own apps (apps/settings): our app opens its settings. An app's Id is never this word (AppPackages.kt).
constexpr std::u16string_view kSettings = u"\\??\\C:\\Programs\\W10M\\W10M.Settings\\settings.exe";
constexpr const char* kSettingsId = "settings";

char16_t lower(char16_t c) { return c >= u'A' && c <= u'Z' ? c + 32 : c; }
bool same(std::u16string_view a, std::u16string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char16_t x, char16_t y) { return lower(x) == lower(y); });
}

// COM starts an app's program with -ServerName:<Id of the Application in the manifest>.AppX<hash>.mca. Our app writes Ids of letters and
// digits only. Empty: there is none, or it is not one of ours.
std::string application_id(const std::u16string& cmdline) {
    constexpr std::u16string_view kServer = u"-ServerName:";
    const size_t at = cmdline.find(kServer);
    if (at == std::u16string::npos) return {};
    const size_t begin = at + kServer.size(), end = cmdline.find(u'.', begin);
    if (end == std::u16string::npos || end == begin || end - begin > 64) return {};
    std::string id;
    for (size_t i = begin; i < end; ++i) {
        const char16_t c = cmdline[i];
        if (!(c >= u'0' && c <= u'9') && !(lower(c) >= u'a' && lower(c) <= u'z')) return {};
        id += static_cast<char>(c);
    }
    return id;
}

}  // namespace

bool start_android_app(const std::u16string& image_nt, const std::u16string& cmdline, NTSTATUS& answer) {
    const std::u16string_view image(image_nt);
    const bool settings = same(image, kSettings);
    if (!settings && (image.size() <= kFolder.size() + kPlaceholder.size() || !same(image.substr(0, kFolder.size()), kFolder) ||
                      !same(image.substr(image.size() - kPlaceholder.size()), kPlaceholder))) return false;
    const std::string id = settings ? kSettingsId : application_id(cmdline);
    const bool told = !id.empty() && win32k::tell_display("A " + id);
    PN_INFO("[android] %s %s", id.empty() ? "a placeholder without an app:" : told ? "opens" : "nobody opens", id.empty() ? narrow(cmdline).c_str() : id.c_str());
    // An error for whoever starts it, whether Android opens the app or not: there is no process that could be waited for. The shell shows
    // no message for any error, does not try again, and goes back to where the app was tapped.
    answer = 0xC0000120;  // STATUS_CANCELLED
    return true;
}
NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len) {
    if (code != 0x222000) return st::INVALID_DEVICE_REQUEST;
    const std::u16string text(gp<char16_t>(in), in_len / 2);
    const size_t tab = text.find(u'\t');
    if (tab == std::u16string::npos) return st::INVALID_PARAMETER;
    const std::u16string verb = text.substr(0, tab);

    if (verb == u"webapp") {
        // Format: webapp\t<appId>\t<url>
        const std::u16string rest = text.substr(tab + 1);
        const size_t tab2 = rest.find(u'\t');
        const std::string app_id = narrow(tab2 == std::u16string::npos ? rest : rest.substr(0, tab2));
        const std::string url = tab2 == std::u16string::npos ? std::string() : narrow(rest.substr(tab2 + 1));
        if (!valid_app_id(app_id) || has_ctrl_nl(url) || !valid_web_url(url)) return st::INVALID_PARAMETER;
        return win32k::tell_display(url.empty() ? ("webapp " + app_id) : ("webapp " + app_id + " " + url))
            ? st::SUCCESS
            : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }

    if (verb == u"webapp_hide" || verb == u"webapp_back") {
        // Format: webapp_hide\t<appId> | webapp_back\t<appId>
        const std::string app_id = narrow(text.substr(tab + 1));
        if (!valid_app_id(app_id)) return st::INVALID_PARAMETER;
        return win32k::tell_display(narrow(verb) + " " + app_id)
            ? st::SUCCESS
            : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }

    if (verb == u"webapp_bounds") {
        // Format: webapp_bounds\t<topPermille>\t<bottomPermille>
        const std::u16string rest = text.substr(tab + 1);
        const size_t tab2 = rest.find(u'\t');
        if (tab2 == std::u16string::npos) return st::INVALID_PARAMETER;
        int top = 0, bottom = 0;
        if (!parse_permille(narrow(rest.substr(0, tab2)), top) || !parse_permille(narrow(rest.substr(tab2 + 1)), bottom)) {
            return st::INVALID_PARAMETER;
        }
        return win32k::tell_display("webapp_bounds " + std::to_string(top) + " " + std::to_string(bottom))
            ? st::SUCCESS
            : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }

    if (verb == u"store") {
        // Format: store\t<query>
        std::string query = narrow(text.substr(tab + 1));
        if (has_ctrl_nl(query) || query.size() > 256) return st::INVALID_PARAMETER;
        return win32k::tell_display(query.empty() ? "store" : ("store " + query))
            ? st::SUCCESS
            : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }

    if (verb == u"clip") {
        // Format: clip\t<text>
        std::string clip = narrow(text.substr(tab + 1));
        if (clip.size() > 4000) clip.resize(4000);
        std::string escaped;
        escaped.reserve(clip.size());
        for (char c : clip) {
            if (c == '\\') escaped += "\\\\";
            else if (c == '\n') escaped += "\\n";
            else if (c != '\r') escaped.push_back(c);
        }
        return win32k::tell_display("clip " + escaped)
            ? st::SUCCESS
            : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
    }

    std::string what = narrow(text.substr(tab + 1));
    if (verb != u"open" && verb != u"share") return st::INVALID_PARAMETER;
    if (what.compare(0, 7, "http://") != 0 && what.compare(0, 8, "https://") != 0) {
        ResolvedPath rp;
        NTSTATUS s = resolve_nt_path(dos_to_nt(text.substr(tab + 1)), rp);
        if (!nt_success(s)) return s;
        struct stat sb;
        if (!rp.exists || stat(rp.host.c_str(), &sb) != 0) return st::OBJECT_NAME_NOT_FOUND;
        if (!S_ISREG(sb.st_mode)) return st::FILE_IS_A_DIRECTORY;
        // Android's program reads it in the caller's place, who must be allowed to.
        if (u32 access = 0x80000000 /*GENERIC_READ*/; !nt_success(s = may_open_file(rp.host, false, access))) return s;
        what = rp.host;
    }
    if (has_ctrl_nl(what)) return st::INVALID_PARAMETER;
    return win32k::tell_display(narrow(verb) + " " + what) ? st::SUCCESS : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
}

}  // namespace pn
