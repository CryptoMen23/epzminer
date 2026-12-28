#pragma once

// Couche de portabilite POSIX (Linux) / Windows (MinGW-w64).
// Tout le code specifique au systeme (sockets, chargement de DLL, affinite CPU,
// chemins de l'executable, console) est isole ici et dans platform_posix.cpp /
// platform_win.cpp.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <cstdio>
#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0
#endif
#ifndef _SSIZE_T_DEFINED
typedef SSIZE_T ssize_t;
#define _SSIZE_T_DEFINED
#endif
namespace epz {
using socket_t = SOCKET;
constexpr socket_t kInvalidSocket = INVALID_SOCKET;
constexpr const char *kSharedLibExt = ".dll";
}
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
namespace epz {
using socket_t = int;
constexpr socket_t kInvalidSocket = -1;
constexpr const char *kSharedLibExt = ".so";
}
#endif

namespace epz {

// ------------------------------------------------------------------ Reseau
bool net_init(std::string *error = nullptr); // WSAStartup sur Windows, sans effet ailleurs
void net_cleanup();
int net_last_error();
std::string net_error_string(int err);
bool net_error_is_transient(int err); // EAGAIN / EWOULDBLOCK / EINTR (et WSA* equivalents)
bool net_error_is_in_progress(int err); // connexion non bloquante en cours
bool net_error_is_timeout(int err);
void net_close(socket_t fd);
bool net_set_blocking(socket_t fd, bool blocking);
bool net_set_timeout(socket_t fd, bool receive, int ms);
int net_get_error(socket_t fd); // SO_ERROR

// Équivalent portable de poll() pour sockets.
constexpr short kPollIn = 1;
constexpr short kPollOut = 2;
constexpr short kPollErr = 4;
struct PollFd {
    socket_t fd = kInvalidSocket;
    short events = 0;
    short revents = 0;
};
// >0 : nombre de descripteurs prets ; 0 : delai depasse ; -1 : erreur.
int net_poll(PollFd *fds, size_t n, int timeout_ms);

// Reveil interne d'un thread reseau : pipe sur POSIX, paire de sockets UDP
// locales sur Windows (pour etre observable par WSAPoll).
bool wake_init(socket_t fds[2]);
void wake_signal(socket_t fd);
void wake_drain(socket_t fd);
void wake_close(socket_t fd);

// ---------------------------------------------------- Bibliotheques dynamiques
void *lib_open(const std::string &name, std::string *error = nullptr);
void *lib_sym(void *handle, const char *name);
void lib_close(void *handle);

// Nom de fichier d'une bibliotheque RandomX pour la plateforme courante.
inline std::string rx_lib_file(const char *base)
{
    return std::string(base) + kSharedLibExt;
}

// ------------------------------------------------------------------ Systeme
int cpu_count();                  // processeurs logiques disponibles pour le processus
std::vector<int> allowed_cpus();  // CPU autorises par l'affinite du processus
void pin_current_thread(int cpu); // affinite du thread courant (silencieux si echec)
std::string exe_path();           // chemin complet de l'executable
std::string exe_dir();            // dossier de l'executable
bool stdout_is_tty();
bool enable_vt_colors(); // sequences ANSI sur la console (Windows 10+)
unsigned long current_pid();
std::string cpu_brand();
bool cpu_has_aes();
bool install_stop_handlers(void (*handler)(int)); // Ctrl+C, SIGTERM, fermeture console

} // namespace epz
