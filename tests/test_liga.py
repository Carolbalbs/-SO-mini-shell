#!/usr/bin/env python3
"""Testes do terminal. Só usam a biblioteca padrão do Python.

Rode com `make test`. Os testes de teclas usam um pseudoterminal: o programa
acha que há uma pessoa digitando.
"""
import fcntl
import os
import pty
import re
import resource
import select
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import termios
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RAIZ = Path(__file__).resolve().parent.parent
PALAVRA = re.search(r'#define PALAVRA "(.*)"', (RAIZ / "script/palavra.h").read_text())[1]
BIN = Path(os.environ.get("LIGA_BIN", RAIZ / PALAVRA)).resolve()

CTRL_C, CTRL_D, CTRL_L, CTRL_Z = "\x03", "\x04", "\x0c", "\x1a"
CIMA, ESQUERDA, TAB = "\x1b[A", "\x1b[D", "\t"
DISPONIVEIS = ["help", "cd", "clear", "exit", "doctor", "login", "logout", "get", "list"]
INDISPONIVEIS = [
    "landing-page", "docs", "area-de-membros", "mcp", "install", "update",
    "new site", "new repo", "new page", "check", "publish", "logs", "stop",
]

# Faz as vezes do gh. A conta conectada fica num arquivo, cada chamada é anotada, e
# nada sai para a internet nem encosta na conta de verdade.
GH_FALSO = r"""#!/bin/sh
dados=$(dirname "$0")
echo "$*" >> "$dados/chamadas"
conta=$(cat "$dados/conta" 2>/dev/null)
case "$conta" in
    vencida) echo "gh: Bad credentials (HTTP 401)" >&2 ;;
    sem-rede) echo "error connecting to api.github.com" >&2 ;;
esac
case "$1 $2" in
    "api --hostname")
        [ "$conta" ] || { echo "To get started with GitHub CLI, please run:  gh auth login" >&2; exit 4; }
        case "$conta" in vencida|sem-rede) exit 1 ;; esac
        case "$4" in
            user) echo "$conta" ;;
            repos/*)
                [ -d "$dados/github/${4#repos/}.git" ] && { echo "${4#repos/}"; exit 0; }
                echo '{"message":"Not Found"}'; echo "gh: Not Found (HTTP 404)" >&2; exit 1 ;;
        esac ;;
    "auth login")
        [ -e "$dados/login-falha" ] && exit 1
        echo "abrindo o navegador"; echo carol-teste > "$dados/conta" ;;
    "auth logout")
        [ -e "$dados/logout-falha" ] && exit 1
        rm "$dados/conta"
        [ -e "$dados/outra" ] && mv "$dados/outra" "$dados/conta"
        exit 0 ;;
    "repo clone")
        [ -e "$dados/clone-falha" ] && { [ -s "$dados/clone-falha" ] && mkdir "$4"; exit 1; }
        exec git clone -q "$dados/github/${3#github.com/}.git" "$4" ;;
    *) exit 9 ;;
esac
"""


def sem_cores(texto):
    return re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", texto)


class Base(unittest.TestCase):
    def setUp(self):
        self.casa = os.path.realpath(tempfile.mkdtemp(prefix="liga-teste-"))
        self.addCleanup(shutil.rmtree, self.casa)
        self.env = {k: v for k, v in os.environ.items() if k not in ("OLDPWD", "NO_COLOR", "XDG_CONFIG_HOME", "GH_HOST")
                    and not re.match(r"(GH|GITHUB)_.*TOKEN|GIT_", k)}
        # o gh falso vem sempre primeiro: nenhum teste chega à conta de verdade
        self.falsos = Path(tempfile.mkdtemp(prefix="liga-falsos-"))
        self.addCleanup(shutil.rmtree, self.falsos)
        self.falso("gh", GH_FALSO)
        # e o git só copia do próprio computador
        self.env.update(HOME=self.casa, TERM="xterm", GIT_ALLOW_PROTOCOL="file",
                        PATH=f"{self.falsos}:{self.env['PATH']}")

    def falso(self, nome, texto):
        arquivo = self.falsos / nome
        arquivo.write_text(texto)
        arquivo.chmod(0o755)

    def so_com(self, *programas):
        """Deixa no PATH só os programas falsos e estes do computador."""
        for nome in programas:
            (self.falsos / nome).symlink_to(shutil.which(nome))
        self.env["PATH"] = str(self.falsos)

    def direto(self, *args, entrada=""):
        """Roda `liga <args>` de fora da sessão."""
        return subprocess.run([BIN, *args], input=entrada, text=True, cwd=self.casa,
                              capture_output=True, env=self.env, timeout=20)

    def linhas(self, *linhas):
        """Abre a sessão com as linhas vindas de um pipe."""
        return self.direto(entrada="\n".join(linhas) + "\n")


class Terminal:
    """Sessão aberta num pseudoterminal."""

    def __init__(self, teste, colunas=100, binario=BIN, preparar=None):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            # antes de abrir: o programa lê o tamanho da janela logo no começo
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", 40, colunas, 0, 0))
            os.chdir(teste.casa)
            if preparar:
                preparar()
            os.execve(binario, [str(binario)], teste.env)
        self.tudo = ""
        self.novo = ""
        self.codigo = None
        teste.addCleanup(self.fechar)

    def ler(self, espera):
        if not select.select([self.fd], [], [], espera)[0]:
            return False
        try:
            dados = os.read(self.fd, 65536)
        except OSError:
            return False
        if not dados:
            return False
        texto = dados.decode(errors="replace")
        self.tudo += texto
        self.novo += texto
        return True

    def ate(self, trecho, limite=8):
        """Lê até aparecer o trecho, ignorando cores no meio dele. Devolve o que
        veio, sem cores, e guarda o que chegou depois para a próxima leitura."""
        escape = r"(?:\x1b\[[0-9;?]*[A-Za-z])*"
        busca = re.compile(escape.join(map(re.escape, trecho)))
        fim = time.time() + limite
        while not (achado := busca.search(self.novo)):
            if time.time() > fim:
                raise AssertionError(f"não apareceu {trecho!r} em {self.novo!r}")
            self.ler(0.1)
        visto, self.novo = self.novo[:achado.end()], self.novo[achado.end():]
        return sem_cores(visto)

    def prompt(self):
        """Espera a sessão ficar pronta para digitar (modo de edição ligado)."""
        self.ate("\x1b[?2004h")
        return self.ate("$ ")

    def teclas(self, texto):
        os.write(self.fd, texto.encode())

    def comando(self, texto):
        """Digita, aperta Enter e devolve a saída até o próximo prompt."""
        self.teclas(texto + "\r")
        self.ate("\x1b[?2004l")
        saida = self.ate("\x1b[?2004h")
        self.ate("$ ")
        return saida.replace("\r\n", "\n").strip("\n")

    def vivo(self):
        if self.codigo is None:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.codigo = os.waitstatus_to_exitcode(status)
        return self.codigo is None

    def esperar_sair(self, limite=8):
        fim = time.time() + limite
        while self.vivo():
            if time.time() > fim:
                raise AssertionError("a sessão não encerrou")
            self.ler(0.05)
        while self.ler(0.05):
            pass
        return self.codigo

    def fechar(self):
        if self.vivo():
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)
        os.close(self.fd)


class Sessao(Base):
    def test_banner_prompt_e_saida(self):
        t = Terminal(self)
        inicio = t.prompt()
        self.assertIn("█", t.tudo)
        self.assertIn("Digite help", sem_cores(t.tudo))
        self.assertIn(f"{PALAVRA} ~ $ ", inicio)
        t.teclas("exit\r")
        self.assertEqual(t.esperar_sair(), 0)
        self.assertIn(f"Saindo do {PALAVRA}", sem_cores(t.tudo))

    def test_ctrl_d_sai(self):
        t = Terminal(self)
        t.prompt()
        t.teclas(CTRL_D)
        self.assertEqual(t.esperar_sair(), 0)

    def test_enter_vazio_nao_derruba(self):
        t = Terminal(self)
        t.prompt()
        self.assertEqual(t.comando(""), "")
        self.assertEqual(t.comando("   "), "")
        self.assertEqual(t.comando("echo viva"), "viva")
        r = self.linhas("", "  \t ", "echo viva")
        self.assertEqual((r.returncode, r.stdout), (0, "viva\n"))

    def test_exit_com_codigo(self):
        self.assertEqual(self.linhas("exit 7", "echo nunca").returncode, 7)
        self.assertEqual(self.linhas("exit").returncode, 0)
        r = self.linhas("exit abc", "echo segue")
        self.assertIn("0 a 255", r.stderr)
        self.assertEqual(r.stdout, "segue\n")

    def test_prefixo_dentro_da_sessao(self):
        r = self.linhas(f"{PALAVRA} echo oi", PALAVRA)
        self.assertIn("oi\n", r.stdout)
        self.assertIn("já está na sessão", r.stdout)

    def test_programa_le_o_resto_da_entrada(self):
        self.assertEqual(self.linhas("head -c 3", "abc").stdout, "abc")


class PalavraReservada(Base):
    def test_trocar_num_lugar_muda_tudo(self):
        copia = Path(self.casa) / "fonte"
        copia.mkdir()
        shutil.copytree(RAIZ / "script", copia / "script")
        shutil.copy(RAIZ / "Makefile", copia)
        cabecalho = copia / "script/palavra.h"
        cabecalho.write_text(cabecalho.read_text().replace(f'"{PALAVRA}"', '"robochicas"'))
        ambiente = {k: v for k, v in self.env.items() if not k.startswith("MAKE")}
        subprocess.run(["make", "-C", copia], check=True, capture_output=True, env=ambiente)
        novo = copia / "robochicas"

        t = Terminal(self, binario=novo)
        self.assertIn("robochicas ~ $ ", t.prompt())
        largura = max(len(l.rstrip()) for l in sem_cores(t.tudo).splitlines() if "█" in l)
        self.assertGreater(largura, 9 * 6, "o banner deveria desenhar as dez letras")
        self.assertIn("robochicas <comando>", t.comando("help"))
        self.assertIn("robochicas: o comando", t.comando("naoexiste-mesmo"))

        saidas = sem_cores(t.tudo)
        r = subprocess.run([novo, "naoexiste-mesmo"], capture_output=True, text=True, env=self.env)
        saidas += r.stderr + subprocess.run([novo, "help"], capture_output=True, text=True,
                                            env=self.env).stdout
        self.assertNotRegex(saidas, rf"\b{PALAVRA}\b(?! o servidor)")

    def test_definida_uma_vez_so(self):
        for arquivo in (RAIZ / "script").glob("*.[ch]"):
            codigo = re.sub(r"/\*.*?\*/|//[^\n]*", "", arquivo.read_text(), flags=re.S)
            textos = re.findall(r'"((?:[^"\\\n]|\\.)*)"', codigo)
            achados = [x for x in textos if re.search(rf"\b{PALAVRA}\b(?! o servidor|\.toml)", x)]
            esperado = [PALAVRA] if arquivo.name == "palavra.h" else []
            self.assertEqual(achados, esperado, arquivo.name)


class Pastas(Base):
    def setUp(self):
        super().setUp()
        os.makedirs(f"{self.casa}/Guia de Coleta/dentro")
        Path(self.casa, "arquivo.txt").touch()

    def test_destinos(self):
        r = self.linhas('cd "Guia de Coleta/dentro"', "pwd", "cd ..", "pwd", "cd", "pwd",
                        "cd /", "cd ~", "pwd", 'cd ~/"Guia de Coleta"', "pwd")
        g = f"{self.casa}/Guia de Coleta"
        self.assertEqual(r.stdout.splitlines(), [f"{g}/dentro", g, self.casa, self.casa, g])
        self.assertEqual(r.stderr, "")

    def test_voltar(self):
        r = self.linhas("cd -", "cd /", "cd -", "cd -")
        self.assertIn("ainda não há pasta anterior", r.stderr)
        self.assertEqual(r.stdout.splitlines(), [self.casa, "/"])

    def test_erros(self):
        for linha, mensagem, codigo in [
            ("cd nada", "“nada” não existe", 1),
            ("cd arquivo.txt", "não é uma pasta", 1),
            ("cd Guia de Coleta", "use aspas", 2),
        ]:
            r = self.linhas(linha)
            self.assertIn(mensagem, r.stderr)
            self.assertEqual(r.returncode, codigo)

    def test_direto_avisa(self):
        r = self.direto("cd", "/")
        self.assertEqual(r.returncode, 1)
        self.assertIn("dentro da sessão", r.stderr)

    def test_prompt_mostra_a_pasta(self):
        t = Terminal(self)
        t.prompt()
        t.teclas('cd "Guia de Coleta"\r')
        t.ate(f"{PALAVRA} ~/Guia de Coleta $ ")

    def test_pasta_apagada_nao_derruba(self):
        t = Terminal(self)
        t.prompt()
        t.teclas(f'mkdir x\rcd x\rrmdir "{self.casa}/x"\r')
        t.ate("não existe mais")
        t.teclas("cd ~\r")
        t.ate(f"{PALAVRA} ~ $ ")


class Aspas(Base):
    def args(self, linha):
        r = self.linhas(rf"printf '[%s]\n' {linha}")
        self.assertEqual(r.stderr, "")
        return r.stdout.splitlines()

    def test_um_argumento_so(self):
        self.assertEqual(self.args('"Guia de Coleta"'), ["[Guia de Coleta]"])
        self.assertEqual(self.args("'Guia de  Coleta' fim"), ["[Guia de  Coleta]", "[fim]"])

    def test_combinacoes(self):
        self.assertEqual(self.args("""a"b c"'d e'f"""), ["[ab cd ef]"])
        self.assertEqual(self.args("""\"\" ''"""), ["[]", "[]"])
        self.assertEqual(self.args('''"d'água" 'diz "oi"' "diz \\"oi\\""'''),
                         ["[d'água]", '[diz "oi"]', '[diz "oi"]'])
        self.assertEqual(self.args(r"Guia\ de\ Coleta '\n'"), ["[Guia de Coleta]", r"[\n]"])

    def test_til(self):
        self.assertEqual(self.args("~ ~/a '~' a~"),
                         [f"[{self.casa}]", f"[{self.casa}/a]", "[~]", "[a~]"])

    def test_sem_fechar(self):
        for linha in ('echo "abc', "echo 'abc", 'echo "a\'b'):
            r = self.linhas(linha)
            self.assertIn("faltou fechar as aspas", r.stderr)
            self.assertEqual((r.stdout, r.returncode), ("", 2))


class Simbolos(Base):
    def test_avisa_e_nao_executa(self):
        for simbolo, linha in [("|", "echo a | cat"), (">", "echo a > saida"),
                               ("<", "cat < saida"), ("&", "echo a &"), ("|", "echo a|cat"),
                               (">", "echo a>>saida"), ("&", "echo a && echo b")]:
            r = self.linhas(linha)
            self.assertIn(f"“{simbolo}” ainda não funciona", r.stderr, linha)
            self.assertEqual((r.stdout, r.returncode), ("", 2), linha)
        self.assertEqual(os.listdir(self.casa), [])

    def test_entre_aspas_e_texto(self):
        r = self.linhas("""echo "a | b" '> < &' \\|""")
        self.assertEqual((r.stdout, r.stderr), ("a | b > < & |\n", ""))

    def test_direto_nao_reinterpreta(self):
        self.assertEqual(self.direto("echo", "a | b").stdout, "a | b\n")


class Comandos(Base):
    def test_ajuda_lista_e_marca(self):
        for r in (self.direto("help"), self.direto("--help"), self.linhas("help")):
            self.assertEqual((r.returncode, r.stderr), (0, ""))
            for nome in DISPONIVEIS:
                self.assertRegex(r.stdout, rf"(?m)^  {nome} +[^* ]")
            for nome in INDISPONIVEIS:
                self.assertRegex(r.stdout, rf"(?m)^  {nome} +\* ")
            self.assertIn("* ainda não disponível", r.stdout)

    def test_indisponiveis(self):
        for nome in INDISPONIVEIS:
            r = self.direto(*nome.split(), "extra")
            self.assertEqual((r.returncode, r.stdout), (69, ""), nome)
            self.assertIn(f"“{nome}” ainda não está disponível", r.stderr)
        r = self.linhas("docs", "echo segue")
        self.assertIn("ainda não está disponível", r.stderr)
        self.assertEqual(r.stdout, "segue\n")

    def test_new_incompleto(self):
        for args in (["new"], ["new", "pagina"]):
            r = self.direto(*args)
            self.assertEqual(r.returncode, 2)
            for opcao in ("new site", "new repo", "new page"):
                self.assertIn(opcao, r.stderr)

    def test_codigos_de_saida_direto(self):
        self.assertEqual(self.direto("sh", "-c", "exit 5").returncode, 5)
        self.assertEqual(self.direto("naoexiste-mesmo").returncode, 127)
        self.assertEqual(self.direto("clear").returncode, 0)
        self.assertEqual(self.direto("exit").returncode, 0)
        self.assertEqual(self.direto("exit", "4").returncode, 4)

    def test_sugestao(self):
        for errado, certo in [("hlep", "help"), ("dcos", "docs"), ("landing", "landing-page"),
                              ("claer", "clear"), ("pubilsh", "publish")]:
            r = self.direto(errado)
            self.assertEqual(r.returncode, 127)
            self.assertIn(f"Você quis dizer “{certo}”?", r.stderr)
        self.assertIn(f"“{PALAVRA} help”", self.direto("naoexiste-mesmo").stderr)
        r = self.linhas("naoexiste-mesmo", "echo segue")
        self.assertIn("“help”", r.stderr)
        self.assertEqual(r.stdout, "segue\n")

    def test_programas_do_sistema(self):
        Path(self.casa, "nota.txt").touch()
        self.assertEqual(self.linhas("ls").stdout, "nota.txt\n")
        self.assertIn("git version", self.linhas("git --version").stdout)

    def test_pasta_e_arquivo_sem_permissao(self):
        os.mkdir(f"{self.casa}/pasta")
        Path(self.casa, "dado").touch()
        r = self.linhas("./pasta", "./dado")
        self.assertIn("é uma pasta", r.stderr)
        self.assertIn("sem permissão para executar", r.stderr)
        self.assertEqual(r.returncode, 126)

    def test_sem_cores_fora_do_terminal(self):
        self.assertNotIn("\x1b", self.direto("help").stdout + self.direto("hlep").stderr)


class Teclas(Base):
    def test_ctrl_c_cancela_so_o_programa(self):
        t = Terminal(self)
        t.prompt()
        # não usa `sh -c 'echo ...; sleep 30'`: o dash às vezes perde um Ctrl+C que
        # chega enquanto ele cria o processo do sleep, com ou sem este terminal
        t.teclas("python3 -c 'import signal, time; signal.signal(2, signal.SIG_DFL); "
                 "print(\"rodando\", flush=True); time.sleep(30)'\r")
        t.ate("rodando\r\n")
        inicio = time.time()
        t.teclas(CTRL_C)
        t.prompt()
        self.assertLess(time.time() - inicio, 5)
        self.assertEqual(t.comando("echo viva"), "viva")

    def test_ctrl_c_descarta_a_linha(self):
        t = Terminal(self)
        t.prompt()
        t.comando("echo antes")
        t.teclas("touch criado" + CTRL_C)
        t.prompt()
        self.assertEqual(t.comando("echo viva"), "viva")
        self.assertFalse(os.path.exists(f"{self.casa}/criado"))
        # a linha descartada também não entra no histórico
        t.teclas("rascunho" + CIMA + CTRL_C)
        t.prompt()
        self.assertEqual(t.comando(CIMA), "viva")

    def test_ctrl_c_vira_codigo_130(self):
        t = Terminal(self)
        t.prompt()
        t.teclas("sleep 30\r")
        t.ate("\x1b[?2004l")
        time.sleep(0.3)
        t.teclas(CTRL_C)
        t.prompt()
        t.teclas(CTRL_D)
        self.assertEqual(t.esperar_sair(), 130)

    def test_ctrl_z_nao_prende_a_sessao(self):
        t = Terminal(self)
        t.prompt()
        t.teclas("sh -c 'echo rodando; sleep 1; echo terminou'\r")
        t.ate("rodando\r\n")
        t.teclas(CTRL_Z)
        t.ate("terminou")
        t.prompt()
        self.assertEqual(t.comando("sh -c 'kill -STOP $$; echo retomou'"), "retomou")

    def test_ctrl_l_limpa_e_mantem_a_linha(self):
        t = Terminal(self)
        t.prompt()
        t.teclas("echo oi" + CTRL_L)
        t.ate("\x1b[H\x1b[2J")
        t.ate("echo oi")
        self.assertEqual(t.comando(""), "oi")

    def test_clear_limpa(self):
        t = Terminal(self)
        t.prompt()
        t.teclas("clear\r")
        t.ate("\x1b[H\x1b[2J")

    def test_seta_para_cima(self):
        t = Terminal(self)
        t.prompt()
        t.comando("echo um")
        t.comando("echo dois")
        self.assertEqual(t.comando(CIMA), "dois")
        self.assertEqual(t.comando(CIMA + CIMA), "um")

    def test_tab_comandos(self):
        t = Terminal(self)
        t.prompt()
        self.assertIn("mostra esta lista", t.comando("he" + TAB))
        self.assertIn("“landing-page” ainda não", t.comando("lan" + TAB))
        self.assertIn("“new page” ainda não", t.comando("ne" + TAB + "p" + TAB))
        # várias opções: cada Tab mostra a próxima (login, logout, logs)
        self.assertIn("Nenhuma conta", t.comando("lo" + TAB + TAB))

    def test_tab_caminhos(self):
        os.makedirs(f"{self.casa}/Guia de Coleta/sub")
        Path(self.casa, "Guia de Coleta/ação.md").write_text("conteúdo\n")
        Path(self.casa, "Guia.txt").touch()
        t = Terminal(self)
        t.prompt()
        # com cd só entram pastas; o nome com espaço ganha aspas sozinho
        t.teclas("cd Gu" + TAB + "\r")
        t.ate(f"{PALAVRA} ~/Guia de Coleta $ ")
        self.assertEqual(t.comando("cat aç" + TAB), "conteúdo")
        t.comando("cd")
        # Tab de novo entra na pasta, também com as aspas já abertas
        self.assertEqual(t.comando('cat "Guia d' + TAB + "a" + TAB), "conteúdo")
        self.assertEqual(t.comando("cat ~/Guia\\ " + TAB + "a" + TAB), "conteúdo")

    def test_tab_nomes_dificeis(self):
        for nome in ["a'b c", 'a"b c', "a\\b", "a$b", "a|b", "~", """a'b"c"""]:
            with self.subTest(nome=nome):
                pasta = tempfile.mkdtemp(dir=self.casa)
                Path(pasta, nome).write_text("certo\n")
                t = Terminal(self)
                t.prompt()
                self.assertEqual(t.comando(f"cat {pasta}/" + TAB), "certo")

    def test_seta_depois_do_tab(self):
        t = Terminal(self)
        t.prompt()
        t.comando("echo antes")
        self.assertEqual(t.comando("lo" + TAB + CIMA), "antes")
        self.assertIn("mostra esta lista", t.comando("he" + TAB + ESQUERDA))

    def test_colar_varias_linhas(self):
        t = Terminal(self)
        t.prompt()
        self.assertEqual(t.comando("\x1b[200~echo um\necho dois\x1b[201~"), "um\ndois")

    def test_acentos_e_janela_estreita(self):
        t = Terminal(self, colunas=20)
        t.prompt()
        texto = "ação é coração " * 5
        self.assertEqual(t.comando(f'echo "{texto}"'), texto)

    def test_terminal_volta_ao_normal(self):
        t = Terminal(self)
        t.prompt()
        t.comando("sh -c 'stty -echo -icanon; kill -9 $$'")
        self.assertRegex(t.comando("stty -a"), r"[^-]icanon")

    def test_digitar_enquanto_o_programa_roda(self):
        t = Terminal(self)
        t.prompt()
        t.teclas("sleep 1\r")
        t.ate("\x1b[?2004l")
        time.sleep(0.3)
        t.teclas("echo adiantado\r")
        t.ate("\nadiantado\r\n")


class Historico(Base):
    def setUp(self):
        super().setUp()
        self.pasta = Path(self.casa, f".{PALAVRA}")
        self.arquivo = self.pasta / "historico"

    def abrir(self, **opcoes):
        t = Terminal(self, **opcoes)
        t.prompt()
        return t

    def guardar(self, texto):
        self.pasta.mkdir(exist_ok=True)
        self.arquivo.write_text(texto)

    def guardadas(self):
        return self.arquivo.read_text().splitlines()

    def test_continua_depois_de_fechar(self):
        t = self.abrir()
        t.comando("echo um")
        t.comando("echo dois")
        t.teclas(CTRL_D)
        t.esperar_sair()
        t = self.abrir()
        self.assertEqual(t.comando(CIMA + CIMA), "um")

    def test_grava_a_cada_comando(self):
        t = self.abrir()
        t.comando("echo um")
        self.assertEqual(self.guardadas(), ["echo um"])
        # gravado antes de o programa terminar; terminal fechado à força
        t.teclas("sh -c 'echo rodando; sleep 5'\r")
        t.ate("\nrodando\r\n")
        os.kill(t.pid, signal.SIGKILL)
        t.esperar_sair()
        self.assertEqual(self.guardadas(), ["echo um", "sh -c 'echo rodando; sleep 5'"])

    def test_permissoes_com_qualquer_umask(self):
        for mascara in (0o000, 0o022, 0o777):
            with self.subTest(umask=oct(mascara)):
                shutil.rmtree(self.pasta, ignore_errors=True)
                t = self.abrir(preparar=lambda: os.umask(mascara))
                t.comando("echo um")
                self.assertEqual(self.pasta.stat().st_mode & 0o777, 0o700)
                self.assertEqual(self.arquivo.stat().st_mode & 0o777, 0o600)
                self.assertEqual(self.guardadas(), ["echo um"])

    def test_permissao_ao_cortar(self):
        self.guardar("".join(f"echo {i}\n" for i in range(1000)))
        self.arquivo.chmod(0o644)
        self.abrir(preparar=lambda: os.umask(0)).comando("echo novo")
        self.assertEqual(self.arquivo.stat().st_mode & 0o777, 0o600)

    def test_limite_de_1000(self):
        self.guardar("".join(f"echo {i}\n" for i in range(999)))
        t = self.abrir()
        t.comando("echo a")
        self.assertEqual((len(self.guardadas()), self.guardadas()[0]), (1000, "echo 0"))
        t.comando("echo b")
        linhas = self.guardadas()
        self.assertEqual((len(linhas), linhas[0], linhas[-2:]),
                         (1000, "echo 1", ["echo a", "echo b"]))
        self.assertEqual(os.listdir(self.pasta), ["historico"])

    def test_espaco_no_comeco_nao_vai_para_o_arquivo(self):
        t = self.abrir()
        t.comando("echo um")
        self.assertEqual(t.comando(" echo segredo"), "segredo")
        self.assertEqual(self.guardadas(), ["echo um"])

    def test_duas_sessoes_somam(self):
        a, b = self.abrir(), self.abrir()
        a.comando("echo a1")
        b.comando("echo b1")
        a.comando("echo a2")
        for t in (a, b):
            t.teclas(CTRL_D)
            t.esperar_sair()
        self.assertEqual(self.guardadas(), ["echo a1", "echo b1", "echo a2"])

    def test_varias_sessoes_ao_mesmo_tempo_no_limite(self):
        # todas cortam o arquivo a cada comando: o pior caso para perder linha
        self.guardar("".join(f"echo {i}\n" for i in range(1000)))
        sessoes = [self.abrir() for _ in range(4)]
        for i in range(15):
            for n, t in enumerate(sessoes):
                t.teclas(f"echo s{n}-{i}\r")
        for n, t in enumerate(sessoes):
            # com \n antes: é a saída do comando, não o eco do que foi digitado
            t.ate(f"\ns{n}-14\r\n")
        linhas = self.guardadas()
        self.assertEqual(len(linhas), 1000)
        for n in range(4):
            self.assertEqual([l for l in linhas if l.startswith(f"echo s{n}-")],
                             [f"echo s{n}-{i}" for i in range(15)])

    def conferir_um_aviso(self, t):
        self.assertEqual(sem_cores(t.comando("echo viva")).splitlines()[-1], "viva")
        self.assertEqual(t.comando("echo segue"), "segue")
        self.assertEqual(t.comando(CIMA), "segue")
        self.assertEqual(sem_cores(t.tudo).count("não será guardado"), 1)

    def test_sem_home(self):
        del self.env["HOME"]
        self.conferir_um_aviso(self.abrir())
        self.assertEqual(os.listdir(self.casa), [])

    @unittest.skipIf(os.geteuid() == 0, "root ignora permissões")
    def test_sem_permissao(self):
        self.guardar("echo antigo\n")
        with self.subTest("arquivo que não dá para ler"):
            self.arquivo.chmod(0)
            self.conferir_um_aviso(self.abrir())
        self.arquivo.unlink()
        self.pasta.rmdir()
        with self.subTest("pasta pessoal sem escrita"):
            os.chmod(self.casa, 0o500)
            self.addCleanup(os.chmod, self.casa, 0o700)
            self.conferir_um_aviso(self.abrir())

    def test_caminho_ocupado(self):
        self.pasta.touch()
        self.conferir_um_aviso(self.abrir())
        self.pasta.unlink()
        self.pasta.mkdir()
        os.mkfifo(self.arquivo)
        self.conferir_um_aviso(self.abrir())

    def test_disco_cheio_nao_estraga_o_que_havia(self):
        # limite de tamanho de arquivo: a gravação falha no meio, como sem espaço
        def limitar(n):
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (n, n))
        for texto in ("echo antigo\n", "".join(f"echo {i}\n" for i in range(1000))):
            self.guardar(texto)
            self.conferir_um_aviso(self.abrir(preparar=lambda: limitar(len(texto) + 3)
                                              if len(texto) < 99 else limitar(50)))
            self.assertEqual(self.arquivo.read_text(), texto)
            self.assertEqual(os.listdir(self.pasta), ["historico"])

    def test_so_a_sessao_interativa_guarda(self):
        self.direto("help")
        self.linhas("echo um", "help")
        self.assertFalse(self.pasta.exists())

    def test_colagem_e_fim_sem_quebra(self):
        self.guardar("echo antigo")
        self.abrir().comando("\x1b[200~echo um\necho dois\x1b[201~")
        self.assertEqual(self.arquivo.read_bytes(), b"echo antigo\necho um\recho dois\n")
        self.assertEqual(self.abrir().comando(CIMA), "um\ndois")


class ComProjetos(Base):
    def setUp(self):
        super().setUp()
        self.registro = Path(self.casa, f".{PALAVRA}/projetos")

    def registrar(self, *pares, criar=True):
        self.registro.parent.mkdir(exist_ok=True)
        with self.registro.open("a") as f:
            for nome, caminho in pares:
                f.write(f"{nome}\t{caminho}\n")
                if criar:
                    os.makedirs(caminho, exist_ok=True)

    def conectar(self, conta="carol-teste"):
        (self.falsos / "conta").write_text(conta + "\n")

    def chamadas(self):
        arquivo = self.falsos / "chamadas"
        return arquivo.read_text().splitlines() if arquivo.exists() else []

    def repositorio(self, nome, **arquivos):
        """Cria um repositório no GitHub falso."""
        fonte = Path(tempfile.mkdtemp(dir=self.falsos))
        for arquivo, texto in {"LEIAME.md": "oi\n", **arquivos}.items():
            (fonte / arquivo).write_text(texto)
        def git(*args):
            subprocess.run(["git", *args], cwd=fonte, check=True, capture_output=True,
                           env=self.env)
        git("init", "-q")
        git("add", ".")
        git("-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "um")
        git("clone", "-q", "--bare", ".", str(self.falsos / f"github/{nome}.git"))

    def github_no_git(self):
        """O git de verdade passa a achar o GitHub falso no lugar do site."""
        Path(self.casa, ".gitconfig").write_text(
            f'[url "{self.falsos}/github/"]\n\tinsteadOf = https://github.com/\n')


class Conta(ComProjetos):
    def test_login_confirma_a_conta(self):
        for rodar in (lambda: self.direto("login"), lambda: self.linhas("login")):
            r = rodar()
            self.assertEqual((r.returncode, r.stderr), (0, ""))
            self.assertIn("Conta conectada: carol-teste", r.stdout)
            (self.falsos / "conta").unlink()

    def test_login_ja_conectado(self):
        self.conectar()
        r = self.direto("login")
        self.assertEqual(r.returncode, 0)
        self.assertIn("já está na conta carol-teste", r.stdout)
        self.assertFalse([c for c in self.chamadas() if c.startswith("auth")])

    def test_login_com_acesso_vencido(self):
        self.conectar("vencida")
        self.assertIn("Conta conectada: carol-teste", self.direto("login").stdout)

    def test_login_que_falha(self):
        (self.falsos / "login-falha").touch()
        r = self.direto("login")
        self.assertEqual((r.returncode, r.stdout), (1, ""))
        self.assertIn(f"{PALAVRA} login", r.stderr)
        self.env["GH_TOKEN"] = "valor-de-teste"
        r = self.direto("login")
        self.assertIn("GH_TOKEN", r.stderr)
        self.assertNotIn("valor-de-teste", r.stdout + r.stderr)

    def test_sem_internet(self):
        self.conectar("sem-rede")
        r = self.direto("login")
        self.assertEqual(r.returncode, 1)
        self.assertIn("Confira a internet", r.stderr)
        # sair não depende da internet
        self.assertEqual(self.direto("logout").returncode, 0)
        self.assertFalse((self.falsos / "conta").exists())

    def test_logout(self):
        self.assertIn("Nenhuma conta", self.direto("logout").stdout)
        self.conectar()
        r = self.linhas("logout")
        self.assertEqual((r.returncode, r.stderr), (0, ""))
        self.assertIn("carol-teste saiu", r.stdout)
        self.assertIn("auth logout --hostname github.com --user carol-teste", self.chamadas())

    def test_logout_com_duas_contas(self):
        self.conectar()
        (self.falsos / "outra").write_text("conta-dois\n")
        self.assertIn("outra conta sua: conta-dois", self.direto("logout").stdout)

    def test_logout_que_falha(self):
        self.conectar()
        (self.falsos / "logout-falha").touch()
        r = self.direto("logout")
        self.assertEqual((r.returncode, r.stdout), (1, ""))
        self.assertIn("não concluiu", r.stderr)

    def test_sem_gh(self):
        (self.falsos / "gh").unlink()
        self.so_com()
        for comando in ("login", "logout"):
            r = self.direto(comando)
            self.assertEqual((r.returncode, r.stdout), (1, ""))
            self.assertIn("https://cli.github.com", r.stderr)
        r = self.linhas("login", "echo segue")
        self.assertEqual(r.stdout, "segue\n")

    def test_argumento_a_mais(self):
        for comando in ("login", "logout", "list", "doctor"):
            self.assertEqual(self.direto(comando, "x").returncode, 2, comando)
        self.assertEqual(self.chamadas(), [])

    def test_consulta_nao_engole_a_entrada(self):
        self.falso("gh", "#!/bin/sh\ncat >/dev/null\nexit 4\n")
        self.assertIn("segue\n", self.linhas("logout", "echo segue").stdout)


class Get(ComProjetos):
    def registrados(self):
        return self.registro.read_text().splitlines() if self.registro.exists() else []

    def test_traz_e_registra(self):
        self.conectar()
        self.repositorio("carol-teste/instascraper")
        r = self.linhas("get instascraper", "list", "cd /", "cd instascraper", "pwd")
        pasta = f"{self.casa}/instascraper"
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("Para entrar: cd instascraper", r.stdout)
        self.assertIn("não tem liga.toml", r.stdout)
        self.assertRegex(r.stdout, r"(?m)^instascraper  -     ~/instascraper$")
        self.assertEqual(r.stdout.splitlines()[-1], pasta)
        self.assertTrue(Path(pasta, "LEIAME.md").exists())
        self.assertEqual(self.registrados(), [f"instascraper\t{pasta}"])
        self.assertEqual(self.registro.stat().st_mode & 0o777, 0o600)
        self.assertEqual(self.registro.parent.stat().st_mode & 0o777, 0o700)

    def test_formas_de_escrever(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        for texto in ("liga-x/coletor", "https://github.com/liga-x/coletor",
                      "https://github.com/liga-x/coletor.git", "github.com/liga-x/coletor/",
                      "git@github.com:liga-x/coletor.git"):
            r = self.direto("get", texto)
            self.assertEqual(r.returncode, 0, r.stderr)
            shutil.rmtree(f"{self.casa}/coletor")
        # a pasta sumiu a cada vez: o registro foi trocado, e não repetido
        self.assertEqual(len(self.registrados()), 1)

    def test_texto_que_nao_e_repositorio(self):
        for texto in ("", "..", "-x", "a/b/c", "a/..", "-a/b", "https://exemplo.org/a/b",
                      "github.com/so-dono", "a b", "a;b", ".git", "ação"):
            r = self.direto("get", texto)
            self.assertEqual((r.returncode, r.stdout), (2, ""), texto)
        self.assertEqual(self.direto("get").returncode, 2)
        self.assertEqual(self.direto("get", "a", "b").returncode, 2)
        self.assertEqual(self.chamadas(), [])

    def test_publico_sem_login_e_sem_gh(self):
        self.repositorio("liga-x/coletor", **{"liga.toml": '[projeto]\ntipo = "repo"\n'})
        self.github_no_git()
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("liga.toml", r.stdout)
        self.assertRegex(self.direto("list").stdout, r"^coletor  repo  ~/coletor\n$")
        shutil.rmtree(f"{self.casa}/coletor")
        (self.falsos / "gh").unlink()
        self.so_com("git")
        self.assertEqual(self.direto("get", "liga-x/coletor").returncode, 0)

    def test_privado_sem_login(self):
        self.falso("git", "#!/bin/sh\n[ \"$GIT_TERMINAL_PROMPT\" = 0 ] || exit 3\n"
                   "echo \"fatal: could not read Username for 'https://github.com': "
                   "terminal prompts disabled\" >&2\nexit 128\n")
        r = self.linhas("get liga-x/segredo", "echo segue")
        self.assertIn("não existe ou é privado", r.stderr)
        self.assertRegex(r.stderr, r"conecte sua conta antes: login")
        self.assertEqual(r.stdout, "segue\n")
        self.assertIn(f"{PALAVRA} login", self.direto("get", "liga-x/segredo").stderr)
        self.assertEqual(self.registrados(), [])

    def test_so_o_nome_sem_login(self):
        r = self.direto("get", "coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn(f"{PALAVRA} login", r.stderr)
        self.assertIn("dono/coletor", r.stderr)

    def test_nao_existe_ou_sem_acesso(self):
        self.conectar()
        r = self.direto("get", "liga-x/nada")
        self.assertEqual(r.returncode, 1)
        self.assertIn("a conta carol-teste não tem acesso", r.stderr)
        self.assertEqual((self.registrados(), os.listdir(self.casa)), ([], []))

    def test_sem_internet(self):
        self.falso("git", "#!/bin/sh\necho 'fatal: Could not resolve host: github.com' >&2\n"
                   "exit 128\n")
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("não foi possível falar com o GitHub", r.stderr)
        self.assertIn("Could not resolve host", r.stderr)
        # com o gh sem resposta, mandar fazer login seria engano: a conta pode existir
        self.conectar("sem-rede")
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("conferir sua conta", r.stderr)
        self.assertNotIn("login", r.stderr)

    def test_sem_git(self):
        self.so_com()
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("falta o git", r.stderr)

    def test_copia_que_falha(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        falha = self.falsos / "clone-falha"
        falha.touch()
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual((r.returncode, r.stdout), (1, ""))
        self.assertIn("não foi registrado", r.stderr)
        self.assertNotIn("sobrou", r.stderr)
        falha.write_text("deixa a pasta")
        self.assertIn("sobrou uma cópia incompleta", self.direto("get", "liga-x/coletor").stderr)
        self.assertEqual(self.registrados(), [])

    def test_ctrl_c_no_meio_da_copia(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        self.falso("gh", GH_FALSO.replace("exec git clone -q", "echo copiando; exec sleep 30; :"))
        t = Terminal(self)
        t.prompt()
        t.teclas("get liga-x/coletor\r")
        t.ate("copiando\r\n")
        t.teclas(CTRL_C)
        t.ate("não foi registrado")
        t.prompt()
        self.assertIn("Nenhum projeto", t.comando("list"))
        self.assertEqual(self.registrados(), [])

    def test_nao_sobrescreve(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        alvo = Path(self.casa, "coletor")
        for criar in (alvo.mkdir, alvo.touch, lambda: alvo.symlink_to("nada")):
            criar()
            r = self.direto("get", "liga-x/coletor")
            self.assertEqual(r.returncode, 1)
            self.assertIn("já existe", r.stderr)
            alvo.rmdir() if alvo.is_dir() else alvo.unlink()
        self.assertEqual((self.registrados(), self.chamadas()), ([], []))

    def test_nome_repetido(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        antiga = f"{self.casa}/outra/coletor"
        self.registrar(("coletor", antiga))
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("“coletor”, em “~/outra/coletor”", r.stderr)
        self.assertFalse(os.path.exists(f"{self.casa}/coletor"))
        # a pasta antiga sumiu: o nome fica livre
        os.rmdir(antiga)
        self.assertEqual(self.direto("get", "liga-x/coletor").returncode, 0)
        self.assertEqual(self.registrados(), [f"coletor\t{self.casa}/coletor"])

    def test_pasta_com_espaco_e_acento(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        os.mkdir(f"{self.casa}/Área de coleta")
        r = self.linhas('cd "Área de coleta"', "get liga-x/coletor", "cd", "cd coletor", "pwd")
        self.assertEqual((r.returncode, r.stderr), (0, ""))
        self.assertEqual(r.stdout.splitlines()[-1], f"{self.casa}/Área de coleta/coletor")

    def test_mantem_o_resto_do_registro(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        self.registro.parent.mkdir()
        self.registro.write_text(f"# anotação\nvelho\t{self.casa}/sumiu")
        self.direto("get", "liga-x/coletor")
        self.assertEqual(self.registrados(), ["# anotação", f"velho\t{self.casa}/sumiu",
                                              f"coletor\t{self.casa}/coletor"])
        self.assertEqual(os.listdir(self.registro.parent), ["projetos"])

    def test_registro_que_nao_da_para_usar(self):
        self.conectar()
        self.repositorio("liga-x/coletor")
        self.registro.parent.mkdir()
        os.mkfifo(self.registro)
        r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("Nada foi copiado", r.stderr)
        self.assertFalse(os.path.exists(f"{self.casa}/coletor"))
        self.registro.unlink()
        # travado por outro programa durante a gravação
        self.registro.touch()
        with self.registro.open() as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            r = self.direto("get", "liga-x/coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("não foi possível registrar", r.stderr)
        self.assertEqual(self.registrados(), [])

    def test_varios_ao_mesmo_tempo(self):
        self.conectar()
        nomes_ = [f"r{i}" for i in range(6)]
        for nome in nomes_:
            self.repositorio(f"liga-x/{nome}")
        abertos = [subprocess.Popen([BIN, "get", f"liga-x/{n}"], cwd=self.casa, env=self.env,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                   for n in nomes_]
        self.assertEqual([p.wait(20) for p in abertos], [0] * 6)
        self.assertEqual(sorted(l.split("\t")[0] for l in self.registrados()), nomes_)


class List(ComProjetos):
    def test_vazio(self):
        for r in (self.direto("list"), self.linhas("list")):
            self.assertEqual((r.returncode, r.stderr), (0, ""))
            self.assertIn("Nenhum projeto registrado", r.stdout)
        self.assertFalse(self.registro.exists())

    def test_mostra_tipo_caminho_e_o_que_sumiu(self):
        site, acento = f"{self.casa}/Área do site", f"{self.casa}/b"
        self.registrar(("site", site), ("ação", acento), ("fora", "/nao-existe/x"), criar=False)
        os.makedirs(site)
        os.makedirs(acento)
        Path(site, "liga.toml").write_text(
            "\ufeff[grupo]\r\ntipo = 'repo'\r\n[ projeto ] # aqui\r\n"
            "nome = \"x\"\r\ntipo = 'site' # sim\r\n")
        Path(acento, "liga.toml").write_text('[projeto]\ntipo = "outro"\n')
        r = self.direto("list")
        self.assertEqual(r.returncode, 0)
        self.assertEqual(r.stdout.splitlines(), [
            "site  site  ~/Área do site", "ação  -     ~/b",
            "fora  -     /nao-existe/x  (a pasta não existe mais)"])

    def test_linhas_estragadas_sao_ignoradas(self):
        self.registro.parent.mkdir()
        self.registro.write_bytes(b"\n\t/x\nsem-tab\nrel\tx/y\nnulo\t/a\0b\nx\x1b[2J\t/\n\t")
        r = self.direto("list")
        self.assertEqual(r.stdout, "x?[2J  -     /\n")

    def test_registro_ilegivel(self):
        self.registro.mkdir(parents=True)
        r = self.direto("list")
        self.assertEqual((r.returncode, r.stdout), (1, ""))
        self.assertIn("não foi possível ler", r.stderr)
        del self.env["HOME"]
        self.assertIn("HOME", self.direto("list").stderr)


class CdProjeto(ComProjetos):
    def test_de_qualquer_pasta(self):
        alvo = f"{self.casa}/Área de trabalho/coletor"
        self.registrar(("coletor", alvo))
        r = self.linhas("cd /", "cd coletor", "pwd", "cd -")
        self.assertEqual((r.stdout.splitlines(), r.stderr), ([alvo, "/"], ""))
        self.assertIn("dentro da sessão", self.direto("cd", "coletor").stderr)

    def test_pasta_vence_e_arquivo_nao(self):
        self.registrar(("a", f"{self.casa}/longe/a"), ("b", f"{self.casa}/longe/b"))
        os.makedirs(f"{self.casa}/a/a")
        Path(self.casa, "b").touch()
        r = self.linhas("cd a", "pwd", "cd", "cd b", "pwd")
        self.assertEqual(r.stdout.splitlines(), [f"{self.casa}/a", f"{self.casa}/longe/b"])

    def test_pasta_que_sumiu(self):
        self.registrar(("coletor", f"{self.casa}/x"), criar=False)
        r = self.linhas("cd coletor")
        self.assertEqual(r.returncode, 1)
        self.assertIn("estava em “~/x”, mas essa pasta não existe mais", r.stderr)

    def test_caminho_nao_e_projeto(self):
        self.registrar(("coletor", f"{self.casa}/longe/coletor"))
        for destino in ("./coletor", "coletor/", "~/coletor"):
            r = self.linhas(f"cd {destino}")
            self.assertIn("não existe", r.stderr)
            self.assertEqual(r.returncode, 1)

    def test_tab(self):
        self.registrar(("coletor", f"{self.casa}/longe/coletor"))
        t = Terminal(self)
        t.prompt()
        t.teclas("cd col" + TAB + "\r")
        t.ate(f"{PALAVRA} ~/longe/coletor $ ")


class Doctor(ComProjetos):
    def setUp(self):
        super().setUp()
        self.conectar()
        self.falso("node", "#!/bin/sh\necho v24.22.3\n")
        self.falso("npm", "#!/bin/sh\necho 11.0.0\n")

    def projeto(self, toml='[projeto]\nnome = "x"\ntipo = "site"\n'):
        raiz = Path(self.casa, "Meu Projeto")
        raiz.mkdir(exist_ok=True)
        (raiz / "liga.toml").write_text(toml)
        return raiz

    def rodar(self, pasta="Meu Projeto"):
        return self.linhas(f'cd "{pasta}"', "doctor")

    def test_tudo_certo(self):
        raiz = self.projeto()
        (raiz / "docs/content").mkdir(parents=True)
        (raiz / "docs/package.json").write_text('{"dependencies": {"astro": "7"}}')
        (raiz / "docs/node_modules").mkdir()
        # de uma pasta de dentro: o liga.toml é procurado subindo
        r = self.rodar("Meu Projeto/docs/content")
        self.assertEqual((r.returncode, r.stderr), (0, ""), r.stdout)
        for trecho in ("git version", "conta carol-teste", "Node v24.22.3", "porta 4321",
                       "projeto x, do tipo site", "dependências de ~/Meu Projeto/docs"):
            self.assertIn(trecho, r.stdout)
        self.assertNotIn("erro ", r.stdout)

    def test_dependencias_que_faltam(self):
        raiz = self.projeto()
        for nome in ("docs", "landing-page", "simples"):
            (raiz / nome).mkdir()
            (raiz / nome / "package.json").write_text(
                "{}" if nome == "simples" else '{"devDependencies": {"a": "1"}}')
        r = self.rodar()
        self.assertEqual(r.returncode, 1)
        for nome in ("docs", "landing-page"):
            self.assertIn(f'npm install --prefix "{raiz}/{nome}"', r.stdout)
        self.assertNotIn("simples", r.stdout)
        self.assertEqual(sorted(os.listdir(raiz / "docs")), ["package.json"])
        # com workspaces, os pacotes ficam na pasta de fora
        (raiz / "package.json").write_text('{"workspaces": ["docs"], "devDependencies": {}}')
        (raiz / "node_modules").mkdir()
        self.assertEqual(self.rodar().returncode, 0)

    def test_programas_que_faltam(self):
        for nome in ("gh", "node", "npm"):
            (self.falsos / nome).unlink()
        self.so_com()
        r = self.direto("doctor")
        self.assertEqual((r.returncode, r.stderr), (1, ""))
        for trecho in ("git: não encontrado", "gh: não encontrado", "Node: não encontrado",
                       "https://nodejs.org", "não está num projeto"):
            self.assertIn(trecho, r.stdout)
        self.falso("node", "#!/bin/sh\necho v24.22.3\n")
        self.assertIn("npm: não encontrado", self.direto("doctor").stdout)

    def test_versoes_do_node(self):
        for versao, codigo, trecho in [("v22.1.0", 1, "precisam da 24"),
                                       ("v26.0.0", 0, "testados com a 24"),
                                       ("quebrado", 1, "não funciona")]:
            self.falso("node", f"#!/bin/sh\necho {versao}\n")
            r = self.direto("doctor")
            self.assertEqual(r.returncode, codigo, versao)
            self.assertIn(trecho, r.stdout)

    def test_conta(self):
        for conta, trecho in [("", "nenhuma conta"), ("vencida", "não aceita mais"),
                              ("sem-rede", "não respondeu")]:
            self.conectar(conta) if conta else (self.falsos / "conta").unlink()
            r = self.direto("doctor")
            # abrir projetos e escrever não dependem de login: é aviso, não erro
            self.assertEqual(r.returncode, 0)
            self.assertIn(trecho, r.stdout)
        self.assertFalse([c for c in self.chamadas() if c.startswith("auth")])

    def test_porta_ocupada(self):
        with socket.socket() as s:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                s.bind(("127.0.0.1", 4321))
                s.listen()
            except OSError:
                pass            # já está em uso por outro programa: serve igual
            r = self.direto("doctor")
        self.assertIn("porta 4321: em uso", r.stdout)

    def test_liga_toml_incompleto(self):
        for toml, codigo, trecho in [
            ('[grupo]\nnome = "Liga"\n', 0, "falta o nome e o tipo"),
            ('[projeto]\nnome = "x"\n', 0, "falta o tipo"),
            ('[projeto]\nnome = sem aspas\ntipo = "repo"\n', 0, "falta o nome."),
            ('[projeto]\nnome = "x"\ntipo = "blog"\n', 1, '"site" ou "repo"'),
        ]:
            self.projeto(toml)
            r = self.rodar()
            self.assertEqual(r.returncode, codigo, toml)
            self.assertIn(trecho, r.stdout)

    def test_projeto_que_sumiu(self):
        self.registrar(("velho", f"{self.casa}/velho"), criar=False)
        r = self.direto("doctor")
        self.assertEqual(r.returncode, 0)
        self.assertIn("projeto velho: a pasta ~/velho não existe mais", r.stdout)


def nomes(suite):
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from nomes(item)
        else:
            yield item.id().removeprefix("__main__.")


def rodar(nome):
    return nome, subprocess.run([sys.executable, __file__, nome], capture_output=True, text=True)


def rodar_todos():
    """Cada teste num processo próprio, alguns ao mesmo tempo."""
    todos = list(nomes(unittest.defaultTestLoader.loadTestsFromModule(sys.modules["__main__"])))
    falhas = 0
    with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as fila:
        for nome, r in fila.map(rodar, todos):
            print("ok    " if r.returncode == 0 else "FALHOU", nome, flush=True)
            if r.returncode:
                falhas += 1
                print(r.stderr)
    print(f"\n{len(todos)} testes, {falhas} com falha")
    return 1 if falhas or not todos else 0


if __name__ == "__main__":
    if len(sys.argv) > 1:
        unittest.main()
    sys.exit(rodar_todos())
