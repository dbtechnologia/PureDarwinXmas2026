<!-- Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause -->

# Problemas e soluções

[<kbd>Início</kbd>](README.md) [<kbd>Suporte por aparelho</kbd>](HARDWARE.md) [<kbd>Problemas e soluções</kbd>](PROBLEMAS.md)

Catálogo do que falhou, por que falhou e o que resolveu. Leia antes de mexer em uma parte do sistema: a causa pode
já estar aqui. O suporte a cada aparelho e a [<kbd>ordem do boot</kbd>](README.md#what-starts-when) ficam nas outras
páginas e não se repetem aqui.

Como anotar:

- Uma entrada por problema, na seção da parte do sistema. Se ele voltar, atualize a entrada, não crie outra.
- O número (`USB-3`) não muda e serve para citar a entrada em commits e conversas.
- Situação: **Resolvido no aparelho** (visto funcionando no computador real), **Resolvido no emulador** (só no QEMU),
  **Só compilado** ou **Aberto**.
- Uma entrada nova ganha uma linha no índice, em lista e com o número em `<kbd>`: listas quebram a linha em telas
  pequenas, tabelas não.
- Causa provada e causa provável são coisas diferentes. Diga qual das duas é.

## Índice

Toque no número para abrir a entrada.

**USB**

- [<kbd>USB-1</kbd>](#usb-1-pendrive-não-monta-em-usb-2) Pendrive não monta em USB 2.<br>Resolvido no aparelho (Dell N4050).
- [<kbd>USB-2</kbd>](#usb-2-nenhum-mouse-usb-funciona-no-dell-n4050) Nenhum mouse USB funciona no Dell N4050.<br>Resolvido no emulador, falta o Dell.
- [<kbd>USB-3</kbd>](#usb-3-a-tela-repete-invalid-read-on-a-stalled-pipe-ao-desligar) A tela repete "invalid read on a stalled pipe" ao desligar.<br>Resolvido no emulador, falta o Dell.
- [<kbd>USB-4</kbd>](#usb-4-double-fault-ao-iniciar-por-usb-2) Double fault ao iniciar por USB 2.<br>Resolvido no emulador.
- [<kbd>USB-5</kbd>](#usb-5-pendrive-que-para-de-responder) Pendrive que para de responder.<br>Resolvido no emulador, falta o Mac mini.
- [<kbd>USB-6</kbd>](#usb-6-metade-dos-movimentos-do-mouse-se-perde) Metade dos movimentos do mouse se perde.<br>Resolvido no emulador, falta o Dell.

**Sistemas de arquivos**

- [<kbd>FS-1</kbd>](#fs-1-pendrive-exfat-ou-ntfs-é-ignorado) Pendrive exFAT ou NTFS é ignorado.<br>exFAT resolvido no emulador, NTFS aberto.

**Memória**

- [<kbd>MEM-1</kbd>](#mem-1-a-máquina-trava-quando-a-ram-enche) A máquina trava quando a RAM enche.<br>Resolvido no emulador, falta o Dell.
- [<kbd>MEM-2</kbd>](#mem-2-a-máquina-trava-quando-ram-e-disco-enchem) A máquina trava quando RAM e disco enchem.<br>Resolvido no emulador.
- [<kbd>MEM-3</kbd>](#mem-3-a-memória-de-vídeo-da-hd-3000-fica-presa-na-ram) A memória de vídeo da HD 3000 fica presa na RAM.<br>Só compilado, falta o Dell.

**Boot**

- [<kbd>BOOT-1</kbd>](#boot-1-som-bluetooth-e-wi-fi-aparecem-tarde) Som, Bluetooth e Wi-Fi aparecem tarde.<br>Resolvido no emulador.

**Aplicativos**

- [<kbd>APP-1</kbd>](#app-1-um-aplicativo-fecha-sozinho-ao-usar-certas-funções) Um aplicativo fecha sozinho ao usar certas funções.<br>Resolvido no emulador, nem todos os métodos testados.
- [<kbd>APP-2</kbd>](#app-2-aplicativos-não-percebem-os-outros) Aplicativos não percebem os outros.<br>Dock resolvido no emulador, ocultar só compilado.
- [<kbd>APP-3</kbd>](#app-3-imagens-não-aparecem-em-textos-rtfd) Imagens não aparecem em textos RTFD.<br>Só compilado.
- [<kbd>APP-4</kbd>](#app-4-métodos-repetidos-no-appkit) Métodos repetidos no AppKit.<br>Só compilado.
- [<kbd>SOM-1</kbd>](#som-1-o-sistema-não-toca-sons-de-aviso) O sistema não toca sons de aviso.<br>Só compilado.
- [<kbd>WIFI-1</kbd>](#wifi-1-aplicativos-não-veem-o-wi-fi) Aplicativos não veem o Wi-Fi.<br>Só compilado, falta o Dell.
- [<kbd>APP-5</kbd>](#app-5-a-checagem-framework-stubs-acusa-diferença) A checagem `framework-stubs` acusa diferença.<br>Resolvido.

**Área de trabalho**

- [<kbd>DESK-1</kbd>](#desk-1-as-janelas-de-senha-recusam-a-senha-certa-e-não-fecham) As janelas de senha recusam a senha certa e não fecham.<br>Resolvido no emulador.
- [<kbd>DESK-2</kbd>](#desk-2-cancelar-uma-cópia-deixa-arquivos-pela-metade) Cancelar uma cópia deixa arquivos pela metade.<br>Resolvido no emulador ao cancelar a senha, o resto só compilado.
- [<kbd>DESK-3</kbd>](#desk-3-uma-pasta-aberta-por-outro-programa-não-aparece-no-finder) Uma pasta aberta por outro programa não aparece no Finder.<br>Resolvido no emulador.
- [<kbd>DESK-4</kbd>](#desk-4-o-botão-direito-não-abre-menu-em-boa-parte-do-sistema) O botão direito não abre menu em boa parte do sistema.<br>Resolvido no emulador no Terminal e no relógio. Área de trabalho vazia corrigida, só compilado.
- [<kbd>DESK-5</kbd>](#desk-5-finder-e-dock-com-poucas-opções) Finder e Dock com poucas opções.<br>Dock e lista resolvidos no emulador, o resto só compilado.
- [<kbd>DESK-6</kbd>](#desk-6-a-senha-é-pedida-para-um-arquivo-que-será-recusado) A senha é pedida para um arquivo que será recusado.<br>Resolvido no emulador.

**Testes**

- [<kbd>TESTE-1</kbd>](#teste-1-a-máquina-virtual-congela-ao-simular-um-pendrive-parado) A máquina virtual congela ao simular um pendrive parado.<br>Resolvido.
- [<kbd>TESTE-2</kbd>](#teste-2-contar-os-movimentos-do-mouse-no-console-não-prova-nada) Contar os movimentos do mouse no console não prova nada.<br>Resolvido.

## USB

Partes: `AppleUSBEHCI` (USB 2), `RavynXHCIPort` (USB 3), `IOUSBMassStorage` (pendrives), `IOUSBHIDDriver/PDUSBHIDDevice`
(todos os mouses e teclados). Tudo em `src/Kernel/Extensions/USB`.

### USB-1: Pendrive não monta em USB 2

- **Sintoma:** o pendrive plugado com o sistema ligado não aparece. No log, READ CAPACITY falha com unit attention e o
  disco fica com 0 blocos. Em USB 3 funciona.
- **Causa (provada no QEMU):** depois de um comando que falhava, o driver de disco não refazia a sequência de
  recuperação do padrão Bulk-Only, e os comandos seguintes falhavam também.
- **Solução:** reset, limpeza das duas portas e nova tentativa. Commit `d3fd8ee34`.
- **Provas:** `xmas-boot.yml`, caso `ehci-8g`, execução 52257223732. No Dell N4050 em 28/12/2026.

### USB-2: Nenhum mouse USB funciona no Dell N4050

- **Sintoma:** nenhum mouse USB responde, ótico ou mecânico. O trackpad, que é PS/2, funciona.
- **Causa (provável):** todos os mouses e teclados dividiam uma única fila do controlador, parada e religada a cada
  20 ms. As portas do Dell ficam atrás de hubs USB 2, que traduzem para mouses mais lentos. Parar no meio deixa a
  tradução presa. O QEMU não tem esses hubs, por isso só o Dell confirma.
- **Solução:** uma fila para cada leitura, que fica aberta até o mouse responder, e limpeza do tradutor do hub quando
  um pedido de controle passa do tempo. `PDUSBHIDDevice` aceita mouses que recusam SET_PROTOCOL ou o descritor de
  relatório. Commit `00a830d9b`, que só funciona junto com `4cc1a035c` (USB-4).
- **Provas:** no QEMU, mouse plugado, retirado e plugado de novo em USB 2 e USB 3. Com a imagem 52407577830 ele move
  o ponteiro na área de trabalho (`xmas-boot.yml`, execução 52432320366); com a mínima, os botões chegam certos ao
  sistema.
- **Se voltar no Dell:** iniciar com `pdehcitrace=1` e procurar `PDUSBHIDDevice` no log. A linha diz o fabricante, o
  modelo e o erro da leitura.

### USB-3: A tela repete "invalid read on a stalled pipe" ao desligar

- **Sintoma:** ao desligar, a mensagem se repete sem fim.
- **Causa (provada no código):** `IOUSBHIDMouse` e `IOUSBHIDKeyboard`, cópias antigas do trabalho de
  `PDUSBHIDDevice`, liam de novo depois de um erro sem limpar a porta. Limpar é obrigatório: a porta recusa tudo antes
  disso.
- **Solução:** os dois drivers foram removidos. `PDUSBHIDDevice` limpa a porta, espera cada vez mais entre as
  tentativas, avisa uma vez e para quando o aparelho sai. O controlador USB 2 para no desligamento, depois que os
  discos são gravados, como o USB 3 já fazia. Commit `00a830d9b`.
- **Provas:** desligamento completo no QEMU com o mouse plugado, em SATA, USB 2 e USB 3, com a imagem 52407577830
  (execução 52428766538).
- **Regra:** todo driver que lê uma porta USB em laço precisa chamar `ClearPipeStall` depois de um erro e sair em
  `kIOReturnNoDevice`.

### USB-4: Double fault ao iniciar por USB 2

- **Sintoma:** panic "Double fault" logo depois de achar o pendrive, em toda máquina que inicia por USB 2. Atinge a
  imagem da execução 52352415068.
- **Causa (provada):** a função `Read()` com limites de tempo de `IOUSBController` só chama a versão simples.
  `AppleUSBEHCI` passou a substituir as duas, uma chamando a outra, até acabar a pilha do kernel.
- **Solução:** chamar direto a versão simples da classe base. Commit `4cc1a035c`.
- **Regra:** `nix build .#kc.gpu` só prova que compila. Mudança em driver de boot precisa iniciar a imagem mínima no
  QEMU antes de entrar na imagem completa ([como](#testes)).

### USB-5: Pendrive que para de responder

- **Sintoma:** o Mac mini 7,1 deu panic ao carregar o `launchd` depois de leituras do pendrive sem resposta.
- **Causa:** a do Mac mini não foi provada. No código, os limites de tempo do USB 2 contavam errado e 20 segundos
  viravam mais de 30, e os erros do USB 3 só iam para a porta serial.
- **Solução:** recuperação do padrão Bulk-Only, depois reset da porta do pendrive; limites em tempo real; erros no log
  do sistema. Commits `d3fd8ee34`, `c31e8ba09` e `b4355e45f`.
- **Provas:** no QEMU, um disco que fica mais de 8 segundos sem responder se recupera em USB 2 e USB 3, com a imagem
  mínima e com a 52407577830 (execução 52432320366, casos `ehci-2g` e `xhci-2g`).

### USB-6: Metade dos movimentos do mouse se perde

- **Causa (provada no código):** as leituras esperavam sempre o mesmo valor do bit de alternância, e o controlador
  descartava um pacote sim, um não.
- **Solução:** guardar o bit de cada porta. Commit `6eecde697`.

[<kbd>Voltar ao índice</kbd>](#índice)

## Sistemas de arquivos

### FS-1: Pendrive exFAT ou NTFS é ignorado

- **Causa:** só havia driver de FAT32. Cartões e pendrives acima de 32 GB vêm em exFAT.
- **Solução:** `exfat.kext` e `exfat.fs`, só leitura. Commit `938d942db`. NTFS continua sem driver.
- **Provas:** `xmas-boot.yml`, caso `exfat`, execuções 52285214192 e 52386848707.

[<kbd>Voltar ao índice</kbd>](#índice)

## Memória

Partes: `osfmk/vm` do XNU (compressão e swap), `ext4` (arquivos de swap), `fbsdkpi` (memória do driver Intel).
`pd-gfxinfo` mostra o estado na seção "memory".

### MEM-1: A máquina trava quando a RAM enche

- **Sintoma:** com mais dados do que RAM, tudo para de responder, sem mensagem.
- **Causa (provada no QEMU):** o swap nunca funcionou. A pasta que o kernel usa não existia, e o swap começa desligado:
  no macOS o `launchd` o liga, aqui ninguém ligava. O kernel comprimia a memória até o fim e ficava esperando.
- **Solução:** `rc.server` cria `/private/var/vm` e define `vm.swapfileprefix`, e isso liga o swap (`3f0cf70f2`). O
  `ext4` reserva todos os blocos do arquivo ao criá-lo, para gravar sem precisar de memória nova (`9fdbe5005`).
- **Provas:** imagem mínima com 1 GB de RAM e 12 cópias de 100 MB: todas voltaram iguais. `boot-test.py --swap`.

### MEM-2: A máquina trava quando RAM e disco enchem

- **Sintoma:** a máquina para e o log repete "vnode_setsize for swap files failed: 28". Caso `sata`, execução
  52386848707.
- **Causa (provada no QEMU):** sem onde guardar memória, o kernel só fecha um programa que ocupe mais da metade dela ou
  que o macOS tenha marcado. Aqui nada marca os programas, e todos ficavam esperando.
- **Solução:** o kernel fecha o maior programa, primeiro entre os do usuário, e passa ao próximo se ele não conseguir
  sair. Escreve "out of memory and swap, killing" com o nome. A falha ao criar o arquivo é dita uma vez. Commit
  `9f102faf8`.
- **Provas:** imagem mínima com 1 GB de RAM e sem espaço para swap: 13 de 18 cópias fechadas, 5 voltaram iguais e o
  shell respondeu.
- **Falta:** avisar na tela qual programa foi fechado. Por enquanto só o log diz.

### MEM-3: A memória de vídeo da HD 3000 fica presa na RAM

- **Sintoma:** o que os programas desenharam ocupa a RAM até serem fechados, mesmo sem uso.
- **Causa (provada no código):** as páginas do driver nunca saíam da RAM, ele não era avisado de pouca memória e
  supunha 4 GB.
- **Solução:** com pouca RAM, o que a placa não usa vai para memória que pode ir ao swap, e volta no próximo uso.
  Commit `c5218d2c8`. A HD 3000 não tem memória própria e alcança até 2048 MB da RAM.
- **Provas:** só o código que guarda e devolve as páginas, fora do kernel. O QEMU não tem HD 3000.
- **No Dell:** `pd-gfxinfo` depois de abrir muitas janelas.

[<kbd>Voltar ao índice</kbd>](#índice)

## Boot

### BOOT-1: Som, Bluetooth e Wi-Fi aparecem tarde

- **Causa:** a coleção auxiliar de drivers era carregada depois dos serviços do sistema. O carregador tem cerca de 2 MB
  livres para a coleção de boot, então Wi-Fi grande e vídeo não cabem nela.
- **Solução:** o `rc.server` carrega a auxiliar antes dos serviços; áudio e câmera USB foram para a coleção de boot.
  Commits `126a3c7c0` e `6ac1b0807`.

[<kbd>Voltar ao índice</kbd>](#índice)

## Aplicativos

Partes: AppKit, `NSWorkspace` e `NSRunningApplication` (ligações entre aplicativos), `AudioToolbox` e `NSSound` (som),
`CoreWLAN` (Wi-Fi). Tudo em `src/Frameworks`.

### APP-1: Um aplicativo fecha sozinho ao usar certas funções

- **Sintoma:** o aplicativo termina com exceção ao usar uma função comum, como pôr um valor em uma barra de caminho.
- **Causa (provada no código):** cerca de 130 métodos do AppKit eram só `NSUnimplementedMethod()`, que lança exceção.
- **Solução:** os métodos foram escritos. Os que ainda lançam são quase só `encodeWithCoder:` de telas. Commit
  `5c6dd772f`.
- **Provas:** `xmas-boot.yml`, caso `desktop`, execução 52386848707: todas as seções dos Ajustes abrem, o editor de
  texto pergunta antes de fechar e nenhum programa lançou exceção. O teste não passa por todos os métodos.
- **Regra:** não deixe `NSUnimplementedMethod()` em um método que um aplicativo pode chamar. Devolva um valor neutro.

### APP-2: Aplicativos não percebem os outros

- **Sintoma:** ativar, ocultar ou encerrar outro aplicativo por `NSRunningApplication` não tem efeito, e `NSWorkspace`
  não avisa quando um abre, fecha ou fica ativo.
- **Causa (provada no código):** não havia canal entre os processos. Dentro de cada aplicativo, o delegate do
  `NSApplication` recebia só 4 dos 15 avisos.
- **Solução:** avisos por `notify(3)`, com os nomes no [README.md](README.md), e uma tabela com os 15 avisos do
  delegate. Commit `5c6dd772f`.
- **Ocultar não ocultava (causa provada no código):** Command+H tirava as janelas, e a volta seguinte do laço de
  eventos as mostrava de novo, porque o aplicativo ainda constava como ativo. Uma janela ampliada ou em tela cheia nem
  saía da tela: esse estado passava na frente do oculto. Agora o aplicativo oculto deixa de ser o ativo, as janelas só
  voltam quando ele é reaberto ou ativado, e ele não encerra por falta de janela visível. Commit `db242a2a3`.
- **Provas:** o Dock marca o editor quando ele abre, imagem 52407577830. Ocultar falhou na execução 52432320366, antes da
  correção, que só foi compilada. O caso `desktop` já confere.

### APP-3: Imagens não aparecem em textos RTFD

- **Causa (provada no código):** o leitor de RTF nunca guardava a pasta das imagens, e o texto não media nem desenhava
  anexos.
- **Solução:** as duas partes foram ligadas. Commit `5c6dd772f`.
- **Provas:** só a compilação. Falta abrir um `.rtfd` com uma imagem dentro.

### APP-4: Métodos repetidos no AppKit

- **Sintoma:** uma correção parece não ter efeito. A preferência de repetição de teclas, por exemplo, era ignorada.
- **Causa (provada no código):** 11 grupos de métodos existiam duas vezes, na classe e em uma categoria. Só uma das
  cópias vale, sem erro ao compilar.
- **Solução:** ficou uma cópia de cada. Os pares de `NSSound` são de plataformas diferentes, em `#if`, e estão certos.
  Commit `5c6dd772f`.
- **Regra:** antes de criar um método em uma categoria, procure o nome dele em todo o AppKit.

### SOM-1: O sistema não toca sons de aviso

- **Causa (provada no código):** `NSSound`, `NSBeep` e os sons do sistema de `AudioToolbox` não tocavam nada.
- **Solução:** leitura de WAVE, AIFF, CAF e arquivos Sun, ligada a `NSSound`, `NSBeep` e aos botões. Commits
  `633c05a24` e `cca2eaa96`. Formatos comprimidos continuam sem suporte em `NSSound`.
- **Provas:** só a compilação. Nenhum som foi ouvido em um aparelho.

### WIFI-1: Aplicativos não veem o Wi-Fi

- **Causa (provada no código):** `CoreWLAN` não falava com o serviço `pdwifi` nem avisava quando a rede mudava.
- **Solução:** `CoreWLAN` lê e comanda a placa por `pdwifi` e avisa o delegate de mudanças. Commits `d43c89cbe` e
  `5c6dd772f`.
- **Provas:** só a compilação. O QEMU não tem placa Wi-Fi, então falta o Dell.

### APP-5: A checagem `framework-stubs` acusa diferença

- **Sintoma:** "the stub and the built package disagree", com nomes `_OBJC_IVAR_$_...` ou funções internas.
- **Causa (provada):** uma variável de instância ou função nova ficou visível para fora do framework.
- **Solução:** `@private` nas variáveis e visibilidade `hidden` nas funções. Commit `071695752`.
- **Provas:** `xmas-check.yml`, execução 52338745280.
- **Regra:** só atualize a lista de símbolos se a mudança for proposital. Mudar cabeçalhos ou símbolos públicos do
  AppKit, AudioToolbox ou CoreWLAN recompila Qt, Skia e Ladybird, e pode passar das 6 horas de limite.

[<kbd>Voltar ao índice</kbd>](#índice)

## Área de trabalho

Partes: Finder, Dock, barra de menus, Ajustes e a janela de senha, em `src/Userspace/Argon`. O caso `desktop` do
`xmas-boot.yml` usa o ponteiro e o teclado e guarda as capturas `6-*.png`.

### DESK-1: As janelas de senha recusam a senha certa e não fecham

- **Sintoma:** a senha certa, digitada logo depois de uma errada, é recusada. A janela não tem fechar nem minimizar,
  some depois de 90 segundos e continua aberta se o programa que pediu a senha sai.
- **Causa (provada no código):** depois de um erro, o `pdauthd` recusa novas senhas por alguns segundos e a janela não
  sabia dessa espera. As janelas nunca tinham sido retiradas do sistema.
- **Solução:** o `SecurityAgent` guarda a senha até o `pdauthd` aceitar e mostra a contagem quando a espera é longa. Há
  botões de fechar, que cancela, e de minimizar, e o prazo é de 8 minutos. Commit `5d64ac787`.
- **Provas:** `xmas-boot.yml`, caso `desktop`, execução 52393990784: minimizar, restaurar, cancelar e senha certa depois
  de uma errada.
- **Limite:** uma mudança de conta que o `pdaccountsd` já começou e um pacote no meio da instalação não são revertidos.

### DESK-2: Cancelar uma cópia deixa arquivos pela metade

- **Causa (provada no código):** o Finder não tinha como interromper uma cópia, e a cópia de vários itens com senha
  deixava os que já estavam prontos.
- **Solução:** `FinderJobs.m` copia, move e apaga em segundo plano. O cancelamento remove o que a cópia criou, e uma
  mudança de lugar só apaga os originais no fim. O `appinstall-service` encerra a cópia feita com senha. Commit
  `5d64ac787`.
- **Provas:** cancelar na janela de senha não deixa nada, execução 52393990784. Cancelar no meio de uma cópia grande
  ainda não foi testado.

### DESK-3: Uma pasta aberta por outro programa não aparece no Finder

- **Causa (provada no código):** o Finder só abria pastas recebidas ao iniciar. Com ele já aberto, o pedido apenas o
  trazia para a frente.
- **Solução:** `application:openFile:` no Finder. Commit `5d64ac787`.
- **Provas:** `open` de uma pasta pelo terminal, execução 52393990784.

### DESK-4: O botão direito não abre menu em boa parte do sistema

- **Causa (provada no código):** uma `NSView` sem menu engolia o clique em vez de passar adiante, Control com clique
  não abria menu, e muitos aplicativos não tinham menu nenhum.
- **Solução:** correção em `NSView`, `NSWindow` e `NSTextView`, só no código, sem mudar cabeçalhos nem exportações. Menus
  no Dock, na barra de menus, no Terminal, nos Ajustes e nos utilitários. Commit `5d64ac787`.
- **Área de trabalho vazia, sintoma:** o clique direito não abria nada, execução 52432320366. O teste anterior clicava
  sobre a janela do Terminal e por isso passava.
- **Área de trabalho vazia, causa (provável):** a janela do Finder, com os ícones, e a do Dock, com a imagem de fundo,
  ficavam na mesma camada do compositor. A que aparecia por último cobria a outra e recebia os cliques. O código não
  garantia a ordem; falta ver o menu abrir na próxima imagem.
- **Área de trabalho vazia, solução:** os ícones ficam uma camada acima da imagem de fundo, em `rpc_wayland.c`. Commit
  `5b6045ee6`.
- **Provas:** menus do Terminal e do relógio, execução 52393990784. O caso `desktop` agora clica na área vazia, também
  depois de reiniciar o Dock.

### DESK-5: Finder e Dock com poucas opções

- **Solução:** ajustes do Finder (ícones, extensões, arquivos ocultos, barras, pasta inicial) e do Dock (posição,
  ocultar sozinho, pontos). O servidor de janelas reserva o espaço de um Dock lateral. Commit `5d64ac787`.
- **Provas:** visão em lista, Dock à esquerda, oculto e de volta pela borda, execução 52393990784.

### DESK-6: A senha é pedida para um arquivo que será recusado

- **Sintoma:** ao copiar um arquivo comum para Aplicativos, o Finder pede a senha e depois diz que não há permissão.
- **Causa (provada):** o `appinstall-service`, que roda como root, só aceita pastas `.app`, de propósito. O Finder não
  verificava isso antes.
- **Solução:** o Finder recusa antes de pedir a senha e diz o motivo. Commit `3ff72cd6e`.
- **Provas:** `xmas-boot.yml`, caso `desktop`, execução 52432320366.

[<kbd>Voltar ao índice</kbd>](#índice)

## Testes

Antes de gerar a imagem completa, que leva mais de 2 horas:

1. `nix build .#kc.gpu` ou `xmas-check.yml` com as saídas alteradas: compila.
2. `nix build .#image-minimal` e QEMU: inicia. Funciona sem KVM. Use SATA, `usb-ehci` e `qemu-xhci`.
3. `xmas.yml`, e depois `xmas-boot.yml` com o número da execução: a imagem completa, com a área de trabalho.

Uma máquina virtual não tem HD 3000, placa Atheros nem hubs com tradutor USB 2. Isso só se prova no aparelho.

### TESTE-1: A máquina virtual congela ao simular um pendrive parado

- **Sintoma:** panic "IPI timeout, unresponsive CPU" no caso `xhci-2g`, execução 52386848707. Parece erro do kernel.
- **Causa (provável):** o teste limitava o disco a 512 bytes por segundo. Quando o driver desiste de um pedido, o QEMU
  espera esse pedido terminar com a máquina inteira parada. A essa velocidade, são minutos.
- **Solução:** 4000 bytes por segundo, que passa do limite de 8 segundos do driver sem congelar por muito tempo. Com
  6000 a imagem completa nem chegava ao limite. Commits `4cc1a035c` e `af32e82f3`.

### TESTE-2: Contar os movimentos do mouse no console não prova nada

- **Sintoma:** o teste dizia que o mouse USB não funcionava, mas o ponteiro andava.
- **Causa (provada):** a área de trabalho lê a mesma fila de eventos e chega antes do `mousemon`.
- **Solução:** o teste compara capturas da tela. As capturas do que falhou vão também para o log, em linhas `PICTURE`
  (JPEG em base64), porque nem todo ambiente consegue baixar os artefatos. Commit `af32e82f3`.

[<kbd>Voltar ao índice</kbd>](#índice)
