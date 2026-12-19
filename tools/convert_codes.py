#!/usr/bin/env python3
"""Turns WORLD_IR_CODES.h from the Arduino TV-B-Gone port into firmware/src/codes.h.

    curl -sO https://raw.githubusercontent.com/shirriff/Arduino-TV-B-Gone/master/WORLD_IR_CODES.h
    python3 tools/convert_codes.py WORLD_IR_CODES.h firmware/src/codes.h

The codes are the TV-B-Gone power codes by Mitch Altman and Limor Fried, under Creative Commons
Attribution-ShareAlike 2.5, so the file written keeps that licence and credit.
"""
import re
import sys

src = open(sys.argv[1]).read()
src = re.sub(r"//[^\n]*", "", src)          # comments, some of which hold commas and braces
src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)


def numbers(body):
    return [int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\d+", body)]


times = {m[0]: numbers(m[1]) for m in re.findall(r"uint16_t\s+(\w+)\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S)}
bits = {m[0]: numbers(m[1]) for m in re.findall(r"uint8_t\s+(\w+)\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S)}
codes = {}
for name, body in re.findall(r"struct\s+IrCode\s+(\w+)\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S):
    f = re.search(r"freq_to_timerval\(\s*(\d+)\s*\)", body)
    parts = [p.strip() for p in (body[f.end():] if f else body).split(",") if p.strip()]
    if f:
        freq = int(f.group(1))
    else:                                   # a plain number, 0 for codes sent without a carrier
        freq = int(parts.pop(0), 0)
        assert freq == 0, name
    pairs, bitc, t, c = int(parts[0]), int(parts[1]), parts[2], parts[3]
    assert t in times and c in bits, name
    need = (pairs * bitc + 7) // 8
    assert len(bits[c]) >= need, (name, len(bits[c]), need)
    assert max(len(times[t]) // 2, 1) <= 1 << bitc, name
    codes[name] = (freq, pairs, bitc, t, c)


def listed(which):
    body = re.search(which + r"\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S).group(1)
    return re.findall(r"&(\w+)", body)


na, eu = listed("NApowerCodes"), listed("EUpowerCodes")
used = list(dict.fromkeys(na + eu))
for n in used:
    assert n in codes, n

out = [
    "// TV-B-Gone power codes, converted by tools/convert_codes.py. Do not edit by hand.",
    "//",
    "// TV-B-Gone Firmware version 1.2, (c) Mitch Altman + Limor Fried 2009, with some code from",
    "// Kevin Timmerman & Damien Good. Codes captured from Generation 3 TV-B-Gone by Limor Fried &",
    "// Mitch Altman. Arduino port by Ken Shirriff, with updates by Mitch Altman and Gabriel Staples:",
    "// https://github.com/shirriff/Arduino-TV-B-Gone",
    "//",
    "// Licensed under Creative Commons Attribution-ShareAlike 2.5:",
    "// https://creativecommons.org/licenses/by-sa/2.5/",
    "// This file is a converted form of WORLD_IR_CODES.h and is under the same licence.",
    "",
    "#pragma once",
    "#include <stdint.h>",
    "",
    "// times holds on/off pairs in units of 10 us. codes holds one index into those pairs per",
    "// on/off element, bits wide, packed from the top bit of each byte.",
    "struct IrCode {",
    "  uint32_t freq;            // carrier in Hz, 0 for none",
    "  uint8_t pairs;",
    "  uint8_t bits;",
    "  const uint16_t *times;",
    "  const uint8_t *codes;",
    "};",
    "",
]
for t in dict.fromkeys(codes[n][3] for n in used):
    out.append(f"static const uint16_t {t}[] = {{{', '.join(map(str, times[t]))}}};")
for c in dict.fromkeys(codes[n][4] for n in used):
    out.append(f"static const uint8_t {c}[] = {{{', '.join(f'0x{x:02X}' for x in bits[c])}}};")
out.append("")
for n in used:
    f, p, b, t, c = codes[n]
    out.append(f"static const IrCode {n} = {{{f}, {p}, {b}, {t}, {c}}};")
for label, lst in (("NA", na), ("EU", eu)):
    out.append("")
    out.append(f"static const IrCode *const {label}_CODES[] = {{")
    out += [f"  &{n}," for n in lst]
    out.append("};")
    out.append(f"static const int {label}_COUNT = {len(lst)};")
open(sys.argv[2], "w").write("\n".join(out) + "\n")
print(f"{len(na)} North American codes, {len(eu)} European, {len(used)} distinct")
