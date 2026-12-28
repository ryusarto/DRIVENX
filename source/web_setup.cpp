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

// Se o usuario colar a URL inteira (http://127.0.0.1/?code=4/0A...&scope=...), extrai so o code!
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

const char* kSetupHtml = R"HTML(<!doctype html>
<html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>DriveNX — Conectar Google Drive</title>
<style>
body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#f8f9fb;color:#1f2937;margin:0;padding:18px}
.card{max-width:480px;margin:0 auto;background:#fff;border-radius:18px;padding:22px;box-shadow:0 6px 24px rgba(0,0,0,.07)}
h1{font-size:21px;margin:0 0 6px;color:#111827}
p{font-size:14px;color:#4b5563;line-height:1.45;margin:6px 0 14px}
label{display:block;font-size:13px;font-weight:600;margin:12px 0 5px}
input{width:100%;box-sizing:border-box;padding:12px;border:1px solid #d1d5db;border-radius:10px;font-size:15px}
button{width:100%;padding:13px;border:0;border-radius:12px;font-size:15px;font-weight:600;cursor:pointer;margin-top:12px}
.btn1{background:#1a73e8;color:#fff}.btn2{background:#16a34a;color:#fff}
.step{background:#f3f4f6;border-radius:12px;padding:12px;font-size:13px;margin-bottom:14px}
</style></head><body><div class="card">
<h1>DriveNX — Setup pelo Celular</h1>
<p>Cole suas credenciais aqui — zero digitação no Switch!</p>
<div class="step">
<b>Google Cloud (1 vez — 2 min):</b><br>
1. console.cloud.google.com → ative a <b>Google Drive API</b><br>
2. Em <b>Google Auth Platform → Clientes → + Criar cliente</b> → tipo <b>App para computador (Desktop app)</b><br>
   <span style="color:#b91c1c"><b>Atenção:</b> NÃO use "TV e entrada limitada" (dá Erro 400).</span><br>
3. Em <b>Google Auth Platform → Público-alvo → Usuários de teste → + Adicionar usuários</b>, adicione o <b>seu e-mail Gmail</b> e salve (sem isso dá Erro 403!).
</div>
<form method="POST" action="/save">
<label>1. Client ID (Desktop app)</label>
<input id="cid" name="client_id" placeholder="123456...apps.googleusercontent.com" required>
<label>2. Client Secret</label>
<input id="csec" name="client_secret" placeholder="GOCSPX-..." required>
<button type="button" class="btn1" onclick="openGoogle()">Abrir login do Google</button>
<p style="font-size:12px;margin-top:8px">Depois de clicar em <b>Permitir</b>, o navegador vai mostrar uma página <code>http://127.0.0.1/?code=...</code> (pode dar erro de conexão — é normal!). <b>Copie a URL inteira</b> da barra de endereço e cole abaixo:</p>
<label>3. Cole a URL (ou código) aqui</label>
<input name="auth_code" placeholder="http://127.0.0.1/?code=4/0A..." required>
<button type="submit" class="btn2">Enviar para o Switch</button>
</form></div>
<script>
function openGoogle(){
  var cid=document.getElementById('cid').value.trim();
  if(!cid){alert('Cole o Client ID primeiro!');return;}
  var u='https://accounts.google.com/o/oauth2/v2/auth?client_id='+encodeURIComponent(cid)
    +'&redirect_uri='+encodeURIComponent('http://127.0.0.1')
    +'&response_type=code&access_type=offline&prompt=consent'
    +'&scope='+encodeURIComponent('https://www.googleapis.com/auth/drive.readonly');
  window.open(u,'_blank');
}
</script></body></html>)HTML";

const char* kDoneHtml = R"HTML(<!doctype html><html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>DriveNX Conectado</title>
<style>body{font-family:-apple-system,sans-serif;background:#f0fdf4;color:#14532d;text-align:center;padding:48px 20px}
h1{font-size:24px}p{font-size:15px}</style></head>
<body><h1>Enviado para o Switch!</h1><p>Olhe para a tela do Nintendo Switch — ele está conectando no seu Google Drive agora.</p></body></html>)HTML";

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

    // Timeout curto de leitura no cliente
    struct timeval tv {2, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::string req;
    char buf[4096];
    ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        buf[n] = '\0';
        req.assign(buf, static_cast<size_t>(n));
        // Se for POST e o corpo vier em segundo pacote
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
    const char* resp_body = kSetupHtml;

    if (req.rfind("POST /save", 0) == 0) {
        auto hdr_end = req.find("\r\n\r\n");
        std::string body = (hdr_end != std::string::npos) ? req.substr(hdr_end + 4) : "";
        std::string cid = extractFormField(body, "client_id");
        std::string csec = extractFormField(body, "client_secret");
        std::string code = extractGoogleCode(extractFormField(body, "auth_code"));
        if (!cid.empty() && !csec.empty() && !code.empty()) {
            out_payload.client_id = cid;
            out_payload.client_secret = csec;
            out_payload.auth_code = code;
            out_payload.received = true;
            got_creds = true;
            resp_body = kDoneHtml;
        }
    }

    char hdr[256];
    size_t body_len = strlen(resp_body);
    snprintf(hdr, sizeof(hdr),
             "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
             body_len);
    send(cfd, hdr, strlen(hdr), 0);
    send(cfd, resp_body, body_len, 0);
    close(cfd);
    return got_creds;
}
