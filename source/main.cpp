#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <sys/statvfs.h>
#include <vector>

#include <curl/curl.h>
#include <switch.h>

#include "gdrive.hpp"
#include "gfx.h"
#include "home_installer.hpp"
#include "installer.hpp"
#include "qrcodegen.h"
#include "rar_extract.hpp"
#include "save_backup.hpp"
#include "self_update.hpp"
#include "video_player.hpp"
#include "zip_extract.h"
#include "web_setup.hpp"

namespace {

const char* CONFIG_PATH = "sdmc:/config/drivenx/config.json";
const char* TMP_DIR = "sdmc:/switch/drivenx/tmp";
const char* TMP_FILE = "sdmc:/switch/drivenx/tmp/download.tmp";
const char* APP_CUR_VER = "2.0.0";
const char* GITHUB_REPO = "ryusarto/DRIVENX";
constexpr uint64_t FAT32_MAX_BYTES = 4294967295ULL; // 4 GiB - 1
constexpr int VISIBLE_ROWS = 9;
SelfUpdateInfo g_self_update;
std::string g_self_nro_path = "sdmc:/switch/drivenx/DriveNX.nro";

// Authentic Google Drive Material 3 Light Palette
inline uint32_t GD_BG()        { return gfx_rgb(248, 250, 253); } // #F8FAFD canvas/sidebar
inline uint32_t GD_SURFACE()   { return gfx_rgb(255, 255, 255); } // #FFFFFF file table card
inline uint32_t GD_PILL_BG()   { return gfx_rgb(233, 238, 246); } // #E9EEF6 search/breadcrumb bar
inline uint32_t GD_SEL_BG()    { return gfx_rgb(194, 231, 255); } // #C2E7FF Material 3 selected pill/row
inline uint32_t GD_SEL_TEXT()  { return gfx_rgb(0, 29, 53);     } // #001D35 on-primary-container
inline uint32_t GD_BLUE()      { return gfx_rgb(11, 87, 208);   } // #0B57D0 Google Drive primary blue
inline uint32_t GD_GREEN()     { return gfx_rgb(20, 108, 46);   } // #146C2E Google green
inline uint32_t GD_RED()       { return gfx_rgb(179, 38, 30);   } // #B3261E Google red
inline uint32_t GD_AMBER()     { return gfx_rgb(227, 116, 0);   } // #E37400 archive/rom accent
inline uint32_t GD_TEXT()      { return gfx_rgb(31, 31, 31);    } // #1F1F1F primary text
inline uint32_t GD_MUTED()     { return gfx_rgb(94, 99, 104);   } // #5E6368 secondary text
inline uint32_t GD_BORDER()    { return gfx_rgb(224, 227, 231); } // #E0E3E7 divider
inline uint32_t GD_OVERLAY()   { return gfx_rgba(15, 23, 42, 160); }

struct FolderCrumb {
    std::string id;
    std::string name;
};

std::string fmtSize(uint64_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 3) {
        v /= 1024.0;
        u++;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(u == 0 ? 0 : 1) << v << " " << units[u];
    return oss.str();
}

uint64_t getSdFreeBytes() {
    struct statvfs st;
    if (statvfs("sdmc:/", &st) != 0) return 0;
    return static_cast<uint64_t>(st.f_bavail) * static_cast<uint64_t>(st.f_frsize);
}

bool showKeyboard(const char* header, const char* guide, std::string& out_text) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header);
    swkbdConfigSetGuideText(&kbd, guide);
    swkbdConfigSetStringLenMax(&kbd, 160);

    char buf[161] = {0};
    Result rc = swkbdShow(&kbd, buf, sizeof(buf));
    swkbdClose(&kbd);
    if (R_SUCCEEDED(rc) && buf[0] != '\0') {
        out_text = buf;
        while (!out_text.empty() && (out_text.front() == ' ' || out_text.front() == '\n')) out_text.erase(out_text.begin());
        while (!out_text.empty() && (out_text.back() == ' ' || out_text.back() == '\n')) out_text.pop_back();
        return !out_text.empty();
    }
    return false;
}

void drawQrCodeGfx(const std::string& text, int cx, int cy, int max_px) {
    uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(text.c_str(), temp, qr, qrcodegen_Ecc_LOW,
                              qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                              qrcodegen_Mask_AUTO, true)) {
        gfx_text_centered(cx, cy, 18.0f, GD_RED(), "Erro ao gerar QR Code");
        return;
    }

    int size = qrcodegen_getSize(qr);
    int border = 3;
    int total_mod = size + border * 2;
    int cell = max_px / total_mod;
    if (cell < 3) cell = 3;
    int draw_w = total_mod * cell;
    int ox = cx - draw_w / 2;
    int oy = cy - draw_w / 2;

    gfx_rounded_rect(ox - 8, oy - 8, draw_w + 16, draw_w + 16, 12, GD_SURFACE());
    gfx_rounded_rect_outline(ox - 8, oy - 8, draw_w + 16, draw_w + 16, 12, 1, GD_BORDER());

    uint32_t black = gfx_rgb(0, 0, 0);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (qrcodegen_getModule(qr, x, y)) {
                gfx_rect(ox + (x + border) * cell, oy + (y + border) * cell, cell, cell, black);
            }
        }
    }
}

std::string buildBreadcrumb(const std::vector<FolderCrumb>& stack) {
    std::string out;
    for (const auto& c : stack) {
        if (!out.empty()) out += "  >  ";
        out += c.name;
    }
    return out.empty() ? "Meu Drive" : out;
}

void drawDriveChrome(const std::string& breadcrumb, bool protect_configs) {
    gfx_clear(GD_BG());

    // Left Sidebar (Google Drive)
    int sb_w = 236;
    gfx_icon_drive_triangle(24, 18, 30);
    gfx_text(64, 20, 23.0f, GD_TEXT(), "DriveNX");

    // Elevated "+ Atualizar" pill button (classic Google Drive "+ New" button)
    gfx_rounded_rect(20, 72, 166, 48, 16, GD_SURFACE());
    gfx_rounded_rect_outline(20, 72, 166, 48, 16, 1, GD_BORDER());
    gfx_icon_refresh(38, 86, 20, GD_BLUE());
    gfx_text(70, 86, 17.0f, GD_TEXT(), "Atualizar [X]");

    // Active nav item: Meu Drive
    gfx_rounded_rect(14, 138, sb_w - 28, 38, 19, GD_SEL_BG());
    gfx_icon_folder(32, 148, 18, GD_SEL_TEXT());
    gfx_text(62, 148, 16.0f, GD_SEL_TEXT(), "Meu Drive");

    // Protection status pill in sidebar
    gfx_rounded_rect(14, 186, sb_w - 28, 38, 19, GD_BG());
    gfx_circle(40, 205, 6, protect_configs ? GD_GREEN() : GD_RED());
    gfx_text(58, 196, 15.0f, GD_MUTED(), protect_configs ? "Proteção: ON [Y]" : "Proteção: OFF [Y]");

    // Account switch item
    gfx_text(32, 240, 15.0f, GD_MUTED(), "[-] Trocar Conta");

    // One-click Save Backup button (creates/reuses "Switch Saves Backup")
    gfx_rounded_rect(18, 286, sb_w - 36, 44, 22, GD_BLUE());
    gfx_text_centered(18 + (sb_w - 36) / 2, 299, 15.0f, GD_SURFACE(), "[ZR] Backup Saves");

    // SD Storage meter at bottom of sidebar (authentic Google Drive storage widget)
    gfx_hline(20, 560, sb_w - 40, GD_BORDER());
    gfx_text(24, 578, 15.0f, GD_TEXT(), "Armazenamento SD");
    std::string free_s = fmtSize(getSdFreeBytes()) + " livre";
    gfx_text(24, 602, 14.0f, GD_MUTED(), free_s.c_str());
    gfx_rounded_rect(24, 628, sb_w - 48, 6, 3, GD_PILL_BG());
    gfx_rounded_rect(24, 628, (sb_w - 48) * 65 / 100, 6, 3, GD_BLUE());

    // Top Pill Search / Breadcrumb Bar
    int main_x = sb_w + 12;
    int main_w = GFX_W - main_x - 24;
    gfx_rounded_rect(main_x, 14, main_w, 46, 23, GD_PILL_BG());
    gfx_text_clipped(main_x + 22, 27, main_w - 190, 17.0f, GD_TEXT(), breadcrumb.c_str());
    gfx_text(main_x + main_w - 150, 28, 15.0f, GD_MUTED(), "Google Drive");
}

void drawUI(const std::vector<FolderCrumb>& stack,
            const std::vector<DriveEntry>& entries,
            int selected,
            bool protect_configs,
            const std::string& status_msg) {
    gfx_begin_frame();
    drawDriveChrome(buildBreadcrumb(stack), protect_configs);

    int main_x = 248;
    int main_w = GFX_W - main_x - 24;
    int card_y = 74;
    int card_h = 566;

    // White Rounded File Card (Google Drive main surface)
    gfx_rounded_rect(main_x, card_y, main_w, card_h, 16, GD_SURFACE());
    gfx_rounded_rect_outline(main_x, card_y, main_w, card_h, 16, 1, GD_BORDER());

    // Column Headers
    gfx_text(main_x + 62, card_y + 16, 15.0f, GD_MUTED(), "Nome");
    gfx_text(main_x + main_w - 250, card_y + 16, 15.0f, GD_MUTED(), "Tipo");
    gfx_text(main_x + main_w - 130, card_y + 16, 15.0f, GD_MUTED(), "Tamanho");
    gfx_hline(main_x + 16, card_y + 44, main_w - 32, GD_BORDER());

    int start = 0;
    if (selected >= VISIBLE_ROWS) start = selected - VISIBLE_ROWS + 1;

    if (entries.empty()) {
        gfx_text_centered(main_x + main_w / 2, card_y + card_h / 2 - 12, 18.0f, GD_MUTED(),
                          "Pasta vazia — adicione .zip, .nro, .ovl, .nxtheme ou arquivos no Google Drive.");
    } else {
        int row_h = 54;
        for (int i = start; i < static_cast<int>(entries.size()) && i < start + VISIBLE_ROWS; ++i) {
            int r = i - start;
            int ry = card_y + 52 + r * row_h;
            const auto& e = entries[i];
            bool sel = (i == selected);
            std::string tag = isVideoFile(e.name) ? "[VID]" : fileKindTag(e.name, e.is_folder);
            std::string sz = e.is_folder ? "—" : fmtSize(e.size);

            if (sel) {
                gfx_rounded_rect(main_x + 10, ry, main_w - 20, row_h - 4, 10, GD_SEL_BG());
            } else if (r > 0) {
                gfx_hline(main_x + 20, ry - 2, main_w - 40, GD_BORDER());
            }

            // Icon
            if (e.is_folder) {
                gfx_icon_folder(main_x + 24, ry + 14, 22, GD_MUTED());
            } else {
                bool is_arch = (tag == "[ZIP]");
                uint32_t ic = (tag == "[NSP]" || tag == "[ROM]") ? GD_AMBER()
                            : (tag != "[ARQ]") ? GD_BLUE() : GD_MUTED();
                gfx_icon_file(main_x + 24, ry + 13, 24, ic, is_arch);
            }

            // Name
            gfx_text_clipped(main_x + 62, ry + 15, main_w - 330, 17.0f,
                             sel ? GD_SEL_TEXT() : GD_TEXT(), e.name.c_str());

            // Type pill
            gfx_rounded_rect(main_x + main_w - 255, ry + 13, 68, 24, 12, sel ? GD_SURFACE() : GD_PILL_BG());
            gfx_text_centered(main_x + main_w - 221, ry + 17, 13.0f, sel ? GD_BLUE() : GD_MUTED(), tag.c_str());

            // Size
            gfx_text(main_x + main_w - 130, ry + 16, 15.0f,
                     sel ? GD_SEL_TEXT() : GD_MUTED(), sz.c_str());
        }

        if (static_cast<int>(entries.size()) > VISIBLE_ROWS) {
            int track_h = card_h - 72;
            int thumb_h = std::max(28, (track_h * VISIBLE_ROWS) / static_cast<int>(entries.size()));
            int thumb_y = card_y + 54 + ((track_h - thumb_h) * start) / std::max(1, static_cast<int>(entries.size()) - VISIBLE_ROWS);
            gfx_rounded_rect(main_x + main_w - 8, thumb_y, 4, thumb_h, 2, GD_BLUE());
        }
    }

    // Bottom status & smart target bar
    std::string dest_preview = "-";
    if (!entries.empty() && !entries[selected].is_folder) {
        dest_preview = isVideoFile(entries[selected].name)
            ? "Streaming de vídeo direto (FFmpeg 720p)"
            : previewInstallTarget(entries[selected].name, entries[selected].size);
    }
    std::string bottom_left = "Destino auto: " + dest_preview + "   •   " + status_msg;
    gfx_text_clipped(main_x + 6, 654, main_w - 12, 15.0f, GD_BLUE(), bottom_left.c_str());
    gfx_text(main_x + 6, 682, 15.0f, GD_MUTED(),
             "[A] Abrir/Instalar  [B] Voltar  [X] Atualizar  [Y] Proteção  [ZR] Saves  [ZL] Update  [-] Conta  [+] Sair");

    gfx_end_frame();
}

void drawDriveModal(const std::string& title, const std::string& l1, const std::string& l2,
                    double pct, uint32_t accent, const std::string& hint) {
    gfx_begin_frame();
    drawDriveChrome("DriveNX", true);
    gfx_rect(0, 0, GFX_W, GFX_H, GD_OVERLAY());

    int mw = 680, mh = 248;
    int mx = (GFX_W - mw) / 2;
    int my = (GFX_H - mh) / 2;
    gfx_rounded_rect(mx, my, mw, mh, 18, GD_SURFACE());
    gfx_rounded_rect_outline(mx, my, mw, mh, 18, 2, accent);

    gfx_text_clipped(mx + 28, my + 24, mw - 56, 22.0f, GD_TEXT(), title.c_str());
    if (!l1.empty()) gfx_text_clipped(mx + 28, my + 66, mw - 56, 16.0f, GD_MUTED(), l1.c_str());
    if (!l2.empty()) gfx_text_clipped(mx + 28, my + 94, mw - 56, 15.0f, GD_MUTED(), l2.c_str());

    if (pct >= 0.0) {
        int bx = mx + 28, by = my + 140, bw = mw - 56, bh = 14;
        gfx_rounded_rect(bx, by, bw, bh, 7, GD_PILL_BG());
        int fill = static_cast<int>((bw * std::clamp(pct, 0.0, 100.0)) / 100.0);
        if (fill > 0) gfx_rounded_rect(bx, by, fill, bh, 7, accent);
    }

    if (!hint.empty()) gfx_text(mx + 28, my + mh - 40, 15.0f, GD_BLUE(), hint.c_str());
    gfx_end_frame();
}

bool runGuidedSetup(GDriveClient& client, PadState& pad) {
    PhoneSetupServer web;
    bool web_ok = web.start(8080);
    std::string err_msg;

    while (appletMainLoop()) {
        gfx_begin_frame();
        gfx_clear(GD_BG());

        int cw = 960, ch = 540;
        int cx = (GFX_W - cw) / 2, cy = (GFX_H - ch) / 2;
        gfx_rounded_rect(cx, cy, cw, ch, 20, GD_SURFACE());
        gfx_rounded_rect_outline(cx, cy, cw, ch, 20, 1, GD_BORDER());

        gfx_icon_drive_triangle(cx + 36, cy + 28, 34);
        gfx_text(cx + 82, cy + 30, 26.0f, GD_TEXT(), "DriveNX — Configurar pelo Celular (Zero Digitação)");
        gfx_hline(cx + 36, cy + 80, cw - 72, GD_BORDER());

        if (web_ok) {
            drawQrCodeGfx(web.url(), cx + 195, cy + 290, 270);
            gfx_text_centered(cx + 195, cy + 448, 16.0f, GD_BLUE(), web.url().c_str());
        } else {
            gfx_text(cx + 44, cy + 200, 17.0f, GD_RED(), "Wi-Fi desconectado! Conecte o Switch no Wi-Fi.");
        }

        int rx = cx + 375;
        gfx_text(rx, cy + 102, 18.0f, GD_BLUE(), "Configure tudo copiando e colando no celular:");
        gfx_text(rx, cy + 138, 16.0f, GD_TEXT(), "1. Aponte a câmera do celular para o QR Code ao lado");
        gfx_text(rx, cy + 166, 15.0f, GD_MUTED(), "   (mesmo Wi-Fi do Switch) ou digite o endereço azul.");
        gfx_text(rx, cy + 204, 16.0f, GD_TEXT(), "2. No Google Cloud: ative a Google Drive API e crie");
        gfx_text(rx, cy + 232, 15.0f, GD_MUTED(), "   um cliente tipo 'Aplicativo da Web' (URI na página).");
        gfx_text(rx, cy + 270, 16.0f, GD_TEXT(), "3. Em 'Público-alvo -> Usuários de teste', adicione");
        gfx_text(rx, cy + 298, 15.0f, GD_RED(), "   o SEU próprio Gmail (obrigatório p/ não dar Erro 403!).");
        gfx_text(rx, cy + 336, 16.0f, GD_TEXT(), "4. Cole Client ID + Secret no celular e entre — volta sozinho!");

        if (!err_msg.empty()) {
            gfx_rounded_rect(rx, cy + 376, 540, 46, 10, gfx_rgb(253, 237, 237));
            gfx_text_clipped(rx + 14, cy + 390, 512, 14.0f, GD_RED(), ("Aviso: " + err_msg).c_str());
        } else {
            gfx_text(rx, cy + 388, 16.0f, GD_GREEN(), "Aguardando envio do celular...");
        }

        gfx_rounded_rect(cx + cw - 176, cy + ch - 72, 140, 44, 22, GD_PILL_BG());
        gfx_text_centered(cx + cw - 106, cy + ch - 58, 16.0f, GD_TEXT(), "[+] Sair");
        gfx_end_frame();

        while (appletMainLoop()) {
            padUpdate(&pad);
            u64 kDown = padGetButtonsDown(&pad);
            if (kDown & HidNpadButton_Plus) {
                web.stop();
                return false;
            }
            PhoneSetupPayload payload;
            if (web_ok && web.poll(payload) && payload.received) {
                drawDriveModal("Conectando ao Google Drive...", "Trocando código por refresh_token permanente...", "", -1.0, GD_BLUE(), "");
                std::string oerr;
                if (client.exchangeAuthCode(payload.client_id, payload.client_secret, payload.auth_code, payload.redirect_uri, oerr)) {
                    std::string serr;
                    client.saveConfig(CONFIG_PATH, serr);
                    web.stop();
                    return true;
                } else {
                    err_msg = oerr;
                    break;
                }
            }
            svcSleepThread(30'000'000ULL);
        }
    }
    web.stop();
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc > 0 && argv[0] && argv[0][0] != '\0') g_self_nro_path = argv[0];

    romfsInit();
    gfx_init();
    static const SocketInitConfig sock_cfg = {
        .tcp_tx_buf_size     = 0x80000,   // 512 KB
        .tcp_rx_buf_size     = 0x100000,  // 1 MB
        .tcp_tx_buf_max_size = 0x100000,  // 1 MB
        .tcp_rx_buf_max_size = 0x400000,  // 4 MB (alta velocidade Wi-Fi 5 GHz)
        .udp_tx_buf_size     = 0x2400,
        .udp_rx_buf_size     = 0xA500,
        .sb_efficiency       = 8,
        .num_bsd_sessions    = 3,
        .bsd_service_type    = BsdServiceType_User,
    };
    socketInitialize(&sock_cfg);
    appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad);
    appletSetMediaPlaybackState(true);
    appletSetAutoSleepDisabled(true);
    curl_global_init(CURL_GLOBAL_DEFAULT);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    ensureDirectories("sdmc:/config/drivenx");
    ensureDirectories(TMP_DIR);

    GDriveClient client;
    std::string err;
    bool ready = false;

    drawDriveModal("Iniciando DriveNX v2.0...", "Verificando atualizações e conectando ao Google Drive...", "", -1.0, GD_BLUE(), "");
    checkGithubSelfUpdate(GITHUB_REPO, APP_CUR_VER, g_self_update);

    if (client.loadConfig(CONFIG_PATH, err) && client.authenticate(err)) {
        ready = true;
    } else {
        ready = runGuidedSetup(client, pad);
    }

    std::vector<FolderCrumb> stack = {{client.config().root_folder_id, "Meu Drive"}};
    bool protect_configs = true;
    std::vector<DriveEntry> entries;
    int selected = 0;
    std::string status = "Pronto";

    auto reload = [&]() {
        drawDriveModal("Carregando Google Drive...", buildBreadcrumb(stack), "", -1.0, GD_BLUE(), "");
        std::string lerr;
        if (client.listFolder(stack.back().id, entries, lerr)) {
            selected = 0;
            status = std::to_string(entries.size()) + " item(ns)";
        } else {
            status = "ERRO: " + lerr;
        }
        drawUI(stack, entries, selected, protect_configs, status);
    };

    if (ready) reload();

    while (appletMainLoop() && ready) {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);

        if (kDown & HidNpadButton_Plus) break;

        if (kDown & HidNpadButton_Minus) {
            if (runGuidedSetup(client, pad)) {
                stack = {{client.config().root_folder_id, "Meu Drive"}};
                reload();
            } else {
                drawUI(stack, entries, selected, protect_configs, status);
            }
            continue;
        }

        if (kDown & HidNpadButton_AnyDown) {
            if (!entries.empty()) {
                selected = (selected + 1) % static_cast<int>(entries.size());
                drawUI(stack, entries, selected, protect_configs, status);
            }
        } else if (kDown & HidNpadButton_AnyUp) {
            if (!entries.empty()) {
                selected = (selected - 1 + static_cast<int>(entries.size())) % static_cast<int>(entries.size());
                drawUI(stack, entries, selected, protect_configs, status);
            }
        } else if (kDown & HidNpadButton_X) {
            reload();
        } else if (kDown & HidNpadButton_Y) {
            protect_configs = !protect_configs;
            drawUI(stack, entries, selected, protect_configs, status);
        } else if (kDown & HidNpadButton_ZL) {
            drawDriveModal("Auto-Update DriveNX", "Verificando GitHub Releases...", "", -1.0, GD_BLUE(), "");
            checkGithubSelfUpdate(GITHUB_REPO, APP_CUR_VER, g_self_update);
            if (g_self_update.available) {
                std::string uerr;
                bool uok = applyGithubSelfUpdate(
                    g_self_update, g_self_nro_path,
                    [](uint64_t dl, uint64_t tot) {
                        double pct = (tot > 0) ? (static_cast<double>(dl) * 100.0 / tot) : 0.0;
                        drawDriveModal("Atualizando DriveNX...", "Baixando " + g_self_update.latest_version, g_self_nro_path, pct, GD_GREEN(), "");
                    }, uerr);
                status = uok ? ("Atualizado para " + g_self_update.latest_version + "! Feche (+) e reabra.") : ("Update erro: " + uerr);
            } else {
                status = std::string("DriveNX já está na última versão (v") + APP_CUR_VER + ").";
            }
            drawUI(stack, entries, selected, protect_configs, status);
        } else if (kDown & HidNpadButton_ZR) {
            drawDriveModal("Backup de Saves do Switch", "Verificando pasta 'Switch Saves Backup' no Google Drive...",
                           "Se já existir, será feito backup rápido atualizando os saves.", -1.0, GD_BLUE(), "");
            std::string backup_folder_id;
            std::string berr;
            if (!client.ensureFolder(client.config().root_folder_id, "Switch Saves Backup", backup_folder_id, berr)) {
                status = "Backup falhou: " + berr;
                drawUI(stack, entries, selected, protect_configs, status);
                continue;
            }
            SaveBackupStats stats;
            bool ok = runSwitchSavesBackup(
                TMP_DIR,
                [&](const std::string& zip_name, const std::string& local_zip, std::string& uerr) {
                    return client.uploadOrUpdateFile(backup_folder_id, zip_name, local_zip, uerr);
                },
                [&](int cur, int tot, const std::string& game, const std::string& stage) {
                    padUpdate(&pad);
                    if (padGetButtonsDown(&pad) & HidNpadButton_B) return false;
                    double pct = (tot > 0) ? (static_cast<double>(cur) * 100.0 / static_cast<double>(tot)) : 0.0;
                    drawDriveModal("Backup de Saves (" + std::to_string(cur) + "/" + std::to_string(tot) + ")",
                                   game, stage, pct, GD_BLUE(), "Aperte [B] para cancelar");
                    return true;
                },
                stats, berr);
            if (stats.cancelled) {
                status = "Backup cancelado (" + std::to_string(stats.uploaded_ok) + " saves enviados).";
                reload();
            } else if (ok) {
                status = "Backup concluido! " + std::to_string(stats.uploaded_ok) + " save(s) em 'Switch Saves Backup'.";
                reload();
            } else {
                status = "Erro no backup: " + berr;
                drawUI(stack, entries, selected, protect_configs, status);
            }
        } else if (kDown & HidNpadButton_B) {
            if (stack.size() > 1) {
                stack.pop_back();
                reload();
            }
        } else if (kDown & HidNpadButton_A) {
            if (entries.empty()) continue;
            const auto target = entries[selected];

            if (target.is_folder) {
                stack.push_back({target.id, target.name});
                reload();
                continue;
            }

            if (isVideoFile(target.name)) {
                std::string verr;
                std::string stream_url = client.buildStreamUrl(target.id);
                if (!playVideoStream(stream_url, client.config().access_token, target.size, target.name, pad, verr)) {
                    status = "Streaming erro: " + verr;
                } else {
                    status = "Streaming encerrado: " + target.name;
                }
                drawUI(stack, entries, selected, protect_configs, status);
                continue;
            }

            // Arquivos > 4 GB agora sao divididos automaticamente em partes de 2 GB no FAT32!

            drawDriveModal("Baixando do Google Drive...", target.name,
                           "Destino: " + previewInstallTarget(target.name, target.size), 0.0, GD_BLUE(), "");

            u64 last_tick = 0;
            std::string derr;
            bool ok = client.downloadFile(
                target.id,
                TMP_FILE,
                target.size,
                [&](uint64_t dl, uint64_t tot, double speed) {
                    u64 now = armGetSystemTick();
                    if (armTicksToNs(now - last_tick) < 160000000ULL && dl < tot) return;
                    last_tick = now;
                    double pct = (tot > 0) ? (static_cast<double>(dl) * 100.0 / static_cast<double>(tot)) : 0.0;
                    std::ostringstream oss;
                    oss << std::fixed << std::setprecision(1) << pct << "%   •   "
                        << fmtSize(dl) << " / " << fmtSize(tot) << "   •   "
                        << std::setprecision(2) << speed << " MB/s";
                    drawDriveModal("Baixando do Google Drive...", target.name, oss.str(), pct, GD_BLUE(), "");
                },
                derr);

            if (!ok) {
                status = "Falha no download: " + derr;
                drawUI(stack, entries, selected, protect_configs, status);
                continue;
            }

            bool is_zip = has_extension_ci(target.name.c_str(), ".zip");
            bool is_rar = has_extension_ci(target.name.c_str(), ".rar");
            bool is_nsp = has_extension_ci(target.name.c_str(), ".nsp");

            if (is_zip || is_rar) {
                struct ExtCtx { PadState* pad; u64 last_tick; };
                ExtCtx ectx{ &pad, 0 };
                ZipExtractResult xres = {};
                char xerr[256] = {0};
                auto prog_cb = [](uint32_t cur, uint32_t tot, const char* fn, void* ud) -> bool {
                    auto* c = static_cast<ExtCtx*>(ud);
                    padUpdate(c->pad);
                    if ((padGetButtonsDown(c->pad) | padGetButtons(c->pad)) & HidNpadButton_B) return false;
                    u64 now = armGetSystemTick();
                    if (armTicksToNs(now - c->last_tick) < 140000000ULL && cur < tot) return true;
                    c->last_tick = now;
                    double pct = (tot > 0) ? (static_cast<double>(cur) * 100.0 / tot) : 0.0;
                    drawDriveModal("Extraindo para o cartão SD...",
                                   "Arquivo " + std::to_string(cur) + " / " + std::to_string(tot),
                                   fn ? fn : "", pct, GD_GREEN(), "[B] Cancelar");
                    return true;
                };
                bool eok = is_rar
                    ? extract_switch_rar(TMP_FILE, target.name.c_str(), EXTRACT_MODE_AUTO, protect_configs, prog_cb, nullptr, &ectx, &xres, xerr, sizeof(xerr))
                    : extract_switch_zip(TMP_FILE, target.name.c_str(), EXTRACT_MODE_AUTO, protect_configs, prog_cb, nullptr, &ectx, &xres, xerr, sizeof(xerr));
                remove(TMP_FILE);
                if (!eok) {
                    status = std::string("Erro extração: ") + xerr;
                } else if (xres.extracted_nsp[0] != '\0') {
                    uint64_t tid = 0;
                    std::string nerr;
                    bool nok = installNspToHome(xres.extracted_nsp, [&](int st, int tt, const std::string& lb) {
                        double pct = (tt > 0) ? (static_cast<double>(st) * 100.0 / tt) : 0.0;
                        drawDriveModal("Instalando NSP na Home...", lb, "", pct, GD_BLUE(), "");
                    }, tid, nerr);
                    if (nok) {
                        remove(xres.extracted_nsp);
                        status = "Pronto na Home! (" + std::string(xres.target_dir) + ")";
                    } else {
                        status = "Extraído, mas erro NSP: " + nerr;
                    }
                } else if (xres.extracted_nro[0] != '\0') {
                    uint64_t tid = 0;
                    std::string fname, ferr;
                    bool fok = installNroForwarderToHome(xres.extracted_nro, [&](int st, int tt, const std::string& lb) {
                        double pct = (tt > 0) ? (static_cast<double>(st) * 100.0 / tt) : 0.0;
                        drawDriveModal("Criando ícone na Home...", lb, "", pct, GD_BLUE(), "");
                    }, fname, tid, ferr);
                    status = fok ? ("Pronto na Home: " + fname) : ("Extraído em " + std::string(xres.target_dir));
                } else {
                    status = "Extraído em " + std::string(xres.target_dir) + " (" + std::to_string(xres.files_extracted) + " arqs)";
                }
            } else if (is_nsp) {
                uint64_t tid = 0;
                std::string nerr;
                bool nok = installNspToHome(TMP_FILE, [&](int st, int tt, const std::string& lb) {
                    double pct = (tt > 0) ? (static_cast<double>(st) * 100.0 / tt) : 0.0;
                    drawDriveModal("Instalando NSP na Home...", lb, "", pct, GD_BLUE(), "");
                }, tid, nerr);
                remove(TMP_FILE);
                status = nok ? ("Instalado na Home: " + target.name) : ("Erro NSP: " + nerr);
            } else {
                u64 ext_tick = 0;
                InstallReport rep;
                std::string ierr;
                bool iok = installFileSmart(
                    TMP_FILE, target.name, target.size, protect_configs,
                    [&](int cur, int tot, const std::string& fname) {
                        u64 now = armGetSystemTick();
                        if (armTicksToNs(now - ext_tick) < 120000000ULL && cur < tot) return;
                        ext_tick = now;
                        double pct = (tot > 0) ? (static_cast<double>(cur) * 100.0 / static_cast<double>(tot)) : 0.0;
                        drawDriveModal("Instalando no cartão SD...",
                                       "Arquivo " + std::to_string(cur) + " / " + std::to_string(tot),
                                       fname, pct, GD_GREEN(), "");
                    }, rep, ierr);

                if (iok) {
                    if (has_extension_ci(rep.target_path.c_str(), ".nro")) {
                        uint64_t tid = 0;
                        std::string fname, ferr;
                        bool fok = installNroForwarderToHome(rep.target_path, [&](int st, int tt, const std::string& lb) {
                            double pct = (tt > 0) ? (static_cast<double>(st) * 100.0 / tt) : 0.0;
                            drawDriveModal("Criando ícone na Home...", lb, "", pct, GD_BLUE(), "");
                        }, fname, tid, ferr);
                        status = fok ? ("Pronto na Home: " + fname) : ("OK -> " + rep.target_path);
                    } else {
                        status = "OK -> " + rep.target_path + (rep.note.empty() ? "" : " (" + rep.note + ")");
                    }
                } else {
                    remove(TMP_FILE);
                    status = "Erro na instalação: " + ierr;
                }
            }
            drawUI(stack, entries, selected, protect_configs, status);
        }
        svcSleepThread(16000000ULL);
    }

    curl_global_cleanup();
    appletSetAutoSleepDisabled(false);
    appletSetMediaPlaybackState(false);
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    socketExit();
    gfx_exit();
    romfsExit();
    return 0;
}
