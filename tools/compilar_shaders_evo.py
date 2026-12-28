# Compiles the EVO generator's shaders and writes their .cso and .h:  python tools/compilar_shaders_evo.py
import glob, os, subprocess
from concurrent.futures import ThreadPoolExecutor
SHADERS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "OptiScaler", "shaders")
FXC = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe"))[-1]
# header: (source, [(array, define)])
SETS = {
    "EvoFg": ("EvoFg", [("EvoFg", None)]),
    "EvoFlowDown": ("EvoFlow", [("EvoFlowDown", "EVO_DOWN")]),
    "EvoFlowLevel": ("EvoFlow", [("EvoFlowLevel", "EVO_FLOW")]),
    "EvoHudPool": ("EvoFlow", [("EvoHudPool", "EVO_PASS_HUDPOOL")]),
    "EvoHudAmong": ("EvoFlow", [("EvoHudAmong", "EVO_PASS_HUDAMONG")]),
    "EvoShadeSum": ("EvoFlow", [("EvoShadeSum", "EVO_PASS_SHADESUM")]),
    "EvoShadeSolve": ("EvoFlow", [("EvoShadeSolve", "EVO_PASS_SHADESOLVE")]),
    "EvoHudZone": ("EvoFlow", [("EvoHudZone", "EVO_PASS_HUDZONE")]),
    "EvoMend": ("EvoFlow", [("EvoMend", "EVO_PASS_MEND")]),
    "EvoClean": ("EvoFlow", [("EvoClean", "EVO_PASS_CLEAN")]),
    "EvoField": ("EvoField", [("EvoField" + n, "EVO_FIELD_" + n.upper()) for n in ("Clear", "Near", "Motion", "Fill", "Keep")]),
    "EvoSmooth": ("EvoSmooth", [("EvoSmooth" + n, "EVO_" + n.upper()) for n in ("Clean", "Sharp", "Edges", "Smooth", "Follow")]),
}
def folder(name):
    return os.path.join(SHADERS, "evo_smooth" if name.startswith("EvoSmooth") else "evo_fg", "precompile")
def model(name):
    return "cs_5_0" if name.startswith("EvoSmooth") else "cs_5_1" # DirectX 11 takes 5_0
def compile_one(job):
    source, name, define = job
    P = folder(name)
    cso = os.path.join(P, name + "_Shader.cso")
    cmd = [FXC, "/nologo", "/T", model(name), "/E", "CSMain", "/O3"] + (["/D", define + "=1"] if define else [])
    r = subprocess.run(cmd + ["/Fo", cso, os.path.join(P, source + ".hlsl")], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(name + ": " + r.stderr)
    return name, open(cso, "rb").read()
jobs = [(s, n, d) for s, l in SETS.values() for n, d in l]
with ThreadPoolExecutor(6) as e:
    code = dict(e.map(compile_one, jobs))
for header, (source, arrays) in SETS.items():
    one = f" /D {arrays[0][1]}=1" if len(arrays) == 1 and arrays[0][1] else ""
    t = f"#pragma once\n\n// EVOLUTION-593: compiled from {source}.hlsl{', one array per entry,' if len(arrays) > 1 else ''} with fxc /T {model(header)} /E CSMain /O3{one}\n"
    for n, _ in arrays:
        b = code[n]
        t += f"inline static const unsigned char {n}_cso[] = {{\n"
        t += "".join("    " + " ".join(f"0x{x:02x}," for x in b[i:i + 19]) + "\n" for i in range(0, len(b), 19)) + "};\n"
    open(os.path.join(folder(header), header + "_Shader.h"), "w", newline="\n").write(t)
    print(header, [len(code[n]) for n, _ in arrays])
