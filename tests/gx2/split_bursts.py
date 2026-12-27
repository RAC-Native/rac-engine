#!/usr/bin/env python3
"""split_bursts.py <in.gsh> <out.gsh>: a vertex shader's exports of several parameters by one instruction (a burst), one instruction each. The same
shader to the console; Cemu 2.6 takes a burst's first parameter alone (LatteDecompilerEmitGLSL.cpp, _emitExportCode), so what the others carry
is 0 there. For pictures in Cemu only: the console has the compiler's own.

A .gsh: blocks (GFDBlockHeader, 0x20 bytes) of a shader's header (3: vertex) and of its program (5: vertex). A program: its control flow (two words
an instruction, the last one marked), then its clauses, at addresses of 8 bytes from the program's start."""
import struct
import sys

EXPORT, EXPORT_DONE = 0x27, 0x28
CLAUSES = (0x01, 0x02, 0x03)  # TEX, VTX, VTX_TC: the first word is where their clause is
JUMPS = range(0x04, 0x13)     # loops, jumps, pushes, pops, calls: where they go in the control flow


def is_alu(w1):  # (ALU clauses: four bits of instruction, 8 on; the address in 22 bits)
    return 8 <= ((w1 >> 26) & 0xF) <= 15


def inst(w1):
    return (w1 >> 23) & 0x7F


def split(code):
    n = len(code) // 4
    w = list(struct.unpack(f"<{n}I", code))
    cf = []
    at = 0
    while True:  # the control flow
        w0, w1 = w[at], w[at + 1]
        cf.append((w0, w1))
        at += 2
        if not is_alu(w1) and (w1 >> 21) & 1:  # END_OF_PROGRAM
            break
        if at >= n:
            raise SystemExit("no end of the program")
    first_clause = min([w0 & 0x3FFFFF if is_alu(w1) else w0 for w0, w1 in cf if is_alu(w1) or inst(w1) in CLAUSES] or [len(cf)])
    out, where, bursts = [], {}, 0
    for i, (w0, w1) in enumerate(cf):
        where[i] = len(out)
        burst = (w1 >> 17) & 0xF
        if is_alu(w1) or inst(w1) not in (EXPORT, EXPORT_DONE) or burst == 0 or (w0 >> 13) & 3 != 2:
            out.append([w0, w1, i])
            continue
        bursts += 1
        for k in range(burst + 1):
            last = k == burst
            a0 = (w0 & ~0x1FFF & ~(0x7F << 15)) | ((w0 & 0x1FFF) + k) | ((((w0 >> 15) & 0x7F) + k) << 15)
            a1 = w1 & ~(0xF << 17)
            if not last:  # (the end of the program, and DONE, are the last one's)
                a1 = (a1 & ~(1 << 21) & ~(0x7F << 23)) | (EXPORT << 23)
            out.append([a0, a1, i])
    if bursts == 0:
        return code, 0
    added = len(out) - len(cf)
    free = first_clause - len(cf)  # (the padding before the first clause)
    shift = 0
    while free + shift < added:
        shift += 32  # (256 bytes: the clauses as aligned as they were)
    for e in out:
        w0, w1, _ = e
        if is_alu(w1):
            e[0] = (w0 & ~0x3FFFFF) | ((w0 & 0x3FFFFF) + shift)
        elif inst(w1) in CLAUSES:
            e[0] = w0 + shift
        elif inst(w1) in JUMPS and inst(w1) != 0x13:  # (CALL_FS goes to no address)
            e[0] = where.get(w0, w0 + added)
    words = [x for e in out for x in e[:2]]
    words += [0] * (2 * (first_clause + shift) - len(words))
    words += w[2 * first_clause:]
    return struct.pack(f"<{len(words)}I", *words), bursts


def main():
    d = open(sys.argv[1], "rb").read()
    at = struct.unpack(">I", d[4:8])[0]
    out, blocks, total = bytearray(d[:at]), [], 0
    while at < len(d):
        head = list(struct.unpack(">4s7I", d[at:at + 32]))
        body = d[at + head[1]:at + head[1] + head[5]]
        blocks.append([head, d[at + 32:at + head[1]], bytearray(body)])
        at += head[1] + head[5]
    header = None
    for b in blocks:
        kind = b[0][4]
        if kind == 3:
            header = b
        elif kind == 5:
            size = struct.unpack(">I", header[2][0xD0:0xD4])[0]
            code, n = split(bytes(b[2][:size]))
            total += n
            if n:
                header[2][0xD0:0xD4] = struct.pack(">I", len(code))
                b[2] = bytearray(code + b"\0" * (-len(code) % 256))
                b[0][5] = len(b[2])
    for head, more, body in blocks:
        out += struct.pack(">4s7I", *head) + more + body
    open(sys.argv[2], "wb").write(out)
    print(f"{sys.argv[1]}: {total} bursts split")


main()
