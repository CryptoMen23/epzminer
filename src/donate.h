#pragma once

#include "core.h"

namespace epz {

// Frais de developpement d'EPZminer : 1 % du temps de minage par defaut.
// Le principe est celui de XMRig : le mineur consacre une petite fraction de son
// temps de hachage au projet, sur une connexion separee, sans toucher aux partages
// ni aux statistiques de l'utilisateur.

constexpr int kDonateDefaultLevel = 1;
constexpr int kDonateMinLevel = 1;
constexpr int kDonateMaxLevel = 50;

// Duree visee d'une fenetre de frais et duree maximale avant report de la dette.
constexpr u64 kDonateWindowMs = 60ULL * 1000ULL;
constexpr u64 kDonateMaxWindowMs = 2ULL * 60ULL * 1000ULL;
// Plafond de la dette accumulee (evite une fenetre geante apres une longue panne du pool de frais).
constexpr u64 kDonateMaxDebtMs = 10ULL * 60ULL * 1000ULL;
// Sans job de frais disponible pendant cette duree, la fenetre est interrompue
// et le minage utilisateur reprend (la dette restante est reportee).
constexpr u64 kDonateStallTimeoutMs = 15ULL * 1000ULL;

// Portefeuilles publics du projet, utilises uniquement pendant les fenetres de frais.
// (Adresses de reception uniquement ; le pool utilise est celui configure par l'utilisateur.)
extern const char *const kDevEpicWallet;
extern const char *const kDevZmrWallet;

const char *dev_wallet_for(Source src);
int clamp_donate_level(int level);

// Comptabilite pure des frais (testable hors ligne, sans reseau) :
//   - le temps de minage utilisateur genere une dette de level/(100-level) par ms ;
//   - le temps de minage consacre au developpeur rembourse cette dette ;
//   - une fenetre demarre quand la dette atteint kDonateWindowMs.
// Sur la duree, la part de temps dev vaut exactement level %.
class DonateLedger {
public:
    explicit DonateLedger(int level_percent = kDonateDefaultLevel);

    int level() const { return level_; }
    void add_user_time(u64 ms);
    void add_dev_time(u64 ms);

    bool due() const { return debt_ms_ >= kDonateWindowMs; }
    u64 debt_ms() const { return debt_ms_; }
    u64 paid_ms() const { return paid_ms_; }
    u64 user_ms() const { return user_ms_; }
    u64 windows() const { return windows_; }
    void note_window() { ++windows_; }
    double effective_percent() const;

private:
    int level_ = kDonateDefaultLevel;
    u64 debt_ms_ = 0;
    u64 paid_ms_ = 0;
    u64 user_ms_ = 0;
    u64 windows_ = 0;
    u64 accrue_rem_ = 0; // reste de la division level/(100-level), pour une comptabilite exacte
};

} // namespace epz
