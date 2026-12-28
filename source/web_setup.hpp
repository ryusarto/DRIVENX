#pragma once

#include <string>

struct PhoneSetupPayload {
    std::string client_id;
    std::string client_secret;
    std::string auth_code;
    std::string redirect_uri;
    bool received = false;
};

class PhoneSetupServer {
public:
    bool start(int port = 8080);
    void stop();
    // Chamar no loop principal: retorna true se recebeu credenciais completas do celular
    bool poll(PhoneSetupPayload& out_payload);
    std::string url() const { return url_; }

private:
    int server_fd_ = -1;
    std::string url_;
    std::string pending_client_id_;
    std::string pending_client_secret_;
    std::string pending_redirect_uri_;
};
