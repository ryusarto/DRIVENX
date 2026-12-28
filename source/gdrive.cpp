#include "gdrive.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>
#include <jansson.h>

namespace {

constexpr uint64_t kFat32SplitThreshold = 4290000000ULL;
constexpr uint64_t kSplitPartBytes      = 0x80000000ULL; // 2 GiB por parte (seguro no FAT32)

void removeFileOrSplitDir(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        for (int i = 0; i < 64; ++i) {
            char p[560];
            snprintf(p, sizeof(p), "%s/%02d", path.c_str(), i);
            if (unlink(p) != 0) break;
        }
        rmdir(path.c_str());
    } else {
        remove(path.c_str());
    }
}

size_t writeToString(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(static_cast<char*>(ptr), size * nmemb);
    return size * nmemb;
}

struct FileDownloadCtx {
    FILE* fp = nullptr;
    char* io_buf = nullptr;
    size_t io_buf_sz = 0;
    bool is_split = false;
    std::string split_dir;
    int part_idx = 0;
    uint64_t part_written = 0;
    uint64_t downloaded = 0;
    uint64_t total = 0;
    std::chrono::steady_clock::time_point start_time;
    std::chrono::steady_clock::time_point last_ui;
    ProgressCallback on_progress;
};

size_t writeToFile(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<FileDownloadCtx*>(userdata);
    size_t bytes = size * nmemb;
    size_t written = 0;

    if (!ctx->is_split) {
        written = fwrite(ptr, 1, bytes, ctx->fp);
    } else {
        const auto* p = static_cast<const uint8_t*>(ptr);
        size_t rem = bytes;
        while (rem > 0) {
            if (ctx->part_written >= kSplitPartBytes) {
                if (ctx->fp) { fflush(ctx->fp); fclose(ctx->fp); ctx->fp = nullptr; }
                ctx->part_idx++;
                ctx->part_written = 0;
                char ppath[560];
                snprintf(ppath, sizeof(ppath), "%s/%02d", ctx->split_dir.c_str(), ctx->part_idx);
                ctx->fp = fopen(ppath, "wb");
                if (!ctx->fp) return 0;
                if (ctx->io_buf) setvbuf(ctx->fp, ctx->io_buf, _IOFBF, ctx->io_buf_sz);
            }
            uint64_t room = kSplitPartBytes - ctx->part_written;
            size_t chunk = (rem < room) ? rem : static_cast<size_t>(room);
            if (fwrite(p, 1, chunk, ctx->fp) != chunk) return 0;
            ctx->part_written += chunk;
            p += chunk;
            rem -= chunk;
            written += chunk;
        }
    }
    ctx->downloaded += written;

    auto now = std::chrono::steady_clock::now();
    auto elapsed_ui = std::chrono::duration_cast<std::chrono::milliseconds>(now - ctx->last_ui).count();
    if (ctx->on_progress && elapsed_ui >= 200) {
        double secs = std::chrono::duration<double>(now - ctx->start_time).count();
        double speed = secs > 0.05 ? (ctx->downloaded / (1024.0 * 1024.0)) / secs : 0.0;
        ctx->on_progress(ctx->downloaded, ctx->total, speed);
        ctx->last_ui = now;
    }
    return written;
}

std::string urlEncode(const std::string& value) {
    CURL* c = curl_easy_init();
    if (!c) return value;
    char* esc = curl_easy_escape(c, value.c_str(), static_cast<int>(value.size()));
    std::string out = esc ? esc : value;
    if (esc) curl_free(esc);
    curl_easy_cleanup(c);
    return out;
}

} // namespace

bool GDriveClient::loadConfig(const std::string& config_path, std::string& error_out) {
    json_error_t jerr;
    json_t* root = json_load_file(config_path.c_str(), 0, &jerr);
    if (!root) {
        error_out = "config.json nao encontrado.";
        return false;
    }

    auto readStr = [&](const char* key, std::string& target) {
        json_t* val = json_object_get(root, key);
        if (val && json_is_string(val)) target = json_string_value(val);
    };

    readStr("client_id", cfg_.client_id);
    readStr("client_secret", cfg_.client_secret);
    readStr("refresh_token", cfg_.refresh_token);
    readStr("access_token", cfg_.access_token);
    readStr("root_folder_id", cfg_.root_folder_id);
    if (cfg_.root_folder_id.empty()) cfg_.root_folder_id = "root";

    json_decref(root);

    if (cfg_.access_token.empty() && (cfg_.refresh_token.empty() || cfg_.client_id.empty())) {
        error_out = "config.json incompleto.";
        return false;
    }
    return true;
}

bool GDriveClient::saveConfig(const std::string& config_path, std::string& error_out) const {
    json_t* root = json_object();
    json_object_set_new(root, "client_id", json_string(cfg_.client_id.c_str()));
    json_object_set_new(root, "client_secret", json_string(cfg_.client_secret.c_str()));
    json_object_set_new(root, "refresh_token", json_string(cfg_.refresh_token.c_str()));
    json_object_set_new(root, "access_token", json_string(""));
    json_object_set_new(root, "root_folder_id", json_string(cfg_.root_folder_id.c_str()));

    int rc = json_dump_file(root, config_path.c_str(), JSON_INDENT(2));
    json_decref(root);
    if (rc != 0) {
        error_out = "Falha ao salvar " + config_path;
        return false;
    }
    return true;
}

bool GDriveClient::startDeviceFlow(const std::string& client_id, DeviceAuthSession& session_out, std::string& error_out) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    std::string response;
    std::string post_fields = "client_id=" + urlEncode(client_id) +
                              "&scope=" + urlEncode("https://www.googleapis.com/auth/drive.readonly https://www.googleapis.com/auth/drive.file");

    curl_easy_setopt(curl, CURLOPT_URL, "https://oauth2.googleapis.com/device/code");
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code != 200) {
        error_out = "Google Device Flow HTTP " + std::to_string(http_code) + ": " + response.substr(0, 140);
        return false;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "JSON invalido do Google.";
        return false;
    }

    json_t* dc = json_object_get(root, "device_code");
    json_t* uc = json_object_get(root, "user_code");
    json_t* vu = json_object_get(root, "verification_url");
    json_t* iv = json_object_get(root, "interval");
    json_t* ex = json_object_get(root, "expires_in");

    if (!dc || !uc || !vu) {
        json_decref(root);
        error_out = "Campos ausentes no Device Flow.";
        return false;
    }

    session_out.device_code = json_string_value(dc);
    session_out.user_code = json_string_value(uc);
    session_out.verification_url = json_string_value(vu);
    if (iv && json_is_integer(iv)) session_out.interval_sec = static_cast<int>(json_integer_value(iv));
    if (ex && json_is_integer(ex)) session_out.expires_in = static_cast<int>(json_integer_value(ex));
    if (session_out.interval_sec < 3) session_out.interval_sec = 5;

    json_decref(root);
    return true;
}

DevicePollResult GDriveClient::pollDeviceToken(const std::string& client_id, const std::string& client_secret,
                                               const std::string& device_code, std::string& error_out) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return DevicePollResult::FAILED;
    }

    std::string response;
    std::string post_fields = "client_id=" + urlEncode(client_id) +
                              "&client_secret=" + urlEncode(client_secret) +
                              "&device_code=" + urlEncode(device_code) +
                              "&grant_type=" + urlEncode("urn:ietf:params:oauth:grant-type:device_code");

    curl_easy_setopt(curl, CURLOPT_URL, "https://oauth2.googleapis.com/token");
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede: ") + curl_easy_strerror(res);
        return DevicePollResult::PENDING;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "JSON invalido.";
        return DevicePollResult::FAILED;
    }

    if (http_code == 200) {
        json_t* atok = json_object_get(root, "access_token");
        json_t* rtok = json_object_get(root, "refresh_token");
        if (atok && json_is_string(atok)) {
            cfg_.client_id = client_id;
            cfg_.client_secret = client_secret;
            cfg_.access_token = json_string_value(atok);
            if (rtok && json_is_string(rtok)) cfg_.refresh_token = json_string_value(rtok);
            cfg_.root_folder_id = "root";
            json_decref(root);
            return DevicePollResult::SUCCESS;
        }
    }

    json_t* err_field = json_object_get(root, "error");
    std::string err_str = (err_field && json_is_string(err_field)) ? json_string_value(err_field) : "";
    json_decref(root);

    if (err_str == "authorization_pending" || err_str == "slow_down") {
        return DevicePollResult::PENDING;
    }

    error_out = "Google OAuth erro: " + (err_str.empty() ? response.substr(0, 120) : err_str);
    return DevicePollResult::FAILED;
}

bool GDriveClient::exchangeAuthCode(const std::string& client_id, const std::string& client_secret,
                                    const std::string& auth_code, const std::string& redirect_uri,
                                    std::string& error_out) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    std::string redir = redirect_uri.empty() ? "http://127.0.0.1" : redirect_uri;
    std::string response;
    std::string post_fields = "grant_type=authorization_code"
                              "&code=" + urlEncode(auth_code) +
                              "&client_id=" + urlEncode(client_id) +
                              "&client_secret=" + urlEncode(client_secret) +
                              "&redirect_uri=" + urlEncode(redir);

    curl_easy_setopt(curl, CURLOPT_URL, "https://oauth2.googleapis.com/token");
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede no OAuth: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code != 200) {
        error_out = "Google OAuth HTTP " + std::to_string(http_code) + ": " + response.substr(0, 140);
        return false;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "JSON invalido do Google.";
        return false;
    }
    json_t* atok = json_object_get(root, "access_token");
    json_t* rtok = json_object_get(root, "refresh_token");
    if (!atok || !json_is_string(atok)) {
        json_decref(root);
        error_out = "access_token ausente na resposta do Google.";
        return false;
    }
    cfg_.client_id = client_id;
    cfg_.client_secret = client_secret;
    cfg_.access_token = json_string_value(atok);
    if (rtok && json_is_string(rtok)) cfg_.refresh_token = json_string_value(rtok);
    cfg_.root_folder_id = "root";
    json_decref(root);
    return true;
}

bool GDriveClient::refreshAccessToken(std::string& error_out) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    std::string response;
    std::string post_fields = "grant_type=refresh_token"
                              "&refresh_token=" + urlEncode(cfg_.refresh_token) +
                              "&client_id=" + urlEncode(cfg_.client_id) +
                              "&client_secret=" + urlEncode(cfg_.client_secret);

    curl_easy_setopt(curl, CURLOPT_URL, "https://oauth2.googleapis.com/token");
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede no OAuth: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code != 200) {
        error_out = "Google OAuth HTTP " + std::to_string(http_code) + ": " + response.substr(0, 140);
        return false;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "JSON invalido no refresh.";
        return false;
    }
    json_t* tok = json_object_get(root, "access_token");
    if (!tok || !json_is_string(tok)) {
        json_decref(root);
        error_out = "access_token ausente.";
        return false;
    }
    cfg_.access_token = json_string_value(tok);
    json_decref(root);
    return true;
}

bool GDriveClient::authenticate(std::string& error_out) {
    if (!cfg_.refresh_token.empty() && !cfg_.client_id.empty()) {
        return refreshAccessToken(error_out);
    }
    if (!cfg_.access_token.empty()) return true;
    error_out = "Nenhuma credencial configurada.";
    return false;
}

bool GDriveClient::listFolder(const std::string& folder_id, std::vector<DriveEntry>& out_entries, std::string& error_out) {
    out_entries.clear();
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    std::string q = "'" + folder_id + "' in parents and trashed = false";
    std::string url = "https://www.googleapis.com/drive/v3/files?q=" + urlEncode(q) +
                      "&fields=" + urlEncode("files(id,name,mimeType,size)") +
                      "&orderBy=" + urlEncode("folder,name") +
                      "&pageSize=200";

    std::string response;
    struct curl_slist* headers = nullptr;
    std::string auth_hdr = "Authorization: Bearer " + cfg_.access_token;
    headers = curl_slist_append(headers, auth_hdr.c_str());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code == 401 && !cfg_.refresh_token.empty()) {
        if (refreshAccessToken(error_out)) {
            return listFolder(folder_id, out_entries, error_out);
        }
        return false;
    }
    if (http_code != 200) {
        error_out = "Google Drive HTTP " + std::to_string(http_code) + ": " + response.substr(0, 140);
        return false;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "Erro ao decodificar JSON do Google Drive.";
        return false;
    }

    json_t* files = json_object_get(root, "files");
    if (files && json_is_array(files)) {
        size_t idx = 0;
        json_t* item = nullptr;
        json_array_foreach(files, idx, item) {
            DriveEntry e;
            json_t* id = json_object_get(item, "id");
            json_t* name = json_object_get(item, "name");
            json_t* mime = json_object_get(item, "mimeType");
            json_t* sz = json_object_get(item, "size");

            if (id && json_is_string(id)) e.id = json_string_value(id);
            if (name && json_is_string(name)) e.name = json_string_value(name);
            if (mime && json_is_string(mime)) {
                e.mime_type = json_string_value(mime);
                e.is_folder = (e.mime_type == "application/vnd.google-apps.folder");
            }
            if (sz && json_is_string(sz)) {
                e.size = std::strtoull(json_string_value(sz), nullptr, 10);
            }
            // Ignora Google Docs/Sheets virtuais sem binario
            if (!e.is_folder && e.mime_type.rfind("application/vnd.google-apps.", 0) == 0) {
                continue;
            }
            out_entries.push_back(std::move(e));
        }
    }
    json_decref(root);

    std::sort(out_entries.begin(), out_entries.end(), [](const DriveEntry& a, const DriveEntry& b) {
        if (a.is_folder != b.is_folder) return a.is_folder > b.is_folder;
        return a.name < b.name;
    });
    return true;
}

bool GDriveClient::downloadFile(const std::string& file_id, const std::string& local_path,
                                uint64_t expected_size, ProgressCallback on_progress, std::string& error_out) {
    removeFileOrSplitDir(local_path);
    bool is_split = (expected_size >= kFat32SplitThreshold);
    FILE* fp = nullptr;
    if (is_split) {
        mkdir(local_path.c_str(), 0777);
        std::string p0 = local_path + "/00";
        fp = fopen(p0.c_str(), "wb");
    } else {
        fp = fopen(local_path.c_str(), "wb");
    }
    if (!fp) {
        error_out = "Nao foi possivel criar arquivo temporario: " + local_path;
        return false;
    }

    static char io_buf[2 * 1024 * 1024];
    setvbuf(fp, io_buf, _IOFBF, sizeof(io_buf));

    CURL* curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    FileDownloadCtx ctx;
    ctx.fp = fp;
    ctx.io_buf = io_buf;
    ctx.io_buf_sz = sizeof(io_buf);
    ctx.is_split = is_split;
    ctx.split_dir = local_path;
    ctx.total = expected_size;
    ctx.start_time = std::chrono::steady_clock::now();
    ctx.last_ui = ctx.start_time;
    ctx.on_progress = on_progress;

    std::string url = "https://www.googleapis.com/drive/v3/files/" + urlEncode(file_id) + "?alt=media";
    struct curl_slist* headers = nullptr;
    std::string auth_hdr = "Authorization: Bearer " + cfg_.access_token;
    headers = curl_slist_append(headers, auth_hdr.c_str());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 512 * 1024L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (ctx.fp) { fflush(ctx.fp); fclose(ctx.fp); }

    if (res != CURLE_OK) {
        removeFileOrSplitDir(local_path);
        error_out = std::string("Falha no download: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code != 200) {
        removeFileOrSplitDir(local_path);
        error_out = "Google Drive download HTTP " + std::to_string(http_code);
        return false;
    }

    if (on_progress) {
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - ctx.start_time).count();
        double speed = secs > 0.05 ? (ctx.downloaded / (1024.0 * 1024.0)) / secs : 0.0;
        on_progress(ctx.downloaded, ctx.total ? ctx.total : ctx.downloaded, speed);
    }
    return true;
}

bool GDriveClient::ensureFolder(const std::string& parent_id, const std::string& folder_name,
                                std::string& folder_id_out, std::string& error_out) {
    // 1. Check if folder already exists inside parent_id
    std::vector<DriveEntry> entries;
    if (listFolder(parent_id, entries, error_out)) {
        for (const auto& e : entries) {
            if (e.is_folder && e.name == folder_name) {
                folder_id_out = e.id;
                return true;
            }
        }
    }

    // 2. Create new folder via Drive API v3
    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    json_t* meta = json_object();
    json_object_set_new(meta, "name", json_string(folder_name.c_str()));
    json_object_set_new(meta, "mimeType", json_string("application/vnd.google-apps.folder"));
    json_t* parents = json_array();
    json_array_append_new(parents, json_string(parent_id.c_str()));
    json_object_set_new(meta, "parents", parents);
    char* body_c = json_dumps(meta, JSON_COMPACT);
    std::string body = body_c ? body_c : "{}";
    free(body_c);
    json_decref(meta);

    std::string response;
    struct curl_slist* headers = nullptr;
    std::string auth_hdr = "Authorization: Bearer " + cfg_.access_token;
    headers = curl_slist_append(headers, auth_hdr.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/json; charset=UTF-8");

    curl_easy_setopt(curl, CURLOPT_URL, "https://www.googleapis.com/drive/v3/files?fields=id");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede ao criar pasta: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code == 403 || http_code == 401) {
        error_out = "Permissao de escrita negada (HTTP " + std::to_string(http_code) + "). Aperte [-] para reconectar conta.";
        return false;
    }
    if (http_code != 200 && http_code != 201) {
        error_out = "Erro ao criar pasta no Drive (HTTP " + std::to_string(http_code) + ")";
        return false;
    }

    json_error_t jerr;
    json_t* root = json_loads(response.c_str(), 0, &jerr);
    if (!root) {
        error_out = "Resposta invalida ao criar pasta.";
        return false;
    }
    json_t* id = json_object_get(root, "id");
    if (!id || !json_is_string(id)) {
        json_decref(root);
        error_out = "ID da pasta ausente na resposta.";
        return false;
    }
    folder_id_out = json_string_value(id);
    json_decref(root);
    return true;
}

bool GDriveClient::uploadOrUpdateFile(const std::string& parent_id, const std::string& filename,
                                      const std::string& local_path, std::string& error_out) {
    // Read local zip into memory (saves are typically KB to a few MB)
    FILE* fp = fopen(local_path.c_str(), "rb");
    if (!fp) {
        error_out = "Nao foi possivel ler ZIP temporario do save.";
        return false;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(fp);
        error_out = "ZIP de save vazio.";
        return false;
    }
    std::string file_data(static_cast<size_t>(sz), '\0');
    size_t rd = fread(&file_data[0], 1, static_cast<size_t>(sz), fp);
    fclose(fp);
    file_data.resize(rd);

    // Check if file already exists in backup folder -> update in place (fast backup!)
    std::string existing_id;
    std::vector<DriveEntry> entries;
    std::string lerr;
    if (listFolder(parent_id, entries, lerr)) {
        for (const auto& e : entries) {
            if (!e.is_folder && e.name == filename) {
                existing_id = e.id;
                break;
            }
        }
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        error_out = "Falha ao inicializar libcurl.";
        return false;
    }

    std::string response;
    struct curl_slist* headers = nullptr;
    std::string auth_hdr = "Authorization: Bearer " + cfg_.access_token;
    headers = curl_slist_append(headers, auth_hdr.c_str());

    std::string payload;
    if (!existing_id.empty()) {
        // PATCH existing file content
        std::string url = "https://www.googleapis.com/upload/drive/v3/files/" + urlEncode(existing_id) + "?uploadType=media";
        headers = curl_slist_append(headers, "Content-Type: application/zip");
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PATCH");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, file_data.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(file_data.size()));
    } else {
        // Multipart upload (metadata + zip bytes)
        json_t* meta = json_object();
        json_object_set_new(meta, "name", json_string(filename.c_str()));
        json_t* parents = json_array();
        json_array_append_new(parents, json_string(parent_id.c_str()));
        json_object_set_new(meta, "parents", parents);
        char* meta_c = json_dumps(meta, JSON_COMPACT);
        std::string meta_str = meta_c ? meta_c : "{}";
        free(meta_c);
        json_decref(meta);

        const std::string boundary = "----DriveNXSaveBackupBoundary7MA4YWxkTrZu0gW";
        payload.reserve(meta_str.size() + file_data.size() + 256);
        payload += "--" + boundary + "\r\n";
        payload += "Content-Type: application/json; charset=UTF-8\r\n\r\n";
        payload += meta_str + "\r\n";
        payload += "--" + boundary + "\r\n";
        payload += "Content-Type: application/zip\r\n\r\n";
        payload.append(file_data);
        payload += "\r\n--" + boundary + "--\r\n";

        std::string ct = "Content-Type: multipart/related; boundary=" + boundary;
        headers = curl_slist_append(headers, ct.c_str());
        curl_easy_setopt(curl, CURLOPT_URL, "https://www.googleapis.com/upload/drive/v3/files?uploadType=multipart");
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    }

    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        error_out = std::string("Erro de rede no upload: ") + curl_easy_strerror(res);
        return false;
    }
    if (http_code == 403 || http_code == 401) {
        error_out = "Sem permissao de escrita (HTTP " + std::to_string(http_code) + "). Aperte [-] para reconectar conta.";
        return false;
    }
    if (http_code != 200 && http_code != 201) {
        error_out = "Upload Drive falhou (HTTP " + std::to_string(http_code) + ")";
        return false;
    }
    return true;
}

std::string GDriveClient::buildStreamUrl(const std::string& file_id) const {
    return "https://www.googleapis.com/drive/v3/files/" + urlEncode(file_id) + "?alt=media";
}
