#!/usr/bin/env python3
"""Works with a PS Vita over FTP (VitaShell's server: press SELECT in VitaShell to start it).

    tools/vita.py status              what's on the Vita: taiHEN's config.txt, the plugin and rePatch,
                                      and which LittleBigPlanet releases are installed, with their configs
    tools/vita.py install [SUPRX]     uploads the plugin (build/patchwork.suprx by default) to
                                      ur0:tai/patchwork.suprx and lists it in taiHEN's config.txt for
                                      the LittleBigPlanet releases on the Vita (--titles to pick)
    tools/vita.py uninstall           takes it out of config.txt and deletes ur0:tai/patchwork.suprx
    tools/vita.py config [FILE]       uploads FILE as the plugin's config for the LittleBigPlanet releases
                                      on the Vita (--titles to pick), into ux0:rePatch/<title>/; with no
                                      FILE, prints each one's
    tools/vita.py listen [--port N]   receives the Vita's TTY over the network, as catlog sends it (9999
                                      by default), and prints Patchwork's and vitals' lines (--all for
                                      every line). Everything is saved into fetched/ as well
    tools/vita.py eboots              copies the decrypted eboots FAGDec wrote (ux0:FAGDec) into dumps/,
                                      and prints each one's module NID
    tools/vita.py nid ELF...          prints the module NID of decrypted eboots on this machine

The Vita's address is VITA_HOST (and VITA_PORT, 1337 by default), from the environment or from .env at
the top of the repository: cp .env.example .env.

Games can't open files in ux0:data, so the plugin reads its config from the game's own folder
(app0:patchwork.yaml). rePatch, a kernel plugin, lays ux0:rePatch/<title>/ over that folder, so
the config goes there, one copy per release. Games can't write files there either, so the plugin's
log only goes to the TTY: tools/vita.py listen shows it.

config.txt changes take effect at the next reboot; replacing the plugin itself, at the next start of
the game. config.txt is backed up into fetched/ before every change. What's copied off the Vita goes
into fetched/ and dumps/, which aren't committed: dumps/ holds Sony's code, and the TTY logs can hold
your lobby password."""

import argparse
import datetime
import ftplib
import io
import os
import re
import signal
import socketserver
import struct
import sys
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FETCHED = os.path.join(ROOT, "fetched")
DUMPS = os.path.join(ROOT, "dumps")
DEFAULT_SUPRX = os.path.join(ROOT, "build", "patchwork.suprx")

# VitaShell's FTP server shows each device as a folder at the top, named with its colon
PLUGIN = "/ur0:/tai/patchwork.suprx"
PLUGIN_LINE = "ur0:tai/patchwork.suprx"
# taiHEN reads ux0:tai/config.txt when it's there, and ur0:tai/config.txt otherwise
TAI_CONFIGS = ("/ux0:/tai/config.txt", "/ur0:/tai/config.txt")
# What the plugin reads as app0:patchwork.yaml, through rePatch
REPATCH = "/ux0:/rePatch"
CONFIG_NAME = "patchwork.yaml"
FAGDEC = "/ux0:/FAGDec"

# Lines on the TTY from the Patchwork plugin (PW_PRINTF in src/clib.h) and from vitals' modules
WANTED_LINE = re.compile(r"\s*(patchwork:|vitals-[\w-]+:)")
DEFAULT_LISTEN_PORT = 9999

# Every release of LittleBigPlanet PS Vita (src/builds.c)
TITLES = {
    "PCSC00013": "Japan",
    "PCSA00017": "North America",
    "PCSD00006": "Asia",
    "PCSF00021": "Europe",
    "PCSF00516": "Europe, Marvel Super Hero Edition",
    "PCSA00549": "North America, Marvel Super Hero Edition",
}


# ---- settings and connecting ----

def load_env():
    """.env's KEY=VALUE lines into the environment, where they aren't set already"""
    try:
        with open(os.path.join(ROOT, ".env"), encoding="utf-8") as env:
            lines = env.read().splitlines()
    except FileNotFoundError:
        return
    for line in lines:
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.removeprefix("export ").strip()
        if not os.environ.get(key):
            os.environ[key] = value.strip().strip("'\"")


def connect():
    host = os.environ.get("VITA_HOST", "")
    if not host:
        sys.exit("VITA_HOST isn't set: put the Vita's address in .env (cp .env.example .env)")
    port = int(os.environ.get("VITA_PORT", "1337"))
    ftp = ftplib.FTP(encoding="latin1")
    try:
        ftp.connect(host, port, timeout=30)
    except OSError as error:
        sys.exit(f"{host}:{port}: {error} (is VitaShell's FTP server on? SELECT in VitaShell starts it)")
    ftp.login()
    return ftp


# ---- files on the Vita ----

def listing(ftp, folder):
    """({file: size}, [folders]) in folder, or None when it isn't there. VitaShell answers LIST as
    ls -l does: the name is the ninth field, and a folder's line starts with d"""
    lines = []
    try:
        ftp.cwd(folder)
        ftp.retrlines("LIST", lines.append)
    except ftplib.error_perm:
        return None
    files, folders = {}, []
    for line in lines:
        fields = line.split(None, 8)
        if len(fields) < 9 or fields[8] in (".", ".."):
            continue
        if line.startswith("d"):
            folders.append(fields[8])
        else:
            try:
                files[fields[8]] = int(fields[4])
            except ValueError:
                files[fields[8]] = None
    return files, folders


def read(ftp, path):
    """The file at path, or None when it isn't there"""
    folder, name = path.rsplit("/", 1)
    data = io.BytesIO()
    try:
        ftp.cwd(folder)
        ftp.retrbinary("RETR " + name, data.write)
    except ftplib.error_perm:
        return None
    return data.getvalue()


def write(ftp, path, data):
    folder, name = path.rsplit("/", 1)
    ftp.cwd(folder)
    ftp.storbinary("STOR " + name, io.BytesIO(data))


def exists(ftp, path):
    folder, name = path.rsplit("/", 1)
    found = listing(ftp, folder)
    return found is not None and name in found[0]


def make_directory(ftp, path):
    try:
        ftp.mkd(path)
    except ftplib.error_perm:
        pass  # already there


def save(data, folder, name):
    os.makedirs(folder, exist_ok=True)
    local = os.path.join(folder, name)
    with open(local, "wb") as file:
        file.write(data)
    return local


# ---- taiHEN's config.txt ----

def active_tai_config(ftp):
    """(path, its text) of the config.txt taiHEN reads"""
    for path in TAI_CONFIGS:
        data = read(ftp, path)
        if data is not None:
            return path, data.decode("latin1")
    sys.exit("No taiHEN config.txt in ux0:tai or ur0:tai: is HENkaku/taiHEN installed?")


def has_repatch(text):
    """Whether taiHEN's config.txt loads rePatch"""
    return any(line.strip().lower().endswith("/repatch.skprx") and not line.strip().startswith("#")
               for line in text.splitlines())


def repatch_config(title):
    return f"{REPATCH}/{title}/{CONFIG_NAME}"


def is_our_line(line):
    return line.strip().lower().endswith("/patchwork.suprx")


def add_plugin(text, titles):
    """config.txt's text with the plugin listed under each title's section, adding the sections that
    aren't there. Everything else stays as it was"""
    newline = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()
    for title in titles:
        header = "*" + title
        if header in (line.strip() for line in lines):
            start = next(i for i, line in enumerate(lines) if line.strip() == header)
            end = start + 1
            while end < len(lines) and not lines[end].strip().startswith("*"):
                end += 1
            section = lines[start + 1:end]
            if not any(line.strip() == PLUGIN_LINE for line in section):
                # An older install's line (as Patchwork.suprx) gives way to this one
                section = [line for line in section if not is_our_line(line)]
                lines[start + 1:end] = [PLUGIN_LINE] + section
        else:
            if lines and lines[-1].strip():
                lines.append("")
            lines += [header, PLUGIN_LINE]
    return newline.join(lines) + newline


def remove_plugin(text):
    """config.txt's text without the plugin, and without the LittleBigPlanet sections that held only it"""
    newline = "\r\n" if "\r\n" in text else "\n"
    lines = [line for line in text.splitlines() if not is_our_line(line)]
    kept = []
    for i, line in enumerate(lines):
        if line.strip().startswith("*") and line.strip()[1:] in TITLES:
            rest = lines[i + 1:]
            following = next((other for other in rest if other.strip()), "*")
            if following.strip().startswith("*"):
                continue  # an empty LittleBigPlanet section
        kept.append(line)
    while kept and not kept[-1].strip():
        kept.pop()
    return newline.join(kept) + newline


def change_tai_config(ftp, change):
    path, text = active_tai_config(ftp)
    changed = change(text)
    if changed == text:
        print(f"{path}: nothing to change")
        return False
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup = save(text.encode("latin1"), FETCHED, f"config.txt.{stamp}")
    write(ftp, path, changed.encode("latin1"))
    print(f"{path}: updated (the old one is in {os.path.relpath(backup, ROOT)})")
    return True


# ---- PARAM.SFO and decrypted eboots ----

def sfo_values(data):
    """A PARAM.SFO's keys and values"""
    if data is None or len(data) < 20 or data[:4] != b"\0PSF":
        return {}
    keys_at, values_at, count = struct.unpack_from("<III", data, 8)
    values = {}
    for i in range(count):
        key_offset, kind, length, _, value_offset = struct.unpack_from("<HHIII", data, 20 + i * 16)
        key = data[keys_at + key_offset:data.index(b"\0", keys_at + key_offset)].decode("latin1")
        raw = data[values_at + value_offset:values_at + value_offset + length]
        values[key] = struct.unpack("<I", raw)[0] if kind == 0x0404 else raw.rstrip(b"\0").decode("utf-8", "replace")
    return values


def module_info(data):
    """(name, NID) of a decrypted Vita module (a plain ELF, as FAGDec writes it). The ELF's entry
    point holds where its module info is: the segment in its top two bits, the offset in the rest"""
    if data[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("not a decrypted eboot (no plain ELF header): decrypt it with FAGDec first")
    entry, program_headers = struct.unpack_from("<II", data, 24)
    entry_size, count = struct.unpack_from("<HH", data, 42)
    segment = entry >> 30
    if segment >= count:
        raise ValueError("its entry point names no segment")
    _, offset, _, _, size, *_ = struct.unpack_from("<8I", data, program_headers + segment * entry_size)
    info = data[offset + (entry & 0x3fffffff):offset + size][:0x5c]
    if len(info) < 0x38:
        raise ValueError("its module info is cut short")
    name = info[4:31].split(b"\0", 1)[0].decode("latin1")
    return name, struct.unpack_from("<I", info, 0x34)[0]


def describe_eboot(path):
    with open(path, "rb") as file:
        data = file.read()
    try:
        name, nid = module_info(data)
        return f"module {name}, NID 0x{nid:08x}"
    except (ValueError, struct.error) as error:
        return f"can't read: {error}"


def installed_games(ftp):
    """{title: (where, version, updated)} for each LittleBigPlanet release on the Vita: installed in
    ux0:app, or on the game card in the slot (gro0:app). An update in ux0:patch sets the version"""
    games = {}
    for title in TITLES:
        for where in ("ux0", "gro0"):
            app = sfo_values(read(ftp, f"/{where}:/app/{title}/sce_sys/param.sfo"))
            if app:
                break
        else:
            continue
        patch = sfo_values(read(ftp, f"/ux0:/patch/{title}/sce_sys/param.sfo"))
        version = patch.get("APP_VER") or app.get("APP_VER", "?")
        games[title] = ("game card" if where == "gro0" else "installed", version, bool(patch))
    return games


# ---- commands ----

def status(ftp):
    path, text = active_tai_config(ftp)
    print(f"{path} (taiHEN's):")
    for line in text.splitlines():
        print(f"  {line}{'    <- Patchwork' if is_our_line(line) else ''}")
    for other in TAI_CONFIGS:
        if other != path and exists(ftp, other):
            print(f"{other}: there too, but taiHEN reads {path}")
    print()
    print(f"{PLUGIN}: {'installed' if exists(ftp, PLUGIN) else 'missing'}")
    print(f"rePatch: {'in config.txt' if has_repatch(text) else 'not in config.txt: the plugin cannot read its config'}")
    print()
    print("LittleBigPlanet PS Vita:")
    games = installed_games(ftp)
    for title, region in TITLES.items():
        if title in games:
            where, version, updated = games[title]
            state = f"{where}, version {version}" + (" (updated)" if updated else "")
        else:
            state = "not installed"
        listed = f"*{title}" in (line.strip() for line in text.splitlines())
        notes = [state]
        if listed:
            notes.append("listed in config.txt")
        if exists(ftp, repatch_config(title)):
            notes.append("config in ux0:rePatch")
        elif title in games:
            notes.append("no config (tools/vita.py config FILE)")
        print(f"  {title} {region}: {', '.join(notes)}")


def install(ftp, source, titles=None):
    """The plugin into ur0:tai, listed in config.txt for titles, or else for every LittleBigPlanet
    release on the Vita"""
    if not os.path.isfile(source):
        sys.exit(f"{source} is missing: build the plugin first (cmake -S . -B build && make -C build)")
    if titles is None:
        games = installed_games(ftp)
        if not games:
            sys.exit("No LittleBigPlanet release is installed on the Vita (nor on a game card in it): "
                     "install one, or name the ones to list with --titles")
        titles = sorted(games)
        print("For " + ", ".join(f"{title} ({TITLES[title]})" for title in titles))
    make_directory(ftp, "/ur0:/tai")
    with open(source, "rb") as file:
        write(ftp, PLUGIN, file.read())
    print(f"{os.path.relpath(source, ROOT)} -> {PLUGIN} ({os.path.getsize(source)} bytes)")
    if change_tai_config(ftp, lambda text: add_plugin(text, titles)):
        print("Reboot the Vita for taiHEN to load it.")
    else:
        print("Start the game again to load the new plugin.")
    missing = [title for title in titles if not exists(ftp, repatch_config(title))]
    if missing:
        print(f"No config for {', '.join(missing)} yet: upload one with tools/vita.py config FILE.")


def uninstall(ftp):
    change_tai_config(ftp, remove_plugin)
    if exists(ftp, PLUGIN):
        folder, name = PLUGIN.rsplit("/", 1)
        ftp.cwd(folder)
        ftp.delete(name)
        print(f"{PLUGIN}: deleted")
    else:
        print(f"{PLUGIN}: already gone")
    for title in TITLES:
        path = repatch_config(title)
        if not exists(ftp, path):
            continue
        folder, name = path.rsplit("/", 1)
        ftp.cwd(folder)
        ftp.delete(name)
        print(f"{path}: deleted")
        # The title's rePatch folder only goes if nothing else is in it: other mods may use it
        if listing(ftp, folder) == ({}, []):
            ftp.cwd(REPATCH)
            ftp.rmd(folder)
    print("Reboot the Vita for taiHEN to forget the plugin.")


def config(ftp, source, titles=None):
    """FILE as the config of titles, or else of every LittleBigPlanet release on the Vita; with no
    FILE, each one's config"""
    if titles is None:
        titles = sorted(installed_games(ftp))
        if not titles:
            sys.exit("No LittleBigPlanet release is installed on the Vita (nor on a game card in it): "
                     "install one, or name the ones to use with --titles")
    if source is None:
        for title in titles:
            data = read(ftp, repatch_config(title))
            print(f"-- {repatch_config(title)}: {'not there' if data is None else f'{len(data)} bytes'}")
            if data is not None:
                sys.stdout.write(data.decode("utf-8", "replace"))
        return
    with open(source, "rb") as file:
        data = file.read()
    make_directory(ftp, REPATCH)
    for title in titles:
        make_directory(ftp, f"{REPATCH}/{title}")
        write(ftp, repatch_config(title), data)
        print(f"{source} -> {repatch_config(title)} ({len(data)} bytes)")
    print("It's read when the game starts.")
    _, text = active_tai_config(ftp)
    if not has_repatch(text):
        print("rePatch isn't in taiHEN's config.txt: install it, or the game won't see this file.")


def is_wanted(line):
    return WANTED_LINE.match(line) is not None


def relay(stream, show, save_line, show_all=False):
    """Each line of stream (bytes) to save_line, and the wanted ones (or all) to show"""
    for raw in stream:
        line = raw.decode("utf-8", "replace").rstrip("\r\n")
        save_line(line)
        if show_all or is_wanted(line):
            show(line)


def listen(port, show_all=False):
    """A TCP server for catlog (like nc -kl PORT): any number of connections, one after another or at
    once, until Ctrl-C"""
    os.makedirs(FETCHED, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    path = os.path.join(FETCHED, f"tty-{stamp}.log")
    lock = threading.Lock()
    saved = open(path, "a", encoding="utf-8")

    def save_line(line):
        with lock:
            saved.write(line + "\n")
            saved.flush()

    def show(line):
        with lock:
            print(f"{datetime.datetime.now():%H:%M:%S} {line}", flush=True)

    class Handler(socketserver.StreamRequestHandler):
        def handle(self):
            save_line(f"-- connection from {self.client_address[0]}")
            relay(self.rfile, show, save_line, show_all)

    class Server(socketserver.ThreadingTCPServer):
        allow_reuse_address = True
        daemon_threads = True

    try:
        server = Server(("", port), Handler)
    except OSError as error:
        sys.exit(f"Can't listen on port {port}: {error} (is nc or another listener still running?)")
    print(f"Listening on port {port}, for catlog on the Vita. "
          f"{'Every line' if show_all else 'Patchwork and vitals lines'} below; everything goes into "
          f"{os.path.relpath(path, ROOT)}. Ctrl-C stops.", flush=True)
    # kill stops it as cleanly as Ctrl-C
    signal.signal(signal.SIGTERM, lambda *_: (_ for _ in ()).throw(KeyboardInterrupt))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()
    finally:
        server.server_close()
        saved.close()
        print(f"Saved as {os.path.relpath(path, ROOT)}")


def eboots(ftp):
    """Every file under ux0:FAGDec in a folder named for a LittleBigPlanet release, copied into
    dumps/<title>/ with its path under ux0:FAGDec, as FAGDec lays them out"""
    if listing(ftp, FAGDEC) is None:
        sys.exit(f"{FAGDEC}: not there. Decrypt the game's eboot.bin with FAGDec first (the update's, "
                 "from ux0:patch, when it has one).")
    copied = []

    def walk(folder, title):
        found = listing(ftp, folder)
        if found is None:
            return
        files, folders = found
        if title is not None:
            for name in sorted(files):
                remote = f"{folder}/{name}"
                relative = remote[len(FAGDEC) + 1:]
                local = os.path.join(DUMPS, title, *relative.split("/"))
                os.makedirs(os.path.dirname(local), exist_ok=True)
                ftp.cwd(folder)
                with open(local, "wb") as out:
                    ftp.retrbinary("RETR " + name, out.write)
                copied.append((remote, local))
        for name in sorted(folders):
            walk(f"{folder}/{name}", title or (name if name in TITLES else None))

    walk(FAGDEC, None)
    if not copied:
        print(f"Nothing for LittleBigPlanet in {FAGDEC}.")
        return
    for remote, local in copied:
        line = f"{remote} -> {os.path.relpath(local, ROOT)}"
        if local.lower().endswith((".elf", "eboot.bin")):
            line += f"  ({describe_eboot(local)})"
        print(line)
    games = installed_games(ftp)
    for title in sorted({os.path.relpath(local, DUMPS).split(os.sep)[0] for _, local in copied}):
        if title in games:
            _, version, updated = games[title]
            print(f"{title} is version {version}{' (updated)' if updated else ''} on the Vita: dump the "
                  f"{'update' if updated else 'game'}'s eboot.bin, the one that runs")


def nid(paths):
    for path in paths:
        print(f"{path}: {describe_eboot(path)}")


def main():
    load_env()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("status")
    command = commands.add_parser("install")
    command.add_argument("suprx", nargs="?", default=DEFAULT_SUPRX)
    command.add_argument("--titles", nargs="+", choices=sorted(TITLES),
                         help="the releases to load it for (by default, the ones on the Vita)")
    commands.add_parser("uninstall")
    command = commands.add_parser("config")
    command.add_argument("file", nargs="?")
    command.add_argument("--titles", nargs="+", choices=sorted(TITLES),
                         help="the releases to use it for (by default, the ones on the Vita)")
    command = commands.add_parser("listen")
    command.add_argument("--port", type=int, default=DEFAULT_LISTEN_PORT)
    command.add_argument("--all", action="store_true", help="print every line, not only Patchwork's and vitals'")
    commands.add_parser("eboots")
    command = commands.add_parser("nid")
    command.add_argument("elf", nargs="+")
    arguments = parser.parse_args()

    if arguments.command == "nid":
        nid(arguments.elf)
        return
    if arguments.command == "listen":
        listen(arguments.port, arguments.all)
        return
    ftp = connect()
    try:
        if arguments.command == "status":
            status(ftp)
        elif arguments.command == "install":
            install(ftp, os.path.abspath(arguments.suprx), arguments.titles)
        elif arguments.command == "uninstall":
            uninstall(ftp)
        elif arguments.command == "config":
            config(ftp, arguments.file, arguments.titles)
        elif arguments.command == "eboots":
            eboots(ftp)
    finally:
        ftp.quit()


if __name__ == "__main__":
    main()
