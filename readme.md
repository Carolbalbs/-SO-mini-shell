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
| `clear` | limpa a tela |
| `exit` | sai |

Os comandos marcados com `*` no `help` ainda não estão disponíveis.

| Tecla | O que faz |
|---|---|
| ↑ ↓ | percorre os comandos já digitados, também os de sessões anteriores |
| Tab | completa comandos e caminhos; com várias opções, cada Tab mostra a próxima |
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

Precisa do Python 3.9 ou mais novo, sem pacotes extras. Os testes de teclas usam um pseudoterminal.

## Trocar a palavra reservada

A palavra `liga` está definida só em [`script/palavra.h`](script/palavra.h). Troque ali e rode
`make`: banner, prompt, ajuda, erros e o nome do executável mudam juntos.

## Código

| Arquivo | O que tem |
|---|---|
| `script/palavra.h` | a palavra reservada |
| `script/index.c` | a tabela `comandos_integrados[]`, a sessão e o `main` |
| `script/builtin.c` | os comandos internos |
| `script/entrada.c` | leitura da linha, aspas e símbolos |
| `script/completar.c` | a tecla Tab |
| `script/historico.c` | o histórico guardado entre sessões |
| `script/sugestao.c` | o comando mais parecido |
| `script/banner.c` | banner e animação de saída |
| `script/utils.c` | cores, erros, pastas, sinais e processos |
| `script/linenoise/` | biblioteca de edição de linha, com licença própria ([detalhes](script/linenoise/LEIAME.md)) |

Para criar um comando, escreva a função em `builtin.c` e ponha uma linha em
`comandos_integrados[]`: ajuda, Tab e sugestões leem dessa tabela.
