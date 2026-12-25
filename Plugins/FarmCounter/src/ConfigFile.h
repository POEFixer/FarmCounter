#pragma once
// ConfigFile.h — the plugin's own JSON files (settings, custom prices, zone names). A file that cannot be
// read is never taken for an empty one, and what the user saved is never replaced by accident:
//   Read:  the file; when it is damaged, a copy goes to <file>.corrupt and its backup is read instead.
//   Write: checked and atomic, the replaced version stays as <file>.bak; an unchanged file is not touched.
// Who may write after a failed read is the owner's decision (StoredFile, FarmTypes.h).
#include "FarmTypes.h"
#include "../../../POEFixer/core/FileIO.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace ConfigFile {

// False: the file is there but its content could not be read (held by another program, a read error).
inline bool ReadText(const std::filesystem::path& path, std::string& text) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return false;
    text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !file.bad();
}

inline std::filesystem::path Beside(std::filesystem::path path, const char* suffix) { path += suffix; return path; }

// `valid(json)`: the document is of the kind this file holds.
template <class Valid>
StoredFile Read(const std::filesystem::path& path, nlohmann::json& out, Valid valid) {
    const auto parse = [&](const std::string& text) {
        out = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
        return !out.is_discarded() && valid(out);
    };
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return ec ? StoredFile::Locked : StoredFile::Missing;
    std::string text;
    if (!ReadText(path, text)) return StoredFile::Locked;
    if (parse(text)) return StoredFile::Loaded;
    std::filesystem::copy_file(path, Beside(path, ".corrupt"), std::filesystem::copy_options::overwrite_existing, ec);
    if (ReadText(Beside(path, ".bak"), text) && parse(text)) return StoredFile::Recovered;
    return StoredFile::Damaged;
}

inline bool Write(const std::filesystem::path& path, const nlohmann::json& document) {
    // error_handler replace: a stray invalid-UTF-8 byte must never throw here — this runs inside the
    // host's ImGui frame (a throw corrupts host UI state).
    const std::string payload = document.dump(4, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    std::string current;
    if (ReadText(path, current) && current == payload) return true;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    return FileIO::AtomicWriteBackup(path, payload);
}

} // namespace ConfigFile
