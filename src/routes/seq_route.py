# Race line along the game's ordered road list: Dijkstra over (node, progress k in the road list).
import heapq, math
from preview_route import *
armn = {}
for a in arms: armn.setdefault(a[9], set()).add(a[7])
noderoads = [set() for _ in range(N)]
interior = [set() for _ in range(N)]   # roads whose inner nodes (not an arm) this node is
for a in arms:
    s = a[9]
    if s >= N: continue
    noderoads[s].add(a[7])
for a in arms:
    s = a[9]
    if s >= N: continue
    for first in link[s]:
        prev, cur, seg = s, first, []
        end = None
        for _ in range(5000):
            if cur in armn: end = cur; break
            seg.append(cur)
            nx = [l for l in link[cur] if l != prev]
            if not nx: break
            prev, cur = cur, nx[0]
        # a chain belongs to the road named by the arms at both of its ends
        lab = {a[7]} if end is None else ({a[7]} & armn[end])
        for n in seg: noderoads[n] |= lab; interior[n] |= lab
# the graph without long "junction" hops (some junction records group arms up to 1 km apart: a straight hop
# between them is a teleport, not a road)
HOP = 60.0
SIDE = 0  # 3.0 tried (keep to the right-hand carriageway): no better, off
adj2 = [[] for _ in range(N)]
for i, nd in enumerate(nodes):
    for l in nd[:2]:
        if l != 0xFFFF and l < N:
            adj2[i].append(l); adj2[l].append(i)
for j, ns in junc.items():
    for a in ns:
        for b in ns:
            if a != b and a < N and b < N and d3(a, b) <= HOP: adj2[a].append(b)
# divided roads: a node's parallel partner on the other carriageway (unit offset towards it), so that the line keeps
# to the right-hand carriageway of the race direction
import numpy as np
_X = np.array([p[0] for p in P]); _Z = np.array([p[2] for p in P]); _Y = np.array([p[1] for p in P])
_DX = np.array([n[6] for n in nodes]); _DZ = np.array([n[7] for n in nodes])
partner = [None] * N
for i in range(N):
    ox = _X - _X[i]; oz = _Z - _Z[i]
    d = np.hypot(ox, oz)
    par = np.abs(_DX * _DX[i] + _DZ * _DZ[i]) > 0.95
    lat = np.abs(ox * -_DZ[i] + oz * _DX[i])
    ok = par & (d > 10) & (d < 50) & (lat > 0.85 * d) & (np.abs(_Y - _Y[i]) < 4)
    if ok.any():
        j = int(np.argmin(np.where(ok, d, 1e9)))
        partner[i] = (ox[j] / d[j], oz[j] / d[j])
def wrong_side(u, v):
    p = partner[u]
    if p is None: return False
    hx, hz = P[v][0] - P[u][0], P[v][2] - P[u][2]
    hl = math.hypot(hx, hz)
    if hl < 1e-3: return False
    rx, rz = -hz / hl, hx / hl   # right of the heading (x east, z south)
    return rx * p[0] + rz * p[1] > 0.5   # the other carriageway is on our right: we are on the left one
def seq_route(start, finish, roads, pen_other=4.0, pen_free=1.5):
    have = set().union(*noderoads)
    hasInner = set().union(*interior)
    L = [r for r in roads if r in have]
    K = len(L)
    s0, f0 = nearest(start), nearest(finish)
    def kstart():
        for k, r in enumerate(L[:3]):
            if r in noderoads[s0]: return k
        return 0
    k0 = kstart()
    dist = {(s0, k0): 0.0}; prev = {}
    q = [(0.0, s0, k0)]
    goal = None
    while q:
        d, u, k = heapq.heappop(q)
        if d > dist.get((u, k), 1e30): continue
        if u == f0 and k >= K - 2: goal = (u, k); break
        for v in adj2[u]:
            rv = noderoads[v]
            if k + 1 < K and (L[k + 1] in interior[v] or (L[k + 1] not in hasInner and L[k + 1] in rv)): nk, w = k + 1, 1.0
            elif L[k] in rv: nk, w = k, 1.0
            elif not rv: nk, w = k, pen_free
            else: nk, w = k, pen_other
            if SIDE and wrong_side(u, v): w *= SIDE
            nd = d + d3(u, v) * w
            if nd < dist.get((v, nk), 1e30):
                dist[(v, nk)] = nd; prev[(v, nk)] = (u, k); heapq.heappush(q, (nd, v, nk))
    if goal is None: return None
    out = [goal]
    while out[-1] in prev: out.append(prev[out[-1]])
    seq = [n for n, _ in out[::-1]]
    global LAST_STATES; LAST_STATES = out[::-1]
    L_ = sum(d3(seq[i], seq[i + 1]) for i in range(len(seq) - 1))
    return seq, L_
