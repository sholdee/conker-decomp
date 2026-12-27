#pragma once

#include <windows.h>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <system_error>

// tools/oschannel.py passes decimal HANDLE values, not CRT file descriptors.
inline HANDLE launcherPipe(const char *name) {
    const char *value = std::getenv(name);
    if (!value) return nullptr;
    uintptr_t handle;
    const char *end = value + std::strlen(value);
    auto parsed = std::from_chars(value, end, handle);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !handle || handle == UINTPTR_MAX)
        throw std::runtime_error(std::string("Invalid pipe handle in ") + name);
    return reinterpret_cast<HANDLE>(handle);
}

enum class PipeState { Idle, Data, Closed };

inline PipeState pipeState(HANDLE pipe) {
    DWORD available;
    if (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr))
        return available ? PipeState::Data : PipeState::Idle;
    DWORD error = GetLastError();
    if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED) return PipeState::Closed;
    throw std::system_error(error, std::system_category(), "PeekNamedPipe");
}
