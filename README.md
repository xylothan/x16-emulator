# X16Emu ADD — the Advanced Disassembler and Debugger for the Commander X16

<img src="./.gh/logo.png" align="right" width="200" alt="X16Emu ADD logo" />

[![Build Status](https://github.com/xylothan/x16-emulator/actions/workflows/build.yml/badge.svg)](https://github.com/xylothan/x16-emulator/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/xylothan/x16-emulator)](https://github.com/xylothan/x16-emulator/releases)
[![Dev build](https://img.shields.io/github/release-date-pre/xylothan/x16-emulator?label=dev%20build&color=orange)](https://github.com/xylothan/x16-emulator/releases/tag/dev)
[![License: BSD-Clause](https://img.shields.io/github/license/xylothan/x16-emulator)](./LICENSE)
[![Contributors](https://img.shields.io/github/contributors/xylothan/x16-emulator.svg)](https://github.com/xylothan/x16-emulator/graphs/contributors)


**X16Emu ADD** — the **A**dvanced **D**isassembler and **D**ebugger — is a fork of the
[official Commander X16 emulator][upstream] built for people who write software for the X16
rather than just run it. It is the upstream emulator with a real debugger bolted on: a dockable
graphical debug UI, source-level debugging from cc65 `.dbg` files, and a Debug Adapter Protocol
server so the machine can be driven from VS Code, Visual Studio, or any other DAP-speaking editor.

Everything the official emulator does, ADD does too.

> ### ⚠️ This is experimental software
>
> The emulator core is upstream and is great, but **the debugger, the DAP server and the
> Windows-specific changes are experimental** and probably not great. Expect rough edges, and
> expect details to change between releases.  
>
> That said it has been used successfully to carry several real Commodore 64 to X16 porting
> projects through to completion, which is exactly the work it was built for. Anyone debugging
> assembly on the X16 today will very likely save time with it.  This software is purpose built
> to further personal projects and make my life easier.  If it makes your life easier, great!
>
> **It is published as-is, and is not formally supported at this time.**

Why X16Emu ADD
---------------

|  |  |
| --- | --- |
| **Graphical debugger** | A dockable Dear ImGui debug window with disassembly, CPU, memory, source, call stack, symbols, breakpoints, I/O and file access, VERA/PSG/FM/PCM inspectors, and a performance budget view. |
| **Source-level debugging** | Point it at a cc65 `.dbg` file and step through the original `.s`/`.c` source, with labels, equates and live values. `.dbg` files auto-load, including for overlays the program `LOAD`s at runtime. |
| **Debug from an editor** | A built-in DAP server means breakpoints, stepping, watches, memory and disassembly in VS Code, Visual Studio, or any DAP-speaking client. |
| **Conditional breakpoints** | Break on any expression, like `A == 5 && byte[$1234] != 0`, in a specific RAM bank, or on the Nth hit. |
| **Watchpoints** | Break on writes to an address or a whole range, with up to 64 of them. |
| **Scriptable input** | Inject keystrokes, typed text and joystick state over DAP, making automated regression runs of a game practical. |
| **VERA inspectors** | Live palette, tile, sprite, bitmap and tilemap viewers plus fully decoded VERA registers — decoded per scanline, so raster splits are visible. |
| **65C816 / GS aware** | 24-bit bank:address memory browsing, mode-correct register widths, and the X16 virtual registers R0–R15 broken out. |
| **Real Windows builds** | Self-contained statically linked `x16emu.exe` for x64, x86 and ARM64. No SDL2, zlib or Visual C++ redistributable to install. |
| **The window doesn't freeze** | On Windows the emulator keeps running and painting while its window is dragged or resized. |
| **Automated releases** | Every push is built for all platforms; tagging stages a draft release with all the assets attached, ready for a human to publish. |

[![The X16Emu ADD debugger stopped inside a cc65 assembly loop](./.gh/screenshots/debugger-overview.png)](./.gh/screenshots/debugger-overview.png)

*Stopped mid-loop in a cc65 assembly program: your own source on the left with the current line
highlighted, 65C816-aware registers and the X16 virtual registers `R0`–`R15` on the right, and a
live hex editor underneath. Every panel is dockable, and the machine keeps running in its own
window while you inspect it.*

The debugger is documented in full, panel by panel and with a screenshot of each, under
[Advanced Debugging](#advanced-debugging) below.

Relationship to the official emulator
-------------------------------------

ADD exists to add debugging tooling, not to diverge from the X16 platform. It has no relation
to upstream development. Don't bug the upstream developers about it.

**Everything about the Commander X16 itself — the KERNAL, BASIC, VERA, the hardware, the file
formats — is documented officially, and those docs apply here unchanged:**

* [Official X16 documentation][x16docs] — the reference for the machine, its KERNAL and BASIC
* [x16-rom][x16rom] — the KERNAL/BASIC ROM sources
* [Official emulator][upstream] — upstream, whose release notes cover the emulator core each ADD build is based on
* [commanderx16.com][website]

Use the official docs for the machine. Use this README for what ADD adds on top.

### Version and release numbering

Releases are named **`R49.nnn`**:

* `R49` names the official Commander X16 release line the build follows. It is not a promise of
  byte-for-byte equivalence with official R49: the emulator core tracks upstream's ongoing
  development after that release, so a build may include upstream fixes made since R49 was cut.
* `nnn` counts the ADD builds on top of it, and goes up as ADD's own features land.

When upstream cuts its next release, ADD releases move to `R50.001` and so on. A release is cut by
pushing an `R49.nnn` **tag**, which is what the build workflow keys on; if you also want a branch
for a release line, give it a distinct name such as `release/R49.001`, since a branch and a tag
sharing one name makes `R49.001` ambiguous to git.

Each release package ships the `rom.bin` it was built and tested against — use that one. Older ROMs
may not work with newer emulators, and vice versa.

Features
--------

Inherited from the official emulator:

* CPU: 65C02 and 65C816 instruction sets, selected by command line switch
* VERA
    - Mostly cycle exact emulation
    - Supports almost all features:
        - composer
        - two layers
        - sprites
        - VSYNC, raster, sprite IRQ
* Sound
    - PCM
    - PSG
    - YM2151
    - MIDI via FluidSynth
* Real-Time-Clock
* NVRAM
* System Management Controller
* SD card: reading and writing (image file)
* VIA
    - ROM/RAM banking
    - keyboard
    - mouse
    - gamepads

Added by ADD:

* Dear ImGui graphical debugger (`-imgui`)
* Debug Adapter Protocol server for editor-based debugging (`-debugport`)
* cc65 source-level debugging (`-dbgfile`, `-srcpath`)
* Conditional breakpoints, hit counts and memory watchpoints
* Statically linked MSVC builds for Windows x64/x86/ARM64
* Non-blocking window drag and resize on Windows

Binaries & Compiling
--------------------

Binary releases for macOS, Windows and Linux are available on the [X16Emu ADD releases page][releases].
The official builds, which have upstream's keyboard-driven debugger but none of ADD's tooling, are
[over here][upstream-releases].

The macOS package, `x16emu_macos_m1`, is for Apple silicon only. There is no Intel (x86_64) build.

### Which Windows download?

Windows ships in three flavours. Unless you have a reason to pick otherwise, take `x16emu_win64`.

| Package | What it is |
| --- | --- |
| `x16emu_win64`, `x16emu_win32`, `x16emu_win-arm64` | A single self-contained `x16emu.exe`, statically linked. Nothing to install — no SDL2, zlib or Visual C++ redistributable. Built without FluidSynth, so it offers no MIDI options at all. |
| `…-midi` | A separate build with FluidSynth compiled in, shipped with `libfluidsynth-3.dll` for the MIDI synth (`-midicard` / `-sf2`). Take this if you want MIDI. |
| `x16emu_win64-mingw` | The older MinGW build, 64-bit only, kept as a fallback. Ships MIDI support and the `-trace` option, at the cost of around 25 DLLs alongside the executable. |

All of them include the debugger and the DAP server.

### Development builds

Every check-in to `main` refreshes the [`dev` prerelease][dev-release], so there is always a
current build to download without waiting for a tagged release. It is not an official release and
carries no promises, but it is built and unit-tested by the same workflow that cuts the real ones.

The tag and the file names never change, so a link keeps working as the build rolls forward:

```
https://github.com/xylothan/x16-emulator/releases/download/dev/x16emu_win64-dev.zip
https://github.com/xylothan/x16-emulator/releases/download/dev/x16emu_linux-x86_64-dev.zip
https://github.com/xylothan/x16-emulator/releases/download/dev/x16emu_macos_m1-dev.zip
```

Swap in any package name from the table above. Which build you actually have is recorded three
ways: in the release title, in `BUILD_VERSION.txt` inside the zip, and on the last page of the
bundled `README.pdf`. They all read the same identifier, for example:

```
r49-dev-20260810.003
```

That is the upstream release this fork sits on, the UTC date, and how many commits landed that
day — so `.003` is the third check-in of the tenth.

Two differences worth knowing about the default builds:

- The non-`-midi` packages are built without FluidSynth, so they do not offer the MIDI options
  at all — they will not appear in `-h`, and dropping the DLL next to one will not enable them.
- The MSVC builds have no `-trace` option. The generated ROM listing contains a string literal
  larger than MSVC's 16 KB limit, so a trace-enabled build cannot compile. Use the `-mingw`
  package if you need `-trace`.

The emulator itself is dependent only on SDL2. However, to run the emulated system you will also need a compatible `rom.bin` ROM image. This will be
loaded from the directory containing the emulator binary, or you can use the `-rom .../path/to/rom.bin` option.

> **WARNING:** Older versions of the ROM might not work in newer versions of the emulator, and vice versa.

You can build a ROM image yourself using the [build instructions][x16rom-build] in the [x16-rom][x16rom] repo. The `rom.bin` included in the [*latest* release][releases] of the emulator may also work with the HEAD of this repo, but this is not guaranteed.

### Building from source

The emulator depends on SDL2. The debugger and DAP server add two more requirements:

* a **C++17** compiler, because Dear ImGui and the debug UI are written in C++ (Dear ImGui itself is
  vendored in `src/extern/imgui/`, so there is nothing to install for it), and
* **cJSON**, used by the DAP server — `libcjson-dev` on Debian/Ubuntu, `cjson` on Homebrew,
  or supplied by vcpkg on Windows.

Both the ImGui debugger and the DAP server are always compiled in; `-imgui` and `-debugport`
are runtime switches, so there is nothing to enable at build time.

### macOS Build

Install SDL2 using `brew install sdl2`, and cJSON using `brew install cjson`.

### Linux Build

The SDL2 development package is available from the package repositories of most major Linux distributions:
- Red Hat: `yum install SDL2-devel cjson-devel`
- Debian: `apt-get install libsdl2-dev libcjson-dev`

Type `make` to build the source. The output will be `x16emu` in the current directory. Remember you will also need a `rom.bin` as described above.

### WebAssembly Build

Steps for compiling WebAssembly/HTML5 can be found [here][webassembly].

### Windows Build

`build.ps1` at the repo root wraps all of this. It finds the installed Visual Studio, picks the
CMake that can actually drive that generator, locates vcpkg, and selects the matching preset from
`CMakePresets.json`:

```powershell
.\build.ps1                      # Debug build of the emulator
.\build.ps1 -Config Release      # Release build
.\build.ps1 -Tests               # build and run the unit test suite
.\build.ps1 -Run                 # build, then launch it
.\build.ps1 -DapTest -FetchRom   # download a ROM, boot, run the DAP testbench
.\build.ps1 -Dbg                 # build tools/x16dbg, the .NET DAP client
```

Useful extras: `-Target <name>` for a single CMake target, `-Rom <path>` to point at a ROM (or set
`X16_ROM`), `-Clean` / `-Reconfigure`, `-Force` to stop an emulator that is holding `x16emu.exe`
open, and `-EmuArgs '-prg','A.PRG','-run'` to pass arguments through to the emulator.
`Get-Help .\build.ps1 -Full` lists them all.

> [!IMPORTANT]
> The Debug build is for debugging the emulator itself. It is unoptimised and does not keep up with
> real time under load, especially with `-midline-effects`, which redraws the current scanline on
> every VRAM write. When it falls behind, audio crackles and timing figures are wrong. Run and
> measure programs, including with the ImGui debugger, on the Release build.

Two things it exists to save you from: the CMake on `PATH` is often older than the installed
Visual Studio and does not know its generator, which fails with a wall of generator names that
never mentions the real problem; and a running emulator holds its own `.exe` open, so the link step
dies with a bare `LNK1104` that says nothing about why.

#### Building by hand

The Windows releases are built with **MSVC and CMake**, using vcpkg for dependencies and custom
triplets in `vcpkg-triplets/` that link everything statically. That is what produces the
self-contained `x16emu.exe` in the release packages:

```
cmake -B build -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE=%VCPKG_INSTALLATION_ROOT%/scripts/buildsystems/vcpkg.cmake ^
  -DVCPKG_OVERLAY_TRIPLETS=vcpkg-triplets ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-x16emu ^
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded ^
  -DENABLE_TRACE=OFF
cmake --build build --config Release
```

Use `-A Win32` with `x86-windows-x16emu`, or `-A ARM64` with `arm64-windows-x16emu`, for the other
architectures. Add `-DENABLE_FLUIDSYNTH=ON -DVCPKG_MANIFEST_FEATURES=midi` for a MIDI build.
`ENABLE_TRACE` must stay off under MSVC: the generated ROM listing contains a string literal
larger than MSVC's 16 KB limit.

The output is `build\Release\x16emu.exe` and `build\Release\makecart.exe`. Remember you will also
need a `rom.bin` as described above.

Cross-compiling from macOS/Linux/MSYS2 with mingw-w64 also still works. Install the mingw-w64
toolchain and the mingw32 version of SDL, then:
```
CROSS_COMPILE_WINDOWS=1 MINGW32=/usr/x86_64-w64-mingw32 WIN_SDL2=/usr/x86_64-w64-mingw32 make
```
Paths to those libraries can be changed to your installation directory if they aren't located there.

The output will be `x16emu.exe` in the current directory. You will also need `SDL2.dll` from SDL2's binary folder.


Starting
--------

You can start `x16emu`/`x16emu.exe` either by double-clicking it, or from the command line. The
latter allows you to specify additional arguments. When starting `x16emu` without arguments, it
will pick up the system ROM (`rom.bin`) from the executable's directory.

The command line options of the official emulator work here too — `-prg`, `-bas`, `-run`, `-scale`,
`-sdcard`, `-fsroot`, `-warp`, `-gif`, `-wav`, `-ram`, `-c816` and the rest. They are documented in
the [official emulator's README][upstream-readme]. Two caveats, both from the packaging rather than
from ADD itself: the MSVC builds have no `-trace`, and the non-`-midi` packages have no MIDI
options at all. `x16emu -h` is the authoritative list for the build you actually have.

The options below are the ones ADD adds on top. Most concern debugging; `-render` controls
the display backend.

| Option | What it does |
|---|---|
| `-render <driver>` | Selects a renderer. On MSVC Windows builds, `-render dx12` selects the native DirectX 12 main-output backend; if it cannot initialize, the emulator reports the reason and falls back to SDL. With `-imgui`, the debugger window is then drawn natively too, sharing that backend's D3D12 device, command queue and descriptor heap — and falling back to SDL on its own if that fails, without disturbing the main output. `-render direct3d12` remains SDL's built-in Direct3D 12 renderer. Use `-render list` to see the native and SDL drivers compiled into the current build. |
| `-imgui` | Opens the graphical debugger in its own window, with dockable panels for the CPU, memory, disassembly, source, breakpoints, symbols, the call stack, VERA graphics, the three audio sources, I/O ports and file access, and the performance budget. Additive: independent of, and combinable with, `-debug`. |
| `-debugport [<port>]` | Starts the Debug Adapter Protocol server so an IDE can attach. Default port 9009. |
| `-mcp [<port>]` | Starts the Model Context Protocol server so an agent can drive the debugger: over stdin and stdout with no port, or at `http://127.0.0.1:<port>/mcp` with one. Works alongside `-debugport`. See [Driving the machine with MCP](#driving-the-machine-with-mcp). |
| `-mcp-readonly` | With `-mcp`, offers and accepts only the tools that change nothing in the machine, write no host file and arm nothing. |
| `-bp <address>` | Arms a breakpoint before the first instruction runs, for catching start-up code you could never attach to in time. Can be repeated. Needs a debugger to resume from, so it opens `-debug` unless `-imgui` or `-debugport` is already giving you one. See [Catching early boot with `-bp`](#catching-early-boot-with--bp). |
| `-dbgfile <path>` | Loads a cc65 `.dbg` file, so addresses map back to source files and line numbers. |
| `-dbgauto` / `-no-dbgauto` | Whether to merge the `.dbg` beside each program the machine loads. Follows the debugger unless forced either way. |
| `-srcpath <dir>` | Adds a directory to search for the source files a `.dbg` names. Can be repeated. |

Upstream's `-debug [<address>]` still works. ADD does not extend it; see the
[official README][upstream-readme] for what it does.

The debugging options are covered properly under [Advanced Debugging](#advanced-debugging).

Using the emulated machine
--------------------------

Running the X16 itself — the keyboard layouts, BASIC and the screen editor, SD card images, the
host filesystem interface, GIF and WAV recording, the emulator I/O registers at `$9FB0`-`$9FBF`,
the CRT cartridge format, the `makecart` tool, and the WebEmulator's URL options — is identical
to the official emulator and is documented there, with one addition: ADD uses the otherwise unused
register **`$9FBC`** for [performance budget markers](docs/perf-budget.md), which a program can
write to say exactly where its frame work begins and ends. It reads back a protocol version, so
guest code can detect whether the emulator it is running under understands them.

* [Official emulator README][upstream-readme] — command line options, recording, I/O registers,
  SD card images, HostFS, the CRT format and `makecart`
* [Official X16 documentation][x16docs] — the machine itself, its KERNAL and BASIC
* [WebAssembly notes][webassembly] — building the web target

### The host key

The emulator's own commands are on one key, **Scroll Lock** (**Right Command** on a Mac, which has
no Scroll Lock), so that every other key and every `Ctrl` combination belongs to the X16. Hold it
and press a command key, or tap it on its own to stay in command mode, shown in the title bar,
until you tap it again or press `Esc`. Neither the host key nor anything pressed with it reaches
the X16.

| Host + | Action |
| --- | --- |
| `F1` | Quick load from the selected [save-state](#save-states) slot |
| `F3` | Quick save to the selected slot |
| `0` … `9` | Select slot 0 to 9 |
| `R` | Reset |
| `Backspace` | NMI |
| `V` | Paste |
| `F` or `Enter` | Fullscreen |
| `M` | Capture the mouse and keyboard, and release them |
| `=` or `+` | Warp speed |
| `P` | Screenshot |
| `S` | Dump memory |
| `A` / `D` | Attach / detach the SD card |
| `F5` `F9` `F10` `F11` | The [debugger's keys](#keyboard-shortcuts), from the emulator window |
| `Pause` or `F12` | Pause into the debugger |

`-hostkey` picks another key by its SDL name: `-hostkey "Right Ctrl"`, `-hostkey F13`,
`-hostkey Menu`. With `-imgui` it can also be set as `HostKey=` in `imgui.ini`; the command line
wins.

Upstream puts these commands on `Ctrl` (`Command` on macOS), which takes those combinations from
the X16: `Ctrl`+`1` to `Ctrl`+`8` set the text colour, for one. `-ctrlkeys` (or `CtrlShortcuts=1`
in `imgui.ini`) brings them back alongside the host key; `-noemucmdkeys`, and a program writing
the emulator's register to turn them off, still turn off only those.

### Save states

Each program gets ten save slots, 0 to 9. Host+`F3` saves the machine to the selected slot and
Host+`F1` loads it back; Host+`0` to Host+`9` select a slot. `F2` sits between the two on
purpose, so a load is never one slip away from a save. With `-imgui` the debugger's **State** menu
does the same, lists what each slot holds and when it was saved, and keeps quick load and quick
save at opposite ends.

A slot is a file named after the program, `GAME-3.x16s` for `-prg GAME.PRG` (`x16emu-3.x16s`
without one), in the working directory. With `-imgui` the folder is set in **Settings → Export
folders** and is kept in `imgui.ini`, with the selected slot. The window title says what happened:
`Saved slot 3`, or why not.

A save or load asked for while the machine runs happens at the end of the current frame. Paused,
a load happens at once, and so does a save if the machine is paused at the end of a frame; one
paused part-way through a frame is refused rather than saved half-done.

A slot loads only into the same emulator build, ROM and machine configuration that saved it (see
[Scripting input for automated tests](#scripting-input-for-automated-tests) under the debug
protocol, which reads and writes the same files). After the
first load, `-nvram` and cartridge NVRAM are no longer written back for the rest of the session,
since what they would record never happened on that machine.


Advanced Debugging
------------------

This is the part of the emulator ADD exists for. There are two ways to debug, and they are
additive — either or both can be turned on:

| You want | Use | Start with |
| --- | --- | --- |
| A graphical debugger with panels, source view and VERA inspectors | **ImGui debugger** | `-imgui` |
| To debug from VS Code / Visual Studio / a script | **DAP server** | `-debugport` |

Upstream's own small keyboard-driven debugger (`-debug`) is still present and still works, but
ADD does not extend it and it is documented [upstream][upstream-readme]. Everything below
describes the ImGui debugger and the DAP server.

A good default for day-to-day assembly work:

```
x16emu -imgui -prg myprog.prg -run
```

A good default when your source is built with cc65:

```
x16emu -imgui -prg myprog.prg -run -dbgfile myprog.dbg -srcpath ./src
```

> ⚠️ The ImGui debugger and the DAP server are **experimental and probably broken**. They have
> helped complete several real C64→X16 porting projects, but treat the debugger like a goat that
> eats your homework: if something looks funny, assume it is doing something wrong until you can
> prove otherwise. Expect rough edges and occasional changes to keys, layouts and DAP details
> between releases.

#### Using the debugger and an editor at the same time

Breakpoints live in one place. Whether a breakpoint came from `-bp` on the command line, F9 in
the debugger, the ImGui breakpoints panel, or your editor over DAP, there is a single table
deciding where the machine stops, and each of those can hold a breakpoint at the same address
without disturbing the others. Disconnecting your editor takes away the breakpoints *it* asked
for and leaves yours alone.

The emulator's own UIs share one view of that table: a breakpoint you set with F9 appears in the
ImGui panel, and one you disable there still shows in the Disassembly and Source gutters.

An editor attached over DAP is the exception, because it keeps its own list:

* A breakpoint you set with F9 will not appear in your editor's gutter.
* A breakpoint you delete with F9 goes away in the emulator, but your editor still believes in
  it — and because DAP clients re-send a source file's whole breakpoint list whenever you edit
  it, your editor will usually put it back.

This is a limitation of the protocol rather than an oversight: in DAP the client owns its
breakpoint list and is expected to be authoritative about it. If you are driving the emulator
from an editor, the least surprising approach is to manage breakpoints from the editor and treat
F9 as a local, temporary override.

### The ImGui debugger

`-imgui` opens a second, resizable OS window titled **"Commander X16 - ImGui Debugger"**,
960×720, placed next to the emulator window. It is available in the native Windows, Linux and
macOS builds.

It does not require `-debug`, and it does not replace the emulator window — the machine keeps
running in its own window while you inspect it.

#### Panels

Every panel is dockable, closable and reopenable from the **View** menu. Each one is shown in
[A tour of the panels](#a-tour-of-the-panels) below.

| Panel | What it gives you |
| --- | --- |
| [**Disassembly**](#disassembly) | Live disassembly around the PC. Hovering an operand shows the effective address and the value there. Right-click for *Run to here* and *Toggle breakpoint*. |
| [**CPU**](#cpu-virtual-registers-and-the-stack) | Registers with 65C816-aware widths, decoded status flags, and the stack with the most recent push on top. A collapsible **Virtual Regs (R0–R15)** section shows the X16 pseudo-registers at `$02`–`$21`. A collapsible **Watch** section holds your own address watches — bank-qualified, up to 16 bytes each, editable, with hex/decimal/binary tooltips. |
| [**Memory**](#memory) | A hex editor with three tabs: **CPU** (the CPU map), **Banked** (browse any RAM bank at `$A000`–`$BFFF`) and **VRAM** (VERA's full 17-bit address space). Drag to select a range, search by hex bytes or ASCII with Find Next/Prev, jump to an address, and watch changed bytes flash. Right-click to *Add to watch*, *Add range to watch*, *Copy address*, *Break on write* or *Clear selection*. Edits go through the normal write path, so I/O side effects happen and watchpoints fire. |
| [**Source**](#source-level-stepping) | Your original `.s`/`.c` source in tabs, with the current line highlighted and centred on each stop. For C, stepping moves a whole statement at a time rather than an instruction. Right-click for *Run to here* and *Toggle breakpoint*. **Open…** pre-loads a file so you can set breakpoints before the PC ever gets there. Hovering a label or number resolves it to an address and its live value. |
| [**VERA**](#vera-graphics-debugging) | Six tabs: **Registers** (all 32 registers `$9F20`–`$9F3F`, fields decoded), **Palette**, **Tiles**, **Sprites**, **Bitmap** and **Tilemap**. Each view decodes using the registers that actually rendered each scanline, so raster splits show up correctly rather than being flattened to the end-of-frame state. |
| [**Breakpoints**](#breakpoints) | Every breakpoint, with its condition and hit count. Enable, disable, edit or delete individually. Watches can change address, length, bank and access in place, and several lengths can start at one address. |
| [**Symbols**](#symbols) | A filterable list of every label from your `.dbg`, with live values. Right-click to *Go to*, *Toggle breakpoint* or *Run to here*. |
| [**Call Stack**](#call-stack) | A heuristic 65xx stack unwind. Frames are named after the nearest enclosing label, so even code without debug info gets a useful name. Click a frame to jump there in both source and disassembly. |
| [**PSG**](#psg--veras-16-voice-sound-generator) | VERA PSG voices with live register values, plus scope traces. |
| [**YM2151**](#ym2151--the-fm-chip) | FM channel state and scope traces. |
| [**PCM**](#pcm--the-audio-fifo) | VERA PCM state and scope traces. |
| [**I/O**](#watching-io-and-file-access) | What the machine is doing to its ports. An **Activity** log of register accesses and decoded device events, sortable by any column, each row naming and explaining the register it touched; **SD Card** command, block and status state, with a history of block reads and writes; **Files** — every file the machine has opened, by name, on either file path; **Joysticks** with buttons decoded and lit live; **VIA**, **I2C** (with the SMC and RTC behind it) and **Serial**, each annotated with what the bits are wired to. |
| [**Performance**](#performance-budgets) | How much of a frame your code actually uses. Work / interrupt / waiting split against a 60, 30 or arbitrary fps budget, a per-frame history graph with the budget drawn across it, rolling min/mean/p50/p95/p99/max with budget overruns, and a per-routine breakdown by address zone or guest marker. |

While the machine is paused, the audio panels keep drawing their scope traces by projecting from
the current register state, so you can see what a voice *would* be doing at the moment you stopped.

#### Toolbar

![The debugger toolbar: menus, transport buttons, speed control and status readout](./.gh/screenshots/toolbar.png)

Along the top, after the menus: **Continue**, **Pause**, **Step Into**, **Step Over**,
**Step Out** (each greyed out when it does not apply and each showing its shortcut in the
tooltip), then the speed control, then a status readout.

The speed control shows the emulated clock as a real number — `1.75MHz`, `800kHz`, or `warp` —
rather than a percentage, coloured blue below native speed, **red above it**, and orange in warp
mode. `-` and `+` step the speed, `1x` returns to the machine's own clock, and `Warp` removes the
limit entirely.

The status readout shows `RUNNING`/`PAUSED`, an `IRQ` marker (with nesting depth) while the PC is
inside an interrupt handler, the 24-bit PC as `KK:PPPP`, and the elapsed cycle and instruction counts.

#### Menus

* **File** — open, save and export profile recordings (*Open profile run…*, *Recent profile runs*,
  *Save profile run*, *Save profile run as…*, *Export profile*), *Load debug info…*, and
  *Export folders…*.
* **State** — [save states](#save-states): *Quick load* (Host+`F1`) at the top and *Quick save*
  (Host+`F3`) at the bottom, with *Load from slot*, *Select slot* and *Save to slot* between them,
  each slot shown with the time it was saved, and *Save state folder…*.
* **View** — show or hide any panel.
* **Layout** — *Reset to Default Layout* reopens everything and rebuilds the default docking arrangement.
* **System** — *Reset* (`Ctrl+Shift+F5`, keeps your breakpoints), *Trigger IRQ*, *Trigger NMI*, and *Settings…*.
* **Help** — the keyboard shortcut table, so you never need this README for it.

**Settings…** opens one window: a list of pages on the left, grouped, and the selected page on
the right. A search box at the top of the list finds a setting by name.

| Group | Pages |
| --- | --- |
| General | Appearance (interface scale), Navigation (switching to Disassembly or Source on a break) |
| Debugging | Stepping & interrupts, Debug info (switch to another builds .dbg while running), Source folders, Safety |
| Files | Export folders (where screenshots, memory dumps, save states and profile exports go; profile export name and date stamp) |
| Memory & Audio | Memory (change highlighting), Audio (hold while paused) |
| I/O trace | Capture (on/off, ring size, SD image indexing), Devices (per-device capture) |
| Performance | Frame budget (target FPS, idle detection, history) |

Changes apply at once. Settings, the page last shown and your window layout are saved to
`imgui.ini` and restored next run.

#### Keyboard shortcuts

Active when the debugger window has focus and you are not typing into a search or goto box.

| Key | Action |
| --- | --- |
| `F5` | Continue (while paused) |
| `Break` / `Pause` | Pause (while running) |
| `F11` | Step into |
| `Shift`+`F11` | Step out |
| `F10` | Step over |
| `Ctrl`+`F10` | Run to cursor |
| `F9` | Toggle a breakpoint at the PC |
| `Ctrl`+`Shift`+`F5` | Reset the machine, keeping breakpoints |
| `Ctrl`+`Mouse wheel` | Zoom the font of the panel under the cursor |

On macOS these are the physical `Control` and `Shift` keys, not `Command`.

The same keys reach the debugger from the emulator window with the [host key](#the-host-key) held
(`Scroll Lock`+`F10` steps over), without the X16 seeing them; plain, they are the X16's. The
host key's commands, save states among them, work in both windows, running or paused. **Help →
Keyboard Shortcuts** lists them under the host key in use.

### A tour of the panels

Every screenshot below comes from one session: a cc65 assembly program built with `ca65 -g`, run as

```
x16emu -imgui -prg demo.prg -run -dbgfile demo.dbg -srcpath src
```

#### Source-level stepping

![Source panel stopped on a highlighted line inside an assembly loop, with the file open in a tab](./.gh/screenshots/source-stepping.png)

The Source panel shows the file the PC is actually in — comments, labels, original formatting and
all — with the current line highlighted and centred on every stop. Files open as tabs and the panel
switches between them on its own as execution crosses module boundaries, so a program split across
a dozen `.s` files needs no bookkeeping from you.

`F10` walks the highlight down the loop an instruction at a time while `A` and `X` track along in
the CPU panel. **Open…** pre-loads a file the PC has not reached yet, so you can arm a breakpoint
before it ever gets there, and hovering a label or a literal resolves it to an address and its
live value.

#### Disassembly

![Disassembly panel showing raw bytes, mnemonics, resolved effective addresses and symbol names](./.gh/screenshots/disassembly.png)

When the PC lands somewhere the debug info does not cover — KERNAL ROM, a trampoline, someone
else's binary — the Disassembly panel takes over. Every operand is resolved to its effective
address and annotated with the symbol living there (`=08AD point_at_cell`), so ROM code reads
almost as well as your own. Right-click any line for *Run to here* or *Toggle breakpoint*.

Which panel comes to the front on a break is a preference, not a rule: **Settings…** can switch to
Disassembly whenever there is no source and switch back when there is.

#### Call stack

![Call Stack panel showing inner, middle and outer frames each resolved to a source file and line](./.gh/screenshots/call-stack.png)

The 65C02 has no frame pointer, so this is a heuristic unwind of the hardware stack — but it is a
useful one. Each frame is named after the nearest enclosing label and resolved back to a source
file and line, and frames that fall outside your debug info are still labelled with where they are
(`[KERNAL/ROM]`, `[stub/KERNAL RAM]`) rather than dropped. Click any frame to send both the Source
and Disassembly panels to it. Below the frames, the selected frame's cc65 C function-level variables
are shown read-only, with a reason in place of any value whose address cannot be verified.

#### Symbols

![Symbols panel listing every label with its address and live byte and word values](./.gh/screenshots/symbols-panel.png)

Every label from the `.dbg`, filterable by name, each with its address and the byte and word
currently living there. Double-click to go to a symbol; right-click for *Toggle breakpoint* or
*Run to here*.

#### CPU, virtual registers and the stack

![CPU panel with registers, the X16 virtual registers R0-R15, decoded status flags and interrupt state](./.gh/screenshots/cpu-panel.png)

Registers are shown at the width the CPU is actually using — the panel is 65C816-aware, so `A`,
`X` and `Y` widen and narrow with the `M` and `X` flags instead of always reading as eight bits.
Status flags are broken out as individual checkboxes, and every field is editable in place.

Two things here are specific to the X16. **Virtual Regs (R0–R15)** decodes the sixteen 16-bit
pseudo-registers the KERNAL and cc65 keep at `$02`–`$21`, so you read `R3` rather than working out
which zero-page pair that was. The **Interrupts** block reports whether you are currently inside a
handler and how deep, the VERA `IEN`/`ISR` state, and how many cycles remain until the next VSYNC.

Below that sit the stack, most recent push first, and a **Watch** section for your own
bank-qualified address watches — up to 16 bytes each, editable, with hex/decimal/binary tooltips.

#### Memory

![Memory panel hex editor showing a highlighted byte with its decimal, hex and binary preview](./.gh/screenshots/memory-panel.png)

Three tabs: **CPU** for the processor's view, **Banked** for any RAM bank at `$A000`–`$BFFF`, and
**VRAM** for VERA's full 17-bit space. Jump to an address, search by hex bytes or ASCII, drag to
select a range, and watch bytes flash as they change. The selection is decoded underneath as
decimal, hex and binary in the type of your choosing.

Edits go through the emulator's normal write path rather than poking the array behind its back, so
I/O side effects happen and watchpoints fire exactly as they would have if the program had done it.

#### Breakpoints

Set one by clicking the gutter in the Source or Disassembly panel, pressing `F9` at the PC, or
right-clicking the line:

![Right-click menu on a source line offering Run to here and Toggle breakpoint](./.gh/screenshots/source-context-menu.png)

##### Conditions and hit counts

A breakpoint that fires on all sixteen passes of a loop is rarely what you want. Every breakpoint
carries an optional condition and ignore count, editable from the Breakpoints panel — no DAP client
required:

![The breakpoint condition editor, with a dropdown offering A, X, Y, SP, P, byte and word operands](./.gh/screenshots/breakpoint-condition-operands.png)

The left operand is a register (`A`, `X`, `Y`, `SP`, `P`) or memory (`byte[addr]`, `word[addr]`);
the comparison and the value complete it. The value box is **hex** — it is labelled with a `$` —
so `$0A` is decimal ten:

![The condition set to X == $0A, with an ignore-first-N-hits control and a hit counter](./.gh/screenshots/breakpoint-condition.png)

Run, and the loop stops on exactly the pass you asked for — the eleventh, with the emulator having
printed `0` through `10` and `X` still reading `$0A` because the `INX` has not happened yet:

![Emulator screen showing the counter printed 0 to 10 where the conditional breakpoint stopped](./.gh/screenshots/demo-conditional-break-screen.png)

The panel lists every breakpoint with its bank, hit count and condition, and has both a
**Memory writes** section for watchpoints and a *Run to* box:

![Breakpoints panel listing an execution breakpoint with one hit, plus the Memory writes section](./.gh/screenshots/breakpoints-panel.png)

For anything a single comparison cannot say, type an expression into the editor's **expression**
field, such as `A == 1 && rambank == 2`. Each row in **Memory writes** has an **expr** button for the
same thing, where the expression can also use the access itself.

Conditions and hit counts set from a DAP client appear here too, and vice versa; the DAP syntax is
documented under [Remote debugging with DAP](#remote-debugging-with-dap).

##### Catching early boot with `-bp`

Every other way of setting a breakpoint needs the machine to already be up and you to already be
looking at it. `-bp` is the one that does not: it arms the breakpoint *before the first
instruction runs*, which is the only way to stop inside something that has already finished by
the time you could click a gutter — a `.prg` that runs from its load address, KERNAL or ROM code
during start-up, or anything reached from the reset vector.

The usual pairing is with the graphical debugger, so the machine is already stopped at the
interesting place when the window appears:

```
x16emu -imgui -prg myprog.prg -run -bp C000
```

It composes the same way with the other front ends, and can be repeated:

```
x16emu -imgui -bp C000 -bp 05:A000        # several, one pinned to RAM bank 5
x16emu -debugport -bp C000                # stop at boot, attach an editor afterwards
x16emu -bp C000                           # no front end named, so -debug opens
```

A breakpoint is no use without something able to resume from it, so `-bp` opens the text
debugger when you have not asked for another front end. Name `-imgui` or `-debugport` and it
leaves your choice alone. `-wp <address>[,<length>]` works the same way for writes.

The breakpoint belongs to the command line, not to whichever debugger displays it. It shows up
in the Breakpoints panel and to a DAP client, and neither can take it away — a client
disconnecting leaves it exactly where you put it. Deleting it is a deliberate act: `F9` on the
line, or the bin in the Breakpoints panel.

#### Watchpoints — break on write

A breakpoint stops when the PC reaches an address. A watchpoint stops when the *program writes to
memory*, which is how you find what is corrupting a variable when you have no idea which code is to
blame. Right-click any byte in the Memory panel — or drag-select a range first, for up to 64 active
watchpoints:

![Right-click menu on a memory byte offering Add to watch, Copy address and Break on write](./.gh/screenshots/memory-context-menu.png)

Each watchpoint can carry a value filter, so you stop only when a particular value is written
rather than on every store:

![A break-on-write entry at $32A3 with the filter set to stop only when the written value is $42](./.gh/screenshots/watchpoints.png)

Run, and the eight earlier writes (`01 02 04 08 10 20 40 80`) pass straight through:

![Emulator screen showing the eight earlier writes printed, none of which stopped execution](./.gh/screenshots/demo-watchpoint-screen.png)

Execution stops on the instruction after the store that actually mattered:

![Source panel stopped on the line immediately after the store of $42 that triggered the watchpoint](./.gh/screenshots/watchpoint-hit.png)

> **A note on names.** The debugger deliberately avoids the word *watchpoint* in the UI, because
> the CPU panel's **Watch** list already means something else — addresses you are keeping an eye
> on, which never stop execution. In the UI it is *Break on write* in the Memory panel's
> right-click menu and **Memory writes** in the Breakpoints panel.

#### VERA graphics debugging

The VERA panel has six tabs. All of them read the chip directly rather than the finished frame, so
they are live and correct even while the machine is stopped and the emulator window is showing a
stale image — and crucially, each view decodes using the registers that actually rendered each
scanline, so **raster splits show up as raster splits** instead of being flattened to whatever the
registers happened to hold at end of frame.

##### Registers

![VERA Registers tab listing all 32 registers with a decoded summary of video mode and both layers](./.gh/screenshots/vera-registers.png)

All 32 registers at `$9F20`–`$9F3F` in hex and binary, plus a **Decoded** block that spells out
what they add up to: the data port address and increment, output mode, which layers and sprites are
on, scaling, border colour, and each layer's depth, map size, map base, tile base and tile size.

##### Palette

![VERA Palette tab showing all 256 entries as colour swatches](./.gh/screenshots/vera-palette.png)

All 256 entries from `$1FA00`–`$1FBFF` as swatches. Hover one for its index and 12-bit RGB value.

##### Tiles

![VERA Tiles tab decoding eight 8x8 4bpp tiles at 8x zoom](./.gh/screenshots/vera-tiles.png)

Decodes VRAM as tiles at whatever base address, depth, size, palette offset and zoom you point it
at, so you can confirm your art landed correctly before anything is drawn with it. Hover a tile for
its address; click to select.

##### Tilemap

![VERA Tilemap tab rendering the 80x60 visible area of a 128x64 layer 0 tile map](./.gh/screenshots/vera-tilemap.png)

Renders a layer's map through that layer's own registers — the same tile base, map base, map size
and depth the hardware is using. **Follow raster** decodes each row with the registers that were in
force when that row was drawn, which is what makes mid-screen register changes visible.

Here is the same map on the emulated display a moment later, once layer 0 was switched on and the
text layer's opaque background was cleared:

![The emulator screen showing the tiled layer 0 running behind the text layer](./.gh/screenshots/demo-tilemap-screen.png)

##### Sprites

![VERA Sprites tab showing eight enabled sprites with image previews and decoded attributes](./.gh/screenshots/vera-sprites.png)

All 128 sprite records at `$1FC00`, fully decoded: a rendered preview of each sprite's image, its
data address, colour depth, size, X/Y position, Z-depth, palette offset and flip bits. **Hide
disabled** collapses the list to just the sprites that are actually live.

##### Bitmap

![VERA Bitmap tab decoding a 320x240 4bpp bitmap straight out of VRAM](./.gh/screenshots/vera-bitmap.png)

Decodes a bitmap-mode layer straight out of VRAM at the width, height and zoom you choose. Because
it reads VRAM rather than the display, the image is visible while it is still being written and
before the layer has been switched on at all.

#### Audio debugging

All three sound sources get a panel, and each shows raw register state, a decode of what that state
*means*, and scope traces. While the machine is paused the panels keep drawing by projecting from
the current register state, so you can see what a voice *would* be doing at the moment you stopped
— the **Hold audio panels while paused** setting controls this.

##### PSG — VERA's 16-voice sound generator

![PSG panel showing per-voice waveform, frequency, decoded pitch in Hz, nearest note, pulse width, volume, pan and level](./.gh/screenshots/psg-panel.png)

Every one of the 16 voices, with the raw frequency word decoded to Hz *and* to the nearest note
with its cents error, the waveform, pulse width as a duty percentage, the volume both raw and after
the hardware's lookup table, pan, and a live level meter. Selecting a voice expands the four
registers behind it byte by byte. There are also **Registers** and **Scope** tabs, the latter with
a trace per voice plus the summed output.

##### YM2151 — the FM chip

![YM2151 panel showing all eight FM channels with key code, decoded pitch, algorithm, feedback, pan and key-on state](./.gh/screenshots/fm-panel.png)

All eight channels with their key code decoded to a note and a frequency, algorithm, feedback,
pan, PMS/AMS, per-operator key-on state, envelope phase and output level.

The **Algorithm** tab is the one worth knowing about: it draws the operator routing for the
selected channel from the registers that were actually written, and box brightness follows live
envelope attenuation, so you can watch a patch sound rather than reading its bytes.

![The FM Algorithm tab drawing the four-operator routing diagram for algorithm 7](./.gh/screenshots/fm-algorithm.png)

##### PCM — the audio FIFO

![PCM panel decoding audio control, playback rate, FIFO fill level, read/write indices and AFLOW IRQ state](./.gh/screenshots/pcm-panel.png)

The audio FIFO is the one sound source where the CPU has to keep up, so this panel is mostly about
whether it is: FIFO fill level as a bar and a byte count, how many frames that is in milliseconds,
read and write indices, and whether the `AFLOW` interrupt is currently asserted. Format, volume and
playback rate are decoded from `AUDIO_CTRL` and `AUDIO_RATE`, and the panel reads the PCM block
directly rather than through `$9F3B`, so inspecting it does not itself consume audio.

#### Watching I/O and file access

The **I/O** panel covers the ports: everything in `$9F00`–`$9FFF`, plus the devices that hang off
them. Its **Activity** tab is a rolling log rather than a state dump, because I/O is a
conversation — a command goes out, a status comes back — and a snapshot taken between commands
tells you nothing. Each row names the register it touched (`DATA0`, `T1C_L`, `SPI_CTRL`) and
explains it on hover, so you are not looking up addresses in a manual while you debug.

**Capture is off by default, and so is every device.** It is the one debugger feature the running
machine pays for — a test and a branch on every I/O access — and the I/O page is the busiest
address range in the system. Turn it on, then tick only what you are actually looking for. Each
device's checkbox says what it captures, what it tells you that its own tab does not, and roughly
how fast it produces events: VERA's data ports alone are thousands of accesses per frame, and I2C
and the joysticks are polled around sixty times a second whether or not anything happens. The SD
card's data path at `$9F3E`/`$9F3F` is captured separately as **SPI** so it survives VERA being
off.

Every other tab works with capture off — they read live device state, not the log.

##### Two ways to reach a file, and only one of them has names

This is the thing worth knowing before you go looking for a filename and cannot find it.

| | When | What you see |
| --- | --- | --- |
| **Host filesystem** | the default, no SD image attached | Real filenames. The emulator intercepts the KERNAL's IEEE calls, so it knows the name, the channel, the direction and the byte counts. |
| **SD card image** | `-sdcard <image>` | **Blocks only.** The ROM's own FAT driver runs inside the emulated machine and talks to the card over SPI. The emulator sees `CMD17`, an LBA and 512 bytes — never a name. |

They are mutually exclusive by default: `-sdcard` turns host-filesystem access off unless you also
pass `-hostfsdev`. `-fsroot` sets the host directory the machine sees — it does **not** attach a
card, so with `-fsroot` alone the SD tabs are legitimately empty and say so.

The **Files** tab shows both, in separate sub-tabs, so it is always clear which one is in play.

Its host-filesystem half keeps an always-on **history** of opens, closes, directory listings, DOS
commands and the status each produced. That history is the point: a file operation erases itself
when it completes, so a list of *currently open* channels is empty almost all the time, and a
directory listing or a failed open would otherwise flash past unseen. The history is kept whether
or not capture is on, because file operations are rare enough to record for free.

For the SD image, ADD closes the gap by parsing the filesystem *itself*: when the card is attached
it reads the image's partition table, BPB, FATs and directory tree — including long filenames — and
maps every cluster back to a path. Block traffic then resolves to `/GAMES/FOO.PRG + 2048`, and the
file list (**Storage**) shows how many bytes of each file the machine has actually read or written
this session, listing the files it touched first so they stand out from the ones that merely exist.
The **SD Card** tab keeps an always-on history of block reads and writes, merged per file.

The index follows changes to the image. When the machine writes to a FAT or a directory, or reads
a block the index thinks is free but the FAT says is allocated (the image was changed on the host),
the index is rebuilt before the next file read is credited. Per-file counts survive a rebuild, and
blocks a save wrote before its directory entry existed are credited to the file once it appears.
With *Index the filesystem* turned off in Settings, a changed index is marked **STALE** instead
and rebuilt by hand.

#### Performance budgets

The 6502 never idles. It burns every cycle of a frame whether your code is working or spinning on
a vsync flag, so "cycles per frame" is always 100% and tells you nothing. The **Performance**
panel answers the question you actually have — *how much of the frame is my code using, and how
much room is left?* — by telling **work** apart from **waiting**.

Pick a target frame rate and it shows the split against that budget: a stacked bar of work,
interrupt time and idle drawn to the width of the budget, so overrunning visibly runs off the end
rather than quietly rescaling. Headroom is reported in cycles *and* scanlines, which is the unit
most X16 code is written in. On an 8 MHz machine a VGA frame is exactly 134,400 cycles, or 256 per
scanline.

`Target FPS` asks how many vsyncs your frame work may span. The frame period is fixed by VERA, so
asking for 30 fps does not make frames longer — it means the work may take two of them and the
budget doubles. A target faster than the machine scans is the opposite question ("must this fit in
half a frame?") and gets a fractional budget.

The Profile panel has the same `Target FPS` control, and it is the same setting. A recording that
measured work against waiting keeps each vsync's work, so changing the target judges it again
without recording it again, including a saved run reopened later. At 30 fps the summary reports the
busiest *game frame* (two vsyncs summed) against two vsyncs' budget, and the waterfall, which still
shows one vsync with its vblank, notes the game frame that ends at the vsync on screen.

Below that: a per-frame history graph with the budget drawn across it and overruns in red; rolling
statistics over 1s / 10s / 30s / 60s / session with min, mean, p50, p95, p99, max and budget
overruns; and a **breakdown** attributing cycles to named routines. Zones can be drawn by address
— or picked straight off a symbol from your `.dbg`, since nobody knows the extent of
`sprite_update` by heart — and a zone can be flagged *idle* to declare "cycles here are waiting".

Waiting is found automatically: `WAI`, plus a store-free tight loop, which covers polling `$9F27`
and polling a flag an IRQ handler sets. It cannot see a wait loop that stores or calls a
subroutine — mark those as an idle zone, or bracket the real work with `$9FBC` markers from the
guest for exact attribution. [docs/perf-budget.md](docs/perf-budget.md) documents the model and
its limits in full.

Everything here is also available over DAP — see
[Profiling the guest](#profiling-the-guest-how-much-of-a-frame-is-your-code-using) — so CI can
watch for regressions without a human reading a panel.

The panel is open and docked with the other bottom-row views by default, so a normal `-imgui`
session profiles from boot — the numbers are only useful if they are already there when you go
looking. That costs the running machine an add and a table lookup per instruction; close the tab
and it stops.

### Source-level debugging with cc65

Build with debug info, and the emulator will show you your own source instead of raw disassembly.

Build, in assembly:

```
ca65 --debug-info -o myprog.o myprog.s
ld65 -C myprog.cfg --dbgfile myprog.dbg -o myprog.prg myprog.o
```

Build, in C:

```
cl65 -t cx16 -g -Wl --dbgfile,myprog.dbg -o myprog.prg myprog.c
```

Run:

```
x16emu -imgui -prg myprog.prg -run -dbgfile myprog.dbg -srcpath ./src
```

There are three ways a `.dbg` gets loaded:

* `-dbgfile <file.dbg>` loads one explicitly at start-up.
* **File → Load debug info...** (Settings → Debug info) loads or replaces one while the emulator
  runs, from a file browser on Windows or a typed path. The `.dbg`'s own folder becomes a source
  folder, so sources beside it need no further setup. A profile recording already made is named
  again from the new file.
* Whenever the machine loads a program from the host filesystem — `-prg`, a BASIC `LOAD`, or a DOS
  shortcut like `/PROG.PRG` — the `.dbg` sitting beside it is merged automatically. The rule is
  simply to swap the extension: `myprog.prg` → `myprog.dbg`. Debug info describing the address
  range being replaced is dropped first, so an overlay loading over another module takes over its
  addresses, and swapping the first one back restores it.

Runtime loading follows the debugger: it happens whenever the debugger is enabled. `-no-dbgauto`
turns it off, and `-dbgauto` forces it on without the debugger. It is worth turning off for
software you do not trust, because the file being read is chosen by the emulated program, and a
`.dbg` can name source paths anywhere on the host.

Two limits are worth knowing. Loads that do not use the KERNAL's block-transfer path are not
noticed — `VERIFY`, loading into VRAM, and loading into `$9D00`–`$9FFF` all fall back to
byte-at-a-time reads. And editing a `.dbg` while the emulator is running has no effect, because
each file is merged once; restart the emulator after a rebuild.

Because a `.dbg` only records source *file names*, the emulator locates the actual `.s`/`.c` files
by searching, in order: the path stored in the `.dbg`, the directory of the `.dbg`, each
`-srcpath <dir>` you passed (most recent first), the directory of the loaded program, and finally
the current directory.

**C programs show the C.** cc65 compiles `myprog.c` to `myprog.s` and assembles that, and
with `-g` the `.dbg` describes the same bytes twice: once against your C statements and once
against the generated assembly, instruction by instruction. The debugger prefers the C, so the
Source panel follows your `.c` file and breakpoints set on a `.c` line land at the start of that
statement. The generated `.s` is left out of the source panel's **Open…** list, since `cl65`
deletes it on the way out; a `.s` you wrote yourself is still offered, and so is one you kept.
The disassembly is unaffected — it still aligns on the real instruction boundaries.

Stepping runs a whole C statement per press. F10 steps over a call — `printf(...)` and
everything it does is one press — and F11 steps into one, landing on the first line of the
function. Both fall back to stepping one instruction at a time when the debug info has no C in
it, so assembly projects step exactly as they always did; the Source panel has a **Step by
line** toggle if you want the instruction-at-a-time behaviour for C too. The Disassembly panel
is unaffected either way.

What you do *not* get for C yet is data: locals, parameters and watch expressions still have to
be read as raw memory, because nothing here decodes cc65's software stack or its type records.
Globals work, as they are ordinary labels.

**Banked code is partly handled.** A `.dbg` does not record which RAM bank a `$A000`–`$BFFF`
segment belongs to. When the running machine loads a program, the emulator notes which RAM bank was
mapped as the first byte landed, and associates that bank with the segment — but only when the
load's start address and size identify exactly one segment. A file containing several segments, or
one whose size does not match a segment, leaves those segments bank-unknown. Nothing consumes that
association yet; it is recorded for the debugger front-ends still to come.

### Remote debugging with DAP

`-debugport [<port>]` starts a [Debug Adapter Protocol](https://microsoft.github.io/debug-adapter-protocol/)
server over TCP, on port **9009** by default, so an IDE such as VS Code or Visual Studio can
attach for source-level debugging. It speaks standard `Content-Length`-framed JSON, so any
compliant DAP client works.

```
x16emu -debugport -prg myprog.prg -run -dbgfile myprog.dbg -srcpath ./src
x16emu -debugport 4711 ...           # pick your own port
x16emu -debugport -imgui ...         # attach an IDE and watch the panels at the same time
```

The emulator runs immediately on launch; it does not auto-pause waiting for a client.

A minimal VS Code attach configuration looks like this — note that the `type` value depends on
which DAP extension you wire it up to, as no editor extension is bundled with the emulator:

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Attach to X16 Emulator",
      "request": "attach",
      "type": "x16",
      "host": "localhost",
      "port": 9009
    }
  ]
}
```

#### Ending a session

What Stop does depends on how the session began, as the protocol defines it:

| Session began with | `terminate` or `disconnect` |
| --- | --- |
| `launch` | Closes the emulator |
| `attach`, or neither | Ends the session and leaves the emulator running |

`terminateDebuggee` on a `disconnect` overrides this in either direction. A dropped connection
never closes the emulator. Use an `attach` configuration to keep the machine running after you
stop debugging.

#### What the server supports

Standard requests: `initialize`, `launch`, `attach`, `configurationDone`, `threads`, `stackTrace`,
`scopes`, `variables`, `setVariable`, `setBreakpoints`, `setFunctionBreakpoints`,
`setInstructionBreakpoints`, `setDataBreakpoints`, `setExceptionBreakpoints`, `exceptionInfo`, `breakpointLocations`,
`continue`, `next`, `stepIn`, `stepOut`, `pause`, `cancel`, `goto`, `gotoTargets`, `stepInTargets`,
`evaluate`, `setExpression`, `completions`, `readMemory`, `writeMemory`, `disassemble`,
`loadedSources`, `source`, `restart`,
`disconnect` and `terminate`.

`cancel` with a `requestId` ends a pending `x16/step` or `x16/runTo`: that request is answered with
`success: false` and `message: "cancelled"`, and the machine stops where it got to. An id that has
already been answered, or was never used, changes nothing, and the server sends no progress events
for a `progressId` to name.

`evaluate` takes the `clipboard` context, which runs nothing a hover could not and returns
`bp_list`, `watch_list` and `vram ADDR COUNT` whole, where the console caps them.

`format` is honoured on `variables`, `evaluate`, `setVariable`, `setExpression` and `stackTrace`.
Values default to both bases, `$12 (18)`. `{"hex": true}` gives `$12` and `{"hex": false}` gives
`18`. Flags, labels, console listings and `bank:addr` values have no second base and are unchanged,
and in a stack frame's name `hex` applies to the offset from the label.

Custom requests: `x16/status`, `x16/step`, `x16/runTo`, `x16/readLog`, `x16/saveState`, `x16/loadState`, `x16/registers`, `x16/callStack`, `x16/locals`, `x16/searchMemory`, `x16/audio`, `x16/setVoiceMute`, `x16/io`, `x16/ioTrace`, `x16/ioCapture`, `x16/interrupt`, `x16/sprites`, `x16/palette`, `x16/tilemap`, `x16/sourceLocation`, `x16/sendKey`, `x16/type`, `x16/joystick`, `x16/screen`, `x16/screenshot`, `x16/vera`, `x16/perfStats`,
`x16/perfConfig`, `x16/spriteMuxStats`, `x16/spriteMuxConfig` and `x16/sdcard` (card state, the image's file index with per-file byte counts,
and the block history; `x16dbg sd`). The server also emits a custom `x16/perfBudgetOverrun` event. Clients can detect
the profiling surface from the `supportsX16PerfStats` capability in the `initialize` response.

Refresh events are coalesced and sent from the server's poll, and a CPU store never causes one.
`loadedSource` reports `.dbg` sources and label files arriving, reloading or going, by any route; `loadedSources`
lists label files too for a DAP client, with `origin` set to `label file`. A client that sets `supportsInvalidatedEvent` gets
`invalidated` after a state load, a `goto`, or a register or memory write from another front end. One that sets
`supportsMemoryEvent` gets `memory` after a write from another front end, a `setVariable` or `setExpression` that
changes memory, or a program load. VRAM ranges use a `vram:` reference.

Four scopes are exposed on every stack frame: **Registers** (including the 65C816 extras and the
current RAM/ROM bank), **Virtual Registers** (R0–R15), **Zero Page** and **Stack**. Memory reads
and writes use 24-bit addresses, so the high byte selects the 65C816 program bank on a GS machine.

##### Reading and writing VRAM

VERA's video RAM is not in the CPU map — the CPU reaches it only through the data port, one
auto-incrementing byte at a time — so `readMemory` and `writeMemory` take a `vram:` prefix on
`memoryReference` to address VERA's 17-bit space directly:

```
readMemory  { "memoryReference": "vram:1B000", "count": 32 }
writeMemory { "memoryReference": "vram:1B000", "data": "3q2+7w==" }
```

VRAM addresses default to hex, with `$` and `0x` accepted too; a bare reference is still a CPU
address. The reply's `address` is a plain number, as the protocol defines it, so a VRAM read also
returns `x16MemoryReference` (`vram:0x1B000`). Page through VRAM with that and an `offset`, because
the bare number would read the CPU map. This is the only way to write VRAM over DAP, and unlike the
`vram` console expression it is not capped at 128 bytes and returns binary rather than text. A read
that runs past the top of the address space returns what exists and counts the rest in
`unreadableBytes`.

A reference that cannot be parsed is now rejected. It used to fall back to address 0, so a typo
answered `success: true` with the bytes from the wrong memory and nothing to say so.

#### Instruction breakpoints and banks

`setInstructionBreakpoints` takes an `instructionReference` in either form:

```
setInstructionBreakpoints { "breakpoints": [ { "instructionReference": "33:A555" } ] }
setInstructionBreakpoints { "breakpoints": [ { "instructionReference": "0x33A555" } ] }
```

`bb:aaaa` names a RAM/ROM window bank explicitly and means exactly what `-bp bb:aaaa` means, hex on
both sides. In the packed 24-bit form the high byte is read as the machine could have produced it:
the 65C816 program bank on a GS, and the window bank otherwise, since `read6502` forces the program
bank to zero elsewhere. A bare 16-bit address names no bank and breaks in whichever one is mapped.

Naming a bank for an address the window registers do not reach — anything below `$A000`, or a
non-zero GS program bank — is refused with `verified: false` and a `message`, as is giving the bank
twice. Previously a banked reference was recorded against the *program* bank, which on a non-GS
machine is always zero, so the breakpoint matched nothing while the client had been told
`verified: true`. An `offset` displaces the address within its bank and no longer carries into it.

#### Conditional breakpoints

Put a condition string on a breakpoint in `setBreakpoints`. It is an expression in the language of
`evaluate`, and the breakpoint stops when it is non-zero.

* **Operands:** `A`, `X`, `Y`, `SP`, `P`, `PC`, `R0`-`R15`, `rambank`, `rombank`, `byte[e]`, `word[e]`,
  `vbyte[e]`, `bank:addr`, symbols and numbers.
* **Operators:** C's, with C's precedence: `||`, `&&`, comparisons, bitwise, shifts, arithmetic and
  unary `-`, `!`, `~`.
* **Pin to a bank:** a top-level term like `bank == 2`, `bank 2` or `rombank == 3` arms the breakpoint
  for that bank rather than being tested. Decimal or `$XX`/`0xXX`.

```
A == $05
byte[$1234] != 0
word[$0002] >= $0100
bank == 0 && byte[$1234] != 0
A == 1 && X > 3 && rambank != 4
((word[ptr] + Y) & $FF) == 0
```

A single test may also name a bare `$ADDR` to mean `byte[$ADDR]`. Beside other terms that is refused,
since in an expression `$ADDR` is a number.

A `hitCondition` of `"5"` or `">= 5"` stops from the fifth hit on. Source, function and instruction
breakpoints all take these.

A breakpoint that cannot be applied comes back `verified: false` with a `message`, and nothing is
armed. That covers a condition that cannot be read, and one that differs from a breakpoint another
owner already has at the same address, since a condition belongs to the address.

A condition that cannot be evaluated while running, such as a division by zero or a symbol a reload
removed, **stops the machine**. The `stopped` event and `x16/status` carry `conditionError` with the
`condition` and a `message`, so a broken condition cannot pass for one that was never true.

#### Data breakpoints

`dataBreakpointInfo` offers a watch for an address, an `R0`-`R15` virtual register (both bytes) or a
stack entry. CPU registers and zero-page rows have no single address, so their `dataId` is null.
With `asAddress`, `name` is a CPU address, decimal or `0x` hex, or a `vram:` reference. `bytes` widens
the watch to a range, and a range that runs off the end of its memory has a null `dataId`. A CPU
watch covers whichever bank is mapped, so a range may cross `$A000` or `$C000`. `x16Bank` pins it to
one RAM or ROM bank, for a range inside `$A000-$BFFF` or `$C000-$FFFF`. Its `dataId` ends in `@bank`.

`setDataBreakpoints` takes `write`, `read` or `readWrite` access (VRAM is `write` only), a
`condition`, and a `hitCondition` of `"5"` or `">= 5"`, which stops from the fifth access on.
Accesses the condition filters out are not counted.

A condition is a byte comparison such as `== $05` on a one-byte watch, or an expression on a watch of
any length. An expression can use everything a breakpoint condition can, plus the access: `val` (the
byte), `addr`, `is_read` and `is_write`. `PC` is the instruction making the access.

```
val == $FF && rambank == 2
is_write && addr >= $0410 && val != 0
PC < $C000 && val & $80
```

#### Running to a place

`x16/runTo` runs a paused machine to one target and answers when it stops:

```
x16/runTo { "address": "$0810" }
x16/runTo { "address": "04:A000" }
x16/runTo { "address": "sym:main", "timeoutMs": 2000 }
x16/runTo { "file": "main.s", "line": 12, "bank": 2 }
```

`bank` pins a target in the RAM or ROM window, and a symbol or line that knows its bank pins it
too. A line with code in several places is refused and lists them. The reply has `completed`,
`arrived` and `reason`: `target` on getting there, otherwise what stopped it first, which also
ends the run. At `timeoutMs` (default 5000, at most 30000) the reply has `completed: false` and
the machine keeps going towards the target. It is refused while another client's step is running,
and a session ending releases its own.

#### Expressions you can evaluate

Reads work anywhere an editor evaluates, including hovers and watches. The commands that change
the machine or its breakpoints (`reset`, `bp_add`, `bp_remove`, `bp_clear`, `watch_add`,
`watch_remove`, `watch_clear`) run only from the debug console, so resting the mouse on a word
cannot trigger one. An expression that is not recognised is an error.

| Expression | Result |
| --- | --- |
| `$C000`, `$01C000`, `0xC000` | The byte at that CPU address (24-bit; high byte is the 65C816 bank) |
| `A`, `X`, `Y`, `SP`, `PC`, `P` | Register values, sized for the current CPU mode |
| `regs_all` | A one-line summary of every register |
| `vram ADDR [COUNT]` | VERA VRAM bytes, from a 17-bit hex address (capped at 128; for bulk or binary access use `readMemory` with a `vram:` reference) |
| `vera_reg` | All 32 VERA registers |
| `vera_line LINE` | Both layers as they stood when that display scanline (decimal, 0–479) was drawn: on or off, the row shown, and their registers. The way to catch a raster split. A line not drawn yet is an error, and under `-warp` this is the last frame drawn, one in 64 |
| `bp_add ADDR`, `bp_remove ADDR`, `bp_list`, `bp_clear` | Manage breakpoints |
| `watch_add [BANK:]ADDR [LEN]`, `watch_remove [BANK:]ADDR`, `watch_list`, `watch_clear` | Manage write watchpoints, in every bank or one |
| `reset` | Reset the machine |

A name from a loaded `.dbg` evaluates too: a label to its address, an equate to its value. Case
does not matter. A register or command of the same name takes priority, so `x` is always the X
register. Bank constants (`RAM_BANK*`, `BANK_*` or `*_BANK`, valued 0–255) are kept for bank
mapping and do not evaluate.

Anything else is an expression. Expressions never change the machine:

| | |
| --- | --- |
| Operators | `\|\|` `&&` `\|` `^` `&` `==` `!=` `<` `<=` `>` `>=` `<<` `>>` `+` `-` `*` `/` `%`, unary `-` `!` `~`, and parentheses, with C's precedence |
| Numbers | `$C000`, `0xC000`, `49152` |
| Registers | `A` `X` `Y` `SP` `P` `PC` `R0`-`R15` `rambank` `rombank` |
| Memory | `byte[e]`, `word[e]`, `vbyte[e]` (VRAM), `byte[bank:addr]`, `word[bank:addr]`, or `bank:addr` alone for a byte |
| Symbols | `name`, `name+4` |

* Values are unsigned 32-bit and wrap, so `-1` is `$FFFFFFFF` and is not less than 0. Division
  and modulo are unsigned, and by zero are errors. A shift by 32 or more gives 0.
* `&&` and `||` give 0 or 1 and skip their right side when the left decides.
* A bare word is a register, then a symbol, and never hex: write `$BEEF`. A decimal has no leading
  zero, so `0400+1` is an error.
* A whole expression that is `$C000`, or hex starting with `0` such as `0400` or `0`, is the
  console's memory peek. In a larger expression `$C000` is the number, so read memory there with
  `byte[$C000]`.
* `bank:addr` is an X16 RAM or ROM bank, read without switching to it. Hex needs its `$`:
  `byte[2:$A000]`. Inside `byte[]` and `word[]` each half is a whole expression. Elsewhere it is one
  operand that reads a byte, so `2:$A000+1` adds 1 to that byte. A symbol in a bank keeps that bank
  through `+` and `-`. The high byte of a 24-bit address is the 65C816 bank.

`setExpression` assigns to a register, `byte[]`, `word[]`, `vbyte[]` or `bank:addr`. The value is
an expression, cut to fit the target, and the reply shows what the target now holds. A CPU write
cannot name a bank, so a target in a bank that is not mapped is refused. `completions` offers
register and symbol names.

#### Scripting input for automated tests

Three custom requests let a script drive the machine, which is what makes automated regression
runs of a game practical:

| Command | Arguments | Effect |
| --- | --- | --- |
| `x16/sendKey` | `key` (SDL key name like `"Return"`/`"A"`/`"Left"`, or a numeric scancode), `action` (`"press"` (default), `"down"`, `"up"`), optional `modifiers` (array of key names held around the key) | Injects a key event through the same path as a physical key press. |
| `x16/type` | `text` (string), `paste` (bool) | Types a string as key presses through the SMC keyboard queue, one PS/2 code per frame in the KERNAL's active layout, after anything still being typed; `x16/status`'s `typing` counts the bytes left. Supports the `\Xnn` hex escape. `paste: true` puts it in the KERNAL keyboard buffer at once instead, like a clipboard paste. |
| `x16/joystick` | `index` (port 0–3), `buttons` (array of `up`, `down`, `left`, `right`, `a`, `b`, `x`, `y`, `start`, `select`, `l`, `r`), optional `mask` (raw 16-bit active-low), `enabled` (`false` releases the port back to a physical controller; `true` on its own connects one with nothing held) | Holds or releases a virtual SNES controller. Buttons not listed are released, so one request sets the whole held state. |

`x16/joystick` needs no gamepad and no `-joy1`..`-joy4` flag: driving a port enables it, so a
headless CI machine can play a game that reads the controller. Sending neither `buttons` nor
`mask` reports the port's state without changing it, which is how a test asserts what it just
pressed. Every request answers with the resulting `mask`, the held `buttons`, and whether a
physical controller is bound.

While a port is held its shift register behaves as an attached controller's does, so the KERNAL
reports a joystick present — `JOY(1)` reads `$00` with nothing held rather than `$FF`. Releasing
it with `enabled: false` makes the port read empty again.

There is also `x16/registers`, which returns the full CPU, KERNAL and VERA state as JSON in one call.

`x16/status` reports where the machine is in emulated time: `frame` and `framesTotal` (completed
frames, counted at the same point as `-input` script frames), `cycles` (emulated CPU cycles, all
three 64-bit), `paused`, and `atFrameBoundary` (paused where a frame ended, with nothing run
since; a stop mid-frame, at a breakpoint for instance, reports `false`), `deterministic` and
`seed` (see below). With `"hash": true` it adds `hash`, described below, and with
`"screenHash": true`, `screenHash`: a hash of the picture as last drawn, which is output rather
than machine state (under `-warp` it is redrawn one frame in 64). `x16dbg status` prints
them. A paused machine answers requests as they arrive, so a script that pauses and polls pays a
round trip, not a sleep, per request.

`x16/step` runs a paused machine for a number of whole frames and answers when it stops, with
memory read at that point:

```jsonc
{ "frames": 4,                                          // default 1
  "joysticks": [ { "index": 0, "buttons": ["right", "a"] },  // as x16/joystick: buttons, mask, enabled
                 { "index": 1, "enabled": false } ],
  "read": [ { "addr": "0x0400", "len": 64 },
            { "addr": "0xA000", "len": 32, "bank": 5 },  // bank: x16 RAM bank for $A000-$BFFF
            { "addr": "vram:1FC00", "len": 1024 } ],
  "audio": true,                                        // or { "keyOff": true }; default off
  "events": false }                                     // stopped/continued events; default off
```

The joysticks are set before anything runs, and stay as set after the step, as with
`x16/joystick`. The machine then stops where the last frame ends, at the same point as `-input`
script frames, and the reply carries `framesRun`, `reason`, `frame`,
`framesTotal`, `cycles` and `reads` (base64, one per region, at most 32K in all). `reason` is
`frames` when the count ran out; a breakpoint, watchpoint or `pause` ends the step early and says
so, and `continue` or another run-control request ends it as `cancelled`. If the machine was
paused mid-frame, the rest of that frame counts as the first. `"hash": true` adds the state
`hash`. The machine must be paused, and a `-testbench` run is refused because without video it
has no frames; use `-hidden`, which still draws every frame but skips copying it to the hidden
window, the fastest way to run frames. In `x16dbg`'s interactive mode, `break` and then
`frames 4 1 right a` does the same.

`"audio"` adds what the program told the sound chips to play during the step, without changing
anything: the machine runs, and hashes, the same with it on or off.

```jsonc
"ym":  [ { "frame": 0, "channel": 0, "ops": 15, "kc": 74, "kf": 0, "voice": 1119398731 },
         { "frame": 6, "channel": 0, "off": true } ],   // key-offs only with { "keyOff": true }
"pcm": [ 6 ]
```

`ym` lists the YM2151 key-ons in order: every write to register `$08` with an operator bit set.
`frame` counts from 0 within the step, `ops` is the operator mask (bits 3-6 of the write, M1 C1
M2 C2 from bit 0), and `kc` and `kf` are the channel's key code and 6-bit key fraction. `voice` is
a 32-bit FNV-1a hash of the channel's sound-defining registers at that moment, `$20`+ch and, for
operators M1 M2 C1 C2, `$40` `$60` `$80` `$A0` `$C0` `$E0` + op×8 + ch, so the same instrument
gives the same `voice` whatever note it plays. With `{ "keyOff": true }` writes that key every
operator off are listed too, as `"off": true`. `pcm` holds the frames in which the program wrote
to an empty VERA PCM FIFO, at most once a frame: the start of a sample. A step keeps up to 512
YM events; any more are counted in `ymDropped`. Writes made by the debugger are not counted.

`x16/saveState` and `x16/loadState` keep the whole machine in memory under a name the client
picks, or in a file:

```jsonc
{ "slot": "level3", "hash": false }   // hash: add the state's hash to the reply
{ "path": "C:/states/level3.x16s" }   // or a file, opened by the emulator
```

`x16/saveState` takes the machine as it stands. It must be paused at a frame boundary (after an
`x16/step`; after a `pause`, `x16/step {frames: 1}` gets there), so every state starts a frame.
`x16/loadState` works from any pause, a breakpoint mid-frame included, and leaves the machine
paused at the saved frame. Both reply with `slot` or `path`, `size`, `frame`, `framesTotal` and `cycles`;
`frame` and `cycles` belong to the machine and go back with it, while `framesTotal` keeps counting
every frame this process has run. Saving the same slot again replaces it; there are 64 slots, and
they last as long as the emulator process. A state is about 0.7 MB with the default 512 KB of
banked RAM, and a load takes well under a millisecond. Saving changes nothing: a machine that
was saved runs on exactly as one that was not. In `x16dbg`'s interactive mode, `save level3` and
`load level3`; an argument with a folder in it or ending in `.x16s` is a file instead.

A state file holds the same bytes as a slot, and loads only into a machine that matches the one
that saved it:

* the same **layout version**: what the state's bytes mean. It is a number kept in
  `src/savestate.c`, raised only when what a state holds changes. A state's bytes do not depend
  on the compiler or target, so a state saved by any build of the same layout version reads the
  same;
* the same **ROM** and **cartridge**, which a state does not hold;
* the same **configuration**: CPU, `-mhz`, `-ram`, `-via2`, `-disable-ym2151-irq`,
  `-midline-effects`, hostfs on or off, and an SD card attached or not.

A state saved by another **machine version** (a second number in `src/savestate.c`, raised when
a change alters how the emulated machine behaves) still means what it did, but the machine would
not run on from it as it did when it was saved. `x16/loadState` refuses it unless asked with
`"allowBehaviourChange": true`; the F1 slot key loads it and says so in the title bar. A state
saved by another **toolchain** (compiler and version, target, Debug or Release) loads, since it may
run on differently but usually does not. Either way, loaded or refused, `x16/loadState` says who
saved it, and the console notes each such writer once:

```jsonc
"machine": { "saved": 1, "current": 2, "savedToolchain": "fafd4819", "currentToolchain": "fafd4819",
             "behaviourChanged": true, "toolchainChanged": false }
```

Changes outside the machine (the debugger, DAP, the window, keys, sound sent to the host) leave
both versions, so states survive them unflagged. `x16/status` reports `layout`, `machine`,
`toolchain`, the `build` a state from this emulator names, and `sourceId`, a hash of its sources.

A state that does not match the three requirements above is refused with what differs, and the machine is left as it was. Slots are checked
the same way, so a slot saved before attaching an SD card does not load after it. Options that only
set what the machine starts with (`-prg`, `-nvram`, `-seed`) or how the host shows and plays it
(`-warp`, `-sound`, `-scale`) do not matter. To carry on exactly as the saved machine would have,
start the loading process with `-deterministic` too. Saving to a file replaces it; a save that
fails part-way leaves an incomplete file, which a load refuses.

A state holds the CPU, all RAM and banked RAM, cartridge RAM, VERA (with its sound and its
renderer part-way through a frame), the YM2151, both VIAs, the controller ports and what the
virtual pads hold, the SMC, the RTC and its NVRAM, the PS/2 queues, and the SD card interface.
It does not hold host-side things:

* **files**. `x16/saveState` is refused while a hostfs file is open or a transfer is part-way
  through, since a state that thinks a file is half-read could not be put back. An SD card
  image's contents are not saved either: a load restores where the machine was in talking to
  the card, not what is on it. Give each instance its own image;
* the **debugger**. Breakpoints, the DAP session and the panels are left as they are; profilers
  and recorders start again;
* the **audio output queue**, which is emptied, so what plays next is the loaded machine's;
* **typed text** still waiting to go in (`x16/type`), which a load drops.

After any load, `-nvram` and a cartridge's NVRAM are never written back, since the files would
record a history that did not happen. A machine with `-serial` or `-midicard` cannot be saved yet.

#### Reproducible runs: `-deterministic`

With `-deterministic`, the same build, the same starting point and the same input over DAP give
the same machine on every run, frame for frame. It takes nothing from the host that could change
what the machine does:

* uninitialized RAM, VRAM and cartridge RAM are filled from a seed (`-seed <n>`, 0 if not given)
  rather than from the clock;
* physical game controllers are never opened (`-nohostjoy` on its own does just this), and the
  host keyboard and mouse are ignored. Input comes only over DAP, and lands at a fixed point
  only when it is sent while the machine is paused: `x16/step`'s `joysticks`, or `x16/joystick`
  and `x16/type` sent between steps. Sent to a running machine they apply wherever the
  connection happens to be read;
* hostfs `LOAD`/`SAVE` cost no emulated time; normally the time the host took is charged as
  cycles, which moves every later frame by a host-dependent amount;
* the sound chips run at a fixed rate whether or not an audio device opens, `-sound none`
  included. Without one, nothing would drain the PCM FIFO, and a program that waits on it would
  see a different machine;
* `-nvram`, and a cartridge's NVRAM, are read but never written back, so instances can share
  the files;
* `-rtc` and `-midi-in` are refused, since both take input from the host.

`hash` (in `x16/status`, `x16/step` and the state requests) is a 64-bit hash, as 16 hex digits,
of everything a save state of the machine would hold but the ID of the build writing it: two
machines with the same hash would save the same state, and the same machine hashes the same in
any build of one layout version. Hostfs directory listings with timestamps still show the host's file times, and an SD card
image is a host file: give each instance its own copy. `testbench/test_determinism.py` checks a
replay, `-warp` against no warp, a run with an audio device against one without, a hostfs
`LOAD`, and the recorded audio output. `testbench/test_savestate.py` checks that a restored
machine, in the same process or a fresh one, carries on frame for frame as the saved one did.

#### Profiling the guest: how much of a frame is your code using?

The 6502 never idles — it burns every cycle of a frame whether your code is working or spinning
on a vsync flag — so "cycles per frame" is always 100% and tells you nothing. The emulator
therefore classifies cycles as **work** or **waiting**, and reports the work against a frame
budget. It measures VERA's VRAM bandwidth alongside, because a program can have cycles to spare
and still run out of bus. See [docs/perf-budget.md](docs/perf-budget.md) for how the
classification works, what the bandwidth model is derived from, and where each can be fooled.

| Command | Arguments | Effect |
| --- | --- | --- |
| `x16/perfStats` | optional `windows` (array of seconds, or names like `"30s"`/`"session"`), `includeZones` (default true), `includeFrames` (raw per-frame samples, oldest first) | Returns the budget, the last completed frame, rolling statistics — min/mean/p50/p95/p99/max, budget overruns and the worst one — per window, and a `bandwidth` object with VERA's VRAM traffic. Asking arms both if they were off. |
| `x16/perfConfig` | `enabled`, `targetFps`, `idleMode` (`"auto"`/`"markers"`/`"none"`), `historyFrames`, `overrunEvents`, `zones` (array of `{name, start, end, bank, idle}`), `reset` | Configures the above. `zones` replaces the address zones wholesale. |
| `x16/perfHist` | `enabled`, `caller` (`{start, end}`), `reset`, `dump` (path) | The whole-program cycle histogram: totals and a task table. `dump` writes the counts to a file. |
| `x16/hostPerf` | `reset` | Where the host's time goes per emulated frame: by section and panel, with spikes and the worst frames. |
| `x16/capture` | `start` (`{frames, seconds, onMarker, recorders}`), `stop`, `load` (path), `export` (`{folded, json, trace, run}` paths), `top` | Records a stretch of running and reports where the guest's time went by routine. Answers at once with the state; poll until it is `done`. |

The **`bandwidth`** object answers the other half of "what is eating my frame?": what VERA's VRAM
bus did, rather than what the CPU did. It reports per-layer fetches and bytes, the CPU's own
traffic through `$9F23`/`$9F24` — the one piece of VERA bandwidth a program controls directly —
and VERA FX amplification, where one `sta` can move four bytes.

Its headline is `peakLineClocks` against `lineClocks` (800), **not** a percentage of VERA's total
bandwidth: a frame uses maybe a fifth of the chip's 100 MB/s, so percent-of-peak would be true and
useless. One scanline is the window a line's fetches must fit in. Sprites are last on that bus, so
`spriteBusHeadroomClocksAtPeak` is what the sprite renderer was really competing for.

Every clock figure in `bandwidth` is **bus occupancy**, and `clockUnits` says so. That is a
different clock from the one the sprite views report: sprite render time is wall clock and runs
about ten times higher, because it ticks while the renderer paints with the bus idle. Convert
before comparing the two — sprite render time has its own view in the VERA panel under
**Multiplex → Render time**.

The emulator also pushes an **`x16/perfBudgetOverrun` event** when the guest misses its budget,
coalesced to at most one per second with a count and the worst frame in that period — so tooling
can spot a regression without polling.

`targetFps` asks *how many vsyncs your frame work may span*. The frame period is fixed by VERA, so
asking for 30 fps does not make frames longer: it means the work may take two of them, and the
budget doubles. A target faster than the machine scans is the opposite question — "must this
routine fit in half a frame?" — and gets a fractional budget. On an 8 MHz machine a VGA frame is
exactly 134,400 cycles, or 256 per scanline.

Profiling costs the running machine an add and a table lookup per instruction. The Performance
panel is open by default, so `-imgui` profiles from boot and closing the tab stops it; without the
panel, nothing is collected until a DAP client asks.

#### x16dbg, the bundled command-line client

`tools/x16dbg` is a small .NET 8 console DAP client, useful for poking at a running emulator
without an IDE and for scripting.

```
dotnet run --project tools/x16dbg                       # interactive
dotnet run --project tools/x16dbg -- mem 1030-1040      # one-shot
dotnet run --project tools/x16dbg -- -host 127.0.0.1 -port 9009
```

Options are `-host <ip>` (default `127.0.0.1`), `-port <port>` (default `9009`), `-i` to force
interactive mode, and `-h` for help. With no command it drops into an interactive prompt.

Commands, in both modes: `step`/`s`, `continue`/`c`, `break`/`b`, `status`/`t`, `reset`,
`regs`/`r`, `setreg <reg> <hexval>`, `mem <addr>-<end>` or `mem <addr> <len>`,
`setmem <addr> <hexdata>`, `vram`/`v` and `setvram` for VERA's video RAM, `joy`/`j` to drive a
controller port, and `bp add|remove|list|clear <addr>`. Addresses are hex.

```
> b
! STOPPED (pause)
  PC=$C1C6  A=$02 (  2)  X=$FF (255)  Y=$0A ( 10)
  SP=$F0  P=$24 [--B-DI--]  RAM Bank=$00  ROM Bank=$00
> bp add 080D
> mem C000-C00F
  C000: A9 00 85 00 A9 01 85 01 A9 00 8D 00 02 A9 00 8D  |................|
> c
```

`vram` reads VERA's 17-bit video RAM, which is not in the CPU map — so `mem 1B000` and
`vram 1B000` are two different memories at the same number — and `setvram` is the only way to
write it. Both echo the bytes back after a write:

```
> vram 1B000 10
  1B000: DF 64 20 64 20 64 20 64 20 64 20 64 E9 64 20 61  |.d d d d d d.d a|
> setvram 1F9C0 CAFEBABE
Wrote 4 bytes to vram:1F9C0
  1F9C0: CA FE BA BE                                      |....            |
```

`joy <port 1-4>` drives a virtual SNES controller with no gamepad attached and no `-joy1`..`-joy4`
flag. The button list is the complete held state, so anything left off it is released:

```
> joy 1 right a
  Joystick 1: right a
    mask=$FF7E  source=virtual
> joy 1 start          (right and a let go)
> joy 1                (query, changes nothing)
> joy 1 none           (connected, nothing held — JOY(1) reads $00)
> joy 1 release        (port empty again — JOY(1) reads $FF)
```

Buttons are `up down left right a b x y start select l r`.

One caveat about one-shot mode: each command is its own debug session, and the emulator resumes
when a session that paused it goes away — deliberately, so a headless machine cannot be left
halted with nobody able to restart it. Commands that only inspect are fine, and memory, VRAM and
joystick state persist either way, but anything that depends on staying stopped (`break`,
`setreg`, stepping) belongs in interactive mode, where one session stays open.

### Driving the machine with MCP

`-mcp` serves the [Model Context Protocol](https://modelcontextprotocol.io/), so an agent can run
and inspect the machine. Each tool is a thin wrapper over a debug server request, so it behaves as
the same request does over DAP, and the two can be used at once.

```
x16emu -mcp -hidden ...      # stdio: the agent launches the emulator
x16emu -mcp 9100 ...         # HTTP: the agent attaches at http://127.0.0.1:9100/mcp
x16emu -mcp 9100 -debugport  # an agent and an editor on the same machine
x16emu -mcp -mcp-readonly    # an agent that can look but not touch
```

Under stdio the protocol owns stdout, so the emulator's own output moves to stderr, and it exits
when the client closes stdin. Over HTTP it listens on loopback only and refuses requests that come
from a web page. An HTTP client holds a lease that any tool call renews: after 10 idle minutes the
server releases that client's breakpoints and watches, and resumes the machine if nobody else is
debugging it.

| Tools | |
| --- | --- |
| Run control | `get_status`, `pause`, `continue`, `step`, `run_frames`, `run_to`, `wait_for_stop`, `reset` |
| State | `get_registers`, `set_registers`, `read_memory`, `write_memory`, `search_memory`, `disassemble`, `get_stack`, `get_locals`, `evaluate`, `get_audio_state`, `set_voice_mute` |
| Breakpoints | `set_breakpoint`, `remove_breakpoint`, `enable_breakpoint`, `set_stop_on`, `list_breakpoints`, `read_log` |
| Symbols | `load_symbols`, `lookup_symbol`, `list_symbols` |
| Source | `list_sources`, `read_source`, `source_location` |
| Input | `type_text`, `send_key`, `joystick`, `mouse` |
| Screen | `get_screen`, `screenshot` |
| VERA | `get_vera_state`, `get_sprites`, `get_palette`, `get_tilemap` |
| Files and speed | `hash_memory`, `dump_memory`, `load_prg`, `set_warp` |
| Performance | `perf_stats`, `perf_config`, `perf_history`, `host_perf`, `profile_capture` |
| Devices | `get_io_state`, `read_io_trace`, `set_io_capture`, `trigger_interrupt`, `get_sdcard`, `sprite_mux_stats`, `sprite_mux_config` |
| Other | `save_state`, `load_state` |
| History | `get_history`, `set_rewind`, `jump_to_keyframe`, `keyframes`, `record_input` |

`dump_memory` writes only inside `-fsroot`, or the dump folder when there is no `-fsroot`, and
refuses a drive root. `load_prg` places a program's bytes and loads its `.dbg`. It does not run the
program or update BASIC's pointers.

`set_rewind` turns on the history that `step` with mode `back` or `reverse` and
`jump_to_keyframe` move through, as `-rewind` does. It is one setting shared by every client and the
panel, is not put back when a session ends, and does not change the Settings panel's saved
preference. `get_history` reports it and the input recording under it. `record_input`
(`x16/inputLog`) and `keyframes` (`x16/keyframes`) record and replay input, and a keyframe ring
over it, apart from rewind.

`evaluate` takes the expression language above and nothing else. It cannot assign, and the debug
console's commands (`bp_clear`, `reset` and the rest) do not exist there. `$C000` is a number, so
read memory with `byte[$C000]`.

A logpoint prints a line and keeps running. `set_breakpoint` takes it as `log`, a DAP client as
`logMessage`, and the Breakpoints panel has a field for it on each row. `{expression}` parts use the
language above and print in hex, `{{` and `}}` are literal braces, and an expression that fails
prints its error in the line. The machine still stops if another client has a plain breakpoint at
the same address. The last 1024 lines are kept: the Log panel shows them, a DAP client gets its own
logpoints as `output` events, and `read_log` takes a cursor and reports how many lines were lost.

`profile_capture` answers at once with the capture's state, so a client polls until it is `done`.
A capture a client starts is its own to stop, and ends with its session. `perf_config`'s `enabled`
is likewise that client's own claim. Its other settings, and everything in `perf_history`, are
shared by all clients and the panels and are not put back when a session ends; those that a capture
depends on are refused while one records.

`perf_history` `dump` and `profile_capture` `export` write only inside `-fsroot`, or the dump folder
when there is none, and replace a file only with `overwrite`. `profile_capture` `load` reads under
the same rule as `load_symbols`. DAP clients are not restricted.

`get_sdcard` reports `attached: false` when there is no card. It does not offer `x16/sdcard`'s
`reindex`, which can discard per-file counts and would build an index the I/O panel has turned off.
`sprite_mux_stats` and `sprite_mux_config` `enabled` are that client's own claim on recording, which
ends with its session. `burstGap` is one global value, shared with the panel and not put back.

`get_audio_state` (`x16/audio`) reads the PSG, YM2151 and PCM without changing them: it does not
reset a level meter, clear a YM flag or consume the FIFO. Each voice gives its raw registers as
`regs` (PSG: its four bytes; YM channel: `$20`, `$28`, `$30`, `$38`; YM operator: `$40` to `$E0` in
steps of `$20`) beside the decoded fields, named as in the panels. Pitch is in Hz and timer periods
in ms. `chip` limits the reply to `psg`, `ym` or `pcm`. The chips are clocked lazily, so phases,
samples and the FIFO are as of their last catch-up with the CPU and can trail it by a few
milliseconds.

`set_voice_mute` (`x16/setVoiceMute`) takes `chip` (`psg` or `ym`), `muted`, and a `voice`, or none
for the whole chip. Each client has its own mask, ORed with the panels' selection. It never changes
that selection, and it ends with the client's session or MCP lease, so a client that goes cannot
leave a voice silent. A muted voice is left out of the host output and any WAV recording only: the
chip, the mix it holds and every state hash are the same as if nothing were muted. The PSG and YM
panels show a client's mute in amber.

`get_io_state` (`x16/io`) reads the VIAs, I2C bus, SMC, RTC and controller ports without changing
them: no VIA flag clears and the bus does not step. `device` limits it to one. `irq` is always
present, with the level the devices assert now, by source, and the I flag. A controller port nothing
drives reports `driven: false`.

`read_io_trace` (`x16/ioTrace`) reads the I/O panel's event ring with a cursor, as `read_log` does,
and reports `lost` events. It only reads. `set_io_capture` (`x16/ioCapture`) chooses what a client
records: `devices` is its whole set, `[]` stops, and without it everything but `vera`, whose data
ports would flood the ring, and `openbus`. Each client's set is ORed with the panel's selection,
never changes that selection or its saved setting, and ends with the client's session or MCP lease.
Recording does not change the machine or any state hash.

`get_sprites` (`x16/sprites`), `get_palette` (`x16/palette`) and `get_tilemap` (`x16/tilemap`)
return decoded VERA state as data and change nothing: they never touch the data ports. Sprites and
palette take `start` and `count`, and report the values the renderer uses, which can differ from
the VRAM bytes at `$1FC00` and `$1FA00`. `get_tilemap` takes `layer`, a rectangle in tiles and
`limit`. Its `status` is `ok`, `disabled` or `bitmap`, and only `ok` has entries. Map and tile
addresses wrap at the end of VRAM.

`trigger_interrupt` (`x16/interrupt`) pulses `irq` or `nmi` once through the CPU's own entry points.
No device flag changes, so it cannot leave the shared IRQ line stuck or clear another device's
interrupt. An IRQ with the I flag set is not taken: the reply says `held: true`, it wakes `WAI`, and
it is not remembered for when I clears. An NMI is always taken. On a paused machine the interrupt is
taken at once and the machine stays paused on the handler's first instruction.

`search_memory` (`x16/searchMemory`) finds `hex` or ASCII `text` of up to 64 bytes through the
debugger's read path, so it moves no VERA data port and clears no device flag. `space` is `cpu` (the
64K map as now banked, with the I/O page), `ram` or `rom` (one `bank`, or all of them without it) or
`vram`. `start` and `end` narrow it, except that all banks always run to the last one. Every start
position counts, so matches can overlap, and nothing wraps. Each match has its `address` and `bank`
(`null` where no bank applies). A match can cross `$BFFF`/`$C000` in the CPU map, or from one bank
into the next across all banks, and is then marked `crossesBank`. With one `bank` it stays inside
that bank. A call returns at most `limit` matches and reads at most 256K. With `more: true`, pass
the fields of `next` back to continue. A call can return `more: true` with no matches.

`get_stack` guesses callers from the hardware stack, because the CPU keeps no frame pointer. It
recognises `JSR` only, so calls through `JSL` or the KERNAL's far call are missed. A caller's
`address` is where it returns to, and its symbol, file and line are those of the `JSR` (`callSite`).

`get_locals` (`x16/locals`, and a "C Locals (function level)" DAP scope) lists a cc65 function's
parameters and function-level locals for one stack frame, read-only, while paused. It needs a
debugger on the command line and a `.dbg` with C symbols, loaded before the call to be seen. A value
is shown only when its address is known. `.dbg` has no C types, so a value is bytes in memory order,
with a size inferred from the next variable's offset, or none. Other statuses show no value:

| Status | Meaning |
|---|---|
| `unallocated` | Below the current C stack pointer, so address only |
| `not-stored` | The last `fastcall` parameter, still in A/X during the prologue |
| `unknown-frame` | This call was not seen entering, for example it began before a state load or was a tail call |
| `refused-variadic` | A fixed parameter of a variadic function |
| `refused-register` | A `register` variable |
| `refused-location` | Not wholly in RAM below `$9F00` |

A whole frame is refused in 65C816 native mode, with a non-zero direct page, in banked code, without
a C stack pointer symbol, or when the function's first call cannot be identified. Nested-block and
`static` locals have no record, and an inner declaration can shadow a listed name. A DAP hover or
watch on a C variable's name is an error rather than the register or label of that name.

`load_symbols`, `load_prg` and `read_source` read only inside `-fsroot` (the working folder when
there is none), the dump folder, or the folder of the `-prg` the emulator started with. Links are
followed and judged by where they lead. A file is held to this even when the debug info names it,
because a client can write a `.dbg`. DAP clients are not restricted.

`source_location` maps an address to its file and line, and a file and line to every segment with
code for it. `set_breakpoint` and `remove_breakpoint` take `file` and `line` in place of `address`.
A line with code in several places is refused and the places are listed, so that a breakpoint
never lands in a bank nobody chose.

Every result reports `paused`, `frame`, `stopId` and `stopReason`, because another client may have
moved the machine between two calls. `step`, `run_frames`, `run_to` and `wait_for_stop` answer when the
machine stops. At `timeoutMs` they answer `completed: false` and the machine keeps going, so a
client carries on with `wait_for_stop`, passing the last `stopId`.

A stop caused by a watch also carries a `stop` object: the `address`, `bank`, `value`, `access` and
`space`, and the `accessingPc` of the instruction that made the access, which the PC has already
moved past. DAP clients get the same object on the `stopped` event and in `x16/status`.

`set_stop_on` stops the machine on `irq`, `nmi`, `brk` or `stp`, all off by default. DAP clients
get the same four as exception filters, and `exceptionInfo` names the kind and vector. Each client
has its own set, which ends with its session and never changes the debugger window's "Break on
every interrupt" setting. The stop's reason is `exception`, with a `stop` object giving the `kind`,
`vector`, `address` and `programBank`. `irq`, `nmi` and `brk` stop at the handler's first instruction, with the
frame already pushed. `stp` stops just past the opcode. Resuming carries on from there, so the same
instruction does not stop the machine again. A debugger stops on `stp` with or without the filter,
which only changes how the stop is reported. COP has no filter.

Breakpoints belong to whoever set them: removing one leaves it armed if an editor or the command
line also holds it. `enable_breakpoint` turns one on or off and keeps its condition and hit count.
For a breakpoint it changes only this client's claim: the address stops while any holder has it on,
and `stillArmed` says so. A watch has one flag per address, so there it is refused where anyone else
holds that address.

`set_breakpoint` `dump` makes an exec breakpoint write to a host file on each hit instead of
stopping: a 4-byte hit index, then each region. The file must be new and inside `-fsroot`, or the
dump folder when there is none, and it stops growing at 256 MiB. It closes when the breakpoint goes.
A plain breakpoint another client holds at the same address still stops the machine, for a DAP
`x16Dump` as well.

Under `-mcp-readonly`, over stdio or HTTP, `tools/list` offers only the tools that change nothing
in the machine, write no host file and arm nothing, and any other tool is refused. That leaves out
`perf_stats` and `sprite_mux_stats`, whose first call turns collection on. A read-only client is
not counted as able to resume the machine, so a DAP session ending still resumes it, and the client
going away changes nothing. A DAP client on the same emulator is not restricted.

`get_vera_state` (`x16/vera`) reports what VERA's registers do not all read back: both data ports
whatever ADDRSEL is, and the FX state whatever DCSEL is. Fields ending `16_16` are the emulator's
16.16 fixed point, wider than the hardware's own precision.

#### Reading the screen

`get_screen` (`x16/screen`) returns the text layer as one string per row, read from VRAM. VERA does
not record which character set the font is, so it assumes PETSCII upper case and graphics unless
told otherwise with `charset` (`petscii-upper`, `petscii-lower` or `iso`). A code with no text
equivalent, such as a PETSCII graphic, comes back as U+FFFD.

`screenshot` (`x16/screenshot`) returns the picture as a PNG, with `atFrameBoundary` and `warp`.
VERA draws a scanline at a time, so a picture taken mid-frame can be torn: pause, then
`run_frames` with `frames: 1` for a whole one. Under `-warp` only one frame in 64 is drawn, so the
picture can be up to 63 frames old.

Web Site
--------

Commander X16: [https://commanderx16.com](https://commanderx16.com)

X16Emu ADD: [https://github.com/xylothan/x16-emulator](https://github.com/xylothan/x16-emulator)


License
-------

Copyright (c) 2019-2023 Michael Steil &lt;mist64@mac.com&gt;, [www.pagetable.com](https://www.pagetable.com/), et al.
All rights reserved. License: 2-clause BSD

ADD's additions are released under the same 2-clause BSD license. Dear ImGui is vendored in
`src/extern/imgui/` under its own MIT license.


Release Notes
-------------
See [RELEASES.md](RELEASES.md) for what each ADD build adds. The release notes for the upstream
emulator each build is based on are [published upstream][upstream-releases].


<!-------------------------------------------------------------------->
[dev-release]: https://github.com/xylothan/x16-emulator/releases/tag/dev
[releases]: https://github.com/xylothan/x16-emulator/releases
[upstream]: https://github.com/X16Community/x16-emulator
[upstream-readme]: https://github.com/X16Community/x16-emulator#readme
[upstream-releases]: https://github.com/X16Community/x16-emulator/releases
[webassembly]: https://github.com/xylothan/x16-emulator/blob/main/webassembly/WebAssembly.md
[x16docs]: https://github.com/X16Community/x16-docs
[x16rom-build]: https://github.com/X16Community/x16-rom#releases-and-building
[x16rom]: https://github.com/X16Community/x16-rom
[website]: https://commanderx16.com

<!-- For PDF formatting -->
<div class="page-break"></div>
