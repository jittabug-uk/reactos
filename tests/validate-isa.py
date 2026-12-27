"""Guard against accidentally targeting a newer CPU than baseline x86-64.

The compiler's explicit -march=x86-64 is the primary control. This secondary
check rejects newer general-register instructions implicated in the first CI
boot exception; it is not a complete instruction-set verifier.
"""
import re,subprocess,sys
asm=subprocess.check_output(["objdump","-d","--no-show-raw-insn",sys.argv[1]],text=True)
unsupported={"shrx","shlx","sarx","rorx","bzhi","pdep","pext","mulx",
             "andn","bextr","blsi","blsmsk","blsr","tzcnt","lzcnt","popcnt"}
bad=[]
for line in asm.splitlines():
    m=re.match(r"\s*[0-9a-f]+:\s+(\S+)",line)
    if m and (m[1].lower() in unsupported or m[1].lower().startswith("v")):
        bad.append(line.strip())
if bad:
    raise SystemExit("FAIL: post-baseline instructions in kernel:\n"+"\n".join(bad))
print("PASS: no unexpected BMI/BMI2, POPCNT, LZCNT, TZCNT or AVX mnemonics in kernel")
