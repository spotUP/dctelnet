# DCTelnet
[![2.0-UP/X2 release](https://img.shields.io/github/v/release/spotUP/dctelnet?include_prereleases&color=orange&label=unofficial%20pre-release)](https://github.com/spotUP/dctelnet/releases)
![AmigaOS 2.0+](https://img.shields.io/badge/AmigaOS-2.0+-blue)
![Motorola CPU 68000+](https://img.shields.io/badge/CPU-68000+-blue)

<!-- BEGIN: synced to Amiga docs by tools/sync_docs.py -->
> **This is DCTelnet 2.0-UP/X2, a special unofficial release.**
> It is built by spotUP from DCTelnet 2.0 by Bruno Frederic,
> with extra features and fixes on top.
> It is not an official DCTelnet release and is not on Aminet.
>
> For the official DCTelnet, go to
> [bruno-frederic/dctelnet](https://github.com/bruno-frederic/dctelnet/releases)
> or [Aminet](https://aminet.net/package/comm/tcp/DCTelnet).
> Please do not report problems found in this build to the official project.
> See [New in 2.0-UP/X2](#new-in-20-upx2-unofficial-release) and
> [New in 2.0-UP/X](#new-in-20-upx-unofficial-release) for what is different.

**DCTelnet** is a Telnet, SSH and Rlogin client for classic **Amiga** computers. It runs on a **7 MHz 68000 with just 2 MB of RAM** and Kickstart 2.0, and scales up to accelerated and RTG systems. For SSH, a faster CPU is recommended.

![DCTelnet screenshot](assets/screenshot.png)

**No external dependencies:** no MUI, ClassAct, ReAction or telser.device required. All required libraries are included in the archive; you only need a TCP/IP stack.

In fullscreen mode, DCTelnet connects to **Internet-accessible BBS systems** and supports **file transfers via ZModem**. It displays Amiga and PC BBSes in ANSI, and Commodore 64 BBSes thanks to its PETSCII mode.

For regular Telnet and SSH sessions, it can also run in a **window on the Workbench**.

<!-- END: synced to Amiga docs by tools/sync_docs.py -->
**[⬇️ Download the latest release](https://github.com/bruno-frederic/dctelnet/releases/latest)** · also available on [Aminet](https://aminet.net/package/comm/tcp/DCTelnet)
<!-- BEGIN: synced to Amiga docs by tools/sync_docs.py -->

---

## 🆕 What's new in 2.0

- **SSH** and **Rlogin** connections
- New **built-in ANSI renderer**
- **PETSCII mode** for Commodore 64 BBSes
- **RTG / 256-colour** support with a palette editor
- **Per-BBS settings**

For the full list of changes, see the [Changelog](docs/CHANGELOG.md) or the [release notes](https://github.com/bruno-frederic/dctelnet/releases).

---

## ⭐ Features

**Connections**
- **Telnet**, **SSH**, **Rlogin** and **raw** TCP connections
- **Multiple simultaneous** connections
- **ZModem** upload & download using XPR libraries
- Address book with username & password entries and **per-BBS settings**

**Terminal emulation**
- New **built-in ANSI renderer**
- **PETSCII mode** for Commodore 64 BBSes
- **Viewdata / Prestel** emulation via XemViewdata library
- Additional terminal emulations via **XEM libraries**

**Display**
- Flexible display modes: fullscreen, windowed on Workbench or minimizable/iconifiable
- User-definable screen modes & fonts
- **RTG / 256-colour** support with a palette editor

**Lightweight & compatible**
- **68000** compatible
- Fast and efficient design: DCTelnet accesses the TCP/IP stack directly
- **No** MUI, ClassAct or ReAction required
- **No** `telser.device` required

### New in 2.0-UP/X2 (unofficial release)

- **RIPscrip** graphics in the built-in renderer, with fonts, icons, mouse
  buttons and hotkeys (Terminal > RIPscrip), also per Address Book entry
- **Kitty and sixel pictures** in the built-in renderer; files that a host sends
  with the iTerm2 file command are saved in the Download Path
- **256-colour and RGB text on 4 and 8-colour screens** and in a window on a
  Workbench of up to 16 colours, through the copper (Amiga chipset and
  Kickstart 3.0; 3 or 4 extra colours in each text row)
- The **Connect** requester takes `user@host`, `host:port` and `user@host:port`
- In PETSCII sessions Send Username, Send Password, the login macro and ARexx
  send the codes of a C64 keyboard
- **Response Time** (Display menu) shows how long the host took to answer a key
- Fixes: a hang on network errors, the mouse in BBS doors, lost notes in long
  ANSI music tunes

### New in 2.0-UP/X (unofficial release)

**Display**
- **Built-in terminal renderer** (default on 68020 and better): ANSI, VT and
  xterm sequences, **UTF-8**, **256-colour and RGB text**, box and block
  characters, window titles and scrollback (Shift+Page Up/Down or the mouse
  wheel). The ibmcon.device and console.device renderers stay available
  (Display > Renderer).
- **RTG and 256-colour AGA** screen modes (Picasso96, CyberGraphX); the 16 ANSI
  colours get their own pens, also on the Workbench
- **Palette editor** for the 16 ANSI colours, with live preview
- Screen font and palette changes apply in place, without closing the screen
- **80 and 132 columns**; the BBS is told the real text area (NAWS) after every
  resize or font change
- **Modern Icons** tool bar, a grey interface on DCTelnet's own screen, and the
  TopazPro font for square-pixel screen modes

**Connections**
- **SSH** through ssh.library, with builds for 68000, 68020, 68040 and 68060
  (the Installer picks the right one) and known host keys
- **Rlogin**, with automatic login on Synchronet
- **Redial, keep alive and connect timeout**

**BBS**
- **PETSCII** for Commodore 64 BBSes: C64 characters built in (no font to
  install), whole-screen case switch, Ctrl and Commodore colour keys
- **ANSI music** by the GW-BASIC PLAY rules, as in SyncTERM
- **iCE Colours** and a Terminal Type choice: Automatic, BBS, Unix or PETSCII
- Cursor position requests get an answer, so BBS animations and countdowns no
  longer stall
- **Per-BBS settings**: each Address Book entry can override the Screen,
  Terminal, Keyboard and Transfer settings and has a comment and a login
  macro; settings changed during a connection can be saved back to the entry
- Import a **SyncTERM phone book** into the Address Book

**Everyday use**
- **Mouse**: select and copy text, paste, mouse reports to the host, bracketed
  paste and the NewMouse wheel
- **Capture to File**, Save Screen, and find text in the Scroll Back (F2)
- **ARexx port** (DCTELNET.1) with CONNECT, SEND, WAITFOR and more; the login
  macro can wait for a text
- Home, End, Page Up, Page Down and Insert keys
- Bell as a flash, a sound or off
- Settings from 1.x versions load with everything kept

---

## 🖥️ Requirements

- Kickstart / Workbench **v2.00 (V36)** or higher
- 2 MB of total RAM required; Fast RAM recommended
- SSH works on a 68000, but an accelerated Amiga is recommended for comfortable SSH sessions
- A TCP/IP stack: **AmiTCP**, **Roadshow**, **Miami**, UAE bsdsocket.library or compatible

**Optional:**

- Kickstart / Workbench **3.0 (V39)** for 256-colour screens, ANSI colours on the Workbench and the palette editor on the Workbench
- **Picasso96** or **CyberGraphX** for RTG screen modes. On a true-colour screen, cybergraphics.library also lets the palette editor recolour the text already on screen.

---

## 📥 Installation

1. Download the DCTelnet package either from Aminet:
   [comm/tcp/DCTelnet](https://aminet.net/package/comm/tcp/DCTelnet)
   or from the [GitHub releases section](https://github.com/bruno-frederic/dctelnet/releases).

2. The DCTelnet archive includes an **Installer** script.
   When available, using the *Installer* tool is the recommended installation method.

---

### Manual installation

On older AmigaOS versions where the *Installer* tool is not present (for example, pre-3.1.4 systems), DCTelnet can be installed **manually**. In this case, copy the required files to their respective system directories:

- `DCTelnet/Devs/ibmcon.device` → `DEVS:`
- Libraries from `DCTelnet/Libs` → `LIBS:`
- Fonts from `DCTelnet/Fonts` → `FONTS:`

DCTelnet also works without these copies: it looks in its own `Devs`, `Libs` and `Fonts` drawers. When ibmcon.device or a library is in both its own drawer and `DEVS:` or `LIBS:`, DCTelnet opens the newer version.

On AmigaOS / Kickstart **2.00 & 2.02**, the default versions of reqtools.library and xprzmodem.library fail to load.
Replace them with the following compatible versions:
- `DCTelnet/Libs-r36/reqtools.library` → `LIBS:`
- `DCTelnet/Libs-r36/xprzmodem.library` → `LIBS:`

---

## ▶️ Getting started

1. Make sure your TCP/IP stack is running, then launch **DCTelnet**.
2. Open **Connection > Address Book...**, select a BBS and click **Connect**.

To add more BBSes, use **Add** in the Address Book or import an existing **SyncTERM** phone book (`syncterm.lst`).

Looking for more BBSes to visit? Browse the [Telnet BBS Guide directory](https://www.telnetbbsguide.com/).

For detailed usage instructions, see [Using DCTelnet](docs/USAGE.md).

---

## 🩺 Common problems

**Note:** Known bugs are tracked in the DCTelnet repository's [Issues tab](https://github.com/bruno-frederic/dctelnet/issues).

### Character display issues and font selection

If some characters appear incorrect or garbled after connecting to a BBS, the issue is usually related to the selected terminal font. Make sure the font matches the character set expected by the remote system.

Many PC-based BBSes require an **IBM Code Page 437 (CP437)** font to display line-drawing characters and ANSI artwork correctly. In such cases, select one of the bundled IBM/ANSI fonts: *HyperANSI*, *IBM*, or *P0T-IBM*.

On **Amiga-based BBSes**, graphics are often designed for the classic **Topaz** font. This is the case, for example, on *Retro 32 BBS*.

<!-- END: synced to Amiga docs by tools/sync_docs.py -->
---

## 🛠️ Building from source

The official build procedure, toolchain requirements and development environment are described in [CONTRIBUTING.md](CONTRIBUTING.md).

---

## 📜 Origin and third-party code

**DCTelnet** was originally written by **Zed**. His latest releases (v1.5-1.6, published between 1998 and 2000) were compiled **for 68020+ CPUs only**.

Starting with the v1.7 release in 2026, this repository provides recompiled versions of DCTelnet, including a **68000‑compatible binary** for classic Amiga systems (A500, A600, A2000 with KS 2.0 or higher), as well as an **optimized 68020 build**. These releases also offer **simplified installation**, **improved documentation** and **bug fixes**.

This repository was created in January 2026, initially from the DCTelnet 1.5 / 1.6 source code publicly available on Aminet: [comm/tcp/dct16_src](https://aminet.net/package/comm/tcp/dct16_src)

The required third-party source code dependencies are also included in this repository:

- **ReqTools 2.9** from Aminet: [util/libs/ReqToolsDev](https://aminet.net/package/util/libs/ReqToolsDev)
- **retro32-term** engine from the [Copperline GitHub repository](https://github.com/CopperlineHQ/retro32-term)
- **XEM 2.0** from Aminet: [comm/term/XEM2_0](https://aminet.net/package/comm/term/XEM2_0)
- **XemViewdata** library from the [Trotter73 GitHub repository](https://github.com/Trotter73/XEM-ViewData-Library)
- **XPRZModem 3.1** library and sources from the `comm/misc/xprz31.lha` package on Aminet CD 2


<!-- BEGIN: synced to Amiga docs by tools/sync_docs.py -->
---

## 💬 Contact & Discussion

Want to chat, give feedback, or share your ideas about DCTelnet?

Join the discussion on the [EAB forum thread](https://eab.abime.net/showthread.php?t=121939).

---

## 🙏 Credits

- **DCTelnet** was originally written by **Zed**.
- new 68000-compatible build by **Bruno FREDERIC**
- 2.0-UP/X and 2.0-UP/X2 additions by [**spotUP**](https://github.com/spotUP):
  - the built-in terminal renderer (ANSI, VT, xterm, UTF-8, 256 and 24-bit
    colours, 132 columns, scrollback, mouse reports, bracketed paste), built on
    the vtcon engine from [UP-Term](https://github.com/spotUP/UP-Term)
  - RIPscrip, kitty and sixel pictures, and copper colours
  - PETSCII Mode for Commodore 64 BBSes, with the Petscii and PetsciiLower fonts
  - SSH-2 connections and ssh.library for every CPU (68000 to 68060), and Rlogin
  - ANSI music and the bell options
  - text selection, copy and paste, capture, ANSI screen save and scrollback search
  - per-BBS settings, SyncTERM phone book import, redial, keep alive and the
    login macro
  - the ARexx port
  - RTG and 256-colour support, the palette editor, Modern Icons and the
    own-screen interface
  - ibmcon.device 1.5-1.12
- The PETSCII key and fallback tables are from SyncTERM by Rob Swindell (LGPL).
- retro32-term engine by [**Andrew Hutchings**](https://linuxjedi.co.uk/)
- XemViewdata (Prestel) library by [**Trotter73**](https://github.com/Trotter73).
- VBCC Docker builder image by [**George Sokianos**](https://github.com/walkero-gr)
- Sante Nocciolino for publishing the disassembled ibmcon.device 1.4 source.
- Ray Akey for his help with the file transfer code.
- RaMoNsTeR for his previous contribution to the installer script.
- sHANe for putting together the original documentation.
- LoOnY for creating the original icons.
- ReqTools is Copyright © Nico François and Magnus Holmgren

---

## ⚖️ License

The original **DCTelnet** code by Zed was released without an explicit license and remains *all rights reserved*. See [LICENSE file](LICENSE) for details.
<!-- END: synced to Amiga docs by tools/sync_docs.py -->