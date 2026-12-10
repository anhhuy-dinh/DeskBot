#include "pet_web.h"

#include <cJSON.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <mdns.h>

#include <cstring>
#include <string>

#include "board.h"
#include "display.h"
#include "pet_controller.h"
#include "pet_web_page.h"

#define TAG "PetWeb"

namespace pet {
namespace {

PetController* g_ctl = nullptr;
constexpr size_t kMaxBody = 512;

esp_err_t SendJson(httpd_req_t* req, const std::string& json) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json.c_str(), json.size());
}

// Reads a small JSON body. Returns nullptr (and answers 400) on bad input.
cJSON* ReadJson(httpd_req_t* req) {
    if (req->content_len == 0 || req->content_len > kMaxBody) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body must be 1..512 bytes of JSON");
        return nullptr;
    }
    char buf[kMaxBody + 1];
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "read failed");
            return nullptr;
        }
        got += r;
    }
    buf[got] = '\0';
    cJSON* root = cJSON_Parse(buf);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid JSON");
        return nullptr;
    }
    return root;
}

std::string GetString(cJSON* root, const char* key, size_t max_len = 32) {
    cJSON* v = cJSON_GetObjectItem(root, key);
    if (!cJSON_IsString(v) || strlen(v->valuestring) > max_len) return "";
    return v->valuestring;
}

esp_err_t Index(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, kPetWebPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t Status(httpd_req_t* req) { return SendJson(req, g_ctl->StatusJson()); }

esp_err_t Themes(httpd_req_t* req) {
    cJSON* root = cJSON_CreateObject();
    cJSON* arr = cJSON_AddArrayToObject(root, "themes");
    for (const auto& n : g_ctl->ThemeNames()) cJSON_AddItemToArray(arr, cJSON_CreateString(n.c_str()));
    char* out = cJSON_PrintUnformatted(root);
    std::string json = out ? out : "{}";
    cJSON_free(out);
    cJSON_Delete(root);
    return SendJson(req, json);
}

esp_err_t Settings(httpd_req_t* req) {
    cJSON* root = ReadJson(req);
    if (!root) return ESP_OK;
    std::string theme = GetString(root, "theme");
    if (!theme.empty()) g_ctl->SetThemeByName(theme, true);
    cJSON* v;
    if (cJSON_IsNumber(v = cJSON_GetObjectItem(root, "brightness"))) g_ctl->SetBrightness(v->valueint, true);
    if (cJSON_IsNumber(v = cJSON_GetObjectItem(root, "volume"))) g_ctl->SetVolume(v->valueint, true);
    if (cJSON_IsBool(v = cJSON_GetObjectItem(root, "sound"))) g_ctl->SetSound(cJSON_IsTrue(v));
    if (cJSON_IsNumber(v = cJSON_GetObjectItem(root, "sleep_minutes"))) g_ctl->SetSleepMinutes(v->valueint);
    if (cJSON_IsNumber(v = cJSON_GetObjectItem(root, "nap_minutes"))) g_ctl->SetNapMinutes(v->valueint);
    {
        cJSON* ns = cJSON_GetObjectItem(root, "night_start");
        cJSON* ne = cJSON_GetObjectItem(root, "night_end");
        if (cJSON_IsNumber(ns) || cJSON_IsNumber(ne)) {
            auto cur = g_ctl->settings();
            g_ctl->SetNightHours(cJSON_IsNumber(ns) ? ns->valueint : cur.night_start,
                                 cJSON_IsNumber(ne) ? ne->valueint : cur.night_end);
        }
    }
    if (cJSON_IsNumber(v = cJSON_GetObjectItem(root, "rotation"))) g_ctl->SetRotation(v->valueint);
    std::string name = GetString(root, "name", 24);
    if (!name.empty()) g_ctl->SetName(name);
    cJSON_Delete(root);
    return SendJson(req, g_ctl->StatusJson());
}

esp_err_t Time(httpd_req_t* req) {
    cJSON* root = ReadJson(req);
    if (!root) return ESP_OK;
    cJSON* epoch = cJSON_GetObjectItem(root, "epoch");
    cJSON* tz = cJSON_GetObjectItem(root, "tz_offset_min");
    if (!cJSON_IsNumber(epoch) || epoch->valuedouble < 1.6e9) {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "epoch (seconds) required");
    }
    int tz_min = cJSON_IsNumber(tz) ? tz->valueint : 0;
    if (tz_min < -14 * 60 || tz_min > 14 * 60) tz_min = 0;
    g_ctl->SetTime(static_cast<int64_t>(epoch->valuedouble), tz_min);
    cJSON_Delete(root);
    return SendJson(req, "{\"ok\":true}");
}

esp_err_t Action(httpd_req_t* req) {
    cJSON* root = ReadJson(req);
    if (!root) return ESP_OK;
    std::string expr = GetString(root, "expression");
    std::string event = GetString(root, "event");
    std::string screen = GetString(root, "screen");
    cJSON_Delete(root);
    if (!expr.empty()) g_ctl->DebugExpression(expr);
    if (!event.empty()) g_ctl->DebugEvent(event);
    if (!screen.empty()) g_ctl->DebugScreen(screen);
    return SendJson(req, "{\"ok\":true}");
}

esp_err_t Snapshot(httpd_req_t* req) {
    std::string jpeg;
    auto display = Board::GetInstance().GetDisplay();
    if (!display->SnapshotToJpeg(jpeg, 70)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "snapshot failed");
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, jpeg.data(), jpeg.size());
}

}  // namespace

void PetWeb::Start(PetController* controller) {
    if (server_) return;
    g_ctl = controller;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 12;
    cfg.lru_purge_enable = true;
    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server failed to start");
        return;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = Index, .user_ctx = nullptr},
        {.uri = "/api/status", .method = HTTP_GET, .handler = Status, .user_ctx = nullptr},
        {.uri = "/api/themes", .method = HTTP_GET, .handler = Themes, .user_ctx = nullptr},
        {.uri = "/api/snapshot", .method = HTTP_GET, .handler = Snapshot, .user_ctx = nullptr},
        {.uri = "/api/settings", .method = HTTP_POST, .handler = Settings, .user_ctx = nullptr},
        {.uri = "/api/time", .method = HTTP_POST, .handler = Time, .user_ctx = nullptr},
        {.uri = "/api/action", .method = HTTP_POST, .handler = Action, .user_ctx = nullptr},
    };
    for (const auto& u : uris) httpd_register_uri_handler(server, &u);
    server_ = server;

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("deskbot");
        mdns_instance_name_set("DeskBot");
        mdns_service_add("DeskBot", "_http", "_tcp", 80, nullptr, 0);
    }
    ESP_LOGI(TAG, "Settings page at http://deskbot.local");
}

void PetWeb::Stop() {
    if (!server_) return;
    httpd_stop(static_cast<httpd_handle_t>(server_));
    mdns_free();
    server_ = nullptr;
    ESP_LOGI(TAG, "Settings page stopped");
}

}  // namespace pet
