#pragma once
// Minimal std::filesystem replacements: exists, is_directory, filename, join,
// create_directories. Works on POSIX (Linux/musl/OpenWrt, macOS) and Windows (MSVC/MinGW).

#include <cerrno>
#include <cstring>
#include <string>
#include <string_view>

#if defined(_WIN32)
#include <direct.h>     // _mkdir
#include <io.h>         // _access
#include <sys/types.h>
#include <sys/stat.h>   // _stat
#else
#include <sys/types.h>
#include <sys/stat.h>   // stat, mkdir
#include <unistd.h>     // access
#endif

// Nested in stdlog so it cannot clash with another fsx.hpp (e.g. Settings/fsx.hpp)
// that defines the same functions in a top-level `fsx` namespace.
namespace stdlog::fsx {

#if defined(_WIN32)
    inline constexpr char preferred_separator = '\\';
    constexpr bool is_sep(char c) noexcept { return c == '/' || c == '\\'; }
#else
    inline constexpr char preferred_separator = '/';
    constexpr bool is_sep(char c) noexcept { return c == '/'; }
#endif

    // ---------------------------------------------------------------------------
    // exists / is_directory
    // ---------------------------------------------------------------------------
    inline bool exists(const char* path) noexcept {
#if defined(_WIN32)
        return _access(path, 0) == 0;           // 0 == existence check
#else
        return ::access(path, F_OK) == 0;
#endif
    }
    inline bool exists(const std::string& path) noexcept { return exists(path.c_str()); }

    inline bool is_directory(const char* path) noexcept {
#if defined(_WIN32)
        struct _stat st;
        return _stat(path, &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
        struct stat st;
        return ::stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
    }
    inline bool is_directory(const std::string& path) noexcept { return is_directory(path.c_str()); }

    // ---------------------------------------------------------------------------
    // filename: like fs::path(p).filename(); "dir/" -> "" (same as std::filesystem)
    // Returns a pointer into the input, so nothing is allocated.
    // ---------------------------------------------------------------------------
    inline const char* filename(const char* path) noexcept {
        const char* sep = std::strrchr(path, '/');
#if defined(_WIN32)
        const char* bsep = std::strrchr(path, '\\');
        if (!sep || (bsep && bsep > sep)) sep = bsep;
        if (!sep && path[0] && path[1] == ':') sep = path + 1;   // "C:file.txt"
#endif
        return sep ? sep + 1 : path;
    }

    // ---------------------------------------------------------------------------
    // Root handling: "/" on POSIX; "C:\", "C:", "\\server\share\" or "\" on Windows
    // ---------------------------------------------------------------------------
    inline size_t root_length(std::string_view p) noexcept {
#if defined(_WIN32)
        if (p.size() >= 2 && p[1] == ':')
            return (p.size() >= 3 && is_sep(p[2])) ? 3 : 2;
        if (p.size() >= 2 && is_sep(p[0]) && is_sep(p[1])) {        // UNC path
            size_t i = p.find_first_of("\\/", 2);                   // end of server
            if (i == std::string_view::npos) return p.size();
            i = p.find_first_of("\\/", i + 1);                      // end of share
            return i == std::string_view::npos ? p.size() : i + 1;
        }
#endif
        return (!p.empty() && is_sep(p[0])) ? 1 : 0;
    }

    inline bool is_absolute(std::string_view p) noexcept { return root_length(p) > 0; }

    // ---------------------------------------------------------------------------
    // join: like fs::path(a) / b / c ...
    // Simplified: an absolute right-hand side replaces the left (like std::filesystem);
    // an empty right-hand side returns the left unchanged.
    // ---------------------------------------------------------------------------
    inline std::string join(std::string_view a, std::string_view b) {
        if (a.empty() || is_absolute(b)) return std::string(b);
        if (b.empty()) return std::string(a);

        std::string out;
        out.reserve(a.size() + 1 + b.size());
        out.append(a);
        if (!is_sep(out.back())) out.push_back(preferred_separator);
        out.append(b);
        return out;
    }

    template <typename... Rest>
    std::string join(std::string_view a, std::string_view b, std::string_view c, Rest&&... rest) {
        return join(join(a, b), c, std::forward<Rest>(rest)...);
    }

    // ---------------------------------------------------------------------------
    // create_directories: like fs::create_directories, but returns false and sets errno
    // instead of throwing. Returns true if the directory exists afterwards.
    // ---------------------------------------------------------------------------
    namespace detail 
    {
        inline int make_dir(const char* p) noexcept 
        {
#if defined(_WIN32)
            return _mkdir(p);
#else
            return ::mkdir(p, 0755);            // final mode is further reduced by umask
#endif
        }

        inline bool make_one(const char* dir) noexcept {
            if (make_dir(dir) == 0) return true;
            if (errno != EEXIST) return false;
            if (is_directory(dir)) return true; // already there (or created by another process)
            errno = ENOTDIR;                    // exists, but is a file
            return false;
        }
    } // namespace detail

    inline bool create_directories(std::string_view path) {
        if (path.empty()) { errno = ENOENT; return false; }

        std::string p(path);
        const size_t root = root_length(p);

        // Drop trailing separators; Windows _stat/_mkdir reject "dir\".
        while (p.size() > root && is_sep(p.back())) p.pop_back();
        if (p.size() <= root) return true;  // only a root such as "/" or "C:\"

        if (is_directory(p.c_str())) return true;   // common case: nothing to do

        // Create each parent: temporarily cut the string at every separator.
        for (size_t i = root; i < p.size(); ++i) {
            if (!is_sep(p[i]) || is_sep(p[i - 1])) continue;   // skip "a//b"
            const char saved = p[i];
            p[i] = '\0';
            const bool ok = detail::make_one(p.c_str());
            p[i] = saved;
            if (!ok) return false;
        }
        return detail::make_one(p.c_str());
    }

} // namespace stdlog::fsx