#!/usr/bin/env python3
"""generate_overlay.py: generates 13 native W10M UWP Start-screen bridge packages under
app/overlay/Programs/W10M/ plus webapp_template.exe for on-device custom WebApp tile pinning."""
import argparse
import os
import shutil
import sys
from xml.sax.saxutils import escape

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
COMMON = os.path.join(ROOT, "apps", "common")
sys.path.insert(0, COMMON)
sys.dont_write_bytecode = True

import icon  # noqa: E402
import pri  # noqa: E402

LANGUAGES = ("en-US", "zh-CN")

PACKAGES = [
    {
        "name": "W10M.Chromium",
        "id": "chromium",
        "verb": "webapp",
        "url": "",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000001",
        "title": ["Chromium", "Chromium"],
        "about": ["Modern Chromium browser for WinDroid10M", "WinDroid10M 现代 Chromium 浏览器"],
        "protocols": ["http", "https"],
        "types": [{"name": "page", "title": ["Web page", "网页"], "ends": [".htm", ".html"]}],
        "icon": [
            ["ring", 50, 50, 34, 6],
            ["dot", 50, 50, 13],
            ["line", 50, 37, 84, 37, 5],
            ["line", 39, 57, 22, 26, 5],
            ["line", 61, 57, 44, 86, 5],
        ],
    },
    {
        "name": "W10M.YouTube",
        "id": "youtube",
        "verb": "webapp",
        "url": "https://m.youtube.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000002",
        "title": ["YouTube", "YouTube"],
        "about": ["Watch YouTube in WinDroid10M Chromium", "在 WinDroid10M Chromium 中观看 YouTube"],
        "icon": [
            ["box", 12, 24, 76, 52, 12],
            ["cut", ["poly", [43, 37, 43, 63, 65, 50]]],
        ],
    },
    {
        "name": "W10M.TikTok",
        "id": "tiktok",
        "verb": "webapp",
        "url": "https://www.tiktok.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000003",
        "title": ["TikTok", "TikTok"],
        "about": ["Short videos in WinDroid10M Chromium", "在 WinDroid10M Chromium 中刷 TikTok"],
        "icon": [
            ["line", 54, 18, 54, 66, 9],
            ["ring", 41, 66, 13, 8],
            ["line", 54, 20, 74, 34, 8],
        ],
    },
    {
        "name": "W10M.Instagram",
        "id": "instagram",
        "verb": "webapp",
        "url": "https://www.instagram.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000004",
        "title": ["Instagram", "Instagram"],
        "about": ["Photos and Reels in WinDroid10M Chromium", "在 WinDroid10M Chromium 中使用 Instagram"],
        "icon": [
            ["box", 18, 18, 64, 64, 16, "line", 6],
            ["ring", 50, 50, 15, 6],
            ["dot", 68, 32, 4],
        ],
    },
    {
        "name": "W10M.WhatsApp",
        "id": "whatsapp",
        "verb": "webapp",
        "url": "https://web.whatsapp.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000005",
        "title": ["WhatsApp", "WhatsApp"],
        "about": ["WhatsApp Web in WinDroid10M Chromium", "在 WinDroid10M Chromium 中使用 WhatsApp 网页版"],
        "icon": [
            ["ring", 50, 48, 30, 6],
            ["poly", [28, 68, 22, 84, 40, 76]],
            ["line", 40, 42, 60, 56, 7],
            ["dot", 40, 42, 5],
            ["dot", 60, 56, 5],
        ],
    },
    {
        "name": "W10M.X",
        "id": "x",
        "verb": "webapp",
        "url": "https://x.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000006",
        "title": ["X", "X"],
        "about": ["X (Twitter) in WinDroid10M Chromium", "在 WinDroid10M Chromium 中浏览 X"],
        "icon": [
            ["line", 24, 22, 76, 78, 9],
            ["line", 76, 22, 24, 78, 9],
        ],
    },
    {
        "name": "W10M.Spotify",
        "id": "spotify",
        "verb": "webapp",
        "url": "https://open.spotify.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000007",
        "title": ["Spotify", "Spotify"],
        "about": ["Music streaming in WinDroid10M Chromium", "在 WinDroid10M Chromium 中听 Spotify"],
        "icon": [
            ["ring", 50, 50, 34, 6],
            ["line", 30, 38, 70, 42, 6],
            ["line", 33, 52, 66, 55, 5],
            ["line", 36, 65, 62, 68, 4],
        ],
    },
    {
        "name": "W10M.Telegram",
        "id": "telegram",
        "verb": "webapp",
        "url": "https://web.telegram.org/a/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000008",
        "title": ["Telegram", "Telegram"],
        "about": ["Telegram Web in WinDroid10M Chromium", "在 WinDroid10M Chromium 中使用 Telegram"],
        "icon": [
            ["poly", [16, 48, 82, 22, 66, 78, 46, 58]],
            ["line", 46, 58, 74, 30, 4],
        ],
    },
    {
        "name": "W10M.Reddit",
        "id": "reddit",
        "verb": "webapp",
        "url": "https://www.reddit.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000009",
        "title": ["Reddit", "Reddit"],
        "about": ["Communities in WinDroid10M Chromium", "在 WinDroid10M Chromium 中浏览 Reddit"],
        "icon": [
            ["ring", 50, 56, 26, 6],
            ["dot", 40, 52, 4],
            ["dot", 60, 52, 4],
            ["line", 50, 30, 62, 18, 5],
            ["dot", 68, 22, 5],
        ],
    },
    {
        "name": "W10M.Facebook",
        "id": "facebook",
        "verb": "webapp",
        "url": "https://m.facebook.com/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000010",
        "title": ["Facebook", "Facebook"],
        "about": ["Facebook in WinDroid10M Chromium", "在 WinDroid10M Chromium 中使用 Facebook"],
        "icon": [
            ["box", 16, 16, 68, 68, 12, "line", 6],
            ["line", 56, 32, 56, 82, 9],
            ["line", 44, 52, 66, 52, 8],
            ["line", 56, 32, 68, 32, 8],
        ],
    },
    {
        "name": "W10M.Maps",
        "id": "maps",
        "verb": "webapp",
        "url": "https://www.google.com/maps",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000011",
        "title": ["Maps+", "地图+"],
        "about": ["Google Maps in WinDroid10M Chromium", "在 WinDroid10M Chromium 中使用地图"],
        "icon": [
            ["ring", 50, 40, 18, 6],
            ["dot", 50, 40, 6],
            ["poly", [34, 48, 50, 84, 66, 48]],
        ],
    },
    {
        "name": "W10M.Store",
        "id": "store",
        "verb": "store",
        "url": "",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000012",
        "title": ["App Store+", "应用商店+"],
        "about": ["WinDroid10M WebApps & W10M Package Store", "WinDroid10M 应用与 WebApp 商店"],
        "icon": [
            ["box", 20, 34, 60, 48, 6, "line", 6],
            ["ring", 50, 34, 15, 6],
            ["cut", ["box", 20, 36, 60, 46, 0]],
            ["box", 20, 34, 60, 48, 6, "line", 6],
            ["box", 42, 50, 7, 7, 1],
            ["box", 51, 50, 7, 7, 1],
            ["box", 42, 59, 7, 7, 1],
            ["box", 51, 59, 7, 7, 1],
        ],
    },
    {
        "name": "W10M.LiveStore",
        "id": "livestore",
        "verb": "webapp",
        "url": "https://store.live.net.co/",
        "version": "1.0.0",
        "product": "8e4a1f01-7b3c-4d2e-9a10-100000000013",
        "title": ["Live Store", "Live Store"],
        "about": ["Live Store (One Live) in WinDroid10M", "在 WinDroid10M 中打开 Live Store"],
        "icon": [
            ["box", 18, 34, 64, 50, 8, "line", 6],
            ["ring", 50, 34, 15, 6],
            ["cut", ["box", 18, 36, 64, 48, 0]],
            ["box", 18, 34, 64, 50, 8, "line", 6],
            ["poly", [50, 44, 63, 59, 50, 74, 37, 59]],
        ],
    },
]


def make_manifest(pkg):
    x = lambda s: escape(s, {'"': "&quot;", "'": "&apos;"})
    ext = ""
    for t in pkg.get("types", []):
        ft = "".join(f"<uap:FileType>{x(e)}</uap:FileType>" for e in t["ends"])
        ext += (
            f'<uap:Extension Category="windows.fileTypeAssociation">'
            f'<uap:FileTypeAssociation Name="{x(t["name"])}">'
            f'<uap:DisplayName>ms-resource:Type_{x(t["name"])}</uap:DisplayName>'
            f'<uap:Logo>Assets\\Small.png</uap:Logo>'
            f'<uap:SupportedFileTypes>{ft}</uap:SupportedFileTypes>'
            f'</uap:FileTypeAssociation></uap:Extension>'
        )
    for proto in pkg.get("protocols", []):
        ext += (
            f'<uap:Extension Category="windows.protocol">'
            f'<uap:Protocol Name="{x(proto)}"><uap:DisplayName>ms-resource:Title</uap:DisplayName></uap:Protocol>'
            f'</uap:Extension>'
        )
    langs = "".join(f'<Resource Language="{l}" />' for l in LANGUAGES)
    ext_block = f"\n      <Extensions>{ext}</Extensions>" if ext else ""
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<!-- Generated by apps/webapp/generate_overlay.py. Do not edit. -->\n'
        '<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10" '
        'xmlns:mp="http://schemas.microsoft.com/appx/2014/phone/manifest" '
        'xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10" IgnorableNamespaces="uap mp">\n'
        f'  <Identity Name="{pkg["name"]}" Publisher="CN=W10M" Version="{pkg["version"]}.0" ProcessorArchitecture="arm64" />\n'
        f'  <mp:PhoneIdentity PhoneProductId="{pkg["product"]}" PhonePublisherId="00000000-0000-0000-0000-000000000000" />\n'
        '  <Properties><DisplayName>ms-resource:Title</DisplayName><PublisherDisplayName>W10M</PublisherDisplayName><Logo>Assets\\Store.png</Logo></Properties>\n'
        '  <Dependencies><TargetDeviceFamily Name="Windows.Universal" MinVersion="10.0.14393.0" MaxVersionTested="10.0.15254.0" /></Dependencies>\n'
        f'  <Resources>{langs}</Resources>\n'
        '  <Applications>\n'
        f'    <Application Id="App" Executable="webapp.exe" EntryPoint="{pkg["name"]}.App">\n'
        '      <uap:VisualElements DisplayName="ms-resource:Title" Description="ms-resource:About" BackgroundColor="transparent" '
        'Square150x150Logo="Assets\\Tile.png" Square44x44Logo="Assets\\Small.png">\n'
        '        <uap:DefaultTile Square71x71Logo="Assets\\Tile71.png" ShortName="ms-resource:Title">'
        '<uap:ShowNameOnTiles><uap:ShowOn Tile="square150x150Logo" /></uap:ShowNameOnTiles></uap:DefaultTile>\n'
        '        <uap:SplashScreen Image="Assets\\Splash.png" />\n'
        f'      </uap:VisualElements>{ext_block}\n'
        '    </Application>\n'
        '  </Applications>\n'
        '  <Capabilities><Capability Name="internetClient" /></Capabilities>\n'
        '</Package>\n'
    )


def generate(exe_path, out_root):
    if not os.path.isfile(exe_path):
        raise SystemExit(f"generate_overlay.py: missing executable {exe_path}")
    os.makedirs(out_root, exist_ok=True)
    shutil.copy2(exe_path, os.path.join(out_root, "webapp_template.exe"))
    for pkg in PACKAGES:
        pdir = os.path.join(out_root, pkg["name"])
        assets = os.path.join(pdir, "Assets")
        os.makedirs(assets, exist_ok=True)
        shutil.copy2(exe_path, os.path.join(pdir, "webapp.exe"))

        cfg_lines = [
            f"id={pkg['id']}",
            f"verb={pkg['verb']}",
            f"url={pkg['url']}",
            f"title={pkg['title'][0]}",
            f"subtitle={pkg['about'][0]}",
        ]
        with open(os.path.join(pdir, "app.cfg"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(cfg_lines) + "\n")

        with open(os.path.join(pdir, "AppxManifest.xml"), "w", encoding="utf-8", newline="\n") as f:
            f.write(make_manifest(pkg))

        for fname, w, h, s in (
            ("Small.png", 176, 176, 150),
            ("Tile71.png", 284, 284, 150),
            ("Tile.png", 450, 450, 200),
            ("Splash.png", 1240, 600, 300),
            ("Store.png", 200, 200, 150),
        ):
            with open(os.path.join(assets, fname), "wb") as f:
                f.write(icon.png(pkg["icon"], w, h, s))

        strings = {"Title": pkg["title"], "About": pkg["about"]}
        for t in pkg.get("types", []):
            strings[f"Type_{t['name']}"] = t["title"]
        files = [f"Assets\\{fn}" for fn in sorted(os.listdir(assets))]
        pri_bytes = pri.write(pkg["name"], LANGUAGES, strings, files)
        with open(os.path.join(pdir, "resources.pri"), "wb") as f:
            f.write(pri_bytes)

    return len(PACKAGES)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(ROOT, "work", "webapp", "webapp.exe"))
    ap.add_argument("--out", default=os.path.join(ROOT, "app", "overlay", "Programs", "W10M"))
    args = ap.parse_args()
    count = generate(args.exe, args.out)
    print(f"[webapp] generated {count} UWP bridge packages + webapp_template.exe in {args.out}")


if __name__ == "__main__":
    main()
