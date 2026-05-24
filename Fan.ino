#include "esp_task_wdt.h"   // ⭐ WDT

// ─────────────────────────────────────────────────────────
// SOFT TRANSITION (ramp PWM 5% mỗi bước, mỗi 50ms)
// ─────────────────────────────────────────────────────────
int targetPercent = 0;
constexpr int  RAMP_STEP_PERCENT = 5;
constexpr uint32_t RAMP_INTERVAL_MS = 50;

void applyPercent(int percent) {
  if (realFilterAlertActive()) {
    percent = 0; 
  }
  percent = constrain(percent, 0, 100);
  targetPercent = percent;
}

void rampFanTowardTarget() {
  if (currentPercent == targetPercent) return;
  
  if (currentPercent < targetPercent) {
    currentPercent = min(currentPercent + RAMP_STEP_PERCENT, targetPercent);
  } else {
    currentPercent = max(currentPercent - RAMP_STEP_PERCENT, targetPercent);
  }
  
  uint32_t duty = (static_cast<uint32_t>(currentPercent) * PWM_MAX_DUTY) / 100U;
  ledcWrite(FAN_PIN, duty);
}

void Task_Fan(void *pvParameters) {
  currentPercent = -1;
  targetPercent = 0;
  ledcWrite(FAN_PIN, 0);
  currentPercent = 0;

  lastRuntimeTickMs = millis();
  uint32_t lastRampMs = millis();
  
  for (;;) {
   //Test WDT 
    //if (millis() > 30000) {
  //Serial.println("[TEST] Co y treo task...");
  //while (true) {}   // hang vĩnh viễn
//}
    // ⭐ WDT: feed mỗi vòng để báo "tôi còn sống"
    esp_task_wdt_reset();
    
    // ─── 1. Cập nhật chế độ quạt (set target) ───
    switch (currentMode) {
      case MODE_STRONG: 
        applyPercent(STRONG_PERCENT); 
        break;
      case MODE_MEDIUM: 
        applyPercent(MEDIUM_PERCENT); 
        break;
      case MODE_OFF:    
        applyPercent(0);              
        break;
      case MODE_AUTO: {
        // ⭐ B.5: HYSTERESIS — 2 ngưỡng để chống "rung" mode
        if (!realFilterAlertActive() && hasPmsData) {
          if (filteredPm1Atmos >= AUTO_PM1_THRESHOLD_HIGH) {
            applyPercent(STRONG_PERCENT);       // PM ≥ 18 → mạnh
          } else if (filteredPm1Atmos <= AUTO_PM1_THRESHOLD_LOW) {
            applyPercent(MEDIUM_PERCENT);       // PM ≤ 12 → vừa
          }
          // PM trong vùng 12-18: KHÔNG đổi target → giữ trạng thái cũ
          // → chống rung khi PM dao động quanh ngưỡng
        } else {
          applyPercent(0);
        }
        break;
      }
    }

    // ─── 2. Ramp PWM về phía target (mỗi 50ms) ───
    if (millis() - lastRampMs >= RAMP_INTERVAL_MS) {
      lastRampMs = millis();
      rampFanTowardTarget();
    }

    // ─── 3. Tính toán bộ đếm thời gian màng lọc ───
    const unsigned long now = millis();
    const unsigned long elapsed = now - lastRuntimeTickMs;
    lastRuntimeTickMs = now;
    
    if (currentPercent > 0) {
      filterPendingMs += static_cast<uint32_t>(elapsed);
      while (filterPendingMs >= 60000UL) {
        filterPendingMs -= 60000UL; 
        filterRunMinutes++;
        ringBufferSave();
      }
    }

    // ─── 4. Xử lý nút bấm ───
    const bool pressed = (digitalRead(BTN_PIN) == LOW);
    
    if (pressed && !buttonWasPressed) {
      buttonWasPressed = true; 
      buttonPressedMs = now;
    } else if (!pressed && buttonWasPressed) {
      buttonWasPressed = false; 
      
      if (now - buttonPressedMs < BUTTON_HOLD_MS) {
        // Nhấn ngắn: đổi mode theo chu kỳ
        if (!realFilterAlertActive()) {
          Mode nextMode;
          if (currentMode == MODE_STRONG)      nextMode = MODE_MEDIUM;
          else if (currentMode == MODE_MEDIUM) nextMode = MODE_AUTO;
          else if (currentMode == MODE_AUTO)   nextMode = MODE_OFF;
          else                                  nextMode = MODE_STRONG;
          
          // ⭐ B.1: dùng setMode để lưu vào NVS
          setMode(nextMode);
        }
      } else {
        // Nhấn giữ: reset lõi lọc
        filterRunMinutes = 0;
        realFilterAlertMuted = false;
        ringBufferClear();
        ringBufferSave(true);
        prefs.putBool("flt_mute", false);
      }
    }

    vTaskDelay(50 / portTICK_PERIOD_MS); 
  }
}