#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>

const char* WIFI_SSID = "TP-Link_4074";
const char* WIFI_PASS = "21957277";

WebServer server(80);
WebSocketsServer webSocket(81);

constexpr int LINK_TX_PIN = 5;
constexpr int LINK_RX_PIN = 7;
constexpr uint32_t LINK_BAUD = 115200;

// Cấu trúc gói status (ESP1 → ESP2) — phải GIỐNG hệt ESP1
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
  bool     sensorAlive;     // ⭐ THÊM: khớp struct ESP1
  uint8_t  checksum;
};

struct __attribute__((packed)) CmdPacket {
  uint8_t start1;
  uint8_t start2;
  uint8_t type;
  uint8_t mode;
  uint8_t checksum;
};

// Default state: mode=TAT, sensorAlive=false (chưa biết)
StatusPacket lastStatus = {0xAA, 0x55, 'S', 3, 0, 0, 0, 0, 0, false, false, 0};
volatile uint32_t totalPacketCount = 0;
volatile uint32_t lastRecvMs = 0;

uint8_t calcChecksum(const uint8_t* data, size_t len) {
  uint8_t sum = 0;
  for (size_t i = 0; i < len; i++) sum ^= data[i];
  return sum;
}

const char* modeName(uint8_t mode) {
  switch (mode) {
    case 0: return "MANH"; case 1: return "VUA";
    case 2: return "AUTO"; case 3: return "TAT";
    default: return "?";
  }
}

uint8_t modeFromString(const String& s) {
  if (s == "STRONG") return 0;
  if (s == "MEDIUM") return 1;
  if (s == "AUTO")   return 2;
  return 3;
}

void sendStatusToAll() {
  StaticJsonDocument<384> doc;
  
  uint32_t silenceMs = millis() - lastRecvMs;
  bool linkAlive = (silenceMs < 3000);
  
  doc["mode"]          = modeName(lastStatus.mode);
  doc["percent"]       = lastStatus.percent;
  doc["pm1"]           = lastStatus.pm1;
  doc["pm25"]          = lastStatus.pm25;
  doc["pm10"]          = lastStatus.pm10;
  doc["filterMinutes"] = lastStatus.filterMinutes;
  doc["filterLimit"]   = 60;
  doc["alertActive"]   = lastStatus.alertActive;
  doc["linkAlive"]     = linkAlive;
  doc["silenceMs"]     = silenceMs;
  doc["sensorAlive"]   = lastStatus.sensorAlive;   // ⭐ THÊM
  
  String out;
  serializeJson(doc, out);
  webSocket.broadcastTXT(out);
}

void sendCmdToEsp1(uint8_t mode) {
  CmdPacket pkt;
  pkt.start1   = 0xAA;
  pkt.start2   = 0x55;
  pkt.type     = 'C';
  pkt.mode     = mode;
  pkt.checksum = calcChecksum((uint8_t*)&pkt, sizeof(pkt) - 1);
  Serial0.write((uint8_t*)&pkt, sizeof(pkt));
  Serial.printf("[UART->ESP1] mode=%d (%s)\n", mode, modeName(mode));
}

void processIncomingStatus() {
  static uint8_t buf[sizeof(StatusPacket)];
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
    
    if (bufPos == sizeof(StatusPacket)) {
      bufPos = 0;
      StatusPacket* p = (StatusPacket*)buf;
      uint8_t expectedChk = calcChecksum(buf, sizeof(StatusPacket) - 1);
      
      if (p->checksum != expectedChk) {
        Serial.printf("[UART] Checksum SAI (got=%02X expect=%02X)\n",
                      p->checksum, expectedChk);
        continue;
      }
      
      if (p->type == 'S') {
        memcpy(&lastStatus, p, sizeof(StatusPacket));
        totalPacketCount++;
        lastRecvMs = millis();
        
        if (webSocket.connectedClients() > 0) {
          sendStatusToAll();
        }
      }
    }
  }
}

void onWebSocketEvent(uint8_t clientNum, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED: {
      IPAddress ip = webSocket.remoteIP(clientNum);
      Serial.printf("[WS] Client #%u connected from %s\n", clientNum, ip.toString().c_str());
      sendStatusToAll();
      break;
    }
    case WStype_DISCONNECTED:
      Serial.printf("[WS] Client #%u disconnected\n", clientNum);
      break;
    case WStype_TEXT: {
      StaticJsonDocument<128> cmd;
      DeserializationError err = deserializeJson(cmd, payload, length);
      if (err) {
        webSocket.sendTXT(clientNum, "{\"error\":\"invalid JSON\"}");
        return;
      }
      if (cmd.containsKey("mode")) {
        const char* m = cmd["mode"];
        uint8_t newMode = modeFromString(String(m));
        sendCmdToEsp1(newMode);
      }
      break;
    }
    default: break;
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n===== KHOI DONG GATEWAY (UART) =====");

  Serial0.begin(LINK_BAUD, SERIAL_8N1, LINK_RX_PIN, LINK_TX_PIN);
  Serial.printf("[UART] Link: TX=GPIO%d, RX=GPIO%d, baud=%lu\n",
                LINK_TX_PIN, LINK_RX_PIN, LINK_BAUD);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(500);
    Serial.print(".");
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n[WiFi] OK! IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WiFi] KHONG ket noi - dashboard se khong truy cap duoc");
  }

  server.on("/", HTTP_GET, []() {
    server.sendHeader("Access-Control-Allow-Origin", "*");
    String info = "ESP Gateway (UART Link)\n";
    info += "WebSocket: ws://" + WiFi.localIP().toString() + ":81\n";
    info += "UART packets received: " + String(totalPacketCount) + "\n";
    info += "Last mode: " + String(modeName(lastStatus.mode)) + "\n";
    info += "Last PM1: " + String(lastStatus.pm1) + "\n";
    info += "Sensor alive: " + String(lastStatus.sensorAlive ? "YES" : "NO") + "\n";
    info += "Silence ms: " + String(millis() - lastRecvMs) + "\n";
    server.send(200, "text/plain", info);
  });
  server.onNotFound([]() {
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.sendHeader("Access-Control-Allow-Methods", "GET,POST,OPTIONS");
    server.send(204);
  });
  server.begin();

  webSocket.begin();
  webSocket.onEvent(onWebSocketEvent);
  webSocket.enableHeartbeat(15000, 3000, 2);
  
  Serial.println("[WS] WebSocket server start tren port 81");
  Serial.println("===== SETUP HOAN TAT =====\n");
  
  lastRecvMs = millis();
}

unsigned long lastPushTime = 0;
unsigned long lastLogTime  = 0;
unsigned long lastWifiCheckMs = 0;

void loop() {
  // Auto-reconnect WiFi mỗi 5s nếu mất kết nối
  if (millis() - lastWifiCheckMs > 5000) {
    lastWifiCheckMs = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WiFi] Mat ket noi, thu reconnect...");
      WiFi.disconnect();
      delay(200);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }
  
  server.handleClient();
  webSocket.loop();
  
  processIncomingStatus();
  
  if (millis() - lastPushTime > 1000) {
    lastPushTime = millis();
    if (webSocket.connectedClients() > 0) {
      sendStatusToAll();
    }
  }
  
  if (millis() - lastLogTime > 5000) {
    lastLogTime = millis();
    uint32_t silenceMs = millis() - lastRecvMs;
    Serial.printf("[STATE] uart_pkts=%lu, clients=%d, mode=%s, pm1=%d, sensor=%s, silence=%lums\n",
                  totalPacketCount,
                  webSocket.connectedClients(),
                  modeName(lastStatus.mode),
                  lastStatus.pm1,
                  lastStatus.sensorAlive ? "OK" : "DEAD",
                  silenceMs);
    
    if (silenceMs > 3000) {
      Serial.println("[WARN] >3s khong nhan UART tu ESP1 - check day noi!");
    }
  }
  
  delay(1);
}