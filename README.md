# DriveNX

**Native Nintendo Switch (Atmosphère) homebrew client for Google Drive** featuring a **Smart TV-style QR Code login (OAuth 2.0 Device Code Flow)** and a **Universal Smart Installer** for ports, homebrews, overlays, themes, Switch packages, and emulator ROMs — no PC, USB cable, or external server required.

---

## Features

- **Smart TV-Style QR Code Login (Automatic Approval):**
  - Uses Google's official **OAuth 2.0 Device Code Flow** (the same flow used by YouTube/Netflix on Smart TVs).
  - DriveNX displays a **QR Code** and a short pairing code on your Switch screen.
  - Scan it with your phone, enter the short code, and tap **Allow** — **the Switch automatically detects approval in seconds and logs right into your Google Drive** without typing any token back on the console!
  - Saves a permanent `refresh_token` locally to `sdmc:/config/drivenx/config.json`.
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
   - Go to **OAuth consent screen** (*External*) and add your Google email under **Test users**.
   - Go to **Credentials → Create Credentials → OAuth client ID** and select **TVs and Limited Input devices**.
   - Copy the **Client ID** and **Client Secret**.
4. Press `A` in DriveNX, enter your **Client ID** and **Client Secret**, scan the **QR Code** with your phone, enter the short pairing code, and tap **Allow**. DriveNX automatically detects the approval and opens your Google Drive!

---

## Controls

| Button | Action |
| :--- | :--- |
| `Up / Down` | Navigate folders and files |
| `A` | Open folder / Download & Smart Install selected file |
| `B` | Go to parent folder |
| `X` | Refresh current Google Drive folder |
| `Y` | Toggle config/save protection (`.ini`, `.toml`, `.sav`, `.cfg`, `.json`) |
| `-` (Minus) | Re-run QR Code setup / switch Google account |
| `+` (Plus) | Exit |

---

## Privacy & Security

- `DriveNX.nro` contains **no hardcoded credentials, tokens, or personal paths**.
- Each user authenticates with their own Google Cloud OAuth client and stores tokens locally on their SD card (`sdmc:/config/drivenx/config.json`).
- Only read-only scope (`drive.readonly`) is requested — DriveNX never modifies or deletes files in your Google Drive.

---

## Building from Source

Requires **devkitPro** (`devkitA64`, `libnx`, `switch-tools`, `switch-curl`, `switch-jansson`, `switch-zlib`, `switch-mbedtls`):

```bash
make -j$(nproc)
```

Also check out the sister project for Dropbox: **[DropNX](https://github.com/ryusarto/DROPNX)**.
