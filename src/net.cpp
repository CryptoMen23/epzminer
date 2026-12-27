#include "net.h"
#include "util.h"

#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace epz {

namespace {

// Constantes OpenSSL stables (SSL_get_error / SSL_ctrl).
constexpr int kSslErrorNone = 0;
constexpr int kSslErrorSsl = 1;
constexpr int kSslErrorWantRead = 2;
constexpr int kSslErrorWantWrite = 3;
constexpr int kSslErrorSyscall = 5;
constexpr int kSslErrorZeroReturn = 6;
constexpr int kSslCtrlSetTlsextHostname = 55;

struct TlsApi {
    bool tried = false;
    bool ok = false;
    void *lib = nullptr;

    const void *(*client_method)() = nullptr;
    void *(*ctx_new)(const void *) = nullptr;
    void (*ctx_free)(void *) = nullptr;
    void (*ctx_set_verify)(void *, int, void *) = nullptr;
    void *(*ssl_new)(void *) = nullptr;
    void (*ssl_free)(void *) = nullptr;
    int (*ssl_set_fd)(void *, int) = nullptr;
    long (*ssl_ctrl)(void *, int, long, void *) = nullptr;
    int (*ssl_connect)(void *) = nullptr;
    int (*ssl_read)(void *, void *, int) = nullptr;
    int (*ssl_write)(void *, const void *, int) = nullptr;
    int (*ssl_get_error)(const void *, int) = nullptr;
    int (*ssl_shutdown)(void *) = nullptr;
    int (*ssl_pending)(const void *) = nullptr;

    // Epinglage de certificat (optionnel) : X509_digest(cert, EVP_sha256()) == empreinte.
    void *(*ssl_get_peer_cert)(void *) = nullptr; // SSL_get1_peer_certificate (3.x) ou SSL_get_peer_certificate
    void (*x509_free)(void *) = nullptr;
    int (*x509_digest)(const void *, const void *, unsigned char *, unsigned int *) = nullptr;
    const void *(*evp_sha256)() = nullptr;
    bool fp_ok = false;

    bool load(std::string &error)
    {
        static std::mutex mutex;
        std::lock_guard<std::mutex> lock(mutex);
        if (tried) {
            if (!ok) error = load_error;
            return ok;
        }
        tried = true;

        const char *candidates[] = {"libssl.so.3", "libssl.so", "libssl.so.1.1"};
        for (const char *name : candidates) {
            lib = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
            if (lib) break;
        }
        if (!lib) {
            load_error = "libssl introuvable (TLS indisponible sur cette machine)";
            error = load_error;
            return false;
        }

        auto sym = [&](const char *name, auto &dst) -> bool {
            void *p = dlsym(lib, name);
            if (!p) {
                load_error = std::string("symbole OpenSSL manquant : ") + name;
                return false;
            }
            dst = reinterpret_cast<std::remove_reference_t<decltype(dst)>>(p);
            return true;
        };

        // SSL_pending est optionnel (simple optimisation de lecture TLS).
        ssl_pending = reinterpret_cast<int (*)(const void *)>(dlsym(lib, "SSL_pending"));

        // Symboles optionnels d'epinglage (absents sur certaines vieilles libssl).
        {
            void *sp = dlsym(lib, "SSL_get1_peer_certificate");
            if (!sp) sp = dlsym(lib, "SSL_get_peer_certificate");
            ssl_get_peer_cert = reinterpret_cast<void *(*)(void *)>(sp);
            void *xf = dlsym(lib, "X509_free");
            void *xd = dlsym(lib, "X509_digest");
            void *es = dlsym(lib, "EVP_sha256");
            x509_free = reinterpret_cast<void (*)(void *)>(xf);
            x509_digest = reinterpret_cast<int (*)(const void *, const void *, unsigned char *, unsigned int *)>(xd);
            evp_sha256 = reinterpret_cast<const void *(*)()>(es);
            fp_ok = ssl_get_peer_cert && x509_free && x509_digest && evp_sha256;
        }

        if (!sym("TLS_client_method", client_method) ||
            !sym("SSL_CTX_new", ctx_new) ||
            !sym("SSL_CTX_free", ctx_free) ||
            !sym("SSL_CTX_set_verify", ctx_set_verify) ||
            !sym("SSL_new", ssl_new) ||
            !sym("SSL_free", ssl_free) ||
            !sym("SSL_set_fd", ssl_set_fd) ||
            !sym("SSL_ctrl", ssl_ctrl) ||
            !sym("SSL_connect", ssl_connect) ||
            !sym("SSL_read", ssl_read) ||
            !sym("SSL_write", ssl_write) ||
            !sym("SSL_get_error", ssl_get_error) ||
            !sym("SSL_shutdown", ssl_shutdown)) {
            error = load_error;
            return false;
        }
        ok = true;
        return true;
    }

    std::string load_error;
};

TlsApi &tls_api()
{
    static TlsApi api;
    return api;
}

void set_timeval(int fd, int opt, int ms)
{
    timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, opt, &tv, sizeof(tv));
}

} // namespace

bool Stream::tls_available()
{
    std::string err;
    return tls_api().load(err);
}

std::string Stream::normalize_fingerprint(const std::string &raw)
{
    std::string out;
    out.reserve(64);
    for (char c : raw) {
        if (c == ':' || c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        const char lc = (c >= 'A' && c <= 'F') ? static_cast<char>(c - 'A' + 'a') : c;
        if (!((lc >= '0' && lc <= '9') || (lc >= 'a' && lc <= 'f'))) return std::string();
        out.push_back(lc);
    }
    return out.size() == 64 ? out : std::string();
}

Stream::~Stream()
{
    close();
}

void Stream::close()
{
    if (tls_active_ && ssl_) {
        TlsApi &api = tls_api();
        if (api.ssl_shutdown) api.ssl_shutdown(ssl_);
    }
    if (ssl_) {
        TlsApi &api = tls_api();
        if (api.ssl_free) api.ssl_free(ssl_);
        ssl_ = nullptr;
    }
    if (ctx_) {
        TlsApi &api = tls_api();
        if (api.ctx_free) api.ctx_free(ctx_);
        ctx_ = nullptr;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    tls_active_ = false;
}

bool Stream::connect(const std::string &host, int port, bool tls, int timeout_ms, std::string &error,
                     const std::string &tls_fingerprint)
{
    close();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    const std::string service = std::to_string(port);
    const int gai = getaddrinfo(host.c_str(), service.c_str(), &hints, &res);
    if (gai != 0) {
        error = std::string("résolution de ") + host + " impossible : " + gai_strerror(gai);
        return false;
    }

    const u64 deadline = steady_ms() + static_cast<u64>(std::max(100, timeout_ms));
    int last_errno = 0;
    for (addrinfo *ai = res; ai && fd_ < 0; ai = ai->ai_next) {
        int fd = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) {
            last_errno = errno;
            continue;
        }
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        // Detection rapide des liaisons coupees silencieusement (NAT/routeur) :
        // 20 s d'inactivite puis 3 sondes espacees de 5 s (~35 s au total).
#ifdef TCP_KEEPIDLE
        {
            int idle = 20, intvl = 5, cnt = 3;
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
        }
#endif
        const int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int rc = ::connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            const u64 now = steady_ms();
            const int remain = now < deadline ? static_cast<int>(deadline - now) : 0;
            pollfd pfd{fd, POLLOUT, 0};
            rc = ::poll(&pfd, 1, remain);
            if (rc > 0) {
                int so_error = 0;
                socklen_t len = sizeof(so_error);
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_error, &len);
                if (so_error == 0) rc = 0;
                else {
                    errno = so_error;
                    rc = -1;
                }
            } else {
                if (rc == 0) errno = ETIMEDOUT;
                rc = -1;
            }
        }
        if (rc != 0) {
            last_errno = errno ? errno : ECONNREFUSED;
            ::close(fd);
            continue;
        }
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        fd_ = fd;
    }
    freeaddrinfo(res);

    if (fd_ < 0) {
        error = std::string("connexion à ") + host + ":" + service + " impossible : " + std::strerror(last_errno);
        return false;
    }

    if (!tls) {
        set_timeval(fd_, SO_RCVTIMEO, 200);
        set_timeval(fd_, SO_SNDTIMEO, 5000);
        return true;
    }

    TlsApi &api = tls_api();
    if (!api.load(error)) {
        close();
        return false;
    }

    std::string want_fp;
    if (!tls_fingerprint.empty()) {
        want_fp = normalize_fingerprint(tls_fingerprint);
        if (want_fp.empty()) {
            error = "empreinte TLS invalide (attendu : 64 caracteres hex)";
            close();
            return false;
        }
        if (!api.fp_ok) {
            error = "epinglage TLS indisponible : symboles X509 absents de libssl";
            close();
            return false;
        }
    }

    ctx_ = api.ctx_new(api.client_method());
    if (!ctx_) {
        error = "création du contexte TLS impossible";
        close();
        return false;
    }
    api.ctx_set_verify(ctx_, 0 /* SSL_VERIFY_NONE, comme les mineurs stratum */, nullptr);
    ssl_ = api.ssl_new(ctx_);
    if (!ssl_) {
        error = "création de la session TLS impossible";
        close();
        return false;
    }
    api.ssl_set_fd(ssl_, fd_);
    api.ssl_ctrl(ssl_, kSslCtrlSetTlsextHostname, 0 /* TLSEXT_NAMETYPE_host_name */,
                 const_cast<char *>(host.c_str()));

    set_timeval(fd_, SO_RCVTIMEO, std::min(timeout_ms, 8000));
    set_timeval(fd_, SO_SNDTIMEO, std::min(timeout_ms, 8000));

    for (;;) {
        errno = 0;
        const int rc = api.ssl_connect(ssl_);
        if (rc == 1) break;
        const int se = api.ssl_get_error(ssl_, rc);
        const bool transient = (se == kSslErrorWantRead || se == kSslErrorWantWrite ||
                                (se == kSslErrorSyscall && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)));
        if (transient && steady_ms() < deadline) continue;
        if (transient) error = "handshake TLS : délai dépassé";
        else error = "handshake TLS échoué (code " + std::to_string(se) + ")";
        close();
        return false;
    }

    tls_active_ = true;

    if (!want_fp.empty()) {
        void *cert = api.ssl_get_peer_cert(ssl_);
        if (!cert) {
            error = "epinglage TLS : le pool ne presente pas de certificat";
            close();
            return false;
        }
        unsigned char md[64] = {};
        unsigned int mdlen = 0;
        const int drc = api.x509_digest(cert, api.evp_sha256(), md, &mdlen);
        api.x509_free(cert);
        if (drc != 1 || mdlen != 32) {
            error = "epinglage TLS : empreinte du certificat illisible";
            close();
            return false;
        }
        static const char *hexd = "0123456789abcdef";
        std::string got;
        got.reserve(64);
        for (unsigned int i = 0; i < mdlen; ++i) {
            got.push_back(hexd[md[i] >> 4]);
            got.push_back(hexd[md[i] & 15]);
        }
        if (got != want_fp) {
            error = "empreinte TLS du pool differente (attendu " + want_fp.substr(0, 16) +
                    "..., recu " + got.substr(0, 16) + "...)";
            close();
            return false;
        }
    }

    set_timeval(fd_, SO_RCVTIMEO, 200);
    set_timeval(fd_, SO_SNDTIMEO, 5000);
    return true;
}

size_t Stream::pending() const
{
    if (!tls_active_ || !ssl_) return 0;
    TlsApi &api = tls_api();
    if (!api.ssl_pending) return 0;
    const int n = api.ssl_pending(ssl_);
    return n > 0 ? static_cast<size_t>(n) : 0;
}

ssize_t Stream::read_some(void *buf, size_t len, std::string &error)
{
    if (fd_ < 0) {
        error = "flux fermé";
        return -1;
    }
    if (tls_active_) {
        TlsApi &api = tls_api();
        errno = 0;
        const int n = api.ssl_read(ssl_, buf, static_cast<int>(std::min<size_t>(len, 1u << 20)));
        if (n > 0) return n;
        const int se = api.ssl_get_error(ssl_, n);
        if (se == kSslErrorWantRead || se == kSslErrorWantWrite) return 0;
        if (se == kSslErrorSyscall && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 0;
        if (se == kSslErrorZeroReturn || (se == kSslErrorSyscall && errno == 0)) {
            error = "connexion fermée par le pool";
            return -1;
        }
        error = "lecture TLS échouée (code " + std::to_string(se) + ")";
        return -1;
    }

    errno = 0;
    const ssize_t n = ::recv(fd_, buf, len, 0);
    if (n > 0) return n;
    if (n == 0) {
        error = "connexion fermée par le pool";
        return -1;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return 0;
    error = std::string("lecture échouée : ") + std::strerror(errno);
    return -1;
}

bool Stream::write_all(const void *data, size_t len, int timeout_ms, std::string &error)
{
    if (fd_ < 0) {
        error = "flux fermé";
        return false;
    }
    const u64 deadline = steady_ms() + static_cast<u64>(std::max(100, timeout_ms));
    const char *p = static_cast<const char *>(data);
    size_t off = 0;

    while (off < len) {
        if (tls_active_) {
            TlsApi &api = tls_api();
            errno = 0;
            const int n = api.ssl_write(ssl_, p + off, static_cast<int>(std::min<size_t>(len - off, 1u << 20)));
            if (n > 0) {
                off += static_cast<size_t>(n);
                continue;
            }
            const int se = api.ssl_get_error(ssl_, n);
            if (se != kSslErrorWantRead && se != kSslErrorWantWrite &&
                !(se == kSslErrorSyscall && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))) {
                error = "écriture TLS échouée (code " + std::to_string(se) + ")";
                return false;
            }
            if (steady_ms() >= deadline) {
                error = "écriture TLS : délai dépassé";
                return false;
            }
            pollfd pfd{fd_, static_cast<short>(se == kSslErrorWantRead ? POLLIN : POLLOUT), 0};
            ::poll(&pfd, 1, 100);
        } else {
            errno = 0;
            const ssize_t n = ::send(fd_, p + off, len - off, MSG_NOSIGNAL);
            if (n > 0) {
                off += static_cast<size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (steady_ms() >= deadline) {
                    error = "écriture : délai dépassé";
                    return false;
                }
                pollfd pfd{fd_, POLLOUT, 0};
                ::poll(&pfd, 1, 100);
                continue;
            }
            error = std::string("écriture échouée : ") + std::strerror(errno);
            return false;
        }
    }
    return true;
}

} // namespace epz
