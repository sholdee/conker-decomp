// refresh_windows.cpp: test 2 of the exact refresh rate. Can the port learn the true refresh rate and the times of the
// refreshes on Windows with any graphics card, also where VK_KHR_present_wait is off (patches/20-present-wait.patch)?
// It uses three documented ways and compares them, opens no window, changes nothing and sends nothing:
//   QueryDisplayConfig             the exact rate, as a fraction
//   DwmGetCompositionTimingInfo    the rate and the time of the last refresh, from the desktop's compositor
//   IDXGIOutput::WaitForVBlank     a thread that wakes at each refresh
// The model (refresh_model.cpp) needs refresh times that are right within 1 ms. Build: refresh_windows.sh. Run it once at the
// desktop and once while the game plays full screen: refresh_windows.exe [SECONDS]. The text also goes to refresh_windows.txt.
// It measures every display at the same time, because the game can be on any of them. "one refresh at" is in ns of the same
// clock as at= in the lines "LATE show" of the game's log (CONKER_LATE_LOG=1), so the two can be compared.
#ifndef UNICODE
#define UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <vector>

namespace {
    FILE *file;
    double perSecond;

    __attribute__((format(printf, 1, 2))) void say(const char *format, ...) {
        for (FILE *to : {stdout, file}) {
            if (!to) continue;
            va_list list;
            va_start(list, format);
            vfprintf(to, format, list);
            va_end(list);
            fflush(to);
        }
    }

    double now() {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return double(t.QuadPart) / perSecond;
    }

    // Times of refreshes, some of them late or missing. The line through them gives the rate and how far each one lies from it.
    struct Line {
        double period = 0, start = 0;
        std::vector<double> off; // ms, sorted
        int missed = 0;
        bool good() const { return off.size() > 100; }
        double part(double p) const { return off[std::min(off.size() - 1, size_t(p * double(off.size())))]; }
    };

    Line fit(const std::vector<double> &times, double guess) {
        Line line;
        if (times.size() < 3 || !(guess > 0)) return line;
        std::vector<double> index{0};
        for (size_t i = 1; i < times.size(); ++i) {
            const double steps = std::max(1., std::round((times[i] - times[i - 1]) / guess));
            line.missed += int(steps) - 1;
            index.push_back(index.back() + steps);
        }
        double mi = 0, mt = 0, top = 0, low = 0;
        for (size_t i = 0; i < times.size(); ++i) mi += index[i], mt += times[i] - times[0];
        mi /= double(times.size()), mt /= double(times.size());
        for (size_t i = 0; i < times.size(); ++i)
            top += (index[i] - mi) * (times[i] - times[0] - mt), low += (index[i] - mi) * (index[i] - mi);
        line.period = top / low;
        std::vector<double> at;
        for (size_t i = 0; i < times.size(); ++i) at.push_back(times[i] - index[i] * line.period);
        auto sorted = at;
        std::sort(sorted.begin(), sorted.end());
        line.start = sorted[sorted.size() / 2]; // the middle one: a few late times do not move it
        for (double a : at) line.off.push_back(std::abs(a - line.start) * 1e3);
        std::sort(line.off.begin(), line.off.end());
        return line;
    }

    bool show(const char *name, const Line &line) {
        if (!line.good()) return say("%s: too few refresh times\n", name), false;
        const bool ok = line.part(.99) <= 1;
        say("%s: one refresh at %.0f ns, period %.1f ns\n", name, line.start * 1e9, line.period * 1e9);
        say("%s: %.4f Hz. Refresh times off by: half of them up to %.3f ms, 99%% up to %.3f ms, the worst %.3f ms. Not seen: %d. %s\n",
            name, 1 / line.period, line.part(.5), line.part(.99), line.off.back(), line.missed, ok ? "GOOD ENOUGH" : "NOT EXACT ENOUGH");
        return ok;
    }

    // The exact rate that Windows reports for the display with this name.
    double reported(const wchar_t *display) {
        UINT32 paths = 0, modes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) return 0;
        std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
        const LONG error = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr);
        if (error != ERROR_SUCCESS) return say("QueryDisplayConfig: error %ld\n", error), 0;
        for (UINT32 i = 0; i < paths; ++i) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
            source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof source, path[i].sourceInfo.adapterId, path[i].sourceInfo.id};
            if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, display)) continue;
            const auto rate = path[i].targetInfo.refreshRate;
            if (!rate.Denominator) return 0;
            say("QueryDisplayConfig: %u/%u = %.4f Hz\n", rate.Numerator, rate.Denominator, double(rate.Numerator) / rate.Denominator);
            const UINT32 m = path[i].targetInfo.modeInfoIdx;
            if (m < modes && mode[m].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
                const auto v = mode[m].targetMode.targetVideoSignalInfo.vSyncFreq;
                if (v.Denominator) say("  signal of the display: %u/%u = %.4f Hz\n", v.Numerator, v.Denominator, double(v.Numerator) / v.Denominator);
            }
            return double(rate.Numerator) / rate.Denominator;
        }
        return 0;
    }

    struct Waiter {
        IDXGIOutput *output = nullptr;
        double end = 0, exact = 0, guess = 0;
        std::vector<double> times;
        HRESULT result = S_OK;
        bool main = false;
        HANDLE thread = nullptr;
        static DWORD WINAPI run(void *p) {
            auto &w = *static_cast<Waiter *>(p);
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            while (now() < w.end) {
                if (FAILED(w.result = w.output->WaitForVBlank())) break;
                w.times.push_back(now());
            }
            return 0;
        }
    };
}

// Made times of a display with a known rate: the calculation must find the rate, the missing refreshes and a wrong wake-up.
static int selfTest() {
    int bad = 0;
    unsigned dice = 1;
    const auto roll = [&] { return double((dice = dice * 1664525u + 1013904223u) >> 8) / 16777216.; };
    for (double hz : {59.9504, 60., 143.856, 239.901}) for (double late : {.05, .5, 3.}) {
        if (late * hz > 500) continue; // more than half a refresh late: nobody can tell which refresh it was
        std::vector<double> times;
        int gone = 0;
        for (int i = 0; i < int(20 * hz); ++i) {
            if (i && i % 97 == 0) gone++;
            else times.push_back(5000 + i / hz + roll() * late * 1e-3);
        }
        const Line line = fit(times, 1 / std::round(hz));
        const double error = std::abs(1 / line.period / hz - 1) * 1e6;
        const bool wide = late > 1;
        const bool ok = error < (wide ? 20 : 5) && line.missed == gone && (line.part(.99) > 1) == wide;
        if (!ok) bad++, say("self-test: %.4f Hz, %.2f ms late: found %.4f Hz, %d of %d missing, 99%% up to %.3f ms\n", hz, late, 1 / line.period, line.missed, gone, line.part(.99));
    }
    // The game's clock must be the counter that this program reads.
    const double before = now(), game = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), after = now();
    if (game < before - 1e-3 || game > after + 1e-3) bad++, say("self-test: the clock of the game is another one: %.6f and %.6f\n", game, before);
    say("self-test %s\n", bad ? "FAILED" : "passed");
    return bad;
}

int main(int count, char **words) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    perSecond = double(f.QuadPart);
    if (count > 1 && !strcmp(words[1], "--self-test")) return selfTest();
    file = fopen("refresh_windows.txt", "a");
    const double length = std::clamp(count > 1 ? atof(words[1]) : 20., 3., 600.);
    say("\nrefresh_windows 1, %.0f seconds\n", length);

    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)))) return say("no DXGI\n"), 1;
    std::vector<Waiter> displays;
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
        DXGI_ADAPTER_DESC1 card = {};
        adapter->GetDesc1(&card);
        IDXGIOutput *output = nullptr;
        for (UINT o = 0; adapter->EnumOutputs(o, &output) == S_OK; ++o) {
            DXGI_OUTPUT_DESC screen = {};
            output->GetDesc(&screen);
            DEVMODEW mode = {};
            mode.dmSize = sizeof mode;
            EnumDisplaySettingsW(screen.DeviceName, ENUM_CURRENT_SETTINGS, &mode);
            const unsigned whole = mode.dmDisplayFrequency % 10 == 9 ? mode.dmDisplayFrequency + 1 : mode.dmDisplayFrequency;
            Waiter w;
            w.output = output;
            w.main = !screen.DesktopCoordinates.left && !screen.DesktopCoordinates.top;
            say("display %zu%s: %lux%lu, card: %ls\n  Windows says %lu Hz, so version 1.1.4 of the game uses %u Hz\n", displays.size() + 1, w.main ? " (main)" : "",
                mode.dmPelsWidth, mode.dmPelsHeight, card.Description, mode.dmDisplayFrequency, whole);
            w.exact = reported(screen.DeviceName);
            if (!(w.exact > 0)) say("  QueryDisplayConfig: no rate\n");
            w.guess = w.exact > 0 ? 1 / w.exact : whole ? 1. / whole : 0;
            displays.push_back(w);
        }
        adapter->Release();
    }
    if (displays.empty()) return say("no display\n"), 1;

    const double end = now() + length;
    for (auto &w : displays) {
        w.end = end;
        if (!(w.thread = CreateThread(nullptr, 0, Waiter::run, &w, 0, nullptr))) return say("no thread\n"), 1;
    }
    std::vector<double> desktop;
    double desktopRate = 0;
    HRESULT desktopResult = S_OK;
    while (now() < end) {
        DWM_TIMING_INFO info = {};
        info.cbSize = sizeof info;
        if (FAILED(desktopResult = DwmGetCompositionTimingInfo(nullptr, &info))) break;
        const double at = double(info.qpcVBlank) / perSecond;
        if (desktop.empty() || at > desktop.back() + .001) desktop.push_back(at);
        if (info.qpcRefreshPeriod) desktopRate = perSecond / double(info.qpcRefreshPeriod);
        Sleep(3);
    }
    if (FAILED(desktopResult)) say("DwmGetCompositionTimingInfo: error %08lx\n", (unsigned long)desktopResult);
    else say("DwmGetCompositionTimingInfo: says %.4f Hz\n", desktopRate);
    // The desktop has one timing for all displays. Which display it follows is not documented, so each one is compared with it.
    int good = 0;
    for (size_t i = 0; i < displays.size(); ++i) {
        auto &w = displays[i];
        say("display %zu%s\n", i + 1, w.main ? " (main)" : "");
        if (WaitForSingleObject(w.thread, 2000) != WAIT_OBJECT_0) { // The display can be off. The thread still writes its list.
            say("  WaitForVBlank: did not come back\n");
            continue;
        }
        if (FAILED(w.result)) say("  WaitForVBlank: error %08lx after %zu refreshes\n", (unsigned long)w.result, w.times.size());
        const Line waits = fit(w.times, w.guess), dwm = fit(desktop, w.guess);
        const bool a = show("  WaitForVBlank", waits), b = show("  desktop timing", dwm);
        if (waits.good() && w.exact > 0)
            say("  The reported rate and the measured one differ by %.1f parts in a million.\n", (1 / waits.period / w.exact - 1) * 1e6);
        if (waits.good() && dwm.good()) {
            double apart = std::remainder(waits.start - dwm.start, waits.period);
            say("  The two kinds of refresh times lie %.3f ms apart.\n", apart * 1e3);
        }
        say("  result: exact rate %s, refresh times %s\n", w.exact > 0 ? "yes" : "NO", a && b ? "both ways" : a ? "from WaitForVBlank" : b ? "from the desktop timing" : "NO");
        good += w.exact > 0 && (a || b);
    }
    fflush(nullptr);
    _exit(good == int(displays.size()) ? 0 : 1); // A thread of a display that is off can still wait.
}
