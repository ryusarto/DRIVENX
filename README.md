# DriveNX v1.0

Homebrew nativo para Nintendo Switch (Atmosphère) que conecta direto ao **Google Drive** (via **OAuth 2.0 Device Flow / modo Smart TV com QR Code automático**) e baixa/instala ports, homebrews, overlays, temas, pacotes e ROMs direto nos lugares certos do SD — sem PC e sem cabo USB.

## Login Modo Smart TV (QR Code automático)
1. Copie `DriveNX.nro` para `sdmc:/switch/drivenx/DriveNX.nro`.
2. Abra o **DriveNX** no Switch (segurando `R` em cima de um jogo para Full RAM).
3. Siga o guia na tela para criar sua credencial grátis no Google Cloud (*TVs e dispositivos de entrada limitada*).
4. Escaneie o **QR Code** no celular, digite o código curto e clique em **Permitir** — o Switch detecta sozinho em segundos e já abre o seu Google Drive!

## Smart Installer Universal (destinos automáticos)
| Tipo de arquivo | Destino automático no SD |
| :--- | :--- |
| `.zip` | Auto-detecta raiz (`sdmc:/`), pasta de port (`sdmc:/switch/`) ou cria `sdmc:/switch/<nome>/` (protegendo `.sav`/`.ini`/`.toml`) |
| `.nro` | Atualiza na pasta existente em `sdmc:/switch/*/` ou cria `sdmc:/switch/<nome>/` |
| `.ovl` | `sdmc:/switch/.overlays/` |
| `.nxtheme` | `sdmc:/themes/` |
| `.nsp` / `.xci` / `.nsz` / `.xcz` | `sdmc:/nsp/` (pronto para instalar via DBI / Sphaira / Tinfoil) |
| `.iso` / `.chd` / `.cso` / `.rvz` / `.nds` / `.3ds` / `.gba` / `.n64` / `.pnach` / `.o2r` | Pastas certas de cada emulador/port (`nethersx2/games`, `roms/psp`, `roms/wii`, `roms/nds`, `roms/gba`, etc.) |
