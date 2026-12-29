#include "index.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/stat.h>

/*
** Confere o ambiente e diz como resolver (US-11). Só olha: não instala, não apaga
** e não muda nada.
*/
#define NODE_ESPERADO 24        /* ADR 0006 */
#define PORTA 4321              /* a porta padrão do Astro */

typedef enum e_estado
{
    CERTO,
    AVISO,                      /* dá para trabalhar sem isso */
    PROBLEMA
}   t_estado;

static int problemas, avisos;

static void Mostrar(t_estado estado, const char *formato, ...)
    __attribute__((format(printf, 2, 3)));

/* Depois de uma quebra de linha, o texto diz como resolver. */
static void Mostrar(t_estado estado, const char *formato, ...) {
    const char *nomes[] = {"certo", "aviso", "erro "};
    const char *cores[] = {CIANO, AMARELO, VERMELHO};
    va_list lista;

    problemas += estado == PROBLEMA;
    avisos += estado == AVISO;
    imprimir("%s%s%s  ", cor(stdout, cores[estado]), nomes[estado], cor(stdout, RST));
    va_start(lista, formato);
    vprintf(formato, lista);
    va_end(lista);
    imprimir("\n");
    fflush(stdout);
}

/* Primeira linha de "programa --version". Quem chama libera. */
static char *Versao(char *programa) {
    char *args[] = {programa, "--version", NULL};
    char *saida;

    if (CapturarPrograma(args, &saida) != 0)
        saida[0] = '\0';
    saida[strcspn(saida, "\r\n")] = '\0';
    return saida;
}

static void ConferirGit(void) {
    if (!ProgramaExiste("git")) {
        Mostrar(PROBLEMA, "git: não encontrado. Ele copia os projetos.\n"
                "       Debian, Ubuntu e WSL: sudo apt install git\n"
                "       macOS: xcode-select --install\n"
                "       Outros sistemas: https://git-scm.com/downloads");
        return;
    }
    char *versao = Versao("git");
    if (*versao)
        Mostrar(CERTO, "%s", versao);
    else
        Mostrar(PROBLEMA, "git: está instalado, mas não funciona.\n"
                "       Rode git --version para ver o erro.");
    free(versao);
}

static void ConferirConta(void) {
    char *nome;

    switch (ConsultarConta(&nome)) {
        case CONTA_SEM_GH:
            Mostrar(AVISO, "gh: não encontrado. Só faz falta para repositório privado e para "
                    "publicar.\n"
                    "       Debian, Ubuntu e WSL: sudo apt install gh\n"
                    "       macOS: brew install gh\n"
                    "       Outros sistemas: https://cli.github.com");
            Mostrar(AVISO, "login: depende do gh.");
            return;
        case CONTA_CONECTADA:
            Mostrar(CERTO, "gh");
            Mostrar(CERTO, "login: conta %s", nome);
            free(nome);
            return;
        case CONTA_DESCONECTADA:
            Mostrar(CERTO, "gh");
            Mostrar(AVISO, "login: nenhuma conta do GitHub conectada. Só faz falta para "
                    "repositório privado e para publicar.\n       Rode: %slogin", Prefixo());
            return;
        case CONTA_VENCIDA:
            Mostrar(CERTO, "gh");
            Mostrar(AVISO, "login: o GitHub não aceita mais o acesso guardado.\n"
                    "       Rode: %slogin", Prefixo());
            return;
        case CONTA_SEM_RESPOSTA:
            Mostrar(CERTO, "gh");
            Mostrar(AVISO, "login: não deu para conferir, porque o GitHub não respondeu.\n"
                    "       Confira a internet e rode %sdoctor de novo.", Prefixo());
    }
}

static void ConferirNode(void) {
    if (!ProgramaExiste("node")) {
        Mostrar(PROBLEMA, "Node: não encontrado. Ele abre os sites no computador.\n"
                "       Instale a versão %d: https://nodejs.org/pt/download", NODE_ESPERADO);
        return;
    }
    char *versao = Versao("node");
    int numero = versao[0] == 'v' ? atoi(versao + 1) : 0;
    if (!numero)
        Mostrar(PROBLEMA, "Node: está instalado, mas não funciona.\n"
                "       Rode node --version para ver o erro.");
    else if (numero < NODE_ESPERADO)
        Mostrar(PROBLEMA, "Node: a versão é %s, e os projetos precisam da %d.\n"
                "       Instale a versão %d: https://nodejs.org/pt/download",
                versao, NODE_ESPERADO, NODE_ESPERADO);
    else if (numero > NODE_ESPERADO)
        Mostrar(AVISO, "Node: a versão é %s, e os projetos são testados com a %d.\n"
                "       Se algo falhar, use a %d: https://nodejs.org/pt/download",
                versao, NODE_ESPERADO, NODE_ESPERADO);
    else
        Mostrar(CERTO, "Node %s", versao);
    free(versao);
    if (!ProgramaExiste("npm"))
        Mostrar(PROBLEMA, "npm: não encontrado. Ele vem junto com o Node.\n"
                "       Reinstale o Node: https://nodejs.org/pt/download");
}

static bool PortaOcupada(int familia) {
    struct sockaddr_in v4 = {.sin_family = AF_INET, .sin_port = htons(PORTA)};
    struct sockaddr_in6 v6 = {.sin6_family = AF_INET6, .sin6_port = htons(PORTA)};
    int fd = socket(familia, SOCK_STREAM, 0);
    int sim = 1, resultado;
    bool ocupada;

    if (fd < 0)
        return false;           /* computador sem IPv6, por exemplo */
    v4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    v6.sin6_addr = in6addr_loopback;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof(sim));
    if (familia == AF_INET)
        resultado = bind(fd, (struct sockaddr *)&v4, sizeof(v4));
    else
        resultado = bind(fd, (struct sockaddr *)&v6, sizeof(v6));
    ocupada = resultado != 0 && errno == EADDRINUSE;
    close(fd);
    return ocupada;
}

static void ConferirPorta(void) {
    if (PortaOcupada(AF_INET) || PortaOcupada(AF_INET6))
        Mostrar(AVISO, "porta %d: em uso, talvez por um site que já está aberto.\n"
                "       Feche esse programa. Para saber qual é: lsof -i :%d", PORTA, PORTA);
    else
        Mostrar(CERTO, "porta %d livre", PORTA);
}

/* Avisa se a pasta tem dependências do Node declaradas e não instaladas.
   Devolve quantas conferiu (0 ou 1). */
static int ConferirPacotes(const char *pasta, bool *grupo) {
    char *arquivo = Formatar("%s/package.json", pasta);
    char *modulos = Formatar("%s/node_modules", pasta);
    int fd = AbrirGuardado(arquivo, O_RDONLY);
    size_t tamanho;
    char *texto = fd < 0 ? NULL : LerTudo(fd, &tamanho);
    bool usa = texto && (strstr(texto, "\"dependencies\"") || strstr(texto, "\"devDependencies\""));

    /* Com workspaces, os pacotes das pastas de dentro ficam na de fora. */
    if (grupo)
        *grupo = texto && strstr(texto, "\"workspaces\"");
    if (usa) {
        char *mostrar = ParaMostrar(pasta);
        if (PastaSumiu(modulos))
            Mostrar(PROBLEMA, "dependências de %s: não instaladas.\n"
                    "       Rode: npm install --prefix \"%s\"", mostrar, pasta);
        else
            Mostrar(CERTO, "dependências de %s", mostrar);
        free(mostrar);
    }
    if (fd >= 0)
        close(fd);
    free(texto);
    free(modulos);
    free(arquivo);
    return usa;
}

/* O projeto e as pastas logo dentro dele, como landing-page/ e docs/ (D35). */
static void ConferirDependencias(const char *raiz) {
    bool grupo;
    int achou = ConferirPacotes(raiz, &grupo);
    struct dirent **entradas = NULL;
    int total = grupo ? 0 : scandir(raiz, &entradas, NULL, alphasort);

    for (int i = 0; i < total; i++) {
        const char *nome = entradas[i]->d_name;
        if (nome[0] != '.' && strcmp(nome, "node_modules")) {
            char *pasta = Formatar("%s/%s", raiz, nome);
            achou += ConferirPacotes(pasta, NULL);
            free(pasta);
        }
        free(entradas[i]);
    }
    free(entradas);
    if (!achou)
        Mostrar(CERTO, "dependências: este projeto não usa pacotes do Node");
}

static void ConferirProjeto(void) {
    char *raiz = RaizDoProjeto();
    t_config config;

    if (!raiz) {
        Mostrar(AVISO, ARQUIVO_PROJETO ": você não está num projeto, então ele e as "
                "dependências não foram conferidos.\n"
                "       Entre na pasta de um projeto e rode de novo.");
        return;
    }
    char *mostrar = ParaMostrar(raiz);
    if (!LerConfig(raiz, &config)) {
        Mostrar(PROBLEMA, ARQUIVO_PROJETO ": não foi possível ler o de %s: %s.",
                mostrar, strerror(errno));
    } else {
        bool tipo_certo = config.tipo && (!strcmp(config.tipo, "site")
                                          || !strcmp(config.tipo, "repo"));
        if (config.tipo && !tipo_certo)
            Mostrar(PROBLEMA, ARQUIVO_PROJETO " de %s: o tipo precisa ser \"site\" ou \"repo\".",
                    mostrar);
        else if (!config.nome || !config.tipo)
            Mostrar(AVISO, ARQUIVO_PROJETO " de %s: falta %s. Exemplo:\n"
                    "       [projeto]\n"
                    "       nome = \"meu-projeto\"\n"
                    "       tipo = \"site\"      (ou \"repo\")", mostrar,
                    config.nome ? "o tipo" : config.tipo ? "o nome" : "o nome e o tipo");
        else {
            char *nome = ParaMostrar(config.nome);
            Mostrar(CERTO, ARQUIVO_PROJETO ": projeto %s, do tipo %s", nome, config.tipo);
            free(nome);
        }
        LiberarConfig(&config);
    }
    free(mostrar);
    ConferirDependencias(raiz);
    free(raiz);
}

static void ConferirRegistro(void) {
    t_projetos projetos;

    if (!LerProjetos(&projetos)) {
        Mostrar(PROBLEMA, "projetos registrados: não foi possível ler: %s.", MotivoGuardado());
        return;
    }
    for (size_t i = 0; i < projetos.total; i++) {
        if (!PastaSumiu(projetos.itens[i].caminho))
            continue;
        char *nome = ParaMostrar(projetos.itens[i].nome);
        char *caminho = ParaMostrar(projetos.itens[i].caminho);
        Mostrar(AVISO, "projeto %s: a pasta %s não existe mais.\n"
                "       Traga de novo com %sget ou apague a linha dele em ~/." PALAVRA "/projetos",
                nome, caminho, Prefixo());
        free(nome);
        free(caminho);
    }
    LiberarProjetos(&projetos);
}

int index_doctor(char **args) {
    if (args[1]) {
        Erro("doctor não recebe nada depois do nome.");
        return EX_USO;
    }
    problemas = avisos = 0;
    ConferirGit();
    ConferirConta();
    ConferirNode();
    ConferirPorta();
    ConferirProjeto();
    ConferirRegistro();
    if (problemas)
        imprimir("\nO que está como “erro” precisa ser resolvido.\n");
    else
        imprimir("\n%s\n", avisos ? "Dá para trabalhar. Veja os avisos acima." : "Tudo certo.");
    return problemas ? EX_ERRO : EX_OK;
}
