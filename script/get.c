#include "index.h"
#include <limits.h>
#include <sys/stat.h>

/* Letras, números, ponto, - e _: o que o GitHub aceita em nomes. */
static bool NomeValido(const char *nome) {
    const char *validos = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.";

    return *nome && !nome[strspn(nome, validos)] && strcmp(nome, ".") && strcmp(nome, "..");
}

/* Aceita repo, dono/repo e o endereço copiado do GitHub. Sem dono, `dono` sai
   NULL. Quem chama libera os dois. */
static bool SepararRepositorio(const char *texto, char **dono, char **repo) {
    const char *comecos[] = {"https://github.com/", "http://github.com/", "github.com/",
                             "https://www.github.com/", "ssh://git@github.com/",
                             "git@github.com:"};
    bool endereco = false;
    const char *barra;
    size_t n;

    for (size_t i = 0; !endereco && i < sizeof(comecos) / sizeof(comecos[0]); i++) {
        n = strlen(comecos[i]);
        endereco = !strncmp(texto, comecos[i], n);
        texto += endereco ? n : 0;
    }
    barra = strchr(texto, '/');
    *dono = barra ? Formatar("%.*s", (int)(barra - texto), texto) : NULL;
    *repo = Formatar("%s", barra ? barra + 1 : texto);
    n = strlen(*repo);
    if (n && (*repo)[n - 1] == '/')
        (*repo)[--n] = '\0';
    if (n >= 4 && !strcmp(*repo + n - 4, ".git"))
        (*repo)[n - 4] = '\0';
    if (NomeValido(*repo) && (*dono ? NomeValido(*dono) && **dono != '-'
                                    : !endereco && **repo != '-'))
        return true;
    free(*dono);
    free(*repo);
    return false;
}

/* A última linha do que o programa disse, que costuma ter o motivo. */
static const char *UltimaLinha(char *texto) {
    size_t n = strlen(texto);
    char *quebra;

    while (n && (texto[n - 1] == '\n' || texto[n - 1] == '\r'))
        texto[--n] = '\0';
    quebra = strrchr(texto, '\n');
    texto = quebra ? quebra + 1 : texto;
    for (char *c = texto; *c; c++)
        if ((unsigned char)*c < ' ' || *c == 127)
            *c = '?';
    return *texto ? texto : "sem explicação";
}

/* Confere antes de copiar, para o erro dizer o que aconteceu. O GitHub dá a mesma
   resposta para repositório que não existe e para repositório sem acesso. */
static bool Alcanca(const char *dono, const char *repo, t_conta conta, const char *nome) {
    bool conectada = conta == CONTA_CONECTADA;
    char *alvo = Formatar(conectada ? "repos/%s/%s" : "https://github.com/%s/%s.git", dono, repo);
    char *pelo_gh[] = {"gh", "api", "--hostname", "github.com", alvo, "--jq", ".full_name", NULL};
    char *pelo_git[] = {"git", "ls-remote", alvo, "HEAD", NULL};
    char *saida;
    int codigo = CapturarPrograma(conectada ? pelo_gh : pelo_git, &saida);

    if (codigo == 0) {
        /* tudo certo */
    } else if (conectada && strstr(saida, "HTTP 404")) {
        Erro("“%s/%s” não existe, ou a conta %s não tem acesso a ele.\n"
             "  Confira o nome. Se estiver certo, peça acesso a quem cuida do repositório.",
             dono, repo, nome);
    } else if (conta == CONTA_SEM_RESPOSTA && codigo <= EX_SINAL) {
        Erro("não foi possível conferir sua conta do GitHub nem achar “%s/%s” sem ela.\n"
             "  Confira a internet e tente de novo. Para ver a conta: %sdoctor",
             dono, repo, Prefixo());
    } else if (!conectada && (strstr(saida, "could not read Username")
                              || strstr(saida, "Authentication failed")
                              || strstr(saida, "not found"))) {
        Erro("“%s/%s” não existe ou é privado.\n"
             "  Confira o nome. Se for privado, conecte sua conta antes: %slogin",
             dono, repo, Prefixo());
        if (conta == CONTA_SEM_GH)
            ExplicarFaltaDoGh();
    } else if (codigo > EX_SINAL) {
        Erro("a busca foi interrompida. Nada foi copiado.");
    } else {
        Erro("não foi possível falar com o GitHub: %s", UltimaLinha(saida));
    }
    free(saida);
    free(alvo);
    return codigo == 0;
}

/* O nome precisa estar livre no registro e na pasta atual. */
static bool LugarLivre(const char *repo, const char *destino) {
    t_projetos projetos;
    const t_projeto *igual;
    struct stat info;
    bool livre = true;
    char *mostrar;

    if (!LerProjetos(&projetos)) {
        Erro("não foi possível ler os projetos registrados: %s. Nada foi copiado.",
             MotivoGuardado());
        return false;
    }
    igual = AcharProjeto(&projetos, repo);
    if (igual && !PastaSumiu(igual->caminho)) {
        mostrar = ParaMostrar(igual->caminho);
        Erro("já existe um projeto registrado com o nome “%s”, em “%s”. Nada foi copiado.",
             repo, mostrar);
        free(mostrar);
        livre = false;
    } else if (lstat(destino, &info) == 0) {
        mostrar = ParaMostrar(destino);
        Erro("“%s” já existe, e get não mexe no que já está lá. "
             "Rode de outra pasta ou mude o nome dela.", mostrar);
        free(mostrar);
        livre = false;
    }
    LiberarProjetos(&projetos);
    return livre;
}

static int Copiar(const char *dono, const char *repo, const char *destino, bool conectada) {
    char *pelo_gh_de = Formatar("github.com/%s/%s", dono, repo);
    char *pelo_git_de = Formatar("https://github.com/%s/%s.git", dono, repo);
    char *pelo_gh[] = {"gh", "repo", "clone", pelo_gh_de, (char *)destino, NULL};
    char *pelo_git[] = {"git", "clone", "--", pelo_git_de, (char *)destino, NULL};
    int codigo = RodarPrograma(conectada ? pelo_gh : pelo_git);
    struct stat info;

    if (codigo != 0) {
        Erro("a cópia de “%s/%s” não terminou, e o projeto não foi registrado.", dono, repo);
        if (lstat(destino, &info) == 0) {
            char *mostrar = ParaMostrar(destino);
            Erro("sobrou uma cópia incompleta em “%s”. Apague-a antes de tentar de novo.",
                 mostrar);
            free(mostrar);
        }
        codigo = codigo > EX_SINAL ? codigo : EX_ERRO;
    }
    free(pelo_gh_de);
    free(pelo_git_de);
    return codigo;
}

static int Registrar(const char *repo, const char *destino) {
    t_registro resultado = RegistrarProjeto(repo, destino);
    int erro = errno;
    char *mostrar = ParaMostrar(destino);
    t_config config;

    if (resultado == REGISTROU) {
        imprimir("Pronto. “%s” está em %s\n", repo, mostrar);
        if (LerConfig(destino, &config))
            LiberarConfig(&config);
        else if (errno == ENOENT)
            imprimir("Ele ainda não tem " ARQUIVO_PROJETO ", o arquivo que o identifica como "
                     "projeto do pack.\n");
        if (em_sessao)
            imprimir("Para entrar: cd %s\n", repo);
        else
            imprimir("Para entrar, abra a sessão com “" PALAVRA "” e digite: cd %s\n", repo);
    } else if (resultado == NOME_OCUPADO) {
        Erro("a cópia está em “%s”, mas outro projeto foi registrado como “%s” enquanto isso.",
             mostrar, repo);
    } else {
        errno = erro;
        Erro("a cópia está em “%s”, mas não foi possível registrar o projeto: %s.",
             mostrar, MotivoGuardado());
    }
    free(mostrar);
    return resultado == REGISTROU ? EX_OK : EX_ERRO;
}

/* Traz um projeto do GitHub para a pasta atual e o registra (D17). */
int index_get(char **args) {
    char pasta[PATH_MAX];
    char *dono, *repo, *nome = NULL, *destino = NULL;
    t_conta conta;
    int codigo = EX_ERRO;

    if (!args[1] || args[2]) {
        Erro("diga qual repositório trazer: %sget dono/repo", Prefixo());
        return EX_USO;
    }
    if (!SepararRepositorio(args[1], &dono, &repo)) {
        Erro("“%s” não parece um repositório do GitHub. Use repo, dono/repo ou o endereço "
             "https://github.com/dono/repo", args[1]);
        return EX_USO;
    }
    if (!ProgramaExiste("git")) {
        Erro("falta o git, que copia os projetos. Para ver como instalar: %sdoctor", Prefixo());
        goto fim;
    }
    if (!ObterDiretorioAtual(pasta, sizeof(pasta))) {
        Erro("a pasta atual não existe mais. Entre em outra com cd.");
        goto fim;
    }
    if (strchr(pasta, '\n')) {
        Erro("o nome desta pasta tem uma quebra de linha, e o registro não aceita isso. "
             "Rode de outra pasta.");
        goto fim;
    }
    destino = Formatar("%s/%s", strcmp(pasta, "/") ? pasta : "", repo);
    if (!LugarLivre(repo, destino))
        goto fim;

    conta = ConsultarConta(&nome);
    if (!dono && conta == CONTA_CONECTADA) {
        dono = Formatar("%s", nome);
    } else if (!dono && conta == CONTA_SEM_RESPOSTA) {
        Erro("não foi possível falar com o GitHub. Confira a internet e tente de novo.");
        goto fim;
    } else if (!dono) {
        Erro("só com o nome, “%s” é procurado na sua conta, e nenhuma está conectada.\n"
             "  Conecte com %slogin ou diga de quem é: %sget dono/%s",
             repo, Prefixo(), Prefixo(), repo);
        goto fim;
    }
    if (!Alcanca(dono, repo, conta, nome))
        goto fim;
    codigo = Copiar(dono, repo, destino, conta == CONTA_CONECTADA);
    if (codigo == 0)
        codigo = Registrar(repo, destino);
fim:
    free(dono);
    free(repo);
    free(nome);
    free(destino);
    return codigo;
}
