// DeskBot on-screen apps drawn over the eyes: settings menu, clock, dice, coin flip and
// tic-tac-toe. Everything here runs in LVGL context (callbacks) or under the display lock.
#pragma once

#include <functional>

#include <lvgl.h>

#include <cstdint>
#include <string>
#include <vector>

#include "mood.h"
#include "tictactoe.h"
#include "timer_clock.h"
#include "pomodoro.h"

namespace pet {

enum class Screen : uint8_t {
    Eyes, Menu, Clock, Dice, Coin, TicTacToe, SetTime, AlarmSet, Alarm, Timer, Pomodoro, Countdown,
    Apps,    // swipe left on the face: round app icons in a honeycomb, tap one to open it
    Themes,  // swipe right on the face: a little face per theme, tap one to wear it
    TimeZone,
};

const char* ScreenName(Screen s);
bool ScreenFromName(const std::string& name, Screen& out);

class PetController;

class PetUi {
public:
    void Create(lv_obj_t* parent, int width, int height, PetController* controller);
    void Show(Screen s);
    Screen current() const { return current_; }
    void SetAccent(uint32_t rgb);
    // Shake while the dice or coin is open rolls/flips it.
    bool HandleShake();
    void RefreshMenu();
    // The theme list changed: the theme gallery is rebuilt (now, if it is showing).
    void ThemesChanged();
    // Text on the ringing screen ("Wake up!" for the alarm, "Time's up!" for the timer).
    void SetRingMessage(const char* text);
    // Muse pairing prompt over every screen (lv_layer_top). Only a tap on the disc, its
    // ring or a margin of 10 % of the screen around them confirms; other taps do nothing;
    // a swipe dismisses. Call with the display locked.
    // on_confirm gets the esp_timer time the confirming touch went down.
    void ShowPairPrompt(bool show, std::function<void(int64_t pressed_us)> on_confirm = nullptr,
                        std::function<void()> on_dismiss = nullptr);
    bool PairPromptShown() const { return pair_prompt_ != nullptr; }
    // Talking to Muse: a small caption bubble low on the screen (lv_layer_top), over any
    // screen; it takes no touches. Call with the display locked.
    void ShowTalkText(const std::string& text);
    void HideTalkText();
    bool TalkTextShown() const;
    // A timer, stopwatch or pomodoro is running (keeps the screen awake).
    // Debug console: "timer <seconds>", "pomo <0..2>", "stop".
    void DebugClock(const std::string& cmd);
    bool CountdownActive() const { return owner_ != ClockOwner::None; }

private:
    lv_obj_t* NewPage();
    lv_obj_t* AddButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, int w = 300, int h = 70);
    // A plain arrow on the edge of the page that shows `target` ("<" on the left; ">" on the
    // right for the theme gallery). Floats over scrolling pages.
    lv_obj_t* AddBackButton(lv_obj_t* page, Screen target = Screen::Apps);
    void BuildApps();
    void BuildThemes();
    void MarkCurrentTheme();
    void BuildMenu();
    void BuildTimeZone();
    void BuildClock();
    void BuildSetTime();
    void BuildAlarmSet();
    void BuildAlarmRing();
    void BuildTimer();
    void UpdateTimer();
    void BuildPomodoro();
    void UpdatePomodoroPage(uint32_t now);
    void BuildCountdown();
    void UpdateCountdown(uint32_t now);
    // Called every 200 ms: finishes timers, advances the pomodoro, pops the countdown up.
    void TickClocks();
    enum class ClockOwner : uint8_t { None, Timer, Pomodoro };
    // Start pressed: the big countdown takes over the screen until the clock is stopped.
    void StartClock(ClockOwner owner);
    void StopClock();
    void TogglePause();
    void UpdateAlarmToggle();
    lv_obj_t* MakeRoller(lv_obj_t* parent, const char* options, int w, int x, int y, bool big);
    void LoadSetTime();
    void SaveSetTime();
    void BuildDice();
    void BuildCoin();
    void BuildTicTacToe();
    void UpdateClock();
    void SetDiceFace(int face);
    void RollDice();
    void FlipCoin();
    void TttReset();
    void TttRedraw();
    void TttFinishIfOver();
    void TttBotMove();

    static PetUi* From(lv_event_t* e);
    static void GestureCb(lv_event_t* e);
    static void PairPromptCb(lv_event_t* e);

    lv_obj_t* talk_bubble_ = nullptr;
    lv_obj_t* talk_label_ = nullptr;

    lv_obj_t* pair_prompt_ = nullptr;
    std::function<void(int64_t)> pair_confirm_;
    int64_t pair_pressed_us_ = 0;
    std::function<void()> pair_dismiss_;

    PetController* ctl_ = nullptr;
    lv_obj_t* parent_ = nullptr;
    int width_ = 0, height_ = 0;
    uint32_t accent_ = 0x35E6FF;
    Screen current_ = Screen::Eyes;

    lv_obj_t* apps_ = nullptr;
    lv_obj_t* themes_ = nullptr;
    std::vector<lv_obj_t*> theme_icons_;

    lv_obj_t* menu_ = nullptr;
    lv_obj_t* sound_btn_label_ = nullptr;
    lv_obj_t* rotate_btn_label_ = nullptr;
    lv_obj_t* mouth_btn_label_ = nullptr;
    lv_obj_t* sleep_btn_label_ = nullptr;
    lv_obj_t* nap_btn_label_ = nullptr;
    lv_obj_t* tz_btn_label_ = nullptr;
    lv_obj_t* tz_page_ = nullptr;
    lv_obj_t* tz_roller_ = nullptr;
    lv_obj_t* muse_btn_label_ = nullptr;
    bool muse_forget_armed_ = false;  // a paired "Muse" button needs a second tap to forget
    lv_obj_t* bright_slider_ = nullptr;
    lv_obj_t* volume_slider_ = nullptr;

    lv_obj_t* clock_ = nullptr;
    lv_obj_t* clock_time_ = nullptr;
    lv_obj_t* clock_date_ = nullptr;
    lv_obj_t* clock_batt_ = nullptr;
    lv_obj_t* clock_back_ = nullptr;           // its arrow: back to where the clock came from
    Screen clock_from_ = Screen::Eyes;         // the face (swipe up) or the apps
    lv_timer_t* clock_timer_ = nullptr;

    lv_obj_t* settime_ = nullptr;
    lv_obj_t* roll_hour_ = nullptr;
    lv_obj_t* roll_min_ = nullptr;
    lv_obj_t* roll_day_ = nullptr;
    lv_obj_t* roll_mon_ = nullptr;
    lv_obj_t* roll_year_ = nullptr;

    lv_obj_t* alarmset_ = nullptr;
    lv_obj_t* alarm_hour_ = nullptr;
    lv_obj_t* alarm_min_ = nullptr;
    lv_obj_t* alarm_toggle_label_ = nullptr;
    bool alarm_edit_on_ = true;
    lv_obj_t* ring_ = nullptr;
    lv_obj_t* ring_time_ = nullptr;
    lv_timer_t* ring_timer_ = nullptr;
    int ring_ticks_ = 0;
    lv_obj_t* clock_alarm_ = nullptr;
    lv_obj_t* ring_msg_ = nullptr;
    const char* ring_text_ = "Wake up!";

    // Timer / stopwatch. The state lives here (not in the page) so it keeps running while
    // another screen is shown and survives theme changes, which rebuild the pages.
    TimerClock timer_clock_;
    lv_timer_t* timer_tick_ = nullptr;
    lv_obj_t* timer_ = nullptr;
    lv_obj_t* timer_title_ = nullptr;
    lv_obj_t* timer_time_ = nullptr;
    lv_obj_t* timer_start_label_ = nullptr;

    Pomodoro pomo_;
    lv_obj_t* pomo_page_ = nullptr;
    lv_obj_t* pomo_time_ = nullptr;
    lv_obj_t* pomo_phase_ = nullptr;
    lv_obj_t* pomo_start_label_ = nullptr;
    lv_obj_t* pomo_presets_[3] = {};

    // Big-number countdown that pops up over the face while a clock runs.
    lv_obj_t* count_ = nullptr;
    lv_obj_t* count_title_ = nullptr;
    lv_obj_t* count_time_ = nullptr;
    lv_obj_t* count_pause_label_ = nullptr;
    ClockOwner owner_ = ClockOwner::None;  // which clock the countdown screen shows
    uint32_t banner_until_ms_ = 0;
    const char* banner_text_ = "";

    lv_obj_t* dice_ = nullptr;
    lv_obj_t* die_ = nullptr;
    lv_obj_t* pips_[7] = {};
    lv_obj_t* dice_label_ = nullptr;
    lv_timer_t* dice_timer_ = nullptr;
    int dice_ticks_ = 0;

    lv_obj_t* coin_ = nullptr;
    lv_obj_t* coin_disc_ = nullptr;
    lv_obj_t* coin_face_ = nullptr;
    lv_obj_t* coin_label_ = nullptr;
    lv_timer_t* coin_timer_ = nullptr;
    int coin_ticks_ = 0;
    bool coin_heads_ = true;

    lv_obj_t* ttt_ = nullptr;
    lv_obj_t* ttt_cells_[9] = {};
    lv_obj_t* ttt_status_ = nullptr;
    lv_timer_t* ttt_timer_ = nullptr;
    TicTacToe game_;
    bool ttt_player_starts_ = true;
    bool ttt_busy_ = false;
};

}  // namespace pet
