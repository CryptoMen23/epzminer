#pragma once

#include "platform.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace epz {

// Flux TCP avec TLS optionnel (OpenSSL chargé dynamiquement : aucune dépendance
// de compilation, et repli propre si libssl est absente de la machine).
class Stream {
public:
    Stream() = default;
    ~Stream();
    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;

    // tls_fingerprint (optionnel) : empreinte SHA-256 du certificat du pool, 64 caracteres
    // hex. Si fournie, le handshake est refuse quand le certificat presente une autre
    // empreinte (epinglage de certificat, utile pour le pool Zecnero en TLS).
    bool connect(const std::string &host, int port, bool tls, int timeout_ms, std::string &error,
                 const std::string &tls_fingerprint = std::string());
    void close();
    bool is_open() const { return fd_ != kInvalidSocket; }
    bool is_tls() const { return tls_active_; }
    socket_t fd() const { return fd_; }
    // Octets deja dechiffres en attente dans OpenSSL (0 en TCP clair).
    size_t pending() const;

    // >0 : octets lus ; 0 : timeout (aucune donnée) ; -1 : fermeture/erreur.
    ssize_t read_some(void *buf, size_t len, std::string &error);
    bool write_all(const void *data, size_t len, int timeout_ms, std::string &error);

    static bool tls_available();
    // Normalise une empreinte (retire ':' et espaces, minuscules) ; vide si invalide.
    static std::string normalize_fingerprint(const std::string &raw);

private:
    socket_t fd_ = kInvalidSocket;
    bool tls_active_ = false;
    void *ssl_ = nullptr;
    void *ctx_ = nullptr;
};

} // namespace epz
