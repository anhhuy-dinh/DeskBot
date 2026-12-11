// DeskBot pet controller: owns the pet's senses (touch, IMU, button), mood, UI screens and
// settings, and drives the eyes. Runs its own FreeRTOS task; other tasks post messages.
#pragma once

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "alarm.h"
#include "expressions.h"
#include "mood.h"
#include "motion_detector.h"
#include "pet_ui.h"
#include "pet_web.h"
#include "themes.h"
#include "touch_gesture.h"

class Backlight;

namespace pet {

class PetDisplay;
class Qmi8658;
class Pcf85063;

struct PetHal {
    i2c_master_bus_handle_t i2c_bus = nullptr;
    uint8_t imu_addr = 0x6B;
    gpio_num_t imu_int_gpio = GPIO_NUM_NC;
    gpio_num_t sd_clk = GPIO_NUM_NC;
    gpio_num_t sd_cmd = GPIO_NUM_NC;
    gpio_num_t sd_d0 = GPIO_NUM_NC;
    PetDisplay* display = nullptr;
    Backlight* backlight = nullptr;
    std::function<void()> enter_wifi_config;
    std::function<bool(int&, bool&)> battery;  // level %, charging
};

struct PetSettings {
    std::string name = "DeskBot";
    std::string theme = "aqua";
    int brightness = 80;
    int volume = 60;
    bool sound = true;
    int sleep_minutes = 3;  // idle minutes until asleep (bored/sleepy at 1/3 and 2/3)
    int nap_minutes = 5;    // minutes asleep before waking by itself; 0: sleeps until touched
    int night_start = 22;   // night hours [start, end): no nap wake-ups, sleeps until touched
    int night_end = 7;
    int rotation = 90;      // clockwise screen rotation; 90 suits the standard desk case
    bool mouth = true;      // draw a mouth under the eyes
    bool alarm_on = false;
    int alarm_hour = 7;
    int alarm_minute = 0;
    int tz_min = 0;         // time zone, minutes east of UTC (fixed offset, no DST)
};

class PetController {
public:
    static PetController& GetInstance();

    void Start(const PetHal& hal);
    bool started() const { return started_; }

    // ---- thread-safe entry points (post to the pet task) ----
    void OnButtonClick();
    void PostStimulus(Stimulus s);
    void PostExpression(Expression e, uint32_t hold_ms);
    void PostScreen(Screen s);

    // ---- settings (any task; take the display lock internally) ----
    PetSettings settings() const;  // thread-safe copy
    void CycleTheme();
    bool SetThemeByName(const std::string& name, bool persist);
    // Shows a theme code (theme_code.h) on the face until the next theme change; nothing
    // is saved. False for a malformed code.
    bool PreviewThemeCode(const std::string& code);
    void SetBrightness(int value, bool persist);
    void SetVolume(int value, bool persist);
    void SetSound(bool on);
    void ToggleSound() { SetSound(!settings_.sound); }
    void SetName(const std::string& name);
    void SetSleepMinutes(int minutes);
    void SetNapMinutes(int minutes);
    void SetNightHours(int start, int end);
    void SetRotation(int degrees_cw);
    void CycleRotation() { SetRotation(settings_.rotation + 90); }
    void SetTime(int64_t epoch_s, int tz_offset_min);
    // Changes the time zone only: the clock keeps the same instant, so local time moves.
    void SetTimeZone(int tz_offset_min);
    // Sets the clock from the on-device time picker (local time); saved to the RTC.
    void SetLocalTime(int year, int month, int day, int hour, int minute);
    void SetMouth(bool on);
    void ToggleMouth() { SetMouth(!settings().mouth); }
    void CycleSleepMinutes();
    void CycleNapMinutes();
    void SetAlarm(bool on, int hour, int minute);
    // From the ringing screen (LVGL context).
    void StopAlarm();
    void SnoozeAlarm();
    // Rings now (timer finished); any task.
    void RingNow() { ring_request_ = true; }
    void RequestWifiConfig();
    std::vector<std::string> ThemeNames() const;
    // Built-in, custom (saved theme codes) and SD-card themes, in that order. Changed only
    // with the display lock held (custom themes come and go): read it in LVGL context or
    // with the display locked.
    const std::vector<EyeTheme>& themes() const { return themes_; }

    // Custom themes: up to kMaxCustomThemes theme codes saved in NVS (cth0..). Adding one
    // with the name of a saved one replaces it; adding wears it. Any task.
    static constexpr int kMaxCustomThemes = 8;
    enum class ThemeAddResult { Ok, BadCode, Full, ReservedName };
    ThemeAddResult AddCustomTheme(const std::string& code, std::string* name);
    // False when no custom theme has that name. Wearing it: back to the first theme.
    // (Slots holding a code this firmware cannot read are kept and count towards the
    // limit; a newer firmware reads them.)
    bool RemoveCustomTheme(const std::string& name);
    // "builtin", "custom" or "sd" and the theme code of each theme, in gallery order.
    std::vector<std::pair<std::string, std::string>> ThemeCodes() const;
    // The theme code of the theme being worn.
    std::string WornThemeCode() const;

    // ---- used by the UI (LVGL context) ----
    void OnScreenChanged(Screen s);
    void OnGameResult(Stimulus result);
    void PlaySfx(Sound s);
    bool Battery(int& level, bool& charging);

    // ---- status / debug ----
    std::string StatusJson();
    void DebugExpression(const std::string& name);
    void DebugEvent(const std::string& name);
    void DebugScreen(const std::string& name);
    void DebugImu();
    void DebugClock(const std::string& cmd);
    bool sd_mounted() const { return sd_mounted_; }
    // SD card capacity and free space in bytes (false if no card).
    bool SdUsage(uint64_t& total, uint64_t& free_bytes) const;

    // Muse (CONFIG_PET_MUSE): safe from any task; the work runs on the pet task.
    enum class MuseRequest : int { None = 0, Pair, Forget };
    void RequestMuse(MuseRequest r) { muse_request_ = static_cast<int>(r); }
    bool MusePaired() const;
    // Talk to Muse (a double tap on the face, or `muse talk` / `muse talk stop`): any task.
    // A start's outcome shows in TalkStartOutcome() once the pet task has tried it.
    enum class TalkStart : int { Pending = -1, Started, Busy, NotConnected, NoMemory, NotPaired };
    void RequestTalk(bool start) {
        if (start) talk_outcome_ = static_cast<int>(TalkStart::Pending);
        talk_request_ = start ? 1 : 2;
    }
    TalkStart TalkStartOutcome() const { return static_cast<TalkStart>(talk_outcome_.load()); }
private:
    enum class MsgKind : uint8_t { Gesture, Stimulus, Motion, Expression, Screen, Button, Sound, WifiConfig };
    struct Msg {
        MsgKind kind;
        uint8_t code;
        uint16_t arg;
    };

    PetController() = default;
    static void TaskEntry(void* arg);
    void Task();
    void Post(const Msg& m);
    void HandleMsg(const Msg& m, uint32_t now);
    void PlaySoundNow(Sound s);
    static void SfxTaskEntry(void* arg);
    void IdleQuirks(Expression base, bool asleep, bool napped, uint32_t now);
    void CheckAlarm(uint32_t now);
    void EnterWifiConfigNow();
    void HandleGesture(TouchGesture g, uint32_t now);
    void HandleMotion(MotionEvent e, uint32_t now);
    void ApplyStimulus(Stimulus s, uint32_t now);
    void EverySecond(uint32_t now);
    void LoadSettings();
    void MountSdAndLoadThemes();
    void LoadCustomThemes();
    // themes_ = built-ins + custom + SD; keeps theme_index_ on the worn theme's name.
    // Display lock held (or before the UI exists).
    void RebuildThemes();
    void ApplyTheme(const EyeTheme& t);
    void InstallTouchHandler();
    static void TouchEventCb(lv_event_t* e);
    MoodConfig MoodConfigFor(int sleep_minutes, int nap_minutes) const;
    static uint32_t NowMs();

    PetHal hal_{};
    bool started_ = false;
    QueueHandle_t queue_ = nullptr;
    QueueHandle_t sfx_queue_ = nullptr;  // sounds play on their own task so the pet never stalls
    Expression last_base_ = Expression::Neutral;
    uint32_t next_quirk_ = 0;
    uint32_t auto_clock_until_ = 0;  // the face peeks at the clock now and then
    DailyAlarm alarm_;
    std::atomic<uint32_t> ringing_until_{0};
    std::atomic<uint32_t> snooze_at_{0};
    std::atomic<bool> ring_started_{false};
    std::atomic<bool> ring_request_{false};
    std::atomic<bool> alarm_ringing_message_{false};
    // Muse pairing relay. BLE tasks and the LVGL tap only set these; the pet task acts on
    // them (ServiceMuse) so pairing code never runs under the display lock and the
    // screen is never touched from a BLE task.
    std::atomic<int> muse_prompt_want_{-1};     // -1 nothing new, 0 hide, 1 show
    std::atomic<int64_t> muse_press_at_us_{0};  // touch-down time of a tap on the disc
    std::atomic<bool> muse_dismissed_{false};
    std::atomic<bool> muse_paired_{false};
    void ServiceMuse();
    std::atomic<int> muse_request_{0};  // MuseRequest, done on the pet task
    // Talking to Muse (pet task only, but talk_request_). The talk task (muse_talk) runs
    // the turn; ServiceTalk mirrors its state on the face and the caption bubble.
    std::atomic<int> talk_request_{0};  // 1 start, 2 stop
    std::atomic<int> talk_outcome_{static_cast<int>(TalkStart::Pending)};  // the last start's
    TalkStart StartTalk(uint32_t now, bool by_touch);
    bool HandleTalkTap(uint32_t now);   // true when the tap belonged to the turn
    void ServiceTalk(uint32_t now);
    void ServiceSpokenReply(uint32_t now);  // a reply spoken aloud: its face, or the captions
    void TalkFace(uint32_t now);        // display lock held
    bool TalkActive() const;            // a turn runs or its bubble is up
    void WakeScreen();
    uint32_t talk_version_ = 0;
    int talk_state_ = 0;                // muse::talk::State last applied
    uint32_t talk_bubble_until_ = 0;    // hide the bubble then (0: not timed)
    uint32_t talk_face_at_ = 0;         // re-hold the turn's face then
    bool talk_dismissed_ = false;       // a tap hid this turn's captions
    uint32_t talk_tap_at_ = 0;          // when a tap last cancelled, ended or dismissed (0: none)
    float talk_mouth_ = 0;              // the speech's mouth level last drawn
    // A reply spoken aloud shows a talking face, not captions (unless its speech fails).
    bool talk_spoken_ = false;          // this reply is being spoken: no caption bubble
    bool talk_sounding_ = false;        // its speech has started (the face talks, not thinks)
    uint32_t talk_reply_at_ = 0;        // when the reply's text came
    std::string talk_caption_;          // the reply's caption page last seen (for a fallback)
    uint32_t next_ring_sound_ = 0;
    // Guards settings_ and mood_, which the pet, LVGL, httpd and console tasks all touch.
    // Never take the display lock while holding it.
    mutable std::mutex state_mutex_;
    PetSettings settings_;
    std::vector<EyeTheme> themes_;
    std::vector<EyeTheme> sd_themes_;
    std::string custom_codes_[kMaxCustomThemes];  // "" = free slot
    int theme_index_ = 0;

    Mood mood_;
    MotionDetector motion_;
    TouchGestureTracker touch_;
    PetUi ui_;
    PetWeb web_;
    std::unique_ptr<Qmi8658> imu_;
    std::unique_ptr<Pcf85063> rtc_;
    ImuSample last_sample_{};

    bool sd_mounted_ = false;
    bool dimmed_ = false;
    bool was_charging_ = false;
    int battery_level_ = -1;
    bool charging_ = false;
    uint32_t web_hold_off_until_ = 0;
    uint32_t last_second_ = 0;
    uint32_t tilt_counter_ = 0;
};

}  // namespace pet
