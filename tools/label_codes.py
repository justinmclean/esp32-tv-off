#!/usr/bin/env python3
"""Builds firmware/src/tv_codes.h: TV-B-Gone's power codes, named by TV make.

    curl -sO https://raw.githubusercontent.com/shirriff/Arduino-TV-B-Gone/master/WORLD_IR_CODES.h
    git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB.git
    python3 tools/label_codes.py WORLD_IR_CODES.h Flipper-IRDB/TVs > firmware/src/tv_codes.h

TV-B-Gone's list doesn't say which make each code is for. This decodes each code into its
protocol, address and command, then looks for that same code on the Power button of
Flipper-IRDB's remote files for each make. Each make gets up to three codes, the one most of
its remotes use first. Every code sent comes from TV-B-Gone; Flipper-IRDB only supplies the
names.
"""
import collections
import os
import re
import sys

# ---- TV-B-Gone's codes, as on/off times in microseconds ----

src = open(sys.argv[1]).read()
src = re.sub(r"//[^\n]*", "", src)
src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)


def numbers(body):
    return [int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\d+", body)]


times = {m[0]: numbers(m[1]) for m in re.findall(r"uint16_t\s+(\w+)\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S)}
packed = {m[0]: numbers(m[1]) for m in re.findall(r"uint8_t\s+(\w+)\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S)}


def timings(body):
    f = re.search(r"freq_to_timerval\(\s*(\d+)\s*\)", body)
    parts = [p.strip() for p in (body[f.end():] if f else body).split(",") if p.strip()]
    if not f:
        parts.pop(0)                                  # 0: sent without a carrier
    pairs, nbits, t, c = int(parts[0]), int(parts[1]), parts[2], parts[3]
    bs = "".join(f"{x:08b}" for x in packed[c])
    out = []
    for k in range(pairs):
        i = int(bs[k * nbits:(k + 1) * nbits], 2)
        out += [times[t][2 * i] * 10, times[t][2 * i + 1] * 10]
    return out


codes = {n: timings(b) for n, b in re.findall(r"struct\s+IrCode\s+(\w+)\s*PROGMEM\s*=\s*\{(.*?)\};", src, re.S)}

# ---- decoding them ----


def near(a, b, tol=0.25):
    return abs(a - b) <= b * tol


def pulse_distance(d, head_on, head_off, nbits):
    if len(d) < 2 + 2 * nbits or not (near(d[0], head_on) and near(d[1], head_off)):
        return None
    v = []
    for k in range(nbits):
        on, off = d[2 + 2 * k], d[3 + 2 * k]
        if not near(on, 500, 0.4):
            return None
        v.append(1 if off > 1000 else 0)
    return v


def lsb(v):
    return sum(b << i for i, b in enumerate(v))


def decode(d):
    v = pulse_distance(d, 9000, 4500, 32)                         # NEC
    if v:
        x = lsb(v)
        a, na, c, nc = x & 255, x >> 8 & 255, x >> 16 & 255, x >> 24
        if a ^ na == 255 and c ^ nc == 255:
            return ("NEC", a, c)
        return ("NECX", a | na << 8, c | nc << 8)
    v = pulse_distance(d, 4500, 4500, 32)                         # Samsung
    if v:
        x = lsb(v)
        return ("SAMSUNG", x & 255, x >> 16 & 255)
    v = pulse_distance(d, 3500, 1750, 48)                         # Kaseikyo, Panasonic's vendor code
    if v:
        by = [lsb(v[i * 8:i * 8 + 8]) for i in range(6)]
        if by[0] | by[1] << 8 == 0x2002:
            return ("PANA", by[2] >> 4 | by[3] << 4, by[4])
    if near(d[0], 2400) and near(d[1], 600):                      # Sony SIRC, 12 bits
        v = []
        for k in range(1, len(d) // 2):
            if near(d[2 * k], 1200, 0.3):
                v.append(1)
            elif near(d[2 * k], 600, 0.3):
                v.append(0)
            else:
                break
        if len(v) == 12:
            return ("SONY", lsb(v[7:]), lsb(v[:7]))
    return None


tvbg = {k for k in map(decode, codes.values()) if k}

# ---- naming them from Flipper-IRDB ----

NOT_TVS = {"Hotels", "GuestTek", "LodgeNet", "Enseo", "Fetch", "Telekom", "Bose", "Android", "Disney"}
POWER = re.compile(r"(power|pwr|power_?off|on_?off|power_toggle|standby)", re.I)


def hexes(s):
    return [int(x, 16) for x in s.split()]


def flipper_key(d):
    a, c, p = hexes(d["address"]), hexes(d["command"]), d["protocol"]
    if p == "NEC":
        return ("NEC", a[0], c[0])
    if p == "NECext":
        return ("NECX", a[0] | a[1] << 8, c[0] | c[1] << 8)
    if p == "Samsung32":
        return ("SAMSUNG", a[0], c[0])
    if p == "SIRC":
        return ("SONY", a[0], c[0])
    if p == "Kaseikyo" and (a[1] | a[2] << 8) == 0x2002:
        return ("PANA", a[0] >> 4 | a[3] << 4, (c[0] | c[1] << 8) >> 4)
    return None


root = sys.argv[2]
rows = []
for make in sorted(os.listdir(root)):
    if make in NOT_TVS or not os.path.isdir(os.path.join(root, make)):
        continue
    files = collections.Counter()                     # how many of the make's remotes use each code
    for dp, _, fs in os.walk(os.path.join(root, make)):
        for f in fs:
            if not f.endswith(".ir"):
                continue
            seen = set()
            for blk in open(os.path.join(dp, f), errors="replace").read().split("#"):
                d = dict(re.findall(r"^(\w+): (.*)$", blk, re.M))
                if d.get("type") == "parsed" and POWER.fullmatch(d.get("name", "")):
                    k = flipper_key(d)
                    if k:
                        seen.add(k)
            files.update(seen)
    if not files:
        continue
    keep = [k for k, _ in files.most_common() if k in tvbg][:3]
    if keep:
        rows.append((make, keep))

print("// Generated by tools/label_codes.py. Do not edit by hand.")
print("//")
print("// TV-B-Gone power codes: TV-B-Gone Firmware version 1.2, (c) Mitch Altman + Limor Fried 2009,")
print("// Arduino port by Ken Shirriff (https://github.com/shirriff/Arduino-TV-B-Gone), licensed")
print("// under Creative Commons Attribution-ShareAlike 2.5. This file is derived from its")
print("// WORLD_IR_CODES.h and is under the same licence. Makes named using Flipper-IRDB (CC0).")
print("#pragma once\n#include <stdint.h>\n")
print("enum Proto : uint8_t { P_NEC, P_NECX, P_SAMSUNG, P_SONY, P_PANA };")
print("struct Power { Proto proto; uint16_t address, command; };")
print("struct Make { const char *name; uint8_t n; Power codes[3]; };\n")
print("static const Make MAKES[] = {")
for make, ks in rows:
    print('  {"%s", %d, {%s}},' % (make, len(ks), ", ".join("{P_%s, 0x%X, 0x%X}" % k for k in ks)))
print("};\nstatic const int NMAKE = sizeof MAKES / sizeof MAKES[0];")
print(f"{len(codes)} TV-B-Gone codes, {len(tvbg)} decoded, {len(rows)} makes named", file=sys.stderr)
