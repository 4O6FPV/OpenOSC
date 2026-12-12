#include "portal.hpp"
#include "http_origin.hpp"
#include "http_fields.hpp"
#include "file_portal.hpp"
#include "local_name.hpp"
#include "network_identity.hpp"
#include "ota/boot.hpp"
#include "ota/upload.hpp"
#include "ota/web_network.hpp"
#include "portal_page.hpp"
#include "target.hpp"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <string_view>

namespace openosc::companion {
using web::field;
using web::number;

namespace {
bool readForm(httpd_req_t *req, char *form, size_t capacity) {
    if (!req->content_len || req->content_len >= capacity) return false;
    size_t size = 0;
    while (size < req->content_len) {
        const int got = httpd_req_recv(req, form + size, req->content_len - size);
        if (got <= 0) return false;
        size += got;
    }
    form[size] = 0;
    return !std::memchr(form, 0, size);
}

uint32_t localIpv4(httpd_req_t *req) {
    sockaddr_storage address{};
    socklen_t size = sizeof address;
    if (getsockname(httpd_req_to_sockfd(req), reinterpret_cast<sockaddr *>(&address), &size) != 0) return 0;
    if (address.ss_family == AF_INET)
        return ntohl(reinterpret_cast<const sockaddr_in &>(address).sin_addr.s_addr);
#if CONFIG_LWIP_IPV6
    if (address.ss_family == AF_INET6) {
        const auto &ip = reinterpret_cast<const sockaddr_in6 &>(address).sin6_addr;
        if (IN6_IS_ADDR_V4MAPPED(&ip)) {
            uint32_t ipv4;
            std::memcpy(&ipv4, ip.s6_addr + 12, sizeof ipv4);
            return ntohl(ipv4);
        }
    }
#endif
    return 0;
}

bool localAdminOrigin(httpd_req_t *req) {
    char origin[80];
    return httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin) == ESP_OK &&
           LocalName::matchesHttpOrigin(origin, localIpv4(req));
}
}

#if OPENOSC_PANEL_BUNDLE
namespace {
extern const char panelStart[] asm("_binary_openosc_panel_html_gz_start");
extern const char panelEnd[] asm("_binary_openosc_panel_html_gz_end");

esp_err_t panelPage(httpd_req_t *req, bool download) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (download) httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"openosc-panel.html\"");
    return httpd_resp_send(req, panelStart, panelEnd - panelStart);
}
}
#endif

esp_err_t Portal::connect(httpd_handle_t server, int) {
    ++static_cast<Portal *>(httpd_get_global_user_ctx(server))->clients_;
    return ESP_OK;
}
void Portal::disconnect(httpd_handle_t server, int socket) {
    --static_cast<Portal *>(httpd_get_global_user_ctx(server))->clients_;
    close(socket);
}
esp_err_t Portal::request(httpd_req_t *req) { return static_cast<Portal *>(req->user_ctx)->serve(req); }
esp_err_t Portal::redirect(httpd_req_t *req, httpd_err_code_t) {
    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) == ESP_OK && (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA)) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        return httpd_resp_send(req, nullptr, 0);
    }
    return web::fail(req, "404 Not Found", "Page not found");
}
esp_err_t Portal::serve(httpd_req_t *req) {
    if (req->method == HTTP_GET) {
#if OPENOSC_PANEL_BUNDLE
        const std::string_view uri(req->uri);
        const auto path = uri.substr(0, uri.find('?'));
        if (path == "/panel/") return panelPage(req, false);
        if (path == "/panel/download") return panelPage(req, true);
        if (path == "/panel") {
            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", "/panel/");
            return httpd_resp_send(req, nullptr, 0);
        }
#endif
        if (!std::strcmp(req->uri, "/signal")) return web::signalLevels(req, signal_.load());
        return std::strcmp(req->uri, "/") ? ota::updateStatus(req, "application") : settingsPage(req);
    }
    if (!httpSameOrigin(req)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid origin");
    if (!std::strcmp(req->uri, "/language")) {
        char form[32], tag[8];
        const auto *language = readForm(req, form, sizeof form) && field(form, "lang", tag, sizeof tag) ? web::i18n::find(tag) : nullptr;
        if (!language) return web::fail(req, "400 Bad Request", "Unknown language");
        if (!web::i18n::store(*language)) return web::fail(req, "500 Internal Server Error", "Could not save the language");
        httpd_resp_set_status(req, "204 No Content");
        return httpd_resp_send(req, nullptr, 0);
    }
    if (!std::strcmp(req->uri, "/files")) return serveFiles(req, files_);
    if (!std::strcmp(req->uri, "/update")) return update(req, false);
    if (!std::strcmp(req->uri, "/update/recovery")) return update(req, true);
    if (!std::strcmp(req->uri, "/remote")) return remoteSettings(req);
    if (!std::strcmp(req->uri, "/scpi-hosts")) return scpiHostSettings(req);
    if (!std::strcmp(req->uri, "/swd")) {
        if (req->content_len) return web::fail(req, "400 Bad Request", "Unexpected request body");
        if (!network_.developmentEnabled()) {
            return web::fail(req, "403 Forbidden", "Enable Development Mode before starting Wireless SWD.");
        }
        if (!swdReady_.load() || !network_.canSubmit()) {
            return web::fail(req, "409 Conflict", "GPIO link is busy. Use Wireless SWD on the instrument or retry when the link is idle.");
        }
        const auto sent = web::accepted(req, "Connecting to the target. Use the Wireless SWD port (TCP 4441).", "services");
        if (sent == ESP_OK) network_.submit({PortalRequest::Action::StartSwd});
        return sent;
    }
    const bool development = !std::strcmp(req->uri, "/development");
    if (development && !network_.developmentAllowed()) {
        return web::fail(req, "403 Forbidden", "Development Mode requires an active RDP0 instrument link.");
    }
    char form[384];
    if (!readForm(req, form, sizeof form)) return web::fail(req, "400 Bad Request", "Invalid form");
    PortalRequest command{};
    uint32_t a = 0, b = 0, c = 0;
    bool valid = false;
    if (!std::strcmp(req->uri, "/mode")) {
        command.action = PortalRequest::Action::Mode;
        valid = number(form, "mode", a, 2);
        command.mode = a;
    } else if (!std::strcmp(req->uri, "/join")) {
        command.action = PortalRequest::Action::Join;
        valid = field(form, "ssid", command.ssid, sizeof command.ssid) && *command.ssid &&
                field(form, "password", command.password, sizeof command.password) &&
                (!*command.password || std::strlen(command.password) >= 8);
    } else if (!std::strcmp(req->uri, "/services")) {
        command.action = PortalRequest::Action::Services;
        valid = number(form, "tcp", a, UINT8_MAX) && (a <= 1 || a == UINT8_MAX) &&
                number(form, "ble", b, UINT8_MAX) && (b <= 1 || b == UINT8_MAX) &&
                number(form, "idle", c, UINT8_MAX) && (c == UINT8_MAX || idleValid(c));
        command.tcp = a; command.ble = b; command.idle = c;
    } else if (!std::strcmp(req->uri, "/tx-power")) {
        command.action = PortalRequest::Action::WifiPower;
        valid = number(form, "power", a, UINT8_MAX) && wifiPowerValid(a);
        command.power = a;
    } else if (!std::strcmp(req->uri, "/ap-password")) {
        command.action = PortalRequest::Action::ApPassword;
        valid = field(form, "password", command.password, sizeof command.password) && validApPassword(command.password);
    } else if (development) {
        command.action = PortalRequest::Action::Development;
        valid = number(form, "mode", a, 1);
        command.mode = a;
    } else if (!std::strcmp(req->uri, "/time")) {
        command.action = PortalRequest::Action::Time;
        valid = number(form, "epoch", command.epoch, UINT32_MAX);
    }
    // HTTP handlers run serially and are the only producers. The main loop can only free queue space.
    if (!valid || !network_.canSubmit()) return web::fail(req, "400 Bad Request", "Settings could not be queued");
    using Action = PortalRequest::Action;
    const bool apPassword = command.action == Action::ApPassword;
    const bool services = command.action == Action::Services || command.action == Action::Time || development;
    const char *message = apPassword ? "Reconnect with the new password when using the access point."
        : command.action == Action::Join || command.action == Action::Mode
            ? "Reconnect to the selected network if this page becomes unavailable."
            : "Return to settings to see the current values.";
    const auto sent = web::accepted(req, message, services ? "services" : "network");
    if (sent == ESP_OK) {
        // Deliver the response before changing the radio settings.
        if (apPassword || command.action == Action::Join || command.action == Action::Mode || command.action == Action::WifiPower)
            vTaskDelay(pdMS_TO_TICKS(300));
        network_.submit(command);
    }
    return sent;
}

esp_err_t Portal::settingsPage(httpd_req_t *req) {
    char hosts[ScpiTrustedHosts::TextBytes];
    trustedScpiHosts_.text(hosts);
    return web::settings(req, network_.wifiPower(), signal_.load(), network_.developmentAllowed(), network_.developmentEnabled(),
                         swdReady_.load(), swdFailed_.load(), remote_.enabled(), remote_.connected(), hosts);
}

esp_err_t Portal::scpiHostSettings(httpd_req_t *req) {
    if (!localAdminOrigin(req)) {
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "Open the Wireless Module admin page at openosc.local or its IPv4 address to edit trusted hostnames.");
    }
    // The browser can encode each character as %XX and sends textarea line endings as CRLF.
    constexpr size_t MaxFormBytes = 3 * ScpiTrustedHosts::InputBytes + sizeof "hosts=";
    if (req->content_len >= MaxFormBytes)
        return web::fail(req, "400 Bad Request", "The hostname list is too long.");
    const size_t capacity = req->content_len + 1;
    std::unique_ptr<char[]> form(new (std::nothrow) char[capacity]);
    if (!form) return web::fail(req, "500 Internal Server Error", "Could not read the hostname list.");
    // Decode in place. The output begins before the encoded value and never grows ahead of it.
    if (!readForm(req, form.get(), capacity) || !field(form.get(), "hosts", form.get(), capacity))
        return web::fail(req, "400 Bad Request", "Invalid hostname form.");
    switch (trustedScpiHosts_.save(form.get())) {
    case ScpiTrustedHosts::SaveResult::Saved:
        return web::accepted(req, "Trusted SCPI hostnames saved.", "services");
    case ScpiTrustedHosts::SaveResult::Invalid:
        return web::fail(req, "400 Bad Request", "Enter one plain DNS hostname per line within the list limit.");
    case ScpiTrustedHosts::SaveResult::StorageFailure:
        return web::fail(req, "500 Internal Server Error", "Could not save trusted SCPI hostnames.");
    }
    return ESP_FAIL;
}

esp_err_t Portal::remoteSettings(httpd_req_t *req) {
    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode == WIFI_MODE_NULL || !localAdminOrigin(req)) {
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "Open the Wireless Module admin page at openosc.local or its IPv4 address to configure internet access.");
    }
    RemoteSettings settings;
    char form[3 * sizeof settings.url + sizeof settings.token + 32];
    uint32_t enabled;
    if (!readForm(req, form, sizeof form) || !number(form, "enabled", enabled, 1) ||
        (enabled && (!field(form, "url", settings.url, sizeof settings.url) ||
                     !field(form, "token", settings.token, sizeof settings.token) || !settings.valid())))
        return web::fail(req, "400 Bad Request", "Enter a WSS URL with a path and a URL-safe token of 32 to 127 characters.");
    if (!remote_.configure(settings))
        return web::fail(req, "500 Internal Server Error", "Could not save remote access settings.");
    const char *message = enabled ? (mode == WIFI_MODE_STA ? "Relay settings saved." : "Switch to Station mode to connect to the relay.")
                                  : "Remote access is off.";
    return web::accepted(req, message, "services");
}

esp_err_t Portal::update(httpd_req_t *req, bool recovery) {
    updating_.store(true);
    const struct ClearActivity {
        std::atomic<bool> &active;
        ~ClearActivity() { active.store(false); }
    } activity{updating_};
    if (recovery) {
        if (ota::uploadRecovery(req) != ESP_OK) return ESP_FAIL;
        return httpd_resp_sendstr(req, "Recovery verified and installed.");
    }
    if (!ota::applicationProbe(req))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Select the unmerged " OPENOSC_COMPANION_CHIP " companion application .bin.");
    if (!ota::webRecoveryAvailable())
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Update Recovery from this page before updating the companion.");
    ota::WebNetwork network;
    if (!ota::captureWebNetwork(network) || !ota::saveWebNetwork(network))
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not preserve the current network.");
    if (!ota::selectRecovery()) {
        ota::clearWebNetwork();
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Recovery image unavailable.");
    }
    httpd_resp_sendstr(req, "Restarting in update mode.");
    ota::restartOnNetwork();
}

void Portal::poll(bool up, bool swdReady) {
    swdReady_.store(up && swdReady);
    if (!up) { stop(); return; }
    if (server_) return;
    static constexpr const char *Paths[] = {
        "/", "/mode", "/join", "/services", "/remote", "/scpi-hosts", "/development", "/swd", "/time",
        "/tx-power", "/ap-password", "/language", "/files", "/update", "/update/recovery", "/update/status", "/signal",
#if OPENOSC_PANEL_BUNDLE
        "/panel", "/panel/", "/panel/download",
#endif
    };
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = std::size(Paths);
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 4;
    config.stack_size = 6144;
    config.keep_alive_enable = true;
    config.keep_alive_idle = 15;
    config.keep_alive_interval = 5;
    config.keep_alive_count = 3;
    config.global_user_ctx = this;
    config.global_user_ctx_free_fn = [](void *) {};
    config.open_fn = connect;
    config.close_fn = disconnect;
    if (httpd_start(&server_, &config) != ESP_OK) return;
    for (const char *path : Paths) {
        httpd_uri_t route{};
        const bool read = !std::strcmp(path, "/") || !std::strcmp(path, "/update/status") || !std::strcmp(path, "/signal") ||
                          !std::strncmp(path, "/panel", 6);
        route.uri = path; route.method = read ? HTTP_GET : HTTP_POST;
        route.handler = request; route.user_ctx = this;
        if (httpd_register_uri_handler(server_, &route) != ESP_OK) { stop(); return; }
    }
    httpd_register_err_handler(server_, HTTPD_404_NOT_FOUND, redirect);
    files_.online(true);
}
void Portal::stop() {
    swdReady_.store(false);
    if (server_) {
        files_.online(false);
        httpd_stop(server_);
        server_ = nullptr;
    }
}
}
