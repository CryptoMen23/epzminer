#include "platform.h"

#ifndef _WIN32

#include "log.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace epz {

bool net_init(std::string *)
{
    return true;
}

void net_cleanup()
{
}

int net_last_error()
{
    return errno;
}

std::string net_error_string(int err)
{
    return std::strerror(err);
}

bool net_error_is_transient(int err)
{
    return err == EAGAIN || err == EWOULDBLOCK || err == EINTR;
}

bool net_error_is_in_progress(int err)
{
    return err == EINPROGRESS;
}

bool net_error_is_timeout(int err)
{
    return err == ETIMEDOUT;
}

void net_close(socket_t fd)
{
    if (fd >= 0) ::close(fd);
}

bool net_set_blocking(socket_t fd, bool blocking)
{
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    const int nf = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
    return ::fcntl(fd, F_SETFL, nf) == 0;
}

bool net_set_timeout(socket_t fd, bool receive, int ms)
{
    timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return ::setsockopt(fd, SOL_SOCKET, receive ? SO_RCVTIMEO : SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
}

int net_get_error(socket_t fd)
{
    int so_error = 0;
    socklen_t len = sizeof(so_error);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_error, &len) != 0) return errno;
    return so_error;
}

int net_poll(PollFd *fds, size_t n, int timeout_ms)
{
    std::vector<pollfd> pf(n);
    for (size_t i = 0; i < n; ++i) {
        pf[i].fd = fds[i].fd;
        pf[i].events = 0;
        if (fds[i].events & kPollIn) pf[i].events |= POLLIN;
        if (fds[i].events & kPollOut) pf[i].events |= POLLOUT;
        pf[i].revents = 0;
    }
    const int rc = ::poll(pf.data(), static_cast<nfds_t>(n), timeout_ms);
    for (size_t i = 0; i < n; ++i) {
        short r = 0;
        if (pf[i].revents & POLLIN) r |= kPollIn;
        if (pf[i].revents & POLLOUT) r |= kPollOut;
        if (pf[i].revents & (POLLERR | POLLHUP | POLLNVAL)) r |= kPollErr;
        fds[i].revents = r;
    }
    return rc;
}

bool wake_init(socket_t fds[2])
{
    int p[2] = {-1, -1};
    if (::pipe2(p, O_NONBLOCK | O_CLOEXEC) != 0) {
        fds[0] = fds[1] = -1;
        return false;
    }
    fds[0] = p[0];
    fds[1] = p[1];
    return true;
}

void wake_signal(socket_t fd)
{
    if (fd >= 0) {
        const char b = 1;
        const ssize_t r = ::write(fd, &b, 1);
        (void)r;
    }
}

void wake_drain(socket_t fd)
{
    if (fd < 0) return;
    char buf[64];
    while (::read(fd, buf, sizeof(buf)) > 0) {}
}

void wake_close(socket_t fd)
{
    if (fd >= 0) ::close(fd);
}

void *lib_open(const std::string &name, std::string *error)
{
    dlerror();
    void *h = ::dlopen(name.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!h && error) {
        const char *e = ::dlerror();
        *error = e ? e : "erreur inconnue";
    }
    return h;
}

void *lib_sym(void *handle, const char *name)
{
    return handle ? ::dlsym(handle, name) : nullptr;
}

void lib_close(void *handle)
{
    if (handle) ::dlclose(handle);
}

int cpu_count()
{
    const long n = ::sysconf(_SC_NPROCESSORS_ONLN);
    if (n > 0) return static_cast<int>(n);
    const unsigned hc = std::thread::hardware_concurrency();
    return hc > 0 ? static_cast<int>(hc) : 1;
}

std::vector<int> allowed_cpus()
{
    std::vector<int> cpus;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (::sched_getaffinity(0, sizeof(set), &set) == 0) {
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            if (CPU_ISSET(cpu, &set)) cpus.push_back(cpu);
        }
    }
    if (cpus.empty()) {
        const int n = cpu_count();
        for (int cpu = 0; cpu < n; ++cpu) cpus.push_back(cpu);
    }
    return cpus;
}

void pin_current_thread(int cpu)
{
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    ::pthread_setaffinity_np(::pthread_self(), sizeof(set), &set);
}

std::string exe_path()
{
    char buf[4096] = {};
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return std::string();
    return std::string(buf, static_cast<size_t>(n));
}

std::string exe_dir()
{
    const std::string path = exe_path();
    if (path.empty()) return ".";
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

bool stdout_is_tty()
{
    return ::isatty(STDOUT_FILENO) != 0;
}

bool enable_vt_colors()
{
    return true;
}

unsigned long current_pid()
{
    return static_cast<unsigned long>(::getpid());
}

std::string cpu_brand()
{
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 10, "model name") == 0) {
            const size_t pos = line.find(':');
            if (pos != std::string::npos) {
                std::string v = line.substr(pos + 1);
                size_t a = 0, b = v.size();
                while (a < b && (v[a] == ' ' || v[a] == '\t' || v[a] == '\r')) ++a;
                while (b > a && (v[b - 1] == ' ' || v[b - 1] == '\t' || v[b - 1] == '\r')) --b;
                return v.substr(a, b - a);
            }
        }
    }
    return "CPU inconnu";
}

bool cpu_has_aes()
{
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 5, "flags") == 0) {
            return (" " + line + " ").find(" aes ") != std::string::npos;
        }
    }
    return false;
}

bool install_stop_handlers(void (*handler)(int))
{
    struct sigaction sa{};
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr); // certains lanceurs (screen/mmpOS) arretent le mineur par SIGHUP
    std::signal(SIGPIPE, SIG_IGN);
    return true;
}

} // namespace epz

#endif
