#!/usr/bin/env python3
"""Tests for tools/vita.py, against a fake of VitaShell's FTP server: python3 tools/test_vita.py"""

import contextlib
import ftplib
import io
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vita  # noqa: E402


class FakeVitaShell:
    """The calls vita.py makes, on a dict of {path: bytes}, with folders implied by the paths"""

    def __init__(self, files):
        self.files = dict(files)
        self.folders = {"/ux0:", "/ur0:"}
        for path in self.files:
            self.add_parents(path)
        self.current = "/"

    def add_parents(self, path):
        parts = path.split("/")
        for i in range(2, len(parts)):
            self.folders.add("/".join(parts[:i]))

    def cwd(self, folder):
        if folder not in self.folders:
            raise ftplib.error_perm("550 no such folder")
        self.current = folder

    def retrlines(self, command, callback):
        assert command == "LIST"
        prefix = self.current + "/"
        names = set()
        for folder in self.folders:
            if folder.startswith(prefix) and "/" not in folder[len(prefix):]:
                callback(f"drwxrwxrwx 1 0 0 0 Jan 1 2026 {folder[len(prefix):]}")
                names.add(folder)
        for path, data in self.files.items():
            if path.startswith(prefix) and "/" not in path[len(prefix):]:
                callback(f"-rw-rw-rw- 1 0 0 {len(data)} Jan 1 2026 {path[len(prefix):]}")

    def retrbinary(self, command, callback):
        path = self.current + "/" + command.split(" ", 1)[1]
        if path not in self.files:
            raise ftplib.error_perm("550 no such file")
        callback(self.files[path])

    def storbinary(self, command, file):
        path = self.current + "/" + command.split(" ", 1)[1]
        self.files[path] = file.read()

    def mkd(self, path):
        if path in self.folders:
            raise ftplib.error_perm("550 exists")
        self.folders.add(path)

    def delete(self, name):
        del self.files[self.current + "/" + name]

    def rmd(self, path):
        if any(other.startswith(path + "/") for other in list(self.files) + list(self.folders)):
            raise ftplib.error_perm("550 not empty")
        self.folders.discard(path)


def sfo(values):
    """A PARAM.SFO with string values"""
    keys, data, entries = b"", b"", b""
    for key, value in values.items():
        raw = value.encode() + b"\0"
        entries += struct.pack("<HHIII", len(keys), 0x0204, len(raw), len(raw), len(data))
        keys += key.encode() + b"\0"
        data += raw
    keys_at = 20 + len(entries)
    while (keys_at + len(keys)) % 4:
        keys += b"\0"
    values_at = keys_at + len(keys)
    return b"\0PSF" + struct.pack("<IIII", 0x101, keys_at, values_at, len(values)) + entries + keys + data


def elf(name, nid):
    """A minimal 32-bit ELF with one segment whose module info the entry point names"""
    info = struct.pack("<HH", 0, 0x0101) + name.encode().ljust(27, b"\0") + b"\x02"
    info += struct.pack("<IIIII", 0, 0, 0, 0, 0) + struct.pack("<I", nid)
    info = info.ljust(0x5c, b"\0")
    program_headers = 52
    segment_at = program_headers + 32
    header = b"\x7fELF\x01\x01\x01" + b"\0" * 9
    header += struct.pack("<HHIIIIIHHHHHH", 0xFE04, 40, 1, 0, program_headers, 0, 0, 52, 32, 1, 0, 0, 0)
    segment = struct.pack("<8I", 1, segment_at, 0, 0, len(info), len(info), 5, 16)
    return header + segment + info


CONFIG_TXT = "# taiHEN config\n*KERNEL\nur0:tai/nonpdrm.skprx\n*main\nux0:tai/menu.suprx\n"


class ConfigText(unittest.TestCase):
    def test_add_creates_sections(self):
        text = vita.add_plugin(CONFIG_TXT, ["PCSF00021", "PCSA00017"])
        self.assertTrue(text.startswith(CONFIG_TXT))
        self.assertIn("*PCSF00021\nur0:tai/patchwork.suprx\n", text)
        self.assertIn("*PCSA00017\nur0:tai/patchwork.suprx\n", text)

    def test_add_is_idempotent(self):
        once = vita.add_plugin(CONFIG_TXT, ["PCSF00021"])
        self.assertEqual(vita.add_plugin(once, ["PCSF00021"]), once)

    def test_add_into_existing_section_keeps_other_plugins(self):
        text = CONFIG_TXT + "*PCSF00021\nux0:tai/other.suprx\nur0:tai/Patchwork.suprx\n"
        changed = vita.add_plugin(text, ["PCSF00021"])
        self.assertIn("*PCSF00021\nur0:tai/patchwork.suprx\nux0:tai/other.suprx\n", changed)
        self.assertNotIn("Patchwork.suprx", changed)

    def test_crlf_kept(self):
        text = CONFIG_TXT.replace("\n", "\r\n")
        changed = vita.add_plugin(text, ["PCSF00021"])
        self.assertNotIn("\n", changed.replace("\r\n", ""))

    def test_remove_undoes_add(self):
        added = vita.add_plugin(CONFIG_TXT, sorted(vita.TITLES))
        self.assertEqual(vita.remove_plugin(added), CONFIG_TXT)

    def test_remove_keeps_sections_with_other_plugins(self):
        text = CONFIG_TXT + "*PCSF00021\nur0:tai/patchwork.suprx\nux0:tai/other.suprx\n"
        self.assertEqual(vita.remove_plugin(text), CONFIG_TXT + "*PCSF00021\nux0:tai/other.suprx\n")

    def test_remove_leaves_other_sections(self):
        text = CONFIG_TXT + "*PCSB00000\n"
        self.assertEqual(vita.remove_plugin(text), text)


class Parsing(unittest.TestCase):
    def test_sfo(self):
        values = vita.sfo_values(sfo({"APP_VER": "01.05", "TITLE_ID": "PCSF00021"}))
        self.assertEqual(values, {"APP_VER": "01.05", "TITLE_ID": "PCSF00021"})

    def test_sfo_not_there(self):
        self.assertEqual(vita.sfo_values(None), {})

    def test_module_info(self):
        self.assertEqual(vita.module_info(elf("LittleBigPlanet", 0x12345678)), ("LittleBigPlanet", 0x12345678))

    def test_encrypted_refused(self):
        with self.assertRaises(ValueError):
            vita.module_info(b"SCE\0" + b"\0" * 200)


class Commands(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.saved = vita.ROOT, vita.FETCHED, vita.DUMPS
        vita.ROOT = self.folder.name
        vita.FETCHED = os.path.join(self.folder.name, "fetched")
        vita.DUMPS = os.path.join(self.folder.name, "dumps")
        self.suprx = os.path.join(self.folder.name, "patchwork.suprx")
        with open(self.suprx, "wb") as file:
            file.write(b"SCE\0plugin")

    def tearDown(self):
        vita.ROOT, vita.FETCHED, vita.DUMPS = self.saved
        self.folder.cleanup()

    def run_quietly(self, function, *arguments):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            function(*arguments)
        return output.getvalue()

    def test_install_then_uninstall(self):
        ftp = FakeVitaShell({"/ur0:/tai/config.txt": CONFIG_TXT.encode()})
        self.run_quietly(vita.install, ftp, self.suprx, ["PCSF00021"])
        self.assertEqual(ftp.files["/ur0:/tai/patchwork.suprx"], b"SCE\0plugin")
        self.assertIn(b"*PCSF00021\nur0:tai/patchwork.suprx", ftp.files["/ur0:/tai/config.txt"])
        self.assertEqual(len(os.listdir(vita.FETCHED)), 1)  # the backup

        self.run_quietly(vita.uninstall, ftp)
        self.assertNotIn("/ur0:/tai/patchwork.suprx", ftp.files)
        self.assertEqual(ftp.files["/ur0:/tai/config.txt"], CONFIG_TXT.encode())

    def test_install_edits_the_config_taihen_reads(self):
        ftp = FakeVitaShell({"/ux0:/tai/config.txt": CONFIG_TXT.encode(), "/ur0:/tai/config.txt": b"*KERNEL\n"})
        self.run_quietly(vita.install, ftp, self.suprx, ["PCSF00021"])
        self.assertIn(b"*PCSF00021", ftp.files["/ux0:/tai/config.txt"])
        self.assertEqual(ftp.files["/ur0:/tai/config.txt"], b"*KERNEL\n")

    def test_install_defaults_to_the_games_on_the_vita(self):
        ftp = FakeVitaShell({
            "/ur0:/tai/config.txt": CONFIG_TXT.encode(),
            "/ux0:/app/PCSA00017/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
            # A game card in the slot, updated
            "/gro0:/app/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
            "/ux0:/patch/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.11"}),
            # An update left behind for a game that's gone isn't the game
            "/ux0:/patch/PCSC00013/sce_sys/param.sfo": sfo({"APP_VER": "01.05"}),
        })
        self.run_quietly(vita.install, ftp, self.suprx)
        config = ftp.files["/ur0:/tai/config.txt"].decode()
        self.assertIn("*PCSA00017\nur0:tai/patchwork.suprx", config)
        self.assertIn("*PCSF00021\nur0:tai/patchwork.suprx", config)
        for title in ("PCSC00013", "PCSD00006", "PCSF00516", "PCSA00549"):
            self.assertNotIn(title, config)

    def test_install_without_games_changes_nothing(self):
        ftp = FakeVitaShell({"/ur0:/tai/config.txt": CONFIG_TXT.encode()})
        with self.assertRaises(SystemExit):
            self.run_quietly(vita.install, ftp, self.suprx)
        self.assertEqual(ftp.files["/ur0:/tai/config.txt"], CONFIG_TXT.encode())
        self.assertNotIn("/ur0:/tai/patchwork.suprx", ftp.files)

    def test_status_game_card(self):
        ftp = FakeVitaShell({
            "/ur0:/tai/config.txt": CONFIG_TXT.encode(),
            "/gro0:/app/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
            "/ux0:/patch/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.11"}),
        })
        output = self.run_quietly(vita.status, ftp)
        self.assertIn("PCSF00021 Europe: game card, version 01.11 (updated)", output)

    def write_config(self):
        local = os.path.join(self.folder.name, "patchwork.yaml")
        with open(local, "w") as file:
            file.write('[patchwork]\nserver_url = "http://example"\n')
        return local

    def test_config_upload_goes_to_repatch_for_the_games_on_the_vita(self):
        ftp = FakeVitaShell({
            "/ur0:/tai/config.txt": (CONFIG_TXT + "*KERNEL\nur0:tai/repatch.skprx\n").encode(),
            "/ux0:/app/PCSA00017/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
            "/gro0:/app/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
        })
        output = self.run_quietly(vita.config, ftp, self.write_config())
        expected = b'[patchwork]\nserver_url = "http://example"\n'
        self.assertEqual(ftp.files["/ux0:/rePatch/PCSA00017/patchwork.yaml"], expected)
        self.assertEqual(ftp.files["/ux0:/rePatch/PCSF00021/patchwork.yaml"], expected)
        self.assertEqual(len([path for path in ftp.files if path.startswith("/ux0:/rePatch/")]), 2)
        self.assertNotIn("isn't in taiHEN's config.txt", output)

    def test_config_upload_for_titles_warns_without_repatch(self):
        ftp = FakeVitaShell({"/ur0:/tai/config.txt": CONFIG_TXT.encode()})
        output = self.run_quietly(vita.config, ftp, self.write_config(), ["PCSD00006"])
        self.assertIn("/ux0:/rePatch/PCSD00006/patchwork.yaml", ftp.files)
        self.assertIn("rePatch isn't in taiHEN's config.txt", output)

    def test_uninstall_removes_configs_but_not_other_mods(self):
        ftp = FakeVitaShell({
            "/ur0:/tai/config.txt": vita.add_plugin(CONFIG_TXT, ["PCSA00017", "PCSF00021"]).encode(),
            "/ur0:/tai/patchwork.suprx": b"x",
            "/ux0:/rePatch/PCSA00017/patchwork.yaml": b"a",
            "/ux0:/rePatch/PCSF00021/patchwork.yaml": b"b",
            "/ux0:/rePatch/PCSF00021/other_mod.bin": b"c",
        })
        self.run_quietly(vita.uninstall, ftp)
        self.assertNotIn("/ux0:/rePatch/PCSA00017/patchwork.yaml", ftp.files)
        self.assertNotIn("/ux0:/rePatch/PCSA00017", ftp.folders)
        self.assertNotIn("/ux0:/rePatch/PCSF00021/patchwork.yaml", ftp.files)
        self.assertIn("/ux0:/rePatch/PCSF00021/other_mod.bin", ftp.files)

    def test_has_repatch(self):
        self.assertTrue(vita.has_repatch("*KERNEL\r\nur0:tai/rePatch.skprx\r\n"))
        self.assertFalse(vita.has_repatch("*KERNEL\n#ur0:tai/repatch.skprx\n"))
        self.assertFalse(vita.has_repatch(CONFIG_TXT))

    def test_eboots(self):
        ftp = FakeVitaShell({
            "/ux0:/FAGDec/patch/PCSF00021/eboot.bin.elf": elf("LittleBigPlanet", 0xCAFEF00D),
            "/ux0:/FAGDec/app/PCSB00000/eboot.bin.elf": elf("Other", 1),
            "/ux0:/app/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
            "/ux0:/patch/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.11"}),
        })
        output = self.run_quietly(vita.eboots, ftp)
        local = os.path.join(vita.DUMPS, "PCSF00021", "patch", "PCSF00021", "eboot.bin.elf")
        self.assertTrue(os.path.isfile(local))
        self.assertFalse(os.path.exists(os.path.join(vita.DUMPS, "PCSB00000")))
        self.assertIn("NID 0xcafef00d", output)
        self.assertIn("version 01.11 (updated)", output)

    def test_status(self):
        ftp = FakeVitaShell({
            "/ur0:/tai/config.txt": vita.add_plugin(CONFIG_TXT, ["PCSF00021"]).encode(),
            "/ur0:/tai/patchwork.suprx": b"x",
            "/ux0:/app/PCSF00021/sce_sys/param.sfo": sfo({"APP_VER": "01.00"}),
        })
        output = self.run_quietly(vita.status, ftp)
        self.assertIn("/ur0:/tai/patchwork.suprx: installed", output)
        self.assertIn("PCSF00021 Europe: installed, version 01.00, listed in config.txt, "
                      "no config (tools/vita.py config FILE)", output)
        self.assertIn("rePatch: not in config.txt", output)
        self.assertIn("PCSA00017 North America: not installed", output)


class Listen(unittest.TestCase):
    def test_is_wanted(self):
        self.assertTrue(vita.is_wanted("patchwork: config: reading app0:patchwork.yaml"))
        self.assertTrue(vita.is_wanted("vitals-http: [145706 ms] handshake ok host=example"))
        self.assertTrue(vita.is_wanted("  vitals-boot: [4277 ms] module loaded"))
        self.assertFalse(vita.is_wanted("[SceShell] some other module"))
        self.assertFalse(vita.is_wanted("a line about patchwork: not ours"))

    def test_relay_saves_everything_and_shows_ours(self):
        stream = io.BytesIO(b"patchwork: Hooking functions...\r\nnoise\nvitals-dns: query\npartial")
        shown, saved = [], []
        vita.relay(stream, shown.append, saved.append)
        self.assertEqual(shown, ["patchwork: Hooking functions...", "vitals-dns: query"])
        self.assertEqual(saved, ["patchwork: Hooking functions...", "noise", "vitals-dns: query", "partial"])

    def test_relay_all(self):
        shown = []
        vita.relay(io.BytesIO(b"noise\n"), shown.append, lambda line: None, show_all=True)
        self.assertEqual(shown, ["noise"])


if __name__ == "__main__":
    unittest.main()
