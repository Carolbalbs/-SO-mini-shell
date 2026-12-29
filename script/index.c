#include "index.h"
#include <limits.h>
#include <signal.h>
#include <termios.h>

int  ultimo_status = EX_OK;
bool em_sessao = false;
bool interativo = false;

static struct termios terminal_inicial;

/*
** Um comando novo entra aqui: dispatch, ajuda, Tab e sugestão leem desta tabela.
** Comando com index_indisponivel aparece marcado na ajuda.
*/
t_comando_integrado comandos_integrados[] = {
    {"help", index_ajuda, "Sessão", "mostra esta lista"},
    {"cd", index_cd, "Sessão", "muda de pasta (cd pasta, cd .., cd -, cd ~) ou entra num projeto pelo nome"},
    {"clear", index_limpar, "Sessão", "limpa a tela (ou Ctrl+L)"},
    {"exit", index_sair, "Sessão", "sai (ou Ctrl+D)"},

    {"landing-page", index_indisponivel, "Abrir", "abre a landing page no localhost"},
    {"docs", index_indisponivel, "Abrir", "abre a documentação no localhost"},
    {"area-de-membros", index_indisponivel, "Abrir", "abre a área de membros no localhost"},
    {"mcp", index_indisponivel, "Abrir", "liga o servidor local que o assistente usa"},

    {"install", index_indisponivel, "Preparar", "baixa as dependências dos projetos"},
    {"update", index_indisponivel, "Preparar", "traz a versão nova do pack"},
    {"doctor", index_doctor, "Preparar", "confere o ambiente e diz como resolver"},

    {"login", index_login, "Conta", "conecta a conta do GitHub"},
    {"logout", index_logout, "Conta", "desconecta a conta do GitHub"},

    {"new site", index_indisponivel, "Projetos", "cria um site a partir da semente"},
    {"new repo", index_indisponivel, "Projetos", "cria um repositório a partir da semente"},
    {"get", index_get, "Projetos", "traz um projeto do GitHub: get repo ou get dono/repo"},
    {"list", index_listar, "Projetos", "mostra os projetos registrados"},

    {"new page", index_indisponivel, "Conteúdo", "cria uma página"},
    {"check", index_indisponivel, "Conteúdo", "confere se o conteúdo está certo"},
    {"publish", index_indisponivel, "Conteúdo", "coloca no ar"},

    {"logs", index_indisponivel, "Segundo plano", "mostra as mensagens de um projeto"},
    {"stop", index_indisponivel, "Segundo plano", "fecha um projeto"},

    {"echo", index_eco, NULL, NULL},
    {"env", index_ambiente, NULL, NULL},
    {NULL, NULL, NULL, NULL}
};

const t_comando_integrado *EncontrarComando(char **args) {
    for (int i = 0; comandos_integrados[i].nome_comando; i++) {
        const char *nome = comandos_integrados[i].nome_comando;
        const char *espaco = strchr(nome, ' ');

        if (!espaco) {
            if (!strcmp(nome, args[0]))
                return &comandos_integrados[i];
        } else {
            size_t n = (size_t)(espaco - nome);
            if (strlen(args[0]) == n && !strncmp(nome, args[0], n)
                && args[1] && !strcmp(espaco + 1, args[1]))
                return &comandos_integrados[i];
        }
    }
    return NULL;
}

/* "new" sozinho ou com algo errado depois: diz quais são as opções. */
static bool FaltaSegundaPalavra(const char *primeira) {
    size_t n = strlen(primeira);
    bool achou = false;

    for (int i = 0; n && comandos_integrados[i].nome_comando; i++) {
        const char *nome = comandos_integrados[i].nome_comando;
        if (strncmp(nome, primeira, n) || nome[n] != ' ')
            continue;
        if (!achou)
            Erro("“%s” precisa dizer o que criar. Opções:", primeira);
        fprintf(stderr, "  %s\n", nome);
        achou = true;
    }
    return achou;
}

/* Roda um programa e espera ele terminar. Devolve o código de saída. */
int RodarPrograma(char **args) {
    int status;

    fflush(NULL);
    pid_t pid = CriarProcesso();
    if (pid < 0)
        return EX_OSERR;
    if (pid == INDEX_FILHO)
        ExecutarComando(args[0], args);

    while (EsperarProcessoEspecifico(pid, &status, interativo ? WUNTRACED : 0) == pid) {
        if (WIFSTOPPED(status)) {
            /* Sem jobs (G13), um programa parado prenderia a sessão. */
            kill(pid, SIGCONT);
            continue;
        }
        if (WIFEXITED(status))
            return WEXITSTATUS(status);
        if (interativo)
            tcsetattr(STDIN_FILENO, TCSADRAIN, &terminal_inicial);
        if (WTERMSIG(status) == SIGINT) {
            if (interativo)
                imprimir("\n");
        } else if (WTERMSIG(status) != SIGPIPE) {
            Erro("“%s” parou por causa do sinal %d.", args[0], WTERMSIG(status));
        }
        return EX_SINAL + WTERMSIG(status);
    }
    return EX_OSERR;
}

static int ExecutarPrograma(char **args) {
    fflush(NULL);
    /* Chamado direto, o programa toma o lugar deste processo: sinais e código
       de saída chegam a quem chamou sem intermediário. */
    if (!em_sessao)
        ExecutarComando(args[0], args);
    return RodarPrograma(args);
}

static int ExecutarArgumentos(char **args) {
    const t_comando_integrado *comando;

    /* As mensagens ensinam "liga install"; quem copia isso na sessão acerta. */
    if (em_sessao && !strcmp(args[0], PALAVRA)) {
        if (!args[1]) {
            imprimir("Você já está na sessão. Digite help para ver os comandos.\n");
            return EX_OK;
        }
        args++;
    }
    comando = EncontrarComando(args);
    if (comando)
        return comando->funcao(args);
    if (FaltaSegundaPalavra(args[0]))
        return EX_USO;
    return ExecutarPrograma(args);
}

static char *MontarPrompt(void) {
    char pasta[PATH_MAX];
    const char *casa = PastaPessoal();
    const char *mostrar = pasta;
    const char *til = "";
    size_t n = casa ? strlen(casa) : 0;

    if (!ObterDiretorioAtual(pasta, sizeof(pasta))) {
        mostrar = "(esta pasta não existe mais)";
    } else if (n > 1 && !strncmp(pasta, casa, n) && (!pasta[n] || pasta[n] == '/')) {
        mostrar = pasta + n;
        til = "~";
    }

    const char *formato = "%s" PALAVRA "%s %s%s%s%s $ ";
    const char *c1 = cor(stdout, ROSA), *c2 = cor(stdout, ROXO), *fim = cor(stdout, RST);
    int tamanho = snprintf(NULL, 0, formato, c1, fim, c2, til, mostrar, fim);
    char *prompt = AlocarMemoria((size_t)tamanho + 1);
    snprintf(prompt, (size_t)tamanho + 1, formato, c1, fim, c2, til, mostrar, fim);

    /* Nome de pasta com caractere de controle não pode mexer no terminal. */
    size_t cores = strlen(c1) + strlen(PALAVRA) + strlen(fim) + 1 + strlen(c2);
    size_t fim_pasta = cores + strlen(til) + strlen(mostrar);
    for (size_t i = cores; i < fim_pasta; i++)
        if ((unsigned char)prompt[i] < ' ' || prompt[i] == 127)
            prompt[i] = '?';
    return prompt;
}

/* Uma colagem pode trazer várias linhas: cada uma é um comando. */
static void ExecutarLinha(const char *linha) {
    while (*linha) {
        char **args = DividirLinha(&linha);
        if (!args) {
            ultimo_status = EX_USO;
            return;
        }
        if (args[0])
            ultimo_status = ExecutarArgumentos(args);
        fflush(stdout);
        LiberarArgumentos(args);
    }
}

static int Sessao(void) {
    em_sessao = true;
    interativo = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (interativo) {
        tcgetattr(STDIN_FILENO, &terminal_inicial);
        IgnorarSinais();
        PrepararTab();
        imprimir_banner();
        CarregarHistorico();
    }

    while (true) {
        char *linha;

        if (interativo) {
            char *prompt = MontarPrompt();
            linha = LerLinhaEditavel(prompt);
            free(prompt);
        } else {
            linha = ler_linha(STDIN_FILENO);
        }
        if (!linha)
            return ultimo_status;
        ExecutarLinha(linha);
        free(linha);
    }
}

int main(int argc, char **argv) {
    if (argc < 2)
        return Sessao();
    if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))
        return index_ajuda(argv + 1);
    return ExecutarArgumentos(argv + 1);
}
