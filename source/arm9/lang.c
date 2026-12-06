#include "app.h"

// ---------------------------------------------------------------------------
// Traductions de l'interface (ASCII uniquement : la police de la DS n'a pas
// d'accents). La langue est memorisee dans config.ini (lang=N).
// ---------------------------------------------------------------------------

static int g_lang = LANG_FR;

void langSet(int lang) {
    if (lang >= 0 && lang < LANG_COUNT) g_lang = lang;
}

int langGet(void) { return g_lang; }

const char* langName(int lang) {
    static const char* names[LANG_COUNT] = {
        "Francais", "English", "Espanol", "Italiano", "Deutsch"
    };
    if (lang < 0 || lang >= LANG_COUNT) return "?";
    return names[lang];
}

typedef struct {
    const char* s[LANG_COUNT];
} TrEntry;

static const TrEntry strings[TR_COUNT] = {
    // TR_APP_NAME
    { { "google for dsi", "google for dsi", "google for dsi",
        "google for dsi", "google for dsi" } },
    // TR_APP_AUTHOR
    { { "haiko and mistral ai", "haiko and mistral ai", "haiko and mistral ai",
        "haiko and mistral ai", "haiko and mistral ai" } },
    // TR_STARTING
    { { "Demarrage...", "Starting...", "Iniciando...", "Avvio...",
        "Starte..." } },
    // TR_NO_WIFI
    { { "Module WiFi indisponible", "WiFi module unavailable",
        "Modulo WiFi no disponible", "Modulo WiFi non disponibile",
        "WLAN-Modul nicht bereit" } },
    // TR_CONN_SAVED
    { { "Connexion WiFi enregistree...", "Connecting saved WiFi...",
        "Conectando WiFi guardado...", "Connessione WiFi salvata...",
        "Verbinde gespeichertes WLAN..." } },
    // TR_CONN_AP
    { { "Connexion au reseau...", "Connecting to network...",
        "Conectando a la red...", "Connessione alla rete...",
        "Verbinde mit Netzwerk..." } },
    // TR_CONN_MEM
    { { "Connexion reseau memorise...", "Connecting saved network...",
        "Conectando red guardada...", "Connessione rete salvata...",
        "Verbinde gespeichertes Netz..." } },
    // TR_SEARCH_PH
    { { "Rechercher...", "Search...", "Buscar...", "Cerca...", "Suchen..." } },
    // TR_OK_SEARCH
    { { "OK = lancer la recherche", "OK = start search",
        "OK = iniciar busqueda", "OK = avvia ricerca",
        "OK = Suche starten" } },
    // TR_TEXT_LBL
    { { "Texte :", "Text:", "Texto:", "Testo:", "Text:" } },
    // TR_DIRECT
    { { "Recherche directe (par defaut)", "Direct search (default)",
        "Busqueda directa (por defecto)", "Ricerca diretta (predefinita)",
        "Direkte Suche (Standard)" } },
    // TR_DIRECT_EMPTY
    { { "(direct : aucun serveur)", "(direct: no server)",
        "(directo: sin servidor)", "(diretta: nessun server)",
        "(direkt: kein Server)" } },
    // TR_GW_HINT1
    { { "Laisser VIDE = la DS cherche toute seule",
        "Leave EMPTY = the DS searches alone",
        "Dejar VACIO = la DS busca sola",
        "Lascia VUOTO = la DS cerca da sola",
        "LEER lassen = die DS sucht allein" } },
    // TR_GW_HINT2
    { { "(option) URL passerelle SearXNG. OK = valider",
        "(optional) SearXNG gateway URL. OK = save",
        "(opcion) URL gateway SearXNG. OK = guardar",
        "(opz.) URL gateway SearXNG. OK = salva",
        "(optional) SearXNG-Gateway-URL. OK = speichern" } },
    // TR_SEARCHING
    { { "Recherche en cours...", "Searching...", "Buscando...",
        "Ricerca in corso...", "Suche lauft..." } },
    // TR_SEARCH_LBL
    { { "Recherche", "Search", "Busqueda", "Ricerca", "Suche" } },
    // TR_CANCEL_B
    { { "B = annuler", "B = cancel", "B = cancelar", "B = annulla",
        "B = abbrechen" } },
    // TR_LOADING
    { { "Chargement...", "Loading...", "Cargando...", "Caricamento...",
        "Laden..." } },
    // TR_LOADING_IMG
    { { "Chargement de l'image...", "Loading image...", "Cargando imagen...",
        "Caricamento immagine...", "Bild wird geladen..." } },
    // TR_ERR_SEARCH
    { { "Erreur de recherche :", "Search error:", "Error de busqueda:",
        "Errore di ricerca:", "Suchfehler:" } },
    // TR_NO_IMAGE
    { { "pas d'image", "no image", "sin imagen", "nessuna immagine",
        "kein Bild" } },
    // TR_IMG_UNAVAIL
    { { "image indisponible", "image unavailable", "imagen no disponible",
        "immagine non disponibile", "Bild nicht verfugbar" } },
    // TR_QR_IMAGE
    { { "QR: image", "QR: image", "QR: imagen", "QR: immagine",
        "QR: Bild" } },
    // TR_QR_VIDEO
    { { "QR: video", "QR: video", "QR: video", "QR: video", "QR: Video" } },
    // TR_QR_PRODUCT
    { { "QR: produit", "QR: product", "QR: producto", "QR: prodotto",
        "QR: Produkt" } },
    // TR_QR_SITE
    { { "QR: site", "QR: site", "QR: sitio", "QR: sito", "QR: Seite" } },
    // TR_DURATION
    { { "Duree:", "Length:", "Duracion:", "Durata:", "Dauer:" } },
    // TR_BACK
    { { "RETOUR", "BACK", "VOLVER", "INDIETRO", "ZURUCK" } },
    // TR_WIFI_LIST
    { { "Reseaux WiFi detectes :", "Detected WiFi networks:",
        "Redes WiFi detectadas:", "Reti WiFi rilevate:",
        "WLAN-Netze gefunden:" } },
    // TR_SCANNING
    { { "Recherche des reseaux...", "Scanning...", "Buscando redes...",
        "Ricerca reti...", "Suche Netze..." } },
    // TR_NO_NET
    { { "Aucun reseau. Rescanez.", "No network. Rescan.",
        "Sin redes. Reescanee.", "Nessuna rete. Riprova.",
        "Kein Netz. Neu suchen." } },
    // TR_RESCAN
    { { "RESCAN", "RESCAN", "RESCAN", "RESCAN", "NEU SUCHEN" } },
    // TR_CANCEL_BTN
    { { "ANNULER", "CANCEL", "CANCELAR", "ANNULLA", "ABBRECHEN" } },
    // TR_KEY_LBL
    { { "Mot de passe :", "Password:", "Contrasena:",
        "Password:", "Passwort:" } },
    // TR_KB_OK
    { { "OK sur le clavier = valider", "OK on keyboard = confirm",
        "OK en el teclado = aceptar", "OK sulla tastiera = conferma",
        "OK auf Tastatur = fertig" } },
    // TR_NET_NOTFOUND
    { { "Reseau introuvable", "Network not found", "Red no encontrada",
        "Rete non trovata", "Netz nicht gefunden" } },
    // TR_SETTINGS
    { { "REGLAGES", "SETTINGS", "AJUSTES", "OPZIONI", "OPTIONEN" } },
    // TR_MODE_DIRECT
    { { "Mode direct (sans serveur)", "Direct mode (no server)",
        "Modo directo (sin servidor)", "Modo diretto (no server)",
        "Direktmodus (ohne Server)" } },
    // TR_NET_TESTING
    { { "Test reseau...", "Testing network...", "Probando red...",
        "Prova della rete...", "Netzwerk-Test..." } },
    // TR_NET_OK
    { { "Reseau : OK", "Network: OK", "Red: OK", "Rete: OK",
        "Netz: OK" } },
    // TR_NET_FAIL
    { { "Reseau : ECHEC", "Network: FAILED", "Red: FALLO",
        "Rete: FALLITA", "Netz: FEHLER" } },
    // TR_LANG_LBL
    { { "Langue", "Language", "Idioma", "Lingua", "Sprache" } },
    // TR_LANG_HINT
    { { "toucher = changer", "tap = change", "tocar = cambiar",
        "tocca = cambia", "tippen = wechseln" } },
    // TR_T_ALL
    { { "Tout", "All", "Todo", "Tutto", "Alles" } },
    // TR_T_IMAGES
    { { "Images", "Images", "Fotos", "Foto", "Bilder" } },
    // TR_T_SHOPPING
    { { "Achats", "Shop", "Tienda", "Shop", "Shop" } },
    // TR_T_VIDEOS
    { { "Videos", "Videos", "Videos", "Video", "Videos" } },
    // TR_T_NEWS
    { { "Actus", "News", "Noticias", "Notizie", "News" } },
    // TR_THEME
    { { "Theme", "Theme", "Tema", "Tema", "Thema" } },
    // TR_LIGHT
    { { "Clair", "Light", "Claro", "Chiaro", "Hell" } },
    // TR_DARK
    { { "Sombre", "Dark", "Oscuro", "Scuro", "Dunkel" } },
    // TR_KB_LBL
    { { "Clavier", "Keyboard", "Teclado", "Tastiera", "Tastatur" } },
    // TR_GATEWAY
    { { "Passerelle", "Gateway", "Pasarela", "Gateway", "Gateway" } },
    // TR_CHANGE
    { { "changer", "change", "cambiar", "cambia", "wechseln" } },
    // TR_B_BACK
    { { "B = retour", "B = back", "B = volver", "B = indietro",
        "B = zurueck" } },
    // TR_WPA_WARN
    { { "WPA2 : mode DSi requis", "WPA2: DSi mode required",
        "WPA2: requiere modo DSi", "WPA2: richiede modo DSi",
        "WPA2: DSi-Modus noetig" } },
    // TR_ST_CONN
    { { "Connexion...", "Connecting...", "Conectando...",
        "Connessione...", "Verbinde..." } },
    // TR_ST_SEARCH
    { { "Recherche du reseau...", "Searching network...",
        "Buscando red...", "Ricerca rete...", "Suche Netzwerk..." } },
    // TR_ST_ASSOC
    { { "Association...", "Associating...", "Asociando...",
        "Associazione...", "Verbinde..." } },
    // TR_ST_IP
    { { "Adresse IP...", "IP address...", "Direccion IP...",
        "Indirizzo IP...", "IP-Adresse..." } },
    // TR_SLOT_LBL
    { { "Connexion", "Connection", "Conexion", "Connessione",
        "Verbindung" } },
    // TR_NO_SLOTS1
    { { "Aucun WiFi enregistre", "No WiFi registered",
        "Sin WiFi registrado", "Nessun WiFi salvato",
        "Kein WLAN gespeichert" } },
    // TR_NO_SLOTS2
    { { "Reglages Internet de la DSi", "DSi Internet settings",
        "Ajustes Internet de la DSi", "Impostazioni Internet DSi",
        "DSi-Interneteinstellungen" } },
    // TR_TWL1
    { { "WiFi WPA detecte", "WPA WiFi found", "WiFi WPA detectado",
        "WiFi WPA rilevato", "WPA-WLAN gefunden" } },
    // TR_TWL2
    { { "TWLMenu++ : Y puis mode DSi", "TWLMenu++: Y then DSi mode",
        "TWLMenu++: Y y modo DSi", "TWLMenu++: Y e modo DSi",
        "TWLMenu++: Y dann DSi-Modus" } },
};

const char* tr(int id) {
    if (id < 0 || id >= TR_COUNT) return "?";
    return strings[id].s[g_lang];
}
