// The end of an RT64 session after an error, on Windows. There is no fork, so the probe starts itself again for each
// case: conker-gbi-probe.exe --end NAME. On Linux, session_cases.h and error_cases.h test the same ends.
#pragma once
#include "error_cases.h"
#include <algorithm>

namespace RT64::Conker {
    struct EndCase {
        std::string name, expected;
        std::function<void()> body;
    };

    inline std::vector<EndCase> endCases() {
        const std::string device = "Unable to find devices that support Vulkan.\n"; // plume, for each FakeDevice
        const std::string lost = " failed with error code 0xFFFFFFFC.\nRT64 preview: the graphics device was lost (";
        std::vector<EndCase> cases;
        // The error leaves the function of a thread. No code of RT64 can catch it there.
        cases.push_back({"thread", device + "vkBeginCommandBuffer" + lost + "vkBeginCommandBuffer)\n", [] {
            static FakeDevice device;
            static plume::VulkanCommandQueue queue(&device, plume::RenderCommandListType::DIRECT);
            std::thread([] {
                auto list = queue.createCommandList();
                fault = {"vkBeginCommandBuffer", VK_ERROR_DEVICE_LOST};
                list->begin();
            }).join();
        }});
        // RT64 submits and waits in a destructor, which must not throw.
        for (const std::string call : {"vkEndCommandBuffer", "vkQueueSubmit", "vkWaitForFences"}) {
            cases.push_back({"destructor-" + call, device + call + lost + call + ")\n", [call] {
                static FakeDevice device;
                RenderWorker worker(&device, "test", plume::RenderCommandListType::DIRECT);
                fault = {call, VK_ERROR_DEVICE_LOST};
                const RenderWorkerExecution execution(&worker);
            }});
        }
        // The scopes of run() in inproc.cpp, with another thread that never ends by itself.
        cases.push_back({"session", "RT64 preview: broken\n", [] {
            std::thread([] { Sleep(INFINITE); }).detach();
            struct Application {
                void end() {}
                ~Application() { abort(); }
            } app;
            session(app, [] { throw std::runtime_error("broken"); });
        }});
        return cases;
    }

    // The child. It must not come back from the case.
    inline int runEnd(const std::string &name) {
        for (const EndCase &end : endCases()) {
            if (end.name != name) continue;
            atexit([] { fprintf(stderr, "exit handlers\n"); });
            reportThreadErrors();
            end.body();
            return 4;
        }
        return 5;
    }

    // What the launcher sees: the text, the exit status, and E with the same reason on the ready pipe.
    inline void probeEnds() {
        auto require = [](bool ok, const std::string &what) {
            if (ok) return;
            throw std::runtime_error("ends, " + what + " (Windows error " + std::to_string(GetLastError()) + ")");
        };
        char program[MAX_PATH];
        const DWORD length = GetModuleFileNameA(nullptr, program, MAX_PATH);
        require(length && length < MAX_PATH, "the name of the program");
        const auto cases = endCases();
        for (const EndCase &end : cases) {
            SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
            HANDLE errors, output, ready, writer;
            // The pipe holds the whole text, so the child never waits for this reader.
            require(CreatePipe(&errors, &output, &inherit, 1 << 16), "the pipe of the text");
            require(CreatePipe(&ready, &writer, &inherit, 0), "the ready pipe");
            SetHandleInformation(errors, HANDLE_FLAG_INHERIT, 0);
            SetHandleInformation(ready, HANDLE_FLAG_INHERIT, 0);
            const std::string number = std::to_string(reinterpret_cast<uintptr_t>(writer));
            require(!_putenv_s("CONKER_READY_FD", number.c_str()), "the variable");
            STARTUPINFOA startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdError = output;
            PROCESS_INFORMATION process;
            std::string command = "conker-gbi-probe --end " + end.name;
            require(CreateProcessA(program, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup,
                                   &process), "CreateProcess");
            CloseHandle(output);
            CloseHandle(writer);
            const bool ended = WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0;
            if (!ended) TerminateProcess(process.hProcess, 6);
            std::string text;
            char part[256];
            DWORD n, status = 0;
            while (ReadFile(errors, part, sizeof(part), &n, nullptr) && n) text.append(part, n);
            text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
            require(ended, end.name + ": no end after 30 seconds: " + text);
            require(GetExitCodeProcess(process.hProcess, &status), "status");
            require(text == end.expected && status == 2, end.name + ": status " + std::to_string(status) + ": " + text);
            std::string message;
            while (ReadFile(ready, part, sizeof(part), &n, nullptr) && n) message.append(part, n);
            require(GetLastError() == ERROR_BROKEN_PIPE, end.name + ": the end of the ready pipe");
            const std::string prefix = "RT64 preview: ";
            const std::string reason = text.substr(text.rfind(prefix) + prefix.size());
            require(message + "\n" == "E" + reason, end.name + ": the ready pipe: " + message);
            for (HANDLE handle : {errors, ready, process.hThread, process.hProcess}) CloseHandle(handle);
        }
        _putenv_s("CONKER_READY_FD", "");
        printf("ends passed (%zu)\n", cases.size());
    }
}
