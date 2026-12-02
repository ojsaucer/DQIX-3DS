/*
 * devkitARM's 3dsx.specs includes sync-dmb.specs, which aliases
 * __sync_synchronize to libgcc's ARMv7-tagged __sync_synchronize_dmb.
 * Supplying the same symbol locally with ARMv6K's CP15 DMB keeps that
 * member out of the link without changing compiler barriers or codegen.
 */
__attribute__((noinline, used))
void __sync_synchronize_dmb(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 5" : : "r"(0) : "memory");
}
