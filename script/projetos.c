#include "index.h"
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>

/*
** Registro de projetos em ~/.liga/projetos (D16): um por linha, com o nome, uma
** tabulação e o caminho completo. Linha fora desse formato é ignorada na leitura
** e mantida na gravação.
*/

/* Separa nome e caminho. Os dois apontam para dentro da linha. */
static bool LerLinha(const char *linha, size_t tamanho, size_t *nome, const char **caminho) {
    const char *tab = memchr(linha, '\t', tamanho);

    if (!tab || tab == linha || tab + 1 >= linha + tamanho || tab[1] != '/'
        || memchr(linha, '\0', tamanho))
        return false;
    *nome = (size_t)(tab - linha);
    *caminho = tab + 1;
    return true;
}

/* Registro que ainda não existe conta como vazio. */
bool LerProjetos(t_projetos *projetos) {
    char arquivo[PATH_MAX];
    char *texto;
    size_t tamanho;
    int fd, erro;

    projetos->itens = NULL;
    projetos->total = 0;
    if (!CaminhoGuardado("projetos", arquivo, sizeof(arquivo)))
        return false;
    fd = AbrirGuardado(arquivo, O_RDONLY);
    if (fd < 0)
        return errno == ENOENT;
    texto = LerTudo(fd, &tamanho);
    erro = errno;
    close(fd);
    errno = erro;
    if (!texto)
        return false;

    for (const char *linha = texto; linha < texto + tamanho;) {
        const char *fim = memchr(linha, '\n', (size_t)(texto + tamanho - linha));
        size_t n = fim ? (size_t)(fim - linha) : (size_t)(texto + tamanho - linha);
        const char *caminho;
        size_t nome;

        if (LerLinha(linha, n, &nome, &caminho)) {
            projetos->itens = Realocar(projetos->itens,
                                       (projetos->total + 1) * sizeof(t_projeto));
            t_projeto *novo = &projetos->itens[projetos->total++];
            novo->nome = Formatar("%.*s", (int)nome, linha);
            novo->caminho = Formatar("%.*s", (int)(linha + n - caminho), caminho);
        }
        linha += n + 1;
    }
    free(texto);
    return true;
}

void LiberarProjetos(t_projetos *projetos) {
    for (size_t i = 0; i < projetos->total; i++) {
        free(projetos->itens[i].nome);
        free(projetos->itens[i].caminho);
    }
    free(projetos->itens);
    projetos->itens = NULL;
    projetos->total = 0;
}

/* Nome repetido por edição à mão: vale o primeiro. */
t_projeto *AcharProjeto(const t_projetos *projetos, const char *nome) {
    for (size_t i = 0; i < projetos->total; i++)
        if (!strcmp(projetos->itens[i].nome, nome))
            return &projetos->itens[i];
    return NULL;
}

/* Sem permissão para olhar não é o mesmo que não existir. */
bool PastaSumiu(const char *caminho) {
    struct stat info;

    if (stat(caminho, &info) == 0)
        return !S_ISDIR(info.st_mode);
    return errno == ENOENT || errno == ENOTDIR;
}

/* Põe o projeto no fim. Quem já usava o nome só sai se a pasta sumiu. */
t_registro RegistrarProjeto(const char *nome, const char *caminho) {
    char arquivo[PATH_MAX];
    char *texto = NULL, *novo = NULL;
    size_t tamanho, usado = 0;
    t_registro resultado = NAO_REGISTROU;
    int fd, erro;

    if (!CaminhoGuardado("projetos", arquivo, sizeof(arquivo)))
        return NAO_REGISTROU;
    CriarPastaGuardada(arquivo);
    fd = AbrirTravado(arquivo);
    if (fd < 0)
        return NAO_REGISTROU;
    if (fchmod(fd, 0600) != 0 || !(texto = LerTudo(fd, &tamanho)))
        goto fim;

    char *linha_nova = Formatar("%s\t%s\n", nome, caminho);
    novo = AlocarMemoria(tamanho + 1 + strlen(linha_nova));
    for (const char *linha = texto; linha < texto + tamanho;) {
        const char *quebra = memchr(linha, '\n', (size_t)(texto + tamanho - linha));
        size_t n = quebra ? (size_t)(quebra - linha) : (size_t)(texto + tamanho - linha);
        const char *antigo;
        size_t n_nome;

        if (LerLinha(linha, n, &n_nome, &antigo)
            && n_nome == strlen(nome) && !memcmp(linha, nome, n_nome)) {
            char *pasta = Formatar("%.*s", (int)(linha + n - antigo), antigo);
            bool fica = strcmp(pasta, caminho) && !PastaSumiu(pasta);
            free(pasta);
            if (fica) {
                resultado = NOME_OCUPADO;
                break;
            }
        } else {
            memcpy(novo + usado, linha, n);
            usado += n;
            novo[usado++] = '\n';
        }
        linha += n + 1;
    }
    memcpy(novo + usado, linha_nova, strlen(linha_nova));
    usado += strlen(linha_nova);
    free(linha_nova);
    if (resultado != NOME_OCUPADO && SubstituirGuardado(arquivo, novo, usado))
        resultado = REGISTROU;

fim:
    erro = errno;
    free(texto);
    free(novo);
    close(fd);          /* solta a trava */
    errno = erro;
    return resultado;
}

//LIGA.TOML

static const char *PularEspacos(const char *p) {
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

static bool FimDaLinha(const char *p) {
    p = PularEspacos(p);
    return !*p || *p == '#';
}

/* Texto entre aspas simples ou duplas, numa linha só. NULL se for outra coisa. */
static char *LerTexto(const char *p) {
    char aspas = *p++;
    char *texto;
    size_t n = 0;

    if (aspas != '"' && aspas != '\'')
        return NULL;
    texto = AlocarMemoria(strlen(p) + 1);
    for (; *p && *p != aspas; p++) {
        if (aspas == '"' && *p == '\\') {
            p++;
            if (*p != '"' && *p != '\\')
                break;
        }
        texto[n++] = *p;
    }
    texto[n] = '\0';
    if (*p == aspas && n && FimDaLinha(p + 1))
        return texto;
    free(texto);
    return NULL;
}

/* Se a linha for "chave = ...", devolve o que vem depois do igual. */
static const char *ValorDe(const char *linha, const char *chave) {
    size_t n = strlen(chave);

    if (strncmp(linha, chave, n))
        return NULL;
    linha = PularEspacos(linha + n);
    return *linha == '=' ? PularEspacos(linha + 1) : NULL;
}

/* Lê nome e tipo da seção [projeto]. As outras seções são do site e não são
   conferidas aqui. Devolve false, com errno, se não der para ler o arquivo. */
bool LerConfig(const char *pasta, t_config *config) {
    char *arquivo = Formatar("%s/%s", pasta, ARQUIVO_PROJETO);
    int fd = AbrirGuardado(arquivo, O_RDONLY);
    int erro = errno;
    bool na_secao = false;
    size_t tamanho;
    char *texto, *linha;

    config->nome = NULL;
    config->tipo = NULL;
    free(arquivo);
    errno = erro;
    if (fd < 0)
        return false;
    texto = LerTudo(fd, &tamanho);
    erro = errno;
    close(fd);
    errno = erro;
    if (!texto)
        return false;

    linha = texto;
    if (!strncmp(linha, "\xEF\xBB\xBF", 3))
        linha += 3;             /* marca que alguns editores do Windows põem */
    while (linha) {
        char *fim = strchr(linha, '\n');
        const char *p, *valor;

        if (fim)
            *fim = '\0';
        linha[strcspn(linha, "\r")] = '\0';
        p = PularEspacos(linha);
        if (*p == '[') {
            p = PularEspacos(p + 1);
            na_secao = !strncmp(p, "projeto", 7);
            p = PularEspacos(p + 7 * na_secao);
            na_secao = na_secao && *p == ']' && FimDaLinha(p + 1);
        } else if (na_secao && !config->nome && (valor = ValorDe(p, "nome"))) {
            config->nome = LerTexto(valor);
        } else if (na_secao && !config->tipo && (valor = ValorDe(p, "tipo"))) {
            config->tipo = LerTexto(valor);
        }
        linha = fim ? fim + 1 : NULL;
    }
    free(texto);
    return true;
}

void LiberarConfig(t_config *config) {
    free(config->nome);
    free(config->tipo);
}

/* Sobe da pasta atual até achar um liga.toml, como o git faz com .git (D15).
   NULL fora de um projeto. Quem chama libera. */
char *RaizDoProjeto(void) {
    char pasta[PATH_MAX];

    if (!ObterDiretorioAtual(pasta, sizeof(pasta)) || pasta[0] != '/')
        return NULL;
    while (true) {
        struct stat info;
        char *arquivo = Formatar("%s/%s", pasta, ARQUIVO_PROJETO);
        bool achou = stat(arquivo, &info) == 0 && S_ISREG(info.st_mode);

        free(arquivo);
        if (achou)
            return Formatar("%s", pasta);
        if (!strcmp(pasta, "/"))
            return NULL;
        char *barra = strrchr(pasta, '/');
        barra[barra == pasta] = '\0';
    }
}

//LIST

/* Colunas na tela: um caractere com acento ocupa mais de um byte. */
static int Largura(const char *texto) {
    int n = 0;

    for (; *texto; texto++)
        n += ((unsigned char)*texto & 0xC0) != 0x80;
    return n;
}

int index_listar(char **args) {
    t_projetos projetos;
    int maior = 0;

    if (args[1]) {
        Erro("list não recebe nada depois do nome.");
        return EX_USO;
    }
    if (!LerProjetos(&projetos)) {
        Erro("não foi possível ler os projetos registrados: %s.", MotivoGuardado());
        return EX_ERRO;
    }
    if (!projetos.total)
        imprimir("Nenhum projeto registrado. Para trazer um do GitHub: %sget dono/repo\n",
                 Prefixo());
    for (size_t i = 0; i < projetos.total; i++) {
        int n = Largura(projetos.itens[i].nome);
        maior = n > maior ? n : maior;
    }
    for (size_t i = 0; i < projetos.total; i++) {
        const t_projeto *p = &projetos.itens[i];
        bool sumiu = PastaSumiu(p->caminho);
        t_config config = {NULL, NULL};
        char *nome = ParaMostrar(p->nome), *caminho = ParaMostrar(p->caminho);
        const char *tipo = "-";

        if (!sumiu && LerConfig(p->caminho, &config) && config.tipo
            && (!strcmp(config.tipo, "site") || !strcmp(config.tipo, "repo")))
            tipo = config.tipo;
        imprimir("%s%s%s%*s  %-4s  %s%s\n", cor(stdout, ROSA), nome, cor(stdout, RST),
                 maior - Largura(p->nome), "", tipo, caminho,
                 sumiu ? "  (a pasta não existe mais)" : "");
        LiberarConfig(&config);
        free(nome);
        free(caminho);
    }
    LiberarProjetos(&projetos);
    return EX_OK;
}
