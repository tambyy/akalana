#ifndef UCI_H
#define UCI_H

#include <atomic>
#include <sstream>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

#include "fanorona.h"
#include "search.h"
#include "tt.h"

// Défini dans uci.cpp : backend de std::cout/std::cerr pour le mode
// d'affichage "live" (voir UCI::cmdDisplay).
class LiveDisplayStreambuf;

/**
 * Interface texte inspirée du protocole UCI (Universal Chess Interface) de
 * Stockfish, adaptée aux règles et à la notation du Fanorona (voir
 * notation.h). Documentée sous le nom "UFI" (Fanorona UCI) pour éviter toute
 * confusion avec l'UCI d'échecs, dont elle reprend l'esprit sans en copier le
 * jeu de commandes complet (pas de threads de recherche multiples, pas de
 * ponder/register côté protocole - voir CLAUDE.md).
 *
 * Usage : lire des commandes sur stdin, écrire les réponses du protocole sur
 * stdout, et les diagnostics/erreurs sur stderr.
 */
class UCI
{
public:
    UCI();
    ~UCI();

    void loop();

private:
    Fanorona fanorona;
    Search search;
    Tt tt;

    // Recherche lancée par "go", tournant sur son propre thread pour que la
    // boucle principale reste disponible pour lire "stop" pendant ce temps.
    std::thread searchThread;

    // Arrête (si besoin) et attend la fin de la recherche en cours.
    // Doit être appelée avant toute commande qui touche fanorona/search
    // (position, ucinewgame, go, quit) pour éviter deux recherches
    // concurrentes sur le même Search.
    //
    // endVsMatch (true par défaut) : met aussi fin à un "vs" en cours
    // (vsRunning = false). cmdMove passe false ici : un "vs" avec un niveau 0
    // (humain, voir cmdVs) doit survivre aux propres coups de l'humain - seul
    // "stop" (et tout ce qui change la position/les réglages sous le "vs",
    // qui garde le comportement par défaut) doit vraiment y mettre fin.
    void stopAndJoin(bool endVsMatch = true);

    void cmdUfi();
    void cmdIsReady();
    void cmdNewGame();
    void cmdPosition(std::istringstream& is);
    void cmdGo(std::istringstream& is);
    void cmdSetOption(std::istringstream& is);

    // "vs <levelA> <levelB>" : fait s'affronter deux "IA" sur la position
    // courante, en alternant deux profondeurs de recherche selon le trait -
    // levelA pour les noirs, levelB pour les blancs - jusqu'à fin de partie
    // ou "stop". Un niveau à 0 désigne un humain à la place d'une IA de ce
    // côté (voir advanceVs) : c'est alors à lui de jouer via "move"/le mode
    // curseur, comme en dehors de tout "vs". vsRunning distingue "arrêter la
    // recherche du coup en cours" (search.stopSearching(), déjà le cas pour
    // un "go" isolé) de "ne pas enchaîner de coup supplémentaire après
    // celui-ci" - stopAndJoin(true) (le défaut) met les deux à l'arrêt.
    std::atomic<bool> vsRunning{false};
    int vsLevelBlack = 0;
    int vsLevelWhite = 0;
    void cmdVs(std::istringstream& is);

    // Fait avancer un "vs" en cours d'un coup si (et seulement si) c'est le
    // trait d'une IA (niveau non nul) : lance sa recherche sur searchThread
    // (comme "go depth <n> run"), qui rappelle advanceVs() une fois son coup
    // joué - la chaîne IA-vs-IA s'enchaîne ainsi toute seule. Si c'est le
    // trait de l'humain (niveau 0), ou si aucun "vs" n'est en cours, ou si la
    // partie est terminée, ne fait rien : appelée systématiquement après tout
    // coup qui termine un tour (fin de "vs"'s propre boucle IA, et par
    // cmdMove après un coup humain), donc doit pouvoir être un no-op la
    // plupart du temps sans se soucier du contexte d'appel.
    void advanceVs();

    // Pendant local, "un coup à la fois", de position/moves : reflète
    // directement l'API interactive de Fanorona (setSelectedPiecePosition /
    // moveSelectedPiece / closeMovementsSession) via les sous-commandes
    // from/to/percute/aspire/stop/check de "move", chaque étape étant validée
    // au préalable avec MovePicker plutôt que de faire confiance à l'appelant
    // (voir CLAUDE.md, "Commandes interactives") - sauf "check", qui reste un
    // aperçu non validé (ancien "removedpieces").
    void cmdMove(std::istringstream& is);

    // Regroupe les requêtes concernant la pièce actuellement sélectionnée
    // sous "selected", avec 4 sous-commandes chaînables comme pour "move" :
    // to (movablepositions), from (traveledpositions), moving
    // (sessionopened), position (getSelectedPieceCurrentPosition).
    void cmdSelected(std::istringstream& is);

    // Requête en lecture seule (aucune mutation de fanorona, donc pas de
    // stopAndJoin - même raisonnement que "d").
    void cmdMovablePieces();

    // Non-standard (pas dans l'UCI d'échecs) : rappelle les commandes
    // disponibles, pour un usage manuel/interactif.
    void cmdHelp();

    // Bascule entre l'affichage "classic" (défilement normal, comportement
    // historique) et "live" (le plateau reste toujours affiché en haut, et
    // chaque nouvelle ligne de sortie remplace la précédente au lieu de
    // s'accumuler - voir LiveDisplayStreambuf dans uci.cpp). Redirige
    // std::cout/std::cerr tant que le mode live est actif.
    bool liveDisplay = false;
    LiveDisplayStreambuf* liveStreambuf = nullptr;
    std::streambuf* originalCoutBuf = nullptr;
    std::streambuf* originalCerrBuf = nullptr;

    void cmdDisplay(std::istringstream& is);
    void enableLiveDisplay();
    void disableLiveDisplay();

    // Mode "curseur" du plateau, en affichage live uniquement : Tab pour
    // entrer/sortir, les flèches déplacent cursorPosition, Entrée choisit
    // "move from"/"move to" selon qu'une pièce est déjà sélectionnée, p/a
    // valent "move percute"/"move aspire", x vaut "move stop" (voir
    // UCI::readLiveLine dans uci.cpp). N'est utilisé que si l'entrée standard
    // est un vrai terminal interactif (voir loop()) - jamais en entrée
    // redirigée/pipée (scripts, tests), où readLiveLine n'est pas appelée.
    bool cursorMode = false;
    Bitboard cursorPosition = LAKABE;

    // Historique des commandes tapées normalement (hors mode curseur) en
    // affichage live, dans l'ordre - voir readLiveLine, qui y ajoute chaque
    // ligne non vide une fois validée (Entrée) et permet de le parcourir aux
    // flèches haut/bas comme le ferait un terminal en mode canonique.
    std::vector<std::string> commandHistory;

    // Lit une "ligne" en mode live : soit une ligne de commande classique
    // assemblée touche par touche (écho manuel, Tab bascule en mode curseur
    // au lieu d'être ajoutée à la ligne ; haut/bas parcourent commandHistory,
    // gauche/droite déplacent le curseur texte dans la ligne en cours pour
    // l'éditer - comportement par défaut d'un terminal, à réimplémenter ici
    // puisque la lecture se fait touche par touche, voir readLiveLine dans
    // uci.cpp), soit, en mode curseur, une commande "move ..." déjà
    // entièrement formée à partir d'une seule touche - renvoyée telle quelle
    // pour repasser par le même chemin de traitement (cmdMove) que n'importe
    // quelle commande tapée normalement. Renvoie false en cas de fin d'entrée.
    bool readLiveLine(std::string& line);
    void moveCursor(Vector direction);
    void enterCursorMode();
    void exitCursorMode();

    // Menu horizontal affiché sous le plateau, en mode curseur uniquement :
    // 'm' bascule dedans/dehors (voir readLiveLine). 3 entrées navigables aux
    // flèches gauche/droite - Mode (0), AI Black (1), AI White (2), indexées
    // par menuFocusIndex. Entrée ouvre le sous-menu de l'entrée focalisée
    // (ses choix - "Riatra"/"Vela black"/"Vela white" pour Mode, "0".."16"
    // pour AI Black/White - remplacent alors son affichage) ; gauche/droite y
    // naviguent à leur tour (menuSubmenuIndex) ; Entrée y applique
    // immédiatement le choix focalisé (fanorona.setMode/setVelaBlack pour
    // Mode, vsLevelBlack/vsLevelWhite + advanceVs() pour AI Black/White - un
    // niveau non nul y démarre/poursuit un "vs" comme le ferait la commande
    // "vs") et referme le sous-menu. Haut/bas et les autres touches du mode
    // curseur (p/a/x/i/r/n/q) sont sans effet tant que le menu est ouvert -
    // seul 'm' en ressort (annulant au passage un sous-menu resté ouvert,
    // sans appliquer son choix).
    bool menuMode = false;
    int menuFocusIndex = 0;
    bool menuSubmenuOpen = false;
    int menuSubmenuIndex = 0;

    void toggleMenuMode();
    void moveMenuFocus(int direction);
    void openMenuSubmenu();
    void applyMenuSelection();
    int currentMenuChoiceIndex(int itemIndex);
    std::string buildMenuText();
};

#endif // UCI_H
