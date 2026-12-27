// Preview of the native game. stdin is the live native task/VI stream (little endian).
#include "hle/rt64_application.h"
#include "hle/rt64_interpreter.h"
#include <array>
#include <poll.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <iostream>
#include <vector>
#include "live_gbi.h"
#include "live_compare.h"
#include "session.h"

namespace {

    bool readPacket(Viewport &viewport, void *buffer, size_t bytes, bool header = false) {
        size_t done = 0;
        while (done < bytes) {
            if (pumpEvents(viewport.window)) viewport.draw();
            pollfd input{STDIN_FILENO, POLLIN, 0};
            int ready = poll(&input, 1, 16);
            if (!ready || (ready < 0 && errno == EINTR)) continue;
            if (ready < 0) throw std::runtime_error("polling native stream failed");
            ssize_t n = read(STDIN_FILENO, static_cast<uint8_t *>(buffer) + done, bytes - done);
            if (n < 0 && errno == EINTR) continue;
            if (n == 0 && header && done == 0) return false;
            if (n <= 0) throw std::runtime_error("truncated native packet");
            done += size_t(n);
        }
        return true;
    }

    uint32_t hashWord(uint32_t hash, uint32_t value) {
        return (hash ^ value) * 16777619u;
    }

// Set up app and draw until the stream ends. The caller ends app, also after an error.
void play(RT64::Application &app, PrivateCore &memory, SDL_Window *hidden) {
    using namespace RT64;
    auto &ram = memory.ram;
    auto &mi = memory.mi;
    app.threadsAvailable = 4;
    app.userConfig.resolution = UserConfiguration::Resolution::Manual;
    // The comparison uses a fixed scale and the hidden window.
    const char *compareDir = getenv("CONKER_LIVE_COMPARE");
    const char *scale = getenv("CONKER_COMPARE_SCALE");
    const unsigned compareScale = scale && std::string(scale) == "2" ? 2 : 1;
    app.userConfig.resolutionMultiplier = compareDir ? compareScale : 3;
    app.userConfig.aspectRatio = UserConfiguration::AspectRatio::Original;
    app.userConfig.internalColorFormat = UserConfiguration::InternalColorFormat::Standard;
    app.userConfig.idleWorkActive = false;
    app.emulatorConfig.framebuffer.renderToRAM = true;
    app.emulatorConfig.dither.postBlendNoise = false;
    if (app.setup(0) != Application::SetupResult::Success) throw std::runtime_error("RT64 Vulkan setup");
    // The vertex probe reads the assembled faces, before projection and clipping.
    app.state->rsp->conkerScreen = true;
    std::cerr << "RT64 device " << app.device->getDescription().name << "\n";
    // port/tools/play sets CONKER_FULLSCREEN: 1 by default, 0 with --window. Fullscreen covers the desktop at its own
    // size and does not change the display mode; 876 x 648 is the window's size when F11 leaves fullscreen.
    const char *fullscreen = getenv("CONKER_FULLSCREEN");
    Uint32 windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
        (fullscreen && std::string(fullscreen) == "1" ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    const char *recordingFd = getenv("CONKER_RECORDING_FD");
    pollfd recording{recordingFd ? atoi(recordingFd) : -1, POLLIN, 0};
    auto *window = compareDir ? hidden : openWindow(rt64WindowTitle(getenv("CONKER_PLAY_MODE")), 876, 648, windowFlags);
    std::unique_ptr<FrameCompare> compare;
    if (compareDir) compare = std::make_unique<FrameCompare>(compareDir);
    {
        Viewport viewport(app, window);
        if (!compareDir) {
            if (const char *ready = getenv("CONKER_READY_FD")) {
                // As in inproc.cpp: a driver that refuses a pipeline of the main shader ends the process before the ready byte.
                app.rasterShaderCache->shaderUber->waitForPipelineCreation();
                const int fd = atoi(ready);
                if (write(fd, "1", 1) != 1) throw std::runtime_error("signaling RT64 startup");
                close(fd);
                unsetenv("CONKER_READY_FD"); // A later error (session.h) must not write to this number.
            }
        }
        std::vector<uint16_t> software;
        std::vector<uint8_t> captured;
        std::vector<Word> words;
        std::vector<uint8_t> textures;
        Word task = 0, field = 0, presentations = 0;
        uint64_t taskBytes = 0;
        Word feed = 0;
        try {
            for (;;) {
                std::array<Word, 6> h;
                if (!readPacket(viewport, h.data(), sizeof(h), true)) break;
                if (h[0] == 0x31504452 || h[0] == GBI1) {
                    if ((feed && feed != h[0]) || h[1] != task + 1 || h[2] < 2 || h[2] > 0x80000 || (h[2] & 1) ||
                        h[3] > 0x300000 || (h[3] & 7)) throw std::runtime_error("invalid native task");
                    feed = h[0];
                    task = h[1];
                    taskBytes += sizeof(h) + h[2] * 4 + h[3];
                    words.resize(h[2]);
                    textures.resize(h[3]);
                    readPacket(viewport, words.data(), words.size() * 4);
                    readPacket(viewport, textures.data(), textures.size());
                    if (compare) compare->task(h.data(), words.data(), textures.data());
                    for (size_t i = 0; i < textures.size(); i++) ram[Payload + (i ^ 3)] = textures[i];
                    if (!compare) viewport.updateScale();
                    mi = 0;
                    if (feed == GBI1) {
                        drawGBI(app, memory, h.data(), words);
                        continue;
                    }
                    unsigned triangles = 0, rectangles = 0;
                    for (size_t i = 0; i < words.size();) {
                        unsigned op = words[i] >> 24;
                        unsigned length = 2;
                        if (op >= 0xc8 && op <= 0xcf) {
                            length = 8 + ((op & 4) ? 16 : 0) + ((op & 2) ? 16 : 0) + ((op & 1) ? 4 : 0);
                            triangles++;
                        } else if (op == 0xe4 || op == 0xe5) {
                            length = 4;
                            rectangles++;
                        } else if (op == 0xf6) rectangles++;
                        else if (op < 0xe6) throw std::runtime_error("unexpected raw opcode");
                        if (length > words.size() - i) throw std::runtime_error("incomplete RDP command");
                        i += length;
                    }
                    app.processDisplayLists(reinterpret_cast<uint8_t *>(words.data()), 0, words.size() * 4, false);
                    if (!(mi & 0x20)) throw std::runtime_error("missing native DP completion");
                    if (getenv("CONKER_LIVE_TRACE") || task == 1)
                        std::cerr << "task=" << task << " level=" << int32_t(h[4]) << " frontend=" << h[5]
                            << " triangles=" << triangles << " rects=" << rectangles << " uploads=" << h[3] << "\n";
                } else if (h[0] == 0x31304956) {
                    const Word address = h[2], width = h[3], height = h[4];
                    if ((address != 0x100000 && address != 0x200000) || !width || width > 1024 || !height || height > 512)
                        throw std::runtime_error("invalid native VI");
                    field = h[1];
                    presentations++;
                    if (recording.fd >= 0 && poll(&recording, 1, 0) > 0) {
                        SDL_SetWindowTitle(window, rt64WindowTitle(nullptr));
                        recording.fd = -1;
                    }
                    bool trace = getenv("CONKER_LIVE_TRACE") || presentations == 1;
                    viewport.present(address, width, height, h[5] != 0, trace);
                    if (trace) {
                        uint32_t hash = 2166136261u;
                        unsigned lit = 0;
                        for (size_t i = 0; i < width * height; i++) {
                            uint16_t color;
                            memcpy(&color, &ram[(address + 2 * i) ^ 2], 2);
                            if (h[5]) color = 0;
                            lit += (color >> 1) != 0;
                            hash = hashWord(hash, color);
                        }
                        std::cerr << "field=" << field << " task=" << task << " address=" << std::hex << address << std::dec
                            << " width=" << width << " height=" << height << " lit=" << lit << " hash=" << std::hex << hash << std::dec << "\n";
                    }
                } else if (h[0] == 0x31504d43 && compare) {
                    // A shown frame of the comparison: the VI words, six more words, then the software pixels.
                    std::array<Word, 6> more;
                    readPacket(viewport, more.data(), sizeof(more));
                    const CompareInfo info{h[1], h[2], h[3], h[4], h[5], more[0], more[1], more[2], more[3], more[4],
                        more[5]};
                    if (info.task != task) throw std::runtime_error("stale RT64 comparison task");
                    if ((info.address != 0x100000 && info.address != 0x200000) || !info.width || info.width > 1024 ||
                        !info.height || info.height > 512) throw std::runtime_error("invalid compare frame");
                    field = info.field;
                    presentations++;
                    bool missing = false;
                    if (!info.viBlack) {
                        software.resize(size_t(info.width) * info.height);
                        readPacket(viewport, software.data(), software.size() * 2);
                        missing = !viewport.capture(info.address, info.width, info.height, compareScale, captured);
                    }
                    compare->compare(info, software.data(), captured, missing);
                } else throw std::runtime_error("unknown native packet");
            }
        } catch (const Quit &) {
        } catch (...) {
            // Keep the open episode's images for the report of a failed run.
            if (compare) compare->finish();
            throw;
        }
        if (compare) compare->finish();
        std::cerr << "RT64 complete tasks=" << task << " presentations=" << presentations << " field=" << field
                  << " feed=" << (feed == GBI1 ? "gbi" : "rdp") << " task_bytes=" << taskBytes << "\n";
    }
}

}

int main() {
    RT64::Conker::reportThreadErrors();
    try {
        checkSDL(SDL_Init(SDL_INIT_VIDEO));
        auto *hidden = SDL_CreateWindow("RT64 GPU", 0, 0, 64, 64, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
        if (!hidden) throw std::runtime_error(SDL_GetError());
        PrivateCore memory(hidden);
        RT64::Application app(memory.core, configuration());
        RT64::Conker::session(app, [&] { play(app, memory, hidden); });
        SDL_Quit(); // It also destroys the windows.
        return 0;
    } catch (...) {
        RT64::Conker::stopOnError();
    }
}
