#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct DriveConfig {
    std::string client_id;
    std::string client_secret;
    std::string refresh_token;
    std::string access_token;
    std::string root_folder_id = "root";
};

struct DriveEntry {
    std::string id;
    std::string name;
    std::string mime_type;
    bool is_folder = false;
    uint64_t size = 0;
};

struct DeviceAuthSession {
    std::string device_code;
    std::string user_code;
    std::string verification_url;
    int interval_sec = 5;
    int expires_in = 1800;
};

enum class DevicePollResult {
    PENDING,
    SUCCESS,
    FAILED
};

using ProgressCallback = std::function<void(uint64_t downloaded, uint64_t total, double speed_mb_s)>;

class GDriveClient {
public:
    bool loadConfig(const std::string& config_path, std::string& error_out);
    bool saveConfig(const std::string& config_path, std::string& error_out) const;
    bool authenticate(std::string& error_out);

    // OAuth 2.0 Device Code Flow (modo Smart TV — aprova no celular e entra sozinho!)
    bool startDeviceFlow(const std::string& client_id, DeviceAuthSession& session_out, std::string& error_out);
    DevicePollResult pollDeviceToken(const std::string& client_id, const std::string& client_secret,
                                     const std::string& device_code, std::string& error_out);

    // OAuth 2.0 Web/Desktop Code Flow (suporta drive.readonly + drive.file!)
    bool exchangeAuthCode(const std::string& client_id, const std::string& client_secret,
                          const std::string& auth_code, const std::string& redirect_uri,
                          std::string& error_out);

    bool listFolder(const std::string& folder_id, std::vector<DriveEntry>& out_entries, std::string& error_out);
    bool downloadFile(const std::string& file_id, const std::string& local_path,
                      uint64_t expected_size, ProgressCallback on_progress, std::string& error_out);
    bool ensureFolder(const std::string& parent_id, const std::string& folder_name,
                      std::string& folder_id_out, std::string& error_out);
    bool uploadOrUpdateFile(const std::string& parent_id, const std::string& filename,
                            const std::string& local_path, std::string& error_out);
    std::string buildStreamUrl(const std::string& file_id) const;

    const DriveConfig& config() const { return cfg_; }

private:
    DriveConfig cfg_;
    bool refreshAccessToken(std::string& error_out);
};
