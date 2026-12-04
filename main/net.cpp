// Wi-Fi: odjemalec; če ga ni mogoče povezati, se vklopi še dostopna točka za nastavitev.
#include "net.h"

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"

namespace net {
namespace {

const char* AP_PASSWORD = "uraradio123";
std::mutex mx;
State shared;
std::string apName;
bool haveSsid = false;
std::atomic<bool> synced{false}, apActive{false};
std::atomic<int> failures{0};
esp_timer_handle_t retryTimer;

void setAp(bool on) {
  if (apActive == on) return;
  apActive = on;
  esp_wifi_set_mode(on ? WIFI_MODE_APSTA : WIFI_MODE_STA);
  if (on) {
    wifi_config_t ap = {};
    strlcpy(reinterpret_cast<char*>(ap.ap.ssid), apName.c_str(), sizeof(ap.ap.ssid));
    strlcpy(reinterpret_cast<char*>(ap.ap.password), AP_PASSWORD, sizeof(ap.ap.password));
    ap.ap.ssid_len = apName.size();
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 3;
    ap.ap.channel = 6;
    esp_wifi_set_config(WIFI_IF_AP, &ap);
  }
  std::lock_guard<std::mutex> l(mx);
  shared.apSsid = on ? apName : "";
  shared.apPass = on ? AP_PASSWORD : "";
}

void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    if (haveSsid) esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    {
      std::lock_guard<std::mutex> l(mx);
      shared.connected = false;
      shared.ip.clear();
    }
    if (!haveSsid) return;
    if (++failures == 6) setAp(true);
    // Z vklopljeno dostopno točko poskušamo redkeje, da ne motimo nastavljanja.
    esp_timer_stop(retryTimer);
    esp_timer_start_once(retryTimer, apActive ? 30000000 : 2000000);
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    auto* e = static_cast<ip_event_got_ip_t*>(data);
    char ip[16];
    snprintf(ip, sizeof(ip), IPSTR, IP2STR(&e->ip_info.ip));
    failures = 0;
    setAp(false);
    std::lock_guard<std::mutex> l(mx);
    shared.connected = true;
    shared.ip = ip;
  }
}

std::string hostName(const std::string& name) {
  std::string h;
  for (char c : name) {
    if (static_cast<unsigned char>(c) < 128 && isalnum(static_cast<unsigned char>(c)))
      h += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    else if (!h.empty() && h.back() != '-')
      h += '-';
  }
  while (!h.empty() && h.back() == '-') h.pop_back();
  return h.empty() ? "ura-radio" : h.substr(0, 32);
}

}  // namespace

void start(const core::Settings& s) {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();
  esp_netif_create_default_wifi_ap();
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr));
  esp_timer_create_args_t args = {};
  args.callback = [](void*) { esp_wifi_connect(); };
  args.name = "wifi_retry";
  ESP_ERROR_CHECK(esp_timer_create(&args, &retryTimer));

  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char ap[24];
  snprintf(ap, sizeof(ap), "UraRadio-%02X%02X", mac[4], mac[5]);
  apName = ap;
  haveSsid = !s.wifiSsid.empty();

  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  if (haveSsid) {
    wifi_config_t sta = {};
    strncpy(reinterpret_cast<char*>(sta.sta.ssid), s.wifiSsid.c_str(), sizeof(sta.sta.ssid));
    strncpy(reinterpret_cast<char*>(sta.sta.password), s.wifiPass.c_str(), sizeof(sta.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
  } else {
    setAp(true);
  }
  ESP_ERROR_CHECK(esp_wifi_start());
  esp_wifi_set_ps(WIFI_PS_NONE);

  std::string host = hostName(s.deviceName);
  ESP_ERROR_CHECK(mdns_init());
  mdns_hostname_set(host.c_str());
  mdns_instance_name_set(s.deviceName.c_str());
  mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);

  esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  sntp.sync_cb = [](struct timeval*) { synced = true; };
  esp_netif_sntp_init(&sntp);
}

State state() {
  std::lock_guard<std::mutex> l(mx);
  return shared;
}

core::json scan() {
  core::json list = core::json::array();
  wifi_scan_config_t cfg = {};
  if (esp_wifi_scan_start(&cfg, true) != ESP_OK) return list;
  uint16_t n = 20;
  static wifi_ap_record_t records[20];
  if (esp_wifi_scan_get_ap_records(&n, records) != ESP_OK) return list;
  std::set<std::string> seen;
  for (int i = 0; i < n; i++) {
    std::string ssid(reinterpret_cast<char*>(records[i].ssid));
    if (ssid.empty() || !seen.insert(ssid).second) continue;
    list.push_back({{"ssid", ssid}, {"rssi", records[i].rssi}});
  }
  return list;
}

bool timeSynced() { return synced.exchange(false); }

}  // namespace net
