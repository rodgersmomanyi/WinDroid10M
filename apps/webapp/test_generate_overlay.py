import os
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import generate_overlay  # noqa: E402


class GenerateOverlayTest(unittest.TestCase):
    def test_generates_all_5_core_packages_and_template(self):
        with tempfile.TemporaryDirectory() as tmp:
            dummy_exe = os.path.join(tmp, "webapp.exe")
            with open(dummy_exe, "wb") as f:
                f.write(b"MZ" + b"\x00" * 64)
            out_dir = os.path.join(tmp, "overlay")
            count = generate_overlay.generate(dummy_exe, out_dir)
            self.assertEqual(count, 5)
            self.assertTrue(os.path.isfile(os.path.join(out_dir, "webapp_template.exe")))

            seen_products = set()
            for pkg in generate_overlay.PACKAGES:
                pdir = os.path.join(out_dir, pkg["name"])
                self.assertTrue(os.path.isdir(pdir), pkg["name"])
                self.assertTrue(os.path.isfile(os.path.join(pdir, "webapp.exe")))
                self.assertTrue(os.path.isfile(os.path.join(pdir, "app.cfg")))
                self.assertTrue(os.path.isfile(os.path.join(pdir, "resources.pri")))
                self.assertGreater(os.path.getsize(os.path.join(pdir, "resources.pri")), 100)

                manifest_path = os.path.join(pdir, "AppxManifest.xml")
                tree = ET.parse(manifest_path)
                root = tree.getroot()
                ident = root.find("{http://schemas.microsoft.com/appx/manifest/foundation/windows10}Identity")
                self.assertIsNotNone(ident)
                self.assertEqual(ident.attrib["Publisher"], "CN=W10M")
                self.assertEqual(ident.attrib["ProcessorArchitecture"], "arm64")
                self.assertNotIn(pkg["product"], seen_products)
                seen_products.add(pkg["product"])

                for png in ("Small.png", "Tile71.png", "Tile.png", "Splash.png", "Store.png"):
                    pp = os.path.join(pdir, "Assets", png)
                    self.assertTrue(os.path.isfile(pp))
                    with open(pp, "rb") as fh:
                        self.assertEqual(fh.read(8), b"\x89PNG\r\n\x1a\n")

            # Chromium package must declare http/https protocol handlers.
            with open(os.path.join(out_dir, "W10M.Chromium", "AppxManifest.xml"), encoding="utf-8") as f:
                cm = f.read()
            self.assertIn('Protocol Name="http"', cm)
            self.assertIn('Protocol Name="https"', cm)

            # Live Store package must point to https://store.live.net.co/.
            with open(os.path.join(out_dir, "W10M.LiveStore", "app.cfg"), encoding="utf-8") as f:
                lsc = f.read()
            self.assertIn("id=livestore", lsc)
            self.assertIn("url=https://store.live.net.co/", lsc)


if __name__ == "__main__":
    unittest.main()
