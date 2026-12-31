# Los pesos de la red del generador B, en el orden en que los lee EvoNet_Dx12.cpp:  exportar_red_evo.py <modelo.pt> <salida.h>
import sys,torch,numpy as np
d=torch.load(sys.argv[1],map_location='cpu'); P=[]
P2=[]
Z=[int(x) for x in (sys.argv[3] if len(sys.argv)>3 else '4,4,4,8,8,4,16,4').split(',')]
for s,(a_,p,f_,n) in enumerate(((Z[0],Z[1],Z[2],6),(Z[3],Z[4],Z[5],6),(Z[3],Z[6],Z[7],4))):
    P2+=[('e.%d.a'%s,a_)]+[('e.%d.b.%d'%(s,j),p) for j in range(n)]+[('e.%d.f'%s,f_)]
P2+=[('elige.%d'%j,24) for j in(0,2,4,6,8)]; usados=0
for n,p in P2:
    w,b=d[n+'.weight'].float().numpy(),d[n+'.bias'].float().numpy(); CO,CI=w.shape[:2]; assert CO%p==0,(n,CO,p); usados+=w.size+b.size
    for q in range(0,CO,p):
        P.append(w[q:q+p].reshape(p//4,4,CI//4,4,3,3).transpose(2,4,5,0,3,1).ravel()); P.append(b[q:q+p])
a=np.concatenate(P).astype(np.float16); assert a.size==usados==sum(v.numel() for v in d.values()) and np.isfinite(a).all(); u=np.frombuffer(a.tobytes()+b'\0'*(-a.nbytes%4),np.uint32)
open(sys.argv[2],'w',newline='\n').write('#pragma once\n\n// EVOLUTION-593 generator B: the weights of our network, trained by us on our own recordings; two half floats in each number\n#include <cstdint>\ninline constexpr unsigned EvoNet_Numbers = %d;\ninline static const uint32_t EvoNet_Halves[] = {\n'%a.size+''.join('    '+' '.join('0x%08x,'%x for x in u[i:i+12])+'\n' for i in range(0,len(u),12))+'};\n'); print(a.size,'numeros, el mayor',abs(a).max())
