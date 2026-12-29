#include "index.h"
#include "linenoise/linenoise.h"

/* Lê uma linha byte a byte, sem guardar o que vem depois: o próximo programa
   da sessão ainda pode ler o resto. Usada quando a entrada não é um terminal. */
char *ler_linha(int fd) {
    char *buffer = NULL;
    size_t tamanho_buffer = 0;
    size_t posicao = 0;
    char caractere;

    while (1) {
        ssize_t bytes_lidos = read(fd, &caractere, 1);

        if (bytes_lidos == -1 && errno == EINTR)
            continue;
        if (bytes_lidos == -1) {
            Erro("não foi possível ler a entrada: %s.", strerror(errno));
            free(buffer);
            return NULL;
        }
        if (bytes_lidos == 0 && posicao == 0) {
            free(buffer);
            return NULL; // Fim do arquivo
        }
        if (posicao + 1 >= tamanho_buffer) {
            tamanho_buffer += BUFSIZ;
            buffer = Realocar(buffer, tamanho_buffer);
        }
        if (bytes_lidos == 0 || caractere == '\n') {
            buffer[posicao] = '\0';
            return buffer;
        }
        buffer[posicao++] = caractere;
    }
}

/* Lê com setas, histórico e Tab. NULL quer dizer fim (Ctrl+D). */
char *LerLinhaEditavel(const char *prompt) {
    char *linha;

    while (true) {
        errno = 0;
        linha = linenoise(prompt);
        if (linha)
            break;
        if (errno != EAGAIN)
            return NULL;
        ultimo_status = EX_SINAL + 2; /* Ctrl+C: descarta e recomeça */
    }
    if (linha[strspn(linha, " \t\r\n")])
        linenoiseHistoryAdd(linha);
    return linha;
}

static bool Separador(char c) {
    return c && strchr(" \t\v\f\r", c);
}

static bool Simbolo(char c) {
    return c && strchr("|><&", c);
}

/*
** Lê a próxima palavra a partir de *cursor e avança o cursor.
** Como no sh: aspas simples guardam tudo como está; nas duplas, a barra
** invertida protege " \ $ e `; fora de aspas, protege qualquer caractere.
** Para (LEU_FIM) no fim do texto ou numa quebra de linha fora de aspas.
*/
t_leitura ProximaPalavra(const char **cursor, t_palavra *palavra) {
    const char *p = *cursor;
    char aspas = 0;
    size_t n = 0;

    memset(palavra, 0, sizeof(*palavra));
    while (Separador(*p))
        p++;
    palavra->inicio = p;
    *cursor = p;
    if (!*p || *p == '\n')
        return LEU_FIM;
    if (Simbolo(*p)) {
        palavra->simbolo = *p;
        *cursor = p + 1;
        return LEU_SIMBOLO;
    }

    palavra->til = p[0] == '~'
        && (!p[1] || p[1] == '/' || p[1] == '\n' || Separador(p[1]) || Simbolo(p[1]));
    palavra->texto = AlocarMemoria(strlen(p) + 1);
    for (; *p; p++) {
        if (aspas) {
            if (*p == aspas) {
                aspas = 0;
                continue;
            }
            if (aspas == '"' && *p == '\\' && p[1] && strchr("\"\\$`", p[1]))
                p++;
        } else {
            if (Separador(*p) || Simbolo(*p) || *p == '\n')
                break;
            if (*p == '"' || *p == '\'') {
                aspas = *p;
                continue;
            }
            if (*p == '\\' && p[1])
                p++;
        }
        palavra->texto[n++] = *p;
    }
    palavra->texto[n] = '\0';
    palavra->simbolo = aspas;
    *cursor = p;
    return aspas ? LEU_ASPAS_ABERTAS : LEU_PALAVRA;
}

void LiberarArgumentos(char **args) {
    for (int i = 0; args && args[i]; i++)
        free(args[i]);
    free(args);
}

/* Divide um comando em argumentos. Num erro, avisa e devolve NULL. */
char **DividirLinha(const char **cursor) {
    char **args = AlocarMemoria(sizeof(*args));
    size_t total = 0;
    t_palavra palavra;
    t_leitura leitura;

    args[0] = NULL;
    while ((leitura = ProximaPalavra(cursor, &palavra)) == LEU_PALAVRA) {
        args = Realocar(args, (total + 2) * sizeof(*args));
        if (palavra.til) {
            args[total++] = ExpandirTil(palavra.texto);
            free(palavra.texto);
        } else {
            args[total++] = palavra.texto;
        }
        args[total] = NULL;
    }
    if (leitura == LEU_FIM) {
        if (**cursor == '\n')
            (*cursor)++;
        return args;
    }

    if (leitura == LEU_ASPAS_ABERTAS)
        Erro("faltou fechar as aspas (%c). Nada foi executado.", palavra.simbolo);
    else
        Erro("“%c” ainda não funciona aqui. Nada foi executado. "
             "Se ele faz parte do texto, use aspas.", palavra.simbolo);
    free(palavra.texto);
    LiberarArgumentos(args);
    return NULL;
}
