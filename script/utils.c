#include "index.h"
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/stat.h>

const char *cor(FILE *saida, const char *codigo) {
    const char *sem_cor = getenv("NO_COLOR");

    if ((sem_cor && *sem_cor) || !isatty(fileno(saida)))
        return "";
    return codigo;
}

/* Todo erro sai em stderr, começando pela palavra reservada. */
void Erro(const char *formato, ...) {
    va_list lista;

    fflush(stdout);
    fprintf(stderr, "%s" PALAVRA ":%s ", cor(stderr, VERMELHO), cor(stderr, RST));
    va_start(lista, formato);
    vfprintf(stderr, formato, lista);
    va_end(lista);
    fputc('\n', stderr);
}

//PASTAS

bool ObterDiretorioAtual(char *buf, size_t tamanho) {
    return getcwd(buf, tamanho) != NULL;
}

const char *PastaPessoal(void) {
    const char *casa = getenv("HOME");
    struct passwd *conta;

    if (casa && *casa)
        return casa;
    conta = getpwuid(getuid());
    return conta ? conta->pw_dir : NULL;
}

/* Troca o ~ do começo pela pasta pessoal. Quem chama libera o resultado. */
char *ExpandirTil(const char *caminho) {
    const char *casa = PastaPessoal();
    char *novo;

    if (caminho[0] != '~' || (caminho[1] && caminho[1] != '/') || !casa)
        casa = "";
    else
        caminho++;
    novo = AlocarMemoria(strlen(casa) + strlen(caminho) + 1);
    strcpy(novo, casa);
    strcat(novo, caminho);
    return novo;
}

int MudarDiretorio(const char *caminho) {
    if (chdir(caminho) == 0)
        return 0;
    switch (errno) {
        case ENOENT:
            Erro("a pasta “%s” não existe.", caminho);
            break;
        case ENOTDIR:
            Erro("“%s” não é uma pasta.", caminho);
            break;
        case EACCES:
            Erro("sem permissão para entrar em “%s”.", caminho);
            break;
        default:
            Erro("não foi possível entrar em “%s”: %s.", caminho, strerror(errno));
    }
    return -1;
}

//MEMÓRIA

void *AlocarMemoria(size_t tamanho) {
    return Realocar(NULL, tamanho);
}

void *Realocar(void *ptr, size_t tamanho) {
    void *novo_ptr = realloc(ptr, tamanho ? tamanho : 1);

    if (!novo_ptr) {
        Erro("faltou memória.");
        exit(EX_OSERR);
    }
    return novo_ptr;
}

//SINAIS E PROCESSOS

/* Teclas que geram sinal: Ctrl+C, Ctrl+\ e Ctrl+Z */
static const int sinais_do_teclado[] = {SIGINT, SIGQUIT, SIGTSTP};
#define TOTAL_SINAIS (sizeof(sinais_do_teclado) / sizeof(sinais_do_teclado[0]))
static struct sigaction sinais_originais[TOTAL_SINAIS];
static bool sinais_ignorados = false;

/* A sessão ignora esses sinais; só o programa em execução os recebe. */
void IgnorarSinais(void) {
    struct sigaction ignorar;

    memset(&ignorar, 0, sizeof(ignorar));
    ignorar.sa_handler = SIG_IGN;
    sigemptyset(&ignorar.sa_mask);
    for (size_t i = 0; i < TOTAL_SINAIS; i++)
        sigaction(sinais_do_teclado[i], &ignorar, &sinais_originais[i]);
    sinais_ignorados = true;
}

static void RestaurarSinais(void) {
    for (size_t i = 0; sinais_ignorados && i < TOTAL_SINAIS; i++)
        /* Ctrl+Z segue ignorado: sem jobs, não haveria como retomar. */
        if (sinais_do_teclado[i] != SIGTSTP)
            sigaction(sinais_do_teclado[i], &sinais_originais[i], NULL);
}

pid_t CriarProcesso(void) {
    pid_t pid = fork();

    if (pid < 0)
        Erro("não foi possível criar o processo: %s.", strerror(errno));
    return pid;
}

/* Troca o processo atual pelo programa. Só volta a existir código daqui para
   baixo se o programa não puder ser executado; aí avisa e encerra. */
void ExecutarComando(const char *arquivo, char *const argv[]) {
    struct stat info;
    const char *parecido;
    int codigo = EX_SEM_PERMISSAO;
    int erro;

    RestaurarSinais();
    execvp(arquivo, argv);
    erro = errno;

    if (strchr(arquivo, '/') && stat(arquivo, &info) == 0 && S_ISDIR(info.st_mode)) {
        Erro("“%s” é uma pasta. Para entrar nela: cd \"%s\"", arquivo, arquivo);
    } else if (erro == ENOENT || erro == ENOTDIR) {
        codigo = EX_NAO_ENCONTRADO;
        parecido = ComandoParecido(arquivo);
        if (strchr(arquivo, '/'))
            Erro("não foi possível encontrar “%s”.", arquivo);
        else if (parecido)
            Erro("o comando “%s” não existe. Você quis dizer “%s”?", arquivo, parecido);
        else
            Erro("o comando “%s” não existe. Digite “%shelp” para ver a lista.",
                 arquivo, em_sessao ? "" : PALAVRA " ");
    } else if (erro == EACCES) {
        Erro("sem permissão para executar “%s”.", arquivo);
    } else {
        Erro("não foi possível executar “%s”: %s.", arquivo, strerror(erro));
    }
    fflush(stderr);
    _exit(codigo);
}

/* Espera um filho específico. O status sai como o waitpid entrega. */
pid_t EsperarProcessoEspecifico(pid_t pid, int *status, int opcoes) {
    pid_t resultado;

    do {
        resultado = waitpid(pid, status, opcoes);
    } while (resultado == -1 && errno == EINTR);
    if (resultado == -1)
        Erro("não foi possível esperar o processo: %s.", strerror(errno));
    return resultado;
}
