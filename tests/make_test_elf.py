#!/usr/bin/env python3
"""Generate a small but real PlayStation 2 ELF (Emotion Engine, MIPS R5900).

This is test input for the recompiler: it exercises arithmetic, logical,
multiply/divide, memory stores, a backward-branch loop and a function call,
so the differential test can prove that statically recompiled native code
produces exactly the same machine state as the reference interpreter.

Layout (kseg0, so no TLB setup is needed):
    0x80010000  code
    0x80020000  results (7 words)
"""
import struct
import sys

T0, T1, T2, T3, T4, T5, T6, T7 = 8, 9, 10, 11, 12, 13, 14, 15
S0, S1, S2, V0, ZERO, RA = 16, 17, 18, 2, 0, 31

CODE_BASE = 0x80010000
RESULT_BASE = 0x80020000


def r_type(rs, rt, rd, sa, funct):
    return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | funct


def i_type(op, rs, rt, imm):
    # MIPS I-type: op | rs(25:21) | rt(20:16) | imm. Getting these two fields
    # the wrong way round silently redirects every addiu/lw/sw to the wrong
    # register, so keep rs and rt in their architectural positions.
    return (op << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)


def j_type(op, target):
    return (op << 26) | ((target >> 2) & 0x03FFFFFF)


# Assembler: (mnemonic, operands). Labels are resolved in a second pass.
PROGRAM = [
    ("lui",   T0, 0x8002),          # $t0 = 0x80020000 result base
    ("addiu", T1, ZERO, 7),
    ("addiu", T2, ZERO, 5),
    ("addu",  T3, T1, T2),          # 12
    ("subu",  T4, T1, T2),          # 2
    ("sll",   T5, T1, 4),           # 112
    ("slt",   T6, T2, T1),          # 1
    ("mult",  T1, T2),
    ("mflo",  T7),                  # 35
    ("sw",    T3, 0, T0),
    ("sw",    T4, 4, T0),
    ("sw",    T5, 8, T0),
    ("sw",    T6, 12, T0),
    ("sw",    T7, 16, T0),
    ("addiu", S0, ZERO, 0),         # running sum
    ("addiu", S1, ZERO, 0),         # loop counter
    ("addiu", S2, ZERO, 10),        # limit
    ("label", "loop"),
    ("addu",  S0, S0, S1),
    ("addiu", S1, S1, 1),
    ("bne",   S1, S2, "loop"),
    ("nop",),
    ("sw",    S0, 20, T0),          # 45
    ("jal",   "func"),
    ("nop",),
    ("sw",    V0, 24, T0),          # 99
    ("jr",    ZERO),                # pc = 0 -> run loop stops
    ("nop",),
    ("label", "func"),
    ("addiu", V0, ZERO, 99),
    ("jr",    RA),
    ("nop",),
]

EXPECTED = [12, 2, 112, 1, 35, 45, 99]


def assemble():
    labels = {}
    addr = CODE_BASE
    for item in PROGRAM:
        if item[0] == "label":
            labels[item[1]] = addr
        else:
            addr += 4

    words = []
    addr = CODE_BASE
    for item in PROGRAM:
        mn = item[0]
        if mn == "label":
            continue
        if mn == "lui":
            w = i_type(0x0F, 0, item[1], item[2])
        elif mn == "addiu":
            w = i_type(0x09, item[2], item[1], item[3])
        elif mn == "addu":
            w = r_type(item[2], item[3], item[1], 0, 0x21)
        elif mn == "subu":
            w = r_type(item[2], item[3], item[1], 0, 0x23)
        elif mn == "sll":
            w = r_type(0, item[2], item[1], item[3], 0x00)
        elif mn == "slt":
            w = r_type(item[2], item[3], item[1], 0, 0x2A)
        elif mn == "mult":
            w = r_type(item[1], item[2], 0, 0, 0x18)
        elif mn == "mflo":
            w = r_type(0, 0, item[1], 0, 0x12)
        elif mn == "sw":
            w = i_type(0x2B, item[3], item[1], item[2])
        elif mn == "bne":
            target = labels[item[3]] if isinstance(item[3], str) else item[3]
            off = (target - (addr + 4)) >> 2
            w = i_type(0x05, item[1], item[2], off)
        elif mn == "jal":
            target = labels[item[1]] if isinstance(item[1], str) else item[1]
            w = j_type(0x03, target)
        elif mn == "jr":
            w = r_type(item[1], 0, 0, 0, 0x08)
        elif mn == "nop":
            w = 0
        else:
            raise SystemExit("unknown mnemonic " + mn)
        words.append(w)
        addr += 4
    return words, labels


def build_elf(words, path):
    code = b"".join(struct.pack("<I", w) for w in words)
    phoff = 52
    data_off = 0x1000

    ident = b"\x7fELF" + bytes([1, 1, 1, 0]) + bytes(8)  # 32-bit, LE, v1
    ehdr = ident + struct.pack(
        "<HHIIIIIHHHHHH",
        2,          # ET_EXEC
        8,          # EM_MIPS
        1,          # EV_CURRENT
        CODE_BASE,  # e_entry
        phoff,      # e_phoff
        0,          # e_shoff
        0x20924001, # e_flags (MIPS, CPIC/arch bits)
        52, 32, 1,  # ehsize, phentsize, phnum
        0, 0, 0,    # shentsize, shnum, shstrndx
    )
    phdr = struct.pack(
        "<IIIIIIII",
        1,              # PT_LOAD
        data_off,       # p_offset
        CODE_BASE,      # p_vaddr
        CODE_BASE,      # p_paddr
        len(code),      # p_filesz
        len(code),      # p_memsz
        5,              # PF_R | PF_X
        0x1000,         # p_align
    )

    blob = bytearray(ehdr + phdr)
    if len(blob) > data_off:
        raise SystemExit("header too large")
    blob += bytes(data_off - len(blob))
    blob += code
    with open(path, "wb") as f:
        f.write(blob)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "build/test/synth.elf"
    words, labels = assemble()
    build_elf(words, out)
    print("wrote %s: %d instructions, entry 0x%08X, labels %s"
          % (out, len(words), CODE_BASE, sorted(labels)))
    print("expected results: " + " ".join(str(v) for v in EXPECTED))
