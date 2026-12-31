# Resistance: Fall of Man — recompilação estática para PC (macOS)

🌐 [English](README.md) · **Português (BR)**

<a href="https://recomplauncher.com/game/resistance-recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

Port nativo do **Resistance: Fall of Man** (PS3, disco `BCUS98107`) para
**macOS/arm64**, feito com recompilação estática: o código PowerPC e SPU do
jogo é traduzido para C/C++ e compilado como executáveis nativos, com
gráficos em Metal. Não é um emulador.

**Ele é jogável.** A campanha já foi jogada com controle de York, passando
por Grimsby, Manchester, Nottingham e Cheshire, até Somerset ("A Disturbing
Discovery"), a uns 30 fps no começo e 43–57 fps depois das otimizações do
engine de desenho, e todas as 30 fases dela carregam até o gameplay.
Baixe o app na
[página de releases](https://github.com/erikomis/resistance-recomp/releases):
você escolhe a imagem do seu disco e ele monta o jogo a partir dela
([como](#baixar-e-jogar)).

| | |
| --- | --- |
| [<img src="docs/screenshots/01-title-screen.jpg" width="420" alt="Tela de título, Press the START button">](docs/screenshots/01-title-screen.jpg)<br>Tela de título | [<img src="docs/screenshots/02-main-menu.jpg" width="420" alt="Menu principal: Campaign, Cooperative, Multiplayer, Options">](docs/screenshots/02-main-menu.jpg)<br>Menu principal |
| [<img src="docs/screenshots/03-york-river.jpg" width="420" alt="York, a fase do rio, primeira pessoa com o HUD">](docs/screenshots/03-york-river.jpg)<br>York: "A Lone Survivor" | [<img src="docs/screenshots/04-manchester-cathedral.jpg" width="420" alt="Dentro da catedral de Manchester, soldados à frente">](docs/screenshots/04-manchester-cathedral.jpg)<br>Manchester: "The Cathedral" |
| [<img src="docs/screenshots/05-cathedral-leapers.jpg" width="420" alt="Leapers em volta de um soldado caído no chão da catedral">](docs/screenshots/05-cathedral-leapers.jpg)<br>Leapers na catedral | |

<sub>Quadros do próprio port rodando num Mac com Apple silicon, montado a
partir do disco do jogador, na resolução do jogo, 1280×720. Resistance: Fall
of Man © Sony Interactive Entertainment, desenvolvido pela Insomniac Games;
mostrado só para documentar o port.</sub>

Construído sobre o [ps3recomp](https://github.com/sp00nznet/ps3recomp),
seguindo o [port do inFAMOUS 2](https://github.com/erikomis/infamous2-recomp)
do mesmo autor. Veja [CREDITS.pt-BR.md](CREDITS.pt-BR.md).

> [!WARNING]
> **Alpha, ainda não jogado até o fim.** A campanha foi jogada até
> Somerset ("A Disturbing Discovery"); dali em diante (de Bristol em diante)
> as fases carregam, mas ninguém as jogou na mão. Só macOS com
> Apple silicon. O controle é o jeito testado de jogar. O que falta está no
> [ROADMAP.pt-BR.md](ROADMAP.pt-BR.md).

> **Este repositório não contém dados do jogo, firmware, chaves da Sony nem
> nada traduzido a partir deles.** Cada um gera tudo isso localmente a partir
> da própria cópia legítima. As chaves de descriptografia são baixadas na
> hora da compilação, do código-fonte público do RPCS3, só para
> descriptografar o seu disco. Projeto de fã, sem vínculo com a Sony
> Interactive Entertainment ou a Insomniac Games.

## Metadados do projeto

Os metadados do projeto para catálogos e ferramentas ficam em [`.recomp.json`](.recomp.json),
conforme a [especificação do recomp.board](https://recomp.fyi/spec). Mantenha o arquivo
atualizado quando mudar o estado do projeto, a versão do jogo suportada ou as plataformas de destino.

## Estado

| | |
| --- | --- |
| Boot, telas legais, instalação da primeira execução, tela de título, menus | ✅ |
| Campanha: York, Grimsby, Manchester, Nottingham, Cheshire e Somerset, jogados com um DualSense | ✅ primeira pessoa, HUD, inimigos, morrer e renascer, Salvar e Sair e Continuar (até "A Disturbing Discovery", 2026-12-05) |
| O resto da campanha (de Bristol à Chimeran Tower) | 🧪 todas as fases carregam até o gameplay sem erros; ainda não jogadas na mão |
| Desempenho | ✅ uns 30 fps jogando, a meta do jogo; ✅ o combate pesado em "Outgunned" foi de 23–29 para uns 40 fps sem janela (2026-11-11, o trabalho do engine de desenho do port do Resistance 2), falta confirmar jogando; 🧪 um patch opcional de 60 fps (~88 fps em York; as três fases mais pesadas agora rodam a 44–56 fps sem limite, 2026-11-11) |
| Vídeos, música e som (AC3 5.1, mixado para a sua saída) | ✅ |
| Gráficos | ✅ as cores do mundo, sombras, névoa, água e a camada de grama; ⚠️ os pontos escuros em algumas árvores ainda precisam ser conferidos |
| Uma janela só dos menus até a campanha | ✅ fechá-la encerra o jogo na hora |
| Controle (DualSense, DualShock 4; Xbox One/Series pelo SDL), vibração, gatilhos adaptáveis do DualSense, atirar com R2 | ✅ DualSense e vibração; 🧪 gatilhos adaptáveis e Xbox ainda não testados com um controle físico |
| Teclado e mouse (remapeáveis) | 🧪 mapeados, ainda não testados jogando |
| Menu dentro do jogo (F1 / Cmd+, / L3+R3): imagem, áudio, controles, HUD de desempenho, Sair do jogo | 🧪 novo na v0.3.0, testado sem janela pelos menus e no gameplay; falta uma sessão com janela |
| Tela dividida offline (cooperativo e versus) | ✅ a campanha cooperativa começa e roda nas duas viewports (o vídeo de abertura travava antes da v0.4.7) |
| Saves, Continuar a partir de um checkpoint | ✅ |
| Atualização v1.7 do jogo na campanha | ✅ quando você tem os arquivos da atualização; os menus continuam na 01.00 |
| O app: instalação com um clique a partir do seu disco, recompilação, jogar, ajustes, saves | ✅ |
| Multiplayer online | 🚧 pelo [PS Rewired](https://psrewired.com), um servidor da comunidade que lista o jogo ([plano](ROADMAP.pt-BR.md#multiplayer-online-pelo-ps-rewired-futuro)): o Online Game chega ao lobby do PS Rewired com os menus v1.7 (2026-11-11): a lista de partidas, criar uma partida; uma partida completa e um botão "Jogar online" no app são os próximos passos |
| Android (arm64, Vulkan) | 🧪 **experimental, recém-começado** (2026-12-12): menus, vídeos e gameplay da campanha com um DualSense num tablet (Adreno 825); cerca de 29–30 fps nas fases da campanha em 720p (31/12/2026: fase 52 com média 29,8, mínimo 24; fase 41 com 29,4) com quedas curtas em viradas pesadas de câmera; um travamento raro da física ainda em observação; sem APK, você compila ([abaixo](#android-experimental)) |
| Linux e Windows | ⏳ sem suporte (existe uma prévia do launcher para Windows; o jogo em si só compila no macOS) |

A tabela completa, com o que foi cada correção, está em
[docs/TECHNICAL.pt-BR.md](docs/TECHNICAL.pt-BR.md#estado). Os próximos passos
estão no [ROADMAP.pt-BR.md](ROADMAP.pt-BR.md).

## Baixar e jogar

Você precisa de um Mac com Apple silicon, do seu próprio disco do
**Resistance: Fall of Man** (`BCUS98107`, EUA) copiado para uma imagem
`.iso`, de internet na primeira vez e de uns 4 GB livres.

1. Baixe o `.dmg` na
   [página de releases](https://github.com/erikomis/resistance-recomp/releases)
   e arraste o app para Aplicativos. Ele não é notarizado: abra uma vez e
   depois vá em Ajustes do Sistema > Privacidade e Segurança > **Abrir Assim
   Mesmo** (no macOS 15 e depois, clicar com o botão direito > Abrir não
   resolve mais). Os launchers antes da 0.4.8 tinham uma assinatura que o
   macOS 27 chama de "danificada": use a 0.4.8 ou depois.
2. Abra e aperte **Instalar o jogo**, depois escolha a sua `.iso`. Se o seu
   Mac ainda não tiver as Ferramentas de Linha de Comando da Apple, o macOS
   pede para instalá-las (um clique); o app espera e continua sozinho.
3. O app faz o resto sozinho, com uma barra de progresso: baixa o código do
   port, as ferramentas de compilação (sem Homebrew) e as chaves de
   descriptografia, descriptografa os dois executáveis do seu disco e
   compila o jogo. Uns 7 minutos num Mac recente, até 30 num mais lento. Se
   algo falhar, ele diz o porquê em palavras simples, e apertar o botão de
   novo continua de onde parou.
4. Aperte **Jogar**. No primeiro boot aperte START duas vezes: a tela legal,
   depois a "configuração inicial" que o jogo instala uma vez só.

O release não traz nenhum arquivo do jogo: o app monta o jogo no seu Mac a
partir do seu disco. A campanha roda a 01.00 do disco, a menos que você
também tenha os arquivos da atualização v1.7 do jogo
([como](docs/TECHNICAL.pt-BR.md#a-campanha-v17)).

## O app

O [`launcher/`](launcher/README.md) é um app de desktop (Tauri) que faz tudo
isso sem terminal: Início (a arte do seu disco, JOGAR, ajustes rápidos,
último save, estado), Gráficos, Desempenho, Jogo, Controles e Avançado.

- **Instalar o jogo** com um botão, e **recompilar** depois de uma
  atualização.
- **Se atualiza sozinho** (a partir da v0.3.0): o card Atualizações no Início
  oferece **Baixar e instalar**, depois **Reiniciar para concluir** (assinado
  e conferido), e em seguida **Recompilar o jogo**. O mesmo card avisa quando
  o port tem fontes novas: **Baixar as fontes novas** e depois **Recompilar o
  jogo** é como uma correção chega a um jogo já instalado (saves e ajustes
  ficam). A v0.2.2 e as anteriores não têm atualizador: instale a v0.3.0 na
  mão uma vez.
- **Gráficos:** janela, tela cheia ou sem borda, vsync, filtros (FXAA, SMAA,
  nitidez), MetalFX, pacotes de texturas, as opções de 60 fps e de campo de
  visão.
- **Controles:** remapear teclado, mouse e controle, vibração; **áudio**:
  volume, mudo e saída.
- **Saves:** listar, fazer backup, restaurar, importar/exportar, `.zip`.
- **Modo de depuração:** jogue normalmente enquanto o jogo registra o que dá
  errado; **Capturar este quadro**, depois **Analisar** e **Criar .zip** para
  um relatório. Mais um visualizador do log do jogo.
- **Atalho para jogar** na Mesa e **Adicionar à Steam** (Big Picture com o
  controle).
- **Jogar online** (a partir da v0.4.0): multiplayer online nos servidores
  da comunidade [PS Rewired](https://psrewired.com), com o online ID que você
  digita no Início, numa pasta própria (seus saves não são tocados), nunca a
  60 fps (regra deles), alcançando só os servidores deles. Na primeira vez o
  jogo baixa a atualização v1.7 e o Início oferece **Preparar os menus
  online** (detalhes em [launcher/README.md](launcher/README.md#play-online-ps-rewired)).
  No [RecompLauncher](https://recomplauncher.com) o online é um bloco
  próprio, **Resistance: Fall of Man — Online (PS Rewired)**: digite o seu
  online ID uma vez na janela do Resistance Launcher (o bloco a abre quando
  não há nenhum) e aperte Play no bloco. Na primeira vez, escolha
  Multiplayer > Online Game para o jogo baixar a atualização; o próximo
  início compila os menus online sozinho (alguns minutos) e entra no online
  ([detalhes](launcher/README.md#recomplauncher)).

**No jogo,** F1 (fn+F1), Insert, Cmd+, ou L3+R3 abre o **menu do jogo**
(vindo do port do inFAMOUS 2): imagem (gama, nitidez, FXAA/SMAA, vibração das
cores, contraste, vinheta, granulado, MetalFX, vsync, modo de janela,
resolução interna), volume do áudio, controles (remapeamento ao vivo de
teclado, mouse e controle, vibração, mouse), um HUD de desempenho (fps, tempo
de quadro, CPU e GPU) e **Sair do jogo**, que nunca fecha o jogo no meio de
um save. O que você muda fica guardado para a próxima vez. Detalhes em
[docs/TECHNICAL.pt-BR.md](docs/TECHNICAL.pt-BR.md#menu-dentro-do-jogo).

| | |
| --- | --- |
| [<img src="launcher/docs/screenshots/home.png" width="420" alt="Início do launcher">](launcher/docs/screenshots/home.png) | [<img src="launcher/docs/screenshots/graphics.png" width="420" alt="Página de Gráficos do launcher">](launcher/docs/screenshots/graphics.png) |

## Jogando com o controle de PS5 (DualSense)

O DualSense é o controle com que a campanha foi jogada. Ligue-o com um cabo
USB-C ou pareie por Bluetooth (Ajustes do Sistema > Bluetooth; segure PS e
Create até a barra de luz piscar). O jogo reconhece o controle a qualquer
momento, até no meio de uma fase, e quando um controle Bluetooth cai e volta
ele retoma o mesmo lugar de jogador.

> [!WARNING]
> **Feche o Steam enquanto joga.** Com o Steam Input ligado, o Steam toma
> conta do DualSense e reescreve o que o jogo manda para ele: os gatilhos
> adaptáveis e a barra de luz não fazem nada (a vibração continua). Feche o
> Steam, ou desligue o suporte a controles PlayStation em Steam > Configurações
> > Controle. O log do jogo avisa quando o Steam está aberto.

**Os botões** são os do controle de PS3, nos mesmos lugares: Create é o SELECT
(o diário), Options é o START (pausa). O **layout moderno** (Controles, ao
lado de "Atirar com R2") passa o tiro para o R2 e o zoom para o L2, como nos
jogos de tiro atuais, e Restaurar padrões volta ao original. Todo botão pode
ser remapeado na página Controles.

O que o DualSense acrescenta (Controles > Vibração, a não ser quando dito):

| | |
| --- | --- |
| **Gatilhos adaptáveis** | O R2 tem o clique de um gatilho de arma: atira no clique, mais ou menos na metade (`PS3_PAD_FIRE_AT` muda o ponto), e vibra enquanto você atira; o L2 tem uma resistência leve. |
| **Vibração** | Intensidade de 0 a 200% (acima de 100% reforça as vibrações fracas). |
| **Barra de luz** | Laranja da série por padrão, ou vermelha, azul, branca, roxa, desligada; fica vermelha quando você leva tiro e com explosões (dá para desligar). |
| **Luzes de jogador** | Mostram qual jogador é o controle. |
| **Mira por giroscópio** | Desligada, Baixa, Média ou Alta. Gire e incline o controle para ajustar a mira com o zoom ligado (R3, ou L2 no layout moderno); "Sempre ligada" usa o tempo todo. O analógico direito continua funcionando. |
| **Botão de mudo** | Desliga e liga o som do jogo; a luz do próprio botão mostra que está mudo, e um aviso aparece na tela (`PS3_PAD_MUTE_BUTTON=0` desliga isso). |
| **Clique no touchpad** | Abre e fecha o menu do jogo, como L3+R3 (`PS3_PAD_TOUCHPAD_MENU=0` desliga isso). |
| **Bateria** | Quando a bateria fica fraca, e de novo quando está quase no fim, um aviso aparece na tela (`PS3_PAD_BATTERY=0` desliga isso). |
| **Som pelo controle** | Com o cabo USB o DualSense vira uma saída de som: escolha "DualSense Wireless Controller" em Jogo > Saída de áudio para ouvir o jogo no alto-falante dele ou no fone ligado nele. |

O botão de mudo e o touchpad só fazem isso enquanto você não der outra função
a eles na página Controles. Um DualShock 4 tem a vibração, a barra de luz e a
mira por giroscópio; um controle Xbox tem a vibração.

## Problemas conhecidos

- **Quedas de fps em "Outgunned"** (Manchester): o combate grande ao ar
  livre (uns 2.500 draws por quadro) ficava em 13–15 fps jogando. Corrigido
  no código em 2026-11-11 com o trabalho do engine de desenho do port do
  Resistance 2: medido sem janela no mesmo ponto, 23–29 fps antes, uns 40
  depois. A thread do RSX passava 39% do tempo esperando a GPU (os shadow
  maps eram lidos de volta pela CPU a cada quadro). Falta confirmar jogando.
  Já instalou? Início > Atualizações > **Baixar as fontes novas** e depois
  **Recompilar o jogo**.
- **Grama sumindo ou piscando** em alguns lugares: a tabela de alvos de
  renderização do engine enchia nas cenas pesadas e descartava alvos ainda
  em uso, o que perde o que a GPU desenhou neles. Agora ela tem 512 vagas
  (tinha 64, depois 128; `PS3RECOMP_ENG_SURFACE_SLOTS` muda isso). Falta
  confirmar jogando que a grama fica.
- **Grama alta desenhada como cartões sólidos** em Somerset (2026-12-05):
  vistos de longe, alguns tufos da grama alta aparecem como retângulos opacos
  (a cor de fundo da textura em volta das folhas); de perto ficam certos. Em
  investigação: não é o alpha-to-coverage (o jogo nunca o liga) nem a
  comparação do alpha test; o próximo passo é capturar o quadro.
- **Fases pesadas:** "The Cathedral", "No Way Out" e "Ice and Iron" são as
  mais lentas. Com o trabalho do engine de desenho do Resistance 2 elas foram
  de uns 25 fps sem limite para 47, 44 e 56 (sem janela, 2026-11-11): 30 fps
  com folga, mas não 60 estáveis com a opção de 60 fps.
- **Pontos escuros** em algumas árvores: a camada de grama foi corrigida em
  2026-11-06; as árvores ainda precisam ser conferidas.
- **Os menus são 01.00 offline:** os menus v1.7 agora também compilam
  (`tools/v17/regen_eboot_v17.sh`, a partir da atualização que o jogo baixa
  online) e são o que o online usa; o app ainda não os inicia.
- **Travamentos raros:** cerca de 1 execução de teste em 10 travou (3 em
  umas 25, 2026-11-11). O job manager das SPUs para de pegar jobs e o jogo
  avisa no log ("Physics SPU Collision Timed Out!", "WwsJobDelay timed
  out"); duas execuções de 10 minutos de "No Way Out" logo depois foram
  limpas, então a causa ainda não foi achada. O jogo agora grava um
  **relatório de travamento** no log depois de 30 s sem quadro (todas as
  threads e SPUs, e onde cada uma espera). Se acontecer com você, mande o log
  (Modo de depuração > Criar .zip, ou o `last.log`).
- **Teclado e mouse, controle de Xbox, gatilhos adaptáveis do DualSense:**
  implementados, ainda não testados jogando (a vibração num DualSense já foi).
- **Multiplayer online** no servidor da comunidade
  [PS Rewired](https://psrewired.com) (o Jogar online do app, ou o bloco Online do RecompLauncher): login, lobby,
  lista de partidas e criar partida funcionam; uma partida completa com outros
  jogadores e o chat de voz ainda não foram testados. A tela dividida offline
  funciona.

## Em andamento

O que está sendo feito agora (detalhes no [ROADMAP.pt-BR.md](ROADMAP.pt-BR.md)):

- **Jogar a campanha inteira:** jogada até Somerset ("A Disturbing
  Discovery"); a próxima é Bristol.
- **Velocidade nas cenas pesadas:** o trabalho do engine de desenho do
  Resistance 2 entrou (uns +40% em "Outgunned"); o que limita agora é a CPU
  decodificando os comandos e preparando os draws na thread do RSX.
- **O travamento raro** em que o job manager das SPUs para: o relatório de
  travamento está no jogo para pegá-lo.
- **A grama** que some ou pisca: falta confirmar com a tabela de alvos
  maior.
- **A iluminação da neve** em "Ice and Iron".
- **Android (experimental):** corrigir as falhas de renderização no Vulkan e
  a taxa de quadros, e verificar a correção do travamento da física
  ([detalhes](#android-experimental)).
- **Pull requests no [ps3recomp](https://github.com/sp00nznet/ps3recomp)**
  com as correções do toolkit feitas aqui.

## Compilando a partir do código

O app faz tudo isso por você. Para fazer na mão, você precisa das Xcode
Command Line Tools (`xcode-select --install`) e do disco montado:

```sh
git clone https://github.com/erikomis/resistance-recomp.git
cd resistance-recomp
PS3_VFS_ROOT=/Volumes/<seu disco> tools/install.sh
tools/play.sh
```

O `tools/install.sh` coloca as ferramentas de compilação em
`~/Library/Application Support/resistance-recomp/deps` (sem Homebrew),
prepara o toolkit, descriptografa, traduz e compila; rode de novo e ele
continua de onde parou. Cada etapa, a campanha v1.7 e as variáveis de
ambiente estão em
[docs/TECHNICAL.pt-BR.md](docs/TECHNICAL.pt-BR.md#compilando-a-partir-do-código).

## Android (experimental)

> [!WARNING]
> **Experimental e recém-começado, com bugs.** Por enquanto roda num tablet
> (Snapdragon 8s Gen 4 / Adreno 825, Android 16): tela de título, menus,
> vídeos, a campanha com um DualSense pareado ao tablet, saves. Em aberto:
> falhas de renderização no Vulkan (silhuetas brancas e mosaico nas rochas
> agora têm contornos para a Adreno, ainda não conferidos em todas as fases),
> menos de 30 fps no gameplay pesado, um travamento da física cuja correção
> está em verificação, controles na tela novos e pouco testados. Nenhum APK é
> publicado.

O mesmo código que o build de Mac traduz a partir do seu disco, compilado para
Android arm64 com o backend Vulkan do toolkit (vindo do
[port de PES 2013](https://github.com/erikomis/pes2013-recomp) do mesmo autor).

**Pelo launcher (launcher 0.5.0 ou mais novo):** instale o jogo no Mac
primeiro (Início > Instalar o jogo), depois Avançado > Instalar / recompilar >
**Android**: aceite o contrato de licença do Android SDK, **Montar o APK** (da
primeira vez ele baixa as ferramentas do Android, uns 2 GB, cada arquivo
conferido pelo SHA-256, e compila por bastante tempo), conecte o aparelho com
a depuração USB ligada, **Instalar no aparelho**, depois **Copiar o jogo para
o aparelho** (os seus executáveis descriptografados e o disco, uns 18 GB) e,
se quiser o seu progresso do Mac lá, **Copiar os saves do Mac**. Nenhum APK é
publicado: o APK é o próprio código do jogo, então ele é feito no seu Mac a
partir do seu disco.

**Pelo terminal**, os mesmos passos:

```sh
tools/install.sh                                     # a instalação no Mac, se não foi feita
RES_ANDROID_SDK_LICENSE=accept tools/android_apk.sh build   # -> build/android/resistance.apk
tools/android_apk.sh install                         # adb install
tools/android_apk.sh push-game                       # executáveis e disco, por adb
tools/android_apk.sh push-saves                      # opcional: substitui os saves do aparelho
```

Com o seu próprio Android SDK e NDK, fontes do SDL2 e do glslang e FFmpeg para
Android, os scripts de baixo nível que ele chama também funcionam sozinhos:

```sh
export ANDROID_HOME=<Android SDK> ANDROID_NDK=<NDK r30>
export RES_ANDROID_SRC=<fontes do SDL2 e do glslang> RES_FFMPEG=<FFmpeg para Android>
android/build.sh eboot && android/build.sh game
android/package_apk.sh --install
android/push_data.sh      # seus executáveis descriptografados, saves e disco, por adb
```

Tudo o que foi feito para o Android, arquivo por arquivo, está em
[docs/TECHNICAL.pt-BR.md](docs/TECHNICAL.pt-BR.md#android-experimental); estado
e próximos passos em [ROADMAP.pt-BR.md](ROADMAP.pt-BR.md#android-experimental).

## Correções feitas aqui

As mudanças no toolkit estão em
[`patches/ps3recomp-a6d76c8-resistance.patch`](patches/ps3recomp-a6d76c8-resistance.patch),
aplicado pelo `tools/setup_toolkit.sh`. As que fizeram o jogo andar:

- **Chegar ao gameplay:** o módulo de política do job manager WWS e o
  agendamento do SPURS, as SPUs raw, pilhas de callback por thread (o
  travamento depois da abertura).
- **O mundo azul:** o wrap de 28 bits do offset de vértice do RSX.
- **Renascer no céu:** uma parada de SPU raw que o runtime descartava.
- **O Continuar travava:** uma área de parâmetros da SPU raw que muda a cada
  checkpoint.
- **Grimsby travava, o Location Select fechava o jogo:** o caminho do cache
  do sistema, e o `setjmp`/`longjmp` do Lua (uma opção nova do lifter).
- **Vídeos sem som:** AC3 5.1 pelo FFmpeg.
- **Velocidade:** um cache de vértices (de 5,9 para 14 fps em York), a
  profundidade resolvida na GPU e o trabalho do engine de desenho do port do
  Resistance 2: profundidade e blits copiados na GPU em vez de lidos de
  volta, mais uma correção nossa para os alvos de renderização pequenos que
  o jogo cria a cada quadro ("Outgunned" de 23–29 para uns 40 fps).
- **Memória:** passes de renderização pequenos ganham alvos de profundidade
  do próprio tamanho em vez do tamanho da tela: uns 2 GB a menos de memória
  da GPU.
- **O cooperativo parava depois do vídeo de abertura:** o decodificador de
  vídeo segurava imagens depois de uma pausa (v0.4.7).
- **Instalar num Mac novo:** o app assinado como um pacote inteiro para o
  macOS 27, imagens de disco achadas quando o volume monta atrasado, a
  compilação com Python 3.10 ou mais novo (launcher 0.4.8–0.4.10).
- **Fechar a janela encerra o jogo, controles de Xbox:** uma saída limpa que
  espera um save em andamento; controles Xbox One/Series lidos como HID, não
  pelo MFi.
- **Névoa, água, sombras, tela dividida, a camada de grama:** a origem da
  janela, comparações de profundidade, descarte de superfícies, limpezas com
  scissor, o alpha test.
- **De outros ports:** correções do
  [port do inFAMOUS 2](https://github.com/erikomis/infamous2-recomp), do port
  do Resistance 2 e do
  [port deste jogo para Windows](https://github.com/Psyykosis/Resistance-Fall-of-Man-Recomp)
  feito por Psyykosis (créditos no [CREDITS.pt-BR.md](CREDITS.pt-BR.md)).
- **Devolvidas ao upstream:** pull requests no ps3recomp (limpezas com
  scissor, o polygon offset, posições invariantes, `cellSysconf`, o modo de
  sensor do controle e outros; veja o
  [ROADMAP.pt-BR.md](ROADMAP.pt-BR.md#retribuindo)).

## Organização

| Caminho | O que é |
| --- | --- |
| [`port/`](port/) | O código específico do jogo: boot, exitspawn, os patches opcionais do jogo, registro das SPUs |
| [`patches/`](patches/) | O patch do toolkit |
| [`android/`](android/) | O build e o app experimentais para Android (scripts, manifest, activities, controle na tela) |
| [`tools/`](tools/) | Scripts de instalação, recompilação, descriptografia, jogo e captura |
| [`launcher/`](launcher/) | O app |
| [`docs/`](docs/) | Notas técnicas e prints |

## Licença

O código do próprio port é MIT ([LICENSE](LICENSE)); o ps3recomp mantém a
licença dele. Resistance: Fall of Man pertence à Sony Interactive
Entertainment; nenhuma parte do jogo está incluída.
