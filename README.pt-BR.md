<p align="center"><img src="docs/cover.jpg" alt="ArkhamSmooth, correção de engasgos para Batman: Arkham City GOTY"></p>

[English](README.md) | **Português**

# ArkhamSmooth

Uma DLL que reduz os engasgos do Batman: Arkham City GOTY no PC, feita para o modo DirectX 11 do jogo.

## Download

### [⬇ Windows: ArkhamSmooth-Windows.zip](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/raw/main/download/ArkhamSmooth-Windows.zip)

Versão 1.6.25, 9 MB. Para atualizar, extraia por cima da versão antiga, inclusive o `ArkhamSmooth.ini`.

### [⬇ Linux e Steam Deck: ArkhamSmooth-Linux.zip](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/raw/main/download/ArkhamSmooth-Linux.zip)

Versão 1.6.25, 6 MB. **Ainda não testada com o jogo real no Linux**: veja [Linux e Steam Deck](#linux-e-steam-deck).

> [!WARNING]
> **Não use nenhum outro limitador de fps.** Desligue os limites do RivaTuner (RTSS), do painel da NVIDIA ou da AMD e de qualquer outro programa. O ArkhamSmooth tem o próprio limitador, e dois juntos se atrapalham: em um teste com os dois ligados, o fps ficou em 165, o limite do RivaTuner, em vez de 200.

> [!IMPORTANT]
> **Espere os shaders na primeira vez.** Uma janela prepara todos os shaders antes de o jogo abrir. Deixe terminar, e o jogo abre sozinho. Levou 6 minutos em um Ryzen 7 9800X3D com RTX 5090, e em outros PCs varia. Ela aparece de novo depois de atualizar o driver de vídeo.

## Instalar no Windows

1. Feche o jogo. Na Steam, clique nele com o botão direito e escolha **Gerenciar > Ver arquivos locais**.
2. Abra `Binaries\Win32`. Se `dinput8.dll`, `d3d11.dll`, `dxgi.dll` ou `d3d9.dll` já estiverem ali, guarde uma cópia antes.
3. Extraia tudo do zip em `Binaries\Win32`.
4. Deixe o **DirectX 11 ligado** no launcher.
5. Desligue qualquer outro limitador de fps.
6. Abra o jogo e espere os shaders.

É preciso ter Windows de 64 bits. A preparação dos shaders e o ritmo igual dos quadros precisam de um driver de vídeo [compatível com o DXVK](https://github.com/doitsujin/dxvk/wiki/Driver-support). Sem ele, o ArkhamSmooth usa o DirectX do Windows e segue sem essas duas partes.

> [!NOTE]
> **A versão 1.6.25 ainda não rodou no jogo real.** A única mudança de comportamento em relação à 1.6.24 é que o limitador de fps ignora o limite do launcher, o que passou em simulador. A 1.6.24 só rodou no jogo real em um PC: Windows, versão da Steam, Ryzen 7 9800X3D e RTX 5090. O que o mod faz em outros PCs (placas de vídeo antigas, menos memória, menos núcleos) só foi testado em simulador, com um pequeno programa no lugar do jogo. Conte como foi em [Issues](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/issues).

## Linux e Steam Deck

> [!CAUTION]
> **Ninguém rodou este pacote com o jogo real no Linux ainda.** No GE-Proton 11-19, com a versão 1.6.21 e um pequeno programa de teste no lugar do jogo, a DLL carregou, todos os 79.660 itens de shader do jogo foram preparados sem nenhum recusado, e o limitador segurou 200 fps. Esse teste usou vídeo por software, não uma placa de vídeo. As mudanças seguintes só passaram por um teste menor do mesmo tipo. As mudanças no código do próprio jogo (carga do mapa, limpeza de memória, PhysX, distância dos objetos) não puderam ser testadas ali. Conte como foi em [Issues](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/issues).

1. Feche o jogo. No Steam Deck, mude para o Modo Desktop.
2. Na Steam, clique no jogo com o botão direito e escolha **Propriedades > Compatibilidade**, depois **Proton 11** ou **GE-Proton 11**.
3. Em **Geral > Opções de inicialização**, cole:
   ```
   WINEDLLOVERRIDES="dinput8,dxgi,d3d11=n,b" %command%
   ```
4. Escolha **Gerenciar > Ver arquivos locais** e abra `Binaries/Win32`. Se `dinput8.dll`, `d3d11.dll` ou `dxgi.dll` já estiverem ali, guarde uma cópia antes.
5. Extraia tudo do zip de Linux em `Binaries/Win32`.
6. Deixe o **DirectX 11 ligado** no launcher.
7. Desligue qualquer outro limitador de fps, inclusive o do Steam Deck e o do MangoHud.
8. Abra o jogo e espere os shaders.

- **Driver de vídeo:** o DXVK 3 pede Mesa 25.0 ou mais novo na AMD, 25.1 na Intel e 575.51.02 na NVIDIA ([lista do DXVK](https://github.com/doitsujin/dxvk/wiki/Driver-support)).
- **Tela do Steam Deck:** use `VrrMargin=0` e `FpsCap=60` (90 no modelo OLED) no `ArkhamSmooth.ini`.
- **Distância dos objetos:** o pacote de Linux vem com `ObjectDistance=100`, a distância do próprio jogo, para poupar placas de vídeo mais fracas. O de Windows usa 150.
- **O jogo não abre:** apague `d3d11.dll` e `dxgi.dll`. O jogo passa a usar os do próprio Proton, sem a preparação dos shaders.
- **Desinstalar:** como no Windows, e tire a opção de inicialização.

## Funciona com o Advanced Launcher

O ArkhamSmooth é compatível com o [Advanced Launcher](https://www.nexusmods.com/batmanarkhamcity/mods/406), de Neato ([código](https://github.com/neatodev/CityLauncher)), e os dois são usados juntos no PC de teste. Escolha as opções gráficas no launcher normalmente.

Estas são as opções que o ArkhamSmooth define no lugar do launcher. Mude-as em `ArkhamSmooth.ini`:

| Opção | Com o ArkhamSmooth | Em `ArkhamSmooth.ini` |
|---|---|---|
| DirectX 11 | Ligado | `DX11` |
| VSync | Desligado. Sem G-Sync ou FreeSync, use 1 se a imagem aparecer cortada | `VSync` |
| Limite de fps | O limitador do ArkhamSmooth substitui o do jogo: 5% abaixo dos Hz do monitor, no máximo 200. O limite do launcher é ignorado, a não ser que `FpsCap=0` desligue este limitador | `FpsCap`, `VrrMargin` |
| Suavização do mouse | Desligada | `DirectMouse` |
| Memória para texturas | 2047 MB, o máximo que o jogo aceita, e menos em placas com pouca memória | `PoolSize` |
| Distância de detalhe de personagens, efeitos, marcas e destroços | Aumentada | `[Override:SystemSettings]` |
| Distância em que objetos e prédios aparecem | 150% da do jogo no Windows, sem mudança no Linux | `ObjectDistance` |
| Intervalo da limpeza de memória | 300 s | `[Override:Engine.Engine]` |

## O que ele faz

- Prepara todos os shaders do jogo antes da primeira partida e monta as combinações novas em segundo plano.
- Lê os arquivos do jogo para a RAM com antecedência.
- Limita o fps com precisão e iguala o intervalo entre os quadros.
- Acelera os avisos entre as threads do jogo.
- Carrega o mapa em fatias menores por quadro, para a carga não ocupar um quadro inteiro.
- Divide entre várias threads a busca que o jogo faz ao limpar a memória.
- Com o PhysX ligado, encurta as travadas ao entrar em uma área nova.
- Mostra objetos e prédios de mais longe, para menos deles surgirem de repente.
- Adapta-se ao PC: placa de vídeo, memória, núcleos do processador e limite de fps.
- Evita as pausas causadas por controles desconectados e pela procura repetida de arquivos que não existem.

Ele muda o jogo só na memória, nunca os arquivos no disco. Se um trecho do código do jogo não for o esperado, aquela mudança fica desligada.

Ele não elimina todos os engasgos. No PC de teste (4K, MSAA 4x, PhysX desligado, `OwnCores=1`), com limite de 200 fps, um minuto inteiro atravessando o mapa deu:

| Versão | Fps médio | Saltos curtos no minuto |
|---|---|---|
| 1.6.22, objetos na distância do jogo | 199,7 | 13 a 21 |
| 1.6.24, `ObjectDistance=150` | 197,0, com o pior segundo em 155 | 17 |

As versões antigas tinham cerca de 60 saltos. A queda de fps provavelmente vem dos objetos mais distantes, que dão mais trabalho à placa de vídeo. `ObjectDistance=100` desliga essa mudança. O PhysX também baixa o fps em cenas pesadas.

## Se algo der errado

- **Um objeto pisca:** `AsyncPipelines=0`
- **O jogo congela:** `FpsCap=120`. Se ainda congelar, `FastEvents=0`
- **Áreas aparecem atrasadas:** `LoadSliceUs=0`
- **O jogo fecha sozinho:** tente `GcThreads=0`, depois `PhysXFix=0`, `LoadSliceUs=0` e `ObjectDistance=100`
- **Fps baixo ou irregular:** confira se nenhum outro limitador está ligado, tente `ObjectDistance=100` e tente desligar o PhysX no launcher
- **Preparar os shaders de novo:** apague `ArkhamSmooth\precompile.txt`

O `ArkhamSmooth.log` lista os engasgos e o que acontecia em cada um. Ele contém caminhos de pastas, que podem incluir o seu nome de usuário do Windows, então confira antes de compartilhar. Se a pasta do jogo não aceitar gravação, ele vai para `%LOCALAPPDATA%\ArkhamSmooth`.

**Desinstalar:** apague a pasta `ArkhamSmooth`, `ArkhamSmooth.ini`, `ArkhamSmooth.log`, `README-LEIAME.txt`, `dinput8.dll`, `d3d11.dll`, `dxgi.dll` e `d3d9.dll`, e devolva os arquivos guardados no passo 2.

## Compilar

`src/build.sh` gera a `dinput8.dll` e o preparador de shaders com o mingw-w64 (i686). `d3d11.dll` e `dxgi.dll` são o DXVK 3.2.1 com [este patch](third-party/dxvk/dxvk-3.2.1-async.patch), compilado em 32 bits conforme as instruções do próprio DXVK. O `test-gcmark.cpp` precisa de uma captura do código do jogo e o `test-physxids.cpp`, de uma cópia do PhysX, e nenhum dos dois está incluído.

## Créditos e aviso legal

Este é um projeto de fã, não oficial. Não tem ligação com a Warner Bros., a Rocksteady ou a DC, nem aprovação delas. Batman: Arkham City e a arte da capa pertencem aos seus donos. Nenhum arquivo do jogo está incluído, e é preciso ter a sua própria cópia do jogo.

O [DXVK](https://github.com/doitsujin/dxvk) é de Philip Rebohle e colaboradores, sob a [licença zlib](third-party/dxvk/LICENSE). A `d3d11.dll` e a `dxgi.dll` daqui são versões modificadas, então não envie problemas delas ao DXVK.
