import struct, math, heapq, sys
A = open('/tmp/aidata.bin','rb').read()
h = struct.unpack_from('<16I', A, 0)
N = h[3]; n0 = h[1]
nodes = [struct.unpack_from('<HHI3f2f2fI', A, n0 + 40*i) for i in range(N)]
P = [(n[3], n[4], n[5]) for n in nodes]
adj = [[] for _ in range(N)]
def d3(a, b): return math.dist(P[a], P[b])
for i, nd in enumerate(nodes):
    for l in nd[:2]:
        if l != 0xFFFF and l < N:
            adj[i].append(l); adj[l].append(i)
arm0, na = h[10], h[12]
junc = {}
for k in range(na):
    f = struct.unpack_from('<3fIHHIIIHBB', A, arm0 + 36*k)
    junc.setdefault(f[8], []).append(f[9])
for j, ns in junc.items():
    for a in ns:
        for b in ns:
            if a != b and a < N and b < N: adj[a].append(b)
def nearest(p):
    return min(range(N), key=lambda i: (P[i][0]-p[0])**2 + (P[i][2]-p[2])**2 + 4*(P[i][1]-p[1])**2)
def path(a, b):
    dist = {a: 0}; prev = {}; q = [(0, a)]
    while q:
        dd, u = heapq.heappop(q)
        if u == b: break
        if dd > dist[u]: continue
        for v in adj[u]:
            nd = dd + d3(u, v)
            if nd < dist.get(v, 1e18): dist[v] = nd; prev[v] = u; heapq.heappush(q, (nd, v))
    out = [b]
    while out[-1] != a: out.append(prev[out[-1]])
    return out[::-1], dist[b]
def route(locs):
    pts = []; total = 0
    for i in range(len(locs) - 1):
        p, d = path(nearest(locs[i]), nearest(locs[i+1]))
        if pts and pts[-1] == p[0]: p = p[1:]
        pts += p; total += d
    return pts, total
if __name__ == '__main__':
    for line in open('/tmp/routes.txt'):
        f = line.split()
        if f[0] != sys.argv[1]: continue
        locs = [tuple(map(float, x.split(','))) for x in f[3:]]
        pts, total = route(locs)
        print('route', f[0], 'nodes', len(pts), 'length', round(total))
        if len(sys.argv) > 2:
            learned = sorted(tuple(map(float, l.split(','))) for l in open(sys.argv[2]) if l[0].isdigit())
            poly = [P[i] for i in pts]
            def segd(p):
                best = 1e18
                for i in range(len(poly)-1):
                    ax, az = poly[i][0], poly[i][2]; ex, ez = poly[i+1][0]-ax, poly[i+1][2]-az; el = ex*ex+ez*ez
                    t = 0 if el < 1e-6 else max(0, min(1, ((p[1]-ax)*ex + (p[3]-az)*ez)/el))
                    best = min(best, (ax+ex*t-p[1])**2 + (az+ez*t-p[3])**2)
                return math.sqrt(best)
            ds = [segd(p) for p in learned[::5]]
            print('learned bins checked', len(ds), 'within 15 m', sum(d < 15 for d in ds), 'within 30 m', sum(d < 30 for d in ds), 'max', round(max(ds)))
            bad = [(learned[::5][i][0], round(d)) for i, d in enumerate(ds) if d >= 30]
            print('off-route stretches (s, dist):', bad[:40])
