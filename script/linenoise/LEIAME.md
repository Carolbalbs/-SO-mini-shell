# linenoise

Cópia de <https://github.com/antirez/linenoise>, commit
`a473823d74b93eab2ba83480df16ed37617493f2` (01/05/2026), licença BSD (`LICENSE`).
Fica embutida no código para o terminal não depender da `libreadline`.

Mudanças feitas aqui, todas em `linenoise.c` e marcadas com `[liga]`:

- Ctrl+C tira a linha descartada do histórico;
- Tab com uma opção só aceita na hora, e o Tab seguinte entra na pasta;
- as setas funcionam logo depois do Tab, sem escrever `[D` na linha;
- o tamanho da linha completada nunca passa do tamanho do buffer;
- o que é digitado enquanto um programa roda não se perde: vira o próximo comando.
