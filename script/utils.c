#include "index.h"
#include <fcntl.h>
#include <limits.h>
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

/* Um printf que devolve o texto. Quem chama libera. */
char *Formatar(const char *formato, ...) {
    va_list lista;
    int tamanho;
    char *texto;

    va_start(lista, formato);
    tamanho = vsnprintf(NULL, 0, formato, lista);
    va_end(lista);
    texto = AlocarMemoria((size_t)tamanho + 1);
    va_start(lista, formato);
    vsnprintf(texto, (size_t)tamanho + 1, formato, lista);
    va_end(lista);
    return texto;
}

/* Como escrever um comando do terminal numa mensagem: "list" ou "liga list". */
const char *Prefixo(void) {
    return em_sessao ? "" : PALAVRA " ";
}

//PASTAS

/* O caminho com ~ e sem caracteres que mexem no terminal. Quem chama libera. */
char *ParaMostrar(const char *caminho) {
    const char *casa = PastaPessoal();
    size_t n = casa ? strlen(casa) : 0;
    bool til = n > 1 && !strncmp(caminho, casa, n) && (!caminho[n] || caminho[n] == '/');
    char *texto = Formatar("%s%s", til ? "~" : "", til ? caminho + n : caminho);

    for (char *c = texto; *c; c++)
        if ((unsigned char)*c < ' ' || *c == 127)
            *c = '?';
    return texto;
}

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
                 arquivo, Prefixo());
    } else if (erro == EACCES) {
        Erro("sem permissão para executar “%s”.", arquivo);
    } else {
        Erro("não foi possível executar “%s”: %s.", arquivo, strerror(erro));
    }
    fflush(stderr);
    _exit(codigo);
}

bool ProgramaExiste(const char *nome) {
    const char *caminho = getenv("PATH");
    bool achou = false;

    while (caminho && !achou) {
        size_t n = strcspn(caminho, ":");
        char *arquivo = Formatar("%.*s/%s", n ? (int)n : 1, n ? caminho : ".", nome);
        struct stat info;

        achou = stat(arquivo, &info) == 0 && S_ISREG(info.st_mode)
                && access(arquivo, X_OK) == 0;
        free(arquivo);
        caminho = caminho[n] ? caminho + n + 1 : NULL;
    }
    return achou;
}

/* Roda um programa sem mostrar nada nem perguntar nada, e devolve o código de
   saída. Em `saida` ficam as mensagens e os erros; quem chama libera. */
int CapturarPrograma(char *const argv[], char **saida) {
    int cano[2], status;
    size_t tamanho;
    pid_t pid;

    *saida = NULL;
    fflush(NULL);
    if (pipe(cano) != 0) {
        *saida = Formatar("%s", strerror(errno));
        return EX_OSERR;
    }
    pid = CriarProcesso();
    if (pid == 0) {
        int nada = open("/dev/null", O_RDONLY);

        dup2(nada, STDIN_FILENO);
        dup2(cano[1], STDOUT_FILENO);
        dup2(cano[1], STDERR_FILENO);
        close(nada);
        close(cano[0]);
        close(cano[1]);
        setenv("LC_ALL", "C", 1);           /* mensagens sempre em inglês */
        setenv("GIT_TERMINAL_PROMPT", "0", 1);
        setenv("GIT_ASKPASS", "", 1);
        setenv("GCM_INTERACTIVE", "never", 1);
        setenv("GH_PROMPT_DISABLED", "1", 1);
        setenv("GH_NO_UPDATE_NOTIFIER", "1", 1);
        unsetenv("GH_DEBUG");
        ExecutarComando(argv[0], argv);
    }
    close(cano[1]);
    if (pid > 0)
        *saida = LerTudo(cano[0], &tamanho);
    close(cano[0]);
    if (!*saida)
        *saida = Formatar("%s", "");
    if (pid < 0 || EsperarProcessoEspecifico(pid, &status, 0) != pid)
        return EX_OSERR;
    return WIFEXITED(status) ? WEXITSTATUS(status) : EX_SINAL + WTERMSIG(status);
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
