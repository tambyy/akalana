#include "notation.h"
#include "movegen.h"

std::string squareToString(Bitboard square) {
    const int x = getXPosition(square);
    const int y = getYPosition(square);

    std::string result;
    result += char('A' + x);
    result += char('1' + y);

    return result;
}

Bitboard stringToSquare(const std::string& square) {
    if (square.size() != 2) {
        return 0ull;
    }

    const int x = square[0] - 'A';
    const int y = square[1] - '1';

    if (x < 0 || x > 4 || y < 0 || y > 8) {
        return 0ull;
    }

    return p(x, y);
}

std::string squaresToString(Bitboard squares) {
    if (squares == 0ull) {
        return "none";
    }

    std::string result;

    while (squares) {
        const Bitboard square = squares & -squares;
        squares &= ~square;

        if (!result.empty()) {
            result += ' ';
        }

        result += squareToString(square);
    }

    return result;
}

Vector vectorBetween(Bitboard origin, Bitboard dest) {
    for (int i = 0; i < 8; ++i) {
        const Vector vector = LAKA_VECTORS[i];

        if (movePosition(origin, vector) == dest) {
            return vector;
        }
    }

    return NULL_VECTOR;
}

std::string moveToString(const PieceMoveSession& session) {
    std::string result = squareToString(session.originPosition);

    // Un coup sans aucune capture n'est jamais qu'une seule étape
    // (voir movegen.cpp: le mouvement "simple" n'est généré que si aucune
    // capture n'est possible ce tour-ci), donc "pas de capture" ne peut
    // s'appliquer qu'à la session entière, pas étape par étape.
    const bool plainMove = session.catchedPieces == 0;

    Bitboard current = session.originPosition;

    for (int i = 0; i < session.moveCount; ++i) {
        current = movePosition(current, session.moves[i].vector);

        result += squareToString(current);
        result += plainMove ? 'n' : (session.moves[i].percute ? 'p' : 'a');
    }

    return result;
}

std::string moveToDisplayString(const PieceMoveSession& session) {
    std::string result = squareToString(session.originPosition);

    // Même remarque que dans moveToString(): un coup sans capture n'est
    // jamais qu'une seule étape, donc le symbole (absent ici) ne peut
    // s'appliquer qu'à la session entière.
    const bool plainMove = session.catchedPieces == 0;

    Bitboard current = session.originPosition;

    for (int i = 0; i < session.moveCount; ++i) {
        current = movePosition(current, session.moves[i].vector);

        result += ' ';

        if (!plainMove) {
            result += (session.moves[i].percute ? '>' : '<');
            result += ' ';
        }

        result += squareToString(current);
    }

    return result;
}

bool findMoveByString(Fanorona& fanorona, const std::string& moveString, PieceMoveSession& result) {
    // Buffer de portée statique (comme Search::refutationTable) : on évite
    // une allocation de MAX_MOVES_COUNT PieceMoveSession à chaque appel.
    // Non réentrant : cette fonction n'est appelée que depuis le thread
    // principal de la boucle UFI, jamais pendant qu'une recherche tourne.
    static PieceMoveSession buffer[MAX_MOVES_COUNT];

    PieceMoveSession* last = generate(fanorona, buffer, true);

    for (PieceMoveSession* it = buffer; it != last; ++it) {
        if (moveToString(*it) == moveString) {
            result = *it;
            return true;
        }
    }

    return false;
}

void applySession(Fanorona& fanorona, const PieceMoveSession& session) {
    // API "interactive" de Fanorona (celle prévue pour un joueur humain qui
    // sélectionne une pièce puis l'enchaîne pas à pas), plutôt que les
    // manipulations bas niveau (removePieces/addPieces/setCurrentPlayerBlack)
    // utilisées par Search : moveSelectedPiece recalcule lui-même les pièces
    // capturées à chaque étape à partir de l'état réel du plateau, au lieu de
    // faire confiance à session.catchedPieces déjà calculé par le movegen.
    fanorona.setSelectedPiecePosition(session.originPosition);

    for (int i = 0; i < session.moveCount; ++i) {
        fanorona.moveSelectedPiece(session.moves[i].vector, session.moves[i].percute);
    }

    // moveSelectedPiece ferme déjà la session automatiquement quand plus
    // aucune capture n'est possible ; si le coup notaté s'est arrêté plus tôt
    // volontairement (chaîne de captures encore poursuivable), il faut
    // forcer la fin du tour ici. Sans effet (no-op) si déjà fermée.
    fanorona.closeMovementsSession();
}
