// DeskBot on-screen apps drawn over the eyes: settings menu, clock, dice, coin flip and
// tic-tac-toe. Everything here runs in LVGL context (callbacks) or under the display lock.
#pragma once

#include <lvgl.h>

#include <cstdint>
#include <string>

#include "mood.h"
#include "tictactoe.h"
#include "timer_clock.h"

namespace pet {

enum class Screen : uint8_t { Eyes, Menu, Clock, Dice, Coin, TicTacToe, SetTime, AlarmSet, Alarm, Timer };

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
    // Swipe left: face -> clock -> dice -> coin -> tic-tac-toe -> face. Returns false on
    // settings pages (they ignore the swipe).
    bool NextFunction();
    void RefreshMenu();
    // Text on the ringing screen ("Wake up!" for the alarm, "Time's up!" for the timer).
    void SetRingMessage(const char* text);

private:
    lv_obj_t* NewPage();
    lv_obj_t* AddButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, int w = 300, int h = 70);
    lv_obj_t* AddBackButton(lv_obj_t* page);
    void BuildMenu();
    void BuildClock();
    void BuildSetTime();
    void BuildAlarmSet();
    void BuildAlarmRing();
    void BuildTimer();
    void UpdateTimer();
    static bool IsFunction(Screen s);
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

    PetController* ctl_ = nullptr;
    lv_obj_t* parent_ = nullptr;
    int width_ = 0, height_ = 0;
    uint32_t accent_ = 0x35E6FF;
    Screen current_ = Screen::Eyes;

    lv_obj_t* menu_ = nullptr;
    lv_obj_t* theme_btn_label_ = nullptr;
    lv_obj_t* sound_btn_label_ = nullptr;
    lv_obj_t* rotate_btn_label_ = nullptr;
    lv_obj_t* mouth_btn_label_ = nullptr;
    lv_obj_t* sleep_btn_label_ = nullptr;
    lv_obj_t* alarm_btn_label_ = nullptr;
    lv_obj_t* bright_slider_ = nullptr;
    lv_obj_t* volume_slider_ = nullptr;

    lv_obj_t* clock_ = nullptr;
    lv_obj_t* clock_time_ = nullptr;
    lv_obj_t* clock_date_ = nullptr;
    lv_obj_t* clock_batt_ = nullptr;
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
