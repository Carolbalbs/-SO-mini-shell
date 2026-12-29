#include "index.h"

#define MAIOR_NOME 32

static int Menor(int a, int b) {
    return a < b ? a : b;
}

/* Quantas letras trocar, pôr, tirar ou inverter para ir de a até b. */
static int Distancia(const char *a, const char *b) {
    int d[MAIOR_NOME + 1][MAIOR_NOME + 1];
    int n = (int)strlen(a), m = (int)strlen(b);

    for (int i = 0; i <= n; i++)
        d[i][0] = i;
    for (int j = 0; j <= m; j++)
        d[0][j] = j;
    for (int i = 1; i <= n; i++) {
        for (int j = 1; j <= m; j++) {
            d[i][j] = Menor(d[i - 1][j - 1] + (a[i - 1] != b[j - 1]),
                            Menor(d[i - 1][j], d[i][j - 1]) + 1);
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                d[i][j] = Menor(d[i][j], d[i - 2][j - 2] + 1);
        }
    }
    return d[n][m];
}

/* O comando mais parecido com o que foi digitado, ou NULL se nenhum for. */
const char *ComandoParecido(const char *digitado) {
    const char *melhor = NULL;
    size_t n = strlen(digitado);
    int limite = n <= 3 ? 1 : 2;

    if (n < 2 || n > MAIOR_NOME)
        return NULL;
    for (int i = 0; comandos_integrados[i].nome_comando; i++) {
        const char *nome = comandos_integrados[i].nome_comando;
        if (!comandos_integrados[i].grupo || strlen(nome) > MAIOR_NOME)
            continue;
        /* "landing" lembra "landing-page" mesmo faltando muitas letras */
        int distancia = n >= 3 && !strncmp(nome, digitado, n) ? 1 : Distancia(digitado, nome);
        if (distancia <= limite) {
            melhor = nome;
            limite = distancia - 1;
        }
    }
    return melhor;
}
