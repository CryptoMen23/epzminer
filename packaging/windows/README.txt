EPZminer 1.0.2 pour Windows x64 - mineur CPU original Epic Cash (rx/epic) + Zecnero (rx/zecnero2)
====================================================================================================

Archive Windows : epzminer-1.0.2-windows-x64.zip (dossier epzminer-1.0.2/ a l'interieur)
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
  epzminer.exe            binaire du mineur (x86-64, Windows)
  libepzminer_rxepic.dll  moteur RandomX rx/epic (Epic Cash, RandomX v1.2.1)
  libepzminer_rxzmr.dll   moteur RandomX rx/zecnero2 (RandomX v2.0.1 + sel Zecnero)
  libssl-4-x64.dll        OpenSSL 4.1.1 (TLS stratum+ssl, Apache-2.0)
  libcrypto-4-x64.dll     OpenSSL 4.1.1 (dependance de libssl)
  openssl-LICENSE.txt     licence Apache-2.0 d'OpenSSL
  README.txt              ce fichier
  LICENSE                 licence MIT d'EPZminer
  THIRD_PARTY_NOTICES.txt licences des composants tiers (RandomX BSD-3, vecteurs Zecnero)
  source/                 code source complet (scripts/build_windows.sh, make test...)

Prerequis
---------
  * Windows 10 ou 11 x64 (Windows 7/8.1 x64 fonctionnent aussi en principe : WSAPoll
    et GetLogicalProcessorInformationEx sont disponibles depuis Vista/7).
  * Processeur x86-64 avec AES-NI recommande (RandomX JIT). SSE4.1/AVX2 utilises
    automatiquement pour Argon2 selon le CPU.
  * Aucune runtime Visual C++ ni .NET a installer : epzminer.exe et les DLL RandomX
    lient statiquement la runtime GCC/winpthreads. Seules les DLL systeme
    (KERNEL32, msvcrt, WS2_32) sont requises.
  * Garder epzminer.exe, libepzminer_rxepic.dll et libepzminer_rxzmr.dll dans le meme
    dossier (ou indiquer --lib-dir <dossier>). Les DLL OpenSSL sont optionnelles :
    sans elles, stratum+tcp fonctionne et stratum+ssl affiche une erreur claire.
  * Memoire : ~2,2 Go par moteur RandomX actif (cache 256 Mo + dataset 2,1 Go) ; en
    double EPIC + Zecnero, compter ~4,5 a 4,8 Go. Les hugepages 2 Mo necessitent le
    privilege SeLockMemoryPrivilege (compte administrateur ou strategie locale) ; un
    repli automatique sur la memoire classique a lieu sinon.
  * Le prereglage MSR AMD Zen 1-5 n'est pas disponible sous Windows (acces materiel
    via pilote noyau uniquement) : le mineur le signale et continue normalement.
  * L'archive n'est pas signee : Windows SmartScreen ou l'antivirus peut afficher un
    avertissement au premier lancement (choisir "Informations complementaires" ->
    "Executer quand meme", ou verifier l'empreinte SHA-256 publiee avec l'archive).

Demarrage rapide (PowerShell ou cmd)
------------------------------------
  Expand-Archive .\epzminer-1.0.2-windows-x64.zip -DestinationPath .
  cd .\epzminer-1.0.2
  .\epzminer.exe --help                 # options
  .\epzminer.exe --version
  .\epzminer.exe --self-test            # verifie RandomX (rx/epic + vecteurs officiels rx/zecnero2)
  .\epzminer.exe --benchmark --benchmark-algo rx/zecnero2 --benchmark-time 30

  Verifier l'empreinte de l'archive (PowerShell) :
    Get-FileHash .\epzminer-1.0.2-windows-x64.zip -Algorithm SHA256
    comparer avec epzminer-1.0.2-windows-x64.zip.sha256

Exemples de minage
------------------

A) Zecnero seul (rx/zecnero2), pool officiel :
  .\epzminer.exe -o stratum.zecnero.org:3333 -a rx/zecnero2 ^
                 -u "nu1znk0r...<votre_adresse>.<worker>" -p x ^
                 -t 16 --api-port 4444

  (sous PowerShell : remplacer ^ par ` ou mettre la commande sur une seule ligne)

  * Le pool attend "portefeuille.worker" (ex. nu1...24-7950x).
  * Port 3334 sur stratum.zecnero.org : TLS active automatiquement avec le certificat
    officiel epingle (DLL OpenSSL incluses), ou utiliser stratum+ssl://stratum.zecnero.org:3334.

B) Epic Cash seul (rx/epic) :
  .\epzminer.exe -o eu.epic.iniaku.my.id:3333 -a rx/epic ^
                 -u "esZPrcq...@epicbox.stackwallet.com.<worker>" -p x ^
                 -t 24 --api-port 4444

  * Portefeuille du pool EPIC : adresse complete suffixee par .worker
    (ex. esZ...@epicbox.stackwallet.com.31-7950x).

C) EPIC + Zecnero (double minage : EPIC RandomX, repli Zecnero) :
  .\epzminer.exe -o eu.epic.iniaku.my.id:3333 -a rx/epic ^
                 -u "esZPrcq...@epicbox.stackwallet.com.<worker>" -p x ^
                 -o stratum.zecnero.org:3333 -a rx/zecnero2 ^
                 -u "nu1znk0r...<votre_adresse>.<worker>" -p x ^
                 -t 16 --api-port 4444

  * EPZminer classe le pool EPIC en principal et le pool Zecnero en repli, quel que
    soit l'ordre des arguments. Reduire -t de quelques threads par rapport au profil
    simple est conseille (le dataset du second moteur occupe de la memoire).

Threads et affinite
-------------------
  * Par defaut (-t absent) : threads automatiques calques sur le cache L3 comme XMRig
    (2 Mo de cache L3 par thread, formule (L3 + 1 Mo) / 2 Mo, soit 32 threads sur un
    5950X / 7950X, 16 sur un 7800X3D). Les coeurs physiques sont places en premier,
    puis les freres SMT (Windows : GetLogicalProcessorInformationEx).
  * -t N est un maximum, plafonne a cette recommandation ; --threads-force autorise a
    la depasser (SMT complet, utile en double minage).
  * --cpu-max-threads-hint N (1-100) : pourcentage de la recommandation si -t absent.
  * --cpu-affinity 0 : desactive l'affinite (par defaut : affinite par thread via
    SetThreadAffinityMask, dans la limite du groupe de processeurs 0, soit 64 CPU).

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
  --log-file <fichier>            Copie le journal dans un fichier (console conservee).
  --debug, -v                     Journal detaille (messages du pool inclus).
  --no-color                      Pas de couleurs ANSI.
  --randomx-wrmsr[=0]             Sans effet sous Windows (non disponible, journalise).
  --randomx-init <N>              Threads d'initialisation du dataset (defaut : auto).
  --huge-pages / --no-huge-pages  Active/desactive les hugepages (defaut : actif).
  --dry-run                       Affiche la configuration et quitte sans miner.
  --rig-id <id>                   Identifiant de rig envoye au pool ZMR.

API locale et tableau de bord
-----------------------------
  --api-port 4444 (l'API n'ecoute que sur 127.0.0.1) :
    ouvrir http://127.0.0.1:4444/ dans le navigateur -> tableau de bord HTML autonome
    GET http://127.0.0.1:4444/1/summary -> JSON compatible XMRig/mmpOS + bloc "epzminer"
  Le bloc "epzminer" donne : threads/recommandation, etat des pools EPIC/ZMR, tours,
  statistiques par piece, et frais de developpement (epzminer.donate).
  Si le port 4444 est deja utilise, choisir un autre port (--api-port 4445).

Journal (extraits)
------------------
  [...]  about    EPZminer 1.0.2 - mineur CPU original (Epic Cash rx/epic + Zecnero rx/zecnero2)
  [...]  cpu      32 threads (recommande 32 pour 16 coeurs / 32 CPU logiques), affinite oui, hugepages activees, initialisation dataset auto
  [...]  net      EU.epic.iniaku.my.id:3333 : connecte (login EPIC OK, ...)
  [...]  miner    speed 10s/60s/15m 8.10 8.24 8.20 kH/s max 8.42 kH/s
  [...]  frais    debut de la fenetre de frais de developpement (1 %) : EPIC rx/epic, dette 60 s
  [...]  frais    accepted (1/0) diff 400.30K (231 ms) [EPIC]
  [...]  frais    fin de la fenetre de frais (dette payee) : 60 s payees, dette restante 0 s

Lancer au demarrage de Windows (Planificateur de taches)
---------------------------------------------------------
  1. Creer un fichier lancer.cmd dans le dossier d'EPZminer, par exemple :
       @echo off
       cd /d "%~dp0"
       epzminer.exe -o eu.epic.iniaku.my.id:3333 -a rx/epic -u "esZ...@epicbox.stackwallet.com.rig1" -p x -o stratum.zecnero.org:3333 -a rx/zecnero2 -u "nu1....rig1" -p x -t 16 --api-port 4444 --log-file epzminer.log
     (une seule ligne, sans les ^ ; remplacer les portefeuilles par les votres)
  2. Planificateur de taches -> Creer une tache de base -> "Au demarrage de
     l'ordinateur" -> "Demarrer un programme" -> choisir lancer.cmd ->
     cocher "Executer meme si l'utilisateur est connecte ou non".
  3. Pour des hugepages 2 Mo : lancer la tache avec "Executer avec les privileges
     les plus eleves" (administrateur) et accorder SeLockMemoryPrivilege au compte
     (secpol.msc -> Strategies locales -> Attribution des droits utilisateur ->
     Verrouiller des pages en memoire). Sinon le repli classique est automatique.

  Arret propre : Ctrl+C dans la console, ou fermer la fenetre (le mineur sauvegarde
  et arrete ses threads ; sous Windows aucun pilote MSR n'est charge).

Compilation depuis les sources
------------------------------
  Les sources sont fournies dans source/ (meme arbre que le depot). La compilation
  croisee depuis Linux produit exactement l'archive officielle :
    sudo apt install g++-mingw-w64-x86-64-posix zip unzip
    cd source && make windows && make package-windows
  (les cibles equivalentes sont scripts/build_windows.sh et scripts/package-windows.sh ;
  scripts/build_randomx_windows.sh reconstruit les deux DLL RandomX depuis
  third_party/ avec MinGW-w64, et le paquet embarque OpenSSL 4.x depuis MSYS2).
  Sous Windows natif, utiliser MSYS2 (pacman -S mingw-w64-x86_64-gcc make zip) puis
  adapter les noms de compilateurs (MINGW_CXX / MINGW_CC) ou compiler avec le
  scripts/build_windows.sh de MSYS2.

Limites connues
---------------
  * Windows uniquement x64 ; pas de version ARM64 pour l'instant.
  * MSR AMD non applique sous Windows (pas de /dev/cpu/N/msr) ; gain eventuel de
    quelques pourcents sur Ryzen, uniquement via pilote tiers non fourni.
  * Affinite limitee au groupe de processeurs 0 (64 CPU logiques) : sur les machines
    a plus de 64 CPU logiques, les threads restent dans le premier groupe.
  * Le paquet Windows n'est pas signe (pas de certificat de signature de code).
  * mmpOS et HiveOS sont des systemes Linux : utiliser les paquets dedies
    (epzminer-1.0.2-mmpos.tar.gz, epzminer-1.0.2-hiveos.tar.gz).

Licence
-------
  MIT (voir LICENSE). Composants tiers : RandomX v1.2.1 et v2.0.1 (BSD-3-Clause,
  patch local de l'allocateur Linux uniquement ; sous Windows l'allocateur d'origine
  est utilise), vecteurs de test Zecnero (MIT/Apache-2.0), OpenSSL 4.1.1 (Apache-2.0,
  DLL redistribuees sous Windows) - voir THIRD_PARTY_NOTICES.txt et source/third_party/.
