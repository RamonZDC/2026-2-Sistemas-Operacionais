#include "user_api.h"

void main(int arg)
{
    int c;
    for (;;) {
        c = u_le();
        if (c == NL) break;
        if (c >= 97 && c <= 122) c = c - 32;
        u_putc(c);
    }
    u_putc(NL);
}
