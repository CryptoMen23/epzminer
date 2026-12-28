#include "platform.h"

#ifdef _WIN32

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cpuid.h>
#include <fcntl.h>
#include <io.h>
#include <mutex>

namespace epz {

namespace {

std::string win_error_string(DWORD code)
{
    char buf[512] = {};
    const DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), buf,
                                   sizeof(buf) - 1, nullptr);
    if (n == 0) return "code " + std::to_string(code);
    std::string s(buf, static_cast<size_t>(n));
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s + " (code " + std::to_string(code) + ")";
}

DWORD_PTR process_affinity_mask()
{
    DWORD_PTR proc = 0, sys = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) return 0;
    proc &= sys;
    return proc;
}

void (*g_stop_handler)(int) = nullptr;

BOOL WINAPI console_ctrl_handler(DWORD type)
{
    if (!g_stop_handler) return FALSE;
    switch (type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
        g_stop_handler(SIGINT);
        return TRUE;
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        g_stop_handler(SIGTERM);
        return TRUE;
    default:
        return FALSE;
    }
}

} // namespace

bool net_init(std::string *error)
{
    static std::once_flag once;
    static int rc = 0;
    std::call_once(once, [] {
        WSADATA wsa{};
        rc = WSAStartup(MAKEWORD(2, 2), &wsa);
    });
    if (rc != 0) {
        if (error) *error = "WSAStartup impossible : " + win_error_string(static_cast<DWORD>(rc));
        return false;
    }
    return true;
}

void net_cleanup()
{
}

int net_last_error()
{
    return WSAGetLastError();
}

std::string net_error_string(int err)
{
    return win_error_string(static_cast<DWORD>(err));
}

bool net_error_is_transient(int err)
{
    return err == WSAEWOULDBLOCK || err == WSAEINTR || err == WSAETIMEDOUT;
}

bool net_error_is_in_progress(int err)
{
    return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
}

bool net_error_is_timeout(int err)
{
    return err == WSAETIMEDOUT;
}

void net_close(socket_t fd)
{
    if (fd != kInvalidSocket) ::closesocket(fd);
}

bool net_set_blocking(socket_t fd, bool blocking)
{
    u_long mode = blocking ? 0u : 1u;
    return ::ioctlsocket(fd, FIONBIO, &mode) == 0;
}

bool net_set_timeout(socket_t fd, bool receive, int ms)
{
    const DWORD v = static_cast<DWORD>(std::max(0, ms));
    return ::setsockopt(fd, SOL_SOCKET, receive ? SO_RCVTIMEO : SO_SNDTIMEO,
                        reinterpret_cast<const char *>(&v), sizeof(v)) == 0;
}

int net_get_error(socket_t fd)
{
    int so_error = 0;
    int len = sizeof(so_error);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&so_error), &len) != 0) {
        return WSAGetLastError();
    }
    return so_error;
}

int net_poll(PollFd *fds, size_t n, int timeout_ms)
{
    if (n == 0) return 0;
    std::vector<WSAPOLLFD> pf(n);
    for (size_t i = 0; i < n; ++i) {
        pf[i].fd = fds[i].fd;
        pf[i].events = 0;
        if (fds[i].events & kPollIn) pf[i].events |= POLLRDNORM;
        if (fds[i].events & kPollOut) pf[i].events |= POLLWRNORM;
        pf[i].revents = 0;
    }
    const int rc = ::WSAPoll(pf.data(), static_cast<ULONG>(n), timeout_ms);
    for (size_t i = 0; i < n; ++i) {
        short r = 0;
        const short ev = pf[i].revents;
        if (ev & (POLLRDNORM | POLLRDBAND | POLLIN)) r |= kPollIn;
        if (ev & (POLLWRNORM | POLLWRBAND | POLLOUT)) r |= kPollOut;
        if (ev & (POLLERR | POLLHUP | POLLNVAL)) r |= kPollErr;
        fds[i].revents = r;
    }
    return rc;
}

bool wake_init(socket_t fds[2])
{
    fds[0] = fds[1] = kInvalidSocket;
    socket_t a = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    socket_t b = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (a == kInvalidSocket || b == kInvalidSocket) {
        net_close(a);
        net_close(b);
        return false;
    }
    sockaddr_in aa{};
    aa.sin_family = AF_INET;
    aa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    aa.sin_port = 0;
    sockaddr_in bb = aa;
    int alen = sizeof(aa), blen = sizeof(bb);
    if (::bind(a, reinterpret_cast<sockaddr *>(&aa), sizeof(aa)) != 0 ||
        ::bind(b, reinterpret_cast<sockaddr *>(&bb), sizeof(bb)) != 0 ||
        ::getsockname(a, reinterpret_cast<sockaddr *>(&aa), &alen) != 0 ||
        ::getsockname(b, reinterpret_cast<sockaddr *>(&bb), &blen) != 0 ||
        ::connect(a, reinterpret_cast<sockaddr *>(&bb), sizeof(bb)) != 0 ||
        ::connect(b, reinterpret_cast<sockaddr *>(&aa), sizeof(aa)) != 0) {
        net_close(a);
        net_close(b);
        return false;
    }
    net_set_blocking(a, false);
    net_set_blocking(b, false);
    // b envoie vers a, a envoie vers b : fds[0] recoit, fds[1] emet.
    fds[0] = a;
    fds[1] = b;
    return true;
}

void wake_signal(socket_t fd)
{
    if (fd == kInvalidSocket) return;
    const char c = 1;
    const int r = ::send(fd, &c, 1, 0);
    (void)r; // buffer plein : un reveil est deja en attente
}

void wake_drain(socket_t fd)
{
    if (fd == kInvalidSocket) return;
    char buf[64];
    while (::recv(fd, buf, sizeof(buf), 0) > 0) {}
}

void wake_close(socket_t fd)
{
    net_close(fd);
}

void *lib_open(const std::string &name, std::string *error)
{
    std::string path = name;
    std::replace(path.begin(), path.end(), '/', '\\');
    // Chemins UTF-8 (exe_dir) -> UTF-16 : LoadLibraryA interprete l'ANSI local
    // et echoue sur les dossiers accentues ou non latins.
    const int wlen = ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    HMODULE h = nullptr;
    if (wlen > 0) {
        std::wstring wpath(static_cast<size_t>(wlen), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &wpath[0], wlen);
        h = ::LoadLibraryW(wpath.c_str());
    }
    if (!h && error) {
        *error = "LoadLibrary(" + path + ") : " + win_error_string(GetLastError());
    }
    return reinterpret_cast<void *>(h);
}

void *lib_sym(void *handle, const char *name)
{
    if (!handle) return nullptr;
    return reinterpret_cast<void *>(::GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
}

void lib_close(void *handle)
{
    if (handle) ::FreeLibrary(reinterpret_cast<HMODULE>(handle));
}

int cpu_count()
{
    const DWORD_PTR mask = process_affinity_mask();
    if (mask) {
        int n = 0;
        for (int i = 0; i < static_cast<int>(sizeof(DWORD_PTR) * 8); ++i) {
            if (mask & (static_cast<DWORD_PTR>(1) << i)) ++n;
        }
        if (n > 0) return n;
    }
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? static_cast<int>(si.dwNumberOfProcessors) : 1;
}

std::vector<int> allowed_cpus()
{
    std::vector<int> cpus;
    const DWORD_PTR mask = process_affinity_mask();
    for (int i = 0; i < static_cast<int>(sizeof(DWORD_PTR) * 8); ++i) {
        if (mask & (static_cast<DWORD_PTR>(1) << i)) cpus.push_back(i);
    }
    if (cpus.empty()) {
        const int n = cpu_count();
        for (int i = 0; i < n; ++i) cpus.push_back(i);
    }
    return cpus;
}

void pin_current_thread(int cpu)
{
    if (cpu < 0 || cpu >= static_cast<int>(sizeof(DWORD_PTR) * 8)) return;
    ::SetThreadAffinityMask(::GetCurrentThread(), static_cast<DWORD_PTR>(1) << cpu);
}

std::string exe_path()
{
    wchar_t wbuf[4096] = {};
    const DWORD n = ::GetModuleFileNameW(nullptr, wbuf, static_cast<DWORD>(sizeof(wbuf) / sizeof(wbuf[0]) - 1));
    if (n == 0) return std::string();
    const int need = ::WideCharToMultiByte(CP_UTF8, 0, wbuf, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return std::string();
    std::string out(static_cast<size_t>(need), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wbuf, static_cast<int>(n), &out[0], need, nullptr, nullptr);
    return out;
}

std::string exe_dir()
{
    const std::string path = exe_path();
    if (path.empty()) return ".";
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

bool stdout_is_tty()
{
    return ::_isatty(::_fileno(stdout)) != 0;
}

bool enable_vt_colors()
{
    HANDLE h = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (h == INVALID_HANDLE_VALUE || h == nullptr) return false;
    DWORD mode = 0;
    if (!::GetConsoleMode(h, &mode)) return false;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return true;
    return ::SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}

unsigned long current_pid()
{
    return static_cast<unsigned long>(::GetCurrentProcessId());
}

std::string cpu_brand()
{
    unsigned int max_leaf = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(0x80000000u, &max_leaf, &b, &c, &d)) return "CPU inconnu";
    if (max_leaf < 0x80000004u) return "CPU inconnu";
    char brand[49] = {};
    unsigned int *dst = reinterpret_cast<unsigned int *>(brand);
    for (unsigned int i = 0; i < 3; ++i) {
        unsigned int a = 0, bb = 0, cc = 0, dd = 0;
        if (!__get_cpuid(0x80000002u + i, &a, &bb, &cc, &dd)) break;
        dst[i * 4 + 0] = a;
        dst[i * 4 + 1] = bb;
        dst[i * 4 + 2] = cc;
        dst[i * 4 + 3] = dd;
    }
    brand[48] = '\0';
    std::string s(brand);
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
    size_t z = s.size();
    while (z > a && (s[z - 1] == ' ' || s[z - 1] == '\t' || s[z - 1] == '\0')) --z;
    s = s.substr(a, z - a);
    return s.empty() ? std::string("CPU inconnu") : s;
}

bool cpu_has_aes()
{
    unsigned int a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    return (c & (1u << 25)) != 0;
}

bool install_stop_handlers(void (*handler)(int))
{
    g_stop_handler = handler;
    ::SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    std::signal(SIGINT, handler);
    std::signal(SIGTERM, handler);
    return true;
}

} // namespace epz

#endif
