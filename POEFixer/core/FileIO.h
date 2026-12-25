#pragma once
#include <fstream>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#ifdef _WIN32
#include <Windows.h>
#else
#include <cstdio>
#include <unistd.h>
#include "PlatformCompat.h"
#endif

namespace FileIO {
    // A path from narrow text. The program keeps its paths in UTF-8, and on Windows std::filesystem::path(std::string) reads the
    // bytes in the ANSI code page: that names another file, or throws for bytes the page refuses (Japanese, Korean,
    // Traditional Chinese). Text that is no UTF-8 is taken for ANSI (what path::string() gives). Empty when it is neither.
    inline std::filesystem::path PathOf(std::string_view text) {
#ifdef _WIN32
        const int bytes = static_cast<int>(text.size());
        for (const UINT codePage : { UINT{ CP_UTF8 }, UINT{ CP_ACP } }) {
            const DWORD flags = codePage == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
            const int units = MultiByteToWideChar(codePage, flags, text.data(), bytes, nullptr, 0);
            if (units <= 0) continue;
            std::wstring wide(static_cast<size_t>(units), L'\0');
            MultiByteToWideChar(codePage, flags, text.data(), bytes, wide.data(), units);
            return std::filesystem::path(std::move(wide));
        }
        return {};
#else
        // POSIX paths are byte strings, UTF-8 already.
        return std::filesystem::path(text);
#endif
    }

    // Opens a file by a UTF-8 path or by a path object. A caller that has a path object hands it over as it is: path::string()
    // loses what the ANSI code page cannot spell.
    inline std::ifstream OpenRead(const std::string& path,
                                  std::ios_base::openmode mode = std::ios_base::in) {
        return std::ifstream(PathOf(path), mode);
    }

    inline std::ofstream OpenWrite(const std::string& path,
                                   std::ios_base::openmode mode = std::ios_base::out) {
        return std::ofstream(PathOf(path), mode);
    }

    // Only a path object itself: a plain overload would make a string literal ambiguous.
    template <class Path, std::enable_if_t<std::is_same_v<Path, std::filesystem::path>, int> = 0>
    std::ifstream OpenRead(const Path& path, std::ios_base::openmode mode = std::ios_base::in) {
        return std::ifstream(path, mode);
    }

    template <class Path, std::enable_if_t<std::is_same_v<Path, std::filesystem::path>, int> = 0>
    std::ofstream OpenWrite(const Path& path, std::ios_base::openmode mode = std::ios_base::out) {
        return std::ofstream(path, mode);
    }

#ifndef _WIN32
    // C-style fopen, for the Linux node's own files alone.
    inline FILE* FOpen(const std::string& path, const char* mode) {
        return std::fopen(path.c_str(), mode);
    }
#endif

    namespace Detail {
        // `content` in a temporary file beside `dst`; false, and no such file, when it could not be written. Flushed to the disk,
        // best effort: after a power loss a renamed file can otherwise have the right size without its data.
        inline bool WriteTemporary(const std::filesystem::path& dst, std::string_view content,
                                   std::filesystem::path& tmp) {
            tmp = dst;
            tmp += ".tmp";
            {
                std::ofstream out(tmp, std::ios_base::out | std::ios_base::binary | std::ios_base::trunc);
                if (!out.is_open()) return false;
                out.write(content.data(), static_cast<std::streamsize>(content.size()));
                out.flush();
                if (!out) {
                    out.close();
                    std::error_code ignore;
                    std::filesystem::remove(tmp, ignore);
                    return false;
                }
            }
#ifdef _WIN32
            const HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                FlushFileBuffers(h);
                CloseHandle(h);
            }
#else
            if (FILE* f = std::fopen(tmp.c_str(), "rb")) {
                ::fsync(::fileno(f));
                std::fclose(f);
            }
#endif
            return true;
        }

        // One atomic rename (MoveFileExW with replace, or POSIX rename): `dst` is the old version or the new one, never missing.
        inline bool Swap(const std::filesystem::path& tmp, const std::filesystem::path& dst) {
            std::error_code ec;
            std::filesystem::rename(tmp, dst, ec);
            return !ec;
        }

        inline bool Discard(const std::filesystem::path& tmp) {
            std::error_code ignore;
            std::filesystem::remove(tmp, ignore);
            return false;
        }
    }

    // Atomic: a temporary file beside the target, flushed, then renamed over it. False on failure, with the old file as it was.
    // The caller makes the folder.
    inline bool AtomicWrite(const std::filesystem::path& dst, std::string_view content) {
        std::filesystem::path tmp;
        if (!Detail::WriteTemporary(dst, content, tmp)) return false;
        return Detail::Swap(tmp, dst) || Detail::Discard(tmp);
    }

    // AtomicWrite that also keeps the replaced file as <dst>.bak (none for a first write), from which the next load recovers a
    // damaged configuration.
    //
    // The outgoing version is copied aside, never renamed there: ReplaceFileW with a backup name is two renames, and a process
    // that ended between them (a watchdog, a power cut) left no main file, which the next start took for a first run and
    // answered with defaults (measured: 32 of 600 kills; none this way).
    inline bool AtomicWriteBackup(const std::filesystem::path& dst, std::string_view content) {
        std::filesystem::path tmp;
        if (!Detail::WriteTemporary(dst, content, tmp)) return false;
        std::filesystem::path bak = dst;
        bak += ".bak";
        std::error_code ec;
        const bool replaces = std::filesystem::exists(dst, ec);
        // Best effort: without this round's .bak the save still counts.
#ifdef _WIN32
        if (replaces) CopyFileW(dst.c_str(), bak.c_str(), FALSE);
        if (Detail::Swap(tmp, dst)) return true;
        // Older Windows 10 refuses that rename while a program has `dst` open, even one that shares deletion.
        // ReplaceFileW takes such a file; stopped halfway, it has moved `dst` to the .bak, which goes back.
        if (replaces) {
            if (ReplaceFileW(dst.c_str(), tmp.c_str(), bak.c_str(), REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
                return true;
            if (!std::filesystem::exists(dst, ec)) MoveFileExW(bak.c_str(), dst.c_str(), 0);
        }
        return Detail::Discard(tmp);
#else
        if (replaces)
            std::filesystem::copy_file(dst, bak, std::filesystem::copy_options::overwrite_existing, ec);
        return Detail::Swap(tmp, dst) || Detail::Discard(tmp);
#endif
    }
}
