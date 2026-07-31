#ifndef UCI_H
#define UCI_H

#include <sstream>
#include <streambuf>
#include <string>
#include <thread>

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
    void stopAndJoin();

    void cmdUfi();
    void cmdIsReady();
    void cmdPosition(std::istringstream& is);
    void cmdGo(std::istringstream& is);
    void cmdSetOption(std::istringstream& is);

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
    void disableLiveDisplay();
};

#endif // UCI_H
