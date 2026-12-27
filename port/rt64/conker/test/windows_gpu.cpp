// Test conker-gpu.dll and the launcher pipes on Windows without a GPU (port/rt64/build-windows.sh).
#include "../../inproc.h"
#include "../../launcher_pipe.h"
#include <cstdio>
#include <unistd.h>

namespace {
    void require(bool ok, const char *what) {
        if (ok) return;
        fprintf(stderr, "%s failed (Windows error %lu)\n", what, GetLastError());
        exit(1);
    }

    void makePipe(HANDLE &reader, HANDLE &writer) {
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        require(CreatePipe(&reader, &writer, &inherit, 0), "CreatePipe");
    }

    void pass(const char *name, HANDLE pipe) {
        require(!_putenv_s(name, std::to_string(reinterpret_cast<uintptr_t>(pipe)).c_str()), name);
    }

    DWORD queued(HANDLE pipe) {
        DWORD bytes = 0;
        require(PeekNamedPipe(pipe, nullptr, 0, nullptr, &bytes, nullptr), "PeekNamedPipe");
        return bytes;
    }

    void launcherPipes() {
        require(launcherFD("CONKER_READY_FD") == -1, "a missing pipe");
        HANDLE reader, writer;
        makePipe(reader, writer);
        pass("CONKER_READY_FD", writer);
        const int launcher = launcherFD("CONKER_READY_FD");
        // A view of 10 columns holds a newline byte. Text mode would add a byte.
        const unsigned char sent[] = {'1', 10, 0, 0, 0, 26, 0, 0, 0};
        unsigned char got[sizeof(sent) + 1];
        DWORD n;
        require(write(launcher, sent, sizeof(sent)) == int(sizeof(sent)) && queued(reader) == sizeof(sent) &&
                ReadFile(reader, got, sizeof(got), &n, nullptr) && n == sizeof(sent) && !memcmp(got, sent, n),
                "the ready message");
        close(launcher);
        CloseHandle(reader);

        makePipe(reader, writer);
        pass("CONKER_RECORDING_FD", reader);
        const pollfd recording{launcherFD("CONKER_RECORDING_FD"), POLLIN, 0};
        const auto launcherReadable = [](const pollfd &pipe) { return poll(&pipe, 1, 0) > 0; };
        require(!launcherReadable(recording), "an idle recording pipe");
        require(WriteFile(writer, "1", 1, &n, nullptr) && launcherReadable(recording), "a started recording");
        require(ReadFile(reader, got, 1, &n, nullptr) && !launcherReadable(recording), "a read recording byte");
        CloseHandle(writer);
        require(launcherReadable(recording), "a closed recording pipe"); // poll reports this too
        close(recording.fd);
        require(!_putenv_s("CONKER_RECORDING_FD", ""), "CONKER_RECORDING_FD");
    }

    // Run the DLL's start in a child. The renderer ends it with status 2. Return the text of the terminal, and what the
    // ready pipe gave.
    std::pair<std::string, std::string> failedStart(char *program, const std::string &ready, HANDLE reader, HANDLE writer) {
        HANDLE errors, output;
        makePipe(errors, output);
        require(!_putenv_s("CONKER_READY_FD", ready.c_str()), "CONKER_READY_FD");
        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdError = output;
        PROCESS_INFORMATION process;
        char command[] = "windows_gpu start";
        require(CreateProcessA(program, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process),
                "CreateProcess");
        CloseHandle(writer);
        CloseHandle(output);
        std::string text, message;
        char part[256];
        DWORD n, status = 0;
        while (ReadFile(errors, part, sizeof(part), &n, nullptr) && n) text.append(part, n);
        while (ReadFile(reader, part, sizeof(part), &n, nullptr) && n) message.append(part, n);
        require(GetLastError() == ERROR_BROKEN_PIPE, "the end of the ready pipe");
        require(WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0 &&
                GetExitCodeProcess(process.hProcess, &status), "the child's end");
        fputs(text.c_str(), stderr);
        require(status == 2, "exit status 2");
        return {text, message};
    }

    void failedStarts(char *program) {
        // The launcher shows the reason after E and starts N64 mode.
        HANDLE reader, writer;
        makePipe(reader, writer);
        const auto [vulkan, reason] = failedStart(program, std::to_string(reinterpret_cast<uintptr_t>(writer)), reader, writer);
        require(vulkan.find("Vulkan") != std::string::npos, "the message of a start without Vulkan");
        require(reason.size() > 1 && reason[0] == 'E' && vulkan.find("RT64 preview: " + reason.substr(1)) != std::string::npos,
                "the reason for the launcher");
        // The number is a handle, not a descriptor. A wrong one stops the start by name.
        makePipe(reader, writer);
        const auto [handle, none] = failedStart(program, "1048572", reader, writer);
        require(handle.find("Cannot open the pipe in CONKER_READY_FD") != std::string::npos, "a wrong ready handle");
        require(none.empty(), "an empty ready pipe");
    }

    // Run a command with a pad pipe, as the launcher does. play_start.py uses it.
    int withPad(int argc, char **argv) {
        HANDLE reader, writer;
        makePipe(reader, writer);
        pass("PORT_LIVE_PAD_FD", reader);
        std::string command;
        for (int i = 2; i < argc; ++i) command += (i > 2 ? " \"" : "\"") + std::string(argv[i]) + '"';
        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process;
        require(CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process),
                "CreateProcess");
        DWORD status = 0;
        require(WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0 &&
                GetExitCodeProcess(process.hProcess, &status), "the program's end");
        return int(status);
    }
}

int main(int argc, char **argv) {
    if (argc > 2) return withPad(argc, argv); // windows_gpu.exe pad PROGRAM ARGUMENT...
    if (argc == 2) {
        int aspect[2] = {};
        conker_gpu_start(0, ConkerGraphics{}, aspect);
        return 3; // RT64 started.
    }
    require(!conker_gpu_group_log(), "the default group log");
    launcherPipes();
    failedStarts(argv[0]);
    puts("windows_gpu: launcher pipes and a start without Vulkan passed");
}
