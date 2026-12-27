#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The player's places for a game's own icon and name, that the Game Creator Companion fills in (companion/Packager.cpp):

  make-res.py ICON.png VERSION OUT-DIR   ->  player.ico, player.rc, game.png, game.desktop

An icon's place is a PNG of a fixed length with a mark in the chunk after its header (padded with dots: a squashfs
leaves blocks of zeros out); a name's, a text of a fixed length."""
import io, struct, sys, zlib
from PIL import Image

SLOTS = {256: 300000, 48: 12000, 32: 6000, 16: 2000}   # as in Packager.cpp

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

def slot(icon, side):
    b = io.BytesIO()
    icon.resize((side, side), Image.LANCZOS).save(b, "PNG", optimize=True)
    png, mark = b.getvalue(), b"FORMA-ICON-SLOT-%d;" % side
    room = SLOTS[side] - len(png) - 12
    assert room >= len(mark), side
    return png[:33] + chunk(b"fgPd", mark + b"." * (room - len(mark))) + png[33:]

icon, version, out = Image.open(sys.argv[1]).convert("RGBA"), sys.argv[2], sys.argv[3]
pngs = {s: slot(icon, s) for s in SLOTS}
head, at, body = struct.pack("<HHH", 0, 1, len(pngs)), 6 + 16 * len(pngs), b""
for s, png in pngs.items():
    head += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(png), at + len(body))
    body += png
open(out + "/player.ico", "wb").write(head + body)
open(out + "/game.png", "wb").write(pngs[256])
open(out + "/game.desktop", "w").write("#FORMA-GAME-DESKTOP-SLOT\n[Desktop Entry]\nType=Application\nName=Game\nExec=AppRun\nIcon=game\nCategories=Game;\n".ljust(4096, "\n"))
name = lambda mark, n: mark.ljust(n - 1, ".")
numbers = ",".join((version.split(".") + ["0"] * 4)[:4])
open(out + "/player.rc", "w").write(f'''GLFW_ICON ICON "player.ico"
1 VERSIONINFO
FILEVERSION {numbers}
PRODUCTVERSION {numbers}
FILEOS 0x4
FILETYPE 0x1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "FileDescription", "{name('@@FORMA-GAME-NAME-0@@', 96)}"
      VALUE "ProductName", "{name('@@FORMA-GAME-NAME-1@@', 96)}"
      VALUE "CompanyName", "{name('@@FORMA-GAME-AUTHOR@@', 96)}"
      VALUE "ProductVersion", "{name('@@FORMA-GAME-VERSION@@', 32)}"
      VALUE "InternalName", "Forma game player {version}"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
1 24 "player.manifest"
''')
open(out + "/player.manifest", "w").write('''<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
<trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false"/></requestedPrivileges></security></trustInfo>
<application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings>
<dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
<dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
<activeCodePage xmlns="http://schemas.microsoft.com/SMI/2019/WindowsSettings">UTF-8</activeCodePage>
</windowsSettings></application></assembly>
''')
