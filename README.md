🇫🇷 **Français** · 🇬🇧 [English](README.en.md)

# Compagnon de bureau : un micro-LLM et son agent sur ESP32-P4

Un petit modèle de langage (1,25 million de paramètres), entraîné de zéro, qui tourne **entièrement sur une carte ESP32-P4**, sans cloud. Il répond en français à partir de mesures réelles (capteur d'air, baromètre, météo, prévisions) et appelle lui-même les outils dont il a besoin.

Le projet couvre toute la chaîne : tokenizer, transformer, entraînement, quantification en int8, moteur d'inférence en C++, agent avec appels d'outils, interface tactile.

<p align="center"><img src="images/carte.jpg" width="380" alt="La carte en fonctionnement, avec le capteur BME680"></p>

Le compagnon en une minute (la page web est celle de la carte ; les écrans de la carte sont redessinés d'après le code) :

<div align="center">

https://github.com/user-attachments/assets/6579555d-be71-4948-ace4-9fac95914cb6

</div>

## En chiffres

| | |
|---|---|
| Taille du modèle | 1,25 million de paramètres, 1,4 Mo en int8 |
| Choix du bon outil | 100 % sur 3 900 demandes absentes du corpus d'entraînement (mêmes intentions, autres valeurs) |
| Phrases correctes | 100 % sur ces mêmes demandes |
| Temps de réponse sur la carte | 0,6 à 0,75 s par demande, appel d'outil compris |
| Démarrage | écran utilisable 3 s après la mise sous tension |
| Carte et PC | mêmes outils et mêmes arguments sur les 35 demandes de contrôle ; 33 phrases identiques, 2 variantes également valides |
| Tests | 465 tests automatiques côté C# |

Une « phrase correcte » est une phrase que le jeu de données aurait pu produire pour ces valeurs : le banc d'évaluation vérifie chaque réponse, il ne se contente pas de mesurer une ressemblance.

## À quoi sert le modèle

Le modèle est la « voix » du compagnon, et c'est lui qui décide quoi consulter. Pour chaque demande, il fait deux choses :

1. **Choisir l'outil** : à partir d'une intention (`<intent=sortie>`), il écrit lui-même l'appel de l'outil dont il a besoin (`<call>get_weather()`), ou de deux outils à la suite quand il le faut (météo puis capteur, pour savoir s'il faut aérer).
2. **Rédiger la réponse** : une fois le résultat de l'outil reçu, il écrit une phrase en français adaptée aux valeurs, jamais tout à fait la même d'une fois à l'autre.

Tout le reste est du code ordinaire : lire le capteur, interroger la météo, compter le temps du Pomodoro, dessiner l'écran. Le code encadre aussi le modèle : une grammaire lui interdit d'écrire un appel d'outil mal formé, les nombres sont insérés par le code à la place de marqueurs (`<TEMP>` devient « 22 degrés »), et une phrase douteuse est remplacée par une phrase de secours.

Ce n'est pas un assistant généraliste : il ne connaît que les douze intentions pour lesquelles il a été entraîné, et on ne lui parle pas en texte libre. C'est ce périmètre étroit qui permet à un modèle aussi petit d'être fiable.

## Ce que fait la carte

| Tuile | Ce qui se passe |
|---|---|
| Air | Le modèle appelle `read_environment` (capteur BME680) et décrit l'air de la pièce, ou conseille d'aérer |
| Météo | Le modèle appelle `get_weather` et annonce le temps, ou donne un conseil avant de sortir ; une scène animée remplace le visage (soleil, nuages, pluie, neige, orage, brouillard, de jour ou de nuit, avec la lune dans sa phase du moment) |
| Prévisions | Le code dessine 24 heures et 3 jours ; une ligne donne la pression mesurée par le capteur et sa tendance sur trois heures ; le modèle commente les prévisions ou le baromètre (`get_forecast`, `get_rain`, `get_pressure`) |
| Pomodoro | Le modèle lance ou arrête un [Pomodoro](https://fr.wikipedia.org/wiki/Technique_Pomodoro) (`start_pomodoro`, `stop_pomodoro`) ; la tuile affiche le temps restant |
| Courbes | Température, humidité, gaz et pression des dernières 24 heures |
| Réglages | Une liste qui défile sous le doigt : volume, luminosité, délai de l'horloge de veille, citations, veille automatique de l'écran, réveil au mouvement, bonjour et bonsoir, écran retourné de 180 degrés (pour une carte posée tête en bas), adresse de la page web et son code QR |

S'y ajoutent une horloge de veille (numérique ou analogique, avec la date, l'ambiance de la pièce et une citation), un écran qui s'atténue puis s'éteint quand on ne s'en sert pas (un toucher le rallume, ou un mouvement si le détecteur est branché), de courts sons, et la connexion au Wi-Fi en montrant à la caméra le code QR de partage d'un téléphone.

Le **visage** vit un peu : au repos il cligne des yeux et jette parfois un regard de côté ; touché, il sourit, puis rit si l'on recommence, et boude quelques secondes si l'on insiste ; avant l'horloge de veille ses paupières tombent et il s'endort, de petits « z » au-dessus de lui, jusqu'à ce qu'un appui le fasse sursauter. Il a aussi son **humeur** : une goutte de sueur à la tempe quand la pièce dépasse 27 degrés, des frissons sous 17, un air gêné quand l'air est chargé, des bâillements après 22 heures. Et il se déguise : bonnet en décembre, confettis le 1er janvier, lunettes de soleil par grand beau temps. Le tout se coupe depuis la page web.

La phrase du modèle **s'écrit sous les yeux**, par petits morceaux, pendant qu'il la produit : on le voit travailler, et on commence à lire avant qu'il ait fini.

À la fin d'un **Pomodoro**, le visage rit sous une pluie de confettis, et la carte compte ceux de la journée (le compteur survit à un redémarrage et repart de zéro à minuit).

Trois **rappels à heure fixe** se règlent depuis la page web (une heure, des jours, un texte court) : à l'heure dite, la carte sonne et affiche le rappel jusqu'à ce qu'on touche « Vu ».

La page web est découpée en cinq vues, que l'on choisit par un menu. La dernière, « La carte », permet de **redémarrer** la carte, de l'**arrêter** (elle ne repart qu'une fois débranchée puis rebranchée) et de lui faire **créer son propre réseau Wi-Fi** en plus de celui de la maison : la page affiche alors le code QR et le mot de passe de ce réseau.

Une **plage de nuit** (de 23 h à 7 h par défaut, réglable depuis la page web) fait taire la carte : ni alerte spontanée ni bonjour, pas de son à l'arrivée d'un mot, écran éteint après une minute de calme (le détecteur de mouvement, lui, marche comme le jour). Le réveil sonne quand même, et tout ce que l'on demande en touchant l'écran marche comme le jour.

La carte sert aussi une **page web** à tout navigateur du même réseau Wi-Fi : les mesures du moment, les courbes des dernières 24 heures, un mot à laisser sur l'écran, le journal des mesures à télécharger en CSV, le réveil, les réglages et la mémoire vive de la carte. Elle se met à jour toute seule : la carte lui pousse ce qui change par un canal permanent (websocket), en une seconde environ. Elle répond à son adresse IP et à un nom propre à chaque carte (`http://compagnon-xxxx.local/`), que l'on peut changer depuis la page (« bureau » donne `http://bureau.local/`) ; la dernière ligne des Réglages affiche un code QR à scanner avec un téléphone. La page n'a pas de mot de passe : tout appareil du réseau peut lire les mesures, changer les réglages et envoyer un message.

La carte peut aussi être reliée à **Kiwibi**, un service pour suivre et commander ses appareils à distance (mesures, messages, dessins, réglages), grâce au composant [kiwibi-esp-idf](https://github.com/Stan92/kiwibi-esp-idf). C'est **facultatif** : sans le code de connexion à saisir dans la page web, la carte ne contacte pas ce service et tout le reste marche. Si la carte n'arrive pas à joindre Kiwibi, sa page dit pourquoi sous « Code enregistré, liaison en cours… » (réseau introuvable, mot de passe Wi-Fi refusé, clé refusée…), et Kiwibi l'apprend à la liaison suivante. Le serveur Kiwibi n'est pas encore public.

On peut **laisser un mot** sur la carte depuis cette page (120 caractères au plus) : deux notes l'annoncent, l'écran se rallume et le montre dans une bulle, jusqu'à ce qu'on touche « Vu ». Un programme peut faire de même, pour annoncer la fin d'un travail long, avec une pastille verte, rouge ou bleue selon `etat` (`ok`, `echec`, `info`) :

```
curl http://compagnon-xxxx.local/api/message -d "texte=Compilation terminée" -d "detail=465 tests verts" -d "etat=ok"
```

Les messages se lisent un par un, du plus ancien au plus récent, et survivent à un redémarrage. La carte en garde cinq au plus : au-delà elle refuse, et la page le dit (le serveur répond 409). Une annonce remplace l'annonce précédente si elle n'a pas été lue ; un mot écrit à la main n'est jamais remplacé. L'écran n'affiche que les caractères de sa police (alphabet latin, accents, ponctuation) : les émoticônes sont retirées.

On peut aussi **dessiner** : l'onglet « Dessiner » offre une toile, six couleurs, « Annuler », « Effacer » et une légende facultative. La page n'envoie pas une image mais les traits, dans l'ordre où ils ont été tracés (quelques centaines d'octets) : la carte rejoue le dessin trait par trait, en deux à trois secondes. Un dessin se range avec les mots : même file de cinq messages, même bouton « Vu ».

Un **réveil** se règle en touchant l'heure de la barre d'état, ou depuis la page web : une heure, les jours de la semaine, un interrupteur. Quand il sonne, l'écran se rallume avec deux boutons, « Arrêter » et « Reporter de 10 minutes » ; sans réponse, il se tait après cinq minutes. La carte n'a pas de pile : sans Wi-Fi elle ne connaît pas l'heure, et le réveil ne sonne pas.

La carte parle aussi **sans qu'on la touche**. Elle se pose alors elle-même la demande, et c'est encore le modèle qui formule la phrase, annoncée par deux notes :

- l'air de la pièce se dégrade (air chargé, trop sec, trop humide, trop chaud ou trop froid, confirmé sur plusieurs mesures) ;
- la pression chute vite (3,6 hPa en trois heures) : le temps va se gâter ;
- une fenêtre est restée ouverte : la carte le devine à la température de la pièce, qui chute, et le rappelle après un quart d'heure, puis une demi-heure.

Une demande type : la tuile envoie `<intent=sortie>`, le modèle écrit `<call>get_weather()`, le code exécute l'outil et ajoute `<result>meteo=pluie;temp_ext=9>`, puis le modèle écrit la phrase : « Il pleut et il fait 9 degrés : prends un parapluie ! ». Environ 0,6 seconde sur la carte.

Cet échange se regarde en vrai : la page **« Sous le capot »** (`http://compagnon-xxxx.local/capot`, ou le bouton « Regarder » de la page web) montre la dernière réponse du modèle token par token. On y voit ce que le code a écrit et ce que le modèle a écrit, les trois tokens que le modèle préférait à chaque pas avec leur probabilité, le temps de calcul de chacun, les endroits où la grammaire des appels d'outils ne laissait qu'un choix, et le passage des marqueurs (`<TEMP_EXT>`) à la phrase affichée. Huit boutons posent une demande au modèle ; la carte répond sur son écran, et la page reçoit le détail. Les réponses que la carte donne d'elle-même (une tuile touchée, une alerte) s'y affichent aussi.

## Les écrans

Copies d'écran prises sur la carte elle-même (320 × 480 pixels), avec de vraies mesures et les phrases du modèle ; les images « Page web » montrent les pages servies par la carte, vues dans un navigateur :

<table>
<tr>
<td align="center"><img src="images/air.png" width="200" alt="Air : le modèle décrit la pièce"><br>Air : le modèle décrit la pièce</td>
<td align="center"><img src="images/meteo.png" width="200" alt="Météo"><br>Météo</td>
<td align="center"><img src="images/pomodoro.png" width="200" alt="Pomodoro en cours"><br>Pomodoro en cours</td>
<td align="center"><img src="images/previsions.png" width="200" alt="Prévisions, commentées par le modèle"><br>Prévisions, commentées par le modèle</td>
</tr>
<tr>
<td align="center"><img src="images/courbes.png" width="200" alt="Courbes du capteur"><br>Courbes du capteur</td>
<td align="center"><img src="images/reglages.png" width="200" alt="Réglages"><br>Réglages</td>
<td align="center"><img src="images/horloge.png" width="200" alt="Horloge de veille"><br>Horloge de veille</td>
<td align="center"><img src="images/horloge-analogique.png" width="200" alt="Horloge analogique"><br>Horloge analogique</td>
</tr>
<tr>
<td align="center"><img src="images/reveil.png" width="200" alt="Réglage du réveil"><br>Réglage du réveil</td>
<td align="center"><img src="images/sonnerie.png" width="200" alt="Le réveil sonne"><br>Le réveil sonne</td>
<td align="center"><img src="images/message.png" width="200" alt="Un mot laissé depuis la page web"><br>Un mot laissé depuis la page web</td>
<td align="center"><img src="images/annonce.png" width="200" alt="Une annonce envoyée par un programme"><br>Une annonce envoyée par un programme</td>
</tr>
<tr>
<td align="center"><img src="images/visage-bonnet.png" width="200" alt="En décembre, le visage porte un bonnet"><br>En décembre, le visage porte un bonnet</td>
<td align="center"><img src="images/visage-rire.png" width="200" alt="Trois appuis sur le visage : il rit"><br>Trois appuis sur le visage : il rit</td>
<td align="center"><img src="images/visage-lunettes.png" width="200" alt="Grand soleil dehors : les lunettes"><br>Grand soleil dehors : les lunettes</td>
<td align="center"><img src="images/visage-confettis.png" width="200" alt="Fin d'un Pomodoro : les confettis"><br>Fin d'un Pomodoro : les confettis</td>
</tr>
<tr>
<td align="center"><img src="images/page-web.png" width="200" alt="Page web : les mesures et les courbes"><br>Page web : les mesures et les courbes</td>
<td align="center"><img src="images/page-web-menu.png" width="200" alt="Page web : le menu"><br>Page web : le menu</td>
<td align="center"><img src="images/page-web-dessin.png" width="200" alt="Page web : un dessin à envoyer"><br>Page web : un dessin à envoyer</td>
<td align="center"><img src="images/dessin.png" width="200" alt="Le dessin, rejoué trait par trait sur la carte"><br>Le dessin, rejoué trait par trait sur la carte</td>
</tr>
<tr>
<td align="center"><img src="images/page-web-rappels.png" width="200" alt="Page web : réveil et rappels"><br>Page web : réveil et rappels</td>
<td align="center"><img src="images/page-web-reglages.png" width="200" alt="Page web : réglages"><br>Page web : réglages</td>
<td align="center"><img src="images/page-web-carte.png" width="200" alt="Page web : la carte (mémoire, réseau, redémarrage)"><br>Page web : la carte (mémoire, réseau, redémarrage)</td>
<td align="center"><img src="images/page-web-capot.png" width="200" alt="Page web : sous le capot, le modèle token par token"><br>Page web : sous le capot, le modèle token par token</td>
</tr>
</table>

Ces images sont produites par le firmware : avec `kEssaiCaptures = true` dans `main.cpp`, la carte fait défiler ses écrans et les envoie par le port série, et `tools/captures_ecran.py` en fait des fichiers PNG. `kEssaiVisages` fait de même pour les expressions et les décors du visage, avec une phrase qui nomme chacun.

## Matériel

- Carte **Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5** ([Amazon](https://www.amazon.fr/dp/B0HQ48VD8B)) : ESP32-P4 double cœur, 32 Mo de PSRAM, 16 Mo de flash, écran tactile 320 × 480, caméra, haut-parleur, Wi-Fi par un ESP32-C6.
- Capteur **BME680** en I2C, adresse 0x76 ([Amazon](https://www.amazon.fr/dp/B0DPQDJVF1)).

<p align="center"><img src="images/carte-waveshare.jpg" width="640" alt="La carte Waveshare : dimensions, connecteurs et boutons"><br>La carte : dimensions, connecteurs et boutons (illustration du fabricant, Waveshare)</p>

Le capteur se branche sur le bus I2C de la carte (celui du tactile, GPIO 7 et 8), avec quatre fils :

| Broche du capteur | Broche de la carte |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCL | SCL |
| SDA | SDA |

- Détecteur de mouvement infrarouge **AM312**, facultatif ([Amazon](https://www.amazon.fr/dp/B0CPY6N7WM)).

Avec lui, l'écran en veille se rallume quand on s'approche, et ne s'endort pas tant que quelqu'un bouge devant la carte. La carte dit aussi bonjour à la première arrivée du matin (de 5 h à 11 h), avec le temps qu'il fait et un conseil pour sortir, et bonsoir à la première arrivée du soir (de 18 h à 23 h), avec le temps de demain ; une arrivée est un mouvement après vingt minutes de calme, et ce salut se coupe depuis la page web. Il a trois broches, dont l'ordre change d'un fabricant à l'autre : se fier aux marquages du module ou à la fiche du vendeur.

| Broche du détecteur | Broche de la carte |
|---|---|
| VCC | 3V3 |
| GND | GND |
| OUT | 2 (GPIO2) |

Le connecteur de la carte n'a qu'une broche 3V3, déjà prise par le BME680 : les deux se la partagent, par exemple avec une plaque d'essai. Ne pas alimenter le détecteur par la broche 5V voisine sans avoir vérifié que sa sortie reste à 3,3 V. Sans détecteur, rien à régler : la carte ne voit simplement jamais de mouvement.

Les autres broches du module restent libres. Sans capteur, la carte fonctionne quand même : la tuile Air le signale.

Le modèle ne sort jamais de la carte. Seules la météo et les citations passent par Internet : la carte demande sa position approximative à un service de localisation par adresse IP (ipwho.is, à défaut geojs.io), puis les prévisions à Open-Meteo. Une fois par jour, elle demande aussi une vingtaine de citations à l'API publique de Bonjourr, garde celles qui tiennent sous l'horloge et en montre une au hasard à chaque apparition de celle-ci ; sans Wi-Fi, elle continue avec les dernières reçues.

## Organisation du dépôt

| Dossier | Contenu |
|---|---|
| `llm/pc` | Solution .NET 10 `LlmLab.slnx` : le transformer et le tokenizer écrits en C# (référence), le générateur de jeu de données, l'agent, le banc d'évaluation, les tests. Scripts d'entraînement dans `training/`. Voir `llm/pc/README.md`. |
| `llm/firmware/companion` | Le firmware ESP-IDF en C++ : moteur d'inférence (`components/llm`), agent (`components/agents`), outils, capteurs, Wi-Fi, caméra, son, interface (`components/ui`). |

Le C# sert de référence : chaque brique du moteur y est écrite et testée d'abord, puis traduite en C++. Un contrôle compare ensuite la carte au PC, réponse par réponse.

## Le modèle

Les fichiers du modèle et les jeux de données ne sont pas dans le dépôt. Pour les refaire, depuis `llm/pc` :

```
dotnet run --project LlmLab.DatasetGenerator -- -n 144000 -s 42 -f agent -o training/data/companion-v7-agent
```

puis, sur une machine avec PyTorch et [llama2.c](https://github.com/karpathy/llama2.c) (les scripts de `training/` décrivent leur usage en tête de fichier) :

```
COMPANION_NAME=companion-v7-agent bash prepare_companion.sh 512
COMPANION_MASK=1 COMPANION_DATA_DIR=~/llm/data/companion-v7-agent FOREGROUND=1 bash train_companion.sh companion-v7-agent-mask 512 128 6 8 8 11000 64 128 32
PYTHONPATH=. python export_q8.py companion-v7-agent-mask
```

L'architecture est celle de llama2.c (dimension 128, 6 couches, 8 têtes, vocabulaire de 512 tokens), quantifiée en int8 : 1,4 Mo.

Le modèle a été entraîné sur un **MacBook Pro M4 Max**, avec le GPU de la puce Apple (PyTorch, périphérique `mps`). Les scripts fonctionnent aussi avec une carte NVIDIA.

## Comment il tient sur un microcontrôleur

Une demande complète coûte une cinquantaine de passages dans le modèle (lecture de la demande, écriture de l'appel d'outil, lecture du résultat, écriture de la phrase). Le moteur en fait environ 70 par seconde. Pendant sa mise au point, le temps d'une réponse simple est passé de 1 690 ms à 310 ms, à réponses strictement identiques à chaque étape :

- **Poids en PSRAM** plutôt que lus dans la flash : cinq fois plus rapide.
- **Quantification en int8** : le modèle passe de 5 Mo à 1,4 Mo et les calculs se font sur des entiers.
- **Instructions vectorielles de l'ESP32-P4** (PIE) pour le produit matrice-vecteur, écrit en assembleur et vérifié au bit près contre la version de référence.
- **Second cœur** : une tâche ouvrière partage chaque produit matriciel.
- **Ne calculer que l'utile** : pas de probabilités de sortie tant que le modèle lit son entrée, angles de position calculés une seule fois, début de l'entrée repris du cache quand il n'a pas changé.

Le frein qui reste est le débit de la PSRAM.

## Démarrer

1. Brancher le capteur (voir « Matériel »).
2. Installer ESP-IDF 6.1. Les composants externes (pilote de la carte, LVGL, caméra, Wi-Fi) sont téléchargés automatiquement à la première compilation.
3. Fabriquer le modèle (section « Le modèle ») : on obtient `tok512.bin` et le modèle en int8.
4. Compiler et flasher (section suivante).
5. Au premier démarrage, toucher « Wi-Fi » en haut de l'écran et montrer à la caméra le code QR de partage Wi-Fi d'un téléphone. Le réseau est retenu ; l'heure et la météo arrivent ensuite toutes seules.

   Autre façon, sans caméra : tant qu'elle n'a pas de Wi-Fi, la carte crée son propre réseau. Ouvrir Réglages, puis Page web, et scanner le code QR affiché : le téléphone rejoint ce réseau et ouvre une page où l'on choisit le Wi-Fi de la maison et tape son mot de passe. La carte s'y connecte et ferme son réseau.

   **Sans Wi-Fi du tout** (en déplacement, en démonstration) : la même page propose « Utiliser la carte sans Wi-Fi ». La page web complète s'ouvre alors par le réseau de la carte, à l'adresse `http://192.168.4.1/` : mesures, courbes, messages et dessins, réveil, réglages, « Sous le capot ». Le téléphone donne l'heure à la carte en ouvrant la page. Seul ce qui vient d'Internet manque (météo, prévisions, citations) : sur l'écran, les tuiles Météo et Prévisions sont grisées.

### Afficher le code QR du Wi-Fi sur un téléphone

Le téléphone doit être connecté au réseau à partager (en 2,4 GHz).

- **iPhone** (iOS 18 ou plus récent) : app **Mots de passe** → **Wi-Fi** → choisir le réseau → **Afficher le code QR du réseau**.
- **Android** (10 ou plus récent) : **Paramètres** → **Réseau et Internet** → **Wi-Fi** → toucher le réseau connecté → **Partager**. Sur un Samsung : **Paramètres** → **Connexions** → **Wi-Fi** → roue dentée du réseau → **Code QR**.

Le nom exact des menus varie un peu selon la marque et la version. Présenter le code bien en face de la caméra.

## Compiler et flasher le firmware

Avec ESP-IDF 6.1, depuis `llm/firmware/companion` :

```
idf.py build
python -m esptool --chip esp32p4 -p <PORT> -b 460800 write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x10000 build/companion.bin 0x410000 <tok512.bin> 0x420000 <modele-q8.bin>
```

**Version du programme** : `PROJECT_VER` dans le `CMakeLists.txt` du projet (`1.2.0`). Elle s'affiche au démarrage (`App version`) et, si la carte est reliée à Kiwibi, sur sa fiche avec la version du composant kiwibi. L'augmenter à chaque version publiée : le dernier nombre pour une correction, celui du milieu pour une nouveauté.

Le tokenizer et le modèle ont chacun leur partition (`partitions.csv`) : ils ne se reflashent que s'ils changent. Quand `partitions.csv` change (une partition ajoutée), la table des partitions se reflashe aussi : `0x8000 build/partition_table/partition-table.bin`.

## Défaut connu de l'ESP32-P4 et contournement

Avec ESP-IDF 6.1, l'ESP32-P4 peut planter de façon intermittente avec un message « Load access fault » ou « Store access fault », à une adresse mémoire pourtant valide. Le défaut est décrit dans le ticket [esp-idf#19369](https://github.com/espressif/esp-idf/issues/19369) : le réglage de préchargement que le système applique au cache de données de niveau 1 peut bloquer ce cache. La fréquence des plantages dépend de la disposition du code en mémoire, ce qui les rend trompeurs : un changement sans rapport peut les faire apparaître ou disparaître.

Le firmware contient un contournement, `main/cache_workaround.c` : une fonction exécutée avant `app_main` remet ce cache sur un réglage sûr. Mesuré sur cette carte : aucun plantage sur 72 démarrages avec le contournement, contre 2 sur 8 pour le même firmware sans lui. Le prix est d'environ 11 % de vitesse d'inférence.

Le fichier est à supprimer quand ESP-IDF sera corrigé : vérifier le ticket à chaque montée de version.

## Tests

```
cd llm/pc
dotnet test LlmLab.slnx
```

Les tests du transformer comparent les résultats du C# à ceux de `run.c` (llama2.c) ; ils demandent `stories260K.bin` et `tok512.bin` dans `llm/pc/models` (voir `llm/pc/README.md`).

## Limites

- Le détecteur de mouvement ne voit que ce qui bouge : une personne immobile devant la carte laisse l'écran s'endormir. Sur notre montage, il réagit à une cinquantaine de centimètres. Il ne réveille que l'écran : le processeur et le Wi-Fi restent en marche.
- Sans le capteur BME680, la carte fonctionne quand même : les tuiles Air et Courbes sont grisées, la page web le signale, et il n'y a ni baromètre ni alerte sur l'air. Le capteur n'est cherché qu'au démarrage.
- Le modèle ne parle que français, et seulement des douze sujets pour lesquels il a été entraîné.
- Hors des plages de valeurs vues à l'entraînement (5 à 40 degrés à l'intérieur, -20 à 45 dehors, 10 à 95 % d'humidité), il répondrait faux sans prévenir : le code borne donc toutes les valeurs avant de les lui donner.
- Les seuils de qualité de l'air sont des réglages de départ, pas encore validés sur la durée ; un BME680 neuf demande plusieurs jours de rodage.
- Les mesures du capteur sont gardées en flash (une toutes les 5 minutes, environ 65 jours) : les courbes survivent à un redémarrage, et la page web de la carte (ou `tools/historique.py`, par le câble) exporte le tout en CSV. Sans Wi-Fi, les mesures n'ont pas de date.
- Le Wi-Fi fonctionne en 2,4 GHz seulement. Sans Wi-Fi, la carte n'a pas de météo ; elle crée alors son propre réseau (nom de la carte, mot de passe tiré au hasard et affiché à l'écran), par lequel un téléphone ouvre sa page web et lui donne l'heure.
- Si le Wi-Fi de la maison disparaît en cours de route, la carte réessaie sans fin et ne crée son propre réseau qu'au redémarrage suivant.
- Le contournement du défaut de l'ESP32-P4 (voir plus haut) coûte environ 11 % de vitesse.

## Suite prévue

- Régler les seuils de qualité de l'air sur plusieurs jours de mesures.
- Détecter la présence avec la caméra, pour proposer une pause après un long moment devant l'écran.
- Explorer le Bluetooth de l'ESP32-C6.
- Plus tard, la voix.

## Licence

Le code de ce dépôt est sous licence MIT (fichier `LICENSE`). Les polices Inter intégrées au firmware gardent leur propre licence, la SIL Open Font License 1.1.

## Remerciements

- [llama2.c](https://github.com/karpathy/llama2.c) d'Andrej Karpathy : l'architecture, le format des fichiers et le code de référence.
- Police [Inter](https://rsms.me/inter/) de Rasmus Andersson (SIL Open Font License 1.1).
- Données météo : [Open-Meteo](https://open-meteo.com/).
- Citations : API publique de [Bonjourr](https://bonjourr.fr/).

## 🍹 Offrez-moi une Caipi

Ce projet est libre et gratuit, mais les Caipirinhas ne le sont pas !

Si vous appréciez mon travail ou si ce projet vous est utile, n'hésitez pas à m'offrir une Caipi pour soutenir son développement.

[![Offrez-moi une Caipi](https://img.shields.io/badge/🍹_Offrez--moi_une_Caipi-A3E635?style=for-the-badge)](https://ko-fi.com/stan92200)

Merci pour votre soutien et à votre santé ! 💚
