EPZminer 1.0.2 pour mmpOS - mineur CPU original Epic Cash (rx/epic) + Zecnero (rx/zecnero2)
=============================================================================================

EPZminer est un mineur CPU original (C++17) qui mine :
  - Epic Cash  sur les blocs RandomX  (rx/epic, pool EPIC principal) ;
  - Zecnero    sur les creneaux libres (rx/zecnero2, repli quand Epic Cash est sur un
               bloc ProgPoW/Cuckoo), ou seul si aucun pool EPIC n'est configure.

Le code du mineur (CLI, protocole stratum EPIC et Zecnero, ordonnanceur EPIC/ZMR,
threads de minage, API HTTP locale, tableau de bord, journal) est original.
Aucun code de XMRig, Rabid Miner ou d'un autre mineur n'est utilise ni copie.

Moteurs de preuve de travail (bibliotheques officielles, BSD-3, chargees isolement
par dlopen RTLD_LOCAL) :
  libepzminer_rxepic.so   rx/epic     RandomX v1.2.1 + configuration Epic Cash
                                      (RandomWOW + cles AES Epic)
  libepzminer_rxzmr.so    rx/zecnero2 RandomX v2.0.1 (commit aaafe713) + sel Argon2d
                                      Zecnero "ZecneroRX\x01" (spec Zecnero 5.4.1)
Le hash compare a la cible pour Zecnero est le commitment Blake2b-256(blob 140 octets
|| hash RandomX v2) ; le submit envoie result = commitment, commitment = hash v2 brut,
algo = rx/zecnero2, nonce = octets 108..111 du blob (little-endian), exactement le
dialecte du pool officiel stratum.zecnero.org. rx/zecnero (v1 testnet) et rx/0 sont
refuses proprement.

Frais de developpement : 1 % du temps de minage (voir "Frais de developpement (1.0.2)").
Aucun partage de l'utilisateur n'est dirige vers un tiers : pendant environ 1 min toutes
les 99 min, le mineur mine pour le projet sur une connexion separee, avec le portefeuille
du projet, vers le meme pool que celui configure par l'utilisateur.

Contenu du paquet
-----------------
  epzminer                binaire du mineur
  libepzminer_rxepic.so   moteur RandomX rx/epic (Epic Cash)
  libepzminer_rxzmr.so    moteur RandomX rx/zecnero2 (Zecnero)
  mmp-external.conf       configuration mmpOS
  mmp-stats.sh            statistiques pour le tableau de bord mmpOS
  mmp-launch.sh,
  mmp-launcher.sh         lancement alternatif (executent ./epzminer "$@")
  README.txt              ce fichier
  LICENSE                 licence MIT d'EPZminer
  THIRD_PARTY_NOTICES.txt licences RandomX (BSD-3), vecteurs Zecnero (MIT/Apache-2.0)
  source/                 code source complet (src/, Makefile, scripts/, third_party/)
  L'empreinte SHA-256 de l'archive accompagne le fichier .tar.gz.
  Un paquet HiveOS distinct (epzminer-1.0.2-hiveos.tar.gz, scripts h-manifest.conf,
  h-config.sh, h-run.sh, h-stats.sh) est publie a cote de ce paquet mmpOS :
  voir packaging/hiveos/README.txt dans le code source.

Optimisations de debit (1.0.1)
------------------------------
  * Threads automatiques : comme XMRig, 2 Mo de cache L3 par thread de minage RandomX et par
    domaine L3 (CCX/CCD). Sur un 3900X (4 domaines de 16 Mo, 3 coeurs) : 24 threads ; sur un
    5950X, 7945HX ou 7950X (2 domaines de 32 Mo) : 32 threads ; sur un 7950X3D : 32 threads.
    L'affinite place d'abord les coeurs physiques de chaque CCD, puis les freres SMT.
    -t N est un maximum, plafonne a cette recommandation : un profil mmpOS qui garde
    "-t 32" (ou "-t 24") fonctionne donc au mieux sans modification. --threads-force
    autorise a depasser la recommandation.
  * MSR AMD par generation, avec les valeurs de XMRig :
      Zen 1 / Zen 2 (famille 0x17)  -> preset ryzen_17h
      Zen 3 (famille 0x19 hors Zen 4) -> preset ryzen_19h
      Zen 4 (modeles 0x61 / 0x75)   -> preset ryzen_19h_zen4
      Zen 5 (famille 0x1A)          -> preset ryzen_1Ah_zen5
    Le journal indique le preset et le CPU (ex. "preset MSR AMD zen1-2 (ryzen_17h) applique
    (famille 0x17 modele 0x71)"). Necessite root et /dev/cpu/N/msr ; valeurs d'origine
    restaurees a l'arret propre (--randomx-no-rdmsr pour les conserver).
  * Scratchpads RandomX (2 Mo par thread) en pages transparentes de 2 Mo (THP, mmap aligne
    2 Mo + MADV_HUGEPAGE) : ils ne consomment pas le pool hugetlb et gardent la vitesse des
    grandes pages. Un cache ou dataset qui n'a pas obtenu de hugepage explicite (ex. second
    moteur quand le pool hugetlb est juste) passe aussi en THP au lieu de pages de 4 Ko.
  * Voir le tableau de bord (ligne "Reglage MSR") et /1/summary : epzminer.threads,
    threads_recommended, threads_requested, msr.applied, msr.preset, msr.cpu.

Frais de developpement (1.0.2)
------------------------------
  * 1 % du temps de minage par defaut, comme XMRig ; reglable avec --donate-level N
    (minimum 1, maximum 50). --no-donate / --no-fee sont acceptes mais ignores
    (avertissement). Le code est sous licence MIT : chacun peut le modifier.
  * Comptabilite : chaque seconde de minage utilisateur credite 1/99 s de dette de frais.
    Une fenetre de 60 s demarre quand la dette atteint 60 s (environ 1 min toutes les
    99 min de minage) ; la dette restante est reportee si la fenetre est interrompue
    (pool de frais indisponible). Aucun frais quand le mineur ne mine pas.
  * Pendant la fenetre : connexion separee vers le meme pool que celui de l'utilisateur
    pour la piece concernee (meme hote, port, TLS), avec le portefeuille du projet :
      EPIC    esZPrcqMTYSzbNiWZBX6y5jtLChE4Au8kUmiphgFi398UbP81Lym@epicbox.stackwallet.com
      Zecnero nu1znk0r67cdn6av35nnn5nefftcama2dtexmexcr8e8nfuvlq72rrjg8vs83mml9smfyxq04kxyagm02d0859d74c5hput4643uys4u9d7
    Les jobs et partages de frais sont separes : journal module "frais", statistiques
    utilisateur inchangees, compteurs dedies dans l'API (epzminer.donate).
  * Journal :
      ... frais    debut de la fenetre de frais de developpement (1 %) : ZMR rx/zecnero2, dette 60 s
      ... frais    accepted (1/0) diff 400.30K (231 ms) [ZMR]
      ... frais    fin de la fenetre de frais (dette payee) : 60 s payees, dette restante 0 s

Fonctionnement
--------------
  * Connexion permanente aux deux pools (EPIC et Zecnero), reconnexion automatique
    avec delai progressif (1 s, 2 s, 4 s ... 30 s), keepalive TCP.
  * Bloc EPIC RandomX -> minage rx/epic (pool principal).
    Bloc EPIC d'un autre algorithme (ProgPoW / Cuckoo) -> bascule immediate sur le
    pool Zecnero (rx/zecnero2), puis retour a EPIC au bloc RandomX suivant.
  * Le dataset rx/zecnero2 est garde pret en arriere-plan, celui d'EPIC est prechauffe
    avec la graine d'epoque recue dans chaque job EPIC.
  * Pipeline RandomX officiel (hash_first / hash_next), partages envoyes immediatement
    (tube de reveil), nonces par blocs de 64.
  * Hugepages 2 Mo tentees (cache et dataset) puis repli automatique sur la memoire
    classique ; si le dataset ne peut pas etre alloue, mode lent (cache seule) avec
    avertissement clair dans le journal.
  * MSR AMD Ryzen Zen 4/5 (prereglage RandomX) appliques si root et /dev/cpu/N/msr
    accessible ; restaures a l'arret propre (--randomx-no-rdmsr pour les conserver).
  * Liaison muette : reconnexion apres 50 s sans donnee cote EPIC, 240 s cote ZECNERO.

Profil mmpOS conseille - deux pools (EPIC + Zecnero)
----------------------------------------------------
  Miner (URL du custom miner) : ce paquet .tar.gz
  Coin / Algorithme            : EPIC / rx/epic (ou "custom" avec -a rx/epic)
  Pool URL (EPIC)              : <pool EPIC, ex. eu.epic.iniaku.my.id:3333>
  Wallet (EPIC)                : <votre portefeuille EPIC>
  Password (EPIC)              : x
  Extra config arguments       : -o stratum.zecnero.org:3333 -a rx/zecnero2 -u <adresse nu1...> -p x

  mmpOS lance alors :
    ./epzminer --coin EPIC --pool <pool EPIC> --user <portefeuille EPIC>
               --password x --api-port <port> -o stratum.zecnero.org:3333
               -a rx/zecnero2 -u <adresse nu1...> -p x
  EPZminer classe le pool EPIC en principal (rx/epic) et le pool Zecnero en repli
  (rx/zecnero2), quel que soit l'ordre des arguments. Pour ajouter des threads :
  "-t 32" dans les arguments supplementaires (par defaut : tous les CPU en ligne).

Profil mmpOS - Zecnero seul
---------------------------
  Miner (URL du custom miner) : ce paquet .tar.gz
  Pool URL                      : stratum.zecnero.org:3333
  Wallet                        : <adresse unifiee nu1...>
  Password                      : x
  Extra config arguments        : -a rx/zecnero2 --api-port 4444
  (Sans champ algo, l'adresse commencant par nu1 et l'hote zecnero suffisent a choisir
  rx/zecnero2 ; -a rx/zecnero2 est recommande.)

  Ligne de commande directe (le premier mot doit etre ./epzminer, sans sudo ni cd) :
    ./epzminer -o stratum.zecnero.org:3333 -u nu1... -a rx/zecnero2 -p x -t 16 --api-port 4444

TLS et empreinte du certificat
------------------------------
  Le pool officiel Zecnero recommande le port 3334 en TLS avec certificat epingle :
    ./epzminer -o stratum.zecnero.org:3334 -u nu1... -a rx/zecnero2
  Pour stratum.zecnero.org, le port 3334 active TLS tout seul et l'empreinte officielle
  du certificat (7b9008238d300004c54c1aa4652eaeca6a75263f0bbc0fb37216f329b5fbeb19)
  est epinglee par defaut ; une autre empreinte est refusee. Avec un autre pool TLS :
    --tls --tls-fingerprint <sha256 hex 64>
  --tls sans empreinte accepte n'importe quel certificat (comme les autres mineurs).

Memoire et hugepages
--------------------
  Chaque moteur RandomX utilise 256 Mo de cache + 2080 Mio de dataset = 1168 pages
  de 2 Mo, plus 2 Mo de scratchpad par thread. Deux pools (EPIC + Zecnero) demandent
  donc environ 4,8 Go de RAM et ~2432 pages de 2 Mo pour etre entierement en
  hugepages ; avec moins de pages (ex. 2368), un des deux datasets passe en pages
  transparentes 2 Mo (THP) depuis 1.0.1 : le minage fonctionne et garde un bon debit.
  Les scratchpads de threads sont eux aussi en THP (mmap aligne 2 Mo + MADV_HUGEPAGE)
  et ne consomment pas le pool hugetlb. Exemple : sysctl -w vm.nr_hugepages=2432 (racine).

Journal (compatible mmp-stats.sh et outils du parc)
---------------------------------------------------
  Les lignes utiles gardent le format des mineurs du parc :
    [AAAA-MM-JJ HH:MM:SS.mmm]  miner    speed 10s/60s/15m 19.80 19.80 19.80 kH/s max 19.89 kH/s
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      accepted (12/0) diff 41.96K (38 ms) [EPIC]
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      accepted (3/0) diff 402.04K (236 ms) [ZMR]
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      rejected (3/1) diff 5.21K (41 ms) "Low difficulty share" [ZMR]
    [AAAA-MM-JJ HH:MM:SS.mmm]  net      new job from stratum.zecnero.org:3333 diff 300.00K algo rx/zecnero2 height 15718
    [AAAA-MM-JJ HH:MM:SS.mmm]  net      new job from <pool EPIC> diff 500.00K algo rx/epic height 123456
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      bascule EPIC -> ZMR (repli) : bloc EPIC progpow (non-RandomX), rx/zecnero2, diff 300.00K, pool stratum.zecnero.org:3333
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      bascule ZMR -> EPIC : bloc RandomX hauteur 123457, rx/epic, diff 500.00K, pool <pool EPIC>
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      [CPU] [AAAA-MM-JJ HH:MM:SS.mmm] Epic RandomX turn hauteur 123457, rx/epic, diff 500.00K
    [AAAA-MM-JJ HH:MM:SS.mmm]  cpu      [CPU] [AAAA-MM-JJ HH:MM:SS.mmm] Zecnero turn bloc EPIC progpow, repli ZMR rx/zecnero2, diff 300.00K

API locale et tableau de bord
-----------------------------
  --api-port 4444 (ou --http-port / --api-enable) active l'API sur 127.0.0.1 uniquement :
    GET http://127.0.0.1:4444/          -> tableau de bord HTML local (EPZminer, EPIC/ZECNERO)
    GET http://127.0.0.1:4444/1/summary -> JSON compatible XMRig/mmpOS + bloc "epzminer"
  Le tableau de bord (autonome, rafraichi toutes les 2 s) affiche debit, piece active,
  job, partages par piece, tours EPIC/Zecnero, etat des deux pools, datasets/hugepages,
  et l'etat des frais de developpement (niveau, fenetre en cours, temps paye, partages).
  Le bloc epzminer.donate de /1/summary donne level, active, source, debt_ms, paid_ms,
  user_ms, windows, accepted, rejected, epic_wallet, zmr_wallet.

Diagnostic
----------
  ./epzminer --version
  ./epzminer --no-color --self-test   (rx/epic + 6 vecteurs officiels rx/zecnero2 + protocole + frais)
  ./epzminer --no-color --dry-run -o stratum.zecnero.org:3333 -u nu1... -a rx/zecnero2
  ./epzminer --benchmark --benchmark-algo rx/zecnero2 --benchmark-time 10

Limites connues
---------------
  * Linux x86-64 uniquement (les bibliotheques .so sont chargees par dlopen).
  * Pas de version graphique, pas de Windows, pas de pool privee.
  * MSR : necessite root et le module msr ; sans cela le minage continue normalement.
  * Hugepages 1 Go non gerees ; depuis 1.0.0 : pas de 1GB pages (--randomx-1gb-pages ignore).
  * Zecnero : seul rx/zecnero2 (mainnet) est mine ; rx/zecnero (v1 testnet) est refuse.
  * Frais de developpement : 1 % du temps de minage depuis 1.0.2 (minimum 1 % avec
    --donate-level ; --no-fee ignore).
