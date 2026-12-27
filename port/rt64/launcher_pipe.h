// The Windows form of the launcher's pipes to the in-process renderer, with the POSIX names that inproc.cpp uses.
// CONKER_READY_FD takes the ready and close bytes. CONKER_RECORDING_FD becomes readable when a recording starts.
#pragma once

#include "../front/win_pipe.h"
#include <fcntl.h>
#include <io.h>
#include <process.h>

namespace {
    // The launcher passes a HANDLE. The CRT descriptor owns it from here on.
    int launcherFD(const char *name) {
        HANDLE pipe = launcherPipe(name);
        if (!pipe) return -1;
        const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(pipe), _O_BINARY | _O_RDWR);
        if (fd < 0) throw std::runtime_error(std::string("Cannot open the pipe in ") + name);
        return fd;
    }

    constexpr short POLLIN = 1;
    struct pollfd {
        int fd;
        short events, revents;
    };

    // One pipe, without a wait. As on Linux, a closed pipe counts as ready.
    int poll(const pollfd *pipe, unsigned, int) {
        return pipeState(reinterpret_cast<HANDLE>(_get_osfhandle(pipe->fd))) != PipeState::Idle;
    }
}
