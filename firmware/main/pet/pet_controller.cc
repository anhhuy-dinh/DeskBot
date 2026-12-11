#include "pet_controller.h"

#include <cJSON.h>
#include <algorithm>
#include <dirent.h>
#include <driver/sdmmc_host.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/task.h>
#include <sdmmc_cmd.h>
#include <sys/time.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "application.h"
#include "audio_codec.h"
#include "backlight.h"
#include "board.h"
#include "pet_debug.h"
#include "pet_display.h"
#include "qmi8658.h"
#include "settings.h"
#include "theme_code.h"
#include "sfx.h"
#include "wifi_manager.h"
#if CONFIG_PET_MUSE
#include "muse/muse_control.h"
#include "muse/muse_glue.h"
#include "muse/muse_pairing.h"
#include "muse/muse_store.h"
#include "muse/muse_talk.h"
#include "muse/muse_voice.h"
#endif

#define TAG "PetController"

namespace pet {
namespace {

constexpr const char* kSettingsNs = "pet";

std::string CustomKey(int slot) { return "cth" + std::to_string(slot); }

// Names a custom or SD theme must not take: the built-ins', and the console words after
// "theme" (alone or followed by a space, as "theme try me" would mean "preview me").
bool ReservedThemeName(const std::string& name) {
    if (BuiltinThemeIndex(name) >= 0) return true;
    for (std::string w : {"add", "list", "remove", "code", "try"}) {
        if (name == w || name.rfind(w + " ", 0) == 0) return true;
    }
    return false;
}
constexpr const char* kSdMount = "/sdcard";
constexpr uint32_t kTickMs = 20;           // IMU / main loop period
constexpr uint32_t kUiTimeoutMs = 90000;   // apps fall back to the face when untouched
constexpr int kSleepBrightness = 6;
constexpr uint32_t kWebHoldOffMs = 20000;  // keep the page server off while Wi-Fi setup starts

void ApplyTz(int tz_offset_min) {
    // POSIX TZ offsets are inverted: UTC+7 is "UTC-7".
    char tz[32];
    int off = -tz_offset_min;
    snprintf(tz, sizeof(tz), "UTC%c%d:%02d", off >= 0 ? '+' : '-', std::abs(off) / 60, std::abs(off) % 60);
    setenv("TZ", tz, 1);
    tzset();
}

}  // namespace

PetController& PetController::GetInstance() {
    static PetController instance;
    return instance;
}

PetSettings PetController::settings() const {
    std::lock_guard<std::mutex> g(state_mutex_);
    return settings_;
}

uint32_t PetController::NowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

MoodConfig PetController::MoodConfigFor(int sleep_minutes, int nap_minutes) const {
    MoodConfig c;
    c.nap_ms = static_cast<uint32_t>(std::max(0, nap_minutes)) * 60000u;
    uint32_t sleep_ms = static_cast<uint32_t>(std::max(1, sleep_minutes)) * 60000u;
    c.sleep_ms = sleep_ms;
    c.sleepy_ms = sleep_ms * 2 / 3;
    c.bored_ms = sleep_ms / 3;
    return c;
}

void PetController::Start(const PetHal& hal) {
    if (started_) return;
    hal_ = hal;
    queue_ = xQueueCreate(16, sizeof(Msg));

    LoadSettings();
    LoadCustomThemes();
    MountSdAndLoadThemes();
    RebuildThemes();

    rtc_ = std::make_unique<Pcf85063>(hal_.i2c_bus);
    {
        ApplyTz(settings_.tz_min);
    }
    if (rtc_->LoadSystemTime()) ESP_LOGI(TAG, "Time restored from RTC");

    imu_ = std::make_unique<Qmi8658>(hal_.i2c_bus, hal_.imu_addr);
    if (!imu_->Init()) ESP_LOGW(TAG, "IMU not available; motion reactions disabled");

    {
        std::lock_guard<std::mutex> g(state_mutex_);
        mood_.SetConfig(MoodConfigFor(settings_.sleep_minutes, settings_.nap_minutes));
        mood_.OnStimulus(Stimulus::ButtonPoke, NowMs());  // start awake
    }

    hal_.display->SetRotationCw(settings_.rotation);
    {
        DisplayLockGuard lock(hal_.display);
        ui_.Create(hal_.display->screen(), hal_.display->width(), hal_.display->height(), this);
        ApplyTheme(themes_[theme_index_]);  // RebuildThemes found the saved theme
        InstallTouchHandler();
        hal_.display->eyes().SetMouthEnabled(settings_.mouth);
        hal_.display->eyes().React(Expression::Joy, 1500);  // hello!
    }

    started_ = true;
    sfx_queue_ = xQueueCreate(4, sizeof(uint8_t));
    xTaskCreatePinnedToCore(SfxTaskEntry, "pet_sfx", 4096, this, 3, nullptr, 0);
    xTaskCreatePinnedToCore(TaskEntry, "pet", 6144, this, 4, nullptr, 0);
    StartDebugConsole(hal_.display);
#if CONFIG_PET_MUSE
    // Muse Link setup over BLE: only while unpaired, and only with an SDK token to hand
    // the app (`muse pair` starts it by hand).
    muse::SetConfirmPromptCallback([this](bool show) { muse_prompt_want_ = show ? 1 : 0; });
    muse::SetPairedCallback([this] { muse_paired_ = true; });
    if (!muse::IsPaired() && !muse::SdkToken().empty()) muse::StartPairing();
    // The Muse chat session (its own PSRAM-stack task): connects once Wi-Fi is up.
    if (muse::IsPaired()) muse::StartChat();
    // The Muse Link control session (registers the bot so Muse sees it online): starts
    // once Wi-Fi is up and stays connected.
    if (muse::IsPaired()) muse::StartLink();
    muse::StartKeptBle();  // paired and "keep BLE on": the app still sees the bot
    // Muse's replies spoken aloud (Gemini TTS, when a key is set): its settings come from
    // NVS here, on an internal-RAM stack; its task never reads flash.
    muse::voice::Init();
#endif
    ESP_LOGI(TAG, "Pet started (theme=%s, sd=%d)", settings_.theme.c_str(), sd_mounted_);
}

void PetController::LoadSettings() {
    Settings s(kSettingsNs);
    settings_.name = s.GetString("name", settings_.name);
    settings_.theme = s.GetString("theme", settings_.theme);
    settings_.sound = s.GetBool("sound", settings_.sound);
    settings_.sleep_minutes = std::clamp<int>(s.GetInt("sleep_min", settings_.sleep_minutes), 1, 120);
    settings_.nap_minutes = std::clamp<int>(s.GetInt("nap_min", settings_.nap_minutes), 0, 120);
    settings_.night_start = std::clamp<int>(s.GetInt("night_s", settings_.night_start), 0, 23);
    settings_.night_end = std::clamp<int>(s.GetInt("night_e", settings_.night_end), 0, 23);
    settings_.rotation = s.GetInt("rotation", settings_.rotation);
    settings_.mouth = s.GetBool("mouth", settings_.mouth);
    settings_.alarm_on = s.GetBool("alarm_on", settings_.alarm_on);
    settings_.alarm_hour = s.GetInt("alarm_h", settings_.alarm_hour);
    settings_.alarm_minute = s.GetInt("alarm_m", settings_.alarm_minute);
    settings_.tz_min = std::clamp<int>(s.GetInt("tz_min", 0), -14 * 60, 14 * 60);
    alarm_.Set(settings_.alarm_on, settings_.alarm_hour, settings_.alarm_minute);
    settings_.brightness = Settings("display").GetInt("brightness", 75);
    if (auto codec = Board::GetInstance().GetAudioCodec()) settings_.volume = codec->output_volume();
}

// ------------------------------------------------------------------ SD card + themes

void PetController::MountSdAndLoadThemes() {
    if (hal_.sd_clk == GPIO_NUM_NC) return;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = hal_.sd_clk;
    slot.cmd = hal_.sd_cmd;
    slot.d0 = hal_.sd_d0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t mount = {};
    mount.format_if_mount_failed = false;
    mount.max_files = 4;
    mount.allocation_unit_size = 16 * 1024;
    sdmmc_card_t* card = nullptr;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(kSdMount, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No SD card (%s)", esp_err_to_name(err));
        return;
    }
    sd_mounted_ = true;
    ESP_LOGI(TAG, "SD card mounted: %s, %llu MB", card->cid.name,
             (unsigned long long)card->csd.capacity * card->csd.sector_size / (1024 * 1024));

    // Custom themes: /sdcard/themes/<name>.json, either a theme code (as made on the
    // website)
    //   {"code":"v1;n=ocean;e=2EC4FF;a=FF70A6;s=110;r=80;x=bow"}
    // or keys:
    //   {"name":"ocean","eye":"#2EC4FF","accent":"#FF70A6","background":"#000000",
    //    "size":1.1,"roundness":0.8,"eye_w":1.0,"eye_h":1.0,"spacing":98,"glint":true,
    //    "shading":true,"mouth":"line","mouth_thickness":10,"mouth_width":1.0,
    //    "accessories":["bow","glasses"]}    ("ribbon":true still means the bow)
    DIR* dir = opendir("/sdcard/themes");
    if (!dir) return;
    while (struct dirent* ent = readdir(dir)) {
        const char* dot = strrchr(ent->d_name, '.');
        if (!dot || strcasecmp(dot, ".json") != 0) continue;
        char path[300];
        snprintf(path, sizeof(path), "/sdcard/themes/%s", ent->d_name);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        char buf[512];
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';
        cJSON* root = cJSON_Parse(buf);
        if (!root) {
            ESP_LOGW(TAG, "Bad theme JSON: %s", path);
            continue;
        }
        EyeTheme t;
        cJSON* code = cJSON_GetObjectItem(root, "code");
        if (cJSON_IsString(code)) {
            bool parsed = ParseThemeCode(code->valuestring, &t) && !ReservedThemeName(t.name);
            cJSON_Delete(root);
            if (!parsed) {
                ESP_LOGW(TAG, "Bad theme code in %s", path);
                continue;
            }
            sd_themes_.push_back(t);
            ESP_LOGI(TAG, "Loaded SD theme '%s'", t.name.c_str());
            continue;
        }
        auto str = [&](const char* key) {
            cJSON* v = cJSON_GetObjectItem(root, key);
            return cJSON_IsString(v) ? std::string(v->valuestring) : std::string();
        };
        auto num = [&](const char* key, float def) {
            cJSON* v = cJSON_GetObjectItem(root, key);
            return cJSON_IsNumber(v) ? static_cast<float>(v->valuedouble) : def;
        };
        t.name = str("name");
        if (t.name.empty()) t.name = std::string(ent->d_name, dot - ent->d_name);
        if (!ValidThemeName(t.name) || ReservedThemeName(t.name)) {
            // Names travel in theme codes and console replies: same rules as a code's.
            ESP_LOGW(TAG, "Theme %s: name must be 1-16 of A-Z a-z 0-9 space _ - and not taken", path);
            cJSON_Delete(root);
            continue;
        }
        bool ok = ParseHexColor(str("eye"), t.eye);
        ParseHexColor(str("accent"), t.accent);
        ParseHexColor(str("background"), t.bg);
        t.size = std::fmin(1.3f, std::fmax(0.6f, num("size", 1.0f)));
        t.roundness = std::fmin(1.5f, std::fmax(0.1f, num("roundness", 1.0f)));
        t.eye_w = std::fmin(1.3f, std::fmax(0.7f, num("eye_w", 1.0f)));
        t.eye_h = std::fmin(1.3f, std::fmax(0.7f, num("eye_h", 1.0f)));
        t.spacing = static_cast<int>(std::fmin(130.0f, std::fmax(70.0f, num("spacing", 98.0f))));
        t.mouth_thickness = static_cast<int>(std::fmin(16.0f, std::fmax(5.0f, num("mouth_thickness", 10.0f))));
        t.mouth_width = std::fmin(1.4f, std::fmax(0.6f, num("mouth_width", 1.0f)));
        auto flag = [&](const char* key, bool def) {
            cJSON* v = cJSON_GetObjectItem(root, key);
            return cJSON_IsBool(v) ? cJSON_IsTrue(v) : def;
        };
        t.glint = flag("glint", true);
        t.shading = flag("shading", true);
        std::string mouth = str("mouth");
        if (mouth == "cat") t.mouth = MouthStyle::Cat;
        else if (mouth == "none") t.mouth = MouthStyle::None;
        if (flag("ribbon", false)) t.accessories |= kAccBow;
        cJSON* acc = cJSON_GetObjectItem(root, "accessories");
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, acc) {
            for (int b = 0; cJSON_IsString(item) && b < kAccessoryCount; ++b) {
                if (strcmp(item->valuestring, AccessoryName(b)) == 0) t.accessories |= 1u << b;
            }
        }
        cJSON_Delete(root);
        if (!ok) {
            ESP_LOGW(TAG, "Theme %s needs an \"eye\" colour", path);
            continue;
        }
        sd_themes_.push_back(t);
        ESP_LOGI(TAG, "Loaded SD theme '%s'", t.name.c_str());
    }
    closedir(dir);
}

std::vector<std::string> PetController::ThemeNames() const {
    std::vector<std::string> names;
    if (!hal_.display) return names;
    DisplayLockGuard lock(hal_.display);
    for (const auto& t : themes_) names.push_back(t.name);
    return names;
}

void PetController::LoadCustomThemes() {
    Settings s(kSettingsNs);
    for (int i = 0; i < kMaxCustomThemes; ++i) {
        std::string code = s.GetString(CustomKey(i));
        EyeTheme t;
        // A code this firmware cannot read keeps its slot (a newer firmware may), unused.
        if (!code.empty() && !ParseThemeCode(code, &t)) ESP_LOGW(TAG, "Custom theme %d unreadable", i);
        custom_codes_[i] = code;
    }
}

void PetController::RebuildThemes() {
    std::string worn;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        worn = settings_.theme;
    }
    themes_.clear();
    for (int i = 0; i < BuiltinThemeCount(); ++i) themes_.push_back(BuiltinTheme(i));
    for (const std::string& code : custom_codes_) {
        EyeTheme t;
        if (!code.empty() && ParseThemeCode(code, &t)) themes_.push_back(t);
    }
    for (const EyeTheme& t : sd_themes_) themes_.push_back(t);
    int idx = 0;
    for (size_t i = 0; i < themes_.size(); ++i) {
        if (themes_[i].name == worn) {
            idx = static_cast<int>(i);
            break;
        }
    }
    std::lock_guard<std::mutex> g(state_mutex_);
    theme_index_ = idx;
}

PetController::ThemeAddResult PetController::AddCustomTheme(const std::string& code, std::string* name) {
    EyeTheme t;
    if (!ParseThemeCode(code, &t)) return ThemeAddResult::BadCode;
    if (ReservedThemeName(t.name)) return ThemeAddResult::ReservedName;
    if (!hal_.display) return ThemeAddResult::Full;
    std::string canonical = FormatThemeCode(t);
    int slot = -1;
    {
        DisplayLockGuard lock(hal_.display);
        for (int i = 0; i < kMaxCustomThemes && slot < 0; ++i) {
            EyeTheme old;
            if (!custom_codes_[i].empty() && ParseThemeCode(custom_codes_[i], &old) && old.name == t.name) slot = i;
        }
        for (int i = 0; i < kMaxCustomThemes && slot < 0; ++i) {
            if (custom_codes_[i].empty()) slot = i;
        }
        if (slot < 0) return ThemeAddResult::Full;
        custom_codes_[slot] = canonical;
        RebuildThemes();
    }
    // Saved outside the display lock (a flash write can take a while). Wearing the new
    // theme rebuilds every page, the gallery included.
    Settings(kSettingsNs, true).SetString(CustomKey(slot), canonical);
    if (name) *name = t.name;
    SetThemeByName(t.name, true);
    return ThemeAddResult::Ok;
}

bool PetController::RemoveCustomTheme(const std::string& name) {
    if (!hal_.display) return false;
    bool worn = false;
    int slot = -1;
    {
        DisplayLockGuard lock(hal_.display);
        for (int i = 0; i < kMaxCustomThemes && slot < 0; ++i) {
            EyeTheme t;
            if (!custom_codes_[i].empty() && ParseThemeCode(custom_codes_[i], &t) && t.name == name) slot = i;
        }
        if (slot < 0) return false;
        custom_codes_[slot].clear();
        {
            std::lock_guard<std::mutex> g(state_mutex_);
            worn = settings_.theme == name;
        }
        RebuildThemes();
        if (!worn) ui_.ThemesChanged();  // else wearing another theme rebuilds the pages
    }
    Settings(kSettingsNs, true).EraseKey(CustomKey(slot));
    // An SD theme of the same name, if any, now takes its place; else the first theme.
    if (worn && !SetThemeByName(name, true)) SetThemeByName(BuiltinTheme(0).name, true);
    return true;
}

std::vector<std::pair<std::string, std::string>> PetController::ThemeCodes() const {
    std::vector<std::pair<std::string, std::string>> out;
    if (!hal_.display) return out;
    DisplayLockGuard lock(hal_.display);
    size_t custom = 0;
    for (const std::string& c : custom_codes_) {
        EyeTheme t;
        if (!c.empty() && ParseThemeCode(c, &t)) ++custom;
    }
    for (size_t i = 0; i < themes_.size(); ++i) {
        size_t b = static_cast<size_t>(BuiltinThemeCount());
        const char* kind = i < b ? "builtin" : i < b + custom ? "custom" : "sd";
        out.push_back({kind, FormatThemeCode(themes_[i])});
    }
    return out;
}

std::string PetController::WornThemeCode() const {
    if (!hal_.display) return std::string();
    DisplayLockGuard lock(hal_.display);
    int idx;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        idx = theme_index_;
    }
    return idx >= 0 && idx < static_cast<int>(themes_.size()) ? FormatThemeCode(themes_[idx]) : std::string();
}

void PetController::ApplyTheme(const EyeTheme& t) {
    // Caller holds the display lock.
    hal_.display->eyes().SetTheme(t);
    ui_.SetAccent(t.eye);
}

void PetController::CycleTheme() {
    std::string next;
    {
        DisplayLockGuard lock(hal_.display);
        if (themes_.empty()) return;
        next = themes_[(theme_index_ + 1) % themes_.size()].name;
    }
    SetThemeByName(next, true);
}

bool PetController::SetThemeByName(const std::string& name, bool persist) {
    if (!hal_.display) return false;
    bool found = false;
    {
        DisplayLockGuard lock(hal_.display);  // themes_ may change in another task otherwise
        for (size_t i = 0; i < themes_.size() && !found; ++i) {
            if (themes_[i].name != name) continue;
            {
                std::lock_guard<std::mutex> g(state_mutex_);
                theme_index_ = static_cast<int>(i);
                settings_.theme = name;
            }
            ApplyTheme(themes_[i]);
            ui_.RefreshMenu();
            found = true;
        }
    }
    // Saved outside the display lock: a flash write must not stall drawing.
    if (found && persist) Settings(kSettingsNs, true).SetString("theme", name);
    return found;
}

bool PetController::PreviewThemeCode(const std::string& code) {
    EyeTheme t;
    if (!ParseThemeCode(code, &t)) return false;
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        ApplyTheme(t);
    }
    return true;
}

void PetController::SetBrightness(int value, bool persist) {
    value = std::max(5, std::min(100, value));
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.brightness = value;
    }
    dimmed_ = false;
    if (hal_.backlight) hal_.backlight->SetBrightness(value, persist);
}

void PetController::SetVolume(int value, bool persist) {
    value = std::max(0, std::min(100, value));
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.volume = value;
    }
    if (!persist) return;  // only touch the codec/NVS when the slider is released
    if (auto codec = Board::GetInstance().GetAudioCodec()) codec->SetOutputVolume(value);
    PlaySfx(Sound::Pop);
}

void PetController::SetSound(bool on) {
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.sound = on;
    }
    Settings(kSettingsNs, true).SetBool("sound", on);
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        ui_.RefreshMenu();
    }
}

void PetController::SetName(const std::string& name) {
    if (name.empty() || name.size() > 24) return;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.name = name;
    }
    Settings(kSettingsNs, true).SetString("name", name);
}

void PetController::SetSleepMinutes(int minutes) {
    minutes = std::max(1, std::min(120, minutes));
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.sleep_minutes = minutes;
        mood_.SetConfig(MoodConfigFor(minutes, settings_.nap_minutes));
    }
    Settings(kSettingsNs, true).SetInt("sleep_min", minutes);
}

void PetController::SetNapMinutes(int minutes) {
    minutes = std::max(0, std::min(120, minutes));
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.nap_minutes = minutes;
        mood_.SetConfig(MoodConfigFor(settings_.sleep_minutes, minutes));
    }
    Settings(kSettingsNs, true).SetInt("nap_min", minutes);
}

void PetController::SetNightHours(int start, int end) {
    start = std::clamp(start, 0, 23);
    end = std::clamp(end, 0, 23);
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.night_start = start;
        settings_.night_end = end;
    }
    Settings st(kSettingsNs, true);
    st.SetInt("night_s", start);
    st.SetInt("night_e", end);
}

void PetController::SetRotation(int degrees_cw) {
    degrees_cw = ((degrees_cw % 360) + 360) % 360 / 90 * 90;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.rotation = degrees_cw;
    }
    Settings(kSettingsNs, true).SetInt("rotation", degrees_cw);
    if (hal_.display) {
        hal_.display->SetRotationCw(degrees_cw);
        DisplayLockGuard lock(hal_.display);
        ui_.RefreshMenu();
    }
}

void PetController::SetTime(int64_t epoch_s, int tz_offset_min) {
    struct timeval tv = {.tv_sec = static_cast<time_t>(epoch_s), .tv_usec = 0};
    settimeofday(&tv, nullptr);
    SetTimeZone(tz_offset_min);
    if (rtc_) rtc_->SaveSystemTime();
    ESP_LOGI(TAG, "Time set (tz %+d min)", tz_offset_min);
}

void PetController::SetTimeZone(int tz_offset_min) {
    tz_offset_min = std::clamp<int>(tz_offset_min, -14 * 60, 14 * 60);
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.tz_min = tz_offset_min;
    }
    Settings(kSettingsNs, true).SetInt("tz_min", tz_offset_min);
    ApplyTz(tz_offset_min);
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        ui_.RefreshMenu();
    }
}

void PetController::SetLocalTime(int year, int month, int day, int hour, int minute) {
    struct tm t = {};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = minute;
    t.tm_isdst = -1;
    time_t epoch = mktime(&t);  // interprets the fields in the configured time zone
    if (epoch < 0) return;
    struct timeval tv = {.tv_sec = epoch, .tv_usec = 0};
    settimeofday(&tv, nullptr);
    if (rtc_) rtc_->SaveSystemTime();
    ESP_LOGI(TAG, "Time set on device: %04d-%02d-%02d %02d:%02d", year, month, day, hour, minute);
}

void PetController::SetMouth(bool on) {
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        settings_.mouth = on;
    }
    Settings(kSettingsNs, true).SetBool("mouth", on);
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        hal_.display->eyes().SetMouthEnabled(on);
        ui_.RefreshMenu();
    }
}

void PetController::CycleSleepMinutes() {
    static const int kOptions[] = {1, 3, 5, 10, 30, 60};
    int cur = settings().sleep_minutes, next = kOptions[0];
    for (int o : kOptions) {
        if (o > cur) {
            next = o;
            break;
        }
    }
    SetSleepMinutes(next);
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        ui_.RefreshMenu();
    }
}

void PetController::CycleNapMinutes() {
    static const int kOptions[] = {0, 1, 5, 10, 30, 60};  // 0: never
    int cur = settings().nap_minutes, next = kOptions[0];
    for (int o : kOptions) {
        if (o > cur) {
            next = o;
            break;
        }
    }
    SetNapMinutes(next);
    if (hal_.display) {
        DisplayLockGuard lock(hal_.display);
        ui_.RefreshMenu();
    }
}

void PetController::SetAlarm(bool on, int hour, int minute) {
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        alarm_.Set(on, hour, minute);
        settings_.alarm_on = on;
        settings_.alarm_hour = alarm_.hour();
        settings_.alarm_minute = alarm_.minute();
    }
    Settings s(kSettingsNs, true);
    s.SetBool("alarm_on", on);
    s.SetInt("alarm_h", alarm_.hour());
    s.SetInt("alarm_m", alarm_.minute());
    snooze_at_ = 0;
    ESP_LOGI(TAG, "Alarm %s %02d:%02d", on ? "on" : "off", alarm_.hour(), alarm_.minute());
}

void PetController::StopAlarm() {
    ringing_until_ = 0;
    snooze_at_ = 0;
}

void PetController::SnoozeAlarm() {
    ringing_until_ = 0;
    snooze_at_ = NowMs() + 5 * 60 * 1000;
}

// Runs in the pet task once per second, before the display work.
void PetController::CheckAlarm(uint32_t now) {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    bool due = false;
    if (lt.tm_year + 1900 >= 2025) {
        std::lock_guard<std::mutex> g(state_mutex_);
        due = alarm_.Check(lt.tm_year * 1000 + lt.tm_yday, lt.tm_hour, lt.tm_min);
        if (due) {
            mood_.OnStimulus(Stimulus::ButtonPoke, now);  // wakes the pet up
            alarm_ringing_message_ = true;
        }
    }
    if (ring_request_.exchange(false)) due = true;
    uint32_t snooze = snooze_at_;
    if (snooze != 0 && static_cast<int32_t>(now - snooze) >= 0) {
        snooze_at_ = 0;
        due = true;
    }
    if (due) {
        ringing_until_ = now + 60000;  // ring for at most a minute
        ring_started_ = true;
        next_ring_sound_ = now;
    }
    uint32_t until = ringing_until_;
    if (until != 0) {
        if (static_cast<int32_t>(now - until) >= 0) {
            ringing_until_ = 0;
        } else if (static_cast<int32_t>(now - next_ring_sound_) >= 0) {
            next_ring_sound_ = now + 2000;
            // Ring even when sound effects are muted: an alarm must be heard.
            auto codec = Board::GetInstance().GetAudioCodec();
            if (codec && sfx_queue_) {
                uint8_t code = static_cast<uint8_t>(Sound::Alarm);
                xQueueSend(sfx_queue_, &code, 0);
            }
        }
    }
}

bool PetController::SdUsage(uint64_t& total, uint64_t& free_bytes) const {
    if (!sd_mounted_) return false;
    return esp_vfs_fat_info(kSdMount, &total, &free_bytes) == ESP_OK;
}

void PetController::RequestWifiConfig() { Post({MsgKind::WifiConfig, 0, 0}); }

void PetController::EnterWifiConfigNow() {
    // xiaozhi's setup portal needs port 80: stop the phone page first (from the pet task,
    // never while holding the display lock, because httpd_stop waits for running handlers).
    web_hold_off_until_ = NowMs() + kWebHoldOffMs;
    web_.Stop();
    if (hal_.enter_wifi_config) hal_.enter_wifi_config();
}

bool PetController::Battery(int& level, bool& charging) {
    if (!hal_.battery) return false;
    return hal_.battery(level, charging);
}

void PetController::PlaySfx(Sound s) {
    if (s == Sound::None || !sfx_queue_) return;
    uint8_t code = static_cast<uint8_t>(s);
    xQueueSend(sfx_queue_, &code, 0);  // drop the sound if several are already waiting
}

void PetController::SfxTaskEntry(void* arg) {
    auto* self = static_cast<PetController*>(arg);
    uint8_t code;
    while (true) {
        if (xQueueReceive(self->sfx_queue_, &code, portMAX_DELAY) == pdTRUE) {
            self->PlaySoundNow(static_cast<Sound>(code));
        }
    }
}

void PetController::PlaySoundNow(Sound s) {
    if (!settings().sound && s != Sound::Alarm) return;
    auto codec = Board::GetInstance().GetAudioCodec();
    if (!codec) return;
    int rate = codec->output_sample_rate() > 0 ? codec->output_sample_rate() : 24000;
    // Procedural sound effects (core/sfx.cc): no audio files, a little random pitch each time.
    auto pcm = SynthesizeSfx(s, rate, esp_random());
    Application::GetInstance().GetAudioService().PlayPcm(std::move(pcm));
}

// ------------------------------------------------------------------ messages

void PetController::Post(const Msg& m) {
    if (queue_) xQueueSend(queue_, &m, 0);
}

void PetController::OnButtonClick() { Post({MsgKind::Button, 0, 0}); }
void PetController::PostStimulus(Stimulus s) { Post({MsgKind::Stimulus, static_cast<uint8_t>(s), 0}); }
void PetController::PostScreen(Screen s) { Post({MsgKind::Screen, static_cast<uint8_t>(s), 0}); }
void PetController::PostExpression(Expression e, uint32_t hold_ms) {
    Post({MsgKind::Expression, static_cast<uint8_t>(e), static_cast<uint16_t>(std::min<uint32_t>(hold_ms, 60000))});
}

void PetController::OnScreenChanged(Screen s) {
    hal_.display->eyes().SetVisible(s == Screen::Eyes);
}

void PetController::OnGameResult(Stimulus result) {
    // Runs in LVGL context; mood + eyes are updated when the face is shown again.
    PostStimulus(result);
}

void PetController::HandleMsg(const Msg& m, uint32_t now) {
    switch (m.kind) {
        case MsgKind::Gesture:
            HandleGesture(static_cast<TouchGesture>(m.code), now);
            break;
        case MsgKind::Stimulus:
            ApplyStimulus(static_cast<Stimulus>(m.code), now);
            break;
        case MsgKind::Motion:
            HandleMotion(static_cast<MotionEvent>(m.code), now);
            break;
        case MsgKind::Sound:
            PlaySoundNow(static_cast<Sound>(m.code));
            break;
        case MsgKind::WifiConfig:
            EnterWifiConfigNow();
            break;
        case MsgKind::Expression: {
            DisplayLockGuard lock(hal_.display);
            hal_.display->eyes().React(static_cast<Expression>(m.code), m.arg);
            break;
        }
        case MsgKind::Screen: {
            DisplayLockGuard lock(hal_.display);
            ui_.Show(static_cast<Screen>(m.code));
            break;
        }
        case MsgKind::Button: {
            DisplayLockGuard lock(hal_.display);
            if (ui_.current() != Screen::Eyes) {
                ui_.Show(Screen::Eyes);
            } else {
                ApplyStimulus(Stimulus::ButtonPoke, now);
            }
            break;
        }
    }
}

void PetController::ApplyStimulus(Stimulus s, uint32_t now) {
    Reaction r;
    Expression base;
    int brightness;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        r = mood_.OnStimulus(s, now);
        base = mood_.BaseExpression(now);
        brightness = settings_.brightness;
    }
    if (!r.valid) return;
    PlaySfx(r.sound);
    DisplayLockGuard lock(hal_.display);
    auto& eyes = hal_.display->eyes();
    if (dimmed_) {
        dimmed_ = false;
        if (hal_.backlight) hal_.backlight->SetBrightness(brightness);
    }
    eyes.SetBaseExpression(base);
    eyes.React(r.expr, r.hold_ms);
}

void PetController::HandleGesture(TouchGesture g, uint32_t now) {
    switch (g) {
        case TouchGesture::Tap:
            if (!HandleTalkTap(now)) ApplyStimulus(Stimulus::Tap, now);
            break;
        case TouchGesture::DoubleTap: {
            // Its first tap came as a Tap: when that tap cancelled, ended or dismissed a
            // turn, the double tap meant "stop", not "talk again".
            constexpr uint32_t kWindowMs = TouchGestureTracker::kDoubleTapMs + TouchGestureTracker::kTapMaxMs;
            bool after_talk_tap = talk_tap_at_ && now - talk_tap_at_ <= kWindowMs;
            talk_tap_at_ = 0;
            if (!after_talk_tap) StartTalk(now, true);
            break;
        }
        case TouchGesture::Pet: ApplyStimulus(Stimulus::Pet, now); break;
        case TouchGesture::LongPress: ApplyStimulus(Stimulus::LongPress, now); break;
        case TouchGesture::SwipeLeft: {  // right-to-left: the app gallery
            PlaySfx(Sound::Pop);
            DisplayLockGuard lock(hal_.display);
            ui_.Show(Screen::Apps);
            break;
        }
        case TouchGesture::SwipeRight: {  // left-to-right: the theme gallery
            PlaySfx(Sound::Pop);
            DisplayLockGuard lock(hal_.display);
            ui_.Show(Screen::Themes);
            break;
        }
        case TouchGesture::SwipeUp: {  // the clock slides up; swipe down to go back
            PlaySfx(Sound::Pop);
            DisplayLockGuard lock(hal_.display);
            ui_.Show(Screen::Clock);
            break;
        }
        case TouchGesture::SwipeDown: {
            {
                std::lock_guard<std::mutex> g(state_mutex_);
                mood_.OnStimulus(Stimulus::Tap, now);
            }
            DisplayLockGuard lock(hal_.display);
            hal_.display->eyes().LookAt(0, 1.0f, 900);
            break;
        }
        case TouchGesture::None: break;
    }
}

void PetController::HandleMotion(MotionEvent e, uint32_t now) {
    ESP_LOGI(TAG, "Motion event %d", static_cast<int>(e));
    if (e == MotionEvent::Shake) {
        DisplayLockGuard lock(hal_.display);
        if (ui_.HandleShake()) {
                    return;
        }
    }
    switch (e) {
        case MotionEvent::Shake: ApplyStimulus(Stimulus::Shake, now); break;
        case MotionEvent::Knock: ApplyStimulus(Stimulus::Knock, now); break;
        case MotionEvent::PickedUp: ApplyStimulus(Stimulus::PickedUp, now); break;
        case MotionEvent::PutDown: ApplyStimulus(Stimulus::PutDown, now); break;
        case MotionEvent::UpsideDown: ApplyStimulus(Stimulus::UpsideDown, now); break;
        case MotionEvent::Upright: ApplyStimulus(Stimulus::Upright, now); break;
        case MotionEvent::FreeFall: ApplyStimulus(Stimulus::FreeFall, now); break;
        case MotionEvent::None: break;
    }
}

// ------------------------------------------------------------------ talking to Muse

void PetController::WakeScreen() {
    if (!dimmed_) return;
    dimmed_ = false;
    if (hal_.backlight) hal_.backlight->SetBrightness(settings().brightness);
}

#if CONFIG_PET_MUSE
namespace {
namespace talk = muse::talk;
// A tap this soon after the note's first frame cancels (ListeningMs); muse_talk also
// treats a tap-ended note under 0.5 s of audio as a cancel, so a tap never says "too short".
constexpr uint32_t kTalkCancelMs = 500;
constexpr uint32_t kTalkHintMs = 2500;        // "Muse isn't connected"
constexpr uint32_t kTalkErrorMs = 3000;
constexpr uint32_t kTalkReplyLingerMs = 4000; // the last caption page after the reply
// A spoken reply whose speech hasn't started this long after its text shows the captions.
constexpr uint32_t kTalkSpeechWaitMs = 10000;
}  // namespace

PetController::TalkStart PetController::StartTalk(uint32_t now, bool by_touch) {
    if (!MusePaired()) {  // never set up: a double tap is just two taps
        ESP_LOGI(TAG, "Muse talk: not paired");
        if (by_touch) ApplyStimulus(Stimulus::Tap, now);
        return TalkStart::NotPaired;
    }
    // The chat session failed to start earlier (StartChat frees it then): try again.
    if (!muse::ChatStarted()) muse::StartChat();
    talk::StartResult r = talk::Start();
    TalkStart out = r == talk::StartResult::kStarted  ? TalkStart::Started
                    : r == talk::StartResult::kBusy   ? TalkStart::Busy
                    : r == talk::StartResult::kNotReady ? TalkStart::NotConnected
                                                        : TalkStart::NoMemory;
    ESP_LOGI(TAG, "Muse talk: %s",
             out == TalkStart::Started  ? "started"
             : out == TalkStart::Busy   ? "busy"
             : out == TalkStart::NotConnected ? "not connected"
                                              : "no task (memory)");
    if (out == TalkStart::Busy) return out;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        mood_.OnStimulus(Stimulus::ButtonPoke, now);  // talking counts as company
    }
    DisplayLockGuard lock(hal_.display);
    WakeScreen();
    if (out != TalkStart::Started) {
        talk_dismissed_ = false;
        ui_.ShowTalkText(out == TalkStart::NoMemory ? "Can't start talking (memory)" : "Muse isn't connected");
        talk_bubble_until_ = now + kTalkHintMs;
        hal_.display->eyes().React(Expression::Confused, 1500);
    }
    return out;
}

bool PetController::HandleTalkTap(uint32_t now) {
    if (!talk::Busy()) {
        if (talk_bubble_until_) {  // a tap clears a lingering reply or error
            DisplayLockGuard lock(hal_.display);
            ui_.HideTalkText();
            talk_bubble_until_ = 0;
        }
        return false;
    }
    switch (talk::GetState()) {
        case talk::State::kListening:
            talk_tap_at_ = now;  // a double tap meant to stop must not start a new turn
            if (talk::ListeningMs() < kTalkCancelMs) {
                ESP_LOGI(TAG, "Muse talk: cancelled by a tap");
                talk::Cancel();
            } else {
                talk::Stop();  // send what was said
            }
            return true;
        case talk::State::kReplying: {  // hide the captions and stop the speech; the reply still goes to the log
            talk_dismissed_ = true;  // the face goes back to normal (TalkFace)
            talk::Hush();
            DisplayLockGuard lock(hal_.display);
            ui_.HideTalkText();
            return true;
        }
        default:
            return true;  // sending / thinking: keep the face
    }
}

bool PetController::TalkActive() const { return talk::Busy() || talk_bubble_until_ != 0; }

// The turn's face, held while it runs (called with the display lock held).
void PetController::TalkFace(uint32_t now) {
    Expression e;
    switch (static_cast<talk::State>(talk_state_)) {
        case talk::State::kListening: e = Expression::Surprised; break;  // wide, attentive eyes
        case talk::State::kSending:
        case talk::State::kThinking: e = Expression::Thinking; break;
        case talk::State::kReplying:
            if (talk_dismissed_) return;  // hushed: back to the usual face
            // Spoken: thinking until the voice is heard, then the talking face (Happy; the
            // mouth and eyes follow the voice, EyeRenderer::SetTalkLevel).
            e = talk_spoken_ && !talk_sounding_ ? Expression::Thinking : Expression::Happy;
            break;
        default: return;
    }
    hal_.display->eyes().React(e, 1500);
    talk_face_at_ = now + 1000;
}

// A reply being spoken: the face thinks until the voice is heard, then talks. Should the
// speech fail (or not start in time), the captions show instead, as without speech.
void PetController::ServiceSpokenReply(uint32_t now) {
    bool failed = muse::voice::Failed();
    if (!failed && !talk_sounding_ && now - talk_reply_at_ >= kTalkSpeechWaitMs) {
        ESP_LOGW(TAG, "Muse talk: no speech after %u ms: showing the captions", (unsigned)kTalkSpeechWaitMs);
        failed = true;
    }
    if (failed) {
        talk_spoken_ = false;
        DisplayLockGuard lock(hal_.display);
        ui_.ShowTalkText(talk_caption_);
        TalkFace(now);
    } else if (!talk_sounding_ && muse::voice::Playing()) {
        talk_sounding_ = true;
        DisplayLockGuard lock(hal_.display);
        TalkFace(now);
    }
}

void PetController::ServiceTalk(uint32_t now) {
    int req = talk_request_.exchange(0);
    if (req == 1) talk_outcome_ = static_cast<int>(StartTalk(now, false));
    if (req == 2 && talk::Busy()) {
        if (talk::GetState() == talk::State::kListening) talk::Stop();
        else talk::Cancel();
    }
    uint32_t version;
    talk::State st = talk::GetState(&version);
    if (version != talk_version_) {
        talk_version_ = version;
        auto prev = static_cast<talk::State>(talk_state_);
        talk_state_ = static_cast<int>(st);
        DisplayLockGuard lock(hal_.display);
        switch (st) {
            case talk::State::kListening:
                talk_dismissed_ = false;
                talk_bubble_until_ = 0;
                WakeScreen();
                ui_.ShowTalkText(LV_SYMBOL_AUDIO "  Listening...");
                break;
            case talk::State::kSending:
            case talk::State::kThinking:
                if (!talk_dismissed_) ui_.ShowTalkText("Thinking...");
                break;
            case talk::State::kReplying:
                talk_caption_ = talk::Text();
                if (prev != talk::State::kReplying) {
                    // Spoken when speech is available and nothing refused it yet; else the
                    // captions, as without speech.
                    talk_spoken_ = muse::voice::Available() && !muse::voice::Failed();
                    talk_sounding_ = false;
                    talk_reply_at_ = now;
                    if (talk_spoken_ && !talk_dismissed_) ui_.HideTalkText();  // "Thinking..."
                }
                if (!talk_dismissed_ && !talk_spoken_) ui_.ShowTalkText(talk_caption_);
                break;
            case talk::State::kError:
                ui_.ShowTalkText(talk::Text());
                talk_bubble_until_ = now + kTalkErrorMs;
                hal_.display->eyes().React(Expression::Confused, 2000);
                break;
            case talk::State::kIdle:
                if (prev == talk::State::kReplying && !talk_dismissed_) {
                    if (talk_spoken_ && muse::voice::Failed()) {  // its speech failed at the end
                        talk_spoken_ = false;
                        ui_.ShowTalkText(talk_caption_);
                    }
                    if (talk_spoken_) {
                        ui_.HideTalkText();  // it was said: no captions to linger
                        talk_bubble_until_ = 0;
                    } else {
                        talk_bubble_until_ = now + kTalkReplyLingerMs;  // the last page stays a while
                    }
                    hal_.display->eyes().React(Expression::Happy, 1200);
                } else {
                    ui_.HideTalkText();  // cancelled
                    talk_bubble_until_ = 0;
                }
                break;
        }
        if (st != prev) TalkFace(now);
    } else if (talk::Busy() && static_cast<int32_t>(now - talk_face_at_) >= 0) {
        DisplayLockGuard lock(hal_.display);
        TalkFace(now);
    }
    if (st == talk::State::kReplying && talk_spoken_ && !talk_dismissed_) ServiceSpokenReply(now);
    if (talk_bubble_until_ && static_cast<int32_t>(now - talk_bubble_until_) >= 0) {
        talk_bubble_until_ = 0;
        DisplayLockGuard lock(hal_.display);
        ui_.HideTalkText();
    }
    // The mouth follows the speech playing (muse_voice publishes its level; drawn here, on
    // the pet task). Small changes are skipped; closing always goes through.
    float mouth = muse::voice::MouthLevel();
    if (mouth != talk_mouth_ && (mouth == 0.0f || std::fabs(mouth - talk_mouth_) >= 0.04f)) {
        talk_mouth_ = mouth;
        DisplayLockGuard lock(hal_.display);
        hal_.display->eyes().SetTalkLevel(mouth);
    }
}
#else
PetController::TalkStart PetController::StartTalk(uint32_t now, bool by_touch) {
    if (by_touch) ApplyStimulus(Stimulus::Tap, now);
    return TalkStart::NotPaired;
}
bool PetController::HandleTalkTap(uint32_t) { return false; }
void PetController::ServiceTalk(uint32_t) {
    if (talk_request_.exchange(0) == 1) talk_outcome_ = static_cast<int>(TalkStart::NotPaired);
}
void PetController::TalkFace(uint32_t) {}
bool PetController::TalkActive() const { return false; }
#endif

// ------------------------------------------------------------------ touch (LVGL context)

void PetController::InstallTouchHandler() {
    lv_obj_t* root = hal_.display->eyes().root();
    lv_obj_add_event_cb(root, TouchEventCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(root, TouchEventCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(root, TouchEventCb, LV_EVENT_RELEASED, this);
}

void PetController::TouchEventCb(lv_event_t* e) {
    auto self = static_cast<PetController*>(lv_event_get_user_data(e));
    lv_indev_t* indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    uint32_t now = NowMs();
    auto code = lv_event_get_code(e);
    auto& eyes = self->hal_.display->eyes();
    TouchGesture g = TouchGesture::None;
    if (code == LV_EVENT_PRESSED) {
        self->touch_.Press(p.x, p.y, now);
    } else if (code == LV_EVENT_PRESSING) {
        self->touch_.Move(p.x, p.y, now);
        g = self->touch_.Poll(now);
        // The eyes follow the finger.
        int w = self->hal_.display->width(), h = self->hal_.display->height();
        eyes.LookAt((p.x - w / 2) / (w / 2.6f), (p.y - h / 2) / (h / 2.6f), 500);
    } else if (code == LV_EVENT_RELEASED) {
        g = self->touch_.Release(p.x, p.y, now);
    }
    if (g != TouchGesture::None) self->Post({MsgKind::Gesture, static_cast<uint8_t>(g), 0});
}

// ------------------------------------------------------------------ main loop

bool PetController::MusePaired() const {
#if CONFIG_PET_MUSE
    return muse::IsPaired();
#else
    return false;
#endif
}

void PetController::ServiceMuse() {
#if CONFIG_PET_MUSE
    switch (static_cast<MuseRequest>(muse_request_.exchange(0))) {
        case MuseRequest::Pair:
            if (muse::SdkToken().empty()) {
                ESP_LOGW(TAG, "Muse: no SDK token stored (run scripts/muse_token.sh)");
            } else {
                muse::StartPairing();
            }
            break;
        case MuseRequest::Forget:
            muse::Forget();
            break;
        default:
            break;
    }
    int64_t press = muse_press_at_us_.exchange(0);
    if (press) {
        bool ok = muse::ConfirmPress(press);
        ESP_LOGI(TAG, "Muse pairing tap %s", ok ? "confirmed" : "ignored");
        if (ok) muse_prompt_want_ = 0;
    }
    if (muse_dismissed_.exchange(false)) {
        ESP_LOGI(TAG, "Muse pairing prompt dismissed");
    }
    int want = muse_prompt_want_.exchange(-1);
    if (want >= 0) {
        DisplayLockGuard lock(hal_.display);
        if (want == 1) {
            ui_.ShowPairPrompt(
                true,
                // Only a press that began on the prompt reaches here: the overlay takes
                // every touch from the moment it shows.
                [this](int64_t pressed_us) { muse_press_at_us_ = pressed_us; },
                [this] { muse_dismissed_ = true; });
        } else {
            ui_.ShowPairPrompt(false);
        }
    }
    if (muse::TakePairingRevoked()) {
        // The account API found the device token revoked and erased the pairing.
        ESP_LOGW(TAG, "Muse pairing revoked; pair again in the Muse app");
        if (!muse::SdkToken().empty()) muse::StartPairing();
    }
    if (muse::TakeServerUnpaired()) {
        // The Link control session got node.unpaired: the device was removed in the
        // Muse app. Erase the pairing and go back to setup, as the SDK does.
        ESP_LOGW(TAG, "Muse unpaired this device; forgetting the pairing");
        // A busy operation gate (a VM lookup) can make it fail: try again next tick,
        // as the reference keeps s_unpair_pending until the reset runs.
        if (!muse::Forget()) muse::RearmServerUnpaired();
    }
    if (muse_paired_.exchange(false)) {
        ESP_LOGI(TAG, "Muse paired");
        muse::StartChat();  // or re-read the new pairing
        muse::StartLink();  // registers the new pairing with Muse
        {
            DisplayLockGuard lock(hal_.display);
            hal_.display->eyes().React(Expression::Starstruck, 2500);
        }
        PlaySoundNow(Sound::Sparkle);
    }
#endif
    ServiceTalk(NowMs());
}

void PetController::TaskEntry(void* arg) { static_cast<PetController*>(arg)->Task(); }

void PetController::Task() {
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        uint32_t now = NowMs();
        if (imu_ && imu_->ok() && imu_->Read(last_sample_)) {
            MotionEvent e = motion_.Update(last_sample_, now);
            if (e != MotionEvent::None) HandleMotion(e, now);
            // Tilt makes the eyes roll "downhill" while the pet is held or tilted.
            const float* t = motion_.tilt();
            // Sensor x is the screen's horizontal axis. Standing upright (gravity on y) a
            // forward/back lean shows up on z; lying flat (gravity on z) it shows up on y.
            float tx = t[0], ty = t[2] - t[1];
            if ((++tilt_counter_ % 5) == 0 && ui_.current() == Screen::Eyes &&
                (std::fabs(tx) > 0.2f || std::fabs(ty) > 0.2f)) {
                DisplayLockGuard lock(hal_.display);
                hal_.display->eyes().LookAt(tx * 1.4f, ty * 1.4f, 300);
            }
        }
        Msg m;
        while (xQueueReceive(queue_, &m, 0) == pdTRUE) HandleMsg(m, now);
        ServiceMuse();
        if (now - last_second_ >= 1000) {
            last_second_ = now;
            EverySecond(now);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kTickMs));
    }
}

void PetController::EverySecond(uint32_t now) {
    int level = -1;
    bool charging = false;
    bool have_battery = Battery(level, charging);
    if (have_battery) {
        battery_level_ = level;
        charging_ = charging;
        if (charging && !was_charging_) ApplyStimulus(Stimulus::ChargingStarted, now);
        was_charging_ = charging;
    }

    bool asleep;
    bool napped;
    Expression base;
    int brightness;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        mood_.Tick(now);
        // No nap wake-ups at night (needs the clock; unset, naps stay on).
        {
            time_t tt = time(nullptr);
            struct tm lt;
            localtime_r(&tt, &lt);
            bool night = lt.tm_year + 1900 >= 2025 &&
                         IsNightHour(lt.tm_hour, settings_.night_start, settings_.night_end);
            mood_.SetNapsAllowed(!night);
        }
        if (have_battery) mood_.SetBatteryLow(!charging && level >= 0 && level < 15);
        asleep = mood_.Asleep(now);
        base = mood_.BaseExpression(now);
        brightness = settings_.brightness;
        // Untouched for longer than the sleep time yet awake: it woke from a nap by itself.
        napped = !asleep && settings_.nap_minutes > 0 &&
                 mood_.idle_ms(now) >= static_cast<uint32_t>(settings_.sleep_minutes) * 60000u;
    }

    CheckAlarm(now);

    // The phone page runs whenever we are on the home Wi-Fi (not in hotspot setup mode).
    auto& wifi = WifiManager::GetInstance();
    if (!web_.running() && static_cast<int32_t>(now - web_hold_off_until_) >= 0 && wifi.IsInitialized() &&
        wifi.IsConnected() && !wifi.IsConfigMode()) {
        web_.Start(this);
    }

    DisplayLockGuard lock(hal_.display);
    if (ring_started_.exchange(false)) {
        dimmed_ = false;
        if (hal_.backlight) hal_.backlight->SetBrightness(brightness);
        if (alarm_ringing_message_.exchange(false)) ui_.SetRingMessage(LV_SYMBOL_BELL "  Wake up!  " LV_SYMBOL_BELL);
        ui_.Show(Screen::Alarm);
    } else if (ringing_until_ == 0 && ui_.current() == Screen::Alarm) {
        ui_.Show(Screen::Eyes);  // stopped, snoozed or timed out
    }
    if (auto_clock_until_ != 0 && static_cast<int32_t>(now - auto_clock_until_) >= 0) {
        auto_clock_until_ = 0;
        if (ui_.current() == Screen::Clock) ui_.Show(Screen::Eyes);
    }
    // Apps fall back to the face after a while without any touch (LVGL tracks input).
    // (Not while the alarm rings or the face is peeking at the clock by itself.)
    if (ui_.current() != Screen::Eyes && ui_.current() != Screen::Alarm && ui_.current() != Screen::Countdown &&
        auto_clock_until_ == 0 &&
        lv_display_get_inactive_time(nullptr) > kUiTimeoutMs) {
        ui_.Show(Screen::Eyes);
    }
    hal_.display->eyes().SetBaseExpression(base);
    // A running timer or pomodoro keeps the pet awake and the screen bright.
    bool clock_running = ui_.CountdownActive();
    if (clock_running) asleep = false;
    bool talking = TalkActive();  // a Muse turn holds its own face and keeps the screen up
    if (talking) asleep = false;
    if (ui_.current() == Screen::Eyes && !clock_running && !talking) IdleQuirks(base, asleep, napped, now);
    if (asleep && !dimmed_ && ui_.current() == Screen::Eyes) {
        dimmed_ = true;
        if (hal_.backlight) hal_.backlight->SetBrightness(kSleepBrightness);
    } else if (!asleep && dimmed_) {
        dimmed_ = false;
        if (hal_.backlight) hal_.backlight->SetBrightness(brightness);
    }
}

// Small signs of life while nobody is playing: a yawn when getting sleepy and the odd
// glance, smirk or giggle. Called with the display lock held; does not count as interaction.
void PetController::IdleQuirks(Expression base, bool asleep, bool napped, uint32_t now) {
    auto& eyes = hal_.display->eyes();
    if (napped && last_base_ == Expression::Asleep && base != Expression::Asleep) {
        eyes.React(Expression::Yawn, 2600);  // waking from a nap by itself: a stretch and a yawn
        if (!napped) PlaySfx(Sound::Yawn);
    } else if (base == Expression::Sleepy && last_base_ != Expression::Sleepy) {
        eyes.React(Expression::Yawn, 2600);
        if (!napped) PlaySfx(Sound::Yawn);
    }
    last_base_ = base;
    if (asleep || base == Expression::Sleepy || eyes.current() != eyes.base()) return;
    if (next_quirk_ == 0) next_quirk_ = now + 20000;
    if (static_cast<int32_t>(now - next_quirk_) < 0) return;
    next_quirk_ = now + 25000 + esp_random() % 35000;  // every 25-60 s
    // Sometimes it shows the time for a few seconds instead of pulling a face.
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    if (lt.tm_year + 1900 >= 2025 && esp_random() % 3 == 0) {
        ui_.Show(Screen::Clock);
        auto_clock_until_ = now + 8000;
        return;
    }
    struct Quirk {
        Expression e;
        Sound s;
    };
    static const Quirk kQuirks[] = {
        {Expression::Suspicious, Sound::None}, {Expression::Smug, Sound::None},
        {Expression::Thinking, Sound::None},   {Expression::Mischief, Sound::Giggle},
        {Expression::Wink, Sound::Chirp},      {Expression::Confused, Sound::None},
    };
    const Quirk& q = kQuirks[esp_random() % (sizeof(kQuirks) / sizeof(kQuirks[0]))];
    eyes.React(q.e, 2200);
    if (!napped) PlaySfx(q.s);  // after a nap it stays quiet until someone plays with it
}

// ------------------------------------------------------------------ status / debug

std::string PetController::StatusJson() {
    uint32_t now = NowMs();
    Expression shown;
    Screen screen;
    {
        DisplayLockGuard lock(hal_.display);
        shown = hal_.display->eyes().current();
        screen = ui_.current();
    }
    PetSettings st;
    Expression mood;
    float happiness;
    uint32_t idle_ms;
    bool asleep;
    {
        std::lock_guard<std::mutex> g(state_mutex_);
        st = settings_;
        mood = mood_.BaseExpression(now);
        happiness = mood_.happiness();
        idle_ms = mood_.idle_ms(now);
        asleep = mood_.Asleep(now);
    }
    ImuSample imu = last_sample_;
    const float* tilt = motion_.tilt();

    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "name", st.name.c_str());
    cJSON_AddStringToObject(root, "expression", ExpressionName(shown));
    cJSON_AddStringToObject(root, "mood", ExpressionName(mood));
    cJSON_AddStringToObject(root, "screen", ScreenName(screen));
    cJSON_AddNumberToObject(root, "happiness", std::round(happiness * 100) / 100.0);
    cJSON_AddNumberToObject(root, "idle_s", idle_ms / 1000);
    cJSON_AddBoolToObject(root, "asleep", asleep);
    cJSON_AddNumberToObject(root, "battery", battery_level_);
    cJSON_AddBoolToObject(root, "charging", charging_);
    cJSON_AddNumberToObject(root, "rotation", st.rotation);
    cJSON_AddStringToObject(root, "theme", st.theme.c_str());
    cJSON_AddNumberToObject(root, "brightness", st.brightness);
    cJSON_AddNumberToObject(root, "volume", st.volume);
    cJSON_AddBoolToObject(root, "sound", st.sound);
    cJSON_AddNumberToObject(root, "sleep_minutes", st.sleep_minutes);
    cJSON_AddNumberToObject(root, "nap_minutes", st.nap_minutes);
    cJSON_AddNumberToObject(root, "night_start", st.night_start);
    cJSON_AddNumberToObject(root, "night_end", st.night_end);
    cJSON_AddBoolToObject(root, "mouth", st.mouth);
    char alarm[8];
    snprintf(alarm, sizeof(alarm), "%02d:%02d", st.alarm_hour, st.alarm_minute);
    cJSON_AddStringToObject(root, "alarm", st.alarm_on ? alarm : "off");
    cJSON_AddBoolToObject(root, "ringing", ringing_until_ != 0);
    cJSON_AddBoolToObject(root, "sd", sd_mounted_);
    uint64_t sd_total = 0, sd_free = 0;
    if (SdUsage(sd_total, sd_free)) {
        cJSON_AddNumberToObject(root, "sd_total_mb", static_cast<double>(sd_total / (1024 * 1024)));
        cJSON_AddNumberToObject(root, "sd_free_mb", static_cast<double>(sd_free / (1024 * 1024)));
    }
    cJSON_AddBoolToObject(root, "imu", imu_ && imu_->ok());
    cJSON_AddNumberToObject(root, "time", static_cast<double>(time(nullptr)));
    const float accel[3] = {imu.ax, imu.ay, imu.az};
    const float gyro[3] = {imu.gx, imu.gy, imu.gz};
    cJSON_AddItemToObject(root, "accel", cJSON_CreateFloatArray(accel, 3));
    cJSON_AddItemToObject(root, "gyro", cJSON_CreateFloatArray(gyro, 3));
    cJSON_AddItemToObject(root, "tilt", cJSON_CreateFloatArray(tilt, 3));
    char* out = cJSON_PrintUnformatted(root);
    std::string json = out ? out : "{}";
    cJSON_free(out);
    cJSON_Delete(root);
    return json;
}

void PetController::DebugExpression(const std::string& name) {
    PostExpression(ExpressionFromName(name), 4000);
}

void PetController::DebugClock(const std::string& cmd) {
    DisplayLockGuard lock(hal_.display);
    ui_.DebugClock(cmd);
}

void PetController::DebugImu() {
    if (imu_) imu_->Dump();
}

void PetController::DebugScreen(const std::string& name) {
    Screen s;
    if (ScreenFromName(name, s)) PostScreen(s);
}

void PetController::DebugEvent(const std::string& name) {
    struct {
        const char* name;
        MsgKind kind;
        uint8_t code;
    } static const kMap[] = {
        {"tap", MsgKind::Gesture, (uint8_t)TouchGesture::Tap},
        {"pet", MsgKind::Gesture, (uint8_t)TouchGesture::Pet},
        {"longpress", MsgKind::Gesture, (uint8_t)TouchGesture::LongPress},
        {"swipedown", MsgKind::Gesture, (uint8_t)TouchGesture::SwipeDown},
        {"swipeup", MsgKind::Gesture, (uint8_t)TouchGesture::SwipeUp},
        {"swipeleft", MsgKind::Gesture, (uint8_t)TouchGesture::SwipeLeft},
        {"swiperight", MsgKind::Gesture, (uint8_t)TouchGesture::SwipeRight},
        {"doubletap", MsgKind::Gesture, (uint8_t)TouchGesture::DoubleTap},
        {"shake", MsgKind::Motion, (uint8_t)MotionEvent::Shake},
        {"knock", MsgKind::Motion, (uint8_t)MotionEvent::Knock},
        {"pickup", MsgKind::Motion, (uint8_t)MotionEvent::PickedUp},
        {"upside", MsgKind::Motion, (uint8_t)MotionEvent::UpsideDown},
        {"upright", MsgKind::Motion, (uint8_t)MotionEvent::Upright},
        {"fall", MsgKind::Motion, (uint8_t)MotionEvent::FreeFall},
        {"charge", MsgKind::Stimulus, (uint8_t)Stimulus::ChargingStarted},
        {"button", MsgKind::Button, 0},
    };
    for (const auto& e : kMap) {
        if (name == e.name) {
            Post({e.kind, e.code, 0});
            return;
        }
    }
    printf("unknown event: %s\n", name.c_str());
}

}  // namespace pet
