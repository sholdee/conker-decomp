#include "rom_dialog.h"

#include <cstdlib>
#include <type_traits>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#else
#include <dlfcn.h>
#endif

#ifdef _WIN32
static std::string utf8(const wchar_t *text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.resize(size - 1);
    return result;
}

std::vector<std::string> utf8Arguments(int, char **) {
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> result;
    for (int i = 0; wide && i < count; ++i) result.push_back(utf8(wide[i]));
    LocalFree(wide);
    return result;
}

int chooseRom(std::string &path, std::string &reason) {
    // The Explorer dialog uses COM. A failure here leaves the dialog to report its own error.
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::wstring file(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = L"N64 ROM (*.z64, *.n64, *.v64, *.rom, *.bin)\0*.z64;*.n64;*.v64;*.rom;*.bin\0"
                         L"All files\0*.*\0";
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = DWORD(file.size());
    dialog.lpstrTitle = L"Sloprano 64: choose your ROM of the US version";
    dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    int status = 1;
    if (GetOpenFileNameW(&dialog)) {
        path = utf8(file.c_str());
        status = 0;
    } else if (DWORD error = CommDlgExtendedError()) {
        reason = "The file dialog failed (error " + std::to_string(error) + ")";
        status = 3;
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return status;
}
#else
std::vector<std::string> utf8Arguments(int argc, char **argv) {
    return std::vector<std::string>(argv, argv + argc);
}

namespace {
// The few GTK 3 calls of the dialog, found at run time. N64 mode and presenter --settings then need no GTK.
struct Gtk {
    int (*initCheck)(int *, char ***);
    void *(*dialogNew)(const char *, void *, int, const char *, ...);
    void *(*filterNew)();
    void (*filterSetName)(void *, const char *);
    void (*filterAddPattern)(void *, const char *);
    void (*addFilter)(void *, void *);
    int (*run)(void *);
    char *(*filename)(void *);
    void (*destroy)(void *);
    int (*eventsPending)();
    int (*mainIteration)();
    void (*free)(void *);

    bool load(void *library) {
        auto find = [&](auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
            return function != nullptr;
        };
        return find(initCheck, "gtk_init_check") && find(dialogNew, "gtk_file_chooser_dialog_new") &&
               find(filterNew, "gtk_file_filter_new") && find(filterSetName, "gtk_file_filter_set_name") &&
               find(filterAddPattern, "gtk_file_filter_add_pattern") &&
               find(addFilter, "gtk_file_chooser_add_filter") && find(run, "gtk_dialog_run") &&
               find(filename, "gtk_file_chooser_get_filename") && find(destroy, "gtk_widget_destroy") &&
               find(eventsPending, "gtk_events_pending") && find(mainIteration, "gtk_main_iteration") &&
               find(free, "g_free");
    }
};

bool set(const char *name) {
    const char *value = std::getenv(name);
    return value && *value;
}
} // namespace

int chooseRom(std::string &path, std::string &reason) {
    if (!set("DISPLAY") && !set("WAYLAND_DISPLAY")) {
        reason = "No display for a file dialog";
        return 3;
    }
    // GTK stays loaded until the program ends. Unloading it is not safe.
    void *library = dlopen("libgtk-3.so.0", RTLD_NOW | RTLD_LOCAL);
    Gtk gtk;
    if (!library) {
        const char *error = dlerror();
        reason = std::string("GTK 3 is not available: ") + (error ? error : "unknown error");
        return 3;
    }
    if (!gtk.load(library)) {
        reason = "GTK 3 lacks a call of the file dialog";
        return 3;
    }
    if (!gtk.initCheck(nullptr, nullptr)) {
        reason = "GTK 3 cannot open the display";
        return 3;
    }
    constexpr int open = 0, cancel = -6, accept = -3; // GTK_FILE_CHOOSER_ACTION_OPEN, GTK_RESPONSE_*
    void *dialog = gtk.dialogNew("Sloprano 64: choose your ROM of the US version", nullptr, open,
                                 "_Cancel", cancel, "_Open", accept, static_cast<const char *>(nullptr));
    void *roms = gtk.filterNew();
    gtk.filterSetName(roms, "N64 ROM (*.z64, *.n64, *.v64, *.rom, *.bin)");
    for (const char *pattern :
         {"*.z64", "*.Z64", "*.n64", "*.N64", "*.v64", "*.V64", "*.rom", "*.ROM", "*.bin", "*.BIN"})
        gtk.filterAddPattern(roms, pattern);
    gtk.addFilter(dialog, roms);
    void *all = gtk.filterNew();
    gtk.filterSetName(all, "All files");
    gtk.filterAddPattern(all, "*");
    gtk.addFilter(dialog, all);
    char *name = gtk.run(dialog) == accept ? gtk.filename(dialog) : nullptr;
    bool chosen = name != nullptr;
    if (chosen) path = name;
    gtk.free(name);
    gtk.destroy(dialog);
    while (gtk.eventsPending()) gtk.mainIteration(); // let the window close before the program goes on
    return chosen ? 0 : 1;
}
#endif
