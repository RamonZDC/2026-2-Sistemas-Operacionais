; ponte.asm -- Parte III do T2: liga a BIOS (argumentos em r0..r3) ao
; kernel.c compilado pelo mcc (argumentos empilhados, retorno em r0).
;
; Montar junto com a BIOS e o kernel.asm gerado pelo mcc:
;   montador bios.asm ponte.asm kernel.asm -o so.mob
;
; Tudo aqui e o que o C do mcc nao expoe: portas de E/S, trap, halt, o
; primeiro rete e a instalacao dos tratadores.

        .equ    QUADRO_INT = 0xEFE0     ; pilha_sistema (0xF000) - 32:
                                        ; onde a CPU empilha o contexto
                                        ; em TODA interrupcao (ver README_BIOS)
        .text

; ------------------------------------------------------------------
; _kernel_inicio: chamado pela BIOS com SR.D=1 (interrupcoes mascaradas)
; ------------------------------------------------------------------
_kernel_inicio:
        ; as 5 chamadas de sistema (0..4) usam o mesmo tratador
        ld      r0, tratador_syscall
        ld      r1, tabela_syscalls
        ldq     r2, 5
_ki_laco:
        st      r0, (r1+)
        addq    r2, -1
        jmpc    nz, _ki_laco

        ; relogio -> escalonador do kernel (a BIOS salta para la com jmp)
        ld      r0, escalonador_trampolim
        st      r0, (retomada_escalonador)

        ; gancho no vetor 8 (console): conta a interrupcao e encadeia no
        ; tratador original da BIOS (o ip do quadro 8 fica em 0x0040)
        ld      r0, (0x0040)
        st      r0, (console_original)
        ld      r0, isr_console
        st      r0, (0x0040)

        ; so_inicia(QUADRO_INT): cria o init e deixa o contexto dele no quadro
        ld      r0, QUADRO_INT
        push    r0
        call    _f_so_inicia
        addq    sp, 2

        ; primeiro rete manual: restaura os 16 registradores do quadro
        ; (inclusive sr, com D=0, e sp) e comeca o init em modo usuario
        ld      sp, QUADRO_INT
        rete

; ------------------------------------------------------------------
; Chamada de sistema (trap 7). Convencao da BIOS: r0=numero, r1..r4=args,
; resultado em r0, termina com ret (o rete e da BIOS).
; Reempilha para o mcc: so_chamada(quadro, num, a1, a2)
; ------------------------------------------------------------------
tratador_syscall:
        push    r2
        push    r1
        push    r0
        ld      r0, QUADRO_INT
        push    r0
        call    _f_so_chamada
        addq    sp, 8
        ret

; ------------------------------------------------------------------
; Relogio: a BIOS salta aqui (jmp) com sp no quadro recem-empilhado.
; so_relogio(quadro) e depois rete.
; ------------------------------------------------------------------
escalonador_trampolim:
        ld      r0, sp
        push    r0
        call    _f_so_relogio
        addq    sp, 2
        rete

; ------------------------------------------------------------------
; Gancho da console (vetor 8). rete restaura tudo do quadro, entao
; sujar r0 aqui e seguro.
; ------------------------------------------------------------------
isr_console:
        ld      r0, (contagem_console)
        addq    r0, 1
        st      r0, (contagem_console)
        jmp     (console_original)

; ------------------------------------------------------------------
; Funcoes chamaveis de C (convencao do mcc: args em (bp+4), (bp+6)...)
; ------------------------------------------------------------------

; int porta_in(int porta)
_f_porta_in:
        push    bp
        ld      bp, sp
        ld      r1, (bp+4)
        ldq     r0, 0
        inb     r0, (r1)
        ld      sp, bp
        pop     bp
        ret

; void porta_out(int porta, int valor)
_f_porta_out:
        push    bp
        ld      bp, sp
        ld      r1, (bp+4)
        ld      r0, (bp+6)
        outb    r0, (r1)
        ld      sp, bp
        pop     bp
        ret

; int ptr_para_int(int *p)  /  int fp_para_int(void (*f)(void))
; o mcc nao tem cast de ponteiro para int: a identidade resolve
_f_ptr_para_int:
_f_int_para_ptr:
_f_fp_para_int:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        ld      sp, bp
        pop     bp
        ret

; int hw_con_disponivel(void) / int hw_con_le(void): saltam direto
; para as rotinas da BIOS (r0 = resultado); o ret delas volta ao C
_f_hw_con_disponivel:
        jmp     bios_console_disponivel
_f_hw_con_le:
        jmp     bios_console_le

; void hw_putc(int c)
_f_hw_putc:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        call    bios_putc
        ld      sp, bp
        pop     bp
        ret

; void hw_halt(void)
_f_hw_halt:
        halt
        ret

; void instala_vetores(void): os handlers executam com paginacao desligada
; e segmentacao plana durante a interrupcao; portanto cs dos vetores fica
; em zero. O rete restaura o s4/s6 paginados do processo interrompido.
_f_instala_vetores:
        ldq     r0, 0
        st      r0, (12)                ; 1
        st      r0, (20)                ; 2
        st      r0, (28)                ; 3
        st      r0, (36)                ; 4
        st      r0, (44)                ; 5
        st      r0, (60)                ; 7
        st      r0, (68)                ; 8
        st      r0, (76)                ; 9
        st      r0, (84)                ; 10
        ld      r0, isr_exc1            ; campo ip (n*8) das excecoes
        st      r0, (8)
        ld      r0, isr_exc2
        st      r0, (16)
        ld      r0, isr_exc3
        st      r0, (24)
        ld      r0, isr_exc4
        st      r0, (32)
        ld      r0, isr_exc5
        st      r0, (40)
        ret

; void ativa_paginacao(int pt): monta um quadro e usa rete para trocar
; sr (P=1) e s4 na mesma instrucao. Chamar com interrupcoes mascaradas.
_f_ativa_paginacao:
        push    bp
        ld      bp, sp
        ld      r2, (bp+4)              ; pt
        ld      r1, QUADRO_INT
        ldq     r0, 0
        st      r0, (r1+)               ; r0
        st      r0, (r1+)               ; r1
        st      r0, (r1+)               ; r2
        st      r0, (r1+)               ; r3
        st      r0, (r1+)               ; r4
        ld      r0, bp
        st      r0, (r1+)               ; bp
        ld      r0, sp
        st      r0, (r1+)               ; sp
        ld      r0, _ap_volta
        st      r0, (r1+)               ; ip
        ld      r0, 0xF000              ; S, P, I, D
        st      r0, (r1+)               ; sr
        ldq     r0, 0
        st      r0, (r1+)               ; s1
        st      r0, (r1+)               ; s2
        st      r0, (r1+)               ; s3
        st      r2, (r1+)               ; s4 = pt
        st      r0, (r1+)               ; s5
        st      r0, (r1+)               ; s6
        st      r0, (r1+)               ; s7
        ld      sp, QUADRO_INT
        rete
_ap_volta:
        ld      sp, bp
        pop     bp
        ret

; void copia_pagina_janela(int *origem): called with P=0 by the page-fault
; handler. Temporarily enables the kernel page table so 0xFE00 maps to the
; physical frame selected in pt_kernel[255], then returns with P=0.
_f_copia_pagina_janela:
        push    bp
        ld      bp, sp
        ld      r1, _g_quadro_aux
        ldq     r0, 0
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        ld      r0, bp
        st      r0, (r1+)
        ld      r0, sp
        st      r0, (r1+)
        ld      r0, _copia_janela_paginada
        st      r0, (r1+)
        ld      r0, 0xF000
        st      r0, (r1+)
        ldq     r0, 0
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        ld      r0, _g_pt_kernel
        st      r0, (r1+)
        ldq     r0, 0
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        ld      r1, _g_quadro_aux
        ld      sp, r1
        rete

_copia_janela_paginada:
        ld      r1, (bp+4)
        ld      r2, 0xFE00
        ld      r3, 256
_copia_janela_laco:
        ld      r0, (r1+)
        st      r0, (r2+)
        addq    r3, -1
        jmpc    nz, _copia_janela_laco

        ld      r1, _g_quadro_aux
        ldq     r0, 0
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        ld      r0, bp
        st      r0, (r1+)
        ld      r0, sp
        st      r0, (r1+)
        ld      r0, _copia_janela_plana
        st      r0, (r1+)
        ld      r0, 0xB000
        st      r0, (r1+)
        ldq     r0, 0
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        st      r0, (r1+)
        ld      r1, _g_quadro_aux
        ld      sp, r1
        rete

_copia_janela_plana:
        ld      sp, bp
        pop     bp
        ret

; excecoes 1-5: so_excecao(quadro, num)
isr_exc1:
        ldq     r1, 1
        jmp     isr_exc_comum
isr_exc2:
        ldq     r1, 2
        jmp     isr_exc_comum
isr_exc3:
        ldq     r1, 3
        jmp     isr_exc_comum
isr_exc4:
        ldq     r1, 4
        jmp     isr_exc_comum
isr_exc5:
        ldq     r1, 5
isr_exc_comum:
        ld      r0, sp                  ; quadro, antes de qualquer push
        push    r1
        push    r0
        call    _f_so_excecao
        addq    sp, 4
        rete

; void disco_le(int face, int trilha, int setor, int destino)
_f_disco_le:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        ld      r1, (bp+6)
        ld      r2, (bp+8)
        ld      r3, (bp+10)
        call    bios_disco_le_setor
        ld      sp, bp
        pop     bp
        ret

; void disco_escreve(int face, int trilha, int setor, int origem)
_f_disco_escreve:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        ld      r1, (bp+6)
        ld      r2, (bp+8)
        ld      r3, (bp+10)
        call    bios_disco_escreve_setor
        ld      sp, bp
        pop     bp
        ret

; int disco_erro(void)
_f_disco_erro:
        call    bios_disco_erro
        ret

; void disco_geometria(int destino): grava 4 palavras em destino
_f_disco_geometria:
        push    bp
        ld      bp, sp
        ld      r0, (bp+4)
        ld      r1, r0
        shr     r1, 8
        outb    r1, (0x14)
        outb    r0, (0x15)
        ld      r0, 128              ; 0x80 = operacao tipo 10 (le geometria)
        outb    r0, (0x13)
_geo_espera:
        inb     r0, (0x13)
        and     r0, 1
        cmp     r0, 0
        jmpc    ne, _geo_espera
        ld      sp, bp
        pop     bp
        ret

; int hw_cnt_console(void)
_f_hw_cnt_console:
        ld      r0, (contagem_console)
        ret

; int hw_tiques(void): contador_tiques da BIOS (um incremento por
; interrupcao de relogio) -- base das metricas de tempo da Parte III
_f_hw_tiques:
        ld      r0, (contador_tiques)
        ret

        .data
contagem_console:
        .dw     0
console_original:
        .dw     0
