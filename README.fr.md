# CaseoDashboard

🇬🇧 [English](README.md) | 🇫🇷 Français

Tableau de bord de voilier sur écran tactile 7" ESP32-S3, relié au réseau **NMEA2000** du bateau (instruments,
GNSS) et au bus **B&G Network** (calculateur de pilote) par une petite carte d'interface. Conçu pour le voilier
*Caséo*, qui navigue entre le Cotentin et les îles Anglo-Normandes. L'interface est en français.

![Page vent](docs/screenshots/wind.png)

## Fonctions

- **Page vent** : cadran 360° du vent apparent avec les repères d'angle du vent apparent (A) et réel (T), vitesse du
  vent apparent, TWS, température de l'eau, STW, SOG, fond, position GNSS, angle de barre (capteur de barre du pilote
  sur le B&G Network, sinon PGN NMEA2000 127245).
- **Page pilote** : mode du calculateur de pilote B&G (veille / auto, compas / vent / nav, engagement, changement de
  cap), alarme, cap, cap verrouillé et écart de cap, BTW / XTE / DTW de la route active, angle de barre. Les commandes
  (veille, auto, -10 -1 +1 +10, mode de barre) sont affichées mais désactivées : les trames de commande ne sont pas
  encore décodées (les traces console `[BG CMD]` montrent les octets bruts reçus avant chaque acquittement du pilote).
  Les canaux B&G Network décodés sont listés dans `main/bus/bgnet.h`.
- **Marées** : prochaines pleines et basses mers et hauteur actuelle pour Carteret, St Peter Port, St Helier et
  Aurigny (Braye), calculées sur l'ESP32 par synthèse harmonique (sans réseau), avec un décalage horaire commun à
  tous les ports.
- **Page tendance du vent** : vitesse du vent réel (moyenne et rafales) et direction du vent réel sur les 10 dernières
  minutes à 2 h, à partir d'un historique du vent toutes les 5 s ; tendance de la direction (droite / gauche,
  « adonne » / « refuse » pour l'amure en cours).
- **Page performance** : VMG et polaire réellement naviguée par le bateau, apprise sur les 30 dernières minutes (sans
  fichier de polaire) : VMG actuelle, efficacité par rapport à la meilleure VMG, VMC vers le waypoint actif, TWA et STW
  cibles.
- **Page mouillage** : cercle d'évitage, trace des 4 dernières heures, distance, alarme à l'écran et sur le téléphone ;
  voir [Veille au mouillage et alertes téléphone](#veille-au-mouillage-et-alertes-téléphone).
- **Statistiques de sortie** : une sortie démarre automatiquement quand le bateau s'éloigne de 100 m et se termine
  après 5 minutes dans un cercle de 30 m ; départ, durée, distance, SOG et STW moyennes / max, TWS moyen / max. La
  dernière sortie est gardée en mémoire flash.
- **Barre du haut** : flèches de page, titre (appui : page vent, double appui : réglages), heure locale (France,
  CET / CEST) réglée depuis le bus (PGN 126992, 129029, 129033, puis le récepteur GNSS de la carte s'il est
  branché, ou en dernier recours 129793 des stations de base AIS ; la source est indiquée sur les pages de diagnostic
  NMEA2000 et GNSS), voyants de liaison NMEA2000 (N2) et B&G Network (BG)
  (vert : réception, gris : pas de trafic, rouge clignotant : erreur), bouton de thème.
- **Thèmes** : sombre, soleil (clair) et nuit rouge ; réglage du rétroéclairage.
- **Mode démo** (Réglages, gardé en mémoire flash) : données simulées, pour essayer l'interface sans bateau.
- **Pages de diagnostic des bus** (Réglages → Diagnostic des bus ; retour aux réglages par le bouton ◀ Réglages ou en glissant vers le bas) :
  - **NMEA2000** : état du contrôleur CAN, adresse de ce nœud, TEC / REC, compteurs de trames, de messages,
    d'erreurs de bus et de trames perdues, les appareils du bus (adresse, modèle d'après les informations produit) et
    les PGN reçus avec leurs compteurs ; interrupteur de l'émission B&G Network → NMEA2000, avec l'état de chaque PGN
    émis ;
  - **B&G Network** : débit, parité, bits de stop et polarité RX / TX modifiables en direct (enregistrés en flash),
    compteurs de trames, d'octets et d'erreurs, état décodé du pilote, et listes des adresses sources, types de
    messages et canaux de données vus sur le bus avec leurs compteurs et dernières valeurs ; interrupteur de l'émission
    du vent, avec les trames émises et les erreurs d'émission ;
  - **GNSS** (récepteur LC76G sur le bus I2C, facultatif) : état du module, fix (2D / 3D / DGPS), position,
    altitude, SOG / COG, heure UTC, sources utilisées pour la position et l'horloge, satellites utilisés / en vue par
    constellation, HDOP / PDOP / VDOP, erreur estimée (GST), compteurs de phrases et d'erreurs, vue du ciel des
    satellites (couleur par constellation, plein quand utilisé dans le fix ; un toucher passe à la liste des
    satellites et signaux — L1 / L5, E1 / E5a, B1I / B2a... — dans les mêmes couleurs, avec élévation, azimut, SNR et utilisation dans le
    fix), et les phrases NMEA reçues.
- **Récepteur GNSS de la carte (facultatif)** : la position, la SOG et le COG en viennent quand le bus NMEA2000 n'en
  donne pas, et l'horloge quand aucune meilleure source du bus n'est entendue.
- **Passerelle entre les bus (expérimentale, coupée à chaque démarrage)** :
  - B&G Network → NMEA2000 : angle de barre (PGN 127245), mode du pilote et cap verrouillé (127237), cap compas du
    pilote (127250), données que l'ACP2 ne donne pas sur sa sortie NMEA0183. Un PGN déjà émis par un autre appareil
    n'est pas émis.
  - NMEA2000 → B&G Network : AWA, AWS, TWA, TWS et TWD (magnétique) émis comme le processeur de vent (adresse 0x05)
    toutes les 500 ms, quand le bus est libre ; chaque trame est relue : une relecture absente ou corrompue compte
    comme erreur d'émission et passe l'indicateur B&G du bandeau en erreur pendant 5 s (mode démo compris, qui émet
    le vent simulé), et l'émission s'arrête si un autre processeur de vent est entendu. Codage d'après les trames capturées de
    [pyfastnet](https://github.com/ghotihook/pyfastnet).
- Les trames B&G Network peuvent être affichées sur la console série, horodatées à la milliseconde
  (`BGNET_DEBUG_TRACES`).

| Pilote | Marées | Sortie |
|---|---|---|
| ![](docs/screenshots/pilot.png) | ![](docs/screenshots/tides.png) | ![](docs/screenshots/trip.png) |

| Tendance du vent | Performance | Mouillage |
|---|---|---|
| ![](docs/screenshots/trend.png) | ![](docs/screenshots/perf.png) | ![](docs/screenshots/anchor.png) |

| Réglages | Diagnostic NMEA2000 | Diagnostic B&G Network |
|---|---|---|
| ![](docs/screenshots/settings.png) | ![](docs/screenshots/n2k.png) | ![](docs/screenshots/bgnet.png) |

| Diagnostic GNSS |
|---|
| ![](docs/screenshots/gnss.png) |

Les captures sont rendues sur PC par `tools/host_preview` (même code LVGL, mode démo).

## Veille au mouillage et alertes téléphone

### À l'écran

- **Mouiller ici** arme la veille à la position du bateau (position de l'ancre) ; le rayon d'évitage se règle avec
  − / + (10 à 300 m, 40 m par défaut).
- La page montre un plan orienté nord autour de l'ancre : cercle d'évitage, trace des 4 dernières heures (un point
  toutes les 10 s), bateau avec son cap, distance et distance maximale à l'ancre, fond, et état de la liaison WiFi et
  des alertes téléphone.
- **Alarme** : le bateau reste hors du cercle pendant 10 s (les sauts isolés du GPS sont ignorés), ou la position est
  perdue pendant 60 s. La page mouillage s'affiche d'elle-même.
- Tant que la veille est armée, une icône d'ancre s'affiche dans le bandeau du haut sur toutes les pages : verte,
  rouge clignotante en alarme. Un appui ouvre la page mouillage.
- **Acquitter** arrête l'alarme ; elle revient si le bateau est toujours dehors 10 minutes plus tard, ou s'il ressort
  du cercle après y être revenu.
- **Lever l'ancre** (deux appuis) désarme la veille.
- L'état armé, la position de l'ancre et le rayon sont gardés en mémoire flash : la veille survit à un redémarrage.

### WiFi

- La carte se connecte en client WiFi au point d'accès du bord (routeur 4G, partage de connexion du téléphone...). Le
  nom du réseau et le mot de passe se saisissent à l'écran (Réglages → Réseau et alertes, avec une recherche des
  réseaux alentour).
- La radio ne tourne que si nécessaire : page mouillage ou page réseau affichée, ou veille armée (sur toutes les
  pages, pour qu'une alarme puisse toujours partir vers le téléphone). Elle s'éteint 10 s après avoir quitté ces
  pages, ou une fois les derniers messages envoyés (2 min au plus).

### Pushover (alarme sur le téléphone)

L'alarme passe par [Pushover](https://pushover.net) (application payante, achat unique par plateforme, essai de 30
jours).

1. Installer l'application Pushover sur le téléphone et créer un compte : la **User key** est affichée sur
   pushover.net.
2. Sur pushover.net, créer une application (*Create an Application/API Token*) : cela donne l'**API token**.
3. Sur le téléphone, connecté au même réseau que la carte, ouvrir `http://<IP de la carte>/` (l'adresse est affichée
   sur la page réseau), coller les deux clés, puis **Envoyer une alerte test**. La carte demande d'abord sur son
   écran s'il faut autoriser cette adresse (voir plus bas).

Messages envoyés :

- **Dérapage / GPS perdu** : priorité urgence, répété toutes les minutes pendant 3 heures au plus, jusqu'à
  l'acquittement dans l'application ou à l'écran, son « siren » ; distance, rayon, TWS, fond, et lien vers la carte à
  la position du bateau.
- **Veille armée** : priorité basse, sans son ; rayon, position de l'ancre et lien vers la carte.
- Acquitter ou lever l'ancre à l'écran arrête les répétitions sur le téléphone.

Sur iPhone, autoriser les **Alertes critiques** pour Pushover (Réglages iOS → Notifications → Pushover, et dans
l'application Pushover) pour que l'alarme sonne même en mode silencieux ou Ne pas déranger ; le volume des alertes
critiques se règle dans l'application Pushover.

### Page web de suivi à distance

La carte sert `http://<IP de la carte>/mouillage` : état de la veille, cercle d'évitage et trace, distance, distance
maximale, relèvement depuis l'ancre, durée depuis l'armement, fond, TWS / TWD, AWS, SOG, HDG, positions du bateau et
de l'ancre, chacune avec un lien vers la carte. Elle se rafraîchit toutes les 5 s et passe au rouge quand la carte ne répond
plus.

Chaque message Pushover se termine par deux liens vers cette page :

- **réseau local** : `http://<IP de la carte>/mouillage`, pour un téléphone sur le réseau du bord ;
- **internet** : l'adresse publique de la connexion internet du bord, obtenue avant chaque message auprès de
  [api.ipify.org](https://www.ipify.org) (gardée 10 min). Le champ **Adresse publique** de la page web des réglages la
  remplace : vide pour `http://<IP publique>`, `{ip}` est remplacé par l'IP publique (par exemple
  `http://{ip}:8080`), ou une adresse fixe (nom DNS dynamique...).

Le lien internet ne marche que si le routeur du bord redirige ce port vers la carte ; il ne marche pas derrière le NAT
d'un opérateur 4G (l'IP publique donnée par ipify n'est alors pas l'adresse WAN du routeur). La page de suivi n'a **pas
de mot de passe** : quiconque connaît l'adresse publique peut voir la position du bateau.

La page des réglages des alertes (`http://<IP de la carte>/`) n'a pas de mot de passe non plus, mais elle ne s'ouvre
qu'aux adresses autorisées : une demande depuis une adresse inconnue affiche une question sur l'écran de la carte, par
dessus n'importe quelle page, avec l'adresse et sa provenance (réseau du bord ou internet). **Autoriser** ouvre la
page à cette adresse pendant 10 minutes après sa dernière requête ; **Refuser** la bloque 2 minutes. La page du
téléphone patiente et s'ouvre d'elle-même après l'accord.

<img src="docs/screenshots/anchor_web.png" width="320" alt="Page web de suivi du mouillage">

### Sentinelle healthchecks.io

Une carte privée de courant ou plantée ne peut pas envoyer sa propre alarme. La sentinelle facultative
[healthchecks.io](https://healthchecks.io) (offre gratuite) couvre ce cas : la carte envoie un ping à un contrôle
toutes les minutes, et healthchecks.io prévient le téléphone (e-mail, intégration Pushover...) quand les pings
s'arrêtent (coupure de courant, plantage, plus d'internet).

1. Créer un contrôle : **période 1 minute**, **délai de grâce** de 2 à 5 minutes (temps avant l'alerte, pour qu'une
   courte coupure WiFi ne la déclenche pas).
2. Copier l'**URL de ping** (ou l'UUID du contrôle) et une **clé API en lecture-écriture** du projet
   (*Settings → API Access*, 32 caractères ; pas la « ping key ») dans la page web des réglages. Les valeurs erronées
   sont refusées.

Le contrôle est réactivé et pingé tant que la veille est armée, quelle que soit la page affichée ; il est mis en
pause en levant l'ancre, pour pouvoir ensuite éteindre la carte sans fausse alerte (lever l'ancre avant d'éteindre).
Les pings s'arrêtent aussi quand la tâche de veille ou
l'affichage est bloqué (aucun progrès pendant 10 s) : une carte figée est donc signalée elle aussi.

### Mode démo

En mode démo, la veille fonctionne sur la position simulée ; les messages Pushover sont envoyés aussi, avec le titre
marqué **[DÉMO]**, et la sentinelle tourne, pour essayer toute la chaîne. Une alerte de la sentinelle envoyée par
healthchecks.io n'est pas marquée.

### Secrets

Le mot de passe WiFi et les clés Pushover et healthchecks.io sont saisis à l'usage et stockés uniquement dans la
mémoire flash de la carte (NVS) ; la page web ne les réaffiche jamais en entier. Rien n'est stocké dans ce dépôt.

## Matériel

- **Waveshare ESP32-S3-Touch-LCD-7B** (écran RGB 1024 × 600, tactile GT911, extension d'E/S CH32V003,
  transceiver CAN, transceiver RS485, WiFi pour les alertes téléphone).
- **NMEA2000** : CAN H / L de la carte vers le backbone (connecteur M12 codage A : broche 2 NET-S +12 V, broche 3
  NET-C 0 V, broche 4 NET-H, broche 5 NET-L, broche 1 blindage). Les lignes CAN partagent GPIO19/20 avec le port USB
  natif : le firmware les aiguille vers le CAN avec le commutateur USB/CAN (EXIO5 de l'extension d'E/S).
- **B&G Network** (facultatif) : par la carte d'interface ci-dessous, sur les bornes RS485 A1 / B1 de la carte
  d'affichage. 11000 bauds 8O2 par défaut (Network Quad / Wind ; 28800 pour H2000 / H3000 : à régler sur la page de
  diagnostic, ou changer `BGNET_BAUD` dans `main/bus/bgnet.h`). Émission (vent seulement, voir la passerelle) sur
  GPIO6, par l'étage non inverseur de la carte d'interface : polarité TX « Normale » par défaut ; mettre
  `BGNET_TX_INVERTED` à 1 dans `main/bus/bgnet.h` pour un étage à transistor piloté directement par GPIO6.
- **GNSS** (facultatif) : module Quectel LC76G (Waveshare LC76G GNSS Module) sur le connecteur I2C de la carte
  (SDA GPIO8, SCL GPIO9, partagé avec le tactile et l'extension d'E/S ; 3,3 V). Lu à 100 kHz avec le protocole I2C
  de Quectel (adresses 0x50 / 0x54 / 0x58) ; détecté au démarrage et recherché de nouveau toutes les 5 s. Chaque
  interrogation (toutes les 200 ms, environ 25 ms) réserve le bus : un échange du tactile entre deux étapes fait
  abandonner la requête au module, qui cesse alors de remplir son tampon de sortie. Après une interrogation ratée,
  une écriture d'un octet à 0x50, 0x54 ou 0x58 débloque une requête restée à moitié faite. Le module ne répond pas
  à 400 kHz.

### Carte d'interface (CaseoDashExtension)

![Carte d'interface](hardware/Carte%20interfaces%20bg%20Nmea%20Can%20RS485.png)

Une petite carte entre les deux réseaux du bateau et la carte d'affichage, pour que l'affichage ne voie que des
signaux qu'il comprend (CAN, RS485, GPIO 3,3 V) et soit alimenté par le 12 V du bord. Projet EasyEDA Pro :
`hardware/ProPrj_CaseoDashExtension_2026-12-07.epro`.

```
  côté bateau                       carte d'interface                        carte d'affichage (7B)

  NMEA2000 ── M12 ── NET-H / NET-L ─────────────────────────────────────────► CAN H / CAN L
                     NET-S / NET-C ──┐
                                     ├─ diodes ─ cavaliers ─ fusible ─ 7805 ─► +5 V / GND
  B&G Network ────── +12 V / GND ────┘
     bornier         NET ◄─────────► LM393  comparateur 1 (réception) ──────► RS485 A1 / B1
     3 points                               comparateur 2 (émission) ◄────── GPIO6
                                            références ◄─────────────────── +3V3
```

- **NMEA2000** : connecteur de panneau M12 codage A (broche 1 blindage, 2 NET-S +12 V, 3 NET-C 0 V, 4 NET-H,
  5 NET-L). CAN H et CAN L vont directement au bornier et aux bornes CAN de la carte d'affichage (son transceiver fait
  le reste).
- **B&G Network** : bus monofilaire à collecteur ouvert (la ligne NET est tirée vers le haut par le réseau, les
  appareils la tirent vers le bas), bornier 3 points NET / +12 V / GND. Les deux comparateurs d'un LM393 (U1, alimenté
  en 5 V) l'adaptent :
  - **réception** : le comparateur 1 compare la ligne NET (entrée R7 22 kΩ, filtre C2 100 pF) à un seuil fixe
    d'environ 2,6 V tiré du 12 V du réseau lui-même (R1 4,7 kΩ / R3 1,3 kΩ), avec hystérésis (R8 220 kΩ). Sa sortie à
    collecteur ouvert attaque l'entrée RS485 A de la carte d'affichage, B étant tenue à 3,3 V (R5 10 kΩ) : le SP3485
    de la carte lit alors le B&G Network comme une ligne RS485, et le firmware le garde en réception seule (GPIO16 à
    l'état haut), il ne pilote donc jamais rien ;
  - **émission** : le comparateur 2 compare GPIO6 (rappel R6 4,7 kΩ au 3,3 V) à une référence de 1,65 V
    (R2 / R4 4,7 kΩ) : GPIO6 bas tire la ligne NET vers le bas par la sortie à collecteur ouvert, GPIO6 haut (UART au
    repos) la relâche. Non inverseur, l'UART n'est donc pas inversé.
- **Alimentation** : 12 V du backbone NMEA2000 et / ou du B&G Network, chacun par une diode Schottky (D2, D3, SS34),
  puis un fusible réarmable 500 mA (F1), une diode TVS 18 V (D1, SMBJ18A) et un régulateur à découpage K7805-1000R3
  (U2, 12 V → 5 V, 1 A) qui alimente la carte d'affichage par les bornes +5 V / GND. Le 3,3 V revient de la carte
  d'affichage pour le rappel du GPIO et la référence d'émission.
- **Cavaliers** (U5, 2 × 5 broches, sérigraphie à côté), un par paire, à choisir pour chaque installation :

  | Cavalier | Relie |
  |---|---|
  | 12V N2K | 12 V NMEA2000 (NET-S, après D2) à l'alimentation de la carte |
  | 12V BG | 12 V B&G Network (après D3) à l'alimentation de la carte |
  | Shielding | blindage M12 au 0 V NMEA2000 |
  | GND N2K | 0 V NMEA2000 (NET-C) à la masse de la carte |
  | GND BG | masse B&G Network à la masse de la carte (nécessaire pour le seuil de réception et l'émission) |

- **Bornier** vers la carte d'affichage : +5 V, GND, A, B, +3V3, GPIO, CAN H, CAN L.

## Premiers essais

Première validation à bord (décembre 2026), avec le calculateur de pilote B&G ACP2 et le backbone NMEA2000 :

| Essai | Résultat |
|---|---|
| Réception NMEA2000 : appareils et PGN listés sur la page de diagnostic, valeurs sur les pages | ✅ fonctionne |
| Réception B&G Network du calculateur de pilote ACP2 (adresse 0x12) : cap, cap verrouillé, état / mode de barre, angle de barre, alarmes | ✅ fonctionne (11000 bauds 8O2) |
| Réception B&G Network de la commande Network PILOT (adresse 0x51) | ❌ non décodée : ses trames arrivent avec des erreurs de parité ; seuls les acquittements du pilote (commande 0xFD) sont vus, les commandes du pilote restent donc désactivées |
| Émission NMEA2000 (passerelle : barre, pilote, cap) | pas encore essayée |
| Émission B&G Network (vent) | pas encore essayée |

Les émissions sont coupées à chaque démarrage et s'activent depuis les pages de diagnostic : la page NMEA2000 montre
l'état de chaque PGN émis et les erreurs d'émission, la page B&G Network les trames émises et les erreurs d'émission
(trames non relues intactes), signalées aussi par l'indicateur B&G du bandeau.

## Compilation

ESP-IDF **v6.1** (installé avec l'installeur EIM, ou à la main), cible ESP32-S3.

```bash
git clone --recurse-submodules git@github.com:caseo-creator/caseodashboard.git
cd caseodashboard
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

- `git submodule update --init` récupère la bibliothèque NMEA2000 dans un clone fait sans `--recurse-submodules`.
- LVGL 9.6 est récupéré depuis le registre de composants ESP à la première compilation (`managed_components/`, version
  figée par `dependencies.lock`) ; sa configuration est `main/lv_conf.h`.
- La console (journaux, traces des bus) est sur le port USB-C **UART** à 115200 bauds : les broches USB natives
  portent le bus CAN, il n'y a donc ni console USB-Serial-JTAG ni débogage JTAG.
- `sdkconfig.defaults` : PSRAM et flash à 120 MHz (nécessaire pour l'horloge pixel RGB de 30 MHz), tâches WiFi et
  lwIP sur le cœur 1 (LVGL et l'interruption de l'affichage restent sur le cœur 0), table de partitions dans
  `partitions.csv` (NVS, deux emplacements d'application de 3 Mo, données FAT, core dump).

### Organisation

- `main/` : l'application.
  - `main.cpp` : démarrage et tâche des bus (décodage NMEA2000 et réception B&G Network) ;
  - `board/` : support de la carte : extension d'E/S, I2C, rétroéclairage, aiguillage CAN (`lcd7b_board.*`), écran
    RGB et portage LVGL (`lvgl_port.*`), tactile GT911 (`gt911.*`), allocateur LVGL en PSRAM (`lv_mem_psram.c`) ;
  - `bus/` : `n2k_data.*` PGN NMEA2000 standard décodés en valeurs lissées avec délais d'expiration, vent réel calculé
    à partir du vent apparent et de la vitesse du bateau ; `n2k_extra.*`, `n2k_time.*` : état de la liaison,
    température de l'eau, horloge ; `n2k_stats.*`, `n2k_pgn_names.cpp`, `n2k_debug.*` : diagnostic NMEA2000 ;
    `bgnet*` : écoute du B&G Network, réglages de ligne, statistiques et émission du vent ; `bus_bridge.*` :
    passerelle B&G Network ↔ NMEA2000 ; `gnss.*` : récepteur LC76G sur le bus I2C (protocole I2C de Quectel,
    décodage NMEA) ;
  - `nav/` : données des instruments et tâche de veille (`nav_data.*` : données NMEA2000, du GNSS de la carte ou de
    démo, fusionnées à 10 Hz), prédictions de marée (`tides*`), statistiques de sortie (`trip.*`), historique du
    vent pour les pages tendance et performance (`wind_history.*`), veille au mouillage (`anchor.*`) ;
  - `net/` : liaison WiFi, messages Pushover, sentinelle healthchecks.io et page web des réglages (`net_link.*`), page
    web de suivi du mouillage (`anchor_web.*`) ;
  - `sys/` : base de temps (`sys_time.*`) et stockage NVS (`nvs_store.*`) ;
  - `ui/` : interface LVGL : `ui_core.cpp` (barre du haut, navigation entre pages, changement de thème,
    rafraîchissement), `ui_theme.cpp` (palettes, polices, styles), `ui_settings.cpp` (réglages, unités),
    `ui_widgets.cpp` (widgets communs), `ui_page_*.cpp` (un fichier par page), `ui_slide.cpp` (glissement entre pages, horizontal et vers les pages de diagnostic : deux images figées des pages, composées ligne par ligne par le portage de l'écran pendant l'envoi à la dalle, à sa cadence), `ui_debug_widgets.cpp` (parties communes des
    pages de diagnostic), polices ;
  - `lv_conf.h` : configuration LVGL.
- `components/` : `nmea2000` (bibliothèque NMEA2000, sous-module git) et `nmea2000_twai` (son pilote CAN TWAI pour
  ESP32).
- `tools/` : générateurs de polices et de données de marée, aperçu sur PC ; `docs/screenshots/`.

### Tâches

| Tâche | Cœur | Priorité | Rôle |
|---|---|---|---|
| `lvgl` | 0 | 10 | Affichage : minuteries et rendu LVGL (plus deux fils de rendu LVGL, priorité 3, sur l'un ou l'autre cœur) |
| `nav` | 1 | 6 | Toutes les 100 ms : données des instruments, veille au mouillage, sortie, historique du vent, page web du mouillage |
| `bus` | 1 | 5 | Toutes les ms : décodage NMEA2000, réception B&G Network, passerelle |
| `gnss` | 1 | 2 | Interrogation du LC76G sur le bus I2C |
| `net` | 1 | 1 | WiFi, Pushover, healthchecks.io, pages web |

- La veille au mouillage tourne dans la tâche `nav`, pas dans celle de l'affichage : un affichage occupé ou bloqué
  ne l'arrête pas. Les données partagées avec l'affichage sont protégées par un verrou (`NavLock`), et les valeurs
  NMEA2000 par un autre (`N2K::Lock`).
- Les tâches `bus`, `nav` et `lvgl` sont surveillées par le chien de garde des tâches : bloquée 10 s, la carte
  redémarre (la veille au mouillage est rétablie armée depuis la flash). Les pings healthchecks.io demandent des
  signes de vie récents de `nav` et de l'affichage.
- Un seul bus I2C est partagé par le tactile GT911 (tâche d'affichage), le récepteur LC76G (tâche `gnss`) et
  l'extension d'E/S (rétroéclairage, buzzer, aiguillage CAN), derrière un verrou. Le récepteur abandonne une
  requête quand un autre échange s'intercale entre ses étapes : une interrogation GNSS garde donc le bus pendant
  toute sa durée (en général quelques dizaines de ms, davantage s'il a un arriéré) ; le tactile ne l'attend pas et garde son dernier état.
- La RAM interne est comptée : les tampons de dessin (48 Ko) et les tampons de rebond de la dalle (60 Ko) la
  partagent avec le WiFi et le TLS (environ 40 Ko pendant une requête). La page de diagnostic Réseau affiche la
  RAM interne libre et son minimum.

### Aperçu sur PC

```bash
tools/host_preview/build.sh
```

Compile l'interface sous Linux (gcc, g++, python3-pil) avec le LVGL du firmware (`managed_components/` : lancer
d'abord une fois `idf.py build` ou `idf.py reconfigure`) et écrit un PNG par page dans `tools/host_preview/out/`.

## Prédictions de marée

- St Helier et Saint-Malo : constantes harmoniques de **TICON-3** (voir [NOTICE.md](NOTICE.md)), 33 composantes, corrections nodales.
- Carteret, St Peter Port et Aurigny : différences d'heure et de hauteur de port secondaire sur Saint-Malo, telles que
  publiées dans l'annuaire des marées du SHOM.
- Hauteurs au-dessus du zéro des cartes, heures en heure légale française (une heure d'avance sur l'heure locale des
  îles).
- `tools/gen_c.py` régénère `main/nav/tides_data.h` à partir de `TICON_3.txt` ; `tools/tide.py` est la référence en
  Python qui sert à vérifier les prédictions du firmware.

**Ces prédictions sont indicatives et ne remplacent pas l'annuaire officiel des marées.**

## Polices

- Montserrat (intégrée à LVGL), complétée par les caractères accentués français générés par `tools/gen_fonts.py`.
- Grandes valeurs : Montserrat ExtraBold 90 px générée par `tools/gen_big_font.py`.

## Licence

Le code de CaseoDashboard est publié sous [licence MIT](LICENSE). Le code, les données et les polices de tiers gardent
leur propre licence, listée dans [NOTICE.md](NOTICE.md).

**Pas pour la navigation** : c'est un projet de loisir, à utiliser à vos risques, en gardant toujours les instruments
homologués du bord et les publications officielles.
