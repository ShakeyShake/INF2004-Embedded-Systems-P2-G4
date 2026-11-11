#!/usr/bin/env python3
"""float audit for macos / linux - same checks as float_audit.ps1 (AAI04).

    python3 tools/float_audit.py [build-integration]

needs arm-none-eabi-gcc / nm / objdump on PATH.
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# __wrap___aeabi_uidivmod etc are integer helpers - the pattern must not catch them
FLOAT_SYM = re.compile(
    r"^(__wrap_)?(__aeabi_([fd](add|sub|rsub|mul|div|neg|cmp\w*)|[fd]2\w+|\w+2[fd])"
    r"|(sqrt|sin|cos|tan|asin|acos|atan2?|exp|log|log10|pow|floor|ceil|round|fabs|fmod)f?)$")
OUR_OBJ = re.compile(r"[\\/](apps|components|shared[\\/]lockina_link)[\\/].*\.c\.obj$")


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def float_refs(obj):
    syms = (line.split()[-1] for line in run("arm-none-eabi-nm", "-u", str(obj)).splitlines() if line.strip())
    return [s for s in syms if FLOAT_SYM.match(s)]


def main():
    build = ROOT / (sys.argv[1] if len(sys.argv) > 1 else "build-integration")

    # prove the audit can see float before trusting a pass
    with tempfile.TemporaryDirectory() as tmp:
        c, o = Path(tmp, "probe.c"), Path(tmp, "probe.o")
        c.write_text("int probe(int x) { float f = (float)x * 1.5f; return (int)f; }\n")
        run("arm-none-eabi-gcc", "-mcpu=cortex-m0plus", "-mthumb", "-O1", "-c", str(c), "-o", str(o))
        if not float_refs(o):
            sys.exit("audit self-check failed: probe float use not detected")
    print("self-check: a float probe is detected (audit works)")

    elves = [e for e in sorted(build.glob("lockina_*.elf"))
             if (build / "CMakeFiles" / f"{e.stem}.dir").is_dir()]
    if not elves:
        sys.exit(f"no integration firmware in {build} - build first")

    failures = 0
    for elf in elves:
        objs = [o for o in (build / "CMakeFiles" / f"{elf.stem}.dir").rglob("*.c.obj")
                if OUR_OBJ.search(str(o)) and not re.search(r"pico[-_]sdk|pico_fix", str(o))]
        hits, ours = [], set()
        for o in objs:
            hits += [f"{o.name}: {r}" for r in float_refs(o)]
            for line in run("arm-none-eabi-nm", "--defined-only", str(o)).splitlines():
                parts = line.split()
                if len(parts) >= 3 and parts[1] in ("t", "T"):
                    ours.add(parts[2])
        current = None
        for line in run("arm-none-eabi-objdump", "-d", "--no-show-raw-insn", str(elf)).splitlines():
            m = re.match(r"^[0-9a-f]+ <([^>]+)>:$", line)
            if m:
                current = m.group(1)
                continue
            m = re.search(r"\b(bl|blx|b)\s+[0-9a-f]+ <([^>+]+)", line)
            if current in ours and m and FLOAT_SYM.match(m.group(2)):
                hits.append(f"{current} -> {m.group(2)}")
        print(f"{elf.stem}: {len(objs)} team objects, {len(ours)} team functions checked")
        if not objs:
            failures += 1
            print(f"FLOAT AUDIT FAIL: {elf.stem} (no team objects found - rebuild it)")
        elif hits:
            failures += 1
            for h in hits:
                print(f"  FLOAT: {h}")
            print(f"FLOAT AUDIT FAIL: {elf.stem}")
        else:
            print(f"FLOAT AUDIT PASS: {elf.stem}")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
