#ifndef TT_H
#define TT_H

#include "fanorona.h"
#include <map>
#include <iostream>

struct TTEntry {
public:
    TTEntry() :
            TTEntry(0, EXACT) {}

    TTEntry(const int score, const TTEntryType type) :
            score(score),
            type(type)
    {}

    int score;
    TTEntryType type;
};

struct CoupleBitboard {
public:
    CoupleBitboard() :
            CoupleBitboard(0ull, 0ull) {}

    CoupleBitboard(const Bitboard A, const Bitboard B) :
            A(A),
            B(B)
    {}

    Bitboard A;
    Bitboard B;
};

class Tt
{

public:
    static constexpr int MAX_DEEP = 32;
    static constexpr Bitboard MAX_BLACK_TEAM_MASK = (1 << 16);

    /**
     * Integer - Vela : 0 : white(loser), 1 : black(loser), 2 : null
     * Bitboard    - configuration des pièces noires
     * Bitboard    - configuration des pièces blanches
     */
    std::map<Bitboard, std::map<Bitboard, TTEntry>>* FOUND_RESULTS[3 * MAX_DEEP];

private:
    /**
     * si vela {blanc perdant => 0, noir perdant => 1}
     * sinon 2
     *
     * @param scene
     * @return
     */
    static int getVela(const Fanorona& scene);

    static int getBlackGroup(const Bitboard black);

    static int getTTIndex(const int vela, const int deep);

    static CoupleBitboard transform(const Fanorona& scene);

public:
    Tt();
    ~Tt();

    /**
     * Ajout d'une nouvelle entrée, toutes les entrées ici sont considérées comme des entrées nouvelles
     *
     * @param scene
     *        scene avec l'état actuel
     * =
     * @param deep
     * @param entry
     */
    void add(const Fanorona& scene, const int deep, const int score, const TTEntryType type);

    /**
     * Récuperer un résultat à partir des entrées:
     *
     * @param scene
     *        scene avec l'état actuel
     * @param deep
     *
     * @return
     */
    TTEntry* get(const Fanorona& scene, const int deep) const;

    void clear();
};

inline void Tt::add(const Fanorona& scene, const int deep, const int score, const TTEntryType type) {
    if (deep <= 0) {
        return;
    }

    const int index = getTTIndex(getVela(scene), deep - 1);
    std::map<Bitboard, std::map<Bitboard, TTEntry>>* map3 = FOUND_RESULTS[index];
    if (map3 == NULL) {
        map3 = FOUND_RESULTS[index] = new std::map<Bitboard, std::map<Bitboard, TTEntry>>[MAX_BLACK_TEAM_MASK];
    }

	const CoupleBitboard cb = transform(scene);
    const int blackTeam = getBlackGroup(cb.A);
    std::map<Bitboard, std::map<Bitboard, TTEntry>>& map4 = map3[blackTeam];

    const TTEntry entry(score, type);
    const std::map<Bitboard, std::map<Bitboard, TTEntry>>::iterator& it = map4.find(cb.A);
    if (it == map4.end()) {
        std::map<Bitboard, TTEntry> map5;

        map5[cb.B] = entry;
        map4[cb.A] = map5;
    } else {
        (*it).second[cb.B] = entry;
    }
}

inline TTEntry* Tt::get(const Fanorona& scene, const int deep) const {
    if (deep <= 0) {
        return NULL;
    }

    std::map<Bitboard, std::map<Bitboard, TTEntry>>* map3 = FOUND_RESULTS[getTTIndex(getVela(scene), deep - 1)];
    if (map3 == NULL) {
        return NULL;
    }

	const CoupleBitboard cb = transform(scene);
    std::map<Bitboard, std::map<Bitboard, TTEntry>>& map4 = map3[getBlackGroup(cb.A)];
    const std::map<Bitboard, std::map<Bitboard, TTEntry>>::iterator& it4 = map4.find(cb.A);
    if (it4 == map4.end()) {
        return NULL;
    }

    std::map<Bitboard, TTEntry>& map5 = (*it4).second;
    const std::map<Bitboard, TTEntry>::iterator& it5 = map5.find(cb.B);
    if (it5 == map5.end()) {
        return NULL;
    }

    return &((*it5).second);
}

inline int Tt::getVela(const Fanorona& scene) {
    return !scene.getVela() ?
			0 :
		scene.getVelaBlack() == scene.getCurrentPlayerBlack() ?
			1 :
			2;
}

inline CoupleBitboard Tt::transform(const Fanorona& scene) {
	Bitboard A = scene.getUsBitboard();
	const Bitboard B = scene.getThemBitboard();
    const Bitboard ASymX = symmetricXPosition(A);
    const Bitboard ASymY = symmetricYPosition(A);
    const Bitboard ASymXY = symmetricYPosition(ASymX);

	if (ASymX < A) {
		A = ASymX;
	}
	if (ASymY < A) {
		A = ASymY;
	}
	if (ASymXY < A) {
		A = ASymXY;
	}

	return CoupleBitboard(
        A, 
        A == ASymX ? symmetricXPosition(B) : 
		A == ASymY ? symmetricYPosition(B) : 
		A == ASymXY ?  symmetricXYPosition(B) : B
    );
}

inline int Tt::getBlackGroup(const Bitboard black) {
    return (int) ((
            ( black & 0x000000000000FFFFull) ^
            ((black & 0x00000000FFFF0000ull) >> 16) ^
            ((black & 0x0000FFFF00000000ull) >> 32) ^
            ((black & 0xFFFF000000000000ull) >> 48)
    )/* & MAX_BLACK_TEAM_MASK*/);
}

inline int Tt::getTTIndex(const int vela, const int deep) {
    return vela * MAX_DEEP + deep;
}

#endif // TT_H
