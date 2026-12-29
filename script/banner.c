#include "index.h"
#include <ctype.h>
#include <sys/ioctl.h>

#define LINHAS 5
#define COLUNAS 5

/* Cada letra tem 5 linhas; em cada linha, 5 bits dizem quais blocos pintar. */
static const unsigned char letras[26][LINHAS] = {
    {0x0E, 0x11, 0x1F, 0x11, 0x11}, {0x1E, 0x11, 0x1E, 0x11, 0x1E}, /* A B */
    {0x0F, 0x10, 0x10, 0x10, 0x0F}, {0x1E, 0x11, 0x11, 0x11, 0x1E}, /* C D */
    {0x1F, 0x10, 0x1E, 0x10, 0x1F}, {0x1F, 0x10, 0x1E, 0x10, 0x10}, /* E F */
    {0x0F, 0x10, 0x13, 0x11, 0x0F}, {0x11, 0x11, 0x1F, 0x11, 0x11}, /* G H */
    {0x0E, 0x04, 0x04, 0x04, 0x0E}, {0x07, 0x01, 0x01, 0x11, 0x0E}, /* I J */
    {0x11, 0x12, 0x1C, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x1F}, /* K L */
    {0x11, 0x1B, 0x15, 0x11, 0x11}, {0x11, 0x19, 0x15, 0x13, 0x11}, /* M N */
    {0x0E, 0x11, 0x11, 0x11, 0x0E}, {0x1E, 0x11, 0x1E, 0x10, 0x10}, /* O P */
    {0x0E, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x1E, 0x12, 0x11}, /* Q R */
    {0x0F, 0x10, 0x0E, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04}, /* S T */
    {0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x0A, 0x04}, /* U V */
    {0x11, 0x11, 0x15, 0x1B, 0x11}, {0x11, 0x0A, 0x04, 0x0A, 0x11}, /* W X */
    {0x11, 0x0A, 0x04, 0x04, 0x04}, {0x1F, 0x02, 0x04, 0x08, 0x1F}, /* Y Z */
};

/* O desenho sai da palavra reservada. Se ela tiver algo além de letras sem
   acento, ou não couber na janela, sai escrita normalmente. */
static bool DaParaDesenhar(void) {
    struct winsize janela;
    size_t largura = strlen(PALAVRA) * (COLUNAS + 1);

    for (const char *p = PALAVRA; *p; p++)
        if (!isascii((unsigned char)*p) || !isalpha((unsigned char)*p))
            return false;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &janela) == 0 && janela.ws_col)
        return largura <= janela.ws_col;
    return largura <= 80;
}

void imprimir_banner(void) {
    imprimir("\n%s", cor(stdout, ROSA));
    if (DaParaDesenhar()) {
        for (int linha = 0; linha < LINHAS; linha++) {
            for (const char *p = PALAVRA; *p; p++) {
                unsigned char bits = letras[tolower((unsigned char)*p) - 'a'][linha];
                for (int coluna = COLUNAS - 1; coluna >= 0; coluna--)
                    imprimir("%s", (bits >> coluna) & 1 ? "█" : " ");
                imprimir(" ");
            }
            imprimir("\n");
        }
    } else {
        imprimir("%s\n", PALAVRA);
    }
    imprimir("%s\nDigite help para ver os comandos e exit para sair.\n\n", cor(stdout, RST));
}

void carregamentoAnimado(void) {
    const char *carregando[] = {
        "[      ]",
        "[=     ]",
        "[==    ]",
        "[===   ]",
        "[====💥]",
    };
    const int quadros = sizeof(carregando) / sizeof(carregando[0]);

    imprimir("%sSaindo do " PALAVRA "...%s\n", cor(stdout, ROSA), cor(stdout, RST));
    for (int i = 0; i < quadros; i++) {
        imprimir("\r%s%s%s", cor(stdout, AMARELO), carregando[i], cor(stdout, RST));
        fflush(stdout);
        usleep(421337);
    }
    imprimir("%s\n✅ EXIT ✅%s\n", cor(stdout, CIANO), cor(stdout, RST));
}
