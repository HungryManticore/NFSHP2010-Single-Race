// ===================================================================== cops near the player (16.6)
// GitHub issue #1: the game places re-appearing cops relative to the race leader. In Single Race racer Hot Pursuit
// (g_copsNearPlayer, set at StopTraffic; ini [HotPursuit] CopsNearPlayer=0 turns it off) two native spots use the
// local player instead (claude/hp2010-cop-placement.md):
//  1. Wreck respawn placement 0x57A880: at 0x57A958 the loop that picks the leader (lowest race position, kept at
//     [esp+0xC]) is skipped: a jmp to CopsRespawnRefStub stores [R+0x5F04] (R = [obj+4], obj = esi) and continues at
//     0x57A9E3. The cop is placed min(250, player dtf - 100) m ahead of the player (still only when it is >= 250 m
//     away). Off: the stub runs the two original instructions (xor edi,edi / mov [esp+0xC],-1) and returns to 0x57A962.
//  2. Per-car reset 0x57F260: its cop branch calls the leader helper 0x57EE00 at 0x57F323; that call goes to
//     CopsResetRef, which returns the player's index when on, else calls 0x57EE00.
// Both are plain jumps / calls inside the game's own code; nothing else changes.
__asm__(".text\n.globl _CopsRespawnRefStub\n_CopsRespawnRefStub:\n"
        "  cmpl $0, _g_copsNearPlayer\n"
        "  je 1f\n"
        "  movl 4(%esi), %eax\n"
        "  movl 0x5F04(%eax), %eax\n"
        "  movl %eax, 0xC(%esp)\n"
        "  pushl $0x57A9E3\n"
        "  ret\n"
        "1:\n"
        "  xorl %edi, %edi\n"
        "  movl $-1, 0xC(%esp)\n"
        "  pushl $0x57A962\n"
        "  ret\n");
extern "C" void CopsRespawnRefStub();

typedef int(__fastcall* LeaderRef_t)(void* self, void* edx);
static int __fastcall CopsResetRef(void* self, void* edx) {
    if (g_copsNearPlayer) {
        uint32_t R = *(uint32_t*)((uint8_t*)self + 4);
        return *(int*)(R + 0x5F04);
    }
    return ((LeaderRef_t)0x57EE00)(self, edx);
}

static void InstallCopFix() {
    static const uint8_t kRespawnOrig[10] = {0x33, 0xFF, 0xC7, 0x44, 0x24, 0x0C, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t* p = (uint8_t*)0x57A958;
    bool a = !memcmp(p, kRespawnOrig, sizeof kRespawnOrig);
    if (a) {
        DWORD old;
        VirtualProtect(p, 10, PAGE_EXECUTE_READWRITE, &old);
        p[0] = 0xE9;
        *(int32_t*)(p + 1) = (int32_t)((uint32_t)&CopsRespawnRefStub - (0x57A958 + 5));
        memset(p + 5, 0x90, 5);
        VirtualProtect(p, 10, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 10);
    }
    uint8_t* q = (uint8_t*)0x57F323;
    bool b = q[0] == 0xE8 && 0x57F323 + 5 + *(int32_t*)(q + 1) == 0x57EE00 && q[-2] == 0x8B && q[-1] == 0xCE;
    if (b) {
        DWORD old;
        VirtualProtect(q + 1, 4, PAGE_EXECUTE_READWRITE, &old);
        *(int32_t*)(q + 1) = (int32_t)((uint32_t)&CopsResetRef - (0x57F323 + 5));
        VirtualProtect(q + 1, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), q, 5);
    }
    Log("cops near the player: wreck respawn placement %s, cop reset %s (on in Single Race racer Hot Pursuit; ini "
        "[HotPursuit] CopsNearPlayer)", a ? "patched (0x57A958)" : "NOT patched (code differs)",
        b ? "patched (0x57F323)" : "NOT patched (code differs)");
}
