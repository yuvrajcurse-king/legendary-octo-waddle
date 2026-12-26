#pragma once
// QUADREST - thread-safe file logger with size-based rotation.
#include <filesystem>
#include <mutex>
#include <string>

namespace quadrest {

enum class LogLevel { Debug = 0, Info = 1, Warn = 2, Error = 3 };

class Logger {
public:
    static Logger& instance();
    bool init(const std::filesystem::path& dir, LogLevel minLevel);
    void setMinLevel(LogLevel lv) { min_ = lv; }
    void log(LogLevel lv, const std::wstring& msg);
    const std::filesystem::path& directory() const { return dir_; }
    const std::filesystem::path& file() const { return file_; }

private:
    Logger() = default;
    ~Logger() = default;
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;
    void rotateIfNeeded();

    std::mutex mu_;
    std::filesystem::path dir_, file_;
    LogLevel min_ = LogLevel::Info;
    bool ok_ = false;
};

inline void logDebug(const std::wstring& m) { Logger::instance().log(LogLevel::Debug, m); }
inline void logInfo(const std::wstring& m)  { Logger::instance().log(LogLevel::Info, m); }
inline void logWarn(const std::wstring& m)  { Logger::instance().log(LogLevel::Warn, m); }
inline void logError(const std::wstring& m) { Logger::instance().log(LogLevel::Error, m); }

} // namespace quadrest
