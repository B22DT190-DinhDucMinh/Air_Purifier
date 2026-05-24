void Task_Display(void *pvParameters) {
  // Biến đánh dấu trạng thái sẵn sàng của OLED
  bool oledReady = false;

  for(;;) {
    // 1. KIỂM TRA VÀ TỰ KHỞI TẠO LẠI (AUTO-RECONNECT)
    if (!oledReady) {
      // Khởi động lại giao tiếp I2C
      Wire.begin(I2C_SDA, I2C_SCL);
      Wire.setClock(100000);
      
      // Thử dò tìm địa chỉ OLED trên bus I2C
      Wire.beginTransmission(SCREEN_ADDRESS);
      if (Wire.endTransmission() == 0) {
        // Nếu thấy thiết bị, tiến hành cấu hình lại
        if (display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
          Serial.println(F("[OLED] Phuc hoi ket noi OK!"));
          display.setTextColor(SSD1306_WHITE);
          oledReady = true;
        }
      }

      // Nếu vẫn chưa tìm thấy, đợi 2 giây rồi thử lại ở vòng lặp sau
      if (!oledReady) {
        vTaskDelay(2000 / portTICK_PERIOD_MS);
        continue; 
      }
    }

    // 2. VẼ GIAO DIỆN HIỂN THỊ
    display.clearDisplay();

    // Hiển thị PM 1.0
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("PM 1.0 (ug/m3):");
    
    display.setTextSize(2); 
    display.setCursor(0, 14);
    if (hasPmsData) display.print((int)round(filteredPm1Atmos));
    else            display.print("--");

    // Hiển thị Chế độ (Lấy từ biến toàn cục currentMode)
    display.setTextSize(1);
    display.setCursor(0, 36);
    display.print("Mode: ");
    display.print(modeName(currentMode));

    // Hiển thị Cảnh báo màng lọc
    display.setCursor(0, 50);
    if (realFilterAlertActive()) {
      // Nhấp nháy cảnh báo dựa trên thời gian thực
      if ((millis() / 500) % 2 == 0) display.print("!!! THAY LOI LOC !!!");
    } else {
      display.print("Time using: ");
      display.print(filterRunMinutes);
      display.print(" phut");
    }

    display.display();

    // 3. KIỂM TRA ĐỘ "SỐNG" CỦA KẾT NỐI VẬT LÝ
    // Gửi một tín hiệu nhỏ để kiểm tra xem màn hình còn phản hồi không
    Wire.beginTransmission(SCREEN_ADDRESS);
    if (Wire.endTransmission() != 0) {
      Serial.println(F("[OLED] Mat ket noi - Chuyen sang che do cho..."));
      oledReady = false; 
    }

    // Tần suất cập nhật (500ms một lần)
    vTaskDelay(500 / portTICK_PERIOD_MS); 
  }
}