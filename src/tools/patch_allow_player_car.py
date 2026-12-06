# Single Race crash fix (2026-12-06): every Single Race event (2100000-2499999) gets flag 0c686dbf = 1
# ("an opponent may use the player's car"). Without it the game's opponent picker (0x544810) drops the
# opponent entries whose car equals the player's car and divides by the number left (0x544CB7): with 1 AI
# racer (or 1 AI cop) whose bundle car is the player's car, that is 0 -> integer divide by zero at loading.
# Many career / online events already have the flag set; it is read nowhere else.
# Fix 2 (same day): the same function also drops the player's car again after collecting the entries when
# flag d6271585 is set (0x544BC8, regardless of 0c686dbf); every HP Single Race event had it from the HP
# donor. It is cleared too (read nowhere else either).
#   python patch_allow_player_car.py <CHALLENGEINSTANCES in> <out>
import sys
from gen32 import Inst, DATA
F_ALLOW_PLAYER_CAR = 0x0C686DBF
F_EXCLUDE_PLAYER_CAR = 0xD6271585


def main(src, dst):
    g = Inst(open(src, 'rb').read())
    d = bytearray(g.d)
    fa, fx = g.field(F_ALLOW_PLAYER_CAR)[3], g.field(F_EXCLUDE_PLAYER_CAR)[3]
    n = 0
    for e, p in g.events.items():
        if 2100000 <= e < 2500000 and (d[p + DATA + fa], d[p + DATA + fx]) != (1, 0):
            d[p + DATA + fa], d[p + DATA + fx] = 1, 0
            n += 1
    g.b.set_data(g.ent, bytes(d))
    open(dst, 'wb').write(g.b.build())
    print(n, 'events patched')


if __name__ == '__main__':
    main(*sys.argv[1:3])
