#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include <curl/curl.h>
#include <switch.h>

#include "gdrive.hpp"
#include "installer.hpp"
#include "qrcodegen.h"

namespace {

const char* CONFIG_PATH = "sdmc:/config/drivenx/config.json";
const char* TMP_DIR = "sdmc:/switch/drivenx/tmp";
const char* TMP_FILE = "sdmc:/switch/drivenx/tmp/download.tmp";
constexpr uint64_t FAT32_MAX_BYTES = 4294967295ULL; // 4 GiB - 1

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

void drawQrCode(const std::string& text) {
    uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(text.c_str(), temp, qr, qrcodegen_Ecc_LOW,
                              qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                              qrcodegen_Mask_AUTO, true)) {
        printf("  [Erro ao gerar QR Code]\n");
        return;
    }

    int size = qrcodegen_getSize(qr);
    int border = 2;
    for (int y = -border; y < size + border; y += 2) {
        printf("  \x1b[30;47m");
        for (int x = -border; x < size + border; ++x) {
            bool top = (x >= 0 && x < size && y >= 0 && y < size) ? qrcodegen_getModule(qr, x, y) : false;
            bool bot = (x >= 0 && x < size && (y + 1) >= 0 && (y + 1) < size) ? qrcodegen_getModule(qr, x, y + 1) : false;
            if (top && bot) printf("\xE2\x96\x88");
            else if (top && !bot) printf("\xE2\x96\x80");
            else if (!top && bot) printf("\xE2\x96\x84");
            else printf(" ");
        }
        printf("\x1b[0m\n");
    }
}

bool runGuidedSetup(GDriveClient& client, PadState& pad) {
    std::string client_id;
    std::string client_secret;
    std::string err_msg;

    while (appletMainLoop()) {
        consoleClear();
        printf("\x1b[1;36m================================================================================\x1b[0m\n");
        printf("\x1b[1;37m  DRIVENX v1.0  |  Configuracao Rapida (Modo Smart TV — QR Code Automatico)\x1b[0m\n");
        printf("\x1b[1;36m================================================================================\x1b[0m\n\n");
        printf("  \x1b[1;33mPASSO 1 — Crie seu acesso gratis no Google Cloud (pelo celular/PC, 2 min):\x1b[0m\n");
        printf("   1. Abra: \x1b[1;32mconsole.cloud.google.com\x1b[0m -> crie um projeto (ex: DriveNX)\n");
        printf("   2. Em \x1b[1;37mAPIs e Servicos -> Biblioteca\x1b[0m, ative a \x1b[1;32mGoogle Drive API\x1b[0m\n");
        printf("   3. Em \x1b[1;37mTela de permissao OAuth\x1b[0m (Externo), adicione seu e-mail em Usuarios de teste\n");
        printf("   4. Em \x1b[1;37mCredenciais -> Criar ID do cliente OAuth\x1b[0m:\n");
        printf("      Tipo: \x1b[1;32mTVs e dispositivos de entrada limitada\x1b[0m\n");
        printf("   5. Copie o \x1b[1;32mID do cliente\x1b[0m e a \x1b[1;32mChave secreta\x1b[0m.\n\n");
        printf("  ----------------------------------------------------------------------------\n");
        printf("   \x1b[1;36m[A]\x1b[0m Digitar ID do cliente e Chave secreta (gera QR Code automatico)\n");
        printf("   \x1b[1;31m[+]\x1b[0m Sair\n\n");
        if (!err_msg.empty()) {
            printf("  \x1b[1;31mAviso: %s\x1b[0m\n", err_msg.c_str());
        }
        consoleUpdate(nullptr);

        bool proceed = false;
        while (appletMainLoop()) {
            padUpdate(&pad);
            u64 kDown = padGetButtonsDown(&pad);
            if (kDown & HidNpadButton_Plus) return false;
            if (kDown & HidNpadButton_A) {
                if (!showKeyboard("Google Client ID", "Digite o ID do cliente OAuth (...apps.googleusercontent.com)", client_id)) {
                    continue;
                }
                if (!showKeyboard("Google Client Secret", "Digite a Chave secreta do cliente", client_secret)) {
                    continue;
                }
                proceed = true;
                break;
            }
        }
        if (!proceed) continue;

        consoleClear();
        printf("\n  Gerando QR Code e codigo de pareamento no Google...\n");
        consoleUpdate(nullptr);

        DeviceAuthSession sess;
        std::string derr;
        if (!client.startDeviceFlow(client_id, sess, derr)) {
            err_msg = derr;
            continue;
        }

        // Passo 2: QR Code + Codigo curto + Polling automatico (nao precisa digitar nada no Switch!)
        consoleClear();
        printf("\x1b[1;36m  PASSO 2 — Escaneie o QR Code no celular e digite o codigo abaixo:\x1b[0m\n\n");
        drawQrCode(sess.verification_url);
        printf("\n  URL   : \x1b[1;32m%s\x1b[0m\n", sess.verification_url.c_str());
        printf("  CODIGO: \x1b[1;33m%s\x1b[0m\n\n", sess.user_code.c_str());
        printf("  Aguardando voce clicar em 'Permitir' no celular (entra sozinho!)...\n");
        printf("  \x1b[1;33m[B]\x1b[0m Cancelar/Voltar   |   \x1b[1;31m[+]\x1b[0m Sair\n");
        consoleUpdate(nullptr);

        auto last_poll = std::chrono::steady_clock::now();
        int dots = 0;

        while (appletMainLoop()) {
            padUpdate(&pad);
            u64 kDown = padGetButtonsDown(&pad);
            if (kDown & HidNpadButton_Plus) return false;
            if (kDown & HidNpadButton_B) break;

            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_poll).count();
            if (elapsed >= sess.interval_sec) {
                last_poll = now;
                dots = (dots + 1) % 4;
                std::string perr;
                DevicePollResult pr = client.pollDeviceToken(client_id, client_secret, sess.device_code, perr);
                if (pr == DevicePollResult::SUCCESS) {
                    std::string serr;
                    client.saveConfig(CONFIG_PATH, serr);
                    return true;
                } else if (pr == DevicePollResult::FAILED) {
                    err_msg = perr;
                    break;
                } else {
                    printf("\r  Aguardando autorizacao no celular%.*s   ", dots, "...");
                    consoleUpdate(nullptr);
                }
            }
            svcSleepThread(50'000'000ULL); // 50 ms
        }
    }
    return false;
}

std::string buildBreadcrumb(const std::vector<FolderCrumb>& stack) {
    std::string out;
    for (const auto& c : stack) {
        if (!out.empty()) out += " / ";
        out += c.name;
    }
    return out.empty() ? "Meu Drive" : out;
}

void drawUI(const std::vector<FolderCrumb>& stack,
            const std::vector<DriveEntry>& entries,
            int selected,
            bool protect_configs,
            const std::string& status_msg) {
    consoleClear();
    printf("\x1b[1;36m================================================================================\x1b[0m\n");
    printf("\x1b[1;37m  DRIVENX v1.0  |  Google Drive -> Switch Universal Smart Installer\x1b[0m\n");
    printf("\x1b[1;36m================================================================================\x1b[0m\n");
    printf(" Pasta: \x1b[1;33m%s\x1b[0m\n", buildBreadcrumb(stack).c_str());
    printf(" Protecao configs/saves: %s\n",
           protect_configs ? "\x1b[1;32mATIVADA\x1b[0m (nao sobrescreve .ini/.toml/.sav)"
                           : "\x1b[1;31mDESATIVADA\x1b[0m (sobrescreve tudo)");
    printf("--------------------------------------------------------------------------------\n");

    const int visible_rows = 26;
    int start = 0;
    if (selected >= visible_rows) start = selected - visible_rows + 1;

    if (entries.empty()) {
        printf("\n  (Pasta vazia — jogue .zip, .nro, .nsp, .ovl, .nxtheme ou ROMs aqui!)\n");
    } else {
        for (int i = start; i < static_cast<int>(entries.size()) && i < start + visible_rows; ++i) {
            const auto& e = entries[i];
            std::string tag = fileKindTag(e.name, e.is_folder);
            std::string sz = e.is_folder ? "" : fmtSize(e.size);
            std::string display_name = e.name.size() > 54 ? e.name.substr(0, 51) + "..." : e.name;

            if (i == selected) {
                printf("\x1b[7m > %-5s %-54s %12s \x1b[0m\n", tag.c_str(), display_name.c_str(), sz.c_str());
            } else {
                const char* color = e.is_folder ? "\x1b[1;34m" :
                                    (tag == "[NSP]" || tag == "[ROM]") ? "\x1b[1;33m" :
                                    (tag != "[ARQ]") ? "\x1b[1;32m" : "\x1b[0;37m";
                printf("   %s%-5s\x1b[0m %-54s %12s\n", color, tag.c_str(), display_name.c_str(), sz.c_str());
            }
        }
    }

    std::string dest_preview = "-";
    if (!entries.empty() && !entries[selected].is_folder) {
        dest_preview = previewInstallTarget(entries[selected].name, entries[selected].size);
    }

    printf("\x1b[37;1H--------------------------------------------------------------------------------\n");
    printf(" Destino auto: \x1b[1;36m%s\x1b[0m\n", dest_preview.c_str());
    printf(" [A] Abrir/Baixar [B] Voltar [X] Atualizar [Y] Protecao [-] Trocar Conta [+] Sair\n");
    printf(" Status: \x1b[1;37m%s\x1b[0m", status_msg.c_str());
    consoleUpdate(nullptr);
}

} // namespace

int main(int argc, char* argv[]) {
    consoleInit(nullptr);
    socketInitializeDefault();
    curl_global_init(CURL_GLOBAL_DEFAULT);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    ensureDirectories("sdmc:/config/drivenx");
    ensureDirectories(TMP_DIR);

    GDriveClient client;
    std::string err;
    bool ready = false;

    printf("DRIVENX v1.0 — Iniciando...\n");
    consoleUpdate(nullptr);

    if (client.loadConfig(CONFIG_PATH, err) && client.authenticate(err)) {
        ready = true;
    } else {
        ready = runGuidedSetup(client, pad);
    }

    std::vector<FolderCrumb> stack = {{client.config().root_folder_id, "Meu Drive"}};
    bool protect_configs = true;
    std::vector<DriveEntry> entries;
    int selected = 0;
    std::string status = "Pronto.";

    auto reload = [&]() {
        status = "Carregando Google Drive...";
        drawUI(stack, entries, selected, protect_configs, status);
        std::string lerr;
        if (client.listFolder(stack.back().id, entries, lerr)) {
            selected = 0;
            status = std::to_string(entries.size()) + " item(ns) encontrados.";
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

            if (target.size > FAT32_MAX_BYTES) {
                status = "Arquivo > 4 GB (limite do SD FAT32). Divida ou compacte em partes menores.";
                drawUI(stack, entries, selected, protect_configs, status);
                continue;
            }

            consoleClear();
            printf("\x1b[1;36m=== BAIXANDO DO GOOGLE DRIVE ===\x1b[0m\n\n");
            printf(" Arquivo: %s (%s)\n", target.name.c_str(), fmtSize(target.size).c_str());
            printf(" Destino: %s\n", previewInstallTarget(target.name, target.size).c_str());
            printf(" Conectando...\n");
            consoleUpdate(nullptr);

            std::string derr;
            bool ok = client.downloadFile(
                target.id,
                TMP_FILE,
                target.size,
                [&](uint64_t dl, uint64_t tot, double speed) {
                    int pct = (tot > 0) ? static_cast<int>((dl * 100) / tot) : 0;
                    printf("\r Progresso: %3d%%  (%s / %s)  %.2f MB/s   ",
                           pct, fmtSize(dl).c_str(), fmtSize(tot).c_str(), speed);
                    consoleUpdate(nullptr);
                },
                derr);

            if (!ok) {
                status = "Falha no download: " + derr;
                drawUI(stack, entries, selected, protect_configs, status);
                continue;
            }

            printf("\n\n\x1b[1;32mDownload concluido!\x1b[0m Instalando no destino certo...\n");
            consoleUpdate(nullptr);

            InstallReport rep;
            std::string ierr;
            bool iok = installFileSmart(
                TMP_FILE,
                target.name,
                target.size,
                protect_configs,
                [&](int cur, int tot, const std::string& fname) {
                    std::string short_f = fname.size() > 44 ? "..." + fname.substr(fname.size() - 41) : fname;
                    printf("\r Extraindo %d/%d: %-44s", cur, tot, short_f.c_str());
                    consoleUpdate(nullptr);
                },
                rep,
                ierr);

            if (iok) {
                status = "OK -> " + rep.target_path + (rep.note.empty() ? "" : " (" + rep.note + ")");
            } else {
                remove(TMP_FILE);
                status = "Erro na instalacao: " + ierr;
            }
            drawUI(stack, entries, selected, protect_configs, status);
        }
    }

    curl_global_cleanup();
    socketExit();
    consoleExit(nullptr);
    return 0;
}
