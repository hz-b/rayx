#include "rayx/detail/Io/Locate.h"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <optional>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>
#else
static_assert(false, "macOS support is not implemented yet");
#endif

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/Logging.h"

namespace rayx::detail {

namespace {

std::mutex dataDirectoryMutex;
std::vector<std::filesystem::path> addedDataDirectories;     ///< by rayx::addDataDirectory, in the order added
std::optional<std::filesystem::path> resolvedDataDirectory;  ///< fixed by the first dataDirectory()

/// an object inside librayx, whose address tells which file the library was loaded from
const char libraryAnchor = 0;

/// the running executable, empty if unknown
std::filesystem::path executablePath() {
#if defined(_WIN32)
    std::vector<wchar_t> buffer(MAX_PATH);
    while (true) {
        const DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (size == 0) return {};
        if (size < buffer.size()) return std::filesystem::path(std::wstring(buffer.data(), size));
        buffer.resize(buffer.size() * 2);
    }
#else
    std::vector<char> buffer(PATH_MAX);
    while (true) {
        const ssize_t count = readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (count == -1) return {};
        if (count < static_cast<ssize_t>(buffer.size())) return std::filesystem::path(std::string(buffer.data(), static_cast<size_t>(count)));
        buffer.resize(buffer.size() * 2);
    }
#endif
}

/// the file librayx was loaded from: the shared library, or the executable it is linked into statically. Empty if
/// unknown
std::filesystem::path libraryPath() {
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&libraryAnchor), &module))
        return {};
    std::vector<wchar_t> buffer(MAX_PATH);
    while (true) {
        const DWORD size = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (size == 0) return {};
        if (size < buffer.size()) return std::filesystem::path(std::wstring(buffer.data(), size));
        buffer.resize(buffer.size() * 2);
    }
#else
    Dl_info info{};
    if (dladdr(&libraryAnchor, &info) == 0 || info.dli_fname == nullptr) return {};
    return std::filesystem::path(info.dli_fname);
#endif
}

/// the directories searched for the data, in order, as documented on rayx::addDataDirectory
std::vector<std::filesystem::path> dataDirectoryCandidates() {
    auto candidates = addedDataDirectories;
    auto error      = std::error_code();

    if (const auto library = libraryPath(); !library.empty()) {
        const auto libraryDirectory = std::filesystem::absolute(library, error).parent_path();
        candidates.push_back(libraryDirectory / "Data");
        // the install layout: the library in <prefix>/lib (<prefix> on Windows), the data in <prefix>/<data dir>/Data
        candidates.push_back(libraryDirectory.parent_path() / RAYX_DETAIL_DATA_DIR / "Data");
    }
    if (const auto executable = executablePath(); !executable.empty()) candidates.push_back(executable.parent_path() / "Data");

    // linked statically, the library's file is the executable: drop what is listed twice, keeping the first
    auto unique = std::vector<std::filesystem::path>();
    for (const auto& candidate : candidates)
        if (std::find(unique.begin(), unique.end(), candidate) == unique.end()) unique.push_back(candidate);
    return unique;
}

bool holdsData(const std::filesystem::path& directory) {
    auto error = std::error_code();
    return std::filesystem::is_directory(directory / "nff", error);
}

}  // namespace

std::filesystem::path dataDirectory() {
    const auto lock = std::lock_guard(dataDirectoryMutex);
    if (resolvedDataDirectory) return *resolvedDataDirectory;

    const auto candidates = dataDirectoryCandidates();
    for (const auto& candidate : candidates) {
        RAYX_VERB << "looking for rayx's data in " << candidate;
        if (holdsData(candidate)) {
            resolvedDataDirectory = candidate;
            break;
        }
    }
    if (!resolvedDataDirectory) {
        auto error = InvalidInputError() << "cannot find rayx's data, a directory holding nff/ with the material tables. Searched:";
        for (const auto& candidate : candidates) error << "\n  " << candidate.string();
        throw std::move(error) << "\nEither put rayx's Data/ at one of these places (in cmake, rayx_copy_data(<target>) copies it next to "
                                  "<target>), or call rayx::addDataDirectory(<directory holding nff/>) before the first trace.";
    }

    RAYX_VERB << "reading rayx's data from " << *resolvedDataDirectory;
    return *resolvedDataDirectory;
}

}  // namespace rayx::detail

namespace rayx {

void addDataDirectory(const std::filesystem::path& directory) {
    const auto lock = std::lock_guard(detail::dataDirectoryMutex);
    if (detail::resolvedDataDirectory)
        throw InvalidInputError() << "rayx::addDataDirectory: the data is already being read from '" << detail::resolvedDataDirectory->string()
                                  << "'; add directories before the first trace";
    detail::addedDataDirectories.push_back(directory);
}

}  // namespace rayx
