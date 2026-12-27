#pragma once

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace epz {

enum class LogLevel { Debug, Info, Warn, Error };

class Logger {
public:
    static Logger &get();

    void init(bool color, const std::string &file);
    void set_debug(bool on) { debug_ = on; }
    bool debug_enabled() const { return debug_; }
    void log(LogLevel level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
    void raw_line(const std::string &line);
    void turn(bool epic_randomx, const std::string &detail);
    void shutdown();

private:
    std::mutex mutex_;
    bool color_ = false;
    bool debug_ = false;
    bool initialized_ = false;
    FILE *file_ = nullptr;

    void write_locked(const std::string &line);
};

} // namespace epz

#define LOG_D(tag, ...) ::epz::Logger::get().log(::epz::LogLevel::Debug, tag, __VA_ARGS__)
#define LOG_I(tag, ...) ::epz::Logger::get().log(::epz::LogLevel::Info,  tag, __VA_ARGS__)
#define LOG_W(tag, ...) ::epz::Logger::get().log(::epz::LogLevel::Warn,  tag, __VA_ARGS__)
#define LOG_E(tag, ...) ::epz::Logger::get().log(::epz::LogLevel::Error, tag, __VA_ARGS__)
