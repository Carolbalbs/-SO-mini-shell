#include "index.h"
#include <fcntl.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/stat.h>

/*
** Arquivos guardados em ~/.liga: só a própria pessoa lê, várias sessões podem
** gravar ao mesmo tempo e uma gravação que falha não estraga o que havia.
*/
#define PASTA "/." PALAVRA
#define TENTATIVAS_TRAVA 20     /* de 10 em 10 ms */

/* Monta o caminho de um arquivo em ~/.liga. Quando não dá, devolve false; errno
   zero quer dizer que falta a pasta pessoal. */
bool CaminhoGuardado(const char *nome, char *destino, size_t tamanho) {
    const char *casa = getenv("HOME");

    errno = 0;
    if (!casa || casa[0] != '/')
        return false;
    if ((size_t)snprintf(destino, tamanho, "%s" PASTA "/%s", casa, nome) >= tamanho) {
        destino[0] = '\0';
        errno = ENAMETOOLONG;
        return false;
    }
    return true;
}

/* Cria a pasta ~/.liga, se faltar. */
void CriarPastaGuardada(const char *arquivo) {
    char pasta[PATH_MAX];

    snprintf(pasta, sizeof(pasta), "%s", arquivo);
    *strrchr(pasta, '/') = '\0';
    if (mkdir(pasta, 0700) == 0)
        chmod(pasta, 0700);     /* o umask pode ter tirado permissões */
}

/* Explica por que um arquivo guardado falhou, a partir do errno. */
const char *MotivoGuardado(void) {
    return errno ? strerror(errno) : "falta a pasta pessoal (HOME)";
}

bool EscreverTudo(int fd, const char *texto, size_t tamanho) {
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
int AbrirGuardado(const char *arquivo, int modo) {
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
char *LerTudo(int fd, size_t *tamanho) {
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
int AbrirTravado(const char *arquivo) {
    for (int i = 0; i < TENTATIVAS_TRAVA; i++) {
        struct stat aberto, atual;
        int fd = AbrirGuardado(arquivo, O_RDWR | O_CREAT | O_APPEND);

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
bool SubstituirGuardado(const char *arquivo, const char *texto, size_t tamanho) {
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
