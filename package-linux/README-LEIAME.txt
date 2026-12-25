ArkhamSmooth 1.6.21 for Linux (Proton) - unofficial fan project / projeto de fa, nao oficial
https://github.com/Vevo999/ArkhamCitySmooth---Shader-Stutter-and-Traversal-Stutter-Fix

=== ENGLISH ===

NOT YET TESTED WITH THE REAL GAME ON LINUX. It was tested in GE-Proton 11-19
with a small test program in place of the game. Please report how it runs.

INSTALL
1. Close the game. On the Steam Deck, switch to Desktop Mode.
2. In Steam: right-click the game > Properties > Compatibility, and choose
   Proton 11 or GE-Proton 11.
3. Under General > Launch Options, paste this line:
   WINEDLLOVERRIDES="dinput8,dxgi,d3d11=n,b" %command%
4. Right-click the game > Manage > Browse local files, and open Binaries/Win32.
   If dinput8.dll, d3d11.dll or dxgi.dll already exist there, copy them
   somewhere safe first.
5. Extract everything in this zip into Binaries/Win32.
6. Keep DirectX 11 on in the launcher.
7. Turn off every other fps limiter: the Steam Deck frame limit, MangoHud, others.
8. Open the game. The first time, a window prepares all shaders. WAIT until it
   finishes; the game opens by itself.

IF THE GAME DOES NOT OPEN
Delete d3d11.dll and dxgi.dll: the game then uses Proton's own, without the
shader preparation. If it still does not open, uninstall.

UNINSTALL
Remove the launch option. Delete the ArkhamSmooth folder, ArkhamSmooth.ini,
ArkhamSmooth.log, README-LEIAME.txt, dinput8.dll, d3d11.dll and dxgi.dll, then
put back the files you saved in step 4.

=== PORTUGUES ===

AINDA NAO TESTADO COM O JOGO REAL NO LINUX. Foi testado no GE-Proton 11-19 com
um pequeno programa de teste no lugar do jogo. Conte como ele roda.

INSTALAR
1. Feche o jogo. No Steam Deck, mude para o Modo Desktop.
2. Na Steam: botao direito no jogo > Propriedades > Compatibilidade, e escolha
   Proton 11 ou GE-Proton 11.
3. Em Geral > Opcoes de inicializacao, cole esta linha:
   WINEDLLOVERRIDES="dinput8,dxgi,d3d11=n,b" %command%
4. Botao direito no jogo > Gerenciar > Ver arquivos locais, e abra
   Binaries/Win32. Se ja existirem dinput8.dll, d3d11.dll ou dxgi.dll ali,
   guarde uma copia antes.
5. Extraia tudo deste zip em Binaries/Win32.
6. Deixe o DirectX 11 ligado no launcher.
7. Desligue qualquer outro limitador de fps: o do Steam Deck, MangoHud, outros.
8. Abra o jogo. Na primeira vez, uma janela prepara todos os shaders. ESPERE ela
   terminar; o jogo abre sozinho.

SE O JOGO NAO ABRIR
Apague d3d11.dll e dxgi.dll: o jogo passa a usar os do proprio Proton, sem a
preparacao dos shaders. Se ainda nao abrir, desinstale.

DESINSTALAR
Tire a opcao de inicializacao. Apague a pasta ArkhamSmooth, ArkhamSmooth.ini,
ArkhamSmooth.log, README-LEIAME.txt, dinput8.dll, d3d11.dll e dxgi.dll, e
devolva os arquivos guardados no passo 4.

---
d3d11.dll, dxgi.dll: MODIFIED DXVK 3.2.1 / DXVK 3.2.1 MODIFICADO.
DXVK: https://github.com/doitsujin/dxvk, license in / licenca em
ArkhamSmooth/DXVK-LICENSE.txt
