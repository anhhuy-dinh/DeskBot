// DeskBot board: Waveshare ESP32-S3-Touch-AMOLED-1.75 hardware init (display, touch, audio,
// power) plus the pet layer. Hardware init follows the waveshare/esp32-s3-touch-amoled-1.75
// board in this repository; never edit that board for DeskBot changes.
#include <driver/i2c_master.h>
#include <driver/spi_master.h>
#include <esp_lcd_co5300.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_touch_cst9217.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <driver/gpio.h>
#include <esp_lvgl_port.h>
#include <lvgl.h>

#include "application.h"
#include "axp2101.h"
#include "button.h"
#include "codecs/box_audio_codec.h"
#include "config.h"
#include "esp_io_expander_tca9554.h"
#include "pet_controller.h"
#include "pet_display.h"
#include "wifi_board.h"

#define TAG "DeskBotBoard"

namespace {

class Pmic : public Axp2101 {
public:
    Pmic(i2c_master_bus_handle_t i2c_bus, uint8_t addr) : Axp2101(i2c_bus, addr) {
        WriteReg(0x22, 0b110);  // PWRON > OFFLEVEL as POWEROFF source enable
        WriteReg(0x27, 0x10);   // hold 4 s to power off
        WriteReg(0x80, 0x01);   // disable all DCs but DC1
        WriteReg(0x90, 0x00);   // disable all LDOs
        WriteReg(0x91, 0x00);
        WriteReg(0x82, (3300 - 1500) / 100);  // DC1 3.3 V
        WriteReg(0x92, (3300 - 500) / 100);   // ALDO1 3.3 V
        WriteReg(0x90, 0x01);                 // enable ALDO1 (mic)
        WriteReg(0x64, 0x02);                 // charge to 4.1 V
        WriteReg(0x61, 0x02);                 // precharge 50 mA
        WriteReg(0x62, 0x08);                 // charge 200 mA (1000 mAh LiPo friendly)
        WriteReg(0x63, 0x01);                 // termination 25 mA
    }
};

constexpr uint64_t kOpWriteCmd = 0x02ULL;

const co5300_lcd_init_cmd_t kPanelInit[] = {
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x35, (uint8_t[]){0x00}, 1, 0},
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0xFF}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

// AMOLED brightness is a panel command (0x51), not PWM.
class AmoledBacklight : public Backlight {
public:
    explicit AmoledBacklight(esp_lcd_panel_io_handle_t io) : io_(io) {}

protected:
    void SetBrightnessImpl(uint8_t brightness) override {
        auto display = Board::GetInstance().GetDisplay();
        DisplayLockGuard lock(display);
        uint8_t data[1] = {static_cast<uint8_t>((255 * brightness) / 100)};
        int cmd = static_cast<int>((kOpWriteCmd << 24) | (0x51 << 8));
        esp_lcd_panel_io_tx_param(io_, cmd, data, sizeof(data));
    }

private:
    esp_lcd_panel_io_handle_t io_;
};

}  // namespace

class DeskBotBoard : public WifiBoard {
private:
    i2c_master_bus_handle_t i2c_bus_ = nullptr;
    Pmic* pmic_ = nullptr;
    Button boot_button_;
    pet::PetDisplay* display_ = nullptr;
    AmoledBacklight* backlight_ = nullptr;
    esp_io_expander_handle_t io_expander_ = nullptr;

    // A chip can be left mid-transfer by a reset (e.g. while flashing) and hold SDA low, which
    // makes every device on the bus fail until power is removed. Clock SCL until it lets go,
    // then send a STOP (standard I2C bus recovery).
    static void RecoverI2cBus() {
        gpio_config_t io = {};
        io.pin_bit_mask = (1ULL << BOARD_I2C_SDA_PIN) | (1ULL << BOARD_I2C_SCL_PIN);
        io.mode = GPIO_MODE_INPUT_OUTPUT_OD;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        gpio_config(&io);
        gpio_set_level(BOARD_I2C_SDA_PIN, 1);
        gpio_set_level(BOARD_I2C_SCL_PIN, 1);
        esp_rom_delay_us(10);
        if (gpio_get_level(BOARD_I2C_SDA_PIN) == 1) {
            gpio_reset_pin(BOARD_I2C_SDA_PIN);
            gpio_reset_pin(BOARD_I2C_SCL_PIN);
            return;
        }
        ESP_LOGW(TAG, "I2C SDA stuck low, recovering bus");
        for (int i = 0; i < 18 && gpio_get_level(BOARD_I2C_SDA_PIN) == 0; ++i) {
            gpio_set_level(BOARD_I2C_SCL_PIN, 0);
            esp_rom_delay_us(10);
            gpio_set_level(BOARD_I2C_SCL_PIN, 1);
            esp_rom_delay_us(10);
        }
        gpio_set_level(BOARD_I2C_SDA_PIN, 0);  // STOP: SDA rises while SCL is high
        esp_rom_delay_us(10);
        gpio_set_level(BOARD_I2C_SCL_PIN, 1);
        esp_rom_delay_us(10);
        gpio_set_level(BOARD_I2C_SDA_PIN, 1);
        esp_rom_delay_us(10);
        ESP_LOGW(TAG, "I2C SDA now %d%s", gpio_get_level(BOARD_I2C_SDA_PIN),
                 gpio_get_level(BOARD_I2C_SDA_PIN) ? "" : " (a chip is stuck: remove USB and battery power)");
        gpio_reset_pin(BOARD_I2C_SDA_PIN);
        gpio_reset_pin(BOARD_I2C_SCL_PIN);
    }

    void InitializeI2c() {
        RecoverI2cBus();
        i2c_master_bus_config_t cfg = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = BOARD_I2C_SDA_PIN,
            .scl_io_num = BOARD_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .flags = {.enable_internal_pullup = 1},
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &i2c_bus_));
    }

    void InitializeTca9554() {
        if (esp_io_expander_new_i2c_tca9554(i2c_bus_, IO_EXPANDER_ADDR, &io_expander_) != ESP_OK) {
            ESP_LOGE(TAG, "TCA9554 create failed");
            return;
        }
        esp_io_expander_set_dir(io_expander_, IO_EXPANDER_PIN_NUM_4, IO_EXPANDER_INPUT);
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.sclk_io_num = LCD_PCLK_GPIO;
        buscfg.data0_io_num = LCD_DATA0_GPIO;
        buscfg.data1_io_num = LCD_DATA1_GPIO;
        buscfg.data2_io_num = LCD_DATA2_GPIO;
        buscfg.data3_io_num = LCD_DATA3_GPIO;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        buscfg.flags = SPICOMMON_BUSFLAG_QUAD;
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = LCD_CS_GPIO;
        io_config.dc_gpio_num = GPIO_NUM_NC;
        io_config.spi_mode = 0;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 32;
        io_config.lcd_param_bits = 8;
        io_config.flags.quad_mode = true;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

        const co5300_vendor_config_t vendor_config = {
            .init_cmds = kPanelInit,
            .init_cmds_size = sizeof(kPanelInit) / sizeof(kPanelInit[0]),
            .flags = {.use_qspi_interface = 1},
        };
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = LCD_RST_GPIO;
        panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
        panel_config.bits_per_pixel = 16;
        panel_config.vendor_config = (void*)&vendor_config;
        ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(panel_io, &panel_config, &panel));
        esp_lcd_panel_set_gap(panel, 0x06, 0);
        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, false);
        esp_lcd_panel_mirror(panel, false, false);
        esp_lcd_panel_disp_on_off(panel, true);

        display_ = new pet::PetDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT);
        backlight_ = new AmoledBacklight(panel_io);
        backlight_->RestoreBrightness();
    }

    void InitializeTouch() {
        esp_lcd_touch_handle_t tp;
        esp_lcd_touch_config_t tp_cfg = {
            .x_max = DISPLAY_WIDTH - 1,
            .y_max = DISPLAY_HEIGHT - 1,
            .rst_gpio_num = TOUCH_RST_GPIO,
            .int_gpio_num = TOUCH_INT_GPIO,
            .levels = {.reset = 0, .interrupt = 0},
            .flags = {.swap_xy = 0, .mirror_x = 1, .mirror_y = 1},
        };
        esp_lcd_panel_io_handle_t tp_io = nullptr;
        esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
        tp_io_config.scl_speed_hz = 400 * 1000;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus_, &tp_io_config, &tp_io));
        ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_cst9217(tp_io, &tp_cfg, &tp));
        const lvgl_port_touch_cfg_t touch_cfg = {.disp = lv_display_get_default(), .handle = tp};
        lvgl_port_add_touch(&touch_cfg);
    }

    void InitializeButtons() {
        boot_button_.OnClick([]() { pet::PetController::GetInstance().OnButtonClick(); });
        boot_button_.OnLongPress([]() { pet::PetController::GetInstance().RequestWifiConfig(); });
    }

    void InitializePet() {
        pet::PetHal hal{};
        hal.i2c_bus = i2c_bus_;
        hal.imu_int_gpio = IMU_INT2_GPIO;
        hal.imu_addr = IMU_I2C_ADDR;
        hal.sd_clk = SD_CLK_GPIO;
        hal.sd_cmd = SD_CMD_GPIO;
        hal.sd_d0 = SD_D0_GPIO;
        hal.display = display_;
        hal.backlight = backlight_;
        hal.enter_wifi_config = [this]() { EnterWifiConfigMode(); };
        hal.battery = [this](int& level, bool& charging) {
            bool discharging = false;
            return GetBatteryLevel(level, charging, discharging);
        };
        // The pet starts once the display UI exists (Application::Initialize -> SetupUI).
        display_->OnUiReady([hal]() { pet::PetController::GetInstance().Start(hal); });
    }

public:
    DeskBotBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeI2c();
        InitializeTca9554();
        pmic_ = new Pmic(i2c_bus_, 0x34);
        InitializeSpi();
        InitializeDisplay();
        InitializeTouch();
        InitializeButtons();
        InitializePet();
    }

    bool AutoEnterWifiConfigMode() const override { return false; }
    std::string WifiNamePrefix() const override { return "DeskBot"; }

    AudioCodec* GetAudioCodec() override {
        static BoxAudioCodec audio_codec(i2c_bus_, AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
                                         AUDIO_I2S_GPIO_MCLK, AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS,
                                         AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN, AUDIO_CODEC_PA_PIN,
                                         AUDIO_CODEC_ES8311_ADDR, AUDIO_CODEC_ES7210_ADDR,
                                         AUDIO_INPUT_REFERENCE);
        return &audio_codec;
    }

    Display* GetDisplay() override { return display_; }
    Backlight* GetBacklight() override { return backlight_; }

    bool GetBatteryLevel(int& level, bool& charging, bool& discharging) override {
        charging = pmic_->IsCharging();
        discharging = pmic_->IsDischarging();
        level = pmic_->GetBatteryLevel();
        return true;
    }

    void PowerOff() { pmic_->PowerOff(); }
};

DECLARE_BOARD(DeskBotBoard);
