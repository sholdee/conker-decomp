// The true refresh rate of the display and the times of its refreshes, for the display clock (Refreshes). Windows gives the
// rate only roughly (240 for 239.893 Hz, 143 for 143.856 Hz), so a thread waits for each refresh and measures it. Other
// systems have no measurement here, and the clock counts with the whole number of Hz.
#pragma once

#include "rt64_conker_clock.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <dxgi.h>
#endif

namespace RT64::Conker {
    // A line through the times of the last refreshes. Each time can be a little late, and some can be missing. A display with a
    // variable rate, or times that are not even for another reason, give no line.
    // With a variable rate the refreshes can follow the pictures of the port. Even pictures then look like an even display, and
    // the line fails as soon as the clock moves the pictures to it. So after a line that failed, the next one waits, each
    // time longer.
    class RefreshLine {
        static constexpr size_t Most = 512, Least = 120;
        static constexpr double Wait = 10e9, Longest = 600e9, Lasting = 60e9;
        struct Mark { double at; int64_t index; };
        std::vector<Mark> marks;
        Refreshes line{};
        double guess = 0, fitted = 0, before = 0; // ns: the reported period, the time of the last fit, and its period
        double born = 0, until = 0, wait = Wait; // ns: the start of the line, no line before this time, and the next wait
        int64_t last = 0;
        int bad = 0, apart = 0, agree = 0; // fits that are wrong in a row, times far from a refresh, fits that agree

        // The middle of the times that remain, as at and period. False: they are not even.
        bool fit(double &at, double &period) const {
            const Mark &newest = marks.back();
            if (double(marks.size()) < .7 * double(newest.index - marks.front().index)) return false; // too many are missing
            double limit = guess, off = 0;
            period = 0;
            for (int pass = 0; pass < 2; ++pass) { // the second pass without the times that are far from the line
                double n = 0, mi = 0, mt = 0, top = 0, low = 0;
                const auto each = [&](auto &&use) {
                    for (const Mark &m : marks) {
                        const double i = double(m.index - newest.index), t = m.at - newest.at;
                        if (!pass || std::abs(t - off - i * period) < limit) use(i, t);
                    }
                };
                each([&](double i, double t) { n++, mi += i, mt += t; });
                if (n < double(marks.size()) * .9) return false;
                mi /= n, mt /= n;
                each([&](double i, double t) { top += (i - mi) * (t - mt), low += (i - mi) * (i - mi); });
                if (!(low > 0)) return false;
                period = top / low, off = mt - mi * period, limit = guess * .1;
            }
            at = newest.at + off;
            return std::abs(period / guess - 1) < .02;
        }

    public:
        const Refreshes &now() const { return line; }
        // Another display: start again.
        void clear() {
            fail(0);
            until = 0, wait = Wait;
        }
        void fail(double t) {
            if (line.period > 0) {
                if (t - born > Lasting) wait = Wait;
                until = t + wait;
                wait = std::min(wait * 4, Longest);
            }
            marks.clear();
            line.period = before = 0;
            bad = apart = agree = 0;
        }

        // The time of a refresh in ns, and the period that the system reports.
        void add(double t, double reported) {
            if (reported != guess) clear(), guess = reported;
            if (t < until) return;
            if (!marks.empty() && t - marks.back().at > 500e6) marks.clear(); // after a pause, only the line stays
            int64_t index = last + 1;
            if (line.period > 0 || !marks.empty()) {
                const double steps = line.period > 0 ? (t - double(line.at.time_since_epoch().count())) / line.period : (t - marks.back().at) / guess;
                // A time in the middle between two refreshes could belong to each of them.
                if (std::abs(steps - std::round(steps)) > .25) {
                    if (++apart > 60) fail(t);
                    return;
                }
                index = (line.period > 0 ? line.index : last) + std::llround(steps);
                if (index <= last) return; // the same refresh again
                apart = std::max(apart - 1, 0);
            }
            if (marks.empty()) fitted = t;
            if (marks.size() == Most) marks.erase(marks.begin());
            marks.push_back({t, last = index});
            if (marks.size() < Least || t - fitted < 250e6) return;
            fitted = t;
            double at, period;
            const bool good = fit(at, period);
            // Four fits in a row must agree. The refreshes of a variable rate follow the pictures, and then the rate moves.
            const bool same = good && before > 0 && std::abs(period / before - 1) < 200e-6;
            agree = same ? agree + 1 : 0;
            if (same || !(line.period > 0)) before = good ? period : 0;
            if (!same) {
                if (line.period > 0 && ++bad >= 4) fail(t); // about a second
                return;
            }
            bad = 0;
            if (agree < 3 && !(line.period > 0)) return;
            if (!(line.period > 0)) born = t;
            line.at = Clock::time_point(std::chrono::nanoseconds((long long)at));
            line.index = index;
            line.period = period;
        }
    };

    class RefreshWatch {
        std::mutex mutex;
        Refreshes latest{};
        std::atomic<double> reported{0};

#ifdef _WIN32
        HWND window = nullptr;

        // The output of DXGI that shows the window. The DLL of DXGI is part of Windows.
        IDXGIOutput *find(HMONITOR monitor) const {
            using Create = HRESULT(WINAPI *)(REFIID, void **);
            static const HMODULE library = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            static const auto create = library ? reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(library, "CreateDXGIFactory1"))) : nullptr;
            IDXGIFactory1 *factory = nullptr;
            if (!create || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)))) return nullptr;
            IDXGIOutput *found = nullptr;
            IDXGIAdapter1 *adapter = nullptr;
            for (UINT a = 0; !found && factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
                IDXGIOutput *output = nullptr;
                for (UINT o = 0; !found && adapter->EnumOutputs(o, &output) == S_OK; ++o) {
                    DXGI_OUTPUT_DESC screen = {};
                    if (SUCCEEDED(output->GetDesc(&screen)) && screen.Monitor == monitor) found = output;
                    else output->Release();
                }
                adapter->Release();
            }
            factory->Release();
            return found;
        }

        void run() {
            RefreshLine line;
            const auto publish = [&] {
                std::lock_guard lock(mutex);
                latest = line.now();
            };
            for (DWORD pause = 1000;;) {
                const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
                IDXGIOutput *output = monitor ? find(monitor) : nullptr;
                auto before = Clock::now(), checked = before;
                int quick = 0;
                bool moved = false; // to another display, or this one has a new rate
                const double rate = reported;
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL); // it sleeps almost all the time
                while (output && SUCCEEDED(output->WaitForVBlank())) {
                    const auto now = Clock::now();
                    // While a display is off, the wait can end at once. No display has 2000 Hz.
                    quick = now - before < std::chrono::microseconds(500) ? quick + 1 : 0;
                    before = now;
                    if (quick > 20) break;
                    if (const double period = reported; period > 0) line.add(double(now.time_since_epoch().count()), period);
                    publish();
                    if (now - checked < std::chrono::seconds(1)) continue;
                    checked = now;
                    pause = 1000;
                    if ((moved = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != monitor || reported != rate)) break;
                }
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
                if (output) output->Release();
                line.clear();
                publish();
                if (moved) continue;
                Sleep(pause);
                pause = std::min<DWORD>(pause * 2, 8000);
            }
        }
#endif

    public:
#ifdef _WIN32
        // The thread runs until the process ends, because a wait for a display that is off can last forever. So does this object.
        void start(HWND shown) {
            window = shown;
            if (switchOn("CONKER_TRUE_REFRESH")) std::thread([this] { run(); }).detach();
        }
#endif
        // Whether these times still tell where the refreshes are: not older than two seconds, and near the rate that the system reports.
        static bool usable(const Refreshes &r, unsigned hz, Clock::time_point time) {
            return hz && r.period > 0 && time - r.at <= std::chrono::seconds(2) && std::abs(r.period * hz / 1e9 - 1) <= .02;
        }
        // hz: the rate that the system reports. ticks: refreshes for each picture. The result has period 0 if the times are not usable.
        Refreshes now(unsigned hz, unsigned ticks, Clock::time_point time) {
            reported = hz ? 1e9 / hz : 0;
            Refreshes result;
            {
                std::lock_guard lock(mutex);
                result = latest;
            }
            if (!usable(result, hz, time)) result.period = 0;
            // For tests, CONKER_REFRESH_LEAD gives another value, or "scan": a new one every 20 s.
            static const char *const wanted = std::getenv("CONKER_REFRESH_LEAD");
            static const auto begin = time;
            constexpr double leads[] = {.2, .35, .5, .65, .8, .95};
            if (!wanted) result.lead = Refreshes::best(result.period, ticks);
            else if (std::string_view(wanted) == "scan") result.lead = leads[(time - begin) / std::chrono::seconds(20) % std::size(leads)];
            else if (const double lead = std::atof(wanted); lead >= 0 && lead <= 2) result.lead = lead; // not for "nan"
            else result.lead = Refreshes::best(result.period, ticks);
            return result;
        }
    };
}
