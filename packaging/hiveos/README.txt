EPZminer 1.0.2 pour HiveOS - mineur personnalise (Epic Cash rx/epic + Zecnero rx/zecnero2)
==============================================================================================

Archive HiveOS : epzminer-1.0.2-hiveos.tar.gz (dossier epzminer-1.0.2/ a l'interieur)
Installation URL : https://github.com/CryptoMen23/epzminer/releases/download/v1.0.2/epzminer-1.0.2-hiveos.tar.gz

Nommage HiveOS : HiveOS deduit le nom du mineur et sa version du nom de l'archive en
coupant au dernier "-" (nom = prefixe, version = dernier segment). Avec
epzminer-1.0.2-hiveos.tar.gz, HiveOS utilise donc le nom de mineur "epzminer-1.0.2"
(et non "epzminer") et decompresse l'archive dans /hive/miners/custom/epzminer-1.0.2/.
Le nom du mineur est rempli automatiquement a partir de l'URL : le laisser tel quel.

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
  epzminer                binaire du mineur
  libepzminer_rxepic.so   moteur RandomX rx/epic (Epic Cash)
  libepzminer_rxzmr.so    moteur RandomX rx/zecnero2 (Zecnero)
  h-manifest.conf         manifeste HiveOS (nom, version, chemins)
  h-config.sh             flight sheet -> arguments du mineur
  h-run.sh                lancement du mineur + copie du journal
  h-stats.sh              hashrate et partages pour le tableau de bord HiveOS
  README.txt              ce fichier
  LICENSE                 licence MIT d'EPZminer
  THIRD_PARTY_NOTICES.txt licences des composants tiers (RandomX BSD-3, vecteurs Zecnero)
  source/                 code source complet (make -j && make test)

Installation dans HiveOS
------------------------
  1. HiveOS -> Miners -> Ajouter un mineur personnalise (Custom miner).
  2. Nom du mineur : epzminer-1.0.2  (rempli automatiquement a partir de l'URL ; ne pas
     mettre "epzminer" seul : HiveOS repondrait "Custom miner name should be epzminer-1.0.2")
     URL d'installation : https://github.com/CryptoMen23/epzminer/releases/download/v1.0.2/epzminer-1.0.2-hiveos.tar.gz
     (HiveOS telecharge l'archive et la decompresse dans /hive/miners/custom/epzminer-1.0.2.)
  3. Creer une flight sheet avec le mineur "epzminer-1.0.2" (Custom) :
       Wallet and worker template : portefeuille + .%WORKER_NAME%
       Pool URL                   : hote:port du pool
       Pass                       : x (ou le mot de passe du pool)
       Extra config arguments     : options EPZminer (voir ci-dessous)
  4. Appliquer la flight sheet. L'agent lance h-run.sh, qui appelle h-config.sh puis
     ./epzminer avec les arguments generes. Le journal est dans
     /var/log/miner/epzminer/epzminer.log (commande HiveOS : miner log).

Profils de flight sheet
-----------------------

A) Zecnero seul (rx/zecnero2)
   Wallet and worker template : nu1znk0r...<votre adresse>.<%WORKER_NAME%>
   Pool URL                   : stratum.zecnero.org:3333
   Pass                       : x
   Extra config arguments     : -t 24
   Remarques :
     - port 3334 sur stratum.zecnero.org : TLS active automatiquement avec le certificat
       officiel epingle (ou mettre stratum+ssl://stratum.zecnero.org:3334) ;
     - le pool Zecnero attend "portefeuille.worker" : le "." avant %WORKER_NAME% est
       recommande ;
     - l'algorithme rx/zecnero2 est deduit de l'adresse nu1... ou du nom zecnero.

B) Epic Cash seul (rx/epic)
   Wallet and worker template : esZPrcq...@epicbox.stackwallet.com.%WORKER_NAME%
   Pool URL                   : eu.epic.iniaku.my.id:3333
   Pass                       : x
   Extra config arguments     : -t 24
   Remarques :
     - portefeuille du pool EPIC : adresse complete suffixee par .worker
       (ex. esZ...@epicbox.stackwallet.com.31-7950x) ; %WORKER_NAME% est remplace par
       le nom du worker HiveOS ;
     - l'algorithme rx/epic est deduit du portefeuille (@epicbox) ou de l'hote (epic).

C) EPIC + Zecnero (double minage : EPIC RandomX, repli Zecnero)
   HiveOS ne propose qu'un seul pool dans la flight sheet : mettre le pool EPIC dans
   les champs principaux et declarer le pool Zecnero dans les arguments supplementaires.
   Wallet and worker template : esZPrcq...@epicbox.stackwallet.com.%WORKER_NAME%
   Pool URL                   : eu.epic.iniaku.my.id:3333
   Pass                       : x
   Extra config arguments     :
     -o stratum.zecnero.org:3333 -a rx/zecnero2 -u nu1znk0r...<votre adresse>.%WORKER_NAME% -p x -t 16
   Remarques :
     - remplacer l'adresse nu1... par la votre (elle est ici pour l'exemple) ;
     - %WORKER_NAME% est aussi remplace dans les arguments supplementaires ;
     - deux threads de moins que votre nombre de threads total sont conseilles pour
       le profil double (dataset RandomX des deux moteurs : ~4,8 Go de memoire et
       ~2432 pages de 2 Mo ; voir la section memoire de packaging/README.txt) ;
     - le pool Zecnero doit etre un pool rx/zecnero2 (stratum.zecnero.org:3333).

Options utiles (Extra config arguments)
---------------------------------------
  -t N                        nombre maximal de threads (defaut : auto, calcule sur le
                              cache L3, 2 Mo par thread ; -t N est plafonne a cette
                              recommandation)
  --threads-force             autorise -t N au-dela de la recommandation (SMT complet)
  --cpu-max-threads-hint N    pourcentage de la recommandation (1-100) si -t absent
  --donate-level N            frais de developpement en % du temps de minage (defaut 1,
                              minimum 1, maximum 50)
  --api-port N                port de l'API locale (defaut HiveOS : 4444 ; 0 pour
                              desactiver l'API, h-stats.sh lit alors le journal)
  --randomx-wrmsr=0           desactive le prereglage MSR AMD Zen 1-5
  --no-huge-pages             desactive les hugepages
  --debug                     journal detaille (messages du pool inclus)
  --rig-id <id>               identifiant de rig envoye au pool ZMR

Statistiques HiveOS (h-stats.sh)
--------------------------------
  * Source principale : l'API locale du mineur (http://127.0.0.1:<port>/1/summary),
    port lu dans la ligne de commande du processus epzminer. h-config.sh ajoute
    --api-port 4444 par defaut si aucun port d'API n'est indique.
  * Repli automatique sur le journal /var/log/miner/epzminer/epzminer.log si l'API
    est desactivee (--api-port 0) ou injoignable (hashrate de la ligne
    "speed 10s/60s/15m", partages "cpu accepted", algorithme, uptime).
  * Le hashrate et les partages affiches sont ceux de l'utilisateur ; les partages
    des fenetres de frais de developpement (module "frais" dans le journal, bloc
    epzminer.donate de l'API) ne sont pas comptes.
  * Le tableau de bord HiveOS affiche le hashrate (H/s et kH/s), les partages
    acceptes/rejetes, la version et la temperature CPU si la commande cpu-temp
    de HiveOS est disponible.

Journal (extraits)
------------------
  [2026-12-27 22:35:39.656]  frais    debut de la fenetre de frais de developpement (1 %) : ZMR rx/zecnero2, dette 60 s
  [2026-12-27 22:35:43.194]  frais    accepted (1/0) diff 400.30K (231 ms) [ZMR]
  [2026-12-27 22:36:39.700]  frais    fin de la fenetre de frais (dette payee) : 60 s payees, dette restante 0 s
  [2026-12-27 22:36:49.197]  miner    speed 10s/60s/15m 596.2 596.2 596.2 H/s max 596.2 H/s
  [2026-12-27 22:36:50.000]  cpu      accepted (1/0) diff 400.30K (231 ms) [ZMR]

Mise a jour
-----------
  La nouvelle version a pour archive epzminer-<nouvelle_version>-hiveos.tar.gz et pour
  nom de mineur HiveOS "epzminer-<nouvelle_version>" (ex. epzminer-1.0.3) : reappliquer
  l'installation avec la nouvelle URL puis selectionner le nouveau mineur dans la
  flight sheet (l'ancien dossier /hive/miners/custom/epzminer-1.0.2 peut etre supprime).
  La configuration (epzminer.conf) est regeneree a chaque demarrage depuis la flight sheet.

Test rapide hors HiveOS (meme machine, sans agent)
---------------------------------------------------
  mkdir -p /tmp/hiveos-test && tar -C /tmp/hiveos-test -xzf epzminer-1.0.2-hiveos.tar.gz
  cd /tmp/hiveos-test/epzminer-1.0.2
  export CUSTOM_CONFIG_FILENAME=/tmp/hiveos-test/epzminer.conf
  CUSTOM_URL=stratum.zecnero.org:3333 \
  CUSTOM_TEMPLATE='nu1...votre_adresse.rig01' \
  CUSTOM_PASS=x CUSTOM_USER_CONFIG='-t 2 --threads-force --randomx-wrmsr=0' \
  bash h-config.sh
  mapfile -t ARGS < /tmp/hiveos-test/epzminer.conf
  ./epzminer "${ARGS[@]}"
  # statistiques : curl -s http://127.0.0.1:4444/1/summary
  # Sous HiveOS, h-config.sh ecrit /hive/miners/custom/epzminer-1.0.2/epzminer.conf,
  # h-run.sh lance le mineur et h-stats.sh est appele par l'agent.

Licence
-------
  MIT (voir LICENSE). Composants tiers : RandomX v1.2.1 et v2.0.1 (BSD-3-Clause, avec un
  patch local de l'allocateur pour les pages transparentes 2 Mo), vecteurs de test
  Zecnero (MIT/Apache-2.0) - voir THIRD_PARTY_NOTICES.txt et source/third_party/.
