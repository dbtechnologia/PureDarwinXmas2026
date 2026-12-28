<!-- Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause -->

# Problemas e soluções

Catálogo do que falhou, por que falhou e o que resolveu. Leia antes de mexer em uma parte do sistema: a causa pode
já estar aqui. O suporte a cada aparelho fica em [HARDWARE.md](HARDWARE.md) e a ordem do boot em
[README.md](README.md#what-starts-when); aqui não se repete nenhum dos dois.

Como anotar:

- Uma entrada por problema, na seção da parte do sistema. Se ele voltar, atualize a entrada, não crie outra.
- O número (`USB-3`) não muda e serve para citar a entrada em commits e conversas.
- Situação: **Resolvido no aparelho** (visto funcionando no computador real), **Resolvido no emulador** (só no QEMU),
  **Só compilado** ou **Aberto**.
- Causa provada e causa provável são coisas diferentes. Diga qual das duas é.

## Índice

| Número | Problema | Situação |
| --- | --- | --- |
| [USB-1](#usb-1-pendrive-não-monta-em-usb-2) | Pendrive não monta em USB 2 | Resolvido no aparelho (Dell N4050) |
| [USB-2](#usb-2-nenhum-mouse-usb-funciona-no-dell-n4050) | Nenhum mouse USB funciona no Dell N4050 | Resolvido no emulador, falta o Dell |
| [USB-3](#usb-3-a-tela-repete-invalid-read-on-a-stalled-pipe-ao-desligar) | A tela repete "invalid read on a stalled pipe" ao desligar | Resolvido no emulador, falta o Dell |
| [USB-4](#usb-4-double-fault-ao-iniciar-por-usb-2) | Double fault ao iniciar por USB 2 | Resolvido no emulador |
| [USB-5](#usb-5-pendrive-que-para-de-responder) | Pendrive que para de responder | Resolvido no emulador, falta o Mac mini |
| [USB-6](#usb-6-metade-dos-movimentos-do-mouse-se-perde) | Metade dos movimentos do mouse se perde | Resolvido no emulador, falta o Dell |
| [FS-1](#fs-1-pendrive-exfat-ou-ntfs-é-ignorado) | Pendrive exFAT ou NTFS é ignorado | exFAT resolvido no emulador, NTFS aberto |
| [BOOT-1](#boot-1-som-bluetooth-e-wi-fi-aparecem-tarde) | Som, Bluetooth e Wi-Fi aparecem tarde | Resolvido no emulador |
| [DESK-1](#desk-1-as-janelas-de-senha-recusam-a-senha-certa-e-não-fecham) | As janelas de senha recusam a senha certa e não fecham | Resolvido no emulador |
| [DESK-2](#desk-2-cancelar-uma-cópia-deixa-arquivos-pela-metade) | Cancelar uma cópia deixa arquivos pela metade | Resolvido no emulador ao cancelar a senha, o resto só compilado |
| [DESK-3](#desk-3-uma-pasta-aberta-por-outro-programa-não-aparece-no-finder) | Uma pasta aberta por outro programa não aparece no Finder | Resolvido no emulador |
| [DESK-4](#desk-4-o-botão-direito-não-abre-menu-em-boa-parte-do-sistema) | O botão direito não abre menu em boa parte do sistema | Resolvido no emulador na área de trabalho e no relógio, o resto só compilado |
| [DESK-5](#desk-5-finder-e-dock-com-poucas-opções) | Finder e Dock com poucas opções | Dock e lista resolvidos no emulador, o resto só compilado |
| [DESK-6](#desk-6-a-senha-é-pedida-para-um-arquivo-que-será-recusado) | A senha é pedida para um arquivo que será recusado | Só compilado |
| [TESTE-1](#teste-1-a-máquina-virtual-congela-ao-simular-um-pendrive-parado) | A máquina virtual congela ao simular um pendrive parado | Resolvido |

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
- **Provas:** no QEMU, com a imagem mínima, mouse plugado, retirado e plugado de novo em USB 2 e USB 3.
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
- **Provas:** desligamento completo no QEMU com o mouse plugado, em USB 2 e USB 3.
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
- **Provas:** no QEMU, com a imagem mínima, um disco que fica mais de 8 segundos sem responder se recupera em USB 2 e
  USB 3.

### USB-6: Metade dos movimentos do mouse se perde

- **Causa (provada no código):** as leituras esperavam sempre o mesmo valor do bit de alternância, e o controlador
  descartava um pacote sim, um não.
- **Solução:** guardar o bit de cada porta. Commit `6eecde697`.

## Sistemas de arquivos

### FS-1: Pendrive exFAT ou NTFS é ignorado

- **Causa:** só havia driver de FAT32. Cartões e pendrives acima de 32 GB vêm em exFAT.
- **Solução:** `exfat.kext` e `exfat.fs`, só leitura. Commit `938d942db`. NTFS continua sem driver.
- **Provas:** `xmas-boot.yml`, caso `exfat`, execuções 52285214192 e 52386848707.

## Boot

### BOOT-1: Som, Bluetooth e Wi-Fi aparecem tarde

- **Causa:** a coleção auxiliar de drivers era carregada depois dos serviços do sistema. O carregador tem cerca de 2 MB
  livres para a coleção de boot, então Wi-Fi grande e vídeo não cabem nela.
- **Solução:** o `rc.server` carrega a auxiliar antes dos serviços; áudio e câmera USB foram para a coleção de boot.
  Commits `126a3c7c0` e `6ac1b0807`.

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
- **Provas:** menus da área de trabalho e do relógio, execução 52393990784.

### DESK-5: Finder e Dock com poucas opções

- **Solução:** ajustes do Finder (ícones, extensões, arquivos ocultos, barras, pasta inicial) e do Dock (posição,
  ocultar sozinho, pontos). O servidor de janelas reserva o espaço de um Dock lateral. Commit `5d64ac787`.
- **Provas:** visão em lista, Dock à esquerda, oculto e de volta pela borda, execução 52393990784.

### DESK-6: A senha é pedida para um arquivo que será recusado

- **Sintoma:** ao copiar um arquivo comum para Aplicativos, o Finder pede a senha e depois diz que não há permissão.
- **Causa (provada):** o `appinstall-service`, que roda como root, só aceita pastas `.app`, de propósito. O Finder não
  verificava isso antes.
- **Solução:** o Finder recusa antes de pedir a senha e diz o motivo. Commit `3ff72cd6e`.
- **Provas:** falta uma imagem com o commit. O caso `desktop` já confere.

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
- **Solução:** 6000 bytes por segundo, que passa do limite de 8 segundos do driver sem congelar por muito tempo. Com
  esse valor o panic não aconteceu. Commit `4cc1a035c`.
