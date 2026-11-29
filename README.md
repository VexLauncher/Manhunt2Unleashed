# MANHUNT 2: REBORN

A native Windows x64 recompilation of **Manhunt 2** (PlayStation 2).

This is not an emulator launcher. The PS2 Emotion Engine program is translated
ahead of time into native C, compiled by your host compiler into a standalone
64-bit executable, and run against a purpose-built runtime that reimplements
the console's hardware — no interpreter loop, no emulator, no external runtime
dependencies.

---

## What this actually is

The PS2 runs a 294 MHz **R5900 "Emotion Engine"** (MIPS III + MMI SIMD + COP1)
with a **Graphics Synthesizer** for rasterisation and an **SPU2** for audio.
Manhunt 2 ships as a stripped ELF32 executable, which is the input this project
consumes.

| Component | Location | Role |
|---|---|---|
| ELF loader | `runtime/elf_loader.cpp` | Parses PS2 ELF32, segments, symbols |
| Decoder | `runtime/mips_decode.h` | Full R5900 instruction decoding |
| Recompiler | `tools/recompiler/recompile.cpp` | MIPS → native C, delay slots, MMI, COP1 |
| EE core | `runtime/ee_core.h`, `ee_memory.cpp`, `ee_interp.cpp`, `ee_run.cpp` | Memory map, TLB, timers, DMAC, INTC, block dispatch |
| EE ops | `runtime/ee_ops.h`, `ee_ops_mmi.h` | Integer, MMI SIMD and FPU semantics |
| GS | `runtime/gs.cpp` | Register model, GIF parser, software rasteriser |
| SPU2 | `runtime/spu2.cpp` | Real ADPCM block decoder, 48-voice mixer |
| VU | `runtime/vu.cpp` | VU0/VU1 microcode execution |
| Host | `src/main_win32.cpp` | Win32 window, input, controller, audio, present |
| Config | `src/config.cpp` | INI config, key bindings, sensitivity, volumes |

The recompiler discovers function entry points from `jal`/`j` targets, so it
works on stripped retail ELFs where no symbol table survives.

---

## Requirements

- **To run:** Windows 10 or 11, 64-bit. Nothing else — the executable is static.
- **To build the executable:** `x86_64-w64-mingw32-g++` (Debian/Ubuntu:
  `sudo apt install g++-mingw-w64-x86-64`) or MSYS2 on Windows.
- **To run the test suite:** any C++17 compiler and `make`, plus `python3`.

You must supply your own legally obtained copy of the game. No game data is
included in, or downloaded by, this repository.

---

## Build

```bash
# Recompiler + runtime library + test suite (any platform)
make
make test

# Windows x64 standalone executable
make windows
# -> build/win/Manhunt2Reborn.exe
```

Reproducible build: the only inputs are the sources in this repository and a
C++17 toolchain. There are no fetched dependencies.

### Recompiling the game itself

```bash
build/m2r-recompile /path/to/SLUS_216.55 build/game_gen.cpp
```

This emits the native translation unit for the whole game. Compile it together
with the runtime and the host to produce a game-specific executable:

```bash
x86_64-w64-mingw32-g++ -std=c++17 -O2 -Iruntime -Isrc \
  runtime/*.cpp src/config.cpp src/main_win32.cpp build/game_gen.cpp \
  -static -lgdi32 -lwinmm -o build/win/Manhunt2Reborn.exe
```

The generated file defines `ee_register_generated_blocks()`, which overrides the
weak interpreter fallback, so the executable runs recompiled native code.

---

## Running

Place your dump next to the executable:

```
Manhunt2Reborn.exe
manhunt2reborn.ini      (created on first run)
game\SLUS_216.55
```

Or pass the path explicitly:

```
Manhunt2Reborn.exe "D:\dumps\SLUS_216.55"
```

A log is written to `m2r.log` next to the executable.

---

## Controls

| Action | Default |
|---|---|
| Move | `W` `A` `S` `D` / left stick |
| Look | Mouse / right stick |
| Action / attack | `E` / A |
| Aim | Right mouse / LB |
| Run | `Shift` / RB |
| Crouch | `C` / X |
| Inventory | `I` / Y |
| Execute | `Enter` |
| Pause | `Esc` / START |

Every binding, mouse sensitivity, invert-Y, controller deadzone, resolution,
fullscreen, VSync and the three volume channels are editable in
`manhunt2reborn.ini`. Bindings are Win32 virtual key codes.

---

## Verification status — read this honestly

What is **verified in this repository** by `make test`:

- **SPU2 ADPCM decoder** — bit-exact against the hardware block format:
  shift/filter handling, signed nibbles, predictor history chaining.
- **MMI SIMD** — `paddw`/`psubw`/`pand` lane semantics across the 128-bit GPR
  pair, including negative and high-half results.
- **EE memory** — 8/16/32/64-bit roundtrips and kseg0/kseg1 mirroring.
- **GS rasteriser** — a submitted triangle reaches the rasteriser, produces
  pixels, and writes them into the framebuffer.
- **Interpreter** — executes a real MIPS sequence (`addiu`/`addu`/`jr`) with
  correct delay-slot behaviour and halt.
- **Recompiler, differentially** — the same PS2 ELF program is run through the
  reference interpreter and through statically recompiled native code; all 32
  GPRs (plus their high 64-bit halves) and the program's result words must match
  exactly. This is the check that proves the recompiler is faithful rather than
  merely that it compiles.
- **Config** — defaults, save/load roundtrip, and safe fallback on a missing file.

What is **not** verified, and why:

- **The Windows executable has not been built or run here.** This environment
  has no `x86_64-w64-mingw32-g++` and no Windows host, so `src/main_win32.cpp`
  is unverified at compile and run time. The runtime it links against is tested
  on Linux. Expect to fix host-layer issues on your first Windows build.
- **The full game has not been booted.** That requires your game dump, which is
  not present here. Level loading, rendering of real scenes, audio playback of
  real banks and end-to-end gameplay are therefore unproven. The infrastructure
  for them is implemented and unit-tested, but "the game runs" is not a claim
  this repository can currently make.
- **The recompiler's coverage of every R5900 opcode in this specific game** is
  unknown until the real ELF is fed through it. Unsupported instructions are
  counted and reported (`unsupported_insn_count`) rather than silently ignored,
  so the first real run will tell you exactly what remains.

The honest summary: this is a working recompilation toolchain with a tested
runtime, plus a Windows host that still needs its first real build and a dump to
validate against. It is not yet a shipping game.

---

## Legal

You must own Manhunt 2 for PlayStation 2 to use this. The toolchain contains no
game code or assets and does not download any. Original game files are never
modified — the ELF is read, never written.
