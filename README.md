# DriveNX

**Native Nintendo Switch (Atmosphère) homebrew client for Google Drive** featuring a **720p Material 3 Google Drive HUD**, **Phone QR Code Setup (zero typing on Switch)**, **1-click Switch Save Backup (`ZR`)**, **direct FFmpeg video streaming (any format)**, and a **Universal Smart Installer** for ports, homebrews, overlays, themes, Switch packages, and emulator ROMs — no PC, USB cable, or external server required.

---

## Features

- **Phone QR Code Setup (Zero Typing on Switch):**
  - DriveNX hosts a temporary local setup page on your Wi-Fi (`http://<Switch-IP>:8080`) and displays a **QR Code** on the Switch screen.
  - Scan it with your phone (same Wi-Fi), paste your Google Cloud **Desktop app** Client ID & Secret, tap **Sign in with Google**, and paste the resulting `http://127.0.0.1/?code=...` URL back — the phone sends everything straight to the Switch automatically!
  - Saves a permanent `refresh_token` locally to `sdmc:/config/drivenx/config.json`.
- **Authentic 720p Google Drive HUD:**
  - Crisp 1280×720 Material 3 light interface rendered directly on the Switch framebuffer using the native Nintendo Switch system font (`PlSharedFontType_Standard`), with sidebar navigation, SD free-space meter, high-resolution QR Code login, and progress modals.
- **1-Click Switch Save Backup (`ZR`):**
  - Press **`ZR`** to automatically create a **`Switch Saves Backup`** folder in your Google Drive root (or reuse the existing folder on subsequent runs for fast incremental updates).
  - Enumerates all user account saves (`FsSaveDataSpaceId_User`), resolves real game titles, zips each save into `<GameName>_<TitleID>.zip`, and uploads/updates them directly in place.
- **Direct Video Streaming (`[VID]` — Any Format via FFmpeg 7):**
  - Press **`A`** on any video file (`.mp4`, `.mkv`, `.avi`, `.mov`, `.webm`, `.flv`, `.ts`, `.m4v`, `.wmv`, `.ogv`, `.mpg`, `.3gp`, `.m2ts`) to stream it directly from Google Drive without downloading to the SD card — **works even for videos larger than 4 GB on FAT32 SD cards**.
  - Uses a custom `libcurl` `AVIOContext` with 1 MB range caching + HTTP `Range` seek, 3-thread FFmpeg decoding (H.264, H.265/HEVC, VP8/VP9, AV1 via `dav1d`, AAC, MP3, Opus, AC3, FLAC), 720p aspect-preserving playback, 48 kHz stereo `audout` audio, and an auto-hiding player HUD (`A` Play/Pause, `←/→` ±10s, `L/R` ±60s, `Y` toggle HUD, `B` exit).
- **Direct Streaming Downloads to SD:**
  - Streams files directly from Google Drive to `sdmc:/switch/drivenx/tmp/` with a 256 KB write buffer so large archives never exhaust the Switch's 4 GB RAM.
  - Automatic FAT32 4 GiB single-file limit check before downloading.
- **Universal Smart Installer:**
  - Automatically recognizes file types and routes them to the right folder on your SD card, with a live destination preview on the bottom bar.
- **Config & Save Protection (`Y` to toggle):**
  - Enabled by default when extracting `.zip` archives: skips overwriting existing `.sav`, `.toml`, `.ini`, `.cfg`, and `.json` files so updates never wipe your saves or tweaks.
  - Automatically ignores `__MACOSX/` and `._*` macOS metadata files and deletes the temporary `.zip` after extraction.

---

## Universal Smart Installer — Auto-Routing Table

| File Type | Automatic Destination on SD | Behavior |
| :--- | :--- | :--- |
| **`.zip`** (ports, mods, SD packs) | `sdmc:/`, `sdmc:/switch/`, or `sdmc:/switch/<zip_name>/` | Inspects the ZIP structure: extracts to `sdmc:/` if it contains `switch/`, `atmosphere/`, `config/`, `SaltySD/`, `bootloader/`, `roms/`, or `themes/`; extracts to `sdmc:/switch/` if it contains a single port folder with a `.nro`; otherwise creates `sdmc:/switch/<zip_name>/`. |
| **`.nro`** (homebrews, stores, port updates) | Existing folder in `sdmc:/switch/*/` or `sdmc:/switch/<name>/` | Scans `sdmc:/switch/*/` for an existing `.nro` with the same filename and **updates it in place**; creates a new folder if it doesn't exist yet. |
| **`.ovl`** (Tesla / Ultrahand overlays) | `sdmc:/switch/.overlays/` | Ready immediately in your overlay menu. |
| **`.nxtheme`** (Switch themes) | `sdmc:/themes/` | Ready to apply in NXThemesInstaller. |
| **`.nsp` / `.xci` / `.nsz` / `.xcz`** | `sdmc:/nsp/` | Saved cleanly for 1-click installation via DBI, Sphaira, or Tinfoil. |
| **PS2 / PSP** (`.iso`, `.chd`, `.cso`, `.pnach`) | `sdmc:/switch/nethersx2/games/` (`.chd` or `.iso` ≥ 900 MB) · `sdmc:/roms/psp/` (`.cso` or `.iso` < 900 MB) · `sdmc:/switch/nethersx2/cheats/` (`.pnach`) | Auto-sorted by emulator & size. |
| **Nintendo & Retro ROMs** | `sdmc:/roms/<system>/` | Supports `.rvz`/`.wbfs` (`wii`), `.gcm`/`.gcz` (`gc`), `.3ds`/`.cci` (`3ds`), `.nds` (`nds`), `.n64`/`.z64`/`.v64` (`n64`), `.gba` (`gba`), `.gb`/`.gbc` (`gbc`), `.sfc`/`.smc` (`snes`), `.nes` (`nes`), `.md`/`.gen` (`megadrive`). |
| **Zelda Recomp Mods** (`.o2r`, `.otr`) | `sdmc:/switch/mmask/mods/` or `sdmc:/switch/soh/mods/` | Routes *Majora's Mask* packs (`mm`/`majora`) to 2Ship and *OoT* packs to Ship of Harkinian. |
| **Other files** | `sdmc:/downloads/` | Safe fallback folder. |

---

## Installation & Setup

1. Copy `DriveNX.nro` to `sdmc:/switch/drivenx/DriveNX.nro`.
2. Launch **DriveNX** from the Homebrew Menu using **Title Override** (hold `R` while launching any game for full RAM access).
3. Follow the on-screen guide (one-time setup, ~2 minutes):
   - Open `https://console.cloud.google.com` and create a free project (e.g. `DriveNX`).
   - Go to **APIs & Services → Library** and enable **Google Drive API**.
   - Go to **Google Auth Platform → Audience** (*External*) → scroll to **Test users** → click **+ Add users** and add your Gmail address (without this step, Google returns `Error 403: access_denied`).
   - Go to **Google Auth Platform → Clients → + Create client** and select **Desktop app** (**do NOT select "TVs and Limited Input devices"** — Google blocks `drive.readonly` and `http://127.0.0.1` on TV clients with `Error 400: invalid_request`).
   - Copy the **Client ID** and **Client Secret**.
4. In DriveNX, scan the **QR Code** on screen with your phone (connected to the same Wi-Fi), paste your **Desktop app Client ID & Secret**, tap **Open Google Sign-In → Allow**, copy the `http://127.0.0.1/?code=...` URL from the address bar, and tap **Send to Switch**. DriveNX connects immediately and opens your Google Drive!

---

## Controls

| Button | Action |
| :--- | :--- |
| `Up / Down` | Navigate folders and files |
| `A` | Open folder / Stream video (`[VID]`) / Download & Smart Install selected file |
| `B` | Go to parent folder (or exit video player / cancel backup) |
| `X` | Refresh current Google Drive folder |
| `Y` | Toggle config/save protection (`.ini`, `.toml`, `.sav`, `.cfg`, `.json`) |
| `ZR` | **1-Click Backup of all Switch saves** to `Switch Saves Backup/` on Google Drive |
| `-` (Minus) | Re-run QR Code setup / switch Google account |
| `+` (Plus) | Exit |

### Video Player Controls (during streaming)

| Button | Action |
| :--- | :--- |
| `A` | Play / Pause |
| `Left / Right` | Seek -10s / +10s |
| `L / R` | Seek -60s / +60s |
| `Y` | Show / hide player HUD (auto-hides after 4s) |
| `B` / `+` | Stop streaming and return to Drive browser |

---

## Privacy & Security

- `DriveNX.nro` contains **no hardcoded credentials, tokens, or personal paths**.
- Each user authenticates with their own Google Cloud OAuth client and stores tokens locally on their SD card (`sdmc:/config/drivenx/config.json`).
- Requests `drive.readonly` (to browse and stream/download your files) and `drive.file` (exclusively to create and update files inside `Switch Saves Backup/` created by DriveNX).

---

## Building from Source

Requires **devkitPro** (`devkitA64`, `libnx`, `switch-tools`, `switch-curl`, `switch-jansson`, `switch-zlib`, `switch-mbedtls`, `switch-ffmpeg`):

```bash
make -j$(nproc)
```

Also check out the sister project for Dropbox: **[DropNX](https://github.com/ryusarto/DROPNX)**.
