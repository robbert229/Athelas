// the exit status is 0 when every call went where it should: sub_00011000 to the override (101), sub_00011100's
// call inside the recompiled file to it as well (111), and sub_00011200 to its own weak body (7)
#include "weak_link.h"

extern "C" int printf(const char*, ...);

int main() {
    X86Context c{};
    int bad = 0;
    c.eax = 0;
    sub_00011000(c, nullptr);
    printf("sub_00011000: %u (101 expected: the override)\n", c.eax);
    bad |= c.eax != 101;
    c.eax = 0;
    sub_00011100(c, nullptr);
    printf("sub_00011100: %u (111 expected: its call reached the override)\n", c.eax);
    bad |= c.eax != 111;
    c.eax = 0;
    sub_00011200(c, nullptr);
    printf("sub_00011200: %u (7 expected: the weak body)\n", c.eax);
    bad |= c.eax != 7;
    bad |= weak_link_override_present() != 1;
    printf("%s\n", bad ? "FAIL" : "ok");
    return bad;
}
