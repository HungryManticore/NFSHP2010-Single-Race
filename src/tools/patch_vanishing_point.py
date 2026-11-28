# Vanishing Point (East Gorge, career Time Trial 572453): the racer Hot Pursuit (2200145) and Cop Hot Pursuit (2400145)
# Single Race events start at 674691 (start of career 1070152's route, 234 m further along the same road, with its
# own 8 grid points 674692-674699) instead of the Time Trial start 258187, which breaks the Hot Pursuit intro / start
# (upside-down view, player far behind the field). Same fix as the Remastered mod's bundle v12. Race 2100145 keeps 258187.
#   python patch_vanishing_point.py <CHALLENGEINSTANCES in> <out>
import sys, struct
from gen32 import Inst, F_LOCATIONS
NEW_LOC0 = (674691, 674695, 674692, 674693, 674694, 674696, 674697, 674698, 674699, 674692, 274492)  # HP grid order


def main(src, dst):
    g = Inst(open(src, 'rb').read())
    d = bytearray(g.d)
    for e in (2200145, 2400145):
        p = g.array(g.events[e], F_LOCATIONS)[0]
        old = struct.unpack_from('<11I', d, p + 0x20)
        assert old[0] in (258187, 674691), old
        struct.pack_into('<11I', d, p + 0x20, *NEW_LOC0)
        print(e, old, '->', NEW_LOC0)
    g.b.set_data(g.ent, bytes(d))
    open(dst, 'wb').write(g.b.build())


if __name__ == '__main__':
    main(*sys.argv[1:3])
