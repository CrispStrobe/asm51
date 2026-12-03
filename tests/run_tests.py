#!/usr/bin/env python3
"""asm51 test suite.

1. opcodes:  one instruction for each of the 255 defined 8051 opcodes (and a
   check that the reserved 0xA5 is not produced), expected bytes derived here
   from the regular layout of the published opcode map.
2. fixtures: every source under tests/fixtures/{asm51,sdas} that has a
   reference image (.hex / .ihx) beside it must assemble to exactly that image
   (same addresses, same bytes).
3. macro cases: tests/fixtures/macro-cases/cases.json, exact bytes or a
   named diagnostic with no output file.
4. diagnostics: small negative programs that must be rejected with file:line.
5. includes: every include/*.inc assembles in both dialects, each DATA/BIT
   name resolves to the address it declares, and a few datasheet addresses
   are spot-checked.

usage: run_tests.py [--asm PATH] [--json FILE]
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read_hex(path):
    img = {}
    for line in Path(path).read_text().splitlines():
        line = line.strip()
        if not line.startswith(":"):
            continue
        n, addr, typ = int(line[1:3], 16), int(line[3:7], 16), int(line[7:9], 16)
        if typ != 0:
            continue
        for i in range(n):
            img[addr + i] = int(line[9 + 2 * i:11 + 2 * i], 16)
    return img


def assemble(asm, src, tmp, extra=()):
    out = Path(tmp) / "out.hex"
    if out.exists():
        out.unlink()
    r = subprocess.run([asm, *extra, "-o", str(out), str(src)], capture_output=True, text=True)
    img = read_hex(out) if out.exists() else None
    return r.returncode, r.stderr, img


# ---------------------------------------------------------------- opcodes
DIR, IMM, BIT, IMM16 = 0x45, 0x67, 0x2B, 0x1234


def opcode_program():
    """list of (opcode, text, bytes-function(pc))"""
    rows = []
    rel = lambda ln: (f"$+{ln}+5", 5)

    def add(op, text, operands, ln=None):
        rows.append((op, text, operands))

    for hi in range(16):
        # column 1: AJMP / ACALL with the page bits = hi>>1
        tgt = ((hi >> 1) << 8) | 0x55
        add(hi << 4 | 1, f"{'ACALL' if hi & 1 else 'AJMP'} 0{tgt:X}H", [tgt & 0xFF])
    fixed = {
        0x00: ("NOP", []), 0x02: ("LJMP 1234H", [0x12, 0x34]), 0x03: ("RR A", []),
        0x10: ("JBC 2BH,REL", [BIT, "r"]), 0x12: ("LCALL 1234H", [0x12, 0x34]), 0x13: ("RRC A", []),
        0x20: ("JB 2BH,REL", [BIT, "r"]), 0x22: ("RET", []), 0x23: ("RL A", []),
        0x30: ("JNB 2BH,REL", [BIT, "r"]), 0x32: ("RETI", []), 0x33: ("RLC A", []),
        0x40: ("JC REL", ["r"]), 0x42: ("ORL 45H,A", [DIR]), 0x43: ("ORL 45H,#67H", [DIR, IMM]),
        0x50: ("JNC REL", ["r"]), 0x52: ("ANL 45H,A", [DIR]), 0x53: ("ANL 45H,#67H", [DIR, IMM]),
        0x60: ("JZ REL", ["r"]), 0x62: ("XRL 45H,A", [DIR]), 0x63: ("XRL 45H,#67H", [DIR, IMM]),
        0x70: ("JNZ REL", ["r"]), 0x72: ("ORL C,2BH", [BIT]), 0x73: ("JMP @A+DPTR", []),
        0x80: ("SJMP REL", ["r"]), 0x82: ("ANL C,2BH", [BIT]), 0x83: ("MOVC A,@A+PC", []),
        0x90: ("MOV DPTR,#1234H", [0x12, 0x34]), 0x92: ("MOV 2BH,C", [BIT]), 0x93: ("MOVC A,@A+DPTR", []),
        0xA0: ("ORL C,/2BH", [BIT]), 0xA2: ("MOV C,2BH", [BIT]), 0xA3: ("INC DPTR", []),
        0xB0: ("ANL C,/2BH", [BIT]), 0xB2: ("CPL 2BH", [BIT]), 0xB3: ("CPL C", []),
        0xC0: ("PUSH 45H", [DIR]), 0xC2: ("CLR 2BH", [BIT]), 0xC3: ("CLR C", []),
        0xD0: ("POP 45H", [DIR]), 0xD2: ("SETB 2BH", [BIT]), 0xD3: ("SETB C", []),
        0xE0: ("MOVX A,@DPTR", []), 0xE2: ("MOVX A,@R0", []), 0xE3: ("MOVX A,@R1", []),
        0xF0: ("MOVX @DPTR,A", []), 0xF2: ("MOVX @R0,A", []), 0xF3: ("MOVX @R1,A", []),
        0x04: ("INC A", []), 0x14: ("DEC A", []), 0x24: ("ADD A,#67H", [IMM]), 0x34: ("ADDC A,#67H", [IMM]),
        0x44: ("ORL A,#67H", [IMM]), 0x54: ("ANL A,#67H", [IMM]), 0x64: ("XRL A,#67H", [IMM]),
        0x74: ("MOV A,#67H", [IMM]), 0x84: ("DIV AB", []), 0x94: ("SUBB A,#67H", [IMM]),
        0xA4: ("MUL AB", []), 0xB4: ("CJNE A,#67H,REL", [IMM, "r"]), 0xC4: ("SWAP A", []),
        0xD4: ("DA A", []), 0xE4: ("CLR A", []), 0xF4: ("CPL A", []),
        0x85: ("MOV 46H,45H", [0x45, 0x46]),  # source byte first
        0xB5: ("CJNE A,45H,REL", [DIR, "r"]), 0xD5: ("DJNZ 45H,REL", [DIR, "r"]),
        0x75: ("MOV 45H,#67H", [DIR, IMM]), 0xA5: None,
    }
    for op, v in fixed.items():
        if v:
            add(op, v[0], v[1])
    # columns 5..F: x = direct, @R0, @R1, R0..R7
    pattern = {0x0: "INC {x}", 0x1: "DEC {x}", 0x2: "ADD A,{x}", 0x3: "ADDC A,{x}", 0x4: "ORL A,{x}",
               0x5: "ANL A,{x}", 0x6: "XRL A,{x}", 0x7: "MOV {x},#67H", 0x8: "MOV 45H,{x}",
               0x9: "SUBB A,{x}", 0xA: "MOV {x},45H", 0xB: "CJNE {x},#67H,REL", 0xC: "XCH A,{x}",
               0xD: "DJNZ {x},REL", 0xE: "MOV A,{x}", 0xF: "MOV {x},A"}
    extra = {0x7: [IMM], 0x8: [DIR], 0xA: [DIR], 0xB: [IMM, "r"], 0xD: ["r"]}
    for hi in range(16):
        for lo in range(5, 16):
            op = hi << 4 | lo
            if op in fixed:
                continue
            x = "45H" if lo == 5 else f"@R{lo - 6}" if lo < 8 else f"R{lo - 8}"
            tmpl = pattern[hi]
            if hi == 0xD and lo in (6, 7):
                tmpl = "XCHD A,{x}"
                ops = []
            else:
                ops = ([DIR] if lo == 5 else []) + extra.get(hi, [])
            add(op, tmpl.format(x=x), ops)
    rows.sort()
    return rows


def opcode_test(asm, tmp, lower=False):
    rows = opcode_program()
    lines, want, pc = ["\tORG 0"], {}, 0
    for op, text, ops in rows:
        ln = 1 + len(ops)
        if "REL" in text:
            text = text.replace("REL", f"$+{ln}+5")
        lines.append("\t" + (text.lower() if lower else text))
        for i, b in enumerate([op] + [5 if o == "r" else o for o in ops]):
            want[pc + i] = b
        pc += ln
    lines.append("\tEND")
    src = Path(tmp) / "opcodes.a51"
    src.write_text("\n".join(lines) + "\n")
    rc, err, img = assemble(asm, src, tmp)
    ok = rc == 0 and img == want
    ops_covered = len({r[0] for r in rows})
    return ok, ops_covered, err if not ok else "", (img, want)


# --------------------------------------------------------------- fixtures
def fixture_tests(asm, tmp):
    results = []
    base = ROOT / "tests/fixtures"
    for ref in sorted(list(base.glob("asm51/**/*.hex")) + list(base.glob("sdas/*.ihx"))):
        src = next((s for s in ref.parent.iterdir()
                    if s.stem == ref.stem and s.suffix.lower() in (".a51", ".asm", ".s")), None)
        if src is None:
            continue
        rc, err, img = assemble(asm, src, tmp, ["-I", str(ROOT / "include")])
        want = read_hex(ref)
        if rc != 0 or img is None:
            results.append((src, False, err.strip().splitlines()[:3]))
            continue
        if img != want:
            diff = sorted(set(img) ^ set(want) | {a for a in set(img) & set(want) if img[a] != want[a]})
            a = diff[0]
            results.append((src, False, [f"{len(diff)} byte(s) differ, first at 0x{a:04X}: "
                                         f"asm51 {img.get(a)}, reference {want.get(a)}"]))
        else:
            results.append((src, True, []))
    return results


def macro_tests(asm, tmp):
    d = ROOT / "tests/fixtures/macro-cases"
    results = []
    for case in json.loads((d / "cases.json").read_text())["cases"]:
        rc, err, img = assemble(asm, d / case["source"], tmp)
        if "reject" in case:
            ok = rc != 0 and img is None and case["reject"].lower() in err.lower() and ":" in err
            results.append((case["id"], ok, err.strip()))
        else:
            want = bytes.fromhex(case["expectedHex"])
            got = bytes(img.get(a, 0) for a in range(max(img) + 1)) if img else b""
            ok = rc == 0 and got == want and len(img) == len(want)
            results.append((case["id"], ok, err.strip() or got.hex()))
    return results


NEGATIVE = [
    ("rel-range", " ORG 0\n SJMP FAR\n DS 200\nFAR: NOP\n END\n", "out of range", 2),
    ("ajmp-page", " ORG 7FDH\n AJMP 800H\n END\n", "2K page", 2),
    ("undefined", " ORG 0\n LJMP NOWHERE\n END\n", "undefined symbol", 2),
    ("duplicate", "X: NOP\nX: NOP\n END\n", "already defined", 2),
    ("bad-operands", " MOV @R2,A\n END\n", "bad indirect", 1),
    ("bad-combination", " MOVX A,R0\n END\n", "invalid operand", 1),
    ("imm-range", " MOV A,#300\n END\n", "out of range", 1),
    ("not-bit", " SETB 30H.1\n END\n", "not bit-addressable", 1),
    ("unknown", " FROB A\n END\n", "unknown instruction", 1),
    ("include", "$INCLUDE (missing.inc)\n END\n", None, None),
]


def negative_tests(asm, tmp):
    results = []
    for name, text, msg, line in NEGATIVE:
        src = Path(tmp) / f"{name}.a51"
        src.write_text(text)
        rc, err, img = assemble(asm, src, tmp)
        if msg is None:  # missing MCU include falls back to built-ins with a warning
            ok = rc == 0 and "warning" in err
        else:
            ok = rc != 0 and img is None and msg in err and f"{name}.a51:{line}:" in err
        results.append((name, ok, err.strip()))
    return results


# A few addresses from the STC datasheets' SFR address maps, so that a
# wrong edit to an include is caught even though the rest of the check
# derives its expectations from the include itself.
INC_SPOT = {
    "stc89.inc": {"XICON": 0xC0, "P4": 0xE8, "ISP_CONTR": 0xE7, "IPH": 0xB7, "PX3": 0xC7},
    "stc12.inc": {"SPSTAT": 0xCD, "SPCTL": 0xCE, "SPDAT": 0xCF, "P4": 0xC0, "P5": 0xC8,
                  "BRT": 0x9C, "SADEN": 0xB9, "PPCA": 0xBF, "CF": 0xDF},
    "stc15.inc": {"S4CON": 0x84, "INT_CLKO": 0x8F, "P_SW2": 0xBA, "T2L": 0xD7, "WKTCL": 0xAA,
                  "PWMCR": 0xF5, "P7": 0xF8, "SADDR": 0xA9, "CCF2": 0xDA},
}


def include_tests(asm, tmp):
    import re
    results = []
    for inc in sorted((ROOT / "include").glob("*.inc")):
        syms = []
        for line in inc.read_text().splitlines():
            m = re.match(r"\s*([A-Za-z_][A-Za-z0-9_]*)\s+(DATA|BIT)\s+([0-9A-Fa-f]+)H\b", line)
            if m:
                syms.append((m.group(1), m.group(2), int(m.group(3), 16)))
        spot = INC_SPOT.get(inc.name, {})
        declared = {n: a for n, _, a in syms}
        bad = [f"{n}: include says {declared.get(n)}, datasheet 0x{a:02X}"
               for n, a in spot.items() if declared.get(n) != a]
        if not syms or bad:
            results.append((inc.name, False, "; ".join(bad) or "no DATA/BIT definitions found"))
            continue
        want, pc = {}, 0
        for n, kind, a in syms:
            for b in ((0xE5 if kind == "DATA" else 0xA2), a):  # MOV A,dir / MOV C,bit
                want[pc] = b
                pc += 1
        body = [f" {'MOV A,' if k == 'DATA' else 'MOV C,'}{n}" for n, k, _ in syms]
        for dialect, text in (
                ("asm51", [f"$INCLUDE ({inc.name})", " ORG 0"] + body + [" END"]),
                ("sdas", [f'.include "{inc.name}"', " .area CSEG (ABS,CODE)", " .org 0"]
                 + [ln.replace("MOV A,", "mov a,").replace("MOV C,", "mov c,") for ln in body])):
            src = Path(tmp) / f"inc_{dialect}.asm"
            src.write_text("\n".join(text) + "\n")
            rc, err, img = assemble(asm, src, tmp, ["-x", dialect, "-I", str(ROOT / "include")])
            if rc != 0 or img != want:
                results.append((f"{inc.name} ({dialect})", False,
                                err.strip() or "image differs from the declared addresses"))
            else:
                results.append((f"{inc.name} ({dialect})", True, ""))
    return results


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--asm", default=str(ROOT / "asm51"))
    ap.add_argument("--json", type=Path)
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    fails = 0
    report = {}
    with tempfile.TemporaryDirectory() as tmp:
        ok, n, err, (img, want) = opcode_test(a.asm, tmp)
        ok2, _, err2, _ = opcode_test(a.asm, tmp, lower=True)
        print(f"opcodes: {n} opcodes + reserved A5 absent: {'PASS' if ok and ok2 else 'FAIL'}")
        if not (ok and ok2):
            fails += 1
            print("  " + (err or err2)[:2000])
            if img:
                for adr in sorted(want):
                    if img.get(adr) != want[adr]:
                        print(f"  first diff at {adr:04X}: got {img.get(adr)}, want {want[adr]:02X}")
                        break
        report["opcodes"] = {"covered": n, "pass": ok and ok2}

        fx = fixture_tests(a.asm, tmp)
        for group in ("asm51", "sdas"):
            rs = [r for r in fx if f"/fixtures/{group}/" in str(r[0])]
            good = sum(1 for r in rs if r[1])
            print(f"{group} fixtures: {good}/{len(rs)} byte-identical")
            report[f"fixtures_{group}"] = {"passed": good, "total": len(rs)}
            for src, okk, msg in rs:
                if not okk:
                    fails += 1
                    print(f"  FAIL {src.relative_to(ROOT)}: {' | '.join(msg)}")
                elif a.v:
                    print(f"  ok   {src.relative_to(ROOT)}")
        for title, rs in (("macro cases", macro_tests(a.asm, tmp)), ("diagnostics", negative_tests(a.asm, tmp)),
                          ("includes", include_tests(a.asm, tmp))):
            good = sum(1 for r in rs if r[1])
            print(f"{title}: {good}/{len(rs)}")
            report[title.replace(' ', '_')] = {"passed": good, "total": len(rs)}
            for name, okk, msg in rs:
                if not okk:
                    fails += 1
                    print(f"  FAIL {name}: {msg[:300]}")
    if a.json:
        a.json.write_text(json.dumps(report, indent=2) + "\n")
    print("ALL PASS" if not fails else f"{fails} FAILURE(S)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
