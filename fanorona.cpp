#include "fanorona.h"
#include "move.h"

namespace {
// Une flèche par direction (LAKA_VECTORS, voir type.h) pour l'affichage du
// "bestmove" (voir Fanorona::toString) - " " (par défaut) ne devrait
// normalement jamais être renvoyé, un Vector de session de coup étant
// toujours l'une des 8 directions ci-dessous.
const char* arrowForVector(Vector vector) {
    switch (vector) {
    case TOP:          return "↑";
    case BOTTOM:       return "↓";
    case LEFT:         return "←";
    case RIGHT:        return "→";
    case RIGHT_TOP:    return "↗";
    case LEFT_TOP:     return "↖";
    case LEFT_BOTTOM:  return "↙";
    case RIGHT_BOTTOM: return "↘";
    default:           return " ";
    }
}
}

Fanorona::Fanorona() :

    lastVector(NULL_VECTOR),

    blackBitboard(INITIAL_BLACK_POSITION),
    whiteBitboard(INITIAL_WHITE_POSITION),
    emptyBitboard(FRAME & ~(blackBitboard | whiteBitboard)),

    traveledPositions(0ull),
    selectedPieceCurrentPosition(0ull),

    firstPlayerBlack(true),
    currentPlayerBlack(firstPlayerBlack),
    velaBlack(true),

    mode(MODE_RIATRA)
{}

Fanorona::Fanorona(const Fanorona &fanorona) :

    lastVector(fanorona.lastVector),

    blackBitboard(fanorona.blackBitboard),
    whiteBitboard(fanorona.whiteBitboard),
    emptyBitboard(fanorona.emptyBitboard),

    traveledPositions           (fanorona.traveledPositions),
    selectedPieceCurrentPosition(fanorona.selectedPieceCurrentPosition),

    firstPlayerBlack  (fanorona.firstPlayerBlack),
    currentPlayerBlack(fanorona.currentPlayerBlack),
    velaBlack(fanorona.velaBlack),

    mode(fanorona.mode)

{}

bool Fanorona::gameOver() const {
    const bool isVela = getVela();
    // si ce n'est pas en mode Vela
    if (!isVela) {
        // on vérifie s'il ne reste plus aucune pièce pour le joueur courant
        return blackBitboard == 0 || whiteBitboard == 0;

        // sinon
    } else {

        const Bitboard
                bitboardUs = currentPlayerBlack ? blackBitboard : whiteBitboard,
                bitboardThem = currentPlayerBlack ? whiteBitboard : blackBitboard;

        for (int i = 0; i < 8; ++i) {
            const int vector = LAKA_VECTORS[i];

            const Bitboard vectorMovablePositions =
                    movePosition(i < 4 ? bitboardUs : bitboardUs & LAKA, vector) & emptyBitboard;

            if (vectorMovablePositions) {
                if (
                    velaBlack != currentPlayerBlack ||
                    ((movePosition(vectorMovablePositions, vector)) & bitboardThem) != 0 ||
                    ((movePositionBack(vectorMovablePositions, vector << 1)) & bitboardThem) != 0
                ) {
                    return false;
                }
            }
        }
    }

    // sinon, alors le joueur courant est gagnant
    return true;
}
/*
bool Fanorona::checkCurrentPieceCanMove(const int lastVector) {
    Bitboard newPosition;
    // catchPosition,
    const Bitboard bitboardThem = currentPlayerBlack ? whiteBitboard : blackBitboard;

    const int length = (selectedPieceCurrentPosition & LAKA ? 8 : 4);
    const Vector* vectors = (selectedPieceCurrentPosition & LAKA ? LAKA_VECTORS : FOINA_VECTORS);

    for (int i = 0; i < length; ++i) {
        const Vector vector = vectors[i];

        if (
            vector != lastVector
            // la prochaine nouvelle position de la pièce
            // si cette position n'a pas été encore parcourue
            // et s'il n'y a pas de pièce à cette position
            && ((newPosition = movePosition(selectedPieceCurrentPosition, vector)) & emptyBitboard & ~traveledPositions) != 0l
            && (
                ((movePosition(newPosition,               vector) & bitboardThem) != 0l) ||
                ((movePositionBack(selectedPieceCurrentPosition, vector) & bitboardThem) != 0l)
            )
        ) {
            return true;
        }
    }

    return false;
}

bool Fanorona::threatenedPieces()
{
    const Bitboard
        bitboardUs        = currentPlayerBlack ? blackBitboard : whiteBitboard,
        bitboardThem      = currentPlayerBlack ? whiteBitboard : blackBitboard;

    for (int i = 0; i < 8; ++i) {
        const Vector vector = LAKA_VECTORS[i];

        // 1. Ne pas se déplacer avec
        // le même vecteur précédent
        if (vector == lastVector) {
            continue;
        }

        // positions vides deplaçables
        // positions vides non traversées: ~(emptyBitboard | traveledPositions)
        const Bitboard vectorMovablePositionsUs =
                movePosition(i < 4 ? bitboardUs : bitboardUs & LAKA, vector) &
                emptyBitboard &
                ~traveledPositions;

        if (vectorMovablePositionsUs == 0) {
            continue;
        }

        // pièces percutées
        if (movePosition(vectorMovablePositionsUs, vector) & bitboardThem) {
            return true;
        }

        // pièces aspirées
        if (movePositionBack(vectorMovablePositionsUs, vector << 1) & bitboardThem) {
            return true;
        }

    }

    return false;
}
*/
std::string Fanorona::toString(bool colorize, Bitboard movablePositions, Bitboard cursor, const PieceMoveSession* bestMove) const {
    // Grille avec en-têtes colonnes "1".."9" et lignes "A".."E" (même
    // notation que notation.h), une lettre/symbole par point, espacés d'une
    // espace : B/W pour une pièce noire/blanche, * pour un point LAKA vide
    // (8 directions), + pour un point FOINA vide (4 directions).
    //
    // Codes ANSI SGR (colorize=true uniquement) : 34=bleu pour les noires,
    // 33=jaune pour les blanches, 0=reset - un terminal qui ne les interprète
    // pas les affichera tels quels, d'où le paramètre désactivé par défaut.
    constexpr const char* ANSI_RED = "\033[31m";
    constexpr const char* ANSI_GREEN = "\033[32m";
    constexpr const char* ANSI_CYAN = "\033[36m";
    constexpr const char* ANSI_YELLOW = "\033[33m";
    constexpr const char* ANSI_BOLD = "\033[1m";
    constexpr const char* ANSI_DIM = "\033[2m";
    constexpr const char* ANSI_BLINK = "\033[5m";
    // Fond blanc pour la case du curseur (mode "curseur" de l'affichage
    // live, voir uci.cpp) : émis avant les codes de couleur/police de la
    // case pour qu'il reste actif dessous jusqu'au reset commun ci-dessous.
    constexpr const char* ANSI_MAGENTA = "\033[95m";
    constexpr const char* ANSI_BG_GREY = "\033[107m";
    constexpr const char* ANSI_RESET = "\033[0m";

    // Flèches du "bestmove" (voir uci.cpp) : une par case parcourue par la
    // session AVANT son dernier pas (case d'origine comprise - la case
    // d'arrivée finale, elle, n'a pas de "direction suivante" à indiquer et
    // garde son affichage normal). Indexé par lsb(case) : NULL_VECTOR (0),
    // qu'aucun Vector réel ne vaut, sert de "pas de flèche ici". Vert pour
    // une capture par percute, bleu pour une aspire (arrowPercuteByBit).
    Vector arrowVectorByBit[64] = {};
    bool arrowPercuteByBit[64] = {};
    if (bestMove) {
        Bitboard position = bestMove->originPosition;
        for (int i = 0; i < bestMove->moveCount; ++i) {
            const Vector vector = bestMove->moves[i].vector;
            const int bit = lsb(position);
            arrowVectorByBit[bit] = vector;
            arrowPercuteByBit[bit] = bestMove->moves[i].percute;
            position = movePosition(position, vector);
        }
    }

    std::string result = "  ";

    for (int y = 0; y < 9; ++y) {
        if (colorize && ((FILE_1 << y) & cursor)) {
            result += ANSI_BOLD;
            result += ANSI_GREEN;
        }
        result += ' ';
        result += char('1' + y);
        result += ' ';
        if (colorize && ((FILE_1 << y) & cursor)) result += ANSI_RESET;
    }

    result += '\n';

    for (int x = 0; x < 5; ++x) {
        if (colorize && ((RANK_1 << (x * COLUMN_COUNT)) & cursor)) {
            result += ANSI_BOLD;
            result += ANSI_GREEN;
        }
        result += char('A' + x);
        result += ' ';
        if (colorize && ((RANK_1 << (x * COLUMN_COUNT)) & cursor)) result += ANSI_RESET;

        for (int y = 0; y < 9; ++y) {
            const Bitboard position = p(x, y);

            if (colorize && (position & cursor)) {
                result += ANSI_BG_GREY;
                result += ANSI_DIM;
            }

            const Vector arrowVector = bestMove ? arrowVectorByBit[lsb(position)] : NULL_VECTOR;

            if (arrowVector != NULL_VECTOR) {
                // Remplace l'affichage normal de cette case (pièce comprise,
                // à l'origine) par la flèche de direction - vert pour une
                // capture par percute depuis cette case, bleu pour aspire.
                if (colorize) {
                    if (position & bestMove->originPosition) {
                        result += ANSI_BLINK;
                    }
                    result += ANSI_BOLD;
                    result += arrowPercuteByBit[lsb(position)] ? ANSI_GREEN : ANSI_MAGENTA;
                }
                result += ' ';
                result += arrowForVector(arrowVector);
                result += ' ';
            } else if (blackBitboard & position) {
                if (colorize) {
                    if (position & selectedPieceCurrentPosition) result += ANSI_BOLD;
                    else if (position & movablePositions) result += ANSI_BLINK;
                    result += ANSI_CYAN;
                }
                result += " ◯ ";
            } else if (whiteBitboard & position) {
                if (colorize) {
                    if (position & selectedPieceCurrentPosition) result += ANSI_BOLD;
                    else if (position & movablePositions) result += ANSI_BLINK;
                    result += ANSI_YELLOW;
                }
                result += " ⬤ ";
            } else if (position & LAKA) {
                if (colorize) {
                    if (position & traveledPositions) result += ANSI_BOLD;
                    else if (position & movablePositions) {
                        result += ANSI_GREEN;
                        result += ANSI_BLINK;
                    } else result += ANSI_DIM;
                }
                result += " * ";
            } else {
                if (colorize) {
                    if (position & traveledPositions) result += ANSI_BOLD;
                    else if (position & movablePositions) {
                        result += ANSI_GREEN;
                        result += ANSI_BLINK;
                    } else result += ANSI_DIM;
                }
                result += " + ";
            }

            if (colorize) result += ANSI_RESET;
        }
        
        result += '\n';
    }

    return result;
}
