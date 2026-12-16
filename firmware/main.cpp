#include <WiFi.h>
#include <PubSubClient.h>

const char* ssid = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

const char* mqtt_server = "broker.emqx.io";
const char* mqtt_topic = "t12/elderly_care/room01";

const int PIR_PIN = 27;
const int BUZZER_PIN = 26;
const int BAT_PIN = 34;

const unsigned long WARMUP_TIME = 30000;     // 30秒暖機緩衝
const unsigned long NO_MOTION_LIMIT = 30000; // 測試用：30秒無移動即警報
const float CALIB_FACTOR = 2.00;             // 100k:100k 分壓倍率，可用三用電表微調

WiFiClient espClient;
PubSubClient client(espClient);

unsigned long bootTime = 0;
unsigned long lastMotionTime = 0;
unsigned long lastPublishTime = 0;
bool alerted = false;

float readBatteryVoltage() {
  long sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += analogRead(BAT_PIN);
    delay(5);
  }
  float avgRaw = sum / 16.0;
  // ESP32 12-bit ADC (0~4095)，參考電壓約 3.3V，再乘上分壓倍率
  float pinVolt = (avgRaw / 4095.0) * 3.3;
  return pinVolt * CALIB_FACTOR;
}

int voltageToPercent(float v) {
  int pct = (int)((v - 3.30) / (4.20 - 3.30) * 100.0);
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return pct;
}

void reconnect() {
  while (!client.connected()) {
    String clientId = "ESP32-T12-" + String(random(0xffff), HEX);
    if (!client.connect(clientId.c_str())) delay(1000);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  analogReadResolution(12);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(500);
  Serial.println("WiFi 已連線");

  client.setServer(mqtt_server, 1883);
  bootTime = millis();
  lastMotionTime = bootTime;
}

void loop() {
  if (!client.connected()) reconnect();
  client.loop();

  unsigned long now = millis();

  if (now - bootTime < WARMUP_TIME) {
    lastMotionTime = now;
    if (now - lastPublishTime >= 2000) {
      float vBat = readBatteryVoltage();
      int batPct = voltageToPercent(vBat);
      String payload = "{\"status\":\"WARMUP\",\"idle\":0,\"battery\":" + String(batPct) + ",\"voltage\":" + String(vBat, 2) + "}";
      client.publish(mqtt_topic, payload.c_str());
      lastPublishTime = now;
    }
    return;
  }

  if (digitalRead(PIR_PIN) == HIGH) {
    lastMotionTime = now;
    alerted = false;
    digitalWrite(BUZZER_PIN, LOW);
  } else if (now - lastMotionTime >= NO_MOTION_LIMIT) {
    alerted = true;
    digitalWrite(BUZZER_PIN, (now % 1000) < 300 ? HIGH : LOW);
  }

  if (now - lastPublishTime >= 2000) {
    unsigned long idleSec = (now - lastMotionTime) / 1000;
    float vBat = readBatteryVoltage();
    int batPct = voltageToPercent(vBat);
    String status = alerted ? "ALERT" : "NORMAL";
    String payload = "{\"status\":\"" + status + "\",\"idle\":" + String(idleSec) + ",\"battery\":" + String(batPct) + ",\"voltage\":" + String(vBat, 2) + "}";
    client.publish(mqtt_topic, payload.c_str());
    Serial.println("上傳: " + payload);
    lastPublishTime = now;
  }
}