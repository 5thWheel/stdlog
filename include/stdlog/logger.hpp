#pragma once

#include <chrono>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <version>
#include <type_traits>

#include "fsx.hpp"

#define STDLOG_VERSION_MAJOR 1
#define STDLOG_VERSION_MINOR 3
#define STDLOG_VERSION_PATCH 0

#if defined (__cpp_lib_print)
#include <print>
#include <format>
#define PRINT			std::print
#define PRINT_LINE      std::println
#define MAKE_STRING     std::format
#define APPEND_STRING   std::format_to
#define FORMAT_STRING   std::format_string
#else
#include <fmt/format.h>
#define PRINT			fmt::print
#define PRINT_LINE      fmt::println
#define MAKE_STRING     fmt::format
#define APPEND_STRING   fmt::format_to
#define FORMAT_STRING   fmt::format_string
#endif

//namespace fs = std::filesystem;

//#define STDLOG_USE_SHORT_DATETIME

#if defined(__GNUC__)
#define STDLOG_NOINLINE __attribute__((noinline))
#else
#define STDLOG_NOINLINE
#endif


#ifndef STDLOG_BEGIN_NAMESPACE
#define STDLOG_BEGIN_NAMESPACE \
namespace stdlog { \
inline namespace v1 { \

#endif

#ifndef STDLOG_END_NAMESPACE
#define STDLOG_END_NAMESPACE \
    } \
}
#endif


STDLOG_BEGIN_NAMESPACE

/// Formatted date/time held in a fixed buffer: no heap allocation.
struct TimeString {
	char str[32]{};
	std::size_t len = 0;

	std::string_view view() const noexcept { return { str, len }; }
	const char* c_str() const noexcept { return str; }
	operator std::string_view() const noexcept { return view(); }
};

/// strftime-based replacement for fmt's chrono formatting, e.g. "{:%F %T}".
/// Formats `t` in UTC, as fmt does for std::chrono::system_clock time points,
/// so the output matches fmt::format("{:%F %T}", sys_seconds{...}).
/// `format` takes strftime conversions; the default gives "YYYY-mm-dd HH:MM:SS".
/// Returns an empty string if `t` cannot be converted or the result does not fit.
inline TimeString format_time(std::time_t t, const char* format = "%F %T") noexcept {
	TimeString out;
	std::tm tm_utc{};
#if defined(_WIN32)
	if (gmtime_s(&tm_utc, &t) != 0)
		return out;
#else
	if (gmtime_r(&t, &tm_utc) == nullptr)
		return out;
#endif
	out.len = std::strftime(out.str, sizeof(out.str), format, &tm_utc);
	return out;
}

/// Same as format_time(time_t), for a std::chrono::system_clock time point.
template <class Duration>
inline TimeString format_time(std::chrono::time_point<std::chrono::system_clock, Duration> tp,
	const char* format = "%F %T") noexcept {
	return format_time(std::chrono::system_clock::to_time_t(
		std::chrono::time_point_cast<std::chrono::system_clock::duration>(tp)), format);
}

enum class LogLevel {
	NONE,
	TRACE,
	DEBUG,
	INFO,
	WARNING,
	ERROR,
	CRITICAL,
	ALL
};

class Logger final {
public:
	struct Config {
		Config() {}

		std::string log_directory{ "./logs" };
		std::string filename_prefix{ "app"};
		std::string filename_extension{ ".log" };
		size_t max_file_size{ 5 * 1024 * 1024 }; // 5 MB
		std::chrono::hours roll_time_interval{ 24 }; // 24 hours
		LogLevel min_level{ LogLevel::INFO };

        friend class Logger;

      private:
        std::string get_filename_with_timestamp() const {
			const TimeString stamp = format_time(std::time(nullptr),
#ifdef STDLOG_USE_SHORT_DATETIME
				"%y%m%d_%H%M"
#else
				"%Y%m%d_%H%M%S"
#endif
			);

			return MAKE_STRING("{}/{}_{}{}",
				log_directory, filename_prefix, stamp.view(), filename_extension);
		}
	};

private:
	Config config;
	FILE* file = NULL;
	std::mutex write_mutex{};
	std::chrono::system_clock::time_point next_roll_time{};
	std::string current_filename{};
	size_t current_file_size = 0;

	static constexpr std::string_view level_string(stdlog::LogLevel level) {
		switch (level) {
		case stdlog::LogLevel::NONE: return "NONE";
		case stdlog::LogLevel::TRACE: return "TRACE";
		case stdlog::LogLevel::DEBUG: return "DEBUG";
		case stdlog::LogLevel::INFO: return "INFO";
		case stdlog::LogLevel::WARNING: return "WARNING";
		case stdlog::LogLevel::ERROR: return "ERROR";
		case stdlog::LogLevel::CRITICAL: return "CRITICAL";
		case stdlog::LogLevel::ALL: return "ALL";
		default: return "";
		}
	}

	static constexpr std::string_view level_color(stdlog::LogLevel level) {
		switch (level) {
		case stdlog::LogLevel::INFO: return "\033[32m";
		case stdlog::LogLevel::WARNING: return "\033[33m";
		case stdlog::LogLevel::ERROR: return "\033[31m";
		case stdlog::LogLevel::CRITICAL: return "\033[91m";
		default: return "";
		}
	}

    void close_file() {
        if (file) {
            fclose(file);
        }

        file = NULL;
    }

    void open_new_file() {
        close_file();

		if (!::stdlog::fsx::create_directories(config.log_directory)) {
			PRINT_LINE(stderr, "Cannot create log directory '{}': {}",
				config.log_directory, std::strerror(errno));
		}

        current_filename = config.get_filename_with_timestamp();
        file = std::fopen(current_filename.c_str(), "w");

        if (file == NULL) {
			PRINT_LINE(stderr, "Failed to open log file: {}", current_filename);
        }

		current_file_size = 0;
		next_roll_time = std::chrono::system_clock::now() + config.roll_time_interval;
	}

    bool should_roll_by_size() const {
        return current_file_size >= config.max_file_size;
    }

    bool should_roll_by_time() const {
		return std::chrono::system_clock::now() >= next_roll_time;
    }

    void check_and_roll() {
		if (!file || should_roll_by_size() || should_roll_by_time()) {
            open_new_file();
        }
	}

	// Strip the directory part from __FILE__ (no std::filesystem needed).
	// constexpr, so the compiler can fold it when given a string literal.
	static constexpr const char* base_name(const char* path) noexcept {
		const char* name = path;
		for (const char* p = path; *p; ++p)
			if (*p == '/' || *p == '\\') name = p + 1;
		return name;
	}

	void write_to_file(std::string_view message) {
		check_and_roll();

		if (!file) return;
		//PRINT_LINE(file, "{}", message);

		std::fwrite(message.data(), 1, message.size(), file);
		std::fputc('\n', file);

		current_file_size += message.length() + 1; // +1 for newline
    }

public:
	explicit Logger(const Config& cfg = Config()) : config(cfg) {
		open_new_file();
	}

	~Logger() {
		if (file) {
			fclose(file);
		}
	}

	// Delete copy operations
	Logger(const Logger&) = delete;
	Logger& operator=(const Logger&) = delete;

	// Allow move operations
	Logger(Logger&&) noexcept = default;
	Logger& operator=(Logger&&) noexcept = default;

	STDLOG_NOINLINE
	void vlog(LogLevel level, 
		const char* source_file, const char* source_function, const size_t source_line_no, 
		fmt::string_view format_str, fmt::format_args args) {
		if (!is_logged(level)) return;

		const TimeString stamp = format_time(std::time(nullptr));  // "YYYY-mm-dd HH:MM:SS" (UTC)

		// Build "<timestamp> [file:func:line] [LEVEL] <message>" in one buffer.
		// memory_buffer keeps 500 bytes on the stack; it only allocates for longer lines.
		fmt::memory_buffer buf;
		fmt::format_to(fmt::appender(buf), "{} [{}:{}:{}] [{}] ",
			stamp.view(), base_name(source_file), source_function, source_line_no,
			level_string(level));
		fmt::vformat_to(fmt::appender(buf), format_str, args);

		const std::string_view message(buf.data(), buf.size());

		// Formatting happens outside the lock; only the output is serialized.
		std::lock_guard<std::mutex> lock(write_mutex);

#ifdef _DEBUG
		const bool print_to_console = true;
#else
		const bool print_to_console = config.min_level < LogLevel::INFO;
#endif
		if (print_to_console) {
			const std::string_view color = level_color(level);
			std::fwrite(color.data(), 1, color.size(), stdout);
			std::fwrite(message.data(), 1, message.size(), stdout);
			std::fputs("\033[0m\n", stdout);
		}

		// Write to file
		write_to_file(message);
	}

	// Thin wrapper: the format string is still checked at compile time, and each
	// instantiation only builds a small argument array and makes one call.
	template<typename... Args>
	void log(LogLevel level, const char* source_file, const char* source_function, const size_t source_line_no, FORMAT_STRING<Args...> format_str, Args&&... args) {
		if (!is_logged(level)) return;

		vlog(level, source_file, source_function, source_line_no, format_str.get(), fmt::make_format_args(args...));
	}

	bool is_logged(LogLevel level) const {
		return !(level < config.min_level);
	}

	void set_min_level(LogLevel level) {
		std::lock_guard<std::mutex> lock(write_mutex);
		config.min_level = level;
	}

	const std::string get_current_log_file() const {
		//std::lock_guard<std::mutex> lock(write_mutex);
		return current_filename;
	}

	void set_max_file_size(size_t size) {
		std::lock_guard<std::mutex> lock(write_mutex);
		config.max_file_size = size;
	}

	void set_roll_time_interval(std::chrono::hours interval) {
		std::lock_guard<std::mutex> lock(write_mutex);
		config.roll_time_interval = interval;
	}
};

//template <std::derived_from<std::exception> Exception, typename... Args>
//Exception except(FORMAT_STRING<Args...> fmt, Args&&... args) {
//	return Exception(MAKE_STRING(fmt, std::forward<Args>(args)...));
//}

extern std::unique_ptr<stdlog::Logger> the_logger;

inline bool is_logged(stdlog::LogLevel level) {
	return (stdlog::the_logger) && (stdlog::the_logger->is_logged(level));
}

STDLOG_END_NAMESPACE

// GCC 12+ and Clang provide __FILE_NAME__ (the base name, known at compile time).
#ifdef __FILE_NAME__
#define STDLOG_FILE __FILE_NAME__
#else
#define STDLOG_FILE __FILE__
#endif

#define STDLOG_RECORD(LEVEL, fmt, ...)	stdlog::the_logger->log(LEVEL, STDLOG_FILE, __func__, __LINE__, fmt __VA_OPT__(,) __VA_ARGS__)

#define log_trace(fmt,...)      STDLOG_RECORD(stdlog::LogLevel::TRACE, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_debug(fmt,...)      STDLOG_RECORD(stdlog::LogLevel::DEBUG, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_info(fmt,...)       STDLOG_RECORD(stdlog::LogLevel::INFO, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_warn(fmt,...)       STDLOG_RECORD(stdlog::LogLevel::WARNING, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_warning(fmt,...)    STDLOG_RECORD(stdlog::LogLevel::WARNING, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_error(fmt,...)      STDLOG_RECORD(stdlog::LogLevel::ERROR, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_fatal(fmt,...)      STDLOG_RECORD(stdlog::LogLevel::CRITICAL, fmt __VA_OPT__(,) __VA_ARGS__)
#define log_critical(fmt,...)   STDLOG_RECORD(stdlog::LogLevel::CRITICAL, fmt __VA_OPT__(,) __VA_ARGS__)
