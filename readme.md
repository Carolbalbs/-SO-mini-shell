# `liga` — o terminal do Pack da Liga

Terminal em C para grupos universitários. Abre uma sessão com comandos próprios e continua
rodando os programas do computador, como `ls` e `git`. Nasceu do mini-shell deste repositório
([documentação do projeto original](https://carolbalbs.github.io/-SO-mini-shell/)).

## Compilar

Precisa de um compilador C e do `make`. No Debian, no Ubuntu e no WSL:

```bash
sudo apt-get install build-essential
```

Na raiz do repositório:

```bash
make
```

Isso cria o executável `liga` na mesma pasta. Nada é instalado no computador.

## Usar

```bash
./liga
```

A sessão abre com um banner e mostra a pasta atual: `liga ~/projetos $`.

| Comando | O que faz |
|---|---|
| `help` | lista os comandos |
| `cd pasta` | entra na pasta; `cd ..` sobe, `cd -` volta para a anterior, `cd` ou `cd ~` vai para a pasta pessoal |
| `cd nome` | entra na pasta com aquele nome ou, se ela não existir ali, no projeto registrado |
| `login` · `logout` | conecta e desconecta a conta do GitHub |
| `get dono/repo` | traz um projeto do GitHub para a pasta atual e o registra |
| `list` | mostra os projetos registrados |
| `doctor` | confere o ambiente e diz como resolver o que falta |
| `clear` | limpa a tela |
| `exit` | sai |

Os comandos marcados com `*` no `help` ainda não estão disponíveis.

| Tecla | O que faz |
|---|---|
| ↑ ↓ | percorre os comandos já digitados, também os de sessões anteriores |
| Tab | completa comandos, caminhos e, no `cd`, projetos; com várias opções, cada Tab mostra a próxima |
| Ctrl+C | cancela o programa em execução ou descarta a linha |
| Ctrl+L | limpa a tela |
| Ctrl+D | sai, com a linha vazia |

**Nomes com espaço** vão entre aspas, simples ou duplas: `cd "Guia de Coleta"`. O Tab põe as
aspas sozinho. A barra invertida também serve: `cd Guia\ de\ Coleta`.

**De fora da sessão**, os mesmos comandos funcionam direto: `./liga help`. O `cd` é a exceção,
porque um programa não consegue mudar a pasta do terminal que o chamou.

| Código de saída | Significado |
|---|---|
| 0 | deu certo |
| 1 ou 2 | o comando falhou, ou foi digitado errado |
| 69 | comando ainda não disponível |
| 126 | sem permissão para executar |
| 127 | comando inexistente |
| 128 + n | o programa parou pelo sinal n (Ctrl+C dá 130) |

Num programa do computador, o código é o do próprio programa.

**Ainda não funcionam:** `|`, `>`, `<` e `&` (o terminal avisa e não executa a linha),
`*.md`, variáveis como `$X`, e scripts.

## Projetos

```bash
get dono/repo
```

O projeto vem para uma pasta nova, dentro da pasta em que você está, e entra no registro. Depois,
`cd repo` leva até ele de qualquer lugar. O endereço copiado do GitHub também serve, e só o nome
(`get repo`) procura na sua conta. O `get` não mexe em pasta que já existe e não registra uma cópia
que falhou.

**Registro:** fica em `~/.liga/projetos`, um projeto por linha: nome, tabulação e caminho completo.
Só a sua conta do computador lê o arquivo. Dois projetos não podem ter o mesmo nome, a não ser que
a pasta do antigo tenha sumido: aí o novo toma o lugar. Se você mudar uma pasta de lugar, corrija a
linha dela num editor de texto. Para tirar um projeto da lista, apague a linha; a pasta continua
onde está.

**`liga.toml`:** é o arquivo que identifica um projeto do pack. O terminal o procura na pasta atual
e nas de cima, e lê esta seção:

```toml
[projeto]
nome = "instascraper"
tipo = "repo"          # ou "site"
```

O `list` mostra o tipo, ou `-` quando ele falta. O nome usado no `cd` é o do repositório.

## Conta do GitHub

O `login` precisa do [`gh`](https://cli.github.com), o programa oficial do GitHub. É ele que abre o
navegador e guarda o acesso. O `liga` não vê, não pede e não guarda senha. A conta só faz falta para
repositório privado e para `get` só com o nome; projeto público vem sem login.

## Conferir o ambiente

O `doctor` olha o `git`, o `gh`, o login, o Node (versão 24), a porta 4321, o `liga.toml`, as
dependências do projeto em que você está e as pastas registradas. Ele não instala nem muda nada.
Cada linha começa com `certo`, `aviso` (dá para trabalhar sem isso) ou `erro`. Com algum `erro`, o
código de saída é 1.

## Histórico

Os comandos digitados na sessão ficam em `~/.liga/historico`, um por linha, até 1000. Só a sua
conta do computador pode ler o arquivo. O que roda de fora da sessão, como `./liga help`, não
entra.

**Comando com senha:** comece a linha com um espaço. Ela não vai para o arquivo, mas a seta para
cima ainda a mostra até a sessão fechar.

**Apagar tudo:** feche as sessões abertas e, no terminal do computador, rode:

```bash
rm ~/.liga/historico
```

Para tirar só uma linha, abra o arquivo num editor de texto e apague a linha.

Se o arquivo não puder ser lido ou gravado, a sessão avisa uma vez e segue normalmente.

## Testar

```bash
make test
```

Precisa do Python 3.9 ou mais novo e do `git`, sem pacotes extras. Os testes não usam a internet nem
a sua conta: o `gh` deles é falso. Os testes de teclas usam um pseudoterminal.

## Trocar a palavra reservada

A palavra `liga` está definida só em [`script/palavra.h`](script/palavra.h). Troque ali e rode
`make`: banner, prompt, ajuda, erros e o nome do executável mudam juntos, e também
a pasta `~/.liga`. O nome do arquivo `liga.toml` não muda, porque os sites também o leem.

## Código

| Arquivo | O que tem |
|---|---|
| `script/palavra.h` | a palavra reservada |
| `script/index.c` | a tabela `comandos_integrados[]`, a sessão e o `main` |
| `script/builtin.c` | os comandos internos |
| `script/entrada.c` | leitura da linha, aspas e símbolos |
| `script/projetos.c` | o registro, o `liga.toml` e o `list` |
| `script/conta.c` | `login` e `logout`, pelo `gh` |
| `script/get.c` | o `get` |
| `script/doctor.c` | o `doctor` |
| `script/guardado.c` | leitura e gravação segura em `~/.liga` |
| `script/completar.c` | a tecla Tab |
| `script/historico.c` | o histórico guardado entre sessões |
| `script/sugestao.c` | o comando mais parecido |
| `script/banner.c` | banner e animação de saída |
| `script/utils.c` | cores, erros, pastas, sinais e processos |
| `script/linenoise/` | biblioteca de edição de linha, com licença própria ([detalhes](script/linenoise/LEIAME.md)) |

Para criar um comando, escreva a função em `builtin.c` (ou num arquivo próprio) e ponha uma linha em
`comandos_integrados[]`: ajuda, Tab e sugestões leem dessa tabela.
