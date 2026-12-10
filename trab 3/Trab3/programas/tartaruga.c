#include "user_api.h"

void main(int arg)
{
    int volta;
    for (volta = 0; volta < 4; volta++) {
        gasta_cpu(60);
        u_putc('T');
    }
}
