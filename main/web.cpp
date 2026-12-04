// Spletni strežnik: vmesnik, REST API in nadgradnja programske opreme (OTA).
#include "web.h"

#include <cstring>
#include <string>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/base64.h"

extern const char index_html_start[] asm("_binary_index_html_start");

namespace web {
namespace {

core::Store* store;
core::ApiHooks* hooks;
constexpr size_t MAX_BODY = 200 * 1024;

std::string header(httpd_req_t* r, const char* name) {
  size_t n = httpd_req_get_hdr_value_len(r, name);
  if (n == 0 || n > 512) return "";
  std::string v(n + 1, 0);
  httpd_req_get_hdr_value_str(r, name, v.data(), v.size());
  v.resize(n);
  return v;
}

// Če je nastavljeno skrbniško geslo: HTTP Basic, uporabnik "admin".
bool authorized(httpd_req_t* r) {
  std::string pass;
  {
    std::lock_guard<std::recursive_mutex> l(store->mutex);
    pass = store->data.settings.adminPass;
  }
  if (pass.empty()) return true;
  std::string plain = "admin:" + pass;
  unsigned char b64[160] = {};
  size_t len = 0;
  mbedtls_base64_encode(b64, sizeof(b64), &len, reinterpret_cast<const unsigned char*>(plain.data()), plain.size());
  if (header(r, "Authorization") == "Basic " + std::string(reinterpret_cast<char*>(b64), len)) return true;
  httpd_resp_set_status(r, "401 Unauthorized");
  httpd_resp_set_hdr(r, "WWW-Authenticate", "Basic realm=\"Ura Radio\"");
  httpd_resp_sendstr(r, "Potrebna je prijava");
  return false;
}

const char* statusLine(int code) {
  switch (code) {
    case 200: return "200 OK";
    case 400: return "400 Bad Request";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 413: return "413 Payload Too Large";
    case 415: return "415 Unsupported Media Type";
    default: return "500 Internal Server Error";
  }
}

esp_err_t send(httpd_req_t* r, int code, const std::string& body) {
  httpd_resp_set_status(r, statusLine(code));
  httpd_resp_set_type(r, "application/json; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, body.data(), body.size());
}

esp_err_t onPage(httpd_req_t* r) {
  if (!authorized(r)) return ESP_OK;
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  return httpd_resp_sendstr(r, index_html_start);
}

esp_err_t onApi(httpd_req_t* r) {
  if (!authorized(r)) return ESP_OK;
  std::string path = r->uri;
  path = path.substr(0, path.find('?'));
  std::string method = r->method == HTTP_GET ? "GET" : r->method == HTTP_PUT ? "PUT" : "POST";
  std::string body;
  if (method != "GET") {
    // Zahteva za JSON prepreči, da bi tuja spletna stran pošiljala ukaze prek obrazcev.
    if (header(r, "Content-Type").rfind("application/json", 0) != 0)
      return send(r, 415, "{\"error\":\"potreben je JSON\"}");
    if (r->content_len > MAX_BODY) return send(r, 413, "{\"error\":\"preveliko\"}");
    body.resize(r->content_len);
    size_t got = 0;
    int timeouts = 0;
    while (got < body.size()) {
      int n = httpd_req_recv(r, body.data() + got, body.size() - got);
      if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
      if (n <= 0) return ESP_FAIL;
      got += n;
    }
  }
  try {
    auto res = core::handleApi(*store, *hooks, method, path, body);
    return send(r, res.status, res.body);
  } catch (const std::exception& e) {
    ESP_LOGE("web", "%s", e.what());
    return send(r, 500, "{\"error\":\"notranja napaka\"}");
  }
}

esp_err_t onOta(httpd_req_t* r) {
  if (!authorized(r)) return ESP_OK;
  if (header(r, "Content-Type").rfind("application/octet-stream", 0) != 0)
    return send(r, 415, "{\"error\":\"pričakovana je datoteka .bin\"}");
  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  if (!part || r->content_len == 0 || r->content_len > part->size)
    return send(r, 413, "{\"error\":\"neustrezna velikost\"}");
  esp_ota_handle_t ota;
  if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) return send(r, 500, "{\"error\":\"OTA\"}");
  static char buf[4096];
  size_t left = r->content_len;
  int timeouts = 0;
  while (left > 0) {
    int n = httpd_req_recv(r, buf, left < sizeof(buf) ? left : sizeof(buf));
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
    if (n <= 0 || esp_ota_write(ota, buf, n) != ESP_OK) {
      esp_ota_abort(ota);
      return send(r, 500, "{\"error\":\"prenos ni uspel\"}");
    }
    left -= n;
  }
  if (esp_ota_end(ota) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK)
    return send(r, 400, "{\"error\":\"datoteka ni veljavna programska oprema\"}");
  send(r, 200, "{\"ok\":true}");
  static esp_timer_handle_t timer;
  esp_timer_create_args_t args = {};
  args.callback = [](void*) { esp_restart(); };
  args.name = "ota_restart";
  if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, 1500000);
  return ESP_OK;
}

}  // namespace

void start(core::Store& s, core::ApiHooks& h) {
  store = &s;
  hooks = &h;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.stack_size = 12 * 1024;
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  cfg.lru_purge_enable = true;
  cfg.max_open_sockets = 5;
  httpd_handle_t server;
  ESP_ERROR_CHECK(httpd_start(&server, &cfg));
  auto add = [&](const char* uri, httpd_method_t m, esp_err_t (*fn)(httpd_req_t*)) {
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = m;
    u.handler = fn;
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u));
  };
  add("/", HTTP_GET, onPage);
  add("/api/ota", HTTP_POST, onOta);
  add("/api/*", HTTP_GET, onApi);
  add("/api/*", HTTP_PUT, onApi);
  add("/api/*", HTTP_POST, onApi);
}

}  // namespace web
