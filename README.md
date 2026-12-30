# AC1 RTX

Path tracing con RTX Remix per **Assassin's Creed (2008, Director's Cut, versione GOG 1.02, DX9)**, con materiali PBR
generati in locale, parallax, luci, nebbia d'orizzonte e un editor in gioco per materiali e vegetazione.

Il repository contiene solo codice, strumenti e workflow: nessuna texture o asset del gioco. Le mappe PBR si
generano dalla propria copia del gioco con il workflow ComfyUI (cartella [`workflow/`](workflow/)).

## Componenti

| Cartella | Contenuto |
|---|---|
| `mod/` | `AC1RTX.asi` (x86, caricato dall'ASI loader): geometria statica, personaggi, clutter, luci, materiali PBR, HUD, vegetazione via Remix API |
| `tools/` | Pipeline PBR (`pbr_batch.py`, `pbr_pack.py`), piante (`plants_*.py`, `tools/blender/`), vegetazione, deploy e test |
| `workflow/` | Workflow ComfyUI per le mappe PBR e i custom node del progetto |
| `config/rtx.conf` | Impostazioni Remix usate (nebbia d'orizzonte, atmosfera, DLSS) |
| `docs/` | Note tecniche e stato del progetto (`docs/progress.md`) |

Il runtime Remix modificato (editor materiali / vegetazione, nebbia d'orizzonte, blend del terreno, estensioni
dell'API) è nel fork [manusabba97/dxvk-remix](https://github.com/manusabba97/dxvk-remix/tree/ac1-rtx), branch `ac1-rtx`.

## Requisiti

- Assassin's Creed Director's Cut 1.02 (GOG), un ASI loader (es. Ultimate ASI Loader)
- GPU NVIDIA RTX
- Visual Studio 2022 (C++ x86 e x64) per compilare mod e runtime
- Il fork di `dxvk-remix` (runtime + bridge) compilato
- MinHook: `build.bat` lo prende da `Vibe-Reverse-Engineering\rtx_remix_tools\dx\remix-comp-proxy\deps\minhook`
  (cartella accanto a questa)
- Per i materiali: ComfyUI in locale, Python 3 con numpy, Pillow, opencv; Blender 5.x per le piante

## Compilazione e installazione

```bat
mod\build.bat deploy
```

Compila `mod\build\AC1RTX.asi` e lo copia in `<gioco>\scripts\` (il percorso del gioco è in `build.bat`).
Il runtime si installa con `tools\deploy_remix.ps1 -Target "<cartella del gioco>" -Windowed`.
Copiare `config\rtx.conf` nella cartella del gioco e `mod\AC1RTX.ini` in `<gioco>\scripts\`, poi correggere nel file
ini i percorsi (`Folder` della sezione `[PBR]`, `ScreenshotDir`, `ShaderDumpDir`).

### Alternativa sperimentale con Remix Plus

Per provare il gioco con il bridge x86 di [Remix Plus](https://github.com/RemixPlus/remix-plus)
si può compilare la mod con gli header dello stesso commit del runtime. La prova a Masyaf ha usato
`aedf244c83591584de6b690da08ad55373b1c732` (API 1.26), MinHook 1.3.4 e l'eseguibile DX9 di Steam
(MD5 `8e72c3333743780e43bc2c34bbf625f9`) sotto Proton. I due bridge hanno interfacce diverse.
Ricompilare la mod quando si cambia runtime e tenere insieme client e server della stessa build.

```bat
set "REMIX_INC=C:\src\remix-plus\public\include"
set "MINHOOK=C:\src\minhook"
mod\build.bat
```

1. Installare il pacchetto Remix Plus per giochi a 32 bit accanto all'eseguibile DX9.
   Impostare `exposeRemixApi = True` in `.trex\bridge.conf`.
2. Copiare l'ASI appena compilato e l'ini in `scripts\`. Correggere i percorsi come sopra.
   Per provare senza materiali esterni impostare `Enable=0`, `Dump=0` ed `ExportVegetation=0` in `[PBR]`.
3. Copiare `config\rtx.conf` nella cartella del gioco. Mantenere `rtx.useVertexCapture = False`
   e `[HUD] Enable=1`. Controllare il menu dell'Animus, la mappa e i comandi in gioco.

Su questo bridge la mod usa un triangolo fuori schermo per far partire Remix prima dell'interfaccia.
Il tasto I per la LUT e le funzioni specifiche del fork `ac1-rtx` richiedono il runtime originale.

Se durante i caricamenti il cielo di Remix copre lo sfondo dell’Animus, si può provare
`OriginalLoadingScreens=1` in `[HUD]` con `Enable=1`. Su Remix Plus la mod disattiva il ray tracing
con un livello di configurazione temporaneo e lo rimuove al termine del caricamento. Il primo
passaggio può richiedere la compilazione di altri shader. L’opzione è disattivata per impostazione
predefinita e non ha effetto sul runtime originale.

### Ridurre il lavoro sui personaggi nascosti

L'opzione sperimentale `CullHiddenSkinned=1` in `[Visibility]` evita di inviare a Remix i personaggi
distanti che risultano interamente coperti da superfici statiche opache. La mod considera insieme le parti
dello stesso oggetto e ricontrolla la copertura ad ogni fotogramma. Mantiene i personaggi vicini, quelli
che sono interamente fuori dall'inquadratura e quelli di cui non conosce tutti i limiti.

L'opzione è disattivata di default. Anche un personaggio nascosto può proiettare un'ombra o apparire in
un riflesso. Per confrontare le due modalità, cambiare solo questa voce, riavviare il gioco e confrontare
`instances` e `frame` in `AC1RTX.log` con la stessa inquadratura nella biblioteca di Masyaf dopo il caricamento.
In una scena poco affollata la mod salta il controllo.

Il test geometrico è indipendente dal gioco. Si può compilare dalla radice con
`cl /nologo /EHsc /std:c++17 tools\test_occlusion.cpp` ed eseguire con `test_occlusion.exe`.

### Ridurre le chiamate al bridge

Le tre opzioni seguenti sono sperimentali e disattivate per impostazione predefinita. Con `StaticMeshes=1`,
abilitarle una alla volta in `scripts/AC1RTX.ini` e riavviare il gioco.

- In `[Geometry]`, `RetainedPlacements=1` conserva le istanze opache semplici finché restano in scena.
  Richiede le funzioni opzionali di Remix Plus 1.26. In loro assenza resta attivo il percorso normale.
- Nella stessa sezione, `BatchSkinned=1` raggruppa le superfici dello stesso personaggio con la stessa
  modalità di disegno. Mantiene i singoli materiali e rispetta il limite di 256 indici per gruppo.
  Se `CullHiddenSkinned=1`, può preparare un gruppo nascosto ogni quattro fotogrammi senza disegnarlo.
- In `[Visibility]`, `ReuseDistantPoses=1` richiede `BatchSkinned=1` e `CullHiddenSkinned=1`.
  Oltre i 16 metri, confronta lo spostamento dei volumi delle ossa con l'ultima posa inviata.
  Se lo spostamento resta entro la tolleranza, riutilizza la posa per pochi fotogrammi.
  Disattivare questa voce se i movimenti in lontananza risultano irregolari.

Per verificare le liste di istanze e i gruppi senza il gioco, compilare `tools/test_retained.cpp` e
`tools/test_batch.cpp` come il test geometrico, separatamente e con le asserzioni attive.
Controllare anche in gioco l'ingresso e l'uscita dalla biblioteca, le svolte e le schermate dell'Animus.

## Tasti in gioco

| Tasto | Funzione |
|---|---|
| M | Editor (materiali PBR / vegetazione) |
| L | Blend degli strati del terreno per altezza |
| I | Color grading del gioco (LUT) sopra Remix |
| F7 | Vegetazione originale / vegetazione aggiunta |
| F8 | Nasconde i vetri (diagnostica) |
| F9 | Viste di debug delle normal |
| P | Screenshot |

## Materiali PBR

1. Con `[PBR] Dump=1` la mod salva le texture del livello in `<pbr>\dump`.
2. `tools\pbr_batch.py` le passa al workflow ComfyUI (vedi [`workflow/README.md`](workflow/README.md)).
3. `tools\pbr_pack.py` comprime le mappe (`.ac1t`, BC3/BC5) che la mod carica.

## Vegetazione

- Piante ricostruite in Blender (`tools/blender/plant_builder.py`) da foto di riferimento.
- `tools/veg_painted_pack.py` le prepara per l'editor; in gioco: M → Vegetazione (pennello, gomma, selezione,
  sposta, scala, rotazione, elimina, annulla). Le piante si salvano in `<pbr>\vegetation\painted\placed.txt`.

## Licenza

Codice della mod e strumenti: vedi [`LICENSE`](LICENSE). Assassin's Creed è un marchio di Ubisoft; questo progetto
non è affiliato a Ubisoft né a NVIDIA.
