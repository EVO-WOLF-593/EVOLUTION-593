# EVOLUTION-593 generator B: compiles precompile/EvoNet.hlsl with dxc:  python tools/compilar_red_evo.py OptiScaler/shaders/evo_fg/precompile
import glob,os,subprocess,sys,tempfile
from concurrent.futures import ThreadPoolExecutor
D=sys.argv[1]; DXC=sorted(glob.glob(r'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\dxc.exe'))[-1]
J=[['NET_PREPARE'],['NET_POOL'],['NET_INPUT=0'],['NET_INPUT=1'],['NET_UPDATE'],['NET_SAMPLES'],['NET_UNPACK'],['NET_FINAL'],['NET_EDGES'],['NET_STILL'],['NET_STROKES'],['NET_BUSY'],['NET_SEARCH=0'],['NET_SEARCH=1'],['NET_SETTLE=1'],['NET_CAMERA'],['NET_CLEAR'],['NET_CARRY'],['NET_CARRY','NET_FROM'],['NET_FIRE=0'],['NET_FIRE=1'],['NET_FIRE=2'],['NET_OVER=0'],['NET_OVER=1'],['NET_OVER=2'],['NET_FINAL','NET_EXACT'],['NET_NEED=0'],['NET_NEED=1'],['NET_NEED=2'],['NET_NEED=3']]
J=[x+[d for d in sys.argv[3:]] for x in J]
# weights in one go, outputs and points (BX x BY) of each thread, as in EvoNet_Dx12.cpp
V={'a': (4, 4, 1, 1), 'b': (4, 4, 1, 1), 'c': (4, 4, 1, 1), 'd': (8, 8, 1, 1), 'e': (8, 8, 1, 1), 'f': (4, 4, 1, 1), 'g': (32, 8, 2, 1), 'h': (20, 4, 2, 1), 'i': (24, 8, 2, 2), 'j': (24, 8, 2, 2), 'k': (24, 8, 2, 2)}
J+=[["NET_CONV","CI=%d"%i,"CO=%d"%V[k][0],"TO=%d"%V[k][1],"BX=%d"%V[k][2],"BY=%d"%V[k][3]]+x for k,i,x in [("a",124,[]),("b",64,[]),("b",64,["NET_ADD"]),("c",64,["NET_RAW"]),("d",96,[]),("e",48,[]),("e",48,["NET_ADD"]),("f",48,["NET_RAW"]),("g",32,[]),("g",32,["NET_ADD"]),("h",32,["NET_RAW"]),("i",56,[]),("j",24,[]),("k",24,["NET_RAW"])]]
def uno(k):
    f=os.path.join(tempfile.gettempdir(),'evonet_%d.cso'%k); r=subprocess.run([DXC,'-nologo','-O3','-T','cs_6_2','-enable-16bit-types','-E','CSMain']+[a for x in J[k] for a in('-D',x)]+['-Fo',f,os.path.join(D,'EvoNet.hlsl')],capture_output=True,text=True)
    if r.returncode: raise SystemExit(str(J[k])+r.stderr)
    return open(f,'rb').read()
with ThreadPoolExecutor(6) as e: C=list(e.map(uno,range(len(J))))
t='#pragma once\n\n// EVOLUTION-593: compiled from EvoNet.hlsl with dxc /T cs_6_2 /E CSMain /O3 -enable-16bit-types, one array per entry\n#include <cstddef>\n'
for k,b in enumerate(C): t+='alignas(4) inline static const unsigned char EvoNet_%d_cso[] = { // %s\n'%(k,' '.join(J[k]))+''.join('    '+' '.join('0x%02x,'%x for x in b[i:i+19])+'\n' for i in range(0,len(b),19))+'};\n'
t+='struct EvoNetCode\n{\n    const void* data;\n    size_t size;\n};\ninline static const EvoNetCode EvoNet_Code[] = {\n'+''.join('    { EvoNet_%d_cso, sizeof(EvoNet_%d_cso) },\n'%(k,k) for k in range(len(C)))+'};\n'
open(os.path.join(D,'EvoNet_Shader.h'),'w',newline='\n').write(t); print(len(C),'sombreadores',sum(map(len,C))//1024,'KB')
