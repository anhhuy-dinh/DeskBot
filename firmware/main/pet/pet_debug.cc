// Developer console over the USB serial port. Lets a host script drive and inspect the pet:
//   snap               -> prints a base64 JPEG screenshot between SNAP-BEGIN/SNAP-END lines
//   expr <name>        -> show an expression for 4 s
//   event <name>       -> inject a sense event (tap, pet, shake, pickup, ...)
//   theme <name>       -> switch theme
//   screen <name>      -> open a UI screen (eyes, menu, dice, coin, ttt, clock)
//   status             -> print mood/sensor status JSON
#include "pet_debug.h"

#include <driver/usb_serial_jtag.h>
#include <driver/usb_serial_jtag_vfs.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/base64.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "pet_controller.h"
#include "pet_display.h"

#define TAG "PetDebug"

namespace pet {
namespace {

PetDisplay* g_display = nullptr;

void PrintSnapshot() {
    std::string jpeg;
    if (!g_display->SnapshotToJpeg(jpeg, 70)) {
        printf("SNAP-ERROR\n");
        return;
    }
    printf("\nSNAP-BEGIN %u\n", (unsigned)jpeg.size());
    constexpr size_t kChunk = 384;  // multiple of 3 -> chunks concatenate cleanly
    unsigned char out[kChunk / 3 * 4 + 4];
    for (size_t off = 0; off < jpeg.size(); off += kChunk) {
        size_t n = std::min(kChunk, jpeg.size() - off);
        size_t olen = 0;
        mbedtls_base64_encode(out, sizeof(out), &olen,
                              reinterpret_cast<const unsigned char*>(jpeg.data()) + off, n);
        fwrite(out, 1, olen, stdout);
        fputc('\n', stdout);
    }
    printf("SNAP-END\n");
    fflush(stdout);
}

void Handle(char* line) {
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = '\0';
    std::string a = arg ? arg : "";
    auto& pc = PetController::GetInstance();
    if (strcmp(line, "snap") == 0) {
        PrintSnapshot();
    } else if (strcmp(line, "expr") == 0) {
        pc.DebugExpression(a);
    } else if (strcmp(line, "event") == 0) {
        pc.DebugEvent(a);
    } else if (strcmp(line, "theme") == 0) {
        pc.SetThemeByName(a, true);
    } else if (strcmp(line, "screen") == 0) {
        pc.DebugScreen(a);
    } else if (strcmp(line, "imu") == 0) {
        pc.DebugImu();
    } else if (strcmp(line, "status") == 0) {
        printf("STATUS %s\n", pc.StatusJson().c_str());
    } else if (line[0]) {
        printf("unknown command: %s\n", line);
    }
    fflush(stdout);
}

void ConsoleTask(void*) {
    char line[96];
    size_t len = 0;
    while (true) {
        int c = fgetc(stdin);
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (c == '\r') continue;
        if (c == '\n') {
            line[len] = '\0';
            Handle(line);
            len = 0;
        } else if (len + 1 < sizeof(line)) {
            line[len++] = static_cast<char>(c);
        }
    }
}

}  // namespace

void StartDebugConsole(PetDisplay* display) {
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    g_display = display;
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "USB serial driver install failed; debug console disabled");
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    xTaskCreate(ConsoleTask, "pet_debug", 6144, nullptr, 2, nullptr);
    ESP_LOGI(TAG, "Debug console ready (snap/expr/event/theme/screen/status)");
#else
    (void)display;
#endif
}

}  // namespace pet
