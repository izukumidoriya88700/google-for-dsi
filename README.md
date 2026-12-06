# Google for DS

Homebrew **Nintendo DS (.nds)** : un « Google » plein ecran pour DS, propulse
par un **client SearXNG**. Icone : `logo.png` — ecran du haut : `ecran_haut.png`
(remplacez ces fichiers par les votres puis relancez `make assets && make`).

## Fonctions

- **Demarrage** : ecran de chargement -> connexion aux **WiFi enregistres**
  (slots WFC de la console), sinon **scan des reseaux autour** ; on touche un
  reseau, un **clavier QWERTY s'affiche en bas**, la saisie apparait en haut,
  OK connecte et memorise le reseau (`/google4ds/wifi.ini` sur la carte).
- **Accueil** : banniere en haut (`ecran_haut.png`) ; **barre de recherche en
  bas**. On la touche -> elle **monte a l'ecran du haut** et le **clavier
  QWERTY apparait en bas** ; OK lance la recherche.
- **Resultats en bas** avec les **onglets facon Google** : `Tout`, `Images`,
  `Achats`, `Videos`, `Actus` (categories SearXNG : general, images, shopping,
  videos, news), pagination `<` / `>`.
- **Resume direct sur l'ecran du haut** (principe "notpipe" : le serveur
  convertit, la DS lit et affiche — aucun site ne s'ouvre, juste le resume) :
  - site : titre, nom du site, description, **miniature** (si fournie) et
    **QR code** du lien ;
  - image : l'image redimensionnee pour la DS + QR code du lien de l'image ;
  - shopping : image du produit, nom, **prix** + QR code ;
  - video : miniature, nom, **duree** + QR code.
- QR codes : lecture avec l'appareil photo du telephone -> ouvre le lien.

## Langues

REGLAGES / SETTINGS -> bandeau **Langue** (toucher = changer) :
Francais, English, Espanol, Italiano, Deutsch. Memorise dans
`/google4ds/config.ini`. Le clavier suit la langue : **AZERTY** (francais),
**QWERTZ** (allemand), **QWERTY** (anglais, espagnol, italien).
Les resultats suivent la langue de ta requete (Bing detecte tout seul).

## Connexion au demarrage (WiFi de la console)

Au lancement, l'app teste **une par une les connexions 1 a 6 enregistrees
dans les parametres Internet de la console DSi** (pas celles de l'app) :

- slot avec un WiFi enregistre -> essai de connexion (etat affiche en
  direct : `Connexion N : <nom du reseau>` + recherche/association/IP) ;
- echec -> passage au slot suivant ; slot vide -> slot suivant ;
- premier slot qui marche -> connecte, puis test d'acces internet ;
- **aucun WiFi enregistre sur la console** -> message invitant a en
  registrer un dans **Reglages Internet de la DSi**.

En secours, les reseaux memorises par l'app (`/google4ds/wifi.ini`) et la
selection manuelle des reseaux autour restent disponibles.

## Test reseau au demarrage

Des que la DS est connectee au WiFi, l'app fait un **test de connexion reel**
(une petite requete HTTP) : `Reseau : OK` ou le message d'erreur exact
(DNS, connexion...). Comme ca, si une recherche echoue ensuite, tu sais que
le WiFi/acces internet n'est pas en cause.

Pendant une recherche, l'ecran affiche l'etape reseau en direct (DNS,
connexion, telechargement Ko) et **B annule**.

## Mode direct : AUCUN serveur requis

Par defaut, **la DS cherche toute seule avec son WiFi**, rien d'autre :

- **Tout** : **Bing RSS** directement (HTTP pur, que la DS sait lire) ;
  secours automatique **wiby.me** (JSON) ;
- **Images** : **page images Bing** (miniatures servies en HTTP, affichees
  sur la DS sans aucun serveur) ;
- **Achats** : **page images Bing** (photo du produit + lien marchand) ;
- **Videos** : **archive.org** (API HTTP, miniatures + duree) ;
- **Actus** : **Bing RSS news** (vraie URL des articles, sans lien de suivi) ;
- rien a installer, rien a regler : connexion WiFi -> recherche -> resultats.

Notes honnetes sur le mode direct : "Achats" n'affiche pas de prix
automatique (prix possibles seulement via la passerelle) ; les videos
viennent d'archive.org (films/domaine public, pas YouTube).

Pourquoi Bing ? DuckDuckGo et Wikimedia Commons redirigent maintenant tout
HTTP vers HTTPS, que la DS ne sait pas faire (pas de TLS). Bing, wiby.me et
archive.org repondent encore en HTTP pur.

Pendant une recherche, l'ecran affiche l'etape reseau (DNS, connexion,
telechargement) et **B annule** la recherche.

## Passerelle OPTIONNELLE (pas obligatoire)

La librairie WiFi homebrew de la DS n'a **aucun TLS** : impossible de joindre
en direct les sites en HTTPS (SearXNG, miniatures...), c'est la console, pas
l'app. Si tu veux quand meme les onglets Images/Achats/Videos de SearXNG :

1. lance `python3 gateway/ds-gateway.py` (Python standard, un fichier) sur une
   machine deja allumee du foyer (NAS, Raspberry, vieux PC, Termux) ;
2. dans l'app : **REGLAGES** -> `http://<ip-de-cette-machine>:8080`
   (memorise dans `/google4ds/config.ini`).

Champ vide (defaut) = **recherche directe, aucun serveur**.

- Beaucoup d'instances publiques **bloquent l'API JSON** des IP datacenter ;
  depuis une box residentielle, `format=json` passe sur la plupart (ou
  auto-hebergez : `docker run searxng/searxng`).
- WPA2-AES/TKIP, WEP et reseaux ouverts supportes. DSi/3DS conseille (WiFi
  plus fiable), flashcard ou CFW avec **DLDI/FAT** requis pour la memoire des
  reglages.

### Depannage WiFi

- **WPA/WPA2 ne fonctionne qu'en mode DSi** (limite materielle de la DS) :
  lancez le `.nds` depuis la carte SD de la DSi. **Attention avec
  TWiLightMenu++** : par defaut, nds-bootstrap lance le homebrew en **mode
  DS**, ou le WPA est impossible. Sur l'app dans TWiLightMenu++, appuyez sur
  **Y** (reglages par-jeu) et passez **DS/DSi Mode** sur **DSi mode**, puis
  relancez l'app. L'app affiche "WiFi WPA detecte - TWLMenu++ : Y puis mode
  DSi" au demarrage quand c'est le cas (et l'avertissement rouge "WPA2 :
  mode DSi requis" sur l'ecran de saisie de cle). Depuis un linker en mode
  DS, seuls les reseaux ouvert/WEP sont possibles.
- Hotspot de telephone : securite **WPA2 uniquement** (pas de WPA3 ni
  WPA2/WPA3 mixte), bande **2,4 GHz**, canal 1 a 11, et hotspot laisse
  actif sur l'ecran des parametres.
- Pendant la connexion, l'app affiche l'etat en direct :
  recherche du reseau -> association -> adresse IP. En cas d'echec, le
  message contient le code d'etat final et la **raison IEEE de
  deconnexion** donnee par le point d'acces (ex. "Connexion impossible
  (etat 2, raison 15)"). Raisons usuelles : 0 = pas de reponse du reseau
  (echec avant association), 2 = authentification precedemment validee
  expiree (cle refusee), 15 = echec du handshake 4-way WPA (cle ou PMK
  incorrecte), 3/4 = le point d'acces s'est deconnecte, 8 = deconnexion
  apres inactivite.
- Si le boot echoue sur tous les slots, l'app affiche "Echec WiFi
  (raison N)" avant l'ecran de selection.
- Astuce : enregistrer le reseau dans les **parametres Internet de la DSi**
  (Reglages systeme -> Internet) fait gagner du temps : l'essai automatique
  au demarrage utilisera directement ce slot, avec la cle stockee par la
  console.
- Connexion manuelle WPA/WPA2 : la cle tapee est verifiee par un auto-test
  du SHA1 materiel de la DSi ; si le materiel ne repond pas correctement
  (certains lancements via nds-bootstrap), l'app bascule automatiquement
  sur un calcul logiciel de la cle (PBKDF2-HMAC-SHA1). En cas d'echec, le
  message precise "WPA : derivation de cle impossible".

## Compilation

```bash
# toolchain devkitARM + libnds + libdswifi (devkitPro)
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make            # genere les assets (PIL requise) puis google-for-dsi.nds
make clean
```

Sortie : `google-for-dsi.nds` — a copier sur la carte SD/flashcard.

## Fichiers

```
source/arm9/   app (C, libnds) : gfx, clavier, JSON, HTTP, SearXNG, WiFi, QR
assets/        ecran_haut.png, logo.png (remplacables), icon.bmp
tools/         gen_assets.py, png2c.py
gateway/       ds-gateway.py (pont HTTP->HTTPS optionnel)
```

Credits : libnds/dswifi (devkitPro), qrcodegen (Nayuki, MIT),
stb_image (public domain), font8x8 (public domain).
