#include "web_setup.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <switch.h>

namespace {

constexpr const char* kCallbackUrl = "https://ryusarto.github.io/DRIVENX/callback.html";

std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size() &&
                   std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            char hex[3] = {in[i + 1], in[i + 2], 0};
            out.push_back(static_cast<char>(strtol(hex, nullptr, 16)));
            i += 2;
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string extractFormField(const std::string& body, const std::string& key) {
    std::string needle = key + "=";
    size_t pos = 0;
    while (pos < body.size()) {
        size_t amp = body.find('&', pos);
        std::string pair = (amp == std::string::npos) ? body.substr(pos) : body.substr(pos, amp - pos);
        if (pair.rfind(needle, 0) == 0) {
            return trim(urlDecode(pair.substr(needle.size())));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return "";
}

std::string extractGoogleCode(const std::string& raw) {
    std::string s = trim(raw);
    auto pos = s.find("code=");
    if (pos != std::string::npos) {
        s = s.substr(pos + 5);
        auto amp = s.find('&');
        if (amp != std::string::npos) s = s.substr(0, amp);
        return trim(urlDecode(s));
    }
    return s;
}

std::string buildSetupHtml(const std::string& switch_url) {
    std::string html = R"HTML(<!doctype html>
<html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>DriveNX — Conectar Google Drive</title>
<style>
body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#f8f9fb;color:#1f2937;margin:0;padding:18px}
.card{max-width:480px;margin:0 auto;background:#fff;border-radius:18px;padding:22px;box-shadow:0 6px 24px rgba(0,0,0,.07)}
h1{font-size:21px;margin:0 0 6px;color:#111827}
p{font-size:14px;color:#4b5563;line-height:1.45;margin:6px 0 12px}
label{display:block;font-size:13px;font-weight:600;margin:12px 0 5px}
input{width:100%;box-sizing:border-box;padding:12px;border:1px solid #d1d5db;border-radius:10px;font-size:15px}
button{width:100%;padding:14px;border:0;border-radius:12px;font-size:15px;font-weight:600;cursor:pointer;margin-top:14px}
.btn1{background:#1a73e8;color:#fff}
.step{background:#f3f4f6;border-radius:12px;padding:13px;font-size:13px;line-height:1.5;margin-bottom:14px}
.uri{background:#fff;border:1px dashed #9ca3af;border-radius:8px;padding:7px 9px;font-family:monospace;font-size:12px;margin:6px 0;word-break:break-all;user-select:all}
</style></head><body><div class="card">
<h1>DriveNX — Setup Automático</h1>
<p>Cole suas chaves abaixo e clique em entrar — <b>volta sozinho pro Switch</b> sem copiar link!</p>
<div class="step">
<b>Google Cloud (1 vez — 2 min):</b><br>
1. Acesse <b>console.cloud.google.com</b> → ative a <b>Google Drive API</b><br>
2. Em <b>Google Auth Platform → Público-alvo → Usuários de teste</b>, adicione o <b>seu Gmail</b> e salve.<br>
3. Em <b>Clientes → + Criar cliente</b> → tipo <b>Aplicativo da Web</b>.<br>
4. Em <b>URIs de redirecionamento autorizados</b>, cole exatamente:<br>
<div class="uri">https://ryusarto.github.io/DRIVENX/callback.html</div>
</div>
<form method="POST" action="/prepare">
<label>1. Client ID (Aplicativo da Web)</label>
<input name="client_id" placeholder="123456...apps.googleusercontent.com" required>
<label>2. Client Secret</label>
<input name="client_secret" placeholder="GOCSPX-..." required>
<button type="submit" class="btn1">Entrar com Google (Automático)</button>
</form>
</div></body></html>)HTML";
    (void)switch_url;
    return html;
}

const char* kDoneHtml = R"HTML(<!doctype html><html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>DriveNX Conectado!</title>
<style>body{font-family:-apple-system,sans-serif;background:#f0fdf4;color:#14532d;text-align:center;padding:56px 20px}
h1{font-size:24px}p{font-size:15px}</style></head>
<body><h1>Conectado no Switch!</h1><p>Pode fechar esta aba — olhe para a tela do Nintendo Switch, seu Google Drive já está abrindo.</p></body></html>)HTML";

std::string urlEncodeSimple(const std::string& v) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : v) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

} // namespace

bool PhoneSetupServer::start(int port) {
    stop();

    nifmInitialize(NifmServiceType_User);
    u32 ip_addr = 0;
    nifmGetCurrentIpAddress(&ip_addr);
    nifmExit();

    struct in_addr in {};
    in.s_addr = ip_addr;
    char ip_str[32] = "127.0.0.1";
    inet_ntop(AF_INET, &in, ip_str, sizeof(ip_str));

    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) return false;

    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    fcntl(server_fd_, F_SETFL, O_NONBLOCK);

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (bind(server_fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        listen(server_fd_, 4) < 0) {
        stop();
        return false;
    }

    url_ = std::string("http://") + ip_str + ":" + std::to_string(port);
    return true;
}

void PhoneSetupServer::stop() {
    if (server_fd_ >= 0) {
        close(server_fd_);
        server_fd_ = -1;
    }
}

bool PhoneSetupServer::poll(PhoneSetupPayload& out_payload) {
    if (server_fd_ < 0) return false;
    struct sockaddr_in cli {};
    socklen_t clilen = sizeof(cli);
    int cfd = accept(server_fd_, reinterpret_cast<struct sockaddr*>(&cli), &clilen);
    if (cfd < 0) return false;

    struct timeval tv {2, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::string req;
    char buf[4096];
    ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        buf[n] = '\0';
        req.assign(buf, static_cast<size_t>(n));
        auto hdr_end = req.find("\r\n\r\n");
        if (hdr_end != std::string::npos && req.rfind("POST ", 0) == 0) {
            auto cl_pos = req.find("Content-Length:");
            if (cl_pos == std::string::npos) cl_pos = req.find("content-length:");
            if (cl_pos != std::string::npos) {
                size_t want = static_cast<size_t>(strtoul(req.c_str() + cl_pos + 15, nullptr, 10));
                while (req.size() - (hdr_end + 4) < want) {
                    ssize_t m = recv(cfd, buf, sizeof(buf) - 1, 0);
                    if (m <= 0) break;
                    req.append(buf, static_cast<size_t>(m));
                }
            }
        }
    }

    bool got_creds = false;
    auto hdr_end = req.find("\r\n\r\n");
    std::string body = (hdr_end != std::string::npos) ? req.substr(hdr_end + 4) : "";

    if (req.rfind("POST /prepare", 0) == 0) {
        // Guarda client_id + secret no Switch e redireciona automaticamente para o Google OAuth!
        pending_client_id_ = extractFormField(body, "client_id");
        pending_client_secret_ = extractFormField(body, "client_secret");
        pending_redirect_uri_ = kCallbackUrl;

        std::string google_url =
            "https://accounts.google.com/o/oauth2/v2/auth"
            "?client_id=" + urlEncodeSimple(pending_client_id_) +
            "&redirect_uri=" + urlEncodeSimple(kCallbackUrl) +
            "&response_type=code&access_type=offline&prompt=consent"
            "&scope=" + urlEncodeSimple("https://www.googleapis.com/auth/drive.readonly https://www.googleapis.com/auth/drive.file") +
            "&state=" + urlEncodeSimple(url_);

        std::string resp = "HTTP/1.1 302 Found\r\nLocation: " + google_url + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send(cfd, resp.c_str(), resp.size(), 0);
        close(cfd);
        return false;
    }

    if (req.rfind("POST /callback", 0) == 0) {
        std::string code = extractGoogleCode(extractFormField(body, "auth_code"));
        if (!pending_client_id_.empty() && !pending_client_secret_.empty() && !code.empty()) {
            out_payload.client_id = pending_client_id_;
            out_payload.client_secret = pending_client_secret_;
            out_payload.auth_code = code;
            out_payload.redirect_uri = pending_redirect_uri_;
            out_payload.received = true;
            got_creds = true;
        }
        std::string resp_body = kDoneHtml;
        char hdr[256];
        snprintf(hdr, sizeof(hdr),
                 "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                 resp_body.size());
        send(cfd, hdr, strlen(hdr), 0);
        send(cfd, resp_body.c_str(), resp_body.size(), 0);
        close(cfd);
        return got_creds;
    }

    std::string resp_body = buildSetupHtml(url_);
    char hdr[256];
    snprintf(hdr, sizeof(hdr),
             "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
             resp_body.size());
    send(cfd, hdr, strlen(hdr), 0);
    send(cfd, resp_body.c_str(), resp_body.size(), 0);
    close(cfd);
    return false;
}
