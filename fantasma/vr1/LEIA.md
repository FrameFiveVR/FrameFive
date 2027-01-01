# NexoVR para jogos de PS VR1

Junta dois programas livres:

- **Ghost VR** (theghostonline e colaboradores, GPL-3.0-or-later), versao 1.4.10, em `ghost/`: entra no jogo de PS4 e
  responde como o PS VR1. Licenca, creditos e avisos de terceiros: `ghost/LICENSE`, `ghost/CONTRIBUTORS.md`,
  `ghost/THIRD_PARTY_NOTICES.md`.
- **NexoVR** (este projeto), em `nexo/`: faz o papel do PS VR2 e manda a imagem ao Quest.

O conjunto e GPL-3.0-or-later. As mudancas nos arquivos do Ghost VR estao todas entre `#ifdef NEXO` e `#endif`; o original
sem mudancas e o commit 6507535. `gen1.c` fica de fora: `nexo/agente.c` responde no lugar.

Nenhuma biblioteca da Sony e copiada, montada ou carregada. O programa muda o jogo aberto na memoria (como o Ghost VR) e
guarda os arquivos dele em `/data/nexovr/vr1`.

- Construir (`CHIP_VR1=1` liga o chip de video, que sai desligado): `bash construir_vr1.sh` -> `build/NexoVR-VR1.elf`. Vai dentro do `NexoVR-PS5.elf`, que so o liga
  quando a pessoa abre um jogo de PS VR1 pela biblioteca do app (`residente/vr1.c`).
  `/data/nexovr/sem_vr1` desliga.
- Testar sem console: `bash vr1/testes/rodar.sh` (agente de verdade; jogo, placa e Quest de mentira).

## Estado

- Ninja Legends (CUSA20667): jogado num PS5 com sistema 13.60, cerca de 60 quadros por segundo, com o PS VR1 num programa separado.
- The Playroom VR (CUSA04318): fecha ao abrir.
- Dentro do `NexoVR-PS5.elf`: testado so no PC; falta provar no PS5. Som, controles e cabo nao foram conferidos.

## O chip de video (desligado; so testado no PC)

`modulo/chip.c`, o mesmo dos jogos de PS VR2. Um jogo de PS4 recusa as bibliotecas do chip como elas vem; `prepare_chip`
(payload/prepare.c) usa o caminho do Ghost VR: cada console prepara as suas, dos proprios arquivos, em `/data/nexovr/vr1/libs`.
Nada delas vem no programa. Se algo falhar, a compressao por programa continua. `/data/nexovr/sem_chip` desliga.
