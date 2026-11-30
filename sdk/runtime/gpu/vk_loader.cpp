#include "gpu/vk_loader.h"

#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_vulkan.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>

#include <climits>
#include <cstdlib>
#include <string>
#endif

namespace gpu::vk {

#define GPU_VK_DEFINE(name) PFN_##name name = nullptr;
GPU_VK_GLOBAL(GPU_VK_DEFINE)
GPU_VK_INSTANCE(GPU_VK_DEFINE)
GPU_VK_DEVICE(GPU_VK_DEFINE)
#undef GPU_VK_DEFINE
PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;

namespace {
void* g_library = nullptr;
VkInstance g_instance = VK_NULL_HANDLE;

#ifdef __APPLE__
// macOS has no system Vulkan: the loader (or a driver) comes with the app. In order: SDL_VULKAN_LIBRARY (a test's
// choice), the bundle's Contents/Frameworks, beside the exe (a build folder), the Vulkan SDK's, then dyld's own
// search (/usr/local/lib, Homebrew). Then, with no loader anywhere, MoltenVK opened directly (no layers, one driver).
std::string ExeDir() {
    uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    std::string p(n, '\0');
    if (_NSGetExecutablePath(p.data(), &n) != 0) return {};
    char real[PATH_MAX];
    if (realpath(p.c_str(), real)) p = real;
    size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

std::vector<std::string> Candidates() {
    std::vector<std::string> list;
    if (const char* e = std::getenv("SDL_VULKAN_LIBRARY"); e && *e) list.push_back(e);
    std::string exe = ExeDir();
    const char* sdk = std::getenv("VULKAN_SDK");
    for (const char* name : {"libvulkan.1.dylib", "libMoltenVK.dylib"}) {
        if (!exe.empty()) {
            list.push_back(exe + "/../Frameworks/" + name);
            list.push_back(exe + "/" + name);
        }
        if (sdk && *sdk) list.push_back(std::string(sdk) + "/lib/" + name);
        list.push_back(name);
        list.push_back(std::string("/usr/local/lib/") + name);
        list.push_back(std::string("/opt/homebrew/lib/") + name);
    }
    return list;
}

// the library opened, for SDL and the log
std::string g_path;

void* OpenApple() {
    for (const std::string& c : Candidates()) {
        void* h = dlopen(c.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h) continue;
        if (dlsym(h, "vkGetInstanceProcAddr")) {
            g_path = c;
            return h;
        }
        dlclose(h);  // a driver without the loader's entry point (Mesa's export only vk_icd*): SDL couldn't use it
    }
    return nullptr;
}
#endif

#ifndef _WIN32
// SDL's loader, once its video is up: the window's surface is made with the functions SDL looked up itself, so the
// instance must come from the same library (SDL_VULKAN_LIBRARY may name another one than libvulkan.so.1; on macOS
// SdlHint gives SDL the one found here)
PFN_vkGetInstanceProcAddr SdlLoader() {
    static PFN_vkGetInstanceProcAddr sdl = nullptr;
    if (!sdl && SDL_WasInit(SDL_INIT_VIDEO) && SDL_Vulkan_LoadLibrary(nullptr))
        sdl = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    return sdl;
}
#endif
}  // namespace

void SdlHint() {
#ifdef __APPLE__
    if (!g_library) g_library = OpenApple();
    if (g_library && !g_path.empty()) SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, g_path.c_str());
#endif
}

const char* LibraryName() {
#ifdef _WIN32
    return "vulkan-1.dll";
#elif defined(__APPLE__)
    return g_path.empty() ? "libvulkan.1.dylib" : g_path.c_str();
#else
    return "libvulkan.so.1";
#endif
}

bool OpenLibrary(const char** reason) {
#ifdef _WIN32
    if (vkGetInstanceProcAddr) return true;
    HMODULE m = ::LoadLibraryW(L"vulkan-1.dll");
    if (!m) {
        if (reason) *reason = "vulkan-1.dll isn't installed (the graphics driver has no Vulkan)";
        return false;
    }
    g_library = m;
    vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        reinterpret_cast<void*>(::GetProcAddress(m, "vkGetInstanceProcAddr")));
#else
    if (PFN_vkGetInstanceProcAddr sdl = SdlLoader()) {
        if (vkGetInstanceProcAddr == sdl) return true;
        vkGetInstanceProcAddr = sdl;  // (one opened before SDL's video started, by the probe, stays open)
    } else {
        if (vkGetInstanceProcAddr) return true;
#ifdef __APPLE__
        if (!g_library) g_library = OpenApple();
        if (!g_library) {
            if (reason) *reason = "no Vulkan loader (libvulkan.1.dylib) or MoltenVK in the app or on this Mac";
            return false;
        }
#else
        g_library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!g_library) {
            if (reason) *reason = "libvulkan.so.1 isn't installed";
            return false;
        }
#endif
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(g_library, "vkGetInstanceProcAddr"));
    }
#endif
    if (!vkGetInstanceProcAddr) {
        if (reason) *reason = "the Vulkan loader has no vkGetInstanceProcAddr";
        return false;
    }
#define GPU_VK_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(VK_NULL_HANDLE, #name));
    GPU_VK_GLOBAL(GPU_VK_LOAD)
#undef GPU_VK_LOAD
    if (!vkCreateInstance) {
        if (reason) *reason = "the Vulkan loader has no vkCreateInstance";
        return false;
    }
    return true;
}

void LoadInstance(VkInstance instance) {
    g_instance = instance;
#define GPU_VK_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetInstanceProcAddr(instance, #name));
    GPU_VK_INSTANCE(GPU_VK_LOAD)
#undef GPU_VK_LOAD
}

void LoadDevice(VkDevice device) {
#define GPU_VK_LOAD(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
    GPU_VK_DEVICE(GPU_VK_LOAD)
#undef GPU_VK_LOAD
}

PFN_vkVoidFunction Lookup(const char* name, void* instance) {
    VkInstance i = instance ? static_cast<VkInstance>(instance) : g_instance;
    return vkGetInstanceProcAddr ? vkGetInstanceProcAddr(i, name) : nullptr;
}

// VK_KHR_portability_enumeration: a portability driver (MoltenVK) is listed only when the instance asks for it
void AddPortability(const VkExtensionProperties* ext, uint32_t n, std::vector<const char*>& names, VkInstanceCreateFlags& flags) {
    for (uint32_t i = 0; i < n; i++)
        if (!std::strcmp(ext[i].extensionName, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            names.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            return;
        }
}

}  // namespace gpu::vk
