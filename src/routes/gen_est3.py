import math, os, sys
from seq_route import *
prev={}
for line in open(sys.argv[1]):
    f=line.split()
    if not f: continue
    n=int(f[0])%100000
    prev[n]=(float(f[1]),tuple(map(float,f[2:5])),tuple(map(float,f[5:8])),[int(x) for x in f[9:9+int(f[8])]])
out=sys.argv[2]; os.makedirs(out,exist_ok=True)
for n,(G,s,fi,roads) in sorted(prev.items()):
    r=seq_route(s,fi,roads,pen_other=25)
    if r is None: print(n,'FAILED'); continue
    seq,L=r
    poly=[P[i] for i in seq]; cum=[0.0]
    for i in range(1,len(poly)): cum.append(cum[-1]+math.dist(poly[i-1],poly[i]))
    with open(f'{out}/route{n}_est.csv','w') as o:
        o.write(f"# NFS11 Single Race helper: race line of Single Race route {n} rebuilt from the game's own route plan (event picker, {len(roads)} roads in order, game length {G:.1f}) on AI\\AIDATA.BNDL; total={cum[-1]:.1f}\n")
        sv,k=10.0,0
        while sv<cum[-1]:
            while k+1<len(cum) and cum[k+1]<sv:k+=1
            if k+1>=len(poly):break
            t=(sv-cum[k])/max(1e-6,cum[k+1]-cum[k])
            p=[poly[k][j]+(poly[k+1][j]-poly[k][j])*t for j in range(3)]
            o.write(f'{sv:.0f},{p[0]:.2f},{p[1]:.2f},{p[2]:.2f}\n'); sv+=20
    print('%3d game %7.0f ours %7.0f %+5.1f%%'%(n,G,L,(L-G)/G*100))
