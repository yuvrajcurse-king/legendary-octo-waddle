#include "core/logger.h"
#include "core/util.h"
#include <chrono>
#include <ctime>
#include <fstream>
#include <system_error>

namespace quadrest {

Logger& Logger::instance() {
    static Logger l;
    return l;
}

bool Logger::init(const std::filesystem::path& dir, LogLevel minLevel) {
    std::lock_guard<std::mutex> lk(mu_);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    dir_ = dir;
    file_ = dir / L"quadrest.log";
    min_ = minLevel;
    ok_ = !ec;
    return ok_;
}

void Logger::rotateIfNeeded() {
    std::error_code ec;
    auto sz = std::filesystem::file_size(file_, ec);
    if (!ec && sz > 2u * 1024u * 1024u) {
        auto old = dir_ / L"quadrest.old.log";
        std::filesystem::remove(old, ec);
        std::filesystem::rename(file_, old, ec);
    }
}

void Logger::log(LogLevel lv, const std::wstring& msg) {
    if (lv < min_) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (ok_) {
        rotateIfNeeded();
        std::ofstream f(file_, std::ios::app | std::ios::binary);
        if (f) {
            using namespace std::chrono;
            const auto now = system_clock::now();
            const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
            const std::time_t tt = system_clock::to_time_t(now);
            std::tm tm{};
#if defined(_WIN32)
            localtime_s(&tm, &tt);
#else
            localtime_r(&tt, &tm);
#endif
            const char* tag = lv == LogLevel::Debug ? "DEBUG" : lv == LogLevel::Info ? "INFO " : lv == LogLevel::Warn ? "WARN " : "ERROR";
            char head[64];
            snprintf(head, sizeof head, "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] ",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec, (int)ms.count(), tag);
            f << head << toUtf8(msg) << "\n";
        }
    }
}

} // namespace quadrest
