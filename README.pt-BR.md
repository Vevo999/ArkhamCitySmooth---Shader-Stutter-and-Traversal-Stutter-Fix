<p align="center"><img src="docs/cover.jpg" alt="ArkhamSmooth, correção de engasgos para Batman: Arkham City GOTY"></p>

[English](README.md) | **Português**

# ArkhamSmooth

Uma DLL que reduz os engasgos do Batman: Arkham City GOTY no PC, feita para o modo DirectX 11 do jogo.

### [⬇ Baixar ArkhamSmooth.zip](https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix/raw/main/download/ArkhamSmooth.zip)

Versão 1.6.15, 9 MB

> [!WARNING]
> **Não use nenhum outro limitador de fps.** Desligue os limites do RivaTuner (RTSS), do painel da NVIDIA ou da AMD e de qualquer outro programa. O ArkhamSmooth tem o próprio limitador, e dois juntos brigam: com o RivaTuner ativo ao mesmo tempo, a média caiu de 199 fps para 165 e depois para perto de 100.

> [!IMPORTANT]
> **Espere os shaders na primeira vez.** Uma janela prepara todos os shaders antes de o jogo abrir. Deixe terminar, e o jogo abre sozinho. Levou 6 minutos em um Ryzen 7 9800X3D com RTX 5090, e em outros PCs varia. Ela aparece de novo depois de atualizar o driver de vídeo.

## Instalar

1. Feche o jogo. Na Steam, clique nele com o botão direito e escolha **Gerenciar > Ver arquivos locais**.
2. Abra `Binaries\Win32`. Se `dinput8.dll`, `d3d11.dll`, `dxgi.dll` ou `d3d9.dll` já estiverem ali, guarde uma cópia antes.
3. Extraia tudo do zip em `Binaries\Win32`.
4. Deixe o **DirectX 11 ligado** no launcher.
5. Desligue qualquer outro limitador de fps.
6. Abra o jogo e espere os shaders.

É preciso ter Windows de 64 bits e um driver de vídeo [compatível com o DXVK](https://github.com/doitsujin/dxvk/wiki/Driver-support). Testado só na versão da Steam, em um PC (Ryzen 7 9800X3D, RTX 5090).

## Funciona com o Advanced Launcher

O ArkhamSmooth é compatível com o [Advanced Launcher](https://www.nexusmods.com/batmanarkhamcity/mods/406), de Neato ([código](https://github.com/neatodev/CityLauncher)), e os dois são usados juntos no PC de teste. Escolha as opções gráficas no launcher normalmente.

Estas são as opções que o ArkhamSmooth define no lugar do launcher. Mude-as em `ArkhamSmooth.ini`:

| Opção | Com o ArkhamSmooth | Em `ArkhamSmooth.ini` |
|---|---|---|
| DirectX 11 | Ligado | `DX11` |
| VSync | Desligado. Sem G-Sync ou FreeSync, use 1 se a imagem aparecer cortada | `VSync` |
| Limite de fps | O limitador do ArkhamSmooth substitui o do jogo: 5% abaixo dos Hz do monitor, no máximo 200. Um limite menor no launcher é respeitado | `FpsCap`, `VrrMargin` |
| Suavização do mouse | Desligada | `DirectMouse` |
| Memória para texturas | 2047 MB, o máximo que o jogo aceita | `PoolSize` |
| Distância de detalhe de personagens, efeitos, marcas e destroços | Aumentada | `[Override:SystemSettings]` |
| Intervalo da limpeza de memória | 300 s | `[Override:Engine.Engine]` |

## O que ele faz

- Prepara todos os shaders do jogo antes da primeira partida e monta as combinações novas em segundo plano.
- Lê os arquivos do jogo para a RAM com antecedência.
- Limita o fps com precisão e iguala o intervalo entre os quadros.
- Acelera os avisos entre as threads do jogo.
- Evita as pausas causadas por controles desconectados e pela procura repetida de arquivos que não existem.

Nenhum arquivo do jogo é alterado no disco. Ele não elimina todos os engasgos: ao atravessar o mapa no PC de teste (versão 1.6.11, 4K, MSAA 4x), o fps ficou em 199 com limite de 200, mas restaram saltos curtos, de 8 a 15 ms, cerca de 60 por minuto. Muitos vêm da limpeza de memória do próprio jogo.

## Se algo der errado

- **Um objeto pisca:** `AsyncPipelines=0`
- **O jogo congela:** `FpsCap=120`. Se ainda congelar, `FastEvents=0`
- **Fps baixo ou irregular:** confira se nenhum outro limitador está ligado
- **Preparar os shaders de novo:** apague `ArkhamSmooth\precompile.txt`

O `ArkhamSmooth.log` lista os engasgos e o que acontecia em cada um. Ele contém caminhos de pastas, que podem incluir o seu nome de usuário do Windows, então confira antes de compartilhar.

**Desinstalar:** apague a pasta `ArkhamSmooth`, `ArkhamSmooth.ini`, `ArkhamSmooth.log`, `README-LEIAME.txt`, `dinput8.dll`, `d3d11.dll`, `dxgi.dll` e `d3d9.dll`, e devolva os arquivos guardados no passo 2.

## Compilar

`src/build.sh` gera a `dinput8.dll` e o preparador de shaders com o mingw-w64 (i686). `d3d11.dll` e `dxgi.dll` são o DXVK 3.2.1 com [este patch](third-party/dxvk/dxvk-3.2.1-async.patch), compilado em 32 bits conforme as instruções do próprio DXVK. O `src/test-gcmark.cpp` precisa de uma captura do código do jogo, que não está incluída.

## Créditos e aviso legal

Este é um projeto de fã, não oficial. Não tem ligação com a Warner Bros., a Rocksteady ou a DC, nem aprovação delas. Batman: Arkham City e a arte da capa pertencem aos seus donos. Nenhum arquivo do jogo está incluído, e é preciso ter a sua própria cópia do jogo.

O [DXVK](https://github.com/doitsujin/dxvk) é de Philip Rebohle e colaboradores, sob a [licença zlib](third-party/dxvk/LICENSE). A `d3d11.dll` e a `dxgi.dll` daqui são versões modificadas, então não envie problemas delas ao DXVK.
