#include "esp_task_wdt.h"   // ⭐ WDT

void Task_PMS(void *pvParameters) {
  vTaskDelay(1000 / portTICK_PERIOD_MS);
  Serial.println("[PMS] Task_PMS started");
  
  uint32_t lastFrameMs = millis();
  uint32_t lastReinitMs = 0;
  const uint32_t PMS_TIMEOUT_MS = 10000;
  const uint32_t PMS_REINIT_INTERVAL_MS = 5000;
  
  for (;;) {
    // ⭐ WDT: feed mỗi vòng
    esp_task_wdt_reset();
    
    pms.updateFrame(); 
    
    if (pms.hasNewData()) {
      lastFrameMs = millis();
      
      latestPm1Atmos  = pms.getPM_1_0_atmos();
      latestPm25Atmos = pms.getPM_2_5_atmos();
      latestPm10Atmos = pms.getPM_10_0_atmos();

      if (!hasPmsData) {
        filteredPm1Atmos = static_cast<float>(latestPm1Atmos);
        hasPmsData = true;
        Serial.println("[PMS] Phat hien cam bien, da khoi phuc ket noi!");
      } else {
        float old_val = (1.0f - PMS_FILTER_ALPHA) * filteredPm1Atmos;
        float new_val = PMS_FILTER_ALPHA * static_cast<float>(latestPm1Atmos);
        filteredPm1Atmos = old_val + new_val;
      }
    }
    
    // Phát hiện chết + auto reconnect
    if (millis() - lastFrameMs > PMS_TIMEOUT_MS) {
      if (hasPmsData) {
        Serial.println("[PMS] Mat ket noi cam bien (>10s khong co frame)");
        hasPmsData = false;
        latestPm1Atmos = -1;
        latestPm25Atmos = -1;
        latestPm10Atmos = -1;
      }
      
      if (millis() - lastReinitMs >= PMS_REINIT_INTERVAL_MS) {
        lastReinitMs = millis();
        Serial.println("[PMS] Re-init UART de probe cam bien...");
        
        Serial1.end();
        vTaskDelay(50 / portTICK_PERIOD_MS);
        
        Serial1.begin(PMS_BAUD, SERIAL_8N1, PMS_RX_PIN, PMS_TX_PIN);
        pms.init(&Serial1);
        
        while (Serial1.available()) Serial1.read();
      }
    }
    
    vTaskDelay(200 / portTICK_PERIOD_MS); 
  }
}