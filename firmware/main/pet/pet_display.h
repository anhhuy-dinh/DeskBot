// DeskBot display: keeps xiaozhi's LVGL/LCD plumbing but replaces the chat UI with the
// procedural eyes. xiaozhi emotion names (from the LLM later) become eye reactions.
#pragma once

#include "lcd_display.h"

#include <functional>

#include "eye_renderer.h"

namespace pet {

class PetDisplay : public SpiLcdDisplay {
public:
    PetDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
               int height);

    void SetupUI() override;
    bool SetEmotion(const char* emotion) override;
    void SetChatMessage(const char* role, const char* content) override;
    void ShowNotification(const char* notification, int duration_ms = 3000) override;
    void ShowNotification(const std::string& notification, int duration_ms = 3000) override;
    void SetStatus(const char* status) override;
    void SetPowerSaveMode(bool on) override;

    // Rotates the whole UI clockwise by 0/90/180/270 degrees (software rotation).
    void SetRotationCw(int degrees);
    // Like the base version but without its byte swap: with swap_bytes in the LVGL port the
    // snapshot buffer is already in the encoder's byte order.
    bool SnapshotToJpeg(std::string& jpeg_data, int quality = 80) override;

    // Called once (from the main task) after the pet UI exists.
    void OnUiReady(std::function<void()> cb) { on_ui_ready_ = std::move(cb); }

    // Accessors for the pet controller. Hold a DisplayLockGuard while using them.
    EyeRenderer& eyes() { return eyes_; }
    lv_obj_t* screen() const { return screen_; }

private:
    static void ToastTimerCb(lv_timer_t* t);

    EyeRenderer eyes_;
    lv_obj_t* screen_ = nullptr;
    lv_obj_t* toast_ = nullptr;
    lv_timer_t* toast_timer_ = nullptr;
    std::function<void()> on_ui_ready_;
};

}  // namespace pet
