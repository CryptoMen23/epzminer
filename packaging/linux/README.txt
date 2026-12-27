EPZminer 1.0.2 pour Linux - mineur CPU original Epic Cash (rx/epic) + Zecnero (rx/zecnero2)
==========================================================================================

Archive Linux : epzminer-1.0.2-linux.tar.gz (dossier epzminer-1.0.2/ a l'interieur)
Depot et releases : https://github.com/CryptoMen23/epzminer

EPZminer est un mineur CPU original (C++17) qui mine :
  - Epic Cash  sur les blocs RandomX  (rx/epic, pool EPIC principal) ;
  - Zecnero    sur les creneaux libres (rx/zecnero2, repli quand Epic Cash est sur un
               bloc ProgPoW/Cuckoo), ou seul si aucun pool EPIC n'est configure.
Le pool EPIC est le pool principal ; le pool Zecnero sert de repli pendant les blocs
non-RandomX d'Epic Cash. Les deux connexions restent ouvertes en permanence.

Frais de developpement : 1 % du temps de minage (defaut, comme XMRig ; reglable avec
--donate-level N, de 1 a 50, --no-donate/--no-fee ignores). Aucun partage utilisateur
n'est dirige vers un tiers : pendant environ 1 min toutes les 99 min, le mineur mine
pour le projet sur une connexion separee, avec le portefeuille du projet, vers le meme
pool que celui configure par l'utilisateur. Journal module "frais", statistiques
utilisateur inchangees.

Contenu de l'archive
---------------------
  epzminer                binaire du mineur (x86-64, Linux)
  libepzminer_rxepic.so   moteur RandomX rx/epic (Epic Cash, RandomX v1.2.1)
  libepzminer_rxzmr.so    moteur RandomX rx/zecnero2 (RandomX v2.0.1 + sel Zecnero)
  README.txt              ce fichier
  LICENSE                 licence MIT d'EPZminer
  THIRD_PARTY_NOTICES.txt licences des composants tiers (RandomX BSD-3, vecteurs Zecnero)
  source/                 code source complet (make -j && make test)

Prerequis
---------
  * Linux x86-64, processeur avec AES-NI recommande (RandomX JIT).
  * Les binaires fournis sont compiles sur Ubuntu 24.04 : glibc >= 2.38 requise
    (Ubuntu 24.04+, Debian 13+, Fedora 39+...). Sur une distribution plus ancienne
    (Ubuntu 22.04, Debian 12...), recompiler depuis source/ (make -j) ou lancer
    l'archive dans un conteneur recent.
  * Les deux fichiers .so doivent rester dans le meme dossier que le binaire epzminer
    (ou etre indiques par --lib-dir <dossier>).
  * OpenSSL (libssl) est charge dynamiquement et uniquement pour TLS ; non requis
    pour stratum+tcp.
  * Droits root et /dev/cpu/N/msr pour le prereglage MSR AMD Zen 1-5 (facultatif ;
    --randomx-wrmsr=0 pour le desactiver). Hugepages 2 Mo facultatifs (repli classique
    automatique ; --no-huge-pages pour les desactiver).
  * Memoire : ~2,2 Go par moteur RandomX actif (cache 256 Mo + dataset 2,1 Go) ; en
    double EPIC + Zecnero, compter ~4,5 a 4,8 Go et ~2432 pages de 2 Mo si les deux
    datasets sont en hugepages.

Demarrage rapide
----------------
  tar -xzf epzminer-1.0.2-linux.tar.gz
  cd epzminer-1.0.2
  ./epzminer --help              # options
  ./epzminer --version
  ./epzminer --self-test         # verifie RandomX (rx/epic + vecteurs officiels rx/zecnero2)
  ./epzminer --benchmark --benchmark-algo rx/zecnero2 --benchmark-time 30

Exemples de minage
------------------

A) Zecnero seul (rx/zecnero2), pool officiel :
  ./epzminer -o stratum.zecnero.org:3333 -a rx/zecnero2 \
             -u 'nu1znk0r...<votre_adresse>.<worker>' -p x \
             -t 16 --api-port 4444

  * Le pool attend "portefeuille.worker" (ex. nu1...24-7950x).
  * Port 3334 sur stratum.zecnero.org : TLS active automatiquement avec le certificat
    officiel epingle (ou utiliser stratum+ssl://stratum.zecnero.org:3334).

B) Epic Cash seul (rx/epic) :
  ./epzminer -o eu.epic.iniaku.my.id:3333 -a rx/epic \
             -u 'esZPrcq...@epicbox.stackwallet.com.<worker>' -p x \
             -t 24 --api-port 4444

  * Portefeuille du pool EPIC : adresse complete suffixee par .worker
    (ex. esZ...@epicbox.stackwallet.com.31-7950x).

C) EPIC + Zecnero (double minage : EPIC RandomX, repli Zecnero) :
  ./epzminer -o eu.epic.iniaku.my.id:3333 -a rx/epic \
             -u 'esZPrcq...@epicbox.stackwallet.com.<worker>' -p x \
             -o stratum.zecnero.org:3333 -a rx/zecnero2 \
             -u 'nu1znk0r...<votre_adresse>.<worker>' -p x \
             -t 16 --api-port 4444

  * EPZminer classe le pool EPIC en principal et le pool Zecnero en repli, quel que
    soit l'ordre des arguments. Reduire -t de quelques threads par rapport au profil
    simple est conseille (le dataset du second moteur occupe de la memoire).

Threads et affinite
-------------------
  * Par defaut (-t absent) : threads automatiques calques sur le cache L3 comme XMRig
    (2 Mo de cache L3 par thread et par domaine : 24 threads sur un 3900X, 32 sur un
    5950X / 7950X). L'affinite place d'abord les coeurs physiques de chaque CCD, puis
    les freres SMT.
  * -t N est un maximum, plafonne a cette recommandation ; --threads-force autorise a
    la depasser (SMT complet, utile en double minage).
  * --cpu-max-threads-hint N (1-100) : pourcentage de la recommandation si -t absent.
  * --cpu-affinity 0 : desactive l'affinite.

Options principales
--------------------
  -o, --url, --pool <hote:port>   Ajoute un pool (stratum+tcp://, stratum+ssl:// ou hote:port).
  -a, --algo <algo>               rx/epic ou rx/zecnero2 (deduit du portefeuille / de l'hote).
  -u, --user <portefeuille>       Portefeuille / identifiant du pool courant.
  -p, --pass <pass>               Mot de passe du pool courant (defaut : x).
  -t, --threads <N>               Nombre maximal de threads de minage (defaut : auto).
  --threads-force                 Autorise -t au-dela de la recommandation.
  --donate-level N                Frais de developpement en % du temps de minage
                                  (defaut 1, min 1, max 50 ; --no-donate/--no-fee ignores).
  --tls / --tls-fingerprint <hex> TLS et epinglage SHA-256 du certificat (64 hex).
  --api-port <N>                  API locale 127.0.0.1:N + tableau de bord HTML (/).
  --log-file <fichier>            Copie le journal dans un fichier (stdout conserve).
  --debug, -v                     Journal detaille (messages du pool inclus).
  --no-color                      Pas de couleurs ANSI.
  --randomx-wrmsr[=0]             Prereglage MSR AMD Zen 1-5 (defaut actif ; 0 = desactive).
  --randomx-no-rdmsr              Ne pas restaurer les MSR d'origine a l'arret.
  --randomx-init <N>              Threads d'initialisation du dataset (defaut : auto).
  --huge-pages / --no-huge-pages  Active/desactive les hugepages (defaut : actif).
  --dry-run                       Affiche la configuration et quitte sans miner.
  --rig-id <id>                   Identifiant de rig envoye au pool ZMR.

API locale et tableau de bord
-----------------------------
  --api-port 4444 (l'API n'ecoute que sur 127.0.0.1) :
    GET http://127.0.0.1:4444/          -> tableau de bord HTML autonome (rafraichi toutes les 2 s)
    GET http://127.0.0.1:4444/1/summary -> JSON compatible XMRig/mmpOS + bloc "epzminer"
  Le bloc "epzminer" donne : threads/recommandation, MSR, etat des pools EPIC/ZMR,
  tours, statistiques par piece, et frais de developpement (epzminer.donate).
  Le tableau de bord affiche debit, piece active, job, partages par piece, tours,
  etat des pools, datasets/hugepages, MSR et etat des frais.

Journal (extraits)
------------------
  [...]  about    EPZminer 1.0.2 - mineur CPU original (Epic Cash rx/epic + Zecnero rx/zecnero2)
  [...]  cpu      24 threads (recommande 24 pour 12 coeurs / 24 CPU logiques), affinite oui, hugepages activees, initialisation dataset auto
  [...]  net      stratum.zecnero.org:3333 : connecte (login ZMR OK, session ...)
  [...]  miner    speed 10s/60s/15m 720.4 685.8 685.8 H/s max 729.7 H/s
  [...]  cpu      accepted (1/0) diff 526.99K (214 ms) [ZMR]
  [...]  frais    debut de la fenetre de frais de developpement (1 %) : ZMR rx/zecnero2, dette 60 s
  [...]  frais    accepted (1/0) diff 400.30K (231 ms) [ZMR]
  [...]  frais    fin de la fenetre de frais (dette payee) : 60 s payees, dette restante 0 s

Service systemd (exemple)
-------------------------
  Creer /etc/systemd/system/epzminer.service (adapter le dossier, l'utilisateur et les
  arguments ; les MSR necessitent root ou l'acces a /dev/cpu/N/msr) :

  [Unit]
  Description=EPZminer (Epic Cash rx/epic + Zecnero rx/zecnero2)
  After=network-online.target
  Wants=network-online.target

  [Service]
  User=root
  WorkingDirectory=/opt/epzminer
  ExecStart=/opt/epzminer/epzminer -o eu.epic.iniaku.my.id:3333 -a rx/epic -u esZ...@epicbox.stackwallet.com.rig1 -p x -o stratum.zecnero.org:3333 -a rx/zecnero2 -u nu1....rig1 -p x -t 16 --api-port 4444
  Restart=always
  RestartSec=5
  Nice=-5

  [Install]
  WantedBy=multi-user.target

  systemctl daemon-reload && systemctl enable --now epzminer

Compilation depuis les sources
------------------------------
  cd source && make -j$(nproc) && make test
  (prerequis : g++, make ; le script scripts/build_randomx.sh reconstruit les deux
  bibliotheques RandomX depuis third_party/.)

Licence
-------
  MIT (voir LICENSE). Composants tiers : RandomX v1.2.1 et v2.0.1 (BSD-3-Clause, avec un
  patch local de l'allocateur pour les pages transparentes 2 Mo), vecteurs de test
  Zecnero (MIT/Apache-2.0) - voir THIRD_PARTY_NOTICES.txt et source/third_party/.
