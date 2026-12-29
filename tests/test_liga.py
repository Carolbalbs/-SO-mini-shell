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
DISPONIVEIS = ["help", "cd", "clear", "exit"]
INDISPONIVEIS = [
    "landing-page", "docs", "area-de-membros", "mcp", "install", "update", "doctor",
    "login", "logout", "new site", "new repo", "get", "list", "new page", "check",
    "publish", "logs", "stop",
]


def sem_cores(texto):
    return re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", texto)


class Base(unittest.TestCase):
    def setUp(self):
        self.casa = os.path.realpath(tempfile.mkdtemp(prefix="liga-teste-"))
        self.addCleanup(shutil.rmtree, self.casa)
        self.env = {k: v for k, v in os.environ.items() if k not in ("OLDPWD", "NO_COLOR")}
        self.env.update(HOME=self.casa, TERM="xterm")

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
            achados = [x for x in textos if re.search(rf"\b{PALAVRA}\b(?! o servidor)", x)]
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
        self.assertIn("“logout” ainda não", t.comando("lo" + TAB + TAB))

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
