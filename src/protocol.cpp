// Décodage des messages de job EPIC (nœud Epic Cash) et ZMR (XMRig stratum),
// et tests de régression hors ligne associés. Aucune dépendance réseau ici.
#include "stratum.h"
#include "donate.h"
#include "log.h"
#include "util.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace epz {

namespace {

constexpr u64 kMaxU64 = 0xFFFFFFFFFFFFFFFFULL;

} // namespace

bool parse_epic_job_message(const Json *params, u32 nonce_high, const std::string &pool_label, EpicJobMsg &out)
{
    out = EpicJobMsg{};
    if (!params || !params->is_object()) {
        out.error = "notification de job EPIC invalide";
        return false;
    }
    const Json *j_algorithm = params->find("algorithm");
    const Json *j_prepow = params->find("pre_pow");
    const Json *j_height = params->find("height");
    const Json *j_jobid = params->find("job_id");
    if (!j_algorithm || !j_algorithm->is_string() || !j_prepow || !j_prepow->is_string() || !j_jobid) {
        out.error = "notification de job EPIC incomplète";
        return false;
    }

    out.algorithm = j_algorithm->string_value();
    out.height = j_height ? j_height->u64_value() : 0;
    out.job_id = j_jobid->u64_value();
    out.randomx = (out.algorithm == "randomx");

    // Difficulté des partages RandomX : entrée ["randomx", N] du tableau difficulty.
    const Json *diffs = params->find("difficulty");
    if (diffs && diffs->is_array()) {
        for (const auto &entry : diffs->array_items()) {
            const auto &items = entry.array_items();
            if (entry.is_array() && items.size() >= 2 && items[0].is_string() &&
                items[0].string_value() == "randomx") {
                out.diff = items[1].u64_value();
                break;
            }
        }
    }

    // Graine RandomX de l'époque : epochs[0][2] = 32 octets.
    std::array<u8, 32> seed{};
    const Json *epochs = params->find("epochs");
    if (epochs && epochs->is_array() && !epochs->array_items().empty()) {
        const Json &e0 = epochs->array_items()[0];
        const auto &e0_items = e0.array_items();
        if (e0.is_array() && e0_items.size() >= 3 && e0_items[2].is_array() &&
            e0_items[2].array_items().size() == 32) {
            bool ok = true;
            for (size_t i = 0; i < 32; ++i) {
                const Json &v = e0_items[2].array_items()[i];
                if (!v.is_number() || v.u64_value(256) > 255) {
                    ok = false;
                    break;
                }
                seed[i] = static_cast<u8>(v.u64_value());
            }
            if (ok) out.seed_hex = to_hex(seed.data(), seed.size());
        }
    }

    if (!out.randomx) return true; // bloc d'un autre algorithme : seul le préchauffage de graine compte

    if (out.diff == 0) {
        out.error = "job EPIC RandomX sans difficulté randomx, ignoré";
        return false;
    }
    if (out.seed_hex.empty()) {
        out.error = "job EPIC RandomX sans graine d'époque valide, ignoré";
        return false;
    }
    std::vector<u8> pre_pow;
    if (!from_hex(j_prepow->string_value(), pre_pow) || pre_pow.size() < 16 || pre_pow.size() > 8192) {
        out.error = "job EPIC RandomX avec pre_pow invalide, ignoré";
        return false;
    }

    auto job = std::make_shared<Job>();
    job->source = Source::Epic;
    job->algo = Algo::RxEpic;
    job->id = std::to_string(out.height) + ":" + std::to_string(out.job_id);
    job->pool_label = pool_label;
    job->blob = std::move(pre_pow);
    job->blob.resize(job->blob.size() + 8, 0); // emplacement du nonce de 8 octets
    const size_t slot = job->blob.size() - 8;
    // Partie haute du nonce : fixe pour le processus, en big-endian.
    job->blob[slot]     = static_cast<u8>(nonce_high >> 24);
    job->blob[slot + 1] = static_cast<u8>(nonce_high >> 16);
    job->blob[slot + 2] = static_cast<u8>(nonce_high >> 8);
    job->blob[slot + 3] = static_cast<u8>(nonce_high);
    // Partie basse : les 4 derniers octets du blob, compteur little-endian.
    job->nonce_offset = job->blob.size() - 4;
    job->epic_nonce = true;
    job->epic_nonce_high = nonce_high;
    job->epic_job_id = out.job_id;
    job->diff = out.diff;
    job->target = kMaxU64 / out.diff;
    job->height = out.height;
    job->seed = seed;
    job->seed_hex = out.seed_hex;
    job->created_ms = now_ms();
    job->nonce.store(rand_u32(), std::memory_order_relaxed);
    out.job = std::move(job);
    return true;
}

bool parse_zmr_job_message(const Json *params, const std::string &pool_label, std::shared_ptr<Job> &job, std::string &error)
{
    job.reset();
    error.clear();
    if (!params || !params->is_object()) {
        error = "job ZMR invalide";
        return false;
    }
    const Json *j_job = params->find("job_id");
    const Json *j_blob = params->find("blob");
    const Json *j_target = params->find("target");
    const Json *j_seed = params->find("seed_hash");
    if (!j_job || !j_job->is_string() || !j_blob || !j_blob->is_string() || !j_target || !j_target->is_string()) {
        error = "job ZMR incomplet, ignore";
        return false;
    }
    // Zecnero : le job porte "algo": "rx/zecnero2" (mainnet). Un pool qui n'envoie
    // pas le champ est suppose envoyer rx/zecnero2 (algorithme par defaut d'EPZminer) ;
    // tout autre algorithme (rx/zecnero v1 du testnet, rx/0, rx/2 Monero...) est refuse.
    const Json *j_algo = params->find("algo");
    if (j_algo && j_algo->is_string()) {
        const std::string a = lower(j_algo->string_value());
        if (!(a == "rx/zecnero2" || a == "randomx/zecnero2" || a == "rx/zmr2")) {
            error = "job ZMR ignore (algorithme " + j_algo->string_value() + " non pris en charge ; rx/zecnero2 attendu)";
            return false;
        }
    } else if (j_algo && !j_algo->is_null()) {
        error = "job ZMR avec champ algo invalide, ignore";
        return false;
    }
    if (!j_seed || !j_seed->is_string() || j_seed->string_value().size() != 64) {
        error = "job ZMR sans seed_hash valide, ignore";
        return false;
    }
    std::array<u8, 32> seed{};
    if (!from_hex_fixed(j_seed->string_value(), seed.data(), seed.size())) {
        error = "job ZMR avec seed_hash invalide, ignore";
        return false;
    }
    // Zecnero : l'entree hachee est l'entete de 140 octets (spec 5.4.3), nonce aux
    // octets 108..111 (4 octets) ; l'extra-nonce du pool occupe les octets 112..139.
    std::vector<u8> blob;
    if (!from_hex(j_blob->string_value(), blob) || blob.size() != 140) {
        error = "job ZMR avec blob invalide (" + std::to_string(blob.size()) + " octets, 140 attendus), ignore";
        return false;
    }
    u64 target = 0;
    u64 diff = 0;
    if (!parse_zmr_target(j_target->string_value(), target, diff)) {
        error = "job ZMR avec cible invalide (" + j_target->string_value() + "), ignore";
        return false;
    }
    const Json *j_height = params->find("height");
    auto j = std::make_shared<Job>();
    j->source = Source::Zmr;
    j->algo = Algo::RxZmr2;
    j->id = j_job->string_value();
    j->pool_label = pool_label;
    j->blob = std::move(blob);
    j->nonce_offset = 108;
    j->seed = seed;
    j->seed_hex = to_hex(seed.data(), seed.size());
    j->target = target;
    j->diff = diff;
    j->height = j_height ? j_height->u64_value() : 0;
    j->created_ms = now_ms();
    j->nonce.store(rand_u32(), std::memory_order_relaxed);
    job = std::move(j);
    return true;
}

void PoolClient::parse_epic_job(const Json *params)
{
    EpicJobMsg msg;
    if (!parse_epic_job_message(params, epic_nonce_high_, cfg_.label(), msg)) {
        LOG_W("net", "%s : %s", log_label_.c_str(), msg.error.c_str());
        return;
    }

    if (!msg.randomx) {
        const std::string key = "F|" + std::to_string(msg.height) + "|" + std::to_string(msg.job_id) + "|" +
                                msg.algorithm + "|" + msg.seed_hex;
        if (key == last_epic_key_) return;
        last_epic_key_ = key;
        LOG_I("net", "%s : nouveau bloc EPIC hauteur %llu algorithme %s (non-RandomX)", log_label_.c_str(),
              static_cast<unsigned long long>(msg.height), msg.algorithm.c_str());
        if (dev_) coord_->on_dev_epic_status(false, nullptr, msg.algorithm, msg.height, 0);
        else coord_->on_epic_status(false, nullptr, msg.algorithm, msg.height, 0, msg.seed_hex);
        return;
    }

    // Cle de deduplication : identifiants, difficulte, pre_pow et graine.
    const Job &j = *msg.job;
    const std::string pre_pow_hex = to_hex(j.blob.data(), j.blob.size() - 8);
    const std::string key = "R|" + std::to_string(msg.height) + "|" + std::to_string(msg.job_id) + "|" +
                            std::to_string(msg.diff) + "|" + pre_pow_hex + "|" + msg.seed_hex;
    if (key == last_epic_key_) return;
    last_epic_key_ = key;

    LOG_I("net", "%s : job EPIC randomx hauteur %llu (job_id %llu, diff %s, %llu octets, graine %s...)", log_label_.c_str(),
          static_cast<unsigned long long>(msg.height), static_cast<unsigned long long>(msg.job_id),
          format_diff(msg.diff).c_str(), static_cast<unsigned long long>(j.blob.size()), msg.seed_hex.substr(0, 16).c_str());
    if (dev_) {
        msg.job->dev = true;
        coord_->on_dev_epic_status(true, msg.job, msg.algorithm, msg.height, msg.diff);
    } else {
        coord_->on_epic_status(true, msg.job, msg.algorithm, msg.height, msg.diff, msg.seed_hex);
    }
}

void PoolClient::parse_zmr_job(const Json *params)
{
    std::shared_ptr<Job> job;
    std::string error;
    if (!parse_zmr_job_message(params, cfg_.label(), job, error)) {
        LOG_W("net", "%s : %s", log_label_.c_str(), error.c_str());
        return;
    }
    const std::string blob_hex = to_hex(job->blob);
    const std::string seed_hex = job->seed_hex;
    const std::string key = job->id + "|" + blob_hex + "|" + std::to_string(job->target) + "|" + seed_hex + "|" +
                            std::to_string(job->height);
    if (key == last_zmr_key_) return;
    last_zmr_key_ = key;

    LOG_I("net", "%s : job ZMR rx/zecnero2 hauteur %llu (diff %s, %llu octets, graine %s...)", log_label_.c_str(),
          static_cast<unsigned long long>(job->height), format_diff(job->diff).c_str(),
          static_cast<unsigned long long>(job->blob.size()), seed_hex.substr(0, 16).c_str());
    job->dev = dev_;
    if (dev_) coord_->on_dev_zmr_job(job);
    else coord_->on_zmr_job(job);
}

int run_protocol_tests()
{
    int failures = 0;
    auto check = [&](const char *name, bool ok) {
        std::printf("[%s] protocole : %s\n", ok ? " OK " : "FAIL", name);
        if (!ok) ++failures;
    };

    // 1) Notification de job EPIC RandomX.
    {
        const std::string text =
            "{\"jsonrpc\":\"2.0\",\"method\":\"job\",\"params\":{\"algorithm\":\"randomx\","
            "\"pre_pow\":\"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\","
            "\"height\":123,\"job_id\":456,\"difficulty\":[[\"randomx\",100000]],"
            "\"epochs\":[[100,200,[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32]]]}}";
        Json doc;
        std::string err;
        const bool parsed = Json::parse(text, doc, &err);
        EpicJobMsg msg;
        const bool ok = parsed && parse_epic_job_message(doc.find("params"), 0xA1B2C3D4u, "epic.test:3333", msg);
        const bool good = ok && msg.randomx && msg.job && msg.height == 123 && msg.job_id == 456 &&
                          msg.diff == 100000 && msg.job->blob.size() == 40 && msg.job->nonce_offset == 36 &&
                          msg.job->blob[32] == 0xA1 && msg.job->blob[33] == 0xB2 &&
                          msg.job->blob[34] == 0xC3 && msg.job->blob[35] == 0xD4 &&
                          msg.job->target == kMaxU64 / 100000 &&
                          msg.seed_hex == "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20" &&
                          msg.job->id == "123:456" && msg.job->algo == Algo::RxEpic && msg.job->seed[0] == 1 &&
                          msg.job->seed[31] == 32;
        check("job EPIC RandomX : decodage, nonce, cible, graine", good);
    }

    // 2) Bloc EPIC non-RandomX : pas de job minable, mais la graine est conservee.
    {
        const std::string text =
            "{\"algorithm\":\"progpow\",\"pre_pow\":\"00112233445566778899aabbccddeeff\","
            "\"height\":124,\"job_id\":457,\"difficulty\":[[\"progpow\",500]],"
            "\"epochs\":[[100,200,[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32]]]}";
        Json doc;
        const bool parsed = Json::parse(text, doc);
        EpicJobMsg msg;
        const bool ok = parsed && parse_epic_job_message(&doc, 1, "epic.test:3333", msg);
        check("bloc EPIC non-RandomX : graine prechauffee, pas de job",
              ok && !msg.randomx && !msg.job && msg.height == 124 && msg.job_id == 457 &&
              msg.seed_hex.size() == 64);
    }

    // 3) Message EPIC incomplet.
    {
        Json doc;
        const bool parsed = Json::parse("{\"algorithm\":\"randomx\",\"height\":1}", doc);
        EpicJobMsg msg;
        const bool ok = parsed && parse_epic_job_message(&doc, 1, "p", msg);
        check("job EPIC incomplet refuse", !ok && !msg.error.empty());
    }

    // 4) Job ZMR (rx/zecnero2) : entete de 140 octets, nonce a l'octet 108, cible 4 octets.
    {
        u8 blob[140];
        for (size_t i = 0; i < sizeof(blob); ++i) blob[i] = static_cast<u8>((i * 7 + 3) & 0xFF);
        std::string text = "{\"blob\":\"" + to_hex(blob, sizeof(blob)) +
                           "\",\"job_id\":\"job-42\",\"target\":\"ffffff7f\",\"height\":3210000,"
                           "\"seed_hash\":\"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\",\"algo\":\"rx/zecnero2\"}";
        Json doc;
        const bool parsed = Json::parse(text, doc);
        std::shared_ptr<Job> job;
        std::string err;
        const bool ok = parsed && parse_zmr_job_message(&doc, "stratum.zecnero.org:3333", job, err);
        u64 target = 0, diff = 0;
        const bool tgt_ok = parse_zmr_target("ffffff7f", target, diff);
        check("job ZMR : decodage, blob 140, nonce 108, cible 4 octets",
              ok && job && job->algo == Algo::RxZmr2 && job->source == Source::Zmr &&
              job->nonce_offset == 108 && job->blob.size() == 140 &&
              job->id == "job-42" && job->height == 3210000 && tgt_ok && job->target == target &&
              job->diff == diff && diff == kMaxU64 / target && job->seed[31] == 31);
        // Sans champ algo : rx/zecnero2 par defaut.
        std::string text2 = "{\"blob\":\"" + to_hex(blob, sizeof(blob)) +
                            "\",\"job_id\":\"j2\",\"target\":\"ffffff7f\","
                            "\"seed_hash\":\"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\"}";
        Json doc2;
        std::shared_ptr<Job> job2;
        std::string err2;
        check("job ZMR sans champ algo : rx/zecnero2 suppose",
              Json::parse(text2, doc2) && parse_zmr_job_message(&doc2, "p", job2, err2) && job2 && job2->algo == Algo::RxZmr2);
    }

    // 5) Cible ZMR de 8 octets : uint64 little-endian.
    {
        u64 target = 0, diff = 0;
        const bool ok = parse_zmr_target("0000000001000000", target, diff);
        check("cible ZMR 8 octets little-endian", ok && target == 0x0000000100000000ULL && diff == 0xFFFFFFFFULL);
        check("cible ZMR nulle refusee", !parse_zmr_target("00000000", target, diff));
        check("cible ZMR taille invalide refusee", !parse_zmr_target("ffff", target, diff));
    }

    // 6) Job ZMR : refus propre des cas invalides (seed, algo, taille du blob).
    {
        u8 blob[140] = {};
        const std::string base = "{\"blob\":\"" + to_hex(blob, sizeof(blob)) +
                                 "\",\"job_id\":\"j\",\"target\":\"ffffff7f\",\"height\":1";
        const std::string seed = "\"seed_hash\":\"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\"";
        Json doc;
        std::shared_ptr<Job> job;
        std::string err;
        bool ok = Json::parse(base + "}", doc) && parse_zmr_job_message(&doc, "p", job, err);
        check("job ZMR sans seed_hash refuse", !ok && !err.empty());
        err.clear();
        ok = Json::parse(base + "," + seed + ",\"algo\":\"rx/zecnero\"}", doc) && parse_zmr_job_message(&doc, "p", job, err);
        check("job ZMR rx/zecnero (v1 testnet) refuse", !ok && !err.empty());
        err.clear();
        ok = Json::parse(base + "," + seed + ",\"algo\":\"rx/0\"}", doc) && parse_zmr_job_message(&doc, "p", job, err);
        check("job ZMR algo rx/0 (Monero) refuse", !ok && !err.empty());
        err.clear();
        u8 blob76[76] = {};
        const std::string shortb = "{\"blob\":\"" + to_hex(blob76, sizeof(blob76)) +
                                   "\",\"job_id\":\"j\",\"target\":\"ffffff7f\"," + seed + ",\"algo\":\"rx/zecnero2\"}";
        ok = Json::parse(shortb, doc) && parse_zmr_job_message(&doc, "p", job, err);
        check("job ZMR blob de 76 octets refuse (140 attendus)", !ok && !err.empty());
    }

    // 7) JSON : aller-retour (echappement, grands entiers, negatifs).
    {
        Json o = Json::object();
        o.set("s", Json::string("a\"b\\c\n"));
        o.set("u64", Json::number(static_cast<uint64_t>(0xFFFFFFFFFFFFFFFAULL)));
        o.set("neg", Json::number(static_cast<int64_t>(-42)));
        o.set("arr", Json::array());
        o.find("arr")->push(Json::number(static_cast<uint64_t>(18446744073709551615ULL)));
        o.find("arr")->push(Json::boolean(true));
        const std::string dumped = o.dump();
        Json p;
        std::string err;
        const bool ok = Json::parse(dumped, p, &err) && p.find("s") && p.find("s")->string_value() == "a\"b\\c\n" &&
                        p.find("u64") && p.find("u64")->u64_value() == 0xFFFFFFFFFFFFFFFAULL &&
                        p.find("neg") && p.find("neg")->i64_value() == -42 &&
                        p.find("arr") && p.find("arr")->array_items().size() == 2 &&
                        p.find("arr")->array_items()[0].u64_value() == 18446744073709551615ULL;
        check("JSON aller-retour (echappement, uint64 max, negatif)", ok);
        Json bad;
        check("JSON invalide refuse", !Json::parse("{\"a\":1,}", bad, &err));
    }

    // 8) Serialisation du message de soumission EPIC (forme attendue par le noeud).
    {
        Json hash = Json::array();
        for (int i = 0; i < 32; ++i) hash.push(Json::number(static_cast<uint64_t>(i)));
        Json pow = Json::object();
        pow.set("RandomX", hash);
        Json params = Json::object();
        params.set("height", Json::number(static_cast<uint64_t>(123)));
        params.set("job_id", Json::number(static_cast<uint64_t>(456)));
        params.set("nonce", Json::number(static_cast<uint64_t>(0xA1B2C3D4E5F60708ULL)));
        params.set("pow", pow);
        Json doc = Json::object();
        doc.set("id", Json::string("7"));
        doc.set("jsonrpc", Json::string("2.0"));
        doc.set("method", Json::string("submit"));
        doc.set("params", params);
        const std::string text = doc.dump();
        Json back;
        const bool ok = Json::parse(text, back) && back.find("params") && back.find("params")->find("nonce") &&
                        back.find("params")->find("nonce")->u64_value() == 0xA1B2C3D4E5F60708ULL &&
                        back.find("params")->find("pow")->find("RandomX")->array_items().size() == 32;
        check("message submit EPIC serialise correctement", ok);
    }

    // 9) Serialisation du submit ZMR (rx/zecnero2) : result, commitment, algo, nonce.
    {
        Json params = Json::object();
        params.set("id", Json::string("session"));
        params.set("job_id", Json::string("j1"));
        params.set("nonce", Json::string("01020304"));
        params.set("result", Json::string(std::string(64, 'a')));
        params.set("commitment", Json::string(std::string(64, 'b')));
        params.set("algo", Json::string("rx/zecnero2"));
        Json doc = Json::object();
        doc.set("id", Json::number(static_cast<uint64_t>(2)));
        doc.set("jsonrpc", Json::string("2.0"));
        doc.set("method", Json::string("submit"));
        doc.set("params", params);
        Json back;
        const bool ok = Json::parse(doc.dump(), back) && back.find("params") &&
                        back.find("params")->find("result")->string_value() == std::string(64, 'a') &&
                        back.find("params")->find("commitment")->string_value() == std::string(64, 'b') &&
                        back.find("params")->find("algo")->string_value() == "rx/zecnero2" &&
                        back.find("params")->find("nonce")->string_value() == "01020304";
        check("message submit ZMR serialise (result + commitment + algo)", ok);
    }

    // 10) Frais de developpement : comptabilite exacte (1 % du temps de minage), reports.
    {
        check("frais : niveaux bornes (min 1, max 50)", clamp_donate_level(0) == 1 &&
              clamp_donate_level(-5) == 1 && clamp_donate_level(1) == 1 && clamp_donate_level(7) == 7 &&
              clamp_donate_level(50) == 50 && clamp_donate_level(51) == 50);
        check("frais : portefeuilles du projet configures",
              dev_wallet_for(Source::Epic) && ends_with(dev_wallet_for(Source::Epic), "@epicbox.stackwallet.com") &&
              dev_wallet_for(Source::Zmr) && starts_with(dev_wallet_for(Source::Zmr), "nu1") &&
              dev_wallet_for(Source::None) == nullptr);

        // 1 % : 99 min de minage utilisateur -> 60 s de dette -> 60 s de frais -> dette nulle.
        DonateLedger l1(1);
        check("frais 1 % : pas de dette au depart", !l1.due() && l1.debt_ms() == 0);
        for (int i = 0; i < 99 * 60; ++i) l1.add_user_time(1000);
        check("frais 1 % : 99 min utilisateur -> dette de 60 s",
              l1.due() && l1.debt_ms() == kDonateWindowMs && l1.paid_ms() == 0);
        l1.note_window();
        l1.add_dev_time(kDonateWindowMs);
        check("frais 1 % : 60 s de frais paient la dette", !l1.due() && l1.debt_ms() == 0 &&
              l1.paid_ms() == kDonateWindowMs && l1.windows() == 1);
        check("frais 1 % : part de temps dev exactement 1 %",
              l1.effective_percent() > 0.9999 && l1.effective_percent() < 1.0001);

        // 5 % : 19 min utilisateur -> 60 s de dette ; 60 s de frais -> 5 % du total.
        DonateLedger l5(5);
        l5.add_user_time(19ULL * 60ULL * 1000ULL);
        check("frais 5 % : 19 min utilisateur -> dette de 60 s", l5.due() && l5.debt_ms() == kDonateWindowMs);
        l5.add_dev_time(kDonateWindowMs);
        check("frais 5 % : part de temps dev 5 %", !l5.due() && l5.effective_percent() > 4.999 &&
              l5.effective_percent() < 5.001);

        // Fenetre interrompue : la dette restante est reportee, pas perdue.
        DonateLedger li(1);
        li.add_user_time(99ULL * 60ULL * 1000ULL);
        li.add_dev_time(20000);
        check("frais : fenetre interrompue -> dette restante 40 s",
              li.debt_ms() == 40000 && li.paid_ms() == 20000 && !li.due());
        for (int i = 0; i < 20 * 60; ++i) li.add_user_time(1000); // 20 min -> +12 s environ
        check("frais : la dette restante se cumule avec la nouvelle", li.debt_ms() == 40000 + 12121);

        // Meme avec des ticks de 50 ms (boucle principale), la comptabilite reste exacte.
        DonateLedger lt(1);
        for (int i = 0; i < 99 * 60 * 20; ++i) lt.add_user_time(50);
        check("frais 1 % : ticks de 50 ms exacts", lt.due() && lt.debt_ms() == kDonateWindowMs);

        // Plafond de dette (longue panne du pool de frais).
        DonateLedger lcap(1);
        for (int i = 0; i < 2000; ++i) lcap.add_user_time(60ULL * 1000ULL);
        check("frais : dette plafonnee", lcap.debt_ms() == kDonateMaxDebtMs);
    }

    std::printf("%s\n", failures == 0 ? "Tests protocole : OK" : "Tests protocole : ECHEC");
    return failures == 0 ? 0 : 1;
}

} // namespace epz
