// A macOS .app (decision 1 of notes/mac-linux-plan.md): its executable is the game itself (a start script would break
// its signature), so the exe sets its own folders as the Linux release's start script (linux/rotkxbox.sh) does, with
// the same rules and names. Outside a .app nothing here changes anything: the files stay beside the exe.
//   data: a portable.txt beside the .app keeps them in the .app's folder; else $<NAME>_DATA (ROTKXBOX_DATA), else
//         ~/Library/Application Support/Athelas/<data name> (rotk-xbox): --config settings.toml, --saves saves,
//         --log logs/<log>.log, --shader-cache shadercache, --screenshots Screenshots, --textures textures
//   game: --game <folder or .iso>, $<NAME>_GAME, a folder "assets" beside the .app, the .app's folder itself when an
//         .iso or the xbe is in it, the folder or .iso the player chose before (game.txt in the data folder), an assets
//         folder above the .app (a build tree's, as game_files.cpp looks above the exe)
// An argument the player gives wins. No game anywhere: a message box says where to put it, or lets the player choose
// it, which is remembered. Only macOS has .app bundles; on Linux only a test makes one (the same code runs there).
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "app/sdl_window.h"
#include "core/log.h"
#include "image_symbols.h"

// the data folder's name under Application Support/Athelas, the port's (XBE_DATA_NAME in its CMakeLists.txt)
#ifndef XBE_DATA_NAME
#define XBE_DATA_NAME ""
#endif

namespace app {

namespace {

namespace fs = std::filesystem;

// the .app the exe is in (X.app/Contents/MacOS/exe), empty outside one
const fs::path& Bundle() {
    static const fs::path app = [] {
        fs::path macos = ExeDir(), contents = macos.parent_path(), bundle = contents.parent_path();
        if (macos.filename() == "MacOS" && contents.filename() == "Contents" && bundle.extension() == ".app") return bundle;
        return fs::path();
    }();
    return app;
}

// where the .app really is. A downloaded (quarantined) .app opened from the folder it was unzipped in runs from a
// read-only copy at a random path (App Translocation) until Finder moves it: the folder beside it, with the game and
// portable.txt, is the original's. Security.framework says where that is (SecTranslocate, looked up at run time).
fs::path Beside() {
    static const fs::path dir = [] {
        fs::path app = Bundle();
#ifdef __APPLE__
        if (app.string().find("/AppTranslocation/") != std::string::npos) {
            using Original = CFURLRef (*)(CFURLRef, CFErrorRef*);
            void* sec = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
            auto original = sec ? reinterpret_cast<Original>(dlsym(sec, "SecTranslocateCreateOriginalPathForURL")) : nullptr;
            std::string s = app.string();
            CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(s.data()),
                                                                   CFIndex(s.size()), true);
            CFURLRef real = original && url ? original(url, nullptr) : nullptr;
            char buf[4096];
            if (real && CFURLGetFileSystemRepresentation(real, true, reinterpret_cast<UInt8*>(buf), sizeof buf)) app = buf;
            if (real) CFRelease(real);
            if (url) CFRelease(url);
        }
#endif
        return app.parent_path();
    }();
    return dir;
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// kGame.name ("ROTKXbox") as the start script's variables have it: ROTKXBOX_DATA, ROTKXBOX_GAME
std::string EnvValue(const char* suffix) {
    std::string var;
    for (wchar_t c : std::wstring(kGame.name)) var += char(std::toupper(int(c & 0x7F)));
    var += suffix;
    const char* v = std::getenv(var.c_str());
    return v ? v : "";
}

std::string DataName() {
    std::string name = XBE_DATA_NAME;
    if (name.empty())
        for (wchar_t c : std::wstring(kGame.name)) name += char(std::tolower(int(c & 0x7F)));
    return name;
}

fs::path DataDir() {
    fs::path beside = Beside();
    std::error_code ec;
    if (fs::is_regular_file(beside / "portable.txt", ec)) return beside;
    if (std::string d = EnvValue("_DATA"); !d.empty()) return d;
    const char* home = std::getenv("HOME");
    return fs::path(home && *home ? home : "/tmp") / "Library" / "Application Support" / "Athelas" / DataName();
}

fs::path Remembered() { return DataDir() / "game.txt"; }

// a folder holds the game: the xbe, or a disc image
bool HoldsGame(const fs::path& dir) {
    std::error_code ec;
    if (fs::is_regular_file(dir / IMAGE_XBE, ec)) return true;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        std::string ext = Lower(e.path().extension().string());
        if (ext == ".iso" && e.is_regular_file(ec)) return true;
    }
    return false;
}

fs::path FindBundleGame() {
    std::error_code ec;
    if (std::string g = EnvValue("_GAME"); !g.empty()) return g;
    fs::path beside = Beside();
    if (fs::is_directory(beside / "assets", ec)) return beside / "assets";
    if (HoldsGame(beside)) return beside;
    std::ifstream f(Remembered());
    std::string line;
    if (f && std::getline(f, line) && !line.empty() && fs::exists(line, ec)) return line;
    fs::path dir = beside;
    for (int i = 0; i < 4 && dir.has_parent_path() && dir.parent_path() != dir; i++) {
        dir = dir.parent_path();
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
    }
    return {};
}

bool Given(const std::vector<std::string>& argv, const char* name) {
    return std::find(argv.begin() + (argv.empty() ? 0 : 1), argv.end(), name) != argv.end();
}

std::vector<std::string> g_original;  // the command line as given, for the start again after a choice

std::string ExePath() {
#ifdef __APPLE__
    char buf[4096];
    uint32_t size = sizeof buf;
    return _NSGetExecutablePath(buf, &size) == 0 ? std::string(buf) : std::string();
#else
    return "/proc/self/exe";
#endif
}

}  // namespace

fs::path ResourceDir() {
    if (Bundle().empty()) return ExeDir();
    return Bundle() / "Contents" / "Resources";
}

namespace sdl {

bool BundleArgs(std::vector<std::string>& argv) {
    if (Bundle().empty()) return true;
    g_original = argv;
    fs::path data = DataDir();
    std::error_code ec;
    fs::create_directories(data / "logs", ec);
    const std::pair<const char*, fs::path> defaults[] = {
        {"--config", data / kGame.settings},          {"--saves", data / "saves"},
        {"--log", data / "logs" / (std::string(kGame.log) + ".log")}, {"--shader-cache", data / "shadercache"},
        {"--screenshots", data / "Screenshots"},      {"--textures", data / "textures"},
    };
    for (const auto& [name, path] : defaults)
        if (!Given(argv, name)) argv.insert(argv.end(), {name, path.string()});
    if (Given(argv, "--game")) return true;
    fs::path game = FindBundleGame();
    if (game.empty()) return false;
    argv.insert(argv.end(), {"--game", game.string()});
    return true;
}

void AskForGame() {
    LOGR("Game: none beside %s (in %s), and none chosen before", Bundle().filename().string().c_str(), Beside().string().c_str());
    std::string title(kGame.short_title, kGame.short_title + std::wcslen(kGame.short_title));
    std::string app = Bundle().filename().string(), beside = Beside().string();
    std::string text = "The game files couldn't be found.\n\nPut them beside " + app + " (in " + beside +
                       "): the disc image (.iso), or a folder named \"assets\" holding " + IMAGE_XBE +
                       " with the game's folders beside it. Or choose where they are.";
    while (!Args().no_dialogs && sdl::StartVideo()) {
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit"},
            {0, 1, "Choose Disc Image..."},
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 2, "Choose Folder..."},
        };
        SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, nullptr, title.c_str(), text.c_str(), 3, buttons, nullptr};
        int pressed = 0;
        if (!SDL_ShowMessageBox(&box, &pressed) || pressed == 0) break;
        // the dialog answers through a callback, maybe later: the events go round until it has
        struct Answer {
            std::atomic<bool> done{false};
            std::string path;
        } answer;
        auto done = [](void* user, const char* const* files, int) {
            auto* a = static_cast<Answer*>(user);
            if (files && files[0]) a->path = files[0];
            a->done = true;
        };
        static const SDL_DialogFileFilter kIso[] = {{"Xbox disc image", "iso"}};
        if (pressed == 2) SDL_ShowOpenFolderDialog(done, &answer, nullptr, beside.c_str(), false);
        else SDL_ShowOpenFileDialog(done, &answer, nullptr, kIso, 1, beside.c_str(), false);
        while (!answer.done) {
            SDL_Event e;
            SDL_WaitEventTimeout(&e, 50);
        }
        if (answer.path.empty()) continue;
        std::error_code ec;
        fs::path chosen = answer.path;
        bool ok = fs::is_directory(chosen, ec) ? HoldsGame(chosen) : fs::is_regular_file(chosen, ec);
        if (!ok) {
            text = chosen.string() + " has no " + IMAGE_XBE + " and no disc image.\n\nChoose the folder holding " +
                   IMAGE_XBE + " with the game's folders, or the disc image (.iso).";
            continue;
        }
        fs::create_directories(DataDir(), ec);
        std::ofstream(Remembered()) << chosen.string() << "\n";
        LOGR("Game: %s chosen, kept in %s; starting again with it", chosen.string().c_str(), Remembered().string().c_str());
        logx::Flush();
        // the start again finds it as it finds the game beside the .app (Args() is made once, before this)
        std::vector<char*> v;
        for (auto& a : g_original) v.push_back(a.data());
        v.push_back(nullptr);
        std::string exe = ExePath();
        execv(exe.c_str(), v.data());
        LOGE("game: couldn't start %s again (errno %d)", exe.c_str(), errno);
        break;
    }
    LOGR("Exit (%d): no game files", kExitNoGame);
    logx::Flush();
    std::_Exit(kExitNoGame);
}

}  // namespace sdl

}  // namespace app
#endif  // !_WIN32
