#include "log.h"
#include "util.h"

#include <cstring>

namespace epz {

Logger &Logger::get()
{
    static Logger instance;
    return instance;
}

void Logger::init(bool color, const std::string &file)
{
    std::lock_guard<std::mutex> lock(mutex_);
    color_ = color;
    initialized_ = true;
    if (file_ && file_ != stdout && file_ != stderr) {
        std::fclose(file_);
        file_ = nullptr;
    }
    if (!file.empty() && file != "/dev/null") {
        file_ = std::fopen(file.c_str(), "a");
        if (!file_) {
            std::fprintf(stderr, "epzminer: impossible d'ouvrir le journal '%s': %s\n", file.c_str(), std::strerror(errno));
        }
    }
}

static const char *level_color(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug: return "\033[2m";
    case LogLevel::Info:  return "\033[36m";
    case LogLevel::Warn:  return "\033[33m";
    case LogLevel::Error: return "\033[31m";
    }
    return "";
}

void Logger::write_locked(const std::string &line)
{
    std::fputs(line.c_str(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
    if (file_) {
        std::fputs(line.c_str(), file_);
        std::fputc('\n', file_);
        std::fflush(file_);
    }
}

void Logger::raw_line(const std::string &line)
{
    std::lock_guard<std::mutex> lock(mutex_);
    write_locked(line);
}

void Logger::log(LogLevel level, const char *tag, const char *fmt, ...)
{
    if (level == LogLevel::Debug && !debug_) return;

    char message[4096];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);

    std::string line;
    line.reserve(128);
    line += "[";
    line += local_time_ms();
    line += "]  ";
    if (color_ && level != LogLevel::Info) {
        line += level_color(level);
        line += tag;
        line += "\033[0m";
    } else {
        line += tag;
    }
    const size_t tag_len = std::strlen(tag);
    const size_t pad = tag_len < 8 ? 8 - tag_len : 1;
    line.append(pad, ' ');
    line += " ";
    line += message;

    std::lock_guard<std::mutex> lock(mutex_);
    write_locked(line);
}

void Logger::turn(bool epic_randomx, const std::string &detail)
{
    const std::string ts = local_time_ms();
    std::string line = "[";
    line += ts;
    line += "]  cpu      [CPU] [";
    line += ts;
    line += "] ";
    line += epic_randomx ? "Epic RandomX turn" : "Zecnero turn";
    if (!detail.empty()) {
        line += " ";
        line += detail;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    write_locked(line);
}

void Logger::shutdown()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_ && file_ != stdout && file_ != stderr) {
        std::fclose(file_);
    }
    file_ = nullptr;
}

} // namespace epz
