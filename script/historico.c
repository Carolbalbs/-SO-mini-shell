#include "index.h"
#include "linenoise/linenoise.h"
#include <fcntl.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/stat.h>

/*
** Histórico guardado em ~/.liga/historico (D40), uma linha por comando.
** Toda gravação relê o arquivo com ele travado, e por isso várias sessões
** abertas ao mesmo tempo somam em vez de apagar uma a outra.
*/
#define PASTA "/." PALAVRA
#define ARQUIVO PASTA "/historico"
#define MAXIMO 1000
#define TENTATIVAS_TRAVA 20     /* de 10 em 10 ms */

static char pasta[PATH_MAX];
static char arquivo[PATH_MAX];

/* A sessão segue sem o arquivo; a pessoa é avisada uma vez só. */
static void Avisar(void) {
    static bool avisou = false;

    if (!avisou)
        Erro("o histórico desta sessão não será guardado: %s.",
             errno ? strerror(errno) : "falta a pasta pessoal (HOME)");
    avisou = true;
}

static bool EscreverTudo(int fd, const char *texto, size_t tamanho) {
    while (tamanho) {
        ssize_t n = write(fd, texto, tamanho);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        texto += n;
        tamanho -= (size_t)n;
    }
    return true;
}

/* Abre só arquivo comum: um FIFO, por exemplo, prenderia a sessão. */
static int Abrir(int modo) {
    struct stat info;
    int fd = open(arquivo, modo | O_NONBLOCK | O_CLOEXEC, 0600);

    if (fd < 0)
        return -1;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode))
        return fd;
    close(fd);
    errno = EINVAL;
    return -1;
}

/* Devolve o conteúdo terminado em '\0', ou NULL se a leitura falhar. */
static char *LerTudo(int fd, size_t *tamanho) {
    char *texto = NULL;
    size_t total = 0, espaco = 0;

    while (true) {
        if (total + 1 >= espaco) {
            espaco = espaco ? espaco * 2 : 65536;
            texto = Realocar(texto, espaco);
        }
        ssize_t n = read(fd, texto + total, espaco - total - 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            free(texto);
            return NULL;
        }
        if (n == 0)
            break;
        total += (size_t)n;
    }
    texto[total] = '\0';
    *tamanho = total;
    return texto;
}

/* Abre e trava. Outra sessão pode ter trocado o arquivo enquanto esta
   esperava; nesse caso, a trava é do arquivo antigo e é preciso reabrir. */
static int AbrirTravado(void) {
    for (int i = 0; i < TENTATIVAS_TRAVA; i++) {
        struct stat aberto, atual;
        int fd = Abrir(O_RDWR | O_CREAT | O_APPEND);

        if (fd < 0)
            return -1;
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
            if (fstat(fd, &aberto) == 0 && stat(arquivo, &atual) == 0
                && aberto.st_ino == atual.st_ino && aberto.st_dev == atual.st_dev)
                return fd;
            close(fd);
            continue;
        }
        int erro = errno;
        close(fd);
        errno = erro;
        if (erro != EWOULDBLOCK && erro != EINTR)
            return -1;
        usleep(10000);
    }
    errno = EBUSY;
    return -1;
}

/* Troca o arquivo inteiro de uma vez: se faltar disco no meio, o antigo fica. */
static bool Substituir(const char *texto, size_t tamanho) {
    char novo[PATH_MAX + 32];
    int fd, erro;
    bool certo;

    snprintf(novo, sizeof(novo), "%s.%ld", arquivo, (long)getpid());
    unlink(novo);
    fd = open(novo, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    certo = fchmod(fd, 0600) == 0 && EscreverTudo(fd, texto, tamanho);
    erro = errno;
    if (close(fd) != 0 && certo) {
        certo = false;
        erro = errno;
    }
    if (certo && rename(novo, arquivo) == 0)
        return true;
    if (certo)
        erro = errno;
    unlink(novo);
    errno = erro;
    return false;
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
        certo = Substituir(inicio, (size_t)(nova + n + 1 - inicio));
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
    const char *casa = getenv("HOME");
    size_t tamanho;
    char *texto;
    int fd;

    /* +1: o linenoise usa um lugar para a linha que está sendo digitada */
    linenoiseHistorySetMaxLen(MAXIMO + 1);
    errno = 0;
    if (!casa || casa[0] != '/') {
        Avisar();
        return;
    }
    if (strlen(casa) + sizeof(ARQUIVO) > sizeof(arquivo)) {
        errno = ENAMETOOLONG;
        Avisar();
        return;
    }
    snprintf(pasta, sizeof(pasta), "%s" PASTA, casa);
    snprintf(arquivo, sizeof(arquivo), "%s" ARQUIVO, casa);

    fd = Abrir(O_RDONLY);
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
    if (mkdir(pasta, 0700) == 0)
        chmod(pasta, 0700);     /* o umask pode ter tirado permissões */
    fd = AbrirTravado();
    if (fd < 0) {
        Avisar();
        return;
    }
    if (fchmod(fd, 0600) != 0 || !Acrescentar(fd, linha))
        Avisar();
    close(fd);
}
