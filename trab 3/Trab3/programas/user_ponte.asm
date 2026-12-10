; Wrappers usados pelas imagens de usuario (nao linkar ponte.asm do kernel).
        .text

; int chamada_sistema(int num, int a1, int a2)
_f_chamada_sistema:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        ld      r1, (bp+6)
        ld      r2, (bp+8)
        trap    7
        ld      sp, bp
        pop     bp
        ret

; Usado somente pelo teste de instrucao privilegiada.
_f_porta_out:
        push    bp
        ld      bp, sp
        ld      r1, (bp+4)
        ld      r0, (bp+6)
        outb    r0, (r1)
        ld      sp, bp
        pop     bp
        ret
