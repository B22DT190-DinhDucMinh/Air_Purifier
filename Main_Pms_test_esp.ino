#include <Arduino.h>
#include <Plantower_PMS7003.h>
#include <Preferences.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "esp_log.h"
#include "esp_task_wdt.h"     // ⭐ THÊM: Watchdog Timer

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define SCREEN_ADDRESS 0x3C

constexpr uint8_t I2C_SDA = 10; 
constexpr uint8_t I2C_SCL = 4;

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

enum Mode : uint8_t { MODE_STRONG=0, MODE_MEDIUM=1, MODE_AUTO=2, MODE_OFF=3 };
enum BuzzerStep : uint8_t { BUZZER_STEP_BEEP1_ON=0, BUZZER_STEP_BEEP1_OFF=1, BUZZER_STEP_BEEP2_ON=2, BUZZER_STEP_PAUSE=3 };

constexpr uint8_t FAN_PIN = 6;
constexpr uint8_t BTN_PIN = 1;
constexpr uint8_t BUZZER_PIN = 3;
constexpr bool BUZZER_ACTIVE_LEVEL = HIGH;

constexpr uint32_t SERIAL_BAUD = 115200;
constexpr uint32_t PWM_FREQ_HZ = 20000;
constexpr uint8_t PWM_RESOLUTION_BITS = 8;
constexpr uint32_t PWM_MAX_DUTY = (1U << PWM_RESOLUTION_BITS) - 1U;
constexpr int STRONG_PERCENT = 80;
constexpr int MEDIUM_PERCENT = 10;

// ⭐ B.5: 2 ngưỡng hysteresis cho AUTO mode (thay vì 1 ngưỡng cứng)
constexpr float AUTO_PM1_THRESHOLD_HIGH = 18.0f;   // PM ≥ 18 → STRONG
constexpr float AUTO_PM1_THRESHOLD_LOW  = 12.0f;   // PM ≤ 12 → MEDIUM
// Vùng deadband 12-18: giữ nguyên mode hiện tại (chống "rung" AUTO)

constexpr float PMS_FILTER_ALPHA = 0.25f;

constexpr uint32_t PMS_BAUD = 9600;
constexpr int PMS_RX_PIN = 20;
constexpr int PMS_TX_PIN = 21;
constexpr uint32_t BUTTON_HOLD_MS = 1200;
constexpr uint32_t FILTER_SAVE_EVERY_MINUTES = 10;
constexpr uint32_t FILTER_LIMIT_MINUTES = 60UL;
constexpr uint8_t RING_SLOTS = 16;
constexpr uint32_t BUZZER_BEEP_ON_MS = 140;
constexpr uint32_t BUZZER_GAP_MS = 140;
constexpr uint32_t BUZZER_PAUSE_MS = 1100;

constexpr int LINK_TX_PIN = 5;
constexpr int LINK_RX_PIN = 7;
constexpr uint32_t LINK_BAUD = 115200;

// ⭐ Watchdog: timeout 10 giây — nếu task hang quá lâu → reset chip
constexpr uint32_t WDT_TIMEOUT_SEC = 10;

Plantower_PMS7003 pms;
Preferences prefs;

Mode currentMode = MODE_STRONG;
BuzzerStep buzzerStep = BUZZER_STEP_BEEP1_ON;
unsigned long buzzerStepStartedMs = 0;
unsigned long buttonPressedMs = 0;
unsigned long lastRuntimeTickMs = 0;

uint32_t filterRunMinutes = 0;
uint32_t filterPendingMs = 0;
uint8_t ringHead = 0;
uint32_t ringLastSaved = 0;

int currentPercent = 0;
int latestPm1Atmos = -1;
int latestPm25Atmos = -1;
int latestPm10Atmos = -1;
float filteredPm1Atmos = 0.0f;

bool hasPmsData = false;
bool buttonWasPressed = false;
bool longPressHandled = false;
bool realFilterAlertMuted = false;
bool testBuzzerOn = false;
bool buzzerOutputOn = false;
bool buzzerPatternRunning = false;

// Khai báo Task
void Task_Display(void *pvParameters);
void Task_UartLink(void *pvParameters);
void Task_PMS(void *pvParameters);
void Task_Fan(void *pvParameters);
void Task_Buzzer(void *pvParameters);

// ⭐ B.1: hàm setter dùng chung khi đổi mode → lưu NVS
void setMode(Mode newMode);

const char* modeName(Mode mode) {
  switch (mode) {
    case MODE_STRONG: return "MANH";
    case MODE_MEDIUM: return "VUA";
    case MODE_AUTO: return "AUTO";
    case MODE_OFF: return "TAT";
    default: return "?";
  }
}

Mode modeFromString(const String& s) {
  if (s == "STRONG") return MODE_STRONG;
  if (s == "MEDIUM") return MODE_MEDIUM;
  if (s == "AUTO") return MODE_AUTO;
  return MODE_OFF;
}

bool realFilterAlertActive() { return filterRunMinutes >= FILTER_LIMIT_MINUTES; }
bool anyAlertAudible() { return testBuzzerOn || (realFilterAlertActive() && !realFilterAlertMuted); }

// ⭐ B.1: setter dùng chung — đổi mode + lưu vào NVS
void setMode(Mode newMode) {
  if (currentMode != newMode) {
    currentMode = newMode;
    prefs.putUChar("last_mode", (uint8_t)newMode);
    Serial.printf("[MODE] Da luu mode = %d (%s)\n", newMode, modeName(newMode));
  }
}

String ringKey(uint8_t slot) {
  char buf[10];
  snprintf(buf, sizeof(buf), "flt_r%02u", (unsigned)slot);
  return String(buf);
}

void ringBufferSave(bool force = false) {
  if (!force && (filterRunMinutes - ringLastSaved < FILTER_SAVE_EVERY_MINUTES)) return;
  prefs.putULong(ringKey(ringHead).c_str(), filterRunMinutes);
  ringHead = (ringHead + 1) % RING_SLOTS;
  prefs.putUChar("flt_head", ringHead);
  ringLastSaved = filterRunMinutes;
}

uint32_t ringBufferLoad() {
  uint32_t maxVal = 0;
  for (uint8_t i = 0; i < RING_SLOTS; i++) {
    uint32_t v = prefs.getULong(ringKey(i).c_str(), 0);
    if (v > maxVal) maxVal = v;
  }
  return maxVal;
}

void ringBufferClear() {
  for (uint8_t i = 0; i < RING_SLOTS; i++) {
    prefs.putULong(ringKey(i).c_str(), 0);
  }
  ringHead = 0;
  ringLastSaved = 0;
  prefs.putUChar("flt_head", 0);
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(500);
  esp_log_level_set("i2c.master", ESP_LOG_NONE);
  esp_log_level_set("i2c", ESP_LOG_NONE);

  pinMode(BTN_PIN, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, !BUZZER_ACTIVE_LEVEL);

  ledcAttach(FAN_PIN, PWM_FREQ_HZ, PWM_RESOLUTION_BITS);
  ledcWrite(FAN_PIN, 0);

  Serial1.begin(PMS_BAUD, SERIAL_8N1, PMS_RX_PIN, PMS_TX_PIN);
  pms.init(&Serial1);

  Serial0.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);

  prefs.begin("fanctl", false);
  filterRunMinutes = ringBufferLoad();
  ringLastSaved = filterRunMinutes;
  ringHead = prefs.getUChar("flt_head", 0);
  realFilterAlertMuted = prefs.getBool("flt_mute", false);
  if (!realFilterAlertActive()) realFilterAlertMuted = false;

  // ⭐ B.1: KHÔI PHỤC MODE TỪ NVS (sau reboot vẫn nhớ chế độ user đang dùng)
  uint8_t savedMode = prefs.getUChar("last_mode", MODE_STRONG);
  if (savedMode <= 3) {
    currentMode = (Mode)savedMode;
  } else {
    currentMode = MODE_STRONG;   // fallback nếu NVS có giá trị lạ
  }
  Serial.printf("[BOOT] Khoi phuc mode tu NVS: %d (%s)\n", currentMode, modeName(currentMode));

  Serial.println("=================================");
  Serial.println("KHOI DONG WORKER (UART LINK)");
  Serial.printf("Link: TX=GPIO%d, RX=GPIO%d, baud=%lu\n", 
                LINK_TX_PIN, LINK_RX_PIN, LINK_BAUD);
  Serial.println("=================================");

  // ⭐ WATCHDOG: khởi tạo Task Watchdog Timer
  esp_task_wdt_config_t wdtConfig = {
    .timeout_ms      = WDT_TIMEOUT_SEC * 1000,
    .idle_core_mask  = 0,        // không monitor idle task
    .trigger_panic   = true      // hết timeout → reset chip
  };
  esp_task_wdt_init(&wdtConfig);
  Serial.printf("[WDT] Watchdog init, timeout=%lus\n", WDT_TIMEOUT_SEC);

  // Tạo các task — lấy handle để đăng ký vào WDT
  TaskHandle_t hFan, hPms, hUart;
  xTaskCreate(Task_Display,  "Oled_Task", 4096, NULL, 1, NULL);    // không cần WDT
  xTaskCreate(Task_PMS,      "PMS_Task",  4096, NULL, 3, &hPms);
  xTaskCreate(Task_Fan,      "Fan_Task",  4096, NULL, 3, &hFan);
  xTaskCreate(Task_Buzzer,   "Buz_Task",  2048, NULL, 2, NULL);    // không cần WDT
  xTaskCreate(Task_UartLink, "Uart_Task", 4096, NULL, 2, &hUart);

  // Đăng ký 3 task quan trọng vào WDT
  esp_task_wdt_add(hFan);
  esp_task_wdt_add(hPms);
  esp_task_wdt_add(hUart);
  Serial.println("[WDT] Da dang ky Task_Fan, Task_PMS, Task_UartLink");
}

void loop() { vTaskDelete(NULL); }