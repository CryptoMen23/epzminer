#include "api.h"
#include "dashboard.h"
#include "json.h"
#include "log.h"
#include "util.h"
#include "version.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace epz {

namespace {

std::string read_cpu_brand()
{
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (starts_with(line, "model name")) {
            const size_t pos = line.find(':');
            if (pos != std::string::npos) return trim(line.substr(pos + 1));
        }
    }
    return "CPU inconnu";
}

bool cpu_has_flag(const char *flag)
{
    std::ifstream in("/proc/cpuinfo");
    std::string line;
    while (std::getline(in, line)) {
        if (starts_with(line, "flags") || starts_with(line, "Features")) {
            return (" " + line + " ").find(std::string(" ") + flag + " ") != std::string::npos;
        }
    }
    return false;
}

Json array_of_numbers(std::initializer_list<double> values)
{
    Json arr = Json::array();
    for (double v : values) arr.push(Json::number(v));
    return arr;
}

const char *status_text(int status)
{
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    default:  return "OK";
    }
}

} // namespace

ApiServer::ApiServer(Coordinator *coord, HashrateMeter *meter, Stats *stats, const MsrTuner *msr, int port, u64 start_ms)
    : coord_(coord), meter_(meter), stats_(stats), msr_(msr), port_(port), start_ms_(start_ms), host_(hostname()), brand_(read_cpu_brand())
{
}

ApiServer::~ApiServer()
{
    stop();
    join();
}

bool ApiServer::start()
{
    if (running_.load()) return true;
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_fd_ < 0) {
        LOG_E("api", "socket impossible : %s", std::strerror(errno));
        return false;
    }
    int one = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 127.0.0.1 uniquement
    if (::bind(listen_fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        LOG_E("api", "impossible d'écouter sur 127.0.0.1:%d : %s", port_, std::strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    if (::listen(listen_fd_, 16) != 0) {
        LOG_E("api", "listen impossible : %s", std::strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    listening_ = true;
    running_ = true;
    thread_ = std::thread(&ApiServer::run, this);
    return true;
}

void ApiServer::stop()
{
    running_ = false;
}

void ApiServer::join()
{
    if (thread_.joinable()) thread_.join();
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    listening_ = false;
}

void ApiServer::run()
{
    while (running_.load()) {
        pollfd pfd{listen_fd_, POLLIN, 0};
        const int rc = ::poll(&pfd, 1, 200);
        if (rc <= 0) continue;
        if (!(pfd.revents & POLLIN)) continue;
        const int fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) continue;
        handle_client(fd);
        ::close(fd);
    }
}

void ApiServer::handle_client(int fd)
{
    timeval tv{};
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string req;
    char buf[2048];
    while (req.size() < 16384) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        if (req.find("\r\n\r\n") != std::string::npos || req.find("\n\n") != std::string::npos) break;
    }
    if (req.empty()) return;

    const size_t eol = req.find('\n');
    const std::string first = trim(req.substr(0, eol == std::string::npos ? req.size() : eol));
    const size_t sp1 = first.find(' ');
    const size_t sp2 = sp1 == std::string::npos ? std::string::npos : first.find(' ', sp1 + 1);
    std::string method = sp1 == std::string::npos ? std::string() : first.substr(0, sp1);
    std::string path = sp1 == std::string::npos ? std::string()
                     : (sp2 == std::string::npos ? first.substr(sp1 + 1) : first.substr(sp1 + 1, sp2 - sp1 - 1));
    const size_t q = path.find('?');
    if (q != std::string::npos) path.resize(q);

    int status = 200;
    const std::string body = route(method, path, status);
    std::string ctype = "application/json";
    if (status != 200) ctype = "text/plain; charset=utf-8";
    else if (path == "/" || path == "/index.html") ctype = "text/html; charset=utf-8";
    const std::string header = "HTTP/1.1 " + std::to_string(status) + " " + status_text(status) + "\r\n" +
                               "Content-Type: " + ctype + "\r\n" +
                               "Content-Length: " + std::to_string(body.size()) + "\r\n" +
                               "Cache-Control: no-store\r\n" +
                               "Access-Control-Allow-Origin: *\r\n" +
                               "Connection: close\r\n\r\n";
    std::string out = header + body;
    size_t off = 0;
    while (off < out.size()) {
        const ssize_t n = ::send(fd, out.data() + off, out.size() - off, MSG_NOSIGNAL);
        if (n <= 0) break;
        off += static_cast<size_t>(n);
    }
}

std::string ApiServer::route(const std::string &method, const std::string &path, int &status) const
{
    if (method != "GET" && method != "HEAD") {
        status = 405;
        return "{\"error\":\"method not allowed\"}\n";
    }
    if (path == "/1/summary" || path == "/2/summary" || path == "/summary") {
        status = 200;
        return summary_json();
    }
    if (path == "/" || path == "/index.html") {
        // Tableau de bord HTML local (page autonome, rafraichie toutes les 2 s via /1/summary).
        status = 200;
        return std::string(kDashboardHtml);
    }
    if (path == "/1" || path == "/2") {
        status = 200;
        Json j = Json::object();
        j.set("name", Json::string(EPZMINER_NAME));
        j.set("version", Json::string(EPZMINER_VERSION));
        j.set("dashboard", Json::string("/"));
        j.set("summary", Json::string("/1/summary"));
        return j.dump() + "\n";
    }
    if (path == "/1/threads") {
        status = 200;
        // Pas de détail par thread en v1 : on renvoie un tableau vide bien formé.
        Json arr = Json::array();
        arr.push(Json::string("epzminer"));
        return arr.dump() + "\n";
    }
    status = 404;
    return "{\"error\":\"not found\"}\n";
}

std::string ApiServer::summary_json() const
{
    const Coordinator::Status st = coord_->status();
    double r10 = 0.0, r60 = 0.0, r900 = 0.0, max10 = 0.0;
    u64 total = 0;
    meter_->get(r10, r60, r900, max10, total);
    const u64 ok = stats_->accepted();
    const u64 ko = stats_->rejected();
    const u64 now = now_ms();
    const u64 uptime_s = start_ms_ && now > start_ms_ ? (now - start_ms_) / 1000 : 0;

    std::string pool = st.active_pool;
    if (pool.empty()) {
        if (st.epic_up) pool = st.epic_label;
        else if (st.zmr_up) pool = st.zmr_label;
        else pool = !st.epic_label.empty() ? st.epic_label : st.zmr_label;
    }

    Json j = Json::object();
    j.set("id", Json::string(host_));
    j.set("worker_id", Json::string(host_));
    j.set("version", Json::string(EPZMINER_VERSION));
    j.set("kind", Json::string("miner"));
    j.set("ua", Json::string(EPZMINER_UA));
    j.set("mode", Json::string(st.dual ? "epic+zecnero" : (st.epic_configured ? "epic" : "zecnero")));

    Json cpu = Json::object();
    cpu.set("brand", Json::string(brand_));
    cpu.set("aes", Json::boolean(cpu_has_flag("aes")));
    cpu.set("x64", Json::boolean(true));
    cpu.set("sockets", Json::number(static_cast<int64_t>(1)));
    cpu.set("threads", Json::number(static_cast<int64_t>(st.threads)));
    j.set("cpu", std::move(cpu));

    Json hr = Json::object();
    hr.set("total", array_of_numbers({r10, r60, r900}));
    hr.set("highest", Json::number(max10));
    j.set("hashrate", std::move(hr));

    Json results = Json::object();
    results.set("diff_current", Json::number(st.active_diff));
    results.set("shares_good", Json::number(ok));
    results.set("shares_total", Json::number(ok + ko));
    results.set("avg_time", Json::number(static_cast<int64_t>(0)));
    results.set("hashes_total", Json::number(total));
    results.set("best", Json::array());
    Json errors = Json::array();
    const std::string last_err = stats_->last_error();
    if (!last_err.empty() && ko > 0) errors.push(Json::string(last_err));
    results.set("error_log", std::move(errors));
    j.set("results", std::move(results));

    j.set("algo", Json::string(st.active_algo.empty() ? (st.epic_configured ? "rx/epic" : "rx/zecnero2") : st.active_algo));

    Json conn = Json::object();
    conn.set("pool", Json::string(pool));
    const u64 last_lat = stats_->last_latency_ms();
    conn.set("ping", Json::number(last_lat));
    conn.set("uptime", Json::number(uptime_s));
    conn.set("failures", Json::number(static_cast<int64_t>(0)));
    conn.set("tls", Json::null());
    conn.set("tls_version", Json::null());
    j.set("connection", std::move(conn));

    Json hp = Json::array();
    hp.push(Json::number(static_cast<uint64_t>(st.epic_huge ? 1 : 0)));
    hp.push(Json::number(static_cast<uint64_t>(st.zmr_huge ? 1 : 0)));
    j.set("hugepages", std::move(hp));

    // Détails epzminer (facultatifs, pour le diagnostic et les outils internes).
    Json fpj = Json::object();
    fpj.set("threads", Json::number(static_cast<int64_t>(st.threads)));
    fpj.set("threads_recommended", Json::number(static_cast<int64_t>(st.threads_recommended)));
    fpj.set("threads_requested", Json::number(static_cast<int64_t>(st.threads_requested)));
    if (msr_) {
        Json m = Json::object();
        m.set("applied", Json::boolean(msr_->applied()));
        m.set("preset", Json::string(msr_->preset_name()));
        m.set("cpu", Json::string(msr_->cpu_desc()));
        fpj.set("msr", std::move(m));
    }
    fpj.set("dual", Json::boolean(st.dual));
    fpj.set("switches", Json::number(st.switch_count));
    Json act = Json::object();
    act.set("source", Json::string(source_name(st.active)));
    act.set("algo", Json::string(st.active_algo));
    act.set("pool", Json::string(st.active_pool));
    act.set("job_id", Json::string(st.active_job_id));
    act.set("height", Json::number(st.active_height));
    act.set("diff", Json::number(st.active_diff));
    act.set("age_ms", Json::number(st.job_age_ms));
    act.set("dev", Json::boolean(st.active_dev));
    fpj.set("active", std::move(act));

    auto pool_json = [](bool configured, bool connected, const std::string &label,
                        u64 height, u64 diff, bool latest_ready, bool full_mem, bool huge, bool initializing,
                        const std::string &seed, const char *coin_algo) {
        Json p = Json::object();
        p.set("configured", Json::boolean(configured));
        p.set("connected", Json::boolean(connected));
        p.set("pool", Json::string(label));
        p.set("algo", Json::string(coin_algo));
        p.set("height", Json::number(height));
        p.set("diff", Json::number(diff));
        p.set("dataset_ready", Json::boolean(latest_ready));
        p.set("dataset_mode", Json::string(full_mem ? "full" : (configured ? "light" : "none")));
        p.set("hugepages", Json::boolean(huge));
        p.set("initializing", Json::boolean(initializing));
        p.set("seed", Json::string(seed));
        return p;
    };
    Json je = pool_json(st.epic_configured, st.epic_up, st.epic_label, st.epic_height, st.epic_diff,
                        st.epic_ready, st.epic_full_mem, st.epic_huge, st.epic_initializing, st.epic_seed, "rx/epic");
    je.set("randomx", Json::boolean(st.epic_rx));
    fpj.set("epic", std::move(je));
    Json jx = pool_json(st.zmr_configured, st.zmr_up, st.zmr_label, st.zmr_height, st.zmr_diff,
                        st.zmr_ready, st.zmr_full_mem, st.zmr_huge, st.zmr_initializing, st.zmr_seed, "rx/zecnero2");
    fpj.set("zmr", std::move(jx));

    // Statistiques par piece (session) et temps de tours EPIC/ZMR.
    const u64 ep_ok = stats_->accepted(Source::Epic), ep_ko = stats_->rejected(Source::Epic);
    const u64 xm_ok = stats_->accepted(Source::Zmr), xm_ko = stats_->rejected(Source::Zmr);
    Json stj = Json::object();
    Json se = Json::object();
    se.set("accepted", Json::number(ep_ok));
    se.set("rejected", Json::number(ep_ko));
    stj.set("epic", std::move(se));
    Json sx = Json::object();
    sx.set("accepted", Json::number(xm_ok));
    sx.set("rejected", Json::number(xm_ko));
    stj.set("zmr", std::move(sx));
    fpj.set("stats", std::move(stj));
    Json turns = Json::object();
    turns.set("switches", Json::number(st.switch_count));
    turns.set("epic_ms", Json::number(st.epic_ms));
    turns.set("zmr_ms", Json::number(st.zmr_ms));
    turns.set("last_switch_age_ms", Json::number(st.last_switch_age_ms));
    fpj.set("turns", std::move(turns));

    // Frais de developpement : niveau, fenetre en cours, temps paye, partages (separes
    // des statistiques utilisateur ci-dessus) et portefeuilles publics du projet.
    Json dn = Json::object();
    dn.set("level", Json::number(static_cast<int64_t>(st.donate_level)));
    dn.set("min_level", Json::number(static_cast<int64_t>(kDonateMinLevel)));
    dn.set("max_level", Json::number(static_cast<int64_t>(kDonateMaxLevel)));
    dn.set("active", Json::boolean(st.donate_active));
    dn.set("source", Json::string(source_name(st.donate_source)));
    dn.set("debt_ms", Json::number(st.donate_debt_ms));
    dn.set("paid_ms", Json::number(st.donate_paid_ms));
    dn.set("user_ms", Json::number(st.donate_user_ms));
    dn.set("windows", Json::number(st.donate_windows));
    dn.set("accepted", Json::number(st.donate_ok));
    dn.set("rejected", Json::number(st.donate_ko));
    dn.set("epic_wallet", Json::string(kDevEpicWallet));
    dn.set("zmr_wallet", Json::string(kDevZmrWallet));
    fpj.set("donate", std::move(dn));
    j.set("epzminer", std::move(fpj));

    return j.dump() + "\n";
}

std::string ApiServer::cpu_brand()
{
    return brand_;
}

} // namespace epz
