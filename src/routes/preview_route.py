import struct, math, sys
from route_pf import *
arms=[struct.unpack_from('<3fIHHIIIHBB', A, arm0+36*k) for k in range(na)]
link=[[l for l in nd[:2] if l!=0xFFFF and l<N] for nd in nodes]
def chain(a,b,limit=4000):
    # walk along node links (no junction hops) from a to b
    for first in link[a]:
        prev,cur,pts=a,first,[a,first]
        for _ in range(limit):
            if cur==b: return pts
            nx=[l for l in link[cur] if l!=prev]
            if not nx: break
            prev,cur=cur,nx[0]; pts.append(cur)
    return None
def build(pairs, start, finish):
    js=[(pairs[i+1],pairs[i]) for i in range(0,len(pairs),2)]  # (exit, entry)
    s=nearest(start); f=nearest(finish)
    seq=[]
    # start -> entry of J1
    p,_=path(s, arms[js[0][1]][9]); seq+=p
    for i,(ex,en) in enumerate(js):
        a=arms[ex][9]
        b=arms[js[i+1][1]][9] if i+1<len(js) else f
        c=chain(a,b)
        if c is None:
            c,_=path(a,b); print('  no chain between',hex(ex),'and next; dijkstra',len(c))
        seq+=c
    L=sum(d3(seq[i],seq[i+1]) for i in range(len(seq)-1))
    return seq,L
def parse(words):
    out=[]
    for w in words:
        v=int(w,16); lo,hi=v&0xffff,v>>16
        if lo>=na or hi>=na: break
        out+=[lo,hi]
    return out

def road_nodes(r):
    ns=[a[9] for a in arms if a[7]==r]
    out=set(ns)
    if len(ns)==2:
        c=chain(ns[0],ns[1])
        if c: out|=set(c)
    elif len(ns)==1:
        # walk until dead end or another arm node
        armn={a[9] for a in arms}
        for first in link[ns[0]]:
            prev,cur=ns[0],first
            for _ in range(4000):
                out.add(cur)
                if cur in armn: break
                nx=[l for l in link[cur] if l!=prev]
                if not nx: break
                prev,cur=cur,nx[0]
    return out
def restricted(locs, roads, pen=5.0):
    allowed=set()
    for r in roads: allowed|=road_nodes(r)
    def w(u,v): return d3(u,v)*(1 if (u in allowed and v in allowed) else pen)
    seq=[]
    for i in range(len(locs)-1):
        a,b=nearest(locs[i]),nearest(locs[i+1])
        dist={a:0};prev={};q=[(0,a)]
        while q:
            dd,u=heapq.heappop(q)
            if u==b:break
            if dd>dist[u]:continue
            for v in adj[u]:
                nd=dd+w(u,v)
                if nd<dist.get(v,1e18):dist[v]=nd;prev[v]=u;heapq.heappush(q,(nd,v))
        p=[b]
        while p[-1]!=a:p.append(prev[p[-1]])
        p=p[::-1]
        if seq and seq[-1]==p[0]:p=p[1:]
        seq+=p
    L=sum(d3(seq[i],seq[i+1]) for i in range(len(seq)-1))
    off=sum(d3(seq[i],seq[i+1]) for i in range(len(seq)-1) if not(seq[i] in allowed and seq[i+1] in allowed))
    return seq,L,off,len(allowed)

def mid_node(r):
    ns=sorted(road_nodes(r))
    if not ns: return None
    ns2=[a[9] for a in arms if a[7]==r]
    c=chain(ns2[0],ns2[1]) if len(ns2)==2 else None
    if c and len(c)>2: return c[len(c)//2]
    return None
def via_roads(start, finish, roads):
    wps=[start]+[P[m] for m in (mid_node(r) for r in roads) if m is not None]+[finish]
    return restricted(wps, roads)

_armn={a[9] for a in arms}
def road_nodes(r):
    out=set()
    for a in arms:
        if a[7]!=r: continue
        s=a[9]; out.add(s)
        for first in link[s]:
            prev,cur=s,first
            for _ in range(4000):
                out.add(cur)
                if cur in _armn: break
                nx=[l for l in link[cur] if l!=prev]
                if not nx: break
                prev,cur=cur,nx[0]
    return out
