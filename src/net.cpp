#include "net.h"
#include "util.h"

#include <algorithm>
#include <cstring>
#include <mutex>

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
    void *lib2 = nullptr; // libcrypto (Windows : symboles repartis entre les deux DLL)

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

    void *sym_any(const char *name) const
    {
        void *p = lib_sym(lib, name);
        if (!p && lib2) p = lib_sym(lib2, name);
        return p;
    }

    bool load(std::string &error)
    {
        static std::mutex mutex;
        std::lock_guard<std::mutex> lock(mutex);
        if (tried) {
            if (!ok) error = load_error;
            return ok;
        }
        tried = true;

#ifdef _WIN32
        // Les DLL OpenSSL (4.x, 3.x ou 1.1) doivent etre a cote de epzminer.exe ou dans le PATH.
        const char *ssl_names[] = {"libssl-4-x64.dll", "libssl-4.dll", "libssl-3-x64.dll", "libssl-3.dll",
                                   "libssl-1_1-x64.dll", "ssleay32.dll"};
        const char *crypto_names[] = {"libcrypto-4-x64.dll", "libcrypto-4.dll", "libcrypto-3-x64.dll",
                                      "libcrypto-3.dll", "libcrypto-1_1-x64.dll", "libeay32.dll"};
        const size_t n = sizeof(ssl_names) / sizeof(ssl_names[0]);
        for (size_t i = 0; i < n && !lib; ++i) {
            lib = lib_open(ssl_names[i]);
            if (lib) lib2 = lib_open(crypto_names[i]);
        }
        if (!lib) {
            load_error = "libssl introuvable (DLL OpenSSL absente : TLS indisponible, stratum+tcp reste utilisable)";
            error = load_error;
            return false;
        }
#else
        const char *candidates[] = {"libssl.so.3", "libssl.so", "libssl.so.1.1"};
        for (const char *name : candidates) {
            lib = lib_open(name);
            if (lib) break;
        }
        if (!lib) {
            load_error = "libssl introuvable (TLS indisponible sur cette machine)";
            error = load_error;
            return false;
        }
#endif

        auto sym = [&](const char *name, auto &dst) -> bool {
            void *p = sym_any(name);
            if (!p) {
                load_error = std::string("symbole OpenSSL manquant : ") + name;
                return false;
            }
            dst = reinterpret_cast<std::remove_reference_t<decltype(dst)>>(p);
            return true;
        };

        // SSL_pending est optionnel (simple optimisation de lecture TLS).
        ssl_pending = reinterpret_cast<int (*)(const void *)>(sym_any("SSL_pending"));

        // Symboles optionnels d'epinglage (absents sur certaines vieilles libssl).
        {
            void *sp = sym_any("SSL_get1_peer_certificate");
            if (!sp) sp = sym_any("SSL_get_peer_certificate");
            ssl_get_peer_cert = reinterpret_cast<void *(*)(void *)>(sp);
            void *xf = sym_any("X509_free");
            void *xd = sym_any("X509_digest");
            void *es = sym_any("EVP_sha256");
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
    if (fd_ != kInvalidSocket) {
        net_close(fd_);
        fd_ = kInvalidSocket;
    }
    tls_active_ = false;
}

bool Stream::connect(const std::string &host, int port, bool tls, int timeout_ms, std::string &error,
                     const std::string &tls_fingerprint)
{
    close();

    if (!net_init(&error)) return false;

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
    std::string last_error;
    for (addrinfo *ai = res; ai && fd_ == kInvalidSocket; ai = ai->ai_next) {
        socket_t fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd == kInvalidSocket) {
            last_error = net_error_string(net_last_error());
            continue;
        }
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char *>(&one), sizeof(one));
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof(one));
        // Detection rapide des liaisons coupees silencieusement (NAT/routeur) :
        // 20 s d'inactivite puis 3 sondes espacees de 5 s (~35 s au total).
#ifdef TCP_KEEPIDLE
        {
            int idle = 20, intvl = 5, cnt = 3;
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, reinterpret_cast<const char *>(&idle), sizeof(idle));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, reinterpret_cast<const char *>(&intvl), sizeof(intvl));
            setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, reinterpret_cast<const char *>(&cnt), sizeof(cnt));
        }
#endif
        net_set_blocking(fd, false);

        int rc = ::connect(fd, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
        int conn_err = rc == 0 ? 0 : net_last_error();
        if (rc != 0 && net_error_is_in_progress(conn_err)) {
            const u64 now = steady_ms();
            const int remain = now < deadline ? static_cast<int>(deadline - now) : 0;
            PollFd pfd{fd, kPollOut, 0};
            rc = net_poll(&pfd, 1, remain);
            if (rc > 0) {
                const int so_error = net_get_error(fd);
                if (so_error == 0) {
                    rc = 0;
                    conn_err = 0;
                } else {
                    conn_err = so_error;
                    rc = -1;
                }
            } else {
                if (rc == 0) last_error = "délai dépassé";
                else last_error = net_error_string(net_last_error());
                rc = -1;
            }
        } else if (rc != 0) {
            last_error = net_error_string(conn_err ? conn_err : net_last_error());
        }
        if (rc != 0) {
            if (last_error.empty()) last_error = net_error_string(conn_err);
            net_close(fd);
            continue;
        }
        net_set_blocking(fd, true);
        fd_ = fd;
    }
    freeaddrinfo(res);

    if (fd_ == kInvalidSocket) {
        error = std::string("connexion à ") + host + ":" + service + " impossible : " +
                (last_error.empty() ? "refusée" : last_error);
        return false;
    }

    if (!tls) {
        net_set_timeout(fd_, true, 200);
        net_set_timeout(fd_, false, 5000);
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
    api.ssl_set_fd(ssl_, static_cast<int>(fd_));
    api.ssl_ctrl(ssl_, kSslCtrlSetTlsextHostname, 0 /* TLSEXT_NAMETYPE_host_name */,
                 const_cast<char *>(host.c_str()));

    net_set_timeout(fd_, true, std::min(timeout_ms, 8000));
    net_set_timeout(fd_, false, std::min(timeout_ms, 8000));

    for (;;) {
        const int rc = api.ssl_connect(ssl_);
        if (rc == 1) break;
        const int se = api.ssl_get_error(ssl_, rc);
        const bool transient = (se == kSslErrorWantRead || se == kSslErrorWantWrite ||
                                (se == kSslErrorSyscall && net_error_is_transient(net_last_error())));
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

    net_set_timeout(fd_, true, 200);
    net_set_timeout(fd_, false, 5000);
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
    if (fd_ == kInvalidSocket) {
        error = "flux fermé";
        return -1;
    }
    if (tls_active_) {
        TlsApi &api = tls_api();
        const int n = api.ssl_read(ssl_, buf, static_cast<int>(std::min<size_t>(len, 1u << 20)));
        if (n > 0) return n;
        const int se = api.ssl_get_error(ssl_, n);
        if (se == kSslErrorWantRead || se == kSslErrorWantWrite) return 0;
        if (se == kSslErrorSyscall) {
            const int le = net_last_error();
            if (net_error_is_transient(le)) return 0;
            if (le == 0) {
                error = "connexion fermée par le pool";
                return -1;
            }
        }
        if (se == kSslErrorZeroReturn) {
            error = "connexion fermée par le pool";
            return -1;
        }
        error = "lecture TLS échouée (code " + std::to_string(se) + ")";
        return -1;
    }

    const int n = static_cast<int>(::recv(fd_, static_cast<char *>(buf), static_cast<int>(std::min<size_t>(len, 1u << 20)), 0));
    if (n > 0) return n;
    if (n == 0) {
        error = "connexion fermée par le pool";
        return -1;
    }
    const int err = net_last_error();
    if (net_error_is_transient(err)) return 0;
    error = "lecture échouée : " + net_error_string(err);
    return -1;
}

bool Stream::write_all(const void *data, size_t len, int timeout_ms, std::string &error)
{
    if (fd_ == kInvalidSocket) {
        error = "flux fermé";
        return false;
    }
    const u64 deadline = steady_ms() + static_cast<u64>(std::max(100, timeout_ms));
    const char *p = static_cast<const char *>(data);
    size_t off = 0;

    while (off < len) {
        if (tls_active_) {
            TlsApi &api = tls_api();
            const int n = api.ssl_write(ssl_, p + off, static_cast<int>(std::min<size_t>(len - off, 1u << 20)));
            if (n > 0) {
                off += static_cast<size_t>(n);
                continue;
            }
            const int se = api.ssl_get_error(ssl_, n);
            const bool transient = (se == kSslErrorWantRead || se == kSslErrorWantWrite ||
                                    (se == kSslErrorSyscall && net_error_is_transient(net_last_error())));
            if (!transient) {
                error = "écriture TLS échouée (code " + std::to_string(se) + ")";
                return false;
            }
            if (steady_ms() >= deadline) {
                error = "écriture TLS : délai dépassé";
                return false;
            }
            PollFd pfd{fd_, static_cast<short>(se == kSslErrorWantRead ? kPollIn : kPollOut), 0};
            net_poll(&pfd, 1, 100);
        } else {
            const int n = static_cast<int>(::send(fd_, p + off, static_cast<int>(std::min<size_t>(len - off, 1u << 20)), MSG_NOSIGNAL));
            if (n > 0) {
                off += static_cast<size_t>(n);
                continue;
            }
            const int err = net_last_error();
            if (net_error_is_transient(err)) {
                if (steady_ms() >= deadline) {
                    error = "écriture : délai dépassé";
                    return false;
                }
                PollFd pfd{fd_, kPollOut, 0};
                net_poll(&pfd, 1, 100);
                continue;
            }
            error = "écriture échouée : " + net_error_string(err);
            return false;
        }
    }
    return true;
}

} // namespace epz
