#include "uci.h"

// Point d'entrée CLI pour les builds desktop/tests uniquement (voir
// CLAUDE.md) : lance la boucle de commandes UFI sur stdin/stdout.
int main()
{
    UCI uci;
    uci.loop();

    return 0;
}
