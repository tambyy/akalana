#include "uci.h"
#include "notation.h"
#include "movepicker.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <stdexcept>

// _getch/_isatty/_fileno (CRT Microsoft, fournis par MinGW-w64 sous Windows) :
// seul usage non portable de ce fichier, propre au mode "curseur" de
// l'affichage live (voir UCI::readLiveLine) - le reste du protocole reste
// indépendant de la plateforme.
#include <conio.h>
#include <io.h>
#include <cstdlib>

namespace {
// Déclarée ici (définie plus bas, dans le même espace de noms anonyme -
// donc le même espace pour tout le fichier) : LiveDisplayStreambuf::redraw
// ci-dessous en a besoin avant sa définition complète.
Bitboard movablePiecesBitboard(const Fanorona& fanorona);
Bitboard movablePositionsBitboard(const Fanorona& fanorona);
} // namespace

// Backend de std::cout/std::cerr pour le mode d'affichage "live" (voir
// UCI::cmdDisplay) : au lieu de laisser le terminal accumuler un défilement
// sans fin, chaque ligne complète (caractère '\n') efface l'écran et
// réaffiche le plateau (fanorona, toujours à jour) suivi de cette dernière
// ligne. Portée globale (pas anonyme) : UCI::liveStreambuf n'en a qu'une
// déclaration avancée dans uci.h, elle doit donc désigner exactement ce type.
//
// Thread-safe (mutex) : le thread de recherche lancé par "go" écrit aussi
// sur std::cout/std::cerr pendant que le thread principal peut faire de même
// (ex: une commande "d" tapée pendant la recherche) - sans quoi la séquence
// "effacer + réafficher" (plusieurs écritures distinctes) pourrait s'entrelacer
// de façon illisible entre les deux threads.
class LiveDisplayStreambuf : public std::streambuf {
public:
    explicit LiveDisplayStreambuf(const Fanorona& fanorona) : fanorona(fanorona) {}

    // Efface l'écran et réaffiche le plateau seul (dernière ligne vide) -
    // appelé juste après qu'une commande a été saisie, avant son traitement.
    void clearLastOutput()
    {
        std::lock_guard<std::mutex> lock(mutex);
        lineBuffer.clear();
        lastLine.clear();
        redraw("");
    }

    // Redessine avec la dernière ligne déjà affichée inchangée, mais un
    // plateau recalculé sur son état actuel - utilisé quand fanorona change
    // sans qu'une nouvelle ligne de sortie ne le déclenche naturellement
    // ensuite (ex: "go run", qui applique le coup après avoir déjà imprimé
    // "search stop"/"gameover ...", donc sans plus rien écrire derrière).
    void refresh()
    {
        std::lock_guard<std::mutex> lock(mutex);
        redraw(lastLine);
    }

    // Met à jour la case en surbrillance (mode "curseur", voir
    // UCI::readLiveLine) et redessine aussitôt - newCursor reste actif (via
    // le membre cursor ci-dessous) pour tous les redessins suivants
    // (clearLastOutput/overflow compris), jusqu'au prochain appel. 0 efface
    // la surbrillance (sortie du mode curseur).
    void refreshWithCursor(Bitboard newCursor)
    {
        std::lock_guard<std::mutex> lock(mutex);
        cursor = newCursor;
        redraw(lastLine);
    }

    // Met à jour le texte du menu horizontal (mode "menu", voir
    // UCI::buildMenuText/readLiveLine) et redessine aussitôt - même principe
    // que refreshWithCursor : newMenuText reste actif (via le membre menuText
    // ci-dessous) pour tous les redessins suivants jusqu'au prochain appel.
    // "" (hors mode menu) n'ajoute rien à l'affichage.
    void refreshWithMenu(const std::string& newMenuText)
    {
        std::lock_guard<std::mutex> lock(mutex);
        menuText = newMenuText;
        redraw(lastLine);
    }

    // Mémorise le coup à indiquer par des flèches (voir Fanorona::toString)
    // la prochaine fois qu'une ligne "bestmove ..." est affichée - appelé par
    // UCI::UCI()'s iterationListener juste avant d'imprimer une telle ligne.
    // Ne redessine pas lui-même (la ligne "bestmove ..." elle-même,
    // imprimée juste après via std::cout, s'en charge à travers overflow()).
    void setPendingBestMove(const PieceMoveSession& session)
    {
        std::lock_guard<std::mutex> lock(mutex);
        pendingBestMove = session;
        hasPendingBestMove = true;
    }

    // Oublie le coup stashé - appelé une fois qu'une IA a fini de jouer ses
    // pièces (applySession()), pour que les flèches ne pointent plus un
    // mouvement déjà joué. Ne redessine pas lui-même : appelé juste avant le
    // refresh() qui suit déjà l'application du coup (cmdGo/advanceVs).
    void clearPendingBestMove()
    {
        std::lock_guard<std::mutex> lock(mutex);
        hasPendingBestMove = false;
    }

protected:
    int overflow(int ch) override
    {
        if (ch == std::char_traits<char>::eof()) {
            return ch;
        }

        std::lock_guard<std::mutex> lock(mutex);

        if (ch == '\n') {
            redraw(lineBuffer);
            lineBuffer.clear();
        } else {
            lineBuffer += static_cast<char>(ch);
        }

        return ch;
    }

private:
    // N'écrit jamais via std::cout/std::cerr (qui pointent justement vers ce
    // streambuf tant que le mode live est actif) : ça re-déclencherait
    // overflow() sur l'objet courant pendant que son mutex est déjà tenu par
    // l'appelant - std::fwrite sur le FILE* C stdout est indépendant.
    void redraw(const std::string& line)
    {
        lastLine = line;

        // Les flèches de bestMove ne sont montrées que tant que la dernière
        // ligne affichée EST une ligne "bestmove ..." - dès qu'une autre
        // sortie survient (erreur, "selectok", "gameover ...", une ligne
        // "bestmove ..." d'une AUTRE recherche pas encore stashée ici, etc.),
        // elles disparaissent d'elles-mêmes au prochain redraw, sans qu'il
        // soit nécessaire de les effacer explicitement ailleurs dans le code.
        const bool showBestMove = hasPendingBestMove && lastLine.rfind("bestmove ", 0) == 0;

        std::string screen = "\x1B[2J\x1B[H";
        screen += fanorona.toString(
                true,
                fanorona.getSelectedPieceCurrentPosition() ? movablePositionsBitboard(fanorona) : movablePiecesBitboard(fanorona),
                cursor,
                showBestMove ? &pendingBestMove : nullptr
        );
        screen += menuText;
        screen += '\n';
        screen += lastLine;
        screen += '\n';

        std::fwrite(screen.data(), 1, screen.size(), stdout);
        std::fflush(stdout);
    }

    const Fanorona& fanorona;
    std::string lineBuffer;
    std::string lastLine;
    Bitboard cursor = 0ull;
    std::string menuText;
    PieceMoveSession pendingBestMove;
    bool hasPendingBestMove = false;
    std::mutex mutex;
};

namespace {

// Est-ce que la pièce à piecePosition a au moins un coup possible (ce qui,
// via la règle de capture obligatoire déjà appliquée par MovePicker, exclut
// aussi les pièces qui pourraient bouger mais pas capturer si une autre pièce
// le peut) ? Reprend le principe de l'exemple movablePieces() fourni.
bool isPieceMovable(const Fanorona& fanorona, Bitboard piecePosition)
{
    MovePicker movePicker(fanorona);

    for (PieceMove pieceMove; movePicker.nextMove(pieceMove);) {
        if (pieceMove.piecePosition == piecePosition) {
            return true;
        }
    }

    return false;
}

// La pièce sélectionnée peut-elle se déplacer avec ce vector/percute
// précisément ? Reprend le principe de l'exemple movableVectors() fourni :
// on filtre l'itération complète de MovePicker par piecePosition, ce qui
// fonctionne aussi bien avant (session pas encore ouverte) qu'après le
// premier pas d'une chaîne de captures.
bool isMoveLegal(const Fanorona& fanorona, Bitboard piecePosition, Vector vector, bool percute)
{
    MovePicker movePicker(fanorona);

    for (PieceMove pieceMove; movePicker.nextMove(pieceMove);) {
        if (pieceMove.piecePosition == piecePosition && pieceMove.vector == vector && pieceMove.percute == percute) {
            return true;
        }
    }

    return false;
}

// Toutes les pièces ayant au moins un coup possible, sous forme de bitboard.
// Reprend l'exemple movablePieces() fourni tel quel.
Bitboard movablePiecesBitboard(const Fanorona& fanorona)
{
    Bitboard pieces = 0ull;

    MovePicker movePicker(fanorona);
    for (PieceMove pieceMove; movePicker.nextMove(pieceMove);) {
        pieces |= pieceMove.piecePosition;
    }

    return pieces;
}

Bitboard movablePositionsBitboard(const Fanorona& fanorona)
{
    const Bitboard selected = fanorona.getSelectedPieceCurrentPosition();
    if (!selected) {
        return 0ull;
    }

    Bitboard destinations = 0ull;

    MovePicker movePicker(fanorona);
    for (PieceMove pieceMove; movePicker.nextMove(pieceMove);) {
        if (pieceMove.piecePosition == selected) {
            destinations |= movePosition(selected, pieceMove.vector);
        }
    }

    return destinations;
}

// Si la partie est terminée, annonce le gagnant ("gameover black"/"gameover
// white") et retourne true. Fanorona::winner() est un booléen brut côté
// moteur, mais Search::search l'utilise comme "vrai si les noirs sont
// gagnants" (il le compare directement à getCurrentPlayerBlack(), qui suit la
// même convention que tous les autres booléens "...Black" de Fanorona) -
// c'est cette lecture qu'on assume ici pour choisir "black"/"white".
bool announceGameOverIfNeeded(const Fanorona& fanorona)
{
    if (fanorona.gameOver()) {
        std::cout << "gameover " << (fanorona.winner() ? "black" : "white") << std::endl;
        return true;
    }

    return false;
}

// Erreurs/diagnostics envoyés sur stderr : en rouge (ANSI SGR) pour les
// distinguer visuellement des réponses du protocole sur stdout - un terminal
// qui ne les interprète pas affichera les codes d'échappement tels quels.
constexpr const char* ANSI_RED = "\x1B[31m";
constexpr const char* ANSI_RESET = "\x1B[0m";

} // namespace

UCI::UCI()
{
    system("chcp 65001");
    std::cout << "FANORONA AKALANA ..." << std::endl;
    initMobableBitboard();
    generateAllOccupations();
    initAttack();
    search.setTt(&tt);
    search.setMaxEvaluationTime(12000);
    search.setLevel(6);

    // Rapporte la progression de la recherche au fil de l'iterative
    // deepening (appelé depuis le thread de "go", voir cmdGo) : une ligne
    // par profondeur atteinte, au même format "bestmove <iteration> <noeuds>
    // <temps> <mouvements>" que le bestmove final imprimé par cmdGo une fois
    // evaluate() terminé (qui peut malgré tout différer légèrement - tirage
    // aléatoire parmi les meilleurs coups à égalité, voir Search::evaluate).
    search.setIterationListener([this](unsigned int depth, unsigned int nodes, const PieceMoveSession& bestMove, unsigned int elapsedMs) {
        // Stashé AVANT d'imprimer la ligne "bestmove ..." : c'est cette
        // ligne, une fois traitée par LiveDisplayStreambuf::overflow(), qui
        // déclenche le redraw montrant les flèches (voir
        // LiveDisplayStreambuf::redraw()/setPendingBestMove).
        if (liveDisplay) {
            liveStreambuf->setPendingBestMove(bestMove);
        }

        std::cout << "bestmove " << depth << " " << nodes << " " << elapsedMs << " " << moveToDisplayString(bestMove) << std::endl;
    });

    std::cout << "Ready, have fun :) !" << std::endl;

    // std::cout << pretty(fanorona.getBlackBitboard(), true) << std::endl << std::endl;
    // std::cout << pretty(symmetricXPosition(fanorona.getBlackBitboard()), true) << std::endl << std::endl;
    // std::cout << pretty(symmetricYPosition(fanorona.getBlackBitboard()), true) << std::endl << std::endl;
    // std::cout << pretty(symmetricXYPosition(fanorona.getBlackBitboard()), true) << std::endl << std::endl;

    enableLiveDisplay();
    enterCursorMode();
}

UCI::~UCI()
{
    stopAndJoin();
    disableLiveDisplay();
}

void UCI::stopAndJoin(bool endVsMatch)
{
    // vsRunning d'abord (si demandé) : ça empêche le thread de relancer une
    // recherche pour le coup suivant une fois celle en cours interrompue par
    // stopSearching() ci-dessous. cmdMove passe false : un "vs" avec un
    // niveau 0 (humain) doit survivre aux coups de l'humain lui-même.
    //
    // exchange (pas juste "= false") pour savoir si un "vs" tournait
    // effectivement encore : "vs stop" doit être imprimé une fois pour toute
    // interruption externe du match (ici), qu'il ait été en train de
    // chercher ou simplement en pause en attendant un coup humain - le seul
    // autre cas où vsRunning passe à false (fin de partie naturelle, dans
    // advanceVs) est déjà signalé par "gameover black/white", donc ne
    // duplique pas ce message ici.
    if (endVsMatch && vsRunning.exchange(false) && !liveDisplay) {
        std::cout << "vs stop" << std::endl;
    }

    if (searchThread.joinable()) {
        search.stopSearching();
        searchThread.join();
    }
}

void UCI::cmdUfi()
{
    std::cout << "id name Fanorona Akalana" << std::endl;
    std::cout << "id author RAKOTONDRABE Tamby Roméo" << std::endl;
    std::cout << "ufiok" << std::endl;
}

void UCI::cmdNewGame()
{
    stopAndJoin();
    fanorona = Fanorona();
    tt.clear();
    liveStreambuf->refresh();

    if (vsLevelBlack > 0 || vsLevelWhite > 0) {
        vsRunning = true;
        advanceVs();
    }
}

void UCI::cmdPosition(std::istringstream& is)
{
    stopAndJoin();

    std::string token;
    is >> token;

    if (token == "startpos") {
        fanorona.clear();
        fanorona.addPieces(INITIAL_BLACK_POSITION, true);
        fanorona.addPieces(INITIAL_WHITE_POSITION, false);
    } else if (token == "fen") {
        // Fanorona n'a pas de FEN standard : format minimal maison,
        // trois jetons décimaux/hexadécimaux (préfixe "0x" accepté) :
        //   position fen <bitboard_noir> <bitboard_blanc> <trait: b|w>
        std::string blackToken, whiteToken, turnToken;

        if (!(is >> blackToken >> whiteToken >> turnToken)) {
            std::cerr << ANSI_RED << "Malformed fen: expected <black> <white> <b|w>" << ANSI_RESET << std::endl;
            return;
        }

        try {
            const Bitboard black = static_cast<Bitboard>(std::stoull(blackToken, nullptr, 0));
            const Bitboard white = static_cast<Bitboard>(std::stoull(whiteToken, nullptr, 0));
            const bool blackTurn = !turnToken.empty() && (turnToken[0] == 'b' || turnToken[0] == 'B');

            fanorona.clear();
            fanorona.addPieces(black, true);
            fanorona.addPieces(white, false);
            fanorona.setFirstPlayerBlack(blackTurn);
        } catch (const std::exception&) {
            std::cerr << ANSI_RED << "Malformed fen: invalid bitboard literal" << ANSI_RESET << std::endl;
            return;
        }
    } else {
        std::cerr << ANSI_RED << "Unknown position subcommand: " << token << ANSI_RESET << std::endl;
        return;
    }

    if (is >> token && token == "moves") {
        std::string moveToken;
        PieceMoveSession session;

        while (is >> moveToken) {
            if (!findMoveByString(fanorona, moveToken, session)) {
                std::cerr << ANSI_RED << "Illegal move: " << moveToken << ANSI_RESET << std::endl;
                break;
            }

            applySession(fanorona, session);
        }
    }
}

void UCI::cmdGo(std::istringstream& is)
{
    stopAndJoin();

    // movetime est une contrainte propre à cet appel de "go" : on repart
    // sans limite de temps à chaque fois, sauf si celle-ci est redonnée.
    // "depth" (Search::level) se comporte comme un réglage qui persiste
    // d'un "go" à l'autre tant qu'il n'est pas redéfini.
    // search.setMaxEvaluationTime(0);

    // "run" : une fois la recherche terminée (naturellement ou via "stop"),
    // jouer directement le bestmove trouvé sur fanorona au lieu de se
    // contenter de l'annoncer - via applySession(), la même API interactive
    // que "position ... moves ..." (setSelectedPiecePosition/
    // moveSelectedPiece/closeMovementsSession).
    bool run = false;

    std::string token;
    while (is >> token) {
        if (token == "time") {
            int milliseconds = 0;
            is >> milliseconds;
            search.setMaxEvaluationTime(milliseconds);
        } else if (token == "depth") {
            int depth = 0;
            is >> depth;
            // Search::setLevel ne borne qu'au-dessus (max 32) : une
            // profondeur <= 0 laisserait la boucle d'iterative deepening ne
            // tourner aucune fois et Search::evaluate lirait un résultat non
            // initialisé. On protège ici l'entrée venant du protocole texte.
            search.setLevel(std::min(std::max(depth, 1), 16));
        } else if (token == "run") {
            run = true;
        }
    }

    searchThread = std::thread([this, run]() {
        PieceMoveSession* best = search.evaluate(fanorona);

        if (!liveDisplay) {
            std::cout << "search stop" << std::endl;
        }
        
        if (run) {
            applySession(fanorona, *best);
            announceGameOverIfNeeded(fanorona);

            // "search stop"/"gameover ..." ci-dessus ont déjà déclenché un
            // réaffichage, mais AVANT (ou avec) l'état d'AVANT ce coup pour
            // le premier, puisque applySession() n'a lieu qu'après. Sans ce
            // réaffichage supplémentaire, le plateau resterait périmé en
            // mode live tant qu'aucune nouvelle ligne n'est imprimée.
            if (liveDisplay) {
                // Le coup indiqué par les flèches vient d'être joué : ne
                // plus les montrer (voir clearPendingBestMove), sans quoi
                // elles resteraient affichées - lastLine est encore la
                // dernière ligne "bestmove ...", inchangée depuis - pour un
                // coup déjà appliqué au lieu d'un coup encore à jouer.
                liveStreambuf->clearPendingBestMove();
                liveStreambuf->refresh();
            }
        }
    });
}

// Fait s'affronter deux "IA" sur la position courante en alternant les
// profondeurs levelA (noirs) / levelB (blancs) à chaque tour - l'équivalent
// d'enchaîner "go depth <levelA|B> run" soi-même à chaque coup, jusqu'à fin
// de partie ou "stop" (voir vsRunning dans uci.h). Un niveau à 0 signifie
// humain plutôt qu'IA de ce côté (voir advanceVs) - c'est alors à l'humain de
// jouer via "move"/le mode curseur comme d'habitude, ce qui déclenchera à son
// tour la réponse automatique de l'IA adverse une fois son coup terminé.
// N'importe pas/ne réinitialise pas la position : "new"/"position" avant
// "vs" si une partie fraîche est voulue.
void UCI::cmdVs(std::istringstream& is)
{
    stopAndJoin();

    int levelA = 0, levelB = 0;
    if (!(is >> levelA >> levelB)) {
        std::cerr << ANSI_RED << "Usage: vs <levelA> <levelB>" << ANSI_RESET << std::endl;
        return;
    }

    // 0 = humain de ce côté (voir advanceVs), sinon même bornage que
    // "go depth"/"setopt sdepth" (1..16) et pour la même raison : une
    // profondeur <= 0 laisserait l'iterative deepening ne tourner aucune fois.
    vsLevelBlack = levelA == 0 ? 0 : std::min(std::max(levelA, 1), 16);
    vsLevelWhite = levelB == 0 ? 0 : std::min(std::max(levelB, 1), 16);

    vsRunning = true;
    advanceVs();
}

void UCI::advanceVs()
{
    // searchThread.joinable() : soit une recherche IA tourne déjà (elle
    // enchaîne toute seule ci-dessous tant que ce sont des IA, rien à faire
    // ici), soit un thread précédent a fini sans avoir encore été rejoint -
    // le prochain stopAndJoin() (systématique en tête de toute commande qui
    // touche fanorona/search, y compris cmdMove) s'en chargera avant que quoi
    // que ce soit d'autre ne puisse rappeler advanceVs().
    if (!vsRunning || fanorona.gameOver() || searchThread.joinable()) {
        return;
    }

    if ((fanorona.getCurrentPlayerBlack() ? vsLevelBlack : vsLevelWhite) == 0) {
        // Trait à l'humain : rien à faire ici, on attend son "move" (ou
        // l'équivalent synthétisé par le mode curseur), qui rappellera
        // advanceVs() une fois son tour terminé.
        return;
    }

    searchThread = std::thread([this]() {
        // Enchaîne tant que le trait reste à une IA (niveau non nul) et que
        // la partie n'est pas finie ; s'arrête (sans se rejoindre elle-même -
        // ce thread EST searchThread, l'auto-rejoindre provoquerait
        // std::terminate) dès que c'est au tour de l'humain : un futur "move"
        // de sa part rappellera advanceVs(), qui relancera alors un nouveau
        // thread si besoin - c'est ainsi qu'IA-vs-IA s'enchaîne toute seule
        // tout en laissant la main à un humain quand son tour arrive.
        while (vsRunning && !fanorona.gameOver()) {
            const int level = fanorona.getCurrentPlayerBlack() ? vsLevelBlack : vsLevelWhite;
            if (level == 0) {
                break;
            }

            search.setLevel(level);

            // Toujours appliqué même si le coup a été interrompu par "stop"
            // (search.evaluate() renvoie alors le meilleur coup trouvé
            // jusque-là) - même comportement que "go run", voir cmdGo.
            PieceMoveSession* best = search.evaluate(fanorona);
            applySession(fanorona, *best);

            if (liveDisplay) {
                // Le coup indiqué par les flèches vient d'être joué : ne
                // plus les montrer (voir clearPendingBestMove/cmdGo).
                liveStreambuf->clearPendingBestMove();
                liveStreambuf->refresh();
            }

            if (announceGameOverIfNeeded(fanorona)) {
                // Pas de "vs stop" ici : "gameover black/white" ci-dessus
                // signale déjà sans ambiguïté la fin du match. stopAndJoin()
                // se charge de l'imprimer pour toute AUTRE interruption
                // (explicite via "stop", ou implicite via une commande qui
                // en démarre une nouvelle) - vsRunning est déjà à false ici,
                // donc son futur appel à exchange(false) ne le réimprimera
                // pas non plus.
                vsRunning = false;
                break;
            }
        }
    });
}

void UCI::cmdSetOption(std::istringstream& is)
{
    // fanorona est partagée avec le thread de recherche (Search::evaluate en
    // copie une partie au tout début) : s'assurer qu'aucune recherche n'est
    // en train de démarrer avant de la modifier ici.
    stopAndJoin();

    std::string token, name, value;

    // setopt <name> <value>
    is >> name >> value;

    std::transform(value.begin(), value.end(), value.begin(),
                    [](unsigned char c) { return std::tolower(c); });

    if (name == "mode") {
        fanorona.setMode(value == "vela" ? MODE_VELA : MODE_RIATRA);
        if (value == "vela") {
            std::string vela;
            is >> vela;

            fanorona.setVelaBlack(vela == "black");
        }
    } else if (name == "first") {
        // Choisit qui joue en premier (et donc, à qui c'est le tour tout de
        // suite : setFirstPlayerBlack met aussi currentPlayerBlack à jour).
        fanorona.setFirstPlayerBlack(value == "black");
    } else if (name == "stime") {
        // Équivalent de "go time <ms>", mais sans lancer de recherche : utile
        // pour préréger la limite de temps avant un futur "go" (ex: depuis le
        // mode curseur, où "i"/"r" envoient juste "go"/"go run" sans
        // argument). Ne touche pas à cmdGo, qui garde son propre "time".
        try {
            search.setMaxEvaluationTime(std::stoi(value));
        } catch (const std::exception&) {
            std::cerr << ANSI_RED << "Malformed stime value: " << value << ANSI_RESET << std::endl;
        }
    } else if (name == "sdepth") {
        // Équivalent de "go depth <n>", même raisonnement que "stime" -
        // même bornage (1..16) que celui de cmdGo, pour rester cohérent.
        try {
            const int depth = std::stoi(value);
            search.setLevel(std::min(std::max(depth, 1), 16));
        } catch (const std::exception&) {
            std::cerr << ANSI_RED << "Malformed sdepth value: " << value << ANSI_RESET << std::endl;
        }
    }
}

// Combine setSelectedPiecePosition/moveSelectedPiece/closeMovementsSession
// sous un seul verbe "move", avec 3 sous-commandes chaînables sur une même
// ligne ou envoyées une par une sur des lignes séparées (l'état - pièce
// sélectionnée, session ouverte - vit dans fanorona entre deux appels) :
//
//   move from <case>                 - setSelectedPiecePosition
//   move to <case> [p|a]             - moveSelectedPiece ; la lettre est
//                                       optionnelle, déduite automatiquement
//                                       sauf ambiguïté réelle (percute ET
//                                       aspire légaux pour ce vecteur)
//   move percute <case>              - équivalent à "to <case> p" (explicite)
//   move aspire <case>               - équivalent à "to <case> a" (explicite)
//   move stop                        - closeMovementsSession
//   move check <case> [p|a]          - aperçu : Fanorona::removedPieces sans
//                                       déplacer la pièce (letter optionnelle,
//                                       défaut aspire) ; PAS validé par
//                                       MovePicker, contrairement à to/percute
//                                       /aspire (ancien "removedpieces")
//
// ex: "move from A1 to B2 to C1 stop", "move from A1 percute B2 aspire C1
// stop", ou séparément "move from A1" puis "move to B2" (ou "move percute
// B2") puis "move to C1" puis "move stop".
void UCI::cmdMove(std::istringstream& is)
{
    if (search.isSearching()) {
        return;
    }

    // false : ne met pas fin à un "vs" en cours (voir cmdVs/advanceVs) -
    // un humain (niveau 0 côté "vs") doit pouvoir jouer ses propres coups
    // sans arrêter le match ; seuls stopSearching()+join (une éventuelle
    // recherche IA en cours d'un tour précédent, déjà terminée si c'était au
    // tour de l'humain) ont lieu ici.
    stopAndJoin(false);

    std::string subToken;
    while (is >> subToken) {
        if (subToken == "from") {
            std::string squareToken;
            is >> squareToken;

            const Bitboard square = stringToSquare(squareToken);
            // if (square == 0ull) {
            //     std::cerr << ANSI_RED << "Invalid square: " << squareToken << ANSI_RESET << std::endl;
            //     return;
            // }

            if (fanorona.isMovementSessionOpened()) {
                std::cerr << ANSI_RED << "Cannot select: a movement session is already open (move to/stop first)" << ANSI_RESET << std::endl;
                return;
            }

            if (square != 0ull && !isPieceMovable(fanorona, square)) {
                std::cerr << ANSI_RED << "Illegal selection: no legal move for the piece at " << squareToken << ANSI_RESET << std::endl;
                return;
            }

            // Garanti true ici (aucune session ouverte, cf. vérification ci-dessus).
            fanorona.setSelectedPiecePosition(square);
            std::cout << "selectok" << std::endl;
        } else if (subToken == "to" || subToken == "percute" || subToken == "aspire" || subToken == ">" || subToken == "<") {
            std::string squareToken;
            is >> squareToken;

            const Bitboard dest = stringToSquare(squareToken);
            if (dest == 0ull) {
                std::cerr << ANSI_RED << "Invalid square: " << squareToken << ANSI_RESET << std::endl;
                return;
            }

            const Bitboard origin = fanorona.getSelectedPieceCurrentPosition();
            const Vector vector = vectorBetween(origin, dest);

            if (vector == NULL_VECTOR) {
                std::cerr << ANSI_RED << "Illegal move: " << squareToken << ANSI_RESET << std::endl;
                return;
            }

            // "percute"/">" et "aspire"/"<" sont des synonymes explicites de
            // "to <case> p"/"to <case> a" : le type de capture est déjà donné
            // par le verbe, pas besoin de regarder plus loin dans le flux.
            bool hasExplicitLetter = subToken != "to";
            bool explicitPercute = subToken == "percute" || subToken == ">";

            if (subToken == "to") {
                // La lettre p|a est optionnelle : on regarde le jeton suivant,
                // et on le remet dans le flux (seekg) si ce n'en est pas une -
                // ni les mots-clés from/to/percute/aspire/stop, ni ">"/"<", ne
                // peuvent être confondus avec "p"/"a".
                const std::streampos savedPos = is.tellg();
                std::string letterToken;
                const bool peeked = static_cast<bool>(is >> letterToken);
                is.clear();

                if (peeked && letterToken.size() == 1 &&
                    (letterToken[0] == 'p' || letterToken[0] == 'P' || letterToken[0] == 'a' || letterToken[0] == 'A')) {
                    hasExplicitLetter = true;
                    explicitPercute = (letterToken[0] == 'p' || letterToken[0] == 'P');
                } else if (peeked) {
                    is.seekg(savedPos);
                }
            }

            bool percute;

            if (hasExplicitLetter) {
                percute = explicitPercute;

                if (!isMoveLegal(fanorona, origin, vector, percute)) {
                    std::cerr << ANSI_RED << "Illegal move: " << squareToken << " " << (percute ? "percute" : "aspire") << ANSI_RESET << std::endl;
                    return;
                }
            } else {
                const bool percuteLegal = isMoveLegal(fanorona, origin, vector, true);
                const bool aspireLegal = isMoveLegal(fanorona, origin, vector, false);

                if (percuteLegal && aspireLegal) {
                    std::cerr << ANSI_RED << "Ambiguous move to " << squareToken
                              << ": both percute and aspire capture are legal here, specify \"percute "
                              << squareToken << "\" or \"aspire " << squareToken << "\"" << ANSI_RESET << std::endl;
                    return;
                } else if (percuteLegal) {
                    percute = true;
                } else if (aspireLegal) {
                    percute = false;
                } else {
                    std::cerr << ANSI_RED << "Illegal move: " << squareToken << ANSI_RESET << std::endl;
                    return;
                }
            }

            const Bitboard removed = fanorona.moveSelectedPiece(vector, percute);
            std::cout << "removed " << squaresToString(removed) << std::endl;

            const bool sessionClosed = !fanorona.isMovementSessionOpened();
            if (sessionClosed) {
                std::cout << "move stop" << std::endl;
            }

            if (announceGameOverIfNeeded(fanorona)) {
                return;
            }

            // Le tour n'est terminé (et donc potentiellement transmis à une
            // IA d'un "vs" en cours, voir advanceVs) que si la session s'est
            // refermée - tant qu'elle reste ouverte (chaîne de captures),
            // c'est toujours à ce même joueur (l'humain) de continuer.
            if (sessionClosed) {
                advanceVs();
            }
        } else if (subToken == "stop") {
            const bool wasOpen = fanorona.closeMovementsSession();
            if (wasOpen) {
                std::cout << "move stop" << std::endl;
            }

            if (announceGameOverIfNeeded(fanorona)) {
                return;
            }

            // closeMovementsSession() force la fin du tour : potentiellement
            // le trait d'une IA d'un "vs" en cours, voir advanceVs.
            advanceVs();
        } else if (subToken == "check") {
            // Aperçu seul (ancien "removedpieces") : n'appelle pas
            // moveSelectedPiece, ne mute rien, et n'est PAS validé par
            // MovePicker - contrairement à to/percute/aspire, il rapporte ce
            // qu'un vecteur/percute donné éliminerait même hors chemin légal.
            std::string squareToken;
            is >> squareToken;

            const Bitboard dest = stringToSquare(squareToken);
            if (dest == 0ull) {
                std::cerr << ANSI_RED << "Invalid square: " << squareToken << ANSI_RESET << std::endl;
                return;
            }

            const Vector vector = vectorBetween(fanorona.getSelectedPieceCurrentPosition(), dest);
            if (vector == NULL_VECTOR) {
                std::cerr << ANSI_RED << "Invalid destination for the selected piece: " << squareToken << ANSI_RESET << std::endl;
                return;
            }

            // Lettre p|a optionnelle (défaut : aspire), avec le même peek
            // que "to" pour ne pas avaler le sous-token suivant sur la ligne.
            bool percute = false;

            const std::streampos savedPos = is.tellg();
            std::string letterToken;
            const bool peeked = static_cast<bool>(is >> letterToken);
            is.clear();

            if (peeked && letterToken.size() == 1 &&
                (letterToken[0] == 'p' || letterToken[0] == 'P' || letterToken[0] == 'a' || letterToken[0] == 'A')) {
                percute = (letterToken[0] == 'p' || letterToken[0] == 'P');
            } else if (peeked) {
                is.seekg(savedPos);
            }

            std::cout << "check " << squaresToString(fanorona.removedPieces(vector, percute)) << std::endl;
        } else {
            std::cerr << ANSI_RED << "Unknown move subcommand: " << subToken << ANSI_RESET << std::endl;
            return;
        }
    }
}

// Requêtes sur la pièce actuellement sélectionnée, chaînables comme pour
// "move" (ex: "selected to from moving position") ou envoyées une par une :
//
//   selected to        - destinations possibles (movablepositions), via
//                         MovePicker filtré par piecePosition, comme
//                         movableVectors()
//   selected from       - cases déjà parcourues cette chaîne (getTraveledPositions)
//   selected moving      - une chaîne de captures est-elle en cours (isMovementSessionOpened)
//   selected position    - case actuelle de la pièce sélectionnée (getSelectedPieceCurrentPosition)
void UCI::cmdSelected(std::istringstream& is)
{
    // getSelectedPieceCurrentPosition() (== isMovementSessionOpened()) n'est non-nul que
    // si une pièce a été sélectionnée ET a déjà bougé au moins une fois cette
    // chaîne ; sans ça, les sous-commandes ci-dessous n'ont rien à rapporter.
    if (!fanorona.getSelectedPieceCurrentPosition()) {
        std::cerr << ANSI_RED << "No piece selected: use \"move from <square>\" first" << ANSI_RESET << std::endl;
        return;
    }

    std::string subToken;

    if (!(is >> subToken)) {
        const Bitboard selected = fanorona.getSelectedPieceCurrentPosition();
        std::cout << "selected pos " << (selected == 0ull ? "none" : squareToString(selected)) << std::endl;
    } else {
        do {
            if (subToken == "to") {
                Bitboard destinations = movablePositionsBitboard(fanorona);

                std::cout << "selected to " << squaresToString(destinations) << std::endl;
            } else if (subToken == "from") {
                std::cout << "selected from " << squaresToString(fanorona.getTraveledPositions()) << std::endl;
            } else if (subToken == "moving") {
                std::cout << "selected moving " << (fanorona.isMovementSessionOpened() ? "true" : "false") << std::endl;
            } else if (subToken == "pos") {
                const Bitboard selected = fanorona.getSelectedPieceCurrentPosition();
                std::cout << "selected pos " << (selected == 0ull ? "none" : squareToString(selected)) << std::endl;
            } else {
                std::cerr << ANSI_RED << "Unknown selected subcommand: " << subToken << ANSI_RESET << std::endl;
                return;
            }
        } while (is >> subToken);
    }
}

void UCI::cmdMovablePieces()
{
    std::cout << "movable " << squaresToString(movablePiecesBitboard(fanorona)) << std::endl;
}

// display live      - plateau toujours affiché en haut, dernière ligne de
//                      sortie seule en dessous (voir LiveDisplayStreambuf)
// display classic    - défilement normal (comportement historique), défaut
void UCI::cmdDisplay(std::istringstream& is)
{
    // Bascule std::cout/std::cerr vers/depuis liveStreambuf, et le détruit
    // en repassant en "classic" : le thread de recherche lancé par "go"
    // écrit aussi sur ces flux, donc s'assurer qu'aucune recherche n'est en
    // cours avant d'y toucher (même raisonnement que cmdPosition/cmdSetOption).
    stopAndJoin();

    std::string mode;
    std::string cursor;
    is >> mode;

    if (mode == "live") {
        enableLiveDisplay();

        is >> cursor;
        if (cursor == "cursor") {
            enterCursorMode();
        }
    } else if (mode == "classic") {
        disableLiveDisplay();
    } else {
        std::cerr << ANSI_RED << "Unknown display mode: " << mode << " (expected live|classic)" << ANSI_RESET << std::endl;
    }
}

void UCI::enableLiveDisplay()
{
    if (liveDisplay) {
        return;
    }

    liveDisplay = true;
    liveStreambuf = new LiveDisplayStreambuf(fanorona);
    originalCoutBuf = std::cout.rdbuf(liveStreambuf);
    originalCerrBuf = std::cerr.rdbuf(liveStreambuf);

    liveStreambuf->clearLastOutput();
}

void UCI::disableLiveDisplay()
{
    if (!liveDisplay) {
        return;
    }

    std::cout.rdbuf(originalCoutBuf);
    std::cerr.rdbuf(originalCerrBuf);

    delete liveStreambuf;
    liveStreambuf = nullptr;
    liveDisplay = false;

    // Pas de mode curseur sans plateau live à surligner ; évite aussi un état
    // périmé (cursorMode resterait vrai) si live est réactivé plus tard.
    cursorMode = false;
}

// Voir la déclaration dans uci.h pour la vue d'ensemble du mode curseur.
// _getch() lit une touche à la fois sans jamais l'échoter (contrairement au
// mode canonique du terminal, sur lequel std::getline s'appuie d'habitude) :
// c'est le prix à payer pour détecter Tab de façon fiable dès qu'elle est
// pressée (avant Entrée), plutôt que de compter sur le terminal pour la
// transmettre telle quelle (rien ne le garantit : certains terminaux Windows
// l'interceptent pour la complétion de noms de fichiers en mode canonique).
bool UCI::readLiveLine(std::string& line)
{
    line.clear();

    // Édition de ligne (hors mode curseur uniquement, voir plus bas) :
    // position du curseur texte dans line (0..line.size()), et navigation
    // dans commandHistory - historyIndex vaut commandHistory.size() tant
    // qu'on n'y navigue pas (la ligne en cours d'édition fait foi) ;
    // savedLine mémorise cette ligne en cours dès la première remontée
    // (flèche haut), pour la restituer en redescendant (flèche bas) jusqu'au
    // bout de l'historique - comportement standard d'un terminal.
    std::string::size_type cursorInLine = 0;
    std::string::size_type historyIndex = commandHistory.size();
    std::string savedLine;

    // Remplace tout le contenu affiché de la ligne en cours par newContent
    // (utilisé par haut/bas ci-dessous) : revient au début de la ligne,
    // efface jusqu'à la fin, affiche newContent, place le curseur texte à sa
    // fin - comme le ferait un terminal en mode canonique.
    auto replaceLine = [&](const std::string& newContent) {
        for (std::string::size_type i = 0; i < cursorInLine; ++i) {
            std::fputc('\b', stdout);
        }

        std::fputs("\x1B[K", stdout);
        std::fputs(newContent.c_str(), stdout);
        std::fflush(stdout);

        line = newContent;
        cursorInLine = line.size();
    };

    while (true) {
        const int ch = _getch();

        if (cursorMode) {
            if (ch == EOF) {
                return false;
            }

            if (ch == 'm' || ch == 'M') {
                toggleMenuMode();
                continue;
            }

            if (ch == 0 || ch == 0xE0) {
                // Touche spéciale (flèches, F1..) : préfixée par un octet
                // "touche étendue" avant le vrai code, sur Windows.
                const int ext = _getch();

                if (menuMode) {
                    // Menu ouvert : gauche/droite naviguent (entre les 3
                    // entrées, ou entre les choix du sous-menu ouvert - voir
                    // moveMenuFocus) ; haut/bas sans effet.
                    if (ext == 75) {
                        moveMenuFocus(-1); // Left
                    } else if (ext == 77) {
                        moveMenuFocus(1); // Right
                    }
                } else {
                    switch (ext) {
                    case 72: moveCursor(TOP);    break; // Up
                    case 80: moveCursor(BOTTOM); break; // Down
                    case 75: moveCursor(LEFT);   break; // Left
                    case 77: moveCursor(RIGHT);  break; // Right
                    default: break;
                    }
                }

                continue;
            }

            if (menuMode) {
                // Menu ouvert : Entrée ouvre le sous-menu de l'entrée
                // focalisée, ou y applique le choix focalisé s'il est déjà
                // ouvert (voir openMenuSubmenu/applyMenuSelection). Tout le
                // reste (Tab, p/a/x/i/r/n/q) est sans effet tant qu'on est
                // dans le menu - seul 'm' (traité plus haut) en ressort.
                if (ch == '\r' || ch == '\n') {
                    if (menuSubmenuOpen) {
                        applyMenuSelection();
                    } else {
                        openMenuSubmenu();
                    }
                }

                continue;
            }

            if (ch == '\t') {
                exitCursorMode();
                continue;
            }

            if (ch == '\r' || ch == '\n') {
                // Pas de pièce déjà sélectionnée => le curseur choisit la
                // pièce à jouer ("move from"), sinon sa destination ("move
                // to", percute/aspire auto-détecté comme d'habitude par
                // cmdMove). Erreurs (case vide/illégale, etc.) rapportées
                // normalement par cmdMove, sans traitement spécial ici.
                line = fanorona.getSelectedPieceCurrentPosition() == cursorPosition ?
                        "move from " + squareToString(0ull) :
                        fanorona.getSelectedPieceCurrentPosition()
                        ? "move to " + squareToString(cursorPosition)
                        : "move from " + squareToString(cursorPosition);
                return true;
            }

            if (ch == 'p' || ch == 'P') {
                line = "move percute " + squareToString(cursorPosition);
                return true;
            }

            if (ch == 'a' || ch == 'A') {
                line = "move aspire " + squareToString(cursorPosition);
                return true;
            }

            if (ch == 'x' || ch == 'X') {
                line = "move stop";
                return true;
            }

            if (ch == 'i' || ch == 'I') {
                line = "go depth 16";
                return true;
            }

            if (ch == 'r' || ch == 'R') {
                line = "go run";
                return true;
            }

            if (ch == 'n' || ch == 'N') {
                line = "new";
                return true;
            }

            if (ch == 'q' || ch == 'Q') {
                line = "quit";
                return true;
            }

            continue;
        }

        // Hors mode curseur : accumulation "ligne" classique, avec écho
        // manuel (_getch() n'échote rien), édition (backspace, insertion/
        // suppression à la position du curseur texte) et historique -
        // comportement par défaut d'un terminal en mode canonique, à
        // réimplémenter nous-mêmes puisqu'on lit touche par touche (voir
        // le commentaire de fonction ci-dessus). Un Tab bascule en mode
        // curseur au lieu de rejoindre la ligne.
        if (ch == EOF) {
            return false;
        }

        if (ch == '\t') {
            enterCursorMode();
            continue;
        }

        if (ch == '\r' || ch == '\n') {
            std::fputc('\n', stdout);
            std::fflush(stdout);

            if (!line.empty()) {
                commandHistory.push_back(line);
            }

            return true;
        }

        if (ch == '\b' || ch == 127) {
            if (cursorInLine > 0) {
                --cursorInLine;
                line.erase(cursorInLine, 1);

                std::fputc('\b', stdout);
                std::fputs("\x1B[K", stdout);
                std::fputs(line.c_str() + cursorInLine, stdout);
                for (std::string::size_type i = cursorInLine; i < line.size(); ++i) {
                    std::fputc('\b', stdout);
                }
                std::fflush(stdout);
            }

            continue;
        }

        if (ch == 0 || ch == 0xE0) {
            switch (_getch()) {
            case 72: // Up : commande précédente de l'historique
                if (!commandHistory.empty() && historyIndex > 0) {
                    if (historyIndex == commandHistory.size()) {
                        savedLine = line;
                    }

                    replaceLine(commandHistory[--historyIndex]);
                }
                break;
            case 80: // Down : commande suivante, ou ligne en cours restituée
                     // une fois revenu au bout de l'historique
                if (historyIndex < commandHistory.size()) {
                    ++historyIndex;
                    replaceLine(historyIndex == commandHistory.size() ? savedLine : commandHistory[historyIndex]);
                }
                break;
            case 75: // Left : déplace le curseur texte d'une case vers la gauche
                if (cursorInLine > 0) {
                    --cursorInLine;
                    std::fputs("\x1B[D", stdout);
                    std::fflush(stdout);
                }
                break;
            case 77: // Right : déplace le curseur texte d'une case vers la droite
                if (cursorInLine < line.size()) {
                    ++cursorInLine;
                    std::fputs("\x1B[C", stdout);
                    std::fflush(stdout);
                }
                break;
            default:
                // Autres touches spéciales (F1..) ignorées.
                break;
            }

            continue;
        }

        // Caractère imprimable : inséré à la position du curseur texte (pas
        // forcément en fin de ligne) - on réaffiche seulement ce qui suit ce
        // point, puis on replace le curseur juste après le caractère tapé.
        line.insert(line.begin() + cursorInLine, static_cast<char>(ch));

        {
            const std::string tail = line.substr(cursorInLine);
            std::fputs(tail.c_str(), stdout);
            for (std::string::size_type i = 1; i < tail.size(); ++i) {
                std::fputc('\b', stdout);
            }
            std::fflush(stdout);
        }

        ++cursorInLine;
    }
}

void UCI::moveCursor(Vector direction)
{
    // Contrairement à movePosition (simple décalage de bits, qui sortirait
    // du plateau en bord de rangée/colonne), on raisonne ici en coordonnées
    // (x=ligne A..E, y=colonne 1..9 - même décodage que p(x, y), voir
    // bitboard.h) pour boucler d'un bord à l'autre : tout à gauche + LEFT =>
    // tout à droite, tout en haut + TOP => tout en bas, etc. (+4 et +8 plutôt
    // que -1 pour rester positif avant le modulo, C++ ne garantissant pas le
    // signe d'un modulo négatif).
    const int i = lsb(cursorPosition);
    int x = i / COLUMN_COUNT;
    int y = (i % COLUMN_COUNT) - 1;

    if (direction == TOP) {
        x = (x + 4) % 5;
    } else if (direction == BOTTOM) {
        x = (x + 1) % 5;
    } else if (direction == LEFT) {
        y = (y + 8) % 9;
    } else if (direction == RIGHT) {
        y = (y + 1) % 9;
    } else {
        return;
    }

    cursorPosition = p(x, y);
    liveStreambuf->refreshWithCursor(cursorPosition);
}

void UCI::enterCursorMode()
{
    cursorMode = true;
    liveStreambuf->refreshWithCursor(cursorPosition);
}

void UCI::exitCursorMode()
{
    cursorMode = false;
    liveStreambuf->refreshWithCursor(0ull);

    // Le menu (voir plus bas) n'a de sens qu'en mode curseur : le refermer
    // ici évite un état périmé (menuMode resterait vrai) si le mode curseur
    // est réactivé plus tard, et efface son affichage tout de suite.
    if (menuMode) {
        menuMode = false;
        menuSubmenuOpen = false;
        liveStreambuf->refreshWithMenu("");
    }
}

// Voir la déclaration dans uci.h pour la vue d'ensemble du menu horizontal
// affiché sous le plateau. 'm' (dans readLiveLine) l'ouvre/le referme
// toujours focalisé sur "Mode" et sous-menu fermé, pour un point de départ
// prévisible.
void UCI::toggleMenuMode()
{
    menuMode = !menuMode;
    menuFocusIndex = 0;
    menuSubmenuOpen = false;
    liveStreambuf->refreshWithMenu(buildMenuText());
}

// Gauche/droite (direction = -1/+1) : entre les 3 entrées du menu si aucun
// sous-menu n'est ouvert, entre les choix du sous-menu ouvert sinon - dans
// les deux cas, boucle d'un bout à l'autre (même esprit que moveCursor sur
// le plateau).
void UCI::moveMenuFocus(int direction)
{
    if (menuSubmenuOpen) {
        const int choiceCount = menuFocusIndex == 0 ? 3 : 17;
        menuSubmenuIndex = (menuSubmenuIndex + direction + choiceCount) % choiceCount;
    } else {
        menuFocusIndex = (menuFocusIndex + direction + 3) % 3;
    }

    liveStreambuf->refreshWithMenu(buildMenuText());
}

// Index (dans son sous-menu) de la valeur actuelle de l'entrée itemIndex :
// 0/1/2 pour Riatra/Vela black/Vela white (Mode), ou directement le niveau
// 0..16 pour AI Black/White (vsLevelBlack/vsLevelWhite étant déjà ces
// index-là). Utilisé à la fois pour l'affichage (buildMenuText) et pour
// initialiser la sélection à l'ouverture d'un sous-menu (openMenuSubmenu).
int UCI::currentMenuChoiceIndex(int itemIndex)
{
    if (itemIndex == 0) {
        return fanorona.getMode() != MODE_VELA ? 0 : (fanorona.getVelaBlack() ? 1 : 2);
    }

    return itemIndex == 1 ? vsLevelBlack : vsLevelWhite;
}

void UCI::openMenuSubmenu()
{
    menuSubmenuOpen = true;
    menuSubmenuIndex = currentMenuChoiceIndex(menuFocusIndex);
    liveStreambuf->refreshWithMenu(buildMenuText());
}

// Applique le choix focalisé du sous-menu ouvert (menuFocusIndex/
// menuSubmenuIndex) et referme ce sous-menu. stopAndJoin(false) d'abord :
// fanorona/vsLevelBlack/vsLevelWhite sont aussi lus par un éventuel thread de
// recherche IA (voir advanceVs) - comme cmdMove, on n'arrête que la recherche
// en cours (si besoin) sans mettre fin à un "vs" déjà en pause pour un tour
// humain. advanceVs() ensuite : relance/poursuit la recherche IA si les
// nouveaux réglages (notamment un niveau non nul) l'appellent.
void UCI::applyMenuSelection()
{
    stopAndJoin(false);

    if (menuFocusIndex == 0) {
        if (menuSubmenuIndex == 0) {
            fanorona.setMode(MODE_RIATRA);
        } else {
            fanorona.setMode(MODE_VELA);
            fanorona.setVelaBlack(menuSubmenuIndex == 1);
        }
    } else if (menuFocusIndex == 1) {
        vsLevelBlack = menuSubmenuIndex;
        vsRunning = true;
    } else {
        vsLevelWhite = menuSubmenuIndex;
        vsRunning = true;
    }

    menuSubmenuOpen = false;

    advanceVs();

    liveStreambuf->refreshWithMenu(buildMenuText());
}

// Construit le texte du menu horizontal ("" si menuMode est faux, donc rien
// n'est affiché sous le plateau) : "Label: valeur" pour chaque entrée,
// l'entrée focalisée en vidéo inversée (ANSI SGR 7) - ou, pour l'entrée dont
// le sous-menu est ouvert, la liste de ses choix à la place de sa valeur,
// avec le choix focalisé en vidéo inversée au lieu de l'entrée entière.
std::string UCI::buildMenuText()
{
    if (!menuMode) {
        return "";
    }

    constexpr const char* ANSI_REVERSE = "\x1B[7m";
    constexpr const char* ANSI_RESET = "\x1B[0m";
    static const char* const labels[3] = {"Mode", "AI Black", "AI White"};

    std::string result = "\n";

    for (int item = 0; item < 3; ++item) {
        if (item > 0) {
            result += "   ";
        }

        result += labels[item];
        result += ": ";

        std::vector<std::string> choices;
        if (item == 0) {
            choices = {"Riatra", "Vela black", "Vela white"};
        } else {
            for (int level = 0; level <= 16; ++level) {
                choices.push_back(std::to_string(level));
            }
        }

        if (item == menuFocusIndex && menuSubmenuOpen) {
            for (std::size_t i = 0; i < choices.size(); ++i) {
                if (i > 0) {
                    result += ' ';
                }

                const bool highlighted = static_cast<int>(i) == menuSubmenuIndex;
                if (highlighted) result += ANSI_REVERSE;
                result += choices[i];
                if (highlighted) result += ANSI_RESET;
            }
        } else {
            const bool focused = item == menuFocusIndex;
            if (focused) result += ANSI_REVERSE;
            result += choices[currentMenuChoiceIndex(item)];
            if (focused) result += ANSI_RESET;
        }
    }

    return result;
}

void UCI::cmdHelp()
{
    std::cout <<
        "Akalana UFI (Fanorona UCI-like) commands:\n"
        "\n"
        "  ufi                                    identify the engine, replies \"fucok\"\n"
        "  isready                                replies \"readyok\"\n"
        "  new                             reset the board to the start position, clear the Tt\n"
        "  position startpos [moves <move> ...]   load the start position, then replay full moves\n"
        "  position fen <black> <white> <b|w>\n"
        "                [moves <move> ...]       load an arbitrary bitboard pair + side to move\n"
        "  go [movetime <ms>] [depth <n>] [run]    search in the background; prints one progress line per\n"
        "                                          completed iterative-deepening depth, plus a final line\n"
        "                                          once done (which may differ: random tie-break among\n"
        "                                          top-scored moves), both as:\n"
        "                                            bestmove <iteration> <nodes> <ms> <moves>\n"
        "                                          <moves> is \"<origin>[ >|< <square>]...\": > percute,\n"
        "                                          < aspire, no symbol for a single non-capturing step, e.g.\n"
        "                                          \"bestmove 3 41208 210 A1 < A2 > B2 > C3\"\n"
        "                                          \"run\": once done, also play that bestmove on the board\n"
        "                                          (via the same API as \"move\"), instead of only reporting it\n"
        "  vs <levelA> <levelB>                    play two \"AIs\" against each other on the current\n"
        "                                          position - levelA (black) and levelB (white) alternate,\n"
        "                                          each like \"go depth <level> run\", until game over or\n"
        "                                          \"stop\"; \"new\"/\"position\" first for a fresh game.\n"
        "                                          A level of 0 means a human plays that side instead: on\n"
        "                                          their turn, use \"move\"/cursor mode as usual - the other\n"
        "                                          side's AI then replies automatically once that turn ends\n"
        "  stop                                    stop the running search and wait for bestmove\n"
        "  setopt mode riatra|vela   force Riatra/Vela mode\n"
        "  setopt first black|white  choose who plays first (and whose turn now)\n"
        "  setopt stime <ms>         preset the time limit used by a later \"go\" (no argument)\n"
        "  setopt sdepth <n>         preset the depth used by a later \"go\" (no argument)\n"
        "\n"
        "  move from <square>                     select a piece (must have a legal move)\n"
        "  move to <square>                       move it; p/a optional, auto-detected unless ambiguous\n"
        "  move percute <square>                  same as \"to <square> p\", spelled out (alias: \">\")\n"
        "  move aspire <square>                   same as \"to <square> a\", spelled out (alias: \"<\")\n"
        "  move stop                              end the current capture chain\n"
        "  move check <square> [p|a]              preview only: what capturing there would remove\n"
        "                                          (not validated - unlike to/percute/aspire; p/a\n"
        "                                          optional, defaults to aspire)\n"
        "                                          (all of the above chain on one line, e.g.\n"
        "                                           \"move from A1 to B2 to C3 stop\")\n"
        "                                          if a move (or \"go run\") ends the game, prints\n"
        "                                          \"gameover black\"/\"gameover white\" automatically\n"
        "\n"
        "  selected to                            destinations the selected piece can move to\n"
        "  selected from                          squares already crossed this capture chain\n"
        "  selected moving                        is a capture chain currently open\n"
        "  selected position                      current square of the selected piece\n"
        "                                          (chainable like move, e.g. \"selected to position\")\n"
        "  movable                                squares with at least one legal move\n"
        "  d                                       print the board (blue B / yellow W, ANSI terminal)\n"
        "  display live                           pin the board at top, replace the last output line\n"
        "                                          on every new one instead of scrolling (ANSI terminal)\n"
        "                                          from a real interactive terminal, Tab enters/exits\n"
        "                                          \"cursor mode\": arrow keys move a highlighted square,\n"
        "                                          Enter selects a piece there (\"move from\") or moves the\n"
        "                                          selected piece there (\"move to\"), p/a force percute/\n"
        "                                          aspire, x ends the chain (\"move stop\"), i/r run \"go\"/\n"
        "                                          \"go run\" (see setopt stime/sdepth to preset them), m\n"
        "                                          toggles a settings menu below the board (Mode: Riatra/\n"
        "                                          Vela black/Vela white, AI Black/AI White: 0-16, 0 =\n"
        "                                          human) - left/right move between entries or, once Enter\n"
        "                                          opens one, between its choices; Enter again applies the\n"
        "                                          highlighted choice immediately and closes it; m always\n"
        "                                          exits the menu, discarding an unapplied open submenu -\n"
        "                                          not available over a redirected/piped stdin (scripts, tests)\n"
        "  display classic                        back to normal scrolling output (default)\n"
        "\n"
        "  help, ?                                this message\n"
        "  quit                                   stop any running search and exit\n"
        << std::flush;
}

void UCI::loop()
{
    std::string line, token;

    // Le mode curseur (readLiveLine, touche par touche via _getch()) n'a de
    // sens - et ne fonctionne, _getch() lisant la console directement - que
    // depuis un vrai terminal interactif : sur une entrée standard
    // redirigée/pipée (scripts, tests), on garde std::getline comme
    // d'habitude, même si le mode d'affichage est "live" (le plateau épinglé
    // continue de se redessiner normalement, seule la lecture change).
    const bool interactiveStdin = _isatty(_fileno(stdin)) != 0;

    while (true) {
        const bool ok = (liveDisplay && interactiveStdin)
                ? readLiveLine(line)
                : static_cast<bool>(std::getline(std::cin, line));

        if (!ok) {
            break;
        }

        if (liveDisplay) {
            liveStreambuf->clearLastOutput();
        }

        std::istringstream is(line);
        is >> std::skipws >> token;

        if (token == "quit") {
            stopAndJoin();
            break;
        } else if (token == "ufi") {
            cmdUfi();
        } else if (token == "new") {
            cmdNewGame();
        } else if (token == "position") {
            cmdPosition(is);
        } else if (token == "go") {
            cmdGo(is);
        } else if (token == "vs") {
            cmdVs(is);
        } else if (token == "stop") {
            stopAndJoin();
        } else if (token == "setopt") {
            cmdSetOption(is);
        } else if (token == "move") {
            cmdMove(is);
        } else if (token == "selected") {
            cmdSelected(is);
        } else if (token == "movable") {
            cmdMovablePieces();
        } else if (token == "display") {
            cmdDisplay(is);
        } else if (token == "d") {
            // Affiche le plateau courant (lecture seule, pas de stopAndJoin :
            // une recherche en cours ne touche jamais ce fanorona après sa
            // copie initiale dans Search::evaluate, voir "Threading model").
            // colorize=true : "d" est destinée à un terminal humain.
            // movablePiecesBitboard(fanorona) fait clignoter les pièces
            // déplaçables (voir Fanorona::toString), même liste que "movable".
            std::cout << fanorona.toString(true, fanorona.getSelectedPieceCurrentPosition() ? movablePositionsBitboard(fanorona) : movablePiecesBitboard(fanorona)) << std::endl;
        } else if (token == "help" || token == "?") {
            cmdHelp();
        } else if (!token.empty()) {
            std::cerr << ANSI_RED << "Unknown command: " << token << ANSI_RESET << std::endl;
        }
    }

    disableLiveDisplay();
}
