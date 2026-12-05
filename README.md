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
- **Detail d'un resultat** (ecran du haut, la banniere s'efface) :
  - site : titre, nom du site, description, **miniature** (si fournie) et
    **QR code** du lien ;
  - image : l'image redimensionnee pour la DS + QR code du lien de l'image ;
  - shopping : image du produit, nom, **prix** + QR code ;
  - video : miniature, nom, **duree** + QR code.
- **Mode lecture** : bouton **LIRE** dans le detail -> la page du resultat est
  recuperee et **convertie par la passerelle** (`/ds/page` : titre +
  paragraphes, ASCII pur, sans menus/publicites), puis **le contenu s'affiche
  sur l'ecran du haut**, pagine (boutons `<` / `>` en bas, RETOUR ou B pour
  revenir). C'est le principe "notpipe" : le serveur convertit, la DS lit et
  affiche.
- QR codes : lecture avec l'appareil photo du telephone -> ouvre le lien.

## Limites connues (materiel DS)

- **Pas de HTTPS** : la librairie WiFi homebrew (dswifi) n'a **aucun TLS** —
  ce n'est pas un choix du projet, c'est la console. Deux options :
  1. une instance SearXNG jointe **en HTTP pur** (rarissime de nos jours),
  2. la mini-passerelle fournie **`gateway/ds-gateway.py`** (Python standard,
     un seul fichier, aucune dependance) a lancer sur n'importe quelle machine
     deja allumee du foyer (NAS, Raspberry, vieux PC, Termux) :
     `python3 ds-gateway.py`. SearXNG ne peut de toute facon pas tourner sur
     la DS elle-meme (il faut Python) ; la DS reste le seul client a l'ecran.
  L'URL se regle dans l'app : **REGLAGES** (memorisee dans
  `/google4ds/config.ini`).
- Beaucoup d'instances publiques **bloquent l'API JSON** des IP datacenter ;
  depuis une box residentielle, `format=json` passe sur la plupart (ou
  auto-hebergez : `docker run searxng/searxng`).
- WPA2-AES/TKIP, WEP et reseaux ouverts supportes. DSi/3DS conseille (WiFi
  plus fiable), flashcard ou CFW avec **DLDI/FAT** requis pour la memoire des
  reglages.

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
