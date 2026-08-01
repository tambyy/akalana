#include "fanorona.h"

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
std::string Fanorona::toString(bool colorize, Bitboard movablePositions, Bitboard cursor) const {
    // Grille avec en-têtes colonnes "1".."9" et lignes "A".."E" (même
    // notation que notation.h), une lettre/symbole par point, espacés d'une
    // espace : B/W pour une pièce noire/blanche, * pour un point LAKA vide
    // (8 directions), + pour un point FOINA vide (4 directions).
    //
    // Codes ANSI SGR (colorize=true uniquement) : 34=bleu pour les noires,
    // 33=jaune pour les blanches, 0=reset - un terminal qui ne les interprète
    // pas les affichera tels quels, d'où le paramètre désactivé par défaut.
    constexpr const char* ANSI_GREEN = "\033[32m";
    constexpr const char* ANSI_CYAN = "\033[36m";
    constexpr const char* ANSI_YELLOW = "\033[33m";
    constexpr const char* ANSI_BOLD = "\033[1m";
    constexpr const char* ANSI_DIM = "\033[2m";
    constexpr const char* ANSI_BLINK = "\033[5m";
    // Fond blanc pour la case du curseur (mode "curseur" de l'affichage
    // live, voir uci.cpp) : émis avant les codes de couleur/police de la
    // case pour qu'il reste actif dessous jusqu'au reset commun ci-dessous.
    constexpr const char* ANSI_BG_GREY = "\033[100m";
    constexpr const char* ANSI_RESET = "\033[0m";

    std::string result = "  ";

    for (int y = 0; y < 9; ++y) {
        result += char('1' + y);
        result += ' ';
    }
    result += '\n';

    for (int x = 0; x < 5; ++x) {
        result += char('A' + x);
        result += ' ';

        for (int y = 0; y < 9; ++y) {
            const Bitboard position = p(x, y);

            if (colorize && (position & cursor)) {
                result += ANSI_BG_GREY;
            }

            if (blackBitboard & position) {
                if (colorize) {
                    if (position & selectedPieceCurrentPosition) result += ANSI_BOLD;
                    else if (position & movablePositions) result += ANSI_BLINK;
                    result += ANSI_CYAN;
                }
                result += 'B';
                if (colorize) result += ANSI_RESET;
            } else if (whiteBitboard & position) {
                if (colorize) {
                    if (position & selectedPieceCurrentPosition) result += ANSI_BOLD;
                    else if (position & movablePositions) result += ANSI_BLINK;
                    result += ANSI_YELLOW;
                }
                result += 'W';
                if (colorize) result += ANSI_RESET;
            } else if (position & LAKA) {
                if (colorize) {
                    if (position & traveledPositions) result += ANSI_DIM;
                    else if (position & movablePositions) {
                        result += ANSI_GREEN;
                        result += ANSI_BLINK;
                    }
                }
                result += '*';
                if (colorize) result += ANSI_RESET;
            } else {
                if (colorize) {
                    if (position & traveledPositions) result += ANSI_DIM;
                    else if (position & movablePositions) {
                        result += ANSI_GREEN;
                        result += ANSI_BLINK;
                    }
                }
                result += '+';
                if (colorize) result += ANSI_RESET;
            }

            result += ' ';
        }

        result += '\n';
    }

    return result;
}
