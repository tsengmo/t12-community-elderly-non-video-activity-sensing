#include <WiFi.h>
#include <WiFiManager.h>   // tzapu/WiFiManager（Arduino 程式庫管理員安裝）
#include <Preferences.h>
#include <PubSubClient.h>

// Wi-Fi 走三層配網（免改程式，見下方 setup_wifi）
const char* mqtt_server = "broker.emqx.io";
const char* mqtt_topic = "t12/elderly_care/room01";        // 既有 topic/payload 不變
const char* mqtt_cmd_topic = "t12/elderly_care/room01/cmd"; // 儀表板 Wi-Fi 遠端切換指令

const int PIR_PIN = 27;
const int BUZZER_PIN = 26;
const int BAT_PIN = 34;

const unsigned long WARMUP_TIME = 30000;     // 30秒暖機緩衝
const unsigned long NO_MOTION_LIMIT = 30000; // 測試用：30秒無移動即警報
const float CALIB_FACTOR = 2.00;             // 100k:100k 分壓倍率，可用三用電表微調

WiFiClient espClient;
PubSubClient client(espClient);

// ================= 三層配網（免改程式換 Wi-Fi） =================
// 1) Preferences 記住上次成功連上的 Wi-Fi（網頁切換/配網成功時寫入，試連 10 秒）
// 2) DEFAULT_WIFI_LIST 預設清單（公開版只有 placeholder，會自動跳過）
// 3) WiFiManager 熱點 T12-Setup（密碼 12345678，192.168.4.1）
//    手機連上選網路輸密碼，成功後存入 Preferences；配網頁為繁體中文介面
//    （setTitle + setCustomHeadElement 注入 JS 翻譯按鈕/標籤，只注入 script
//     不注入 style，避免覆蓋 WiFiManager 原 CSS；內建語言無中文，故不用語言檔）
// 已連網時可用儀表板「Wi-Fi 設定」經 MQTT 遠端掃描/切換
// （CMD_SCAN_WIFI / CMD_SET_WIFI:ssid|pass，失敗自動退回原 Wi-Fi）。
// 長按 BOOT 鍵（GPIO0）3 秒清除所有配網紀錄並重啟。
// 注意：配網熱點開啟期間（最長 180 秒）主迴圈暫停，配網完成或逾時後恢復。

// 第 2 層預設清單：公開版只放 placeholder（程式會自動跳過 YOUR_ 開頭）。
// 自己燒錄版可改成家裡路由器/常用手機熱點，多組就多加幾行；
// 真密碼只留在自己電腦的副本，切勿推上公開 repo。
struct WifiCred { const char* ssid; const char* pass; };
const WifiCred DEFAULT_WIFI_LIST[] = {
  { "YOUR_WIFI_SSID", "YOUR_WIFI_PASSWORD" },
};
const char* SETUP_AP_NAME = "T12-Setup";  // 第 3 層配網熱點
const char* SETUP_AP_PASS = "12345678";
#define BOOT_PIN 0                              // BOOT 鍵，長按 3 秒重置配網
WiFiManager wifiManager;
Preferences prefs;
String currentSsid = "";   // 目前（上次成功）連上的 Wi-Fi，背景重連用
String currentPass = "";
String pendingWifiResult = "";  // 切換結果待 MQTT 重連後回報儀表板
uint32_t tNetRetry = 0;
uint32_t tBootPress = 0;

// 配網頁繁中化：WiFiManager 內建語言無中文，完整字串檔需編譯旗標（不適合
// Arduino IDE），故以官方支援的 setCustomHeadElement 注入 JS，
// 在頁面載入後把按鈕/標籤/placeholder 換成繁體中文（只注入 script）。
const char* WM_ZH_HEAD = R"WMZH(<script>
window.addEventListener('DOMContentLoaded',function(){
  var map={
    'Configure WiFi':'設定 Wi-Fi','Configure WiFi (No scan)':'設定 Wi-Fi（不掃描）',
    'Info':'裝置資訊','Setup':'設定','Close':'關閉','Restart':'重新啟動',
    'Exit':'離開','Erase':'清除設定','Update':'更新韌體','Save':'儲存',
    'Refresh':'重新掃描','Back':'返回','Erase WiFi config':'清除 Wi-Fi 設定',
    'SSID':'Wi-Fi 名稱（SSID）','Password':'密碼','Show Password':'顯示密碼',
    'WiFi':'Wi-Fi 資訊','Available pages':'可用頁面',
    'Chip rev':'晶片版本','Last reset reason':'上次重置原因',
    'Access point hostname':'配網熱點主機名稱','PSRAM Size':'PSRAM 大小',
    'Temperature':'溫度','Hall':'霍爾感測','Flash chip ID':'Flash 晶片 ID',
    'Core version':'核心版本','Boot version':'開機版本','Real flash size':'實際 Flash 大小',
    'Memory - Sketch size':'記憶體－程式大小','Memory - Free heap':'記憶體－可用堆積',
    'Uptime':'開機時間','Chip ID':'晶片 ID','Flash size':'Flash 大小',
    'SDK version':'SDK 版本','CPU frequency':'CPU 頻率',
    'Access point IP':'配網熱點 IP','Access point MAC':'配網熱點 MAC',
    'Access point SSID':'配網熱點名稱','BSSID':'BSSID',
    'Station SSID':'目前連線 Wi-Fi','Station IP':'裝置 IP',
    'Station gateway':'閘道器','Station subnet':'子網路遮罩',
    'DNS Server':'DNS 伺服器','Hostname':'主機名稱','Station MAC':'裝置 MAC',
    'Connected':'已連線','Autoconnect':'自動連線','WiFiManager':'WiFiManager 版本',
    'Arduino':'Arduino 版本','ESP-SDK/IDF':'ESP-SDK/IDF 版本','Build date':'編譯日期'
  };
  document.querySelectorAll('button,label,dt,h3,strong').forEach(function(el){
    var t=(el.textContent||'').trim();
    if(map[t]) el.textContent=map[t];
  });
  var s=document.getElementById('s'); if(s) s.placeholder='請點選上方網路，或輸入 Wi-Fi 名稱（SSID）';
  var p=document.getElementById('p'); if(p) p.placeholder='請輸入 Wi-Fi 密碼';
  var phrases=[
    ['Saving Credentials','正在儲存設定'],
    ['Trying to connect ESP to network.','正在嘗試連線到所選網路。'],
    ['If it fails reconnect to AP to try again','若失敗，請重新連上配網熱點再試一次'],
    ['Saved','已儲存'],['Not connected','尚未連線'],['Connected','已連線'],
    ['with IP','IP 位址：'],['No AP set','尚未設定 Wi-Fi'],
    ['Authentication failure','驗證失敗（密碼可能錯誤）'],
    ['AP not found','找不到該 Wi-Fi'],['Could not connect','無法連線'],
    ['Update failed!','更新失敗！'],['Reboot device and try again','請重新啟動裝置後再試一次'],
    ['Update successful.','更新成功。'],['Device rebooting now...','裝置正在重新啟動…'],
    ['Used / Total bytes','已用／總位元組'],['bytes available','位元組可用'],
    ['mins','分'],['secs','秒']
  ];
  document.querySelectorAll('.msg,dd').forEach(function(el){
    var walker=document.createTreeWalker(el,NodeFilter.SHOW_TEXT);
    var node;
    while((node=walker.nextNode())){
      var v=node.nodeValue;
      phrases.forEach(function(pair){ v=v.split(pair[0]).join(pair[1]); });
      v=v.replace(/^\s*to\s+/,'：');
      node.nodeValue=v;
    }
  });
});
</script>)WMZH";

bool tryConnectWifi(const String& ssid, const String& pass, uint32_t timeoutMs) {
  if (ssid.length() == 0) return false;
  Serial.printf("[Wi-Fi] 試連 %s ...\n", ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("[Wi-Fi] 已連上 %s，IP=%s\n", ssid.c_str(),
                    WiFi.localIP().toString().c_str());
      return true;
    }
    delay(50);
  }
  Serial.printf("[Wi-Fi] %s 連線逾時\n", ssid.c_str());
  return false;
}

void saveWifiCred(const String& ssid, const String& pass) {
  prefs.begin("t12wifi", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.end();
  currentSsid = ssid;
  currentPass = pass;
}

void setup_wifi() {
  pinMode(BOOT_PIN, INPUT_PULLUP);
  WiFi.mode(WIFI_STA);
  // 第 1 層：Preferences 記住的上次成功網路（10 秒）
  prefs.begin("t12wifi", true);
  String savedSsid = prefs.getString("ssid", "");
  String savedPass = prefs.getString("pass", "");
  prefs.end();
  if (savedSsid.length() > 0 && tryConnectWifi(savedSsid, savedPass, 10000UL)) {
    currentSsid = savedSsid;
    currentPass = savedPass;
    return;
  }
  // 第 2 層：預設清單逐組試（每組 10 秒，跳過 placeholder 與已試過的）
  for (size_t i = 0; i < sizeof(DEFAULT_WIFI_LIST) / sizeof(DEFAULT_WIFI_LIST[0]); i++) {
    String ssid = DEFAULT_WIFI_LIST[i].ssid;
    if (ssid.startsWith("YOUR_") || ssid == savedSsid) continue;
    if (tryConnectWifi(ssid, DEFAULT_WIFI_LIST[i].pass, 10000UL)) {
      saveWifiCred(ssid, DEFAULT_WIFI_LIST[i].pass);
      return;
    }
  }
  // 第 3 層：WiFiManager 配網熱點（手機連 T12-Setup → 192.168.4.1，繁中介面）
  Serial.println("[Wi-Fi] 進入配網模式：手機連熱點 T12-Setup（密碼 12345678），開 192.168.4.1 設定");
  wifiManager.setTitle("T12 社區活動感測 Wi-Fi 設定");
  wifiManager.setCustomHeadElement(WM_ZH_HEAD);
  wifiManager.setConfigPortalTimeout(180);
  wifiManager.setConnectTimeout(15);
  if (wifiManager.startConfigPortal(SETUP_AP_NAME, SETUP_AP_PASS)) {
    saveWifiCred(WiFi.SSID(), WiFi.psk());
    Serial.printf("[Wi-Fi] 配網完成，已儲存 %s\n", currentSsid.c_str());
  } else {
    Serial.println("[Wi-Fi] 配網逾時/失敗，離線運作；重開機或長按 BOOT 3 秒可再配網");
    WiFi.mode(WIFI_STA);
  }
}

// 遠端掃描：回傳 "WIFI_LIST:\n<ssid1>\n<ssid2>..."（依訊號強度、去重、最多 20 個）
// 發到既有狀態 topic，儀表板以 WIFI_LIST: 前綴辨識，不影響原數據流。
void handleScanWifi() {
  Serial.println("[Wi-Fi] 遠端掃描中...");
  int n = WiFi.scanNetworks();
  String out = "WIFI_LIST:";
  int added = 0;
  bool used[64] = { false };
  for (int round = 0; round < n && added < 20; round++) {
    int best = -1;
    for (int i = 0; i < n && i < 64; i++) {
      if (used[i] || WiFi.SSID(i).length() == 0) continue;
      if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
    }
    if (best < 0) break;
    used[best] = true;
    String ssid = WiFi.SSID(best);
    if (out.indexOf("\n" + ssid + "\n") >= 0) continue;  // 去重（同名多 AP）
    out += "\n" + ssid;
    added++;
  }
  WiFi.scanDelete();
  client.publish((String(mqtt_topic)).c_str(), out.c_str());
  Serial.printf("[Wi-Fi] 掃描回傳 %d 個網路\n", added);
}

// 遠端切換：試連新 Wi-Fi 15 秒，成功寫 Preferences；失敗退回原 Wi-Fi。
// 切換期間 MQTT 會斷線，結果存 pendingWifiResult，MQTT 重連後補發
// WIFI_SWITCH_OK:<ssid> / WIFI_SWITCH_FAIL 給儀表板。
void handleSetWifi(const String& arg) {
  int sep = arg.indexOf('|');
  if (sep <= 0) { pendingWifiResult = "WIFI_SWITCH_FAIL"; return; }
  String newSsid = arg.substring(0, sep);
  String newPass = arg.substring(sep + 1);
  String oldSsid = currentSsid;
  String oldPass = currentPass;
  Serial.printf("[Wi-Fi] 遠端切換到 %s ...\n", newSsid.c_str());
  if (client.connected()) client.disconnect();
  if (tryConnectWifi(newSsid, newPass, 15000UL)) {
    saveWifiCred(newSsid, newPass);
    pendingWifiResult = "WIFI_SWITCH_OK:" + newSsid;
    Serial.println("[Wi-Fi] 切換成功，已儲存");
  } else {
    Serial.println("[Wi-Fi] 切換失敗，退回原 Wi-Fi");
    if (oldSsid.length() > 0) tryConnectWifi(oldSsid, oldPass, 10000UL);
    pendingWifiResult = "WIFI_SWITCH_FAIL";
  }
  tNetRetry = 0;  // 讓背景重連立刻重連 MQTT 並補發結果
}

// MQTT 指令入口：是 Wi-Fi 指令就處理並回 true，否則回 false 交給原邏輯。
bool handleWifiCmd(const String& msg) {
  if (msg == "CMD_SCAN_WIFI") { handleScanWifi(); return true; }
  if (msg.startsWith("CMD_SET_WIFI:")) { handleSetWifi(msg.substring(13)); return true; }
  return false;
}

// MQTT 重連成功後呼叫：補發 Wi-Fi 切換結果。
void publishPendingWifiResult() {
  if (pendingWifiResult.length() > 0 && client.connected()) {
    client.publish((String(mqtt_topic)).c_str(), pendingWifiResult.c_str());
    pendingWifiResult = "";
  }
}

// BOOT 鍵（GPIO0）長按 3 秒：清除 Preferences + WiFiManager 設定並重啟進配網
void checkBootReset() {
  uint32_t now = millis();
  if (digitalRead(BOOT_PIN) == LOW) {
    if (tBootPress == 0) tBootPress = now;
    else if (now - tBootPress >= 3000UL) {
      Serial.println("[重置] BOOT 長按 3 秒，清除配網紀錄並重啟");
      prefs.begin("t12wifi", false);
      prefs.clear();
      prefs.end();
      wifiManager.resetSettings();
      delay(300);
      ESP.restart();
    }
  } else {
    tBootPress = 0;
  }
}
// ================= 三層配網結束 =================

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  msg.trim();
  handleWifiCmd(msg);  // CMD_SCAN_WIFI / CMD_SET_WIFI:ssid|pass
}

// 非阻塞背景重連：Wi-Fi/MQTT 斷線每 5 秒重試，不卡 PIR 感測主迴圈。
void serviceNetwork() {
  if (WiFi.status() != WL_CONNECTED) {
    if (currentSsid.length() > 0 && millis() - tNetRetry >= 5000UL) {
      tNetRetry = millis();
      WiFi.disconnect();
      WiFi.begin(currentSsid.c_str(), currentPass.c_str());
    }
    return;
  }
  if (!client.connected()) {
    if (millis() - tNetRetry >= 5000UL) {
      tNetRetry = millis();
      String clientId = "ESP32-T12-" + String(random(0xffff), HEX);
      if (client.connect(clientId.c_str())) {
        client.subscribe(mqtt_cmd_topic);
        publishPendingWifiResult();
      }
    }
    return;
  }
  client.loop();
}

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

void setup() {
  Serial.begin(115200);
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  analogReadResolution(12);

  setup_wifi();  // 三層配網：記憶 → 預設清單 → 熱點 T12-Setup（繁中介面）
  client.setServer(mqtt_server, 1883);
  client.setCallback(onMqttMessage);
  client.setBufferSize(1024);  // WIFI_LIST 清單較長，預設 256 不夠
  bootTime = millis();
  lastMotionTime = bootTime;
}

void loop() {
  serviceNetwork();
  checkBootReset();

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