#include "index.h"
#include <limits.h>

int index_sair(char **args) {
    int codigo = ultimo_status;

    if (args[1]) {
        char *resto;
        long numero = strtol(args[1], &resto, 10);
        if (args[2] || !*args[1] || *resto || numero < 0 || numero > 255) {
            Erro("exit aceita no máximo um número de 0 a 255.");
            return EX_USO;
        }
        codigo = (int)numero;
    }
    if (interativo)
        carregamentoAnimado();
    exit(codigo);
}

int index_ambiente(char **args) {
    extern char **environ;
    (void)args;
    if (!environ)
        return(1);
    for (int i = 0; environ[i]; i++)
        imprimir("%s\n", environ[i]);
    return(0);
}

int index_eco(char **args) {
    int inicio = 1;
    bool novaLinha = true;

    if (!args || !args[0])
        return (1);

    // Verifica a opção -n
    if (args[1] && !strcmp(args[1], "-n")) {
        novaLinha = false;
        inicio = 2;
    }

    // Imprime cada argumento separado por espaço
    for (int i = inicio; args[i]; i++) {
        imprimir("%s", args[i]);
        if (args[i + 1])
            imprimir(" ");
    }

    // Imprime nova linha se a opção -n não estiver presente
    if (novaLinha)
        imprimir("\n");
    return (0);
}

int index_ajuda(char **args) {
    const char *grupo = NULL;
    const char *rosa = cor(stdout, ROSA), *roxo = cor(stdout, ROXO), *fim = cor(stdout, RST);

    (void)args;
    if (em_sessao)
        imprimir("Digite o comando e aperte Enter. De fora da sessão, use “" PALAVRA " <comando>”.\n");
    else
        imprimir("Uso: " PALAVRA " <comando>. Sem comando, “" PALAVRA "” abre a sessão.\n");

    for (int i = 0; comandos_integrados[i].nome_comando; i++) {
        const t_comando_integrado *c = &comandos_integrados[i];
        if (!c->grupo)
            continue;
        if (!grupo || strcmp(grupo, c->grupo)) {
            grupo = c->grupo;
            imprimir("\n%s%s%s\n", roxo, grupo, fim);
        }
        imprimir("  %s%-16s%s %s %s\n", rosa, c->nome_comando, fim,
                 c->funcao == index_indisponivel ? "*" : " ", c->descricao);
    }
    imprimir("\n* ainda não disponível nesta versão\n"
             "Programas do computador, como ls e git, também funcionam aqui.\n");
    return EX_OK;
}

/* A pasta com aquele nome vem primeiro; se ela não existir, vale o projeto
   registrado (D39). Só um nome simples pode ser de projeto. */
static int EntrarNaPasta(const char *destino) {
    t_projetos projetos;
    const t_projeto *projeto;
    int resultado = -1;

    if (strchr(destino, '/'))
        return MudarDiretorio(destino);
    if (chdir(destino) == 0)
        return 0;
    if (errno != ENOENT && errno != ENOTDIR)
        return MudarDiretorio(destino);
    if (!LerProjetos(&projetos)) {
        int erro = errno;
        MudarDiretorio(destino);
        errno = erro;
        Erro("também não foi possível ler os projetos registrados: %s.", MotivoGuardado());
        return -1;
    }
    projeto = AcharProjeto(&projetos, destino);
    if (!projeto) {
        resultado = MudarDiretorio(destino);
    } else if (PastaSumiu(projeto->caminho)) {
        char *caminho = ParaMostrar(projeto->caminho);
        Erro("o projeto “%s” estava em “%s”, mas essa pasta não existe mais. "
             "Se quiser, traga de novo com get.", destino, caminho);
        free(caminho);
    } else {
        resultado = MudarDiretorio(projeto->caminho);
    }
    LiberarProjetos(&projetos);
    return resultado;
}

int index_cd(char **args) {
    char antes[PATH_MAX], depois[PATH_MAX];
    const char *destino = args[1];
    bool voltar = destino && !strcmp(destino, "-");

    if (!em_sessao) {
        Erro("cd só funciona dentro da sessão. Abra com “" PALAVRA "” e use cd lá.");
        return EX_ERRO;
    }
    if (destino && args[2]) {
        Erro("cd recebe uma pasta só. Se o nome tem espaço, use aspas: cd \"Guia de Coleta\"");
        return EX_USO;
    }
    if (voltar) {
        destino = getenv("OLDPWD");
        if (!destino || !*destino) {
            Erro("ainda não há pasta anterior para voltar.");
            return EX_ERRO;
        }
    } else if (!destino) {
        destino = PastaPessoal();
        if (!destino) {
            Erro("não foi possível descobrir qual é a sua pasta pessoal.");
            return EX_ERRO;
        }
    }

    bool tem_antes = ObterDiretorioAtual(antes, sizeof(antes));
    if (EntrarNaPasta(destino) != 0)
        return EX_ERRO;
    if (tem_antes)
        setenv("OLDPWD", antes, 1);
    if (ObterDiretorioAtual(depois, sizeof(depois))) {
        setenv("PWD", depois, 1);
        if (voltar)
            imprimir("%s\n", depois);
    }
    return EX_OK;
}

int index_limpar(char **args) {
    (void)args;
    if (isatty(STDOUT_FILENO))
        imprimir("\033[H\033[2J\033[3J");
    return EX_OK;
}

int index_indisponivel(char **args) {
    Erro("“%s” ainda não está disponível nesta versão.", EncontrarComando(args)->nome_comando);
    return EX_UNAVAILABLE;
}
