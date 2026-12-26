// Written next to the DLL as ArkhamSmooth.ini when that file does not exist.
static const char kDefaultIni[] = R"INI(; ArkhamSmooth - correcao de engasgos para Batman: Arkham City GOTY
; Apague este arquivo para voltar aos valores padrao.

[Main]
; 1 = usa o DirectX 11 do jogo, 0 = usa o DirectX 9
DX11=1
; Quem desenha: auto = o DXVK desta pasta, ou o DirectX do Windows quando a placa de video ou o
; driver nao tem o que o DXVK exige. Tambem aceita dxvk e windows
Renderer=auto
; Prepara todos os shaders antes do jogo abrir, na primeira vez e depois de
; atualizar o driver de video
Precompile=1
; Monta em segundo plano as combinacoes de shaders que so aparecem durante o jogo.
; O objeto surge alguns quadros depois, em vez de o jogo travar
AsyncPipelines=1
; Le os arquivos do jogo para a memoria RAM em segundo plano
Prefetch=1
; Limite da leitura antecipada, em MB (nunca passa de metade da RAM livre)
PrefetchMaxMB=16000
; Reaproveita blocos grandes de memoria em vez de pedir e devolver ao Windows
MemoryCache=1
MemoryCacheMB=128
; Evita a pausa de procurar controles desconectados
GamepadFix=1
; Impede o jogo de se prender a poucos nucleos do processador e, em processadores com dois
; grupos de nucleos, prefere o grupo com mais cache
AffinityFix=1
; Limite maximo de fps, com ritmo preciso. Vale o do launcher se for menor. O jogo
; congelou em uma partida a uns 200 fps, sem causa provada: se voltar a congelar, use 120.
; 0 = deixa o limitador do proprio jogo. O limite e fixo e nao muda sozinho
FpsCap=200
; O limite tambem fica esta porcentagem abaixo dos Hz do monitor, para o G-Sync ou
; FreeSync nunca sair da faixa. 0 = ignora o monitor. Com o VSync ligado nao se aplica
VrrMargin=5
; Iguala o intervalo entre os quadros na saida para a tela, segurando 30% de um quadro no
; maximo (1,5 ms a 200 fps). Com limite abaixo de 115 fps fica desligado, para nao atrasar
EvenFrames=1
; 0 = VSync do jogo sempre desligado, 1 = vale a opcao do launcher
VSync=0
; Desliga a suavizacao do mouse, que mistura o movimento de varios quadros e atrasa a
; camera. Nao muda a imagem nem a sensibilidade escolhida no jogo
DirectMouse=1
; Troca de avisos entre as threads do jogo sem passar pelo Windows, para encurtar a
; limpeza de memoria que o jogo faz ao atravessar o mapa
FastEvents=1
; Reserva um nucleo do processador para cada uma das tres threads que seguram o quadro.
; O resto do jogo e o driver usam os outros. So vale com 6 nucleos ou mais
OwnCores=0
; Divide entre esta quantidade de threads a busca que o jogo faz ao limpar a memoria.
; Muda um endereco do jogo na memoria, nunca o arquivo. Nesta versao a busca do jogo
; roda depois e confere o resultado; se nao for igual, a nova se desliga. Usa no maximo
; metade dos processadores, e com menos de 4 fica desligada. 0 = desliga
GcThreads=4
; Tempo maximo por quadro para o jogo carregar o mapa, em microssegundos, a 200 fps. Com
; menos fps ele cresce junto com o quadro, ate os 6000 do jogo, que foram pensados para
; 60 fps. Muda so a memoria. 0 = desliga
LoadSliceUs=2000
; Distancia em que objetos e predios detalhados aparecem, em porcentagem da distancia do
; jogo. Mais longe pesa mais na placa de video. Muda so a memoria. 100 = como no jogo
ObjectDistance=150
; Grava ArkhamSmooth.log com os engasgos e a causa provavel de cada um
Log=1

; Tudo abaixo substitui valores do BmEngine.ini na memoria, sem alterar os arquivos.
; Resolucao, MSAA, sombras, PhysX e as demais opcoes graficas ficam com
; o launcher. Aqui estao so os valores ligados aos engasgos.

; Memoria de video para texturas, em MB. 2047 e o maior valor que cabe na conta do
; jogo, que e de 32 bits: 16384 estoura e vira 0, e 0 deixou as texturas borradas. Com
; menos de 4 GB de video ou 8 GB de RAM o valor baixa sozinho
[Override:TextureStreaming]
PoolSize=2047

; Menos objetos surgindo de repente: personagens e efeitos usam o modelo detalhado por
; mais tempo, e marcas e pedacos de cenario continuam visiveis ate o dobro da distancia
[Override:SystemSettings]
SkeletalMeshLODBias=-1
ParticleLODBias=-1
DecalCullDistanceScale=2.000000
FractureCullDistanceScale=2.000000

; Intervalo da limpeza periodica de memoria, em segundos
[Override:Engine.Engine]
TimeBetweenPurgingPendingKillObjects=300
)INI";
