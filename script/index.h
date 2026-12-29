#ifndef INDEX_H
#define INDEX_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdbool.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include "palavra.h"

/* Códigos de saída */
#define EX_OK 0
#define EX_ERRO 1
#define EX_USO 2                /* erro de digitação: aspas abertas, "|" etc. */
#define EX_UNAVAILABLE 69       /* comando ainda não disponível */
#define EX_OSERR 71
#define EX_SEM_PERMISSAO 126
#define EX_NAO_ENCONTRADO 127
#define EX_SINAL 128            /* somado ao número do sinal */

/*
** Cores ANSI. Use sempre por cor(), que devolve "" quando a saída não é um
** terminal ou quando a variável NO_COLOR existe.
*/
#define AMARELO    "\033[1;33m"
#define CIANO      "\033[1;36m"
#define VERMELHO   "\033[1;31m"
#define ROSA       "\033[1;38;5;162m"
#define ROXO       "\033[1;38;5;97m"
#define RST        "\033[0m"

#define imprimir(...) printf(__VA_ARGS__)
#define INDEX_FILHO 0

typedef struct s_comando_integrado
{
    const char  *nome_comando;  /* pode ter duas palavras, como "new site" */
    int         (*funcao)(char **);
    const char  *grupo;         /* título na ajuda; NULL não aparece nela */
    const char  *descricao;
}   t_comando_integrado;

/* Uma palavra lida da linha, já sem aspas */
typedef struct s_palavra
{
    char        *texto;
    const char  *inicio;        /* onde ela começa na linha original */
    bool        til;            /* começa com ~ fora de aspas */
    char        simbolo;        /* aspas sem fechar ou símbolo encontrado */
}   t_palavra;

/* Um projeto do registro */
typedef struct s_projeto
{
    char    *nome;
    char    *caminho;
}   t_projeto;

typedef struct s_projetos
{
    t_projeto   *itens;
    size_t      total;
}   t_projetos;

typedef enum e_registro
{
    REGISTROU,
    NOME_OCUPADO,               /* outro projeto, com a pasta no lugar */
    NAO_REGISTROU               /* motivo no errno */
}   t_registro;

/* O que o terminal lê do liga.toml: a seção [projeto]. NULL quando falta. */
typedef struct s_config
{
    char    *nome;
    char    *tipo;
}   t_config;

typedef enum e_conta
{
    CONTA_CONECTADA,
    CONTA_DESCONECTADA,
    CONTA_VENCIDA,              /* o GitHub não aceita mais o acesso guardado */
    CONTA_SEM_RESPOSTA,         /* sem internet, por exemplo */
    CONTA_SEM_GH
}   t_conta;

typedef enum e_leitura
{
    LEU_PALAVRA,
    LEU_FIM,
    LEU_SIMBOLO,                /* | > < & fora de aspas */
    LEU_ASPAS_ABERTAS
}   t_leitura;

/* index.c: tabela de comandos e sessão */
extern t_comando_integrado comandos_integrados[];
extern bool em_sessao;          /* false quando chamado direto, como "liga help" */
extern bool interativo;         /* sessão num terminal, com pessoa digitando */
extern int  ultimo_status;
const t_comando_integrado *EncontrarComando(char **args);
int RodarPrograma(char **args);

/* builtin.c: comandos internos */
int index_eco(char **args);
int index_ambiente(char **args);
int index_sair(char **args);
int index_ajuda(char **args);
int index_cd(char **args);
int index_limpar(char **args);
int index_indisponivel(char **args);

/* entrada.c: leitura e divisão da linha */
char        *ler_linha(int fd);
char        *LerLinhaEditavel(const char *prompt);
t_leitura   ProximaPalavra(const char **cursor, t_palavra *palavra);
char        **DividirLinha(const char **cursor);
void        LiberarArgumentos(char **args);

/* completar.c: tecla Tab */
void    PrepararTab(void);

/* historico.c: histórico guardado entre sessões */
void    CarregarHistorico(void);
void    GuardarNoHistorico(const char *linha);

/* guardado.c: arquivos em ~/.liga */
bool        CaminhoGuardado(const char *nome, char *destino, size_t tamanho);
void        CriarPastaGuardada(const char *arquivo);
const char  *MotivoGuardado(void);
bool        EscreverTudo(int fd, const char *texto, size_t tamanho);
int         AbrirGuardado(const char *arquivo, int modo);
char        *LerTudo(int fd, size_t *tamanho);
int         AbrirTravado(const char *arquivo);
bool        SubstituirGuardado(const char *arquivo, const char *texto, size_t tamanho);

/* projetos.c: registro de projetos e liga.toml */
#define ARQUIVO_PROJETO "liga.toml"
bool        LerProjetos(t_projetos *projetos);
void        LiberarProjetos(t_projetos *projetos);
t_projeto   *AcharProjeto(const t_projetos *projetos, const char *nome);
t_registro  RegistrarProjeto(const char *nome, const char *caminho);
bool        PastaSumiu(const char *caminho);
bool        LerConfig(const char *pasta, t_config *config);
void        LiberarConfig(t_config *config);
char        *RaizDoProjeto(void);
int         index_listar(char **args);

/* conta.c: conta do GitHub, sempre pelo gh */
t_conta     ConsultarConta(char **nome);
void        ExplicarFaltaDoGh(void);
int         index_login(char **args);
int         index_logout(char **args);

/* get.c e doctor.c */
int         index_get(char **args);
int         index_doctor(char **args);

/* sugestao.c: comando parecido */
const char *ComandoParecido(const char *digitado);

/* banner.c */
void    imprimir_banner(void);
void    carregamentoAnimado(void);

/* utils.c: wrappers e utilitários */
const char  *cor(FILE *saida, const char *codigo);
void        Erro(const char *formato, ...) __attribute__((format(printf, 1, 2)));
const char  *PastaPessoal(void);
char        *ExpandirTil(const char *caminho);
int         MudarDiretorio(const char *caminho);
bool        ObterDiretorioAtual(char *buf, size_t tamanho);
char        *Formatar(const char *formato, ...) __attribute__((format(printf, 1, 2)));
char        *ParaMostrar(const char *caminho);
const char  *Prefixo(void);
bool        ProgramaExiste(const char *nome);
int         CapturarPrograma(char *const argv[], char **saida);
void        IgnorarSinais(void);
pid_t       CriarProcesso(void);
void        ExecutarComando(const char *arquivo, char *const argv[]);
pid_t       EsperarProcessoEspecifico(pid_t pid, int *status, int opcoes);
void        *AlocarMemoria(size_t tamanho);
void        *Realocar(void *ptr, size_t tamanho);

#endif
