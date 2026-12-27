// The pipe and the in-process renderer share the same private memory layout and GBI checks.
#pragma once

#include "hle/rt64_interpreter.h"
#include "live_viewport.h"
#include "live_window.h"
#include "live_title.h"
#include <array>
#include <iostream>
#include <vector>

namespace {
    using Word = uint32_t;
    void interrupt() {}

    constexpr Word GBI1 = 0x31494247, List = 0x450000, Payload = 0x500000;

    // The HLE interpreter walks to ENDDL without a length. Require a flat list, complete multi-command
    // forms and fresh payloads before handing it the packet.
    void checkList(RT64::Interpreter &interpreter, uint8_t *ram, const std::vector<Word> &words, Word bytes) {
        const auto require = [bytes](Word at, Word length) {
            if ((at & 7) || at < Payload || length > bytes || at - Payload > bytes - length)
                throw std::runtime_error("GBI address outside task payload");
        };
        for (size_t i = 0; i < words.size(); i += 2) {
            const Word cmd = words[i], address = words[i + 1], op = cmd >> 24;
            if (op == 0xdf && i + 2 == words.size()) return;
            if (op == 0x01) require(address, ((cmd >> 12) & 255) * 16);
            else if (op == 0xda) require(address, 64);
            else if (op == 0xdc) require(address, (((cmd >> 19) & 31) + 1) * 8);
            else if (op == 0xfd && address >= List) require(address, 1);
            else if (op == 0xe4) {
                if (i + 6 > words.size() || words[i+2] >> 24 != 0xe1 || words[i+4] >> 24 != 0xf1)
                    throw std::runtime_error("invalid GBI texture rectangle");
                i += 4;
            } else if (op == 0xe1) {
                if (i + 4 > words.size() || words[i+2] >> 24 != 0xdd || (words[i+2] & 65535) != 0x7ff)
                    throw std::runtime_error("invalid GBI microcode load");
                const Word text = words[i+3];
                require(text, address - text);
                require(address, 0x800);
                const auto *gbi = interpreter.gbiManager.getGBIForUCode(ram, text, address);
                if (!gbi || !gbi->isConker()) throw std::runtime_error("unknown GBI microcode switch");
                i += 2;
            } else if (op == 0xdd || op == 0xde || op == 0xdf || op == 0xe5 || op == 0x04) {
                throw std::runtime_error("unexpected GBI control command");
            }
        }
        throw std::runtime_error("missing GBI list end");
    }

    // RT64 takes the native window on Windows and the SDL window on Linux.
#ifdef _WIN32
    HWND renderWindow(SDL_Window *window) {
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info)) throw std::runtime_error(SDL_GetError());
        if (info.subsystem != SDL_SYSWM_WINDOWS) throw std::runtime_error("SDL has no native window");
        return info.info.win.window;
    }
#else
    SDL_Window *renderWindow(SDL_Window *window) { return window; }
#endif

    struct PrivateCore {
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x800000);
        uint32_t mi = 0;
        std::array<uint32_t, 22> regs{};
        std::array<uint8_t, 4096> dmem{}, imem{};
        std::array<uint8_t, 64> header{};
        RT64::Application::Core core;

        explicit PrivateCore(SDL_Window *window) : core{renderWindow(window), header.data(), ram.data(), dmem.data(), imem.data(), &mi,
            &regs[0],&regs[1],&regs[2],&regs[3],&regs[4],&regs[5],&regs[6],&regs[7],
            &regs[8],&regs[9],&regs[10],&regs[11],&regs[12],&regs[13],&regs[14],&regs[15],
            &regs[16],&regs[17],&regs[18],&regs[19],&regs[20],&regs[21],interrupt} {}
    };

    RT64::ApplicationConfiguration configuration() {
        RT64::ApplicationConfiguration config{};
        config.detectDataPath = false;
        config.useConfigurationFile = false;
        return config;
    }

    void drawGBI(RT64::Application &app, PrivateCore &memory, const Word *h, const std::vector<Word> &words) {
        auto &ram = memory.ram;
        if (h[4] != List || h[2] * 4 > Payload - List || h[5] <= Payload || (h[5] & 7) ||
            h[5] > Payload + h[3] - 0x800) throw std::runtime_error("invalid GBI task header");
        checkList(*app.interpreter, ram.data(), words, h[3]);
        memcpy(ram.data() + List, words.data(), words.size() * 4);
        app.interpreter->loadUCodeGBI(Payload, h[5], true);
        const auto *gbi = app.interpreter->hleGBI;
        if (!gbi || !gbi->isConker()) throw std::runtime_error("unknown GBI task microcode");
        app.processDisplayLists(ram.data(), List, 0, true);
        if ((memory.mi & 0x21) != 0x21) throw std::runtime_error("missing GBI task completion");
        if (getenv("CONKER_LIVE_TRACE") || h[1] == 1)
            std::cerr << "task=" << h[1] << " GBI commands=" << h[2] / 2 << " uploads=" << h[3] << "\n";
    }
}
