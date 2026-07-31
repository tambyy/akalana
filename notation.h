#ifndef NOTATION_H
#define NOTATION_H

#include <string>
#include "fanorona.h"
#include "move.h"

/**
 * Notation textuelle des coups Fanorona pour l'interface UFI (voir uci.h).
 *
 * Un coup UCI-échecs est une paire de cases. Un coup Fanorona est une
 * session (PieceMoveSession) : une case d'origine suivie d'une chaîne
 * d'étapes, chacune amenant la pièce sur une nouvelle case et, le cas
 * échéant, capturant des pièces adverses par percute ou par aspire.
 *
 * Format retenu :
 *
 *   <case_origine><case_1><lettre_1><case_2><lettre_2>...
 *
 *   case        := <ligne><colonne>   ex: "A1" .. "E9"
 *   ligne       := 'A'..'E'           (5 lignes,   x = 0..4)
 *   colonne     := '1'..'9'           (9 colonnes, y = 0..8)
 *   lettre      := 'p' (percute) | 'a' (aspire) | 'n' (pas de capture)
 *
 * 'n' n'apparaît que pour un coup simple (une seule étape, sans capture) :
 * un tel coup n'est généré par le movegen que si aucune capture n'est
 * possible ce tour-ci, donc jamais mélangé avec une chaîne de captures.
 *
 * Exemples :
 *   "A1B1n"        - déplacement simple, sans capture
 *   "A1B1p"        - une capture par percute
 *   "A1B1pC3a"     - une chaîne : percute puis aspire
 *
 * moveToString() est une fonction pure (aucun état de partie requis, elle ne
 * fait que rejouer géométriquement les vecteurs stockés dans la session).
 * findMoveByString() est volontairement construite par-dessus le générateur
 * de coups existant (movegen::generate) plutôt que par ré-interprétation
 * indépendante du texte : les règles de capture du Fanorona (percute/aspire,
 * blocages, chaînes obligatoires) sont déjà implémentées et testées là, donc
 * on valide/complète un coup textuel en le comparant aux coups légaux
 * générés, au lieu de dupliquer cette logique ici.
 */

std::string squareToString(Bitboard square);
Bitboard stringToSquare(const std::string& square);

/**
 * Formate un ensemble (éventuellement vide, éventuellement multi-bit) de
 * cases, une par une (ex: pièces éliminées par un coup) : "A1 B2 C3", ou
 * "none" si squares vaut 0.
 */
std::string squaresToString(Bitboard squares);

/**
 * Retrouve le Vector (voir type.h) qui amène origin sur dest en un pas,
 * parmi les 8 directions de LAKA_VECTORS, ou NULL_VECTOR si aucune ne
 * correspond (origin/dest non adjacentes, ou origin vide/nulle).
 * Pure géométrie : ne dit rien de la légalité du coup.
 */
Vector vectorBetween(Bitboard origin, Bitboard dest);

std::string moveToString(const PieceMoveSession& session);

/**
 * Représentation "lisible" d'un coup, distincte de moveToString() (la
 * notation protocolaire compacte utilisée par position/move) : utilisée par
 * UCI::cmdGo pour afficher "bestmove <iteration> <temps> <mouvements>".
 *
 *   <origine>[ <symbole> <case>]...
 *   symbole := '>' (percute) | '<' (aspire)
 *
 * Le symbole est omis pour un coup simple (une seule étape, sans capture).
 *
 * Exemples :
 *   "A1 A2"             - déplacement simple, sans capture
 *   "A1 > B2"           - une capture par percute
 *   "A1 < A2 > B2 > C3" - une chaîne : aspire, puis percute, percute
 */
std::string moveToDisplayString(const PieceMoveSession& session);

/**
 * Cherche, parmi les coups légaux de la position courante, celui dont la
 * notation textuelle correspond à moveString.
 *
 * @param fanorona
 *        position courante (passée par référence non-const car
 *        movegen::generate() effectue des make/unmake temporaires,
 *        sans effet net observable)
 *
 * @param moveString
 *        notation du coup, telle que produite par moveToString()
 *
 * @param result
 *        rempli avec la session de coup trouvée si la fonction retourne true
 *
 * @return true si un coup légal correspondant a été trouvé
 */
bool findMoveByString(Fanorona& fanorona, const std::string& moveString, PieceMoveSession& result);

/**
 * Applique une session de coup déjà résolue (voir findMoveByString) à
 * fanorona, en rejouant chaque étape via l'API interactive de Fanorona :
 * setSelectedPiecePosition() puis moveSelectedPiece(vector, percute) pour
 * chaque étape de la chaîne, puis closeMovementsSession() pour forcer la fin
 * du tour (sans effet si déjà refermée automatiquement).
 */
void applySession(Fanorona& fanorona, const PieceMoveSession& session);

#endif // NOTATION_H
