#include "index.h"
#include "linenoise/linenoise.h"
#include <dirent.h>
#include <sys/stat.h>

/* O linenoise guarda a linha completada num buffer que começa com 4096 bytes. */
#define MAIOR_LINHA 4000

typedef struct s_opcoes
{
    char    **itens;
    size_t  total;
}   t_opcoes;

static void Adicionar(t_opcoes *opcoes, char *item) {
    opcoes->itens = Realocar(opcoes->itens, (opcoes->total + 1) * sizeof(char *));
    opcoes->itens[opcoes->total++] = item;
}

static int Comparar(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static char *Juntar(const char *a, const char *b, const char *c) {
    char *novo = AlocarMemoria(strlen(a) + strlen(b) + strlen(c) + 1);

    strcpy(novo, a);
    strcat(novo, b);
    strcat(novo, c);
    return novo;
}

/* Escreve o caminho de um jeito que ProximaPalavra lê de volta igual. */
static char *PorAspas(const char *texto, bool til, bool pediu_aspas) {
    const char *especiais = " \t\"'\\|&<>;$`*?()[]{}#!~";
    const char *inicio = til ? "~/" : "";
    const char *resto = til ? texto + 2 : texto;
    char aspas = '"';
    size_t n;
    char *novo;

    if (!pediu_aspas && !strpbrk(resto, especiais))
        return Juntar(inicio, resto, "");
    if (strpbrk(resto, "\"\\$`") && !strchr(resto, '\''))
        aspas = '\'';
    novo = AlocarMemoria(strlen(texto) * 2 + 5);
    n = (size_t)sprintf(novo, "%s%c", inicio, aspas);
    for (; *resto; resto++) {
        if (aspas == '"' && strchr("\"\\$`", *resto))
            novo[n++] = '\\';
        novo[n++] = *resto;
    }
    novo[n++] = aspas;
    novo[n] = '\0';
    return novo;
}

/* Comandos que começam com o texto. Com `antes`, a segunda palavra ("new s"). */
static void OpcoesDeComando(t_opcoes *opcoes, const char *antes, const char *texto) {
    size_t n = strlen(antes);

    for (int i = 0; comandos_integrados[i].nome_comando; i++) {
        const char *nome = comandos_integrados[i].nome_comando;
        if (n) {
            if (strncmp(nome, antes, n) || nome[n] != ' ')
                continue;
            nome += n + 1;
        }
        if (strncmp(nome, texto, strlen(texto)))
            continue;
        char *item = Juntar(nome, "", "");
        item[strcspn(item, " ")] = '\0';
        bool repetido = false;
        for (size_t j = 0; j < opcoes->total; j++)
            repetido = repetido || !strcmp(opcoes->itens[j], item);
        if (repetido)
            free(item);
        else
            Adicionar(opcoes, item);
    }
}

static bool TemControle(const char *nome) {
    for (; *nome; nome++)
        if ((unsigned char)*nome < ' ' || *nome == 127)
            return true;
    return false;
}

static void OpcoesDeCaminho(t_opcoes *opcoes, const t_palavra *palavra, bool so_pastas) {
    const char *texto = palavra->texto ? palavra->texto : "";
    const char *barra = strrchr(texto, '/');
    size_t tamanho_pasta = barra ? (size_t)(barra - texto) + 1 : 0;
    const char *comeco = texto + tamanho_pasta;
    char *pasta = Juntar(texto, "", "");
    char *aberta;
    struct dirent *entrada;
    DIR *dir;

    pasta[tamanho_pasta] = '\0';
    if (palavra->til && !barra) {
        Adicionar(opcoes, Juntar("~/", "", ""));
        free(pasta);
        return;
    }
    aberta = palavra->til ? ExpandirTil(pasta) : Juntar(pasta, "", "");
    dir = opendir(*aberta ? aberta : ".");
    while (dir && (entrada = readdir(dir))) {
        const char *nome = entrada->d_name;
        struct stat info;

        if (strncmp(nome, comeco, strlen(comeco)) || TemControle(nome)
            || (nome[0] == '.' && comeco[0] != '.')
            || !strcmp(nome, ".") || !strcmp(nome, ".."))
            continue;
        char *real = Juntar(aberta, nome, "");
        bool e_pasta = stat(real, &info) == 0 && S_ISDIR(info.st_mode);
        free(real);
        if (so_pastas && !e_pasta)
            continue;
        char *caminho = Juntar(pasta, nome, e_pasta ? "/" : "");
        Adicionar(opcoes, PorAspas(caminho, palavra->til, palavra->inicio[0] == '"'
                                   || palavra->inicio[0] == '\''));
        free(caminho);
    }
    if (dir)
        closedir(dir);
    free(aberta);
    free(pasta);
}

/* Nomes de projeto para o cd. Pasta com o mesmo nome vence e já está na lista. */
static void OpcoesDeProjeto(t_opcoes *opcoes, const t_palavra *palavra) {
    const char *texto = palavra->texto ? palavra->texto : "";
    t_projetos projetos;
    struct stat info;

    if (palavra->til || strchr(texto, '/') || !LerProjetos(&projetos))
        return;
    for (size_t i = 0; i < projetos.total; i++) {
        const char *nome = projetos.itens[i].nome;

        if (strncmp(nome, texto, strlen(texto)) || TemControle(nome)
            || AcharProjeto(&projetos, nome) != &projetos.itens[i]
            || (stat(nome, &info) == 0 && S_ISDIR(info.st_mode)))
            continue;
        Adicionar(opcoes, PorAspas(nome, false, palavra->inicio[0] == '"'
                                   || palavra->inicio[0] == '\''));
    }
    LiberarProjetos(&projetos);
}

/* Estes comandos não recebem arquivo nem pasta. */
static bool SemCaminho(const char *comando) {
    const char *nomes[] = {"login", "logout", "get", "list", "doctor"};

    for (size_t i = 0; i < sizeof(nomes) / sizeof(nomes[0]); i++)
        if (!strcmp(comando, nomes[i]))
            return true;
    return false;
}

static void Completar(const char *linha, linenoiseCompletions *lista) {
    const char *cursor = linha;
    char *anterior = Juntar("", "", "");    /* primeira palavra do comando */
    int posicao = 0;                        /* 0 é o comando */
    t_palavra palavra;
    t_leitura leitura;
    t_opcoes opcoes = {NULL, 0};

    /* Anda até a palavra encostada no fim da linha: é ela que será completada. */
    while (true) {
        leitura = ProximaPalavra(&cursor, &palavra);
        if (leitura != LEU_SIMBOLO && !*cursor)
            break;
        if (leitura == LEU_PALAVRA && posicao == 0 && !strcmp(palavra.texto, PALAVRA)) {
            /* "liga cd" vale como "cd" */
        } else if (leitura == LEU_PALAVRA) {
            if (posicao++ == 0) {
                free(anterior);
                anterior = Juntar(palavra.texto, "", "");
            }
        } else {
            posicao = 0;
            if (leitura == LEU_FIM)
                cursor++;
        }
        free(palavra.texto);
    }

    const char *texto = palavra.texto ? palavra.texto : "";
    if (posicao == 0 && !palavra.til && !strchr(texto, '/'))
        OpcoesDeComando(&opcoes, "", texto);
    else if (posicao == 1)
        OpcoesDeComando(&opcoes, anterior, texto);
    if (!opcoes.total && !SemCaminho(anterior) && (posicao > 0 || palavra.til || strchr(texto, '/')))
        OpcoesDeCaminho(&opcoes, &palavra, posicao > 0 && !strcmp(anterior, "cd"));
    if (posicao == 1 && !strcmp(anterior, "cd"))
        OpcoesDeProjeto(&opcoes, &palavra);

    if (opcoes.total)
        qsort(opcoes.itens, opcoes.total, sizeof(char *), Comparar);
    char *antes = Juntar(linha, "", "");
    antes[palavra.inicio - linha] = '\0';
    for (size_t i = 0; i < opcoes.total; i++) {
        char *item = opcoes.itens[i];
        size_t n = strlen(item);
        bool pasta = item[n - 1] == '/' || (n > 1 && item[n - 2] == '/');
        /* Opção única que não é pasta: já deixa o espaço para o que vem depois. */
        char *completa = Juntar(antes, item, opcoes.total == 1 && !pasta ? " " : "");
        if (strlen(completa) < MAIOR_LINHA)
            linenoiseAddCompletion(lista, completa);
        free(completa);
        free(item);
    }
    free(antes);
    free(opcoes.itens);
    free(palavra.texto);
    free(anterior);
}

void PrepararTab(void) {
    linenoiseSetMultiLine(1);
    linenoiseSetCompletionCallback(Completar);
}
