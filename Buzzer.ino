void Task_Buzzer(void *pvParameters) {
  for (;;) {
    // 1. Kiểm tra điều kiện bật/tắt chuỗi cảnh báo
    if (anyAlertAudible() && !buzzerPatternRunning) {
      buzzerPatternRunning = true; 
      buzzerStep = BUZZER_STEP_BEEP1_ON; 
      buzzerStepStartedMs = millis(); 
      digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LEVEL);
      
    } else if (!anyAlertAudible() && buzzerPatternRunning) {
      buzzerPatternRunning = false;
      digitalWrite(BUZZER_PIN, !BUZZER_ACTIVE_LEVEL); // Tắt phần cứng
    } 
    
    // 🛡️ CHỐT AN TOÀN: Nếu không ở chế độ cảnh báo, ép chân còi xuống mức Tắt
    if (!buzzerPatternRunning) {
      digitalWrite(BUZZER_PIN, !BUZZER_ACTIVE_LEVEL);
    }

    // 2. Điều khiển nhịp Bíp Bíp theo thời gian (State Machine)
    if (buzzerPatternRunning) {
      unsigned long now = millis();
      uint32_t duration;
      
      if (buzzerStep == BUZZER_STEP_BEEP1_ON || buzzerStep == BUZZER_STEP_BEEP2_ON) {
        duration = BUZZER_BEEP_ON_MS;
      } else if (buzzerStep == BUZZER_STEP_PAUSE) {
        duration = BUZZER_PAUSE_MS;
      } else {
        duration = BUZZER_GAP_MS;
      }
      
      if (now - buzzerStepStartedMs >= duration) {
        // Chuyển sang nhịp tiếp theo
        if (buzzerStep == BUZZER_STEP_PAUSE) {
          buzzerStep = BUZZER_STEP_BEEP1_ON;
        } else {
          buzzerStep = static_cast<BuzzerStep>(buzzerStep + 1);
        }
        
        buzzerStepStartedMs = now;
        
        bool isOn = (buzzerStep == BUZZER_STEP_BEEP1_ON || buzzerStep == BUZZER_STEP_BEEP2_ON);
        
        if (isOn) {
          digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LEVEL);
        } else {
          digitalWrite(BUZZER_PIN, !BUZZER_ACTIVE_LEVEL);
        }
      }
    }
    
    // Tần số làm mới tác vụ: 50 lần/giây, nghỉ 20 ms
    vTaskDelay(20 / portTICK_PERIOD_MS);
  }
}