#include "esp_task_wdt.h"   // ⭐ WDT

// ═════════════════════════════════════════════════════════════
// UART LINK với ESP2 Gateway
// ═════════════════════════════════════════════════════════════

struct __attribute__((packed)) StatusPacket {
  uint8_t  start1;
  uint8_t  start2;
  uint8_t  type;
  uint8_t  mode;
  int      percent;
  int      pm1;
  int      pm25;
  int      pm10;
  uint32_t filterMinutes;
  bool     alertActive;
  bool     sensorAlive;
  uint8_t  checksum;
};

struct __attribute__((packed)) CmdPacket {
  uint8_t start1;
  uint8_t start2;
  uint8_t type;
  uint8_t mode;
  uint8_t checksum;
};

uint8_t calcChecksum(const uint8_t* data, size_t len) {
  uint8_t sum = 0;
  for (size_t i = 0; i < len; i++) sum ^= data[i];
  return sum;
}

void sendStatus() {
  StatusPacket pkt;
  pkt.start1        = 0xAA;
  pkt.start2        = 0x55;
  pkt.type          = 'S';
  pkt.mode          = currentMode;
  pkt.percent       = targetPercent;   // ⭐ Bug B.3 fix: gửi target thay vì current
  pkt.pm1           = (latestPm1Atmos < 0) ? 0 : (int)(filteredPm1Atmos + 0.5f);
  pkt.pm25          = latestPm25Atmos < 0 ? 0 : latestPm25Atmos;
  pkt.pm10          = latestPm10Atmos < 0 ? 0 : latestPm10Atmos;
  pkt.filterMinutes = filterRunMinutes;
  pkt.alertActive   = realFilterAlertActive();
  pkt.sensorAlive   = hasPmsData;
  pkt.checksum      = calcChecksum((uint8_t*)&pkt, sizeof(pkt) - 1);
  
  Serial0.write((uint8_t*)&pkt, sizeof(pkt));
}

void processIncomingCmd() {
  static uint8_t buf[sizeof(CmdPacket)];
  static int bufPos = 0;
  
  while (Serial0.available()) {
    uint8_t b = Serial0.read();
    
    if (bufPos == 0 && b != 0xAA) continue;
    if (bufPos == 1 && b != 0x55) { 
      bufPos = 0;
      if (b == 0xAA) { buf[0] = b; bufPos = 1; }
      continue; 
    }
    
    buf[bufPos++] = b;
    
    if (bufPos == sizeof(CmdPacket)) {
      bufPos = 0;
      CmdPacket* cmd = (CmdPacket*)buf;
      uint8_t expectedChk = calcChecksum(buf, sizeof(CmdPacket) - 1);
      
      if (cmd->checksum != expectedChk) {
        Serial.printf("[UART] Checksum sai (got=%02X expect=%02X)\n",
                      cmd->checksum, expectedChk);
        continue;
      }
      
      if (cmd->type == 'C') {
        if (cmd->mode <= 3) {
          // ⭐ B.1: dùng setMode để lưu vào NVS (đồng bộ với nút bấm)
          setMode((Mode)cmd->mode);
          Serial.printf("[UART] Nhan lenh Mode = %d (%s)\n", 
                        currentMode, modeName(currentMode));
        } else {
          Serial.printf("[UART] Mode khong hop le: %d\n", cmd->mode);
        }
      }
    }
  }
}

void Task_UartLink(void *pvParameters) {
  Serial.println("[UART] Task_UartLink started");
  
  uint32_t lastSend = 0;
  uint32_t loopCount = 0;
  const uint32_t SEND_INTERVAL_MS = 500;
  
  for (;;) {
    // ⭐ WDT: feed mỗi vòng
    esp_task_wdt_reset();
    
    processIncomingCmd();
    
    if (millis() - lastSend >= SEND_INTERVAL_MS) {
      lastSend = millis();
      sendStatus();
      
      if (++loopCount % 10 == 0) {
        Serial.printf("[UART TX] mode=%d pm1=%d pct=%d sensor=%d (sent %lu pkts)\n",
                      currentMode, latestPm1Atmos, currentPercent, 
                      hasPmsData ? 1 : 0, loopCount);
      }
    }
    
    vTaskDelay(20 / portTICK_PERIOD_MS);
  }
}