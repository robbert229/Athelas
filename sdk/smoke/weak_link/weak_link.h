#pragma once
// the generated code's declarations (cpu/x86_ops.h), without its headers: the test needs no C++ library
struct X86Context {
    unsigned eax;
};
typedef unsigned char uint8_t;
#define X86_FUNC(name) extern "C" void name(X86Context& __restrict ctx, uint8_t* base)
#define X86_EXTERN_FUNC(name) extern "C" void name(X86Context& __restrict ctx, uint8_t* base)
#define X86_WEAK_FUNC(name, impl) \
    extern "C" __attribute__((weak, noinline)) void name(X86Context& __restrict ctx, uint8_t* base) { impl(ctx, base); }
X86_EXTERN_FUNC(sub_00011000);
X86_EXTERN_FUNC(sub_00011100);
X86_EXTERN_FUNC(sub_00011200);
extern "C" int weak_link_override_present();
