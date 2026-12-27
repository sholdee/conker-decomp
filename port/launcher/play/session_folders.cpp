// The files and folders of a session.
#include "launcher_impl.h"

namespace launcher::play {

// os.access(path, os.X_OK), and Path.is_file().
bool executable(const fs::path &path) {
#ifdef _WIN32
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    return ::access(path.c_str(), X_OK) == 0;
#endif
}
bool is_file(const fs::path &path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}
bool is_dir(const fs::path &path) {
    std::error_code error;
    return fs::is_directory(path, error);
}

// The recording of ordinary play has a write error, or its disk has too little space left: its log then gives its
// space back.
bool space_needed(const movie::RecordJournal &journal) {
    if (journal.error()) return true;
    const auto left = movie::free_space(journal.path().parent_path());
    return left && *left < movie::SAVE_RESERVE;
}

namespace {

// --- Folders (play new_session, discard_empty_session, folder_identity, discard_failed_recovery) ---

void unlink_missing_ok(const fs::path &path) {
#ifdef _WIN32
    if (DeleteFileW(path.c_str())) return;
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return;
    movie::os_error(error == ERROR_ACCESS_DENIED ? EACCES : EIO, &path);
#else
    if (::unlink(path.c_str()) == 0 || errno == ENOENT) return;
    movie::os_error(errno, &path);
#endif
}

}  // namespace

bool remove_folder(const fs::path &path) {
#ifdef _WIN32
    return RemoveDirectoryW(path.c_str()) != 0;
#else
    return ::rmdir(path.c_str()) == 0;
#endif
}

void discard_empty_session(const fs::path &directory) {
    for (const char *name : {"start.eep", movie::JOURNAL_NAME, STALL_NAME}) unlink_missing_ok(directory / name);
    remove_folder(directory);  // keep a folder that holds anything else
}

// The same after a write error: a file that stays is no error of the session. True if the folder is gone.
bool drop_session(const fs::path &directory) {
    std::error_code none;
    for (const char *name : {"start.eep", movie::JOURNAL_NAME, STALL_NAME}) fs::remove(directory / name, none);
    return remove_folder(directory);
}

// The device and file number of the directory itself (lstat), or nothing.
Identity folder_identity(const fs::path &directory) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(directory.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) movie::os_error(ENOENT, &directory);
    BY_HANDLE_FILE_INFORMATION info{};
    const BOOL ok = GetFileInformationByHandle(handle, &info);
    CloseHandle(handle);
    if (!ok) movie::os_error(EIO, &directory);
    const std::uint64_t index = std::uint64_t(info.nFileIndexHigh) << 32 | info.nFileIndexLow;
    if (!index) return std::nullopt;
    return std::make_pair(std::uint64_t(info.dwVolumeSerialNumber), index);
#else
    struct stat info {};
    if (::lstat(directory.c_str(), &info) != 0) movie::os_error(errno, &directory);
    if (!info.st_ino) return std::nullopt;
    return std::make_pair(std::uint64_t(info.st_dev), std::uint64_t(info.st_ino));
#endif
}

void discard_failed_recovery(const fs::path &directory, const Identity &made) {
    try {
        if (!made || folder_identity(directory) != made) return;
        std::set<std::string> names;
        for (const auto &entry : fs::directory_iterator(directory)) names.insert(entry.path().filename().u8string());
        static const std::set<std::string> allowed = {"start.eep", "recovery.json", "final.eep", ".native-movie.tmp"};
        for (const auto &name : names)
            if (!allowed.count(name)) return;
        for (const auto &name : names) {
            const fs::path file = directory / fs::u8path(name);
#ifdef _WIN32
            if (!DeleteFileW(file.c_str())) return;
#else
            if (::unlink(file.c_str()) != 0) return;
#endif
        }
        remove_folder(directory);
    } catch (const std::exception &) {
        // the error of the recovery is the one to report
    }
}

// The canonical JSON of the receipt and the movie's files are written by launcher/movie.h.
void write_bytes(const fs::path &path, const std::string &data) { movie::write_file(path, data); }

}  // namespace launcher::play
