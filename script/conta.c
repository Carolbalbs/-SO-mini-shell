#include "index.h"

/*
** Conta do GitHub (D34). Quem cuida de senha, navegador e acesso guardado é o gh,
** o programa oficial. Aqui só se pergunta a ele qual é a conta.
*/

/* Nome de conta: letras, números, - e _. O resto não é uma resposta do GitHub. */
static bool NomeDeConta(const char *nome) {
    const char *validos = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";

    return *nome && !nome[strspn(nome, validos)];
}

/* Em `nome` (que pode ser NULL) sai a conta conectada; quem chama libera. */
t_conta ConsultarConta(char **nome) {
    char *pergunta[] = {"gh", "api", "--hostname", "github.com", "user", "--jq", ".login", NULL};
    t_conta conta = CONTA_SEM_RESPOSTA;
    char *saida;
    int codigo;

    if (nome)
        *nome = NULL;
    if (!ProgramaExiste("gh"))
        return CONTA_SEM_GH;
    codigo = CapturarPrograma(pergunta, &saida);
    if (codigo == 0)
        saida[strcspn(saida, "\r\n")] = '\0';
    if (codigo == 0 && NomeDeConta(saida)) {
        conta = CONTA_CONECTADA;
        if (nome)
            *nome = Formatar("%s", saida);
    } else if (codigo == 4) {       /* o gh usa 4 para "falta entrar na conta" */
        conta = CONTA_DESCONECTADA;
    } else if (strstr(saida, "HTTP 401")) {
        conta = CONTA_VENCIDA;
    }
    free(saida);
    return conta;
}

void ExplicarFaltaDoGh(void) {
    Erro("falta o gh, o programa oficial do GitHub, que cuida da sua conta.\n"
         "  Debian, Ubuntu e WSL: sudo apt install gh\n"
         "  macOS: brew install gh\n"
         "  Outros sistemas: https://cli.github.com");
}

static bool SemArgumentos(char **args) {
    if (!args[1])
        return true;
    Erro("%s não recebe nada depois do nome.", args[0]);
    return false;
}

/* Com o acesso vindo do ambiente, o gh se recusa a entrar e a sair. */
static void ExplicarFalha(const char *acao) {
    const char *variavel = getenv("GH_TOKEN") ? "GH_TOKEN"
                         : getenv("GITHUB_TOKEN") ? "GITHUB_TOKEN" : NULL;

    if (variavel)
        Erro("o gh não concluiu. A variável %s está definida e vale mais que a conta; "
             "tire-a do ambiente e rode %s%s de novo.", variavel, Prefixo(), acao);
    else
        Erro("o gh não concluiu. Para tentar de novo: %s%s", Prefixo(), acao);
}

int index_login(char **args) {
    char *entrar[] = {"gh", "auth", "login", "--hostname", "github.com",
                      "--git-protocol", "https", "--web", NULL};
    char *nome;
    int codigo;

    if (!SemArgumentos(args))
        return EX_USO;
    switch (ConsultarConta(&nome)) {
        case CONTA_SEM_GH:
            ExplicarFaltaDoGh();
            return EX_ERRO;
        case CONTA_CONECTADA:
            imprimir("Você já está na conta %s. Para trocar, rode %slogout e depois %slogin.\n",
                     nome, Prefixo(), Prefixo());
            free(nome);
            return EX_OK;
        case CONTA_SEM_RESPOSTA:
            Erro("não foi possível falar com o GitHub. Confira a internet e tente de novo.");
            return EX_ERRO;
        case CONTA_DESCONECTADA:
        case CONTA_VENCIDA:
            break;
    }

    codigo = RodarPrograma(entrar);
    if (codigo != 0) {
        ExplicarFalha("login");
        return codigo > EX_SINAL ? codigo : EX_ERRO;
    }
    if (ConsultarConta(&nome) != CONTA_CONECTADA) {
        Erro("o gh terminou, mas não foi possível confirmar a conta. Confira com %sdoctor.",
             Prefixo());
        return EX_ERRO;
    }
    imprimir("Pronto. Conta conectada: %s\n", nome);
    free(nome);
    return EX_OK;
}

int index_logout(char **args) {
    /* sem --user, o gh pergunta qual conta sai quando há mais de uma */
    char *sair[] = {"gh", "auth", "logout", "--hostname", "github.com", NULL, NULL, NULL};
    char *nome, *outra;
    t_conta conta;
    int codigo;

    if (!SemArgumentos(args))
        return EX_USO;
    conta = ConsultarConta(&nome);
    if (conta == CONTA_SEM_GH) {
        ExplicarFaltaDoGh();
        return EX_ERRO;
    }
    if (conta == CONTA_DESCONECTADA) {
        imprimir("Nenhuma conta do GitHub está conectada.\n");
        return EX_OK;
    }
    if (nome) {
        sair[5] = "--user";
        sair[6] = nome;
    }
    codigo = RodarPrograma(sair);
    if (codigo != 0) {
        ExplicarFalha("logout");
        free(nome);
        return codigo > EX_SINAL ? codigo : EX_ERRO;
    }
    if (nome)
        imprimir("Pronto. A conta %s saiu deste computador.\n", nome);
    else
        imprimir("Pronto. A conta saiu deste computador.\n");
    /* O gh guarda várias contas: ao sair de uma, pode passar para outra. */
    if (nome && ConsultarConta(&outra) == CONTA_CONECTADA) {
        imprimir("O gh passou a usar outra conta sua: %s\n", outra);
        free(outra);
    }
    free(nome);
    return EX_OK;
}
