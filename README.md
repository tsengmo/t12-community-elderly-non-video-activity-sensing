# T12 社區獨居長輩非影像活動感測

社區獨居長輩居家活動感測系統：以非影像方式守護獨居長輩的安全，不使用鏡頭、不錄音，只用 PIR 動作感測偵測居家活動，長時間無活動時觸發關懷警示。

## 系統架構

- **感測端**：ESP32 + HC-SR501 PIR 動作感測器 + 蜂鳴器
- **傳輸**：MQTT（EMQX 公開 Broker）
- **儀表板**：`index.html`，用瀏覽器開啟即可使用

## 檔案說明

- `index.html` — 即時監測儀表板（未偵測移動時間、狀態、最後更新時間、18650 電池電量與電壓）
- `firmware/main.cpp` — ESP32 韌體（Arduino 架構）：PIR 感測、MQTT 上傳、蜂鳴器警示、18650 電池電量偵測

## 韌體

- 位置：`firmware/main.cpp`，需安裝 PubSubClient 與 WiFiManager（作者 tzapu，三層配網用）函式庫
- 接線：PIR 訊號接 GPIO 27，蜂鳴器接 GPIO 26；18650 電池經 100k:100k 分壓接 GPIO 34（ADC1）
- 電池偵測：每 2 秒取 16 次 ADC 平均換算電壓與電量（3.30–4.20V 對應 0–100%）；`CALIB_FACTOR` 預設 2.00，可用三用電表微調
- Wi-Fi 僅支援 2.4GHz，走三層配網（記憶上次網路 → 預設清單 → 熱點 `T12-Setup` 繁中配網頁），免改程式換 Wi-Fi，見下節
- 上傳間隔每 2 秒；暖機 30 秒，30 秒無移動即警示（測試用數值）

## MQTT

- Topic：`t12/elderly_care/room01`（需與 ESP32 的 `mqtt_topic` 一致）
- Broker：`wss://broker.emqx.io:8084/mqtt`
- 訊息格式：`{"idle": 秒數, "status": "WARMUP" | "NORMAL" | "ALERT", "battery": 電量百分比, "voltage": 電壓}`
- 韌體每 2 秒上傳 `battery`（%）與 `voltage`（V）；儀表板電量 ≤ 20% 時以紅字提醒

## Wi-Fi 三層配網（免改程式換 Wi-Fi）

韌體（`firmware/main.cpp`）已套三層配網，換 Wi-Fi 不用改程式重燒：

1. **記憶上次網路**：Preferences 記住上次成功連上的 Wi-Fi，開機先試連 10 秒。
2. **預設清單**：`DEFAULT_WIFI_LIST` 逐組試連（公開版只有 placeholder `YOUR_WIFI_SSID`／`YOUR_WIFI_PASSWORD`，會自動跳過；自己燒錄版可填常用熱點，但真密碼切勿推上公開 repo）。
3. **配網熱點**：都連不上時裝置開熱點 `T12-Setup`（密碼 `12345678`），手機連上後開 `192.168.4.1` 選網路輸密碼，成功後存入 Preferences。配網頁為繁體中文介面（WiFiManager 內建語言無中文，故以 `setTitle`＋`setCustomHeadElement` 注入 JS 翻譯按鈕／標籤／placeholder，只注入 script 不注入 style 以免覆蓋原 CSS；裝置資訊頁少數技術名詞保留英文）。

- **遠端切換**：裝置已連網時，儀表板「Wi-Fi 設定」區塊經 MQTT 指令 topic `t12/elderly_care/room01/cmd` 送 `CMD_SCAN_WIFI`（裝置以 `WIFI_LIST:` 清單回狀態 topic `t12/elderly_care/room01`）與 `CMD_SET_WIFI:<ssid>|<password>`（試連 15 秒，成功寫入 Preferences 並回 `WIFI_SWITCH_OK:<ssid>`，失敗自動退回原 Wi-Fi 並回 `WIFI_SWITCH_FAIL`）。既有狀態 topic 與 payload 格式不變。
- **重置配網**：長按 BOOT 鍵（GPIO0）3 秒清除配網紀錄並重啟，重新進入配網。
- **需安裝函式庫**：Arduino Library Manager 安裝 **WiFiManager**（作者 tzapu）與 **PubSubClient**；`WiFi.h`、`Preferences.h` 為 ESP32 核心內建。
- **注意**：配網熱點開啟期間（最長 180 秒）主迴圈暫停；遠端切換的密碼經公開 MQTT broker 傳輸，展示／家用可接受，客戶正式部署建議改私有 broker。儀表板 `index.html` 含「Wi-Fi 設定」區塊。

## 狀態說明

- `WARMUP`：感測器暖機中
- `NORMAL`：活動正常
- `ALERT`：超過 30 秒無活動，觸發關懷警示

## 使用方式

直接用瀏覽器開啟 `index.html`，或部署到 GitHub Pages 即可使用。

## 隱私

本系統無鏡頭、無錄音，僅記錄活動狀態，不涉及影像或聲音資料。

## 展示與下載

- 線上展示（GitHub Pages）：https://tsengmo.github.io/t12-community-elderly-non-video-activity-sensing/
- 下載最新版（APK／EXE）：https://github.com/tsengmo/t12-community-elderly-non-video-activity-sensing/releases/latest
