# Como Compilar e Rodar

Para compilar o mini-shell, certifique-se de ter o `gcc` (GNU Compiler Collection) instalado em seu sistema. Em sistemas baseados em Debian/Ubuntu, você pode instalá-lo com:

```bash
sudo apt-get update
sudo apt-get install build-essential
```

Após a instalação do `gcc`, vá até a raiz do repositório e compile:

```bash
make
```

Este comando criará um executável chamado `liga` no diretório atual. Para abrir a sessão:

```bash
./liga
```

O prompt mostra a pasta atual (`liga ~/projetos $`). Digite `help` para ver os comandos.


## Vídeo Curto Demonstrando o Uso do Shell

Mini-shell em ação!
<video width="320" height="240" controls autoplay loop>
  <source src="./utils/_video.mov" type="video/quicktime">
</video> 
