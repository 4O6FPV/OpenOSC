#pragma once
#include "signal_snapshot.hpp"
#include "esp_http_server.h"
#include <cstdio>

namespace openosc::companion::web {
// Shown next to the transmit power and kept current by SignalScript.
inline constexpr char SignalRow[] = R"html(
<div class="row">
<div><h3>Signal</h3><p class="hint">Updated every second while this section is open.</p></div>
<dl class="fields signal-levels">
<div><dt>Wi-Fi</dt><dd id="signal-wifi" data-quality="unavailable">Unavailable</dd></div>
<div><dt>Bluetooth LE</dt><dd id="signal-ble" data-quality="unavailable">Unavailable</dd></div>
</dl>
</div>
)html";
inline constexpr char SignalScript[] = R"html(
<script>
(() => {
  const wifi = document.getElementById('signal-wifi'), ble = document.getElementById('signal-ble');
  const section = document.getElementById('network');
  const qualityNames = {good: 'Good', fair: 'Fair', weak: 'Weak', unavailable: 'Unavailable'};
  const level = (dbm, quality) => `${dbm} dBm · ${t(qualityNames[quality])}`;
  function show(node, text, quality = 'unavailable') {
    node.textContent = text;
    node.dataset.quality = quality;
  }
  function render(signal) {
    if (signal.mode === 'station') {
      show(wifi, signal.wifi === null ? 'Not connected' : level(signal.wifi, signal.wifiQuality), signal.wifiQuality);
    } else if (signal.mode === 'ap') {
      const clients = signal.clients === 1 ? t('1 client') : t('{n} clients', {n: signal.clients});
      const weakest = signal.clients > 1 ? t('weakest of {clients}', {clients}) : clients;
      show(wifi, !signal.clients ? 'No clients connected' :
        signal.wifi === null ? clients : `${level(signal.wifi, signal.wifiQuality)} (${weakest})`, signal.wifiQuality);
    } else show(wifi, 'Off');
    if (!signal.bluetooth) show(ble, 'Off');
    else show(ble, signal.ble === null ? 'No central connected' : level(signal.ble, signal.bleQuality), signal.bleQuality);
  }
  const visible = () => !document.hidden && !section.hidden;
  let timer = 0, busy = false;
  async function refresh() {
    clearTimeout(timer);
    timer = 0;
    if (busy || !visible()) return;
    busy = true;
    try {
      const response = await fetch('/signal', {cache: 'no-store', signal: AbortSignal.timeout?.(4000)});
      if (!response.ok) throw new Error(response.statusText);
      render(await response.json());
    } catch {
      show(wifi, 'Unavailable');
      show(ble, 'Unavailable');
    } finally {
      busy = false;
    }
    if (visible()) timer = setTimeout(refresh, 1000);
  }
  render(JSON.parse(document.getElementById('signal-data').textContent));
  document.addEventListener('visibilitychange', refresh);
  window.addEventListener('openosc:section', refresh);
  refresh();
})();
</script>
)html";

inline const char *signalQualityName(int dbm) {
    switch (signalQuality(dbm)) {
    case SignalQuality::Good: return "good";
    case SignalQuality::Fair: return "fair";
    case SignalQuality::Weak: return "weak";
    case SignalQuality::Unavailable: break;
    }
    return "unavailable";
}
// {"mode":"station"|"ap"|"off","wifi":dBm|null,"wifiQuality":…,"clients":n,"bluetooth":bool,"ble":dBm|null,"bleQuality":…}
// In AP mode "wifi" is the weakest client. Qualities are "good", "fair", "weak" or "unavailable".
inline bool signalJson(char *text, size_t capacity, const SignalSnapshot::Reading &reading) {
    const auto &levels = reading.levels;
    char wifi[8] = "null", ble[8] = "null";
    if (signalValid(levels.wifi)) std::snprintf(wifi, sizeof wifi, "%d", levels.wifi);
    if (signalValid(levels.ble)) std::snprintf(ble, sizeof ble, "%d", levels.ble);
    const char *mode = reading.mode == Mode::Station ? "station" : reading.mode == Mode::AccessPoint ? "ap" : "off";
    const int size = std::snprintf(text, capacity,
        "{\"mode\":\"%s\",\"wifi\":%s,\"wifiQuality\":\"%s\",\"clients\":%u,\"bluetooth\":%s,\"ble\":%s,\"bleQuality\":\"%s\"}",
        mode, wifi, signalQualityName(levels.wifi), unsigned(levels.apClients), reading.bluetooth ? "true" : "false",
        ble, signalQualityName(levels.ble));
    return size > 0 && size < int(capacity);
}
inline esp_err_t signalLevels(httpd_req_t *req, const SignalSnapshot::Reading &reading) {
    char text[160];
    if (!signalJson(text, sizeof text, reading))
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Signal levels unavailable");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Connection", "close");
    const auto result = httpd_resp_sendstr(req, text);
    httpd_sess_trigger_close(req->handle, httpd_req_to_sockfd(req));
    return result;
}
// The reading the page starts from, then the script that keeps it current.
inline esp_err_t signalScript(httpd_req_t *req, const SignalSnapshot::Reading &reading) {
    char text[160];
    if (!signalJson(text, sizeof text, reading) ||
        httpd_resp_sendstr_chunk(req, "<script type=\"application/json\" id=\"signal-data\">") != ESP_OK ||
        httpd_resp_sendstr_chunk(req, text) != ESP_OK || httpd_resp_sendstr_chunk(req, "</script>") != ESP_OK)
        return ESP_FAIL;
    return httpd_resp_sendstr_chunk(req, SignalScript);
}
}
