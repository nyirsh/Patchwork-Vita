# Patchwork-vita

A PSVita user plugin to patch various functions of LittleBigPlanet PSVita

## PSP

PSP is supported in the upstream project, [Allefresher](https://github.com/LittleBigRefresh/Allefresher).
As PSP doesn't have P2P multiplayer it's out of the scope of this project.

## Installation

Download the latest version from the releases page,
copy `Patchwork.suprx` to the `ur0:tai` folder, then add it to `ur0:config.txt` for your LBP Vita title ID, e.g.

```
*PCSF00021
ur0:tai/Patchwork.suprx
```

Open LBP Vita and have fun!

## Building from Source

You need [VitaSDK](https://vitasdk.org) (`VITASDK` set) and the `badtoml` submodule
(`git clone --recursive`, or `git submodule update --init`):

```
cmake -S . -B build
make -C build
```

This builds `build/patchwork.suprx`.

The config loader and the list of supported builds have tests that run on your computer, with no
Vita or VitaSDK: only a C compiler. `tests/stubs` stands in for the Vita's system functions.

```
tests/run.sh
```

## Supported games

The plugin hooks functions at fixed places in the game's code, so it only patches the builds listed in
[src/builds.c](src/builds.c). It recognises a build by its module NID (or, while that isn't recorded,
by its title ID), and leaves any other game alone. At every start it logs the game's title ID and NID.

| Title ID  | Release                                  | Supported |
| --------- | ---------------------------------------- | --------- |
| PCSF00021 | Europe                                   | yes       |
| PCSA00017 | North America                            | yes       |
| PCSC00013 | Japan                                    | yes       |
| PCSD00006 | Asia                                     | yes       |
| PCSF00516 | Europe, Marvel Super Hero Edition        | yes       |
| PCSA00549 | North America, Marvel Super Hero Edition | yes       |

To add one, decrypt its eboot.bin with FAGDec (the update's, when it has one), find the same
functions as in a supported build, and add its NID and offsets to `src/builds.c`.

## Working with a Vita

`tools/vita.py` talks to a Vita over VitaShell's FTP server (SELECT in VitaShell). Put the Vita's
address in `.env` (`cp .env.example .env`), then:

```
python3 tools/vita.py status          # config.txt, the plugin, and the LBP releases installed
python3 tools/vita.py install         # build/patchwork.suprx into ur0:tai, listed for the LBP releases on the Vita
python3 tools/vita.py config my.yaml  # upload the plugin's config into ux0:rePatch/<title>/ for each LBP release
python3 tools/vita.py listen          # catlog's TTY on port 9999, showing only Patchwork's and vitals' lines
python3 tools/vita.py eboots          # copy FAGDec's decrypted LBP eboots into dumps/, with their NIDs
python3 tools/vita.py uninstall       # take the plugin out of config.txt and delete it
```

`python3 tools/vita.py --help` has the details. A change to taiHEN's config.txt applies after a
reboot, and it's backed up into `fetched/` first. `dumps/` and `fetched/` aren't committed: they
hold Sony's code and logs. The tool's tests run without a Vita: `python3 tools/test_vita.py`.

## Versions

`VERSION` holds the version of both the plugin and the app, as MAJOR.MINOR (`1.0`). The plugin
sends it in its user agent (`PatchworkLBPV 1.0`), which servers check, and the app shows it, puts it
in its PARAM.SFO (`01.00`), and compares it with the installed plugin's: when they differ, its first
menu item is "Update plugin" (v1.0 -> v1.1). To release, change `VERSION` and tag the commit `v` and the same
version (`v1.1`).
