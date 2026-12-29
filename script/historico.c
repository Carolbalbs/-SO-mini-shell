#include "index.h"
#include "linenoise/linenoise.h"
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>

/*
** Histórico guardado em ~/.liga/historico (D40), uma linha por comando.
** Toda gravação relê o arquivo com ele travado, e por isso várias sessões
** abertas ao mesmo tempo somam em vez de apagar uma a outra.
*/
#define MAXIMO 1000

static char arquivo[PATH_MAX];

/* A sessão segue sem o arquivo; a pessoa é avisada uma vez só. */
static void Avisar(void) {
    static bool avisou = false;

    if (!avisou)
        Erro("o histórico desta sessão não será guardado: %s.",
             MotivoGuardado());
    avisou = true;
}

static bool Acrescentar(int fd, const char *linha) {
    size_t tamanho, n = strlen(linha), linhas = 1;
    char *texto = LerTudo(fd, &tamanho);
    bool certo;

    if (!texto)
        return false;
    /* O fim do arquivo pode ter ficado sem quebra de linha. */
    size_t quebra = tamanho && texto[tamanho - 1] != '\n';
    char *tudo = AlocarMemoria(tamanho + quebra + n + 2);
    memcpy(tudo, texto, tamanho);
    if (quebra)
        tudo[tamanho] = '\n';
    char *nova = tudo + tamanho + quebra;
    /* Como o linenoise: quebra dentro de um comando colado vira \r. */
    for (size_t i = 0; i < n; i++)
        nova[i] = linha[i] == '\n' ? '\r' : linha[i];
    nova[n] = '\n';
    nova[n + 1] = '\0';
    free(texto);

    char *inicio = nova;
    while (inicio > tudo && linhas < MAXIMO) {
        inicio--;
        while (inicio > tudo && inicio[-1] != '\n')
            inicio--;
        linhas++;
    }
    if (inicio > tudo) {
        certo = SubstituirGuardado(arquivo, inicio, (size_t)(nova + n + 1 - inicio));
    } else {
        certo = EscreverTudo(fd, tudo + tamanho, quebra + n + 1);
        if (!certo) {
            int erro = errno;
            if (ftruncate(fd, (off_t)tamanho) != 0) {
                /* sobra meia linha no arquivo; a sessão segue */
            }
            errno = erro;
        }
    }
    free(tudo);
    return certo;
}

/* Lê o que ficou das outras sessões. Só a sessão interativa chama. */
void CarregarHistorico(void) {
    size_t tamanho;
    char *texto;
    int fd;

    /* +1: o linenoise usa um lugar para a linha que está sendo digitada */
    linenoiseHistorySetMaxLen(MAXIMO + 1);
    if (!CaminhoGuardado("historico", arquivo, sizeof(arquivo))) {
        Avisar();
        return;
    }

    fd = AbrirGuardado(arquivo, O_RDONLY);
    if (fd < 0) {
        if (errno != ENOENT)
            Avisar();
        return;
    }
    texto = LerTudo(fd, &tamanho);
    if (!texto)
        Avisar();
    close(fd);
    for (char *linha = texto; linha && *linha;) {
        char *fim = strchr(linha, '\n');
        if (fim)
            *fim = '\0';
        for (char *c = linha; *c; c++)
            if (*c == '\r')
                *c = '\n';
        if (*linha)
            linenoiseHistoryAdd(linha);
        linha = fim ? fim + 1 : NULL;
    }
    free(texto);
}

/* Põe a linha no histórico da sessão e, se não começar com espaço, no arquivo. */
void GuardarNoHistorico(const char *linha) {
    int fd;

    /* devolve 0 quando repete o comando anterior */
    if (!linenoiseHistoryAdd(linha) || linha[0] == ' ' || !arquivo[0])
        return;
    CriarPastaGuardada(arquivo);
    fd = AbrirTravado(arquivo);
    if (fd < 0) {
        Avisar();
        return;
    }
    if (fchmod(fd, 0600) != 0 || !Acrescentar(fd, linha))
        Avisar();
    close(fd);
}
