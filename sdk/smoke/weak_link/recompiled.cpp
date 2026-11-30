// stands in for the recompiler's output: each function's body as __imp__sub_*, and sub_* a weak alias of it that a
// host override may replace; sub_00011100 calls sub_00011000 from the same file, as recompiled code calls its callees
#include "weak_link.h"

X86_FUNC(__imp__sub_00011000) { ctx.eax = 1; }
X86_WEAK_FUNC(sub_00011000, __imp__sub_00011000)

X86_FUNC(__imp__sub_00011100) {
    sub_00011000(ctx, base);
    ctx.eax += 10;
}
X86_WEAK_FUNC(sub_00011100, __imp__sub_00011100)

// no override anywhere: the weak one stays
X86_FUNC(__imp__sub_00011200) { ctx.eax = 7; }
X86_WEAK_FUNC(sub_00011200, __imp__sub_00011200)
