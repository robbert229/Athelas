// a host override (the game's hooks): the strong sub_00011000, calling the original body through __imp__
#include "weak_link.h"

X86_EXTERN_FUNC(__imp__sub_00011000);
X86_FUNC(sub_00011000) {
    __imp__sub_00011000(ctx, base);
    ctx.eax += 100;
}
// keeps this file's object wanted from an archive (a static library member is only loaded for a symbol not yet
// defined; a weak definition already counts as one, on lld and ld64 alike)
extern "C" int weak_link_override_present() { return 1; }
