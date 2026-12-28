# EPZminer

[![Release](https://img.shields.io/github/v/release/CryptoMen23/epzminer)](https://github.com/CryptoMen23/epzminer/releases)
![Téléchargements](https://img.shields.io/github/downloads/CryptoMen23/epzminer/total)
![Licence](https://img.shields.io/github/license/CryptoMen23/epzminer)
![Plateformes](https://img.shields.io/badge/plateformes-Linux%20%7C%20HiveOS%20%7C%20mmpOS%20%7C%20Windows-blue)

Mineur CPU original (C++17) pour **Epic Cash** (`rx/epic`) et **Zecnero** (`rx/zecnero2`).
Quand Epic Cash est sur un bloc RandomX, EPZminer mine EPIC ; quand le bloc Epic Cash
est en ProgPoW/Cuckoo, il bascule immédiatement sur Zecnero (repli). Sans pool EPIC
configuré, il mine Zecnero seul.

Le code du mineur (CLI, stratum EPIC et Zecnero, ordonnanceur, threads, API, tableau de
bord, journal) est original : aucun code de XMRig, Rabid Miner ou autre mineur n'est
utilisé. Les moteurs PoW sont les bibliothèques RandomX officielles (BSD-3), compilées
isolément et chargées par `dlopen` :

| Bibliothèque (Linux / Windows) | Algorithme | Base |
|---|---|---|
| `libepzminer_rxepic.so` / `.dll` | `rx/epic` | RandomX v1.2.1 + configuration Epic Cash |
| `libepzminer_rxzmr.so` / `.dll` | `rx/zecnero2` | RandomX v2.0.1 + sel Argon2d `ZecneroRX\x01` |

Frais de développement : **1 % du temps de minage** (voir [Frais de développement](#frais-de-développement-1-)).

Dépôt : <https://github.com/CryptoMen23/epzminer> — licence MIT (voir `LICENSE`).

## Performances (1.0.1)

- **Threads automatiques** : EPZminer calcule le nombre de threads comme XMRig, à partir du
  cache L3 (2 Mo par thread de minage RandomX, par domaine L3/CCX) : 24 threads sur un
  3900X (4 CCX de 3 cœurs à 16 Mo), 32 sur un 5950X, 7945HX ou 7950X. L'affinité place
  d'abord un thread par cœur physique dans chaque CCD, puis les frères SMT si le cache L3
  le permet. `-t N` est un maximum, plafonné à cette recommandation (ce qui permet de
  garder `-t 32` dans un profil mmpOS sans pénaliser un 3900X) ; `--threads-force` autorise
  à dépasser la recommandation.
- **MSR AMD par génération** : preset `ryzen_17h` (Zen 1/2, familles 0x17), `ryzen_19h`
  (Zen 3), `ryzen_19h_zen4` (Zen 4, modèles 0x61/0x75) et `ryzen_1Ah_zen5` (Zen 5), avec
  les valeurs de XMRig. Nécessite root et `/dev/cpu/N/msr` ; valeurs d'origine restaurées à
  l'arrêt. `--randomx-wrmsr=0` désactive.
- **Scratchpads en pages de 2 Mo** : les allocations RandomX de 2 Mo et plus (scratchpad
  de chaque thread, et cache/dataset lorsque les hugepages explicites manquent) passent
  par `mmap` aligné sur 2 Mo + `MADV_HUGEPAGE` (pages transparentes du noyau, THP). Les
  scratchpads ne puisent donc pas dans le pool hugetlb, et un dataset qui n'a pas eu de
  hugepage (ex. second moteur sur un pool juste) est quand même en pages de 2 Mo.

## Moteur Zecnero (rx/zecnero2)

- Entrée hachée : en-tête de **140 octets** ; nonce sur les octets **108..111** (4 octets),
  extra-nonce du pool dans les octets 112..139.
- `hash = RandomX_v2(blob)` (sel `ZecneroRX\x01`) ; `commitment = Blake2b-256(blob || hash)`.
- La valeur comparée à la cible est le **commitment** (8 derniers octets en little-endian,
  même règle que le stratum XMRig/Zecnero).
- `submit` : `result` = commitment, `commitment` = hash v2 brut, `algo` = `rx/zecnero2`,
  `nonce` = 4 octets hex, `id` = session.
- `login` : `algo: ["rx/zecnero2"]`, `extensions` gérées (`algo`, `keepalive`).
- `rx/zecnero` (v1, testnet) et `rx/0` sont refusés proprement.
- TLS : épinglage SHA-256 du certificat (`--tls-fingerprint`) ; pour
  `stratum.zecnero.org`, le port 3334 active TLS et épingle l'empreinte officielle
  `7b9008238d300004c54c1aa4652eaeca6a75263f0bbc0fb37216f329b5fbeb19` par défaut.

## Frais de développement (1 %)

EPZminer reverse **1 % de son temps de minage** au développement du projet, sur le principe
de XMRig. C'est un temps de hachage, pas un prélèvement sur les partages de l'utilisateur :

- **Comptabilité** : chaque seconde de minage pour l'utilisateur crédite 1/99 s de dette de
  frais (soit exactement 1 % sur la durée). Une fenêtre de frais de 60 s démarre quand la
  dette atteint 60 s, c'est-à-dire après environ 99 min de minage utilisateur, puis la dette
  est remboursée seconde par seconde. Si la fenêtre est interrompue (pool de frais coupé,
  plus de job disponible), la dette restante est reportée à la fenêtre suivante. La dette est
  plafonnée à 10 min et une fenêtre à 2 min. Aucun frais n'est compté quand le mineur ne
  mine pas (pool indisponible, pas de job).
- **Connexion de frais** : pendant la fenêtre, le mineur ouvre une connexion séparée vers
  le même pool que celui configuré par l'utilisateur pour la pièce concernée (même hôte,
  même port, même TLS), mais avec le portefeuille du projet. Les jobs et partages de frais
  sont isolés : files dédiées, journal avec le module `frais`, statistiques utilisateur
  inchangées (les partages de frais sont comptés à part dans `epzminer.donate`).
- **Portefeuilles du projet** :
  - Epic Cash : `esZPrcqMTYSzbNiWZBX6y5jtLChE4Au8kUmiphgFi398UbP81Lym@epicbox.stackwallet.com`
  - Zecnero : `nu1znk0r67cdn6av35nnn5nefftcama2dtexmexcr8e8nfuvlq72rrjg8vs83mml9smfyxq04kxyagm02d0859d74c5hput4643uys4u9d7`
- **Réglage** : `--donate-level N` fixe le pourcentage (défaut 1, minimum 1, maximum 50).
  `--no-donate` / `--no-fee` sont acceptés pour la compatibilité des lanceurs mais ignorés
  (avertissement) : le minimum est 1 %. Le code étant sous licence MIT, chacun reste libre
  de le modifier.
- **Transparence** : le journal indique le début et la fin de chaque fenêtre, ainsi que les
  partages de frais (`frais accepted …`). L'API expose `epzminer.donate` et le tableau de
  bord affiche l'état des frais.

## Compilation

```bash
make -j8          # build/epzminer + libepzminer_rxepic.so + libepzminer_rxzmr.so
make test         # auto-test RandomX (rx/epic + vecteurs officiels rx/zecnero2) + protocole + frais
make package      # dist/epzminer-1.0.2-{mmpos,hiveos,linux}.tar.gz + .sha256
# Windows x64 (compilation croisée MinGW-w64) :
make windows        # build/win64/epzminer.exe + les deux DLL RandomX
make package-windows  # dist/epzminer-1.0.2-windows-x64.zip + .sha256
```

Prérequis : Linux x86-64, g++ (C++17), make. Pas de dépendance de compilation hors
libdl/pthread ; OpenSSL (libssl) est chargé dynamiquement, uniquement pour TLS.
Pour Windows : MinGW-w64 (`sudo apt install g++-mingw-w64-x86-64-posix zip unzip`) ;
si le préfixe n'est pas dans le `PATH`, indiquer `MINGW_PATH=/chemin/vers/bin` (ou
`MINGW_CXX`/`MINGW_CC`). Les scripts sont `scripts/build_windows.sh`,
`scripts/build_randomx_windows.sh` et `scripts/package-windows.sh` ; le code partagé
Linux/Windows passe par `src/platform_posix.cpp` / `src/platform_win.cpp`.

## Utilisation

Zecnero seul (pool officiel) :

```bash
./build/epzminer -o stratum.zecnero.org:3333 -u nu1… -a rx/zecnero2 -p x -t 16 --api-port 4444
```

EPIC + Zecnero (EPIC principal, Zecnero en repli) :

```bash
./build/epzminer -o <pool EPIC>:3333 -a rx/epic -u <portefeuille EPIC> -p x \
                 -o stratum.zecnero.org:3333 -a rx/zecnero2 -u nu1… -p x \
                 -t 32 --api-port 4444
```

Zecnero en TLS (port 3334, certificat officiel épinglé automatiquement) :

```bash
./build/epzminer -o stratum.zecnero.org:3334 -u nu1… -a rx/zecnero2
```

Autres options : `--tls-fingerprint <hex64>`, `--coin EPIC|ZECNERO`, `--rig-id`, `-t`,
`--threads-force`, `--cpu-max-threads-hint`, `--cpu-affinity`, `--huge-pages`/`--no-huge-pages`,
`--randomx-init`, `--randomx-wrmsr[=0]`, `--randomx-no-rdmsr`, `--api-port`, `--log-file`,
`--debug`, `--dry-run`, `--self-test`, `--benchmark [--benchmark-algo rx/epic|rx/zecnero2]`,
`--lib-dir`, `--donate-level <N>` (frais de développement : défaut 1, minimum 1, maximum 50).

## API locale et tableau de bord

`--api-port 4444` (ou `--http-port`, `--api-enable`) expose sur `127.0.0.1` uniquement :

- `GET /` : tableau de bord HTML autonome (thème sombre, français, rafraîchi toutes les
  2 s) : débit, pièce active, job, partages par pièce, tours EPIC/Zecnero, état des
  deux pools, datasets/hugepages, système ;
- `GET /1/summary` : JSON compatible XMRig/mmpOS (`hashrate`, `results`, `connection`,
  `mode` = `epic+zecnero`/`epic`/`zecnero`) + bloc `epzminer` :
  - `epzminer.threads`, `threads_recommended`, `threads_requested` ; `epzminer.msr`
    (`applied`, `preset`, `cpu`) ;
  - `epzminer.active` : source, algo, pool, job, hauteur, difficulté, âge ;
  - `epzminer.epic` / `epzminer.zmr` : pool, connexion, hauteur/diff, dataset prêt,
    mode (`full`/`light`), hugepages, initialisation, graine ;
  - `epzminer.stats.{epic,zmr}.{accepted,rejected}` ;
  - `epzminer.turns.{switches,epic_ms,zmr_ms,last_switch_age_ms}` ;
  - `epzminer.active.dev` (job de frais en cours) et `epzminer.donate` : `level`, `min_level`,
    `max_level`, `active`, `source`, `debt_ms`, `paid_ms`, `user_ms`, `windows`, `accepted`,
    `rejected`, `epic_wallet`, `zmr_wallet`. Les partages de frais ne sont pas comptés dans
    `results` ni dans `epzminer.stats`.

## Journal

Format identique aux outils du parc (mmp-stats.sh, FarmPilot) :

```
[2026-12-25 20:39:17.141]  miner    speed 10s/60s/15m 2.45 2.45 2.45 kH/s max 2.48 kH/s
[2026-12-25 20:41:08.749]  cpu      accepted (1/0) diff 1.29M (234 ms) [ZMR]
[2026-12-25 20:38:37.786]  cpu      bascule ZMR -> EPIC : bloc RandomX hauteur 1002, rx/epic, diff 1.20K, pool 127.0.0.1:17001
[2026-12-25 20:38:15.753]  cpu      bascule EPIC -> ZMR (repli) : bloc EPIC progpow (non-RandomX), rx/zecnero2, diff 1.20K, pool 127.0.0.1:17002
[2026-12-25 20:38:37.786]  cpu      [CPU] [2026-12-25 20:38:37.786] Epic RandomX turn hauteur 1002, rx/epic, diff 1.20K
[2026-12-25 20:38:15.753]  cpu      [CPU] [2026-12-25 20:38:15.753] Zecnero turn bloc EPIC progpow, repli ZMR rx/zecnero2, diff 1.20K
```

## Paquet mmpOS

`make package` produit `dist/epzminer-1.0.2-mmpos.tar.gz` (+ `.sha256`) :
`epzminer`, les deux `.so`, `mmp-external.conf`, `mmp-stats.sh`, `mmp-launch.sh`,
`mmp-launcher.sh`, `README.txt`, `LICENSE`, `THIRD_PARTY_NOTICES.txt` et `source/`.
La ligne de commande mmpOS commence par `./epzminer` (sans `sudo` ni `cd`).
Voir `packaging/README.txt` pour les profils mmpOS (deux pools ou Zecnero seul),
la mémoire/hugepages (~4,8 Go et ~2432 pages de 2 Mo pour les deux moteurs) et les limites.

## Paquet Linux

`make package` produit aussi `dist/epzminer-1.0.2-linux.tar.gz` (+ `.sha256`) : archive
générique Linux (x86-64) avec `epzminer`, les deux `.so`, `README.txt` (démarrage rapide,
exemples Zecnero seul / EPIC seul / EPIC + Zecnero, options, API, exemple de service
systemd, compilation), `LICENSE`, `THIRD_PARTY_NOTICES.txt` et `source/`.

```bash
tar -xzf epzminer-1.0.2-linux.tar.gz
cd epzminer-1.0.2
./epzminer -o stratum.zecnero.org:3333 -a rx/zecnero2 \
           -u 'nu1...<votre_adresse>.<worker>' -p x -t 16 --api-port 4444
```

Les deux `.so` doivent rester à côté du binaire (ou être indiqués par `--lib-dir`).
Binaires précompilés sur Ubuntu 24.04 : glibc ≥ 2.38 requise (recompiler depuis `source/`
sur une distribution plus ancienne). Voir `packaging/linux/README.txt` pour le détail.

## Paquet HiveOS

`make package` produit aussi `dist/epzminer-1.0.2-hiveos.tar.gz` (+ `.sha256`), l'archive
de mineur personnalisé HiveOS : `epzminer`, les deux `.so`, `h-manifest.conf`,
`h-config.sh`, `h-run.sh`, `h-stats.sh`, `README.txt`, `LICENSE`,
`THIRD_PARTY_NOTICES.txt` et `source/`.

- **Nommage** : HiveOS coupe le nom de l'archive au dernier `-` pour en déduire le nom
  du mineur et sa version. `epzminer-1.0.2-hiveos.tar.gz` donne donc le nom de mineur
  **`epzminer-1.0.2`** et un dossier interne `epzminer-1.0.2/` (un suffixe après la version
  casserait l'installation automatique : HiveOS exige un dossier `epzminer-<version>/`
  et que le nom saisi corresponde).
- **Installation** : HiveOS → Miners → mineur personnalisé, nom `epzminer-1.0.2`
  (rempli depuis l'URL), URL d'installation
  `https://github.com/CryptoMen23/epzminer/releases/download/v1.0.2/epzminer-1.0.2-hiveos.tar.gz`.
- **Flight sheet** : `Wallet and worker template` (le `%WORKER_NAME%` est remplacé),
  `Pool URL`, `Pass`, et `Extra config arguments` pour les options (`-t N`,
  `--donate-level N`, `--api-port N`, ou un second pool
  `-o stratum.zecnero.org:3333 -a rx/zecnero2 -u nu1...%WORKER_NAME% -p x` pour
  EPIC + Zecnero). L'algorithme est déduit du portefeuille / de l'URL.
- **Statistiques** : `h-stats.sh` lit l'API locale (port 4444 ajouté par défaut par
  `h-config.sh`, ou celui de `--api-port N`), avec repli sur le journal
  `/var/log/miner/epzminer/epzminer.log`. Les partages et le hashrate sont ceux de
  l'utilisateur (les partages de frais ne sont pas comptés).
- Détails et exemples de profils : `packaging/hiveos/README.txt`.

## Paquet Windows

`make windows && make package-windows` produit `dist/epzminer-1.0.2-windows-x64.zip`
(+ `.sha256`) : `epzminer.exe`, `libepzminer_rxepic.dll`, `libepzminer_rxzmr.dll`,
`libssl-4-x64.dll` et `libcrypto-4-x64.dll` (OpenSSL 4.1.1, TCP + TLS), `README.txt`,
`LICENSE`, `THIRD_PARTY_NOTICES.txt`, `openssl-LICENSE.txt` et `source/`.

```powershell
Expand-Archive .\epzminer-1.0.2-windows-x64.zip -DestinationPath .
cd .\epzminer-1.0.2
.\epzminer.exe --self-test
.\epzminer.exe -o stratum.zecnero.org:3333 -a rx/zecnero2 `
               -u "nu1...<votre_adresse>.<worker>" -p x -t 16 --api-port 4444
```

- Windows 10/11 x64 ; aucune runtime Visual C++ à installer (exe et DLL RandomX liés
  statiquement à GCC/winpthreads, seules les DLL système KERNEL32/msvcrt/WS2_32 sont
  requises). Garder les DLL à côté de `epzminer.exe` (ou `--lib-dir <dossier>`).
- TLS (port 3334, `stratum+ssl://`) via les DLL OpenSSL 4 fournies, chargées
  dynamiquement ; sans elles, `stratum+tcp` reste utilisable.
- Threads automatiques et affinité via `GetLogicalProcessorInformationEx`/SetThreadAffinityMask
  (groupe processeur 0, 64 CPU logiques max) ; hugepages 2 Mo si `SeLockMemoryPrivilege`,
  sinon repli automatique sur la mémoire classique.
- MSR AMD non disponible sous Windows (pas d'accès `/dev/cpu/N/msr` sans pilote noyau) :
  le journal l'indique et le minage continue. Voir `packaging/windows/README.txt`.

## Journal (nouvelles lignes 1.0.1)

```
[2026-12-25 20:10:15.019]  cpu      24 threads (recommande 24 pour 12 coeurs / 24 CPU logiques), affinite oui, hugepages activees, initialisation dataset auto
[2026-12-25 20:10:15.019]  msr      preset MSR AMD zen1-2 (ryzen_17h) applique (famille 0x17 modele 0x71) : 96 registre(s) modifies sur 24 CPU logiques (0 erreur(s))
[2026-12-25 20:10:15.019]  msr      preset MSR AMD zen3 (ryzen_19h) applique (famille 0x19 modele 0x21) : 128 registre(s) modifies sur 32 CPU logiques (0 erreur(s))
```

## Tests

- Paquets Linux / HiveOS : archive Linux extraite et testée (`--self-test`, `--dry-run`,
  minage réel) ; intégration HiveOS : `h-config.sh` (profils Zecnero seul, EPIC seul, EPIC + Zecnero,
  `%WORKER_NAME%`, `--api-port` par défaut), `h-run.sh` (lecture sans `eval`,
  journal `/var/log/miner/epzminer/epzminer.log`) et `h-stats.sh` (API /1/summary,
  repli sans jq et repli journal) testés localement ; `--self-test` :
  `rx/epic` (vecteur historique) + 6 vecteurs officiels `rx/zecnero2`
  (`third_party/zecnero/vectors-v2.json`) — hash **et** commitment, en `calculate_hash`
  et dans le pipeline `first/next` ; tests protocole (jobs EPIC/ZMR, refus des
  algorithmes/taille de blob invalides, cible, JSON, submit).
- Test de bout en bout effectué hors ligne avec faux pools EPIC + ZMR (bascules
  EPIC → ZMR → EPIC, partages routés par pièce, commitments revérifiés avec la
  bibliothèque RandomX v2) et avec le pool officiel `stratum.zecnero.org:3333`
  (partages acceptés, 0 rejet), y compris TLS 3334 avec empreinte épinglée.
- 1.0.1 : mesure locale sur Xeon 14 cœurs/28 threads (sans hugepages) : allocateur THP
  +34 % (4,07 → 5,47 kH/s en rx/epic, 14 threads), `--self-test` et test combiné
  EPIC+ZMR (44 partages EPIC + 57 ZMR acceptés, 0 rejet) OK.
- 1.0.2 : frais de développement 1 % (comptabilité testée dans `--self-test`, fenêtre réelle
  validée sur `stratum.zecnero.org:3333` avec `--donate-level 50` : 60 s utilisateur, 60 s
  de frais, partage de frais accepté, retour immédiat au minage utilisateur, API
  `epzminer.donate` et tableau de bord à jour).
- Windows x64 (1.0.2) : archive `epzminer-1.0.2-windows-x64.zip` validée sous Wine 9
  (couche de portabilité `src/platform_win.cpp`) : `--self-test` complet (rx/epic + 6
  vecteurs rx/zecnero2 hash/commitment), minage réel sur `stratum.zecnero.org:3333`
  (job, partage accepté) et TLS 3334 avec empreinte épinglée via OpenSSL 4, API
  `/1/summary`, affinité/topologie Windows, journal fichier.

## Statistiques GitHub et suivi

Le README affiche des badges (release, téléchargements, licence). Pour voir le détail :

```bash
make stats            # ou ./scripts/stats-github.sh [owner/repo]
```

`make stats` interroge l'API GitHub via `gh` (authentifié) et affiche : étoiles / forks /
watchers, téléchargements de chaque fichier des releases, vues et clones du dépôt
(14 derniers jours), sites référents et pages les plus consultées.

- Un compteur de téléchargement repart à zéro quand le fichier est remplacé sur la release
  (`gh release upload --clobber`).
- Vues et clones incluent les robots et GitHub ne garde que 14 jours d'historique.
- L'usage réel du mineur (pas seulement le téléchargement) se lit sur les portefeuilles de
  frais des pools : les fenêtres de frais de 1 % n'arrivent qu'après ~99 min de minage
  utilisateur, sur le pool de chaque utilisateur.

### Portefeuilles de frais sur les pools

```bash
make stats-pool       # ou ./scripts/stats-pool.sh [portefeuille_epic] [portefeuille_zmr]
```

Interroge l'API de `pool.zecnero.org` (`/api/miner/<adresse>`) et le tableau de bord de
`epic.iniaku.my.id` (`/wallet?account=<portefeuille>`) et affiche pour chaque pièce :
solde, immature, en cours, total payé, hashrate, workers et dernier paiement.

Le client de frais EPZminer se connecte avec le portefeuille seul (sans nom de worker) :
il apparaît sur les pools comme worker **`default`** (les autres workers sont les rigs
de l'utilisateur). Les frais minés sur un autre pool que ceux-ci n'apparaissent pas dans
`make stats-pool` : ils sont payés sur le même portefeuille par l'autre pool.

## Licence

MIT (voir `LICENSE`, copie dans `packaging/LICENSE`). Composants tiers : RandomX (BSD-3, avec
un patch local de l'allocateur pour les pages transparentes 2 Mo sous Linux), vecteurs Zecnero
(MIT/Apache-2.0), OpenSSL 4.1.1 (Apache-2.0, DLL redistribuées dans l'archive Windows) —
voir `packaging/THIRD_PARTY_NOTICES.txt`.

## Historique

- **1.0.2** : frais de développement 1 % du temps de minage (connexion de frais séparée sur
  le pool de l'utilisateur, portefeuilles du projet, `--donate-level` 1 à 50, statistiques
  et journal dédiés, `epzminer.donate` dans l'API et le tableau de bord) ; paquet
  HiveOS `epzminer-1.0.2-hiveos.tar.gz` (h-manifest, h-config, h-run, h-stats) et
  archive Linux générique `epzminer-1.0.2-linux.tar.gz`, en plus du paquet mmpOS.
- **1.0.1** : threads auto calqués sur le cache L3 (comme XMRig), `--threads-force`, presets
  MSR par génération Zen 1 à 5, scratchpads RandomX en pages transparentes 2 Mo (THP),
  champs `msr` et `threads_recommended` dans l'API et le tableau de bord.
- 1.0.0 : version initiale (Epic Cash `rx/epic` + Zecnero `rx/zecnero2`).
