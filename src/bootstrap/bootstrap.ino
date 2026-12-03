// Tự động tạo bởi OTA Firmware Manager cho ESP32-S3 (8MB Flash) - Vai trò: ESP32
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <WebServer.h>
#include <Preferences.h>

#define OTA_ROLE     "esp32"
#define FB_OTA_URL   "https://rfid-project-c315c-default-rtdb.asia-southeast1.firebasedatabase.app/OTA/esp32.json"
#define DEFAULT_SSID "P1009"
#define DEFAULT_PASS "0matkhaU"

Preferences prefs;
WebServer server(80);
bool apMode = false;
unsigned long lastCheck = 0;

String extractJsonStr(const String &json, const String &key) {
  String pat = "\"" + key + "\":\"";
  int s = json.indexOf(pat);
  if (s < 0) return "";
  s += pat.length();
  int e = json.indexOf("\"", s);
  return (e > s) ? json.substring(s, e) : "";
}

void startPortal() {
  if (apMode) return;
  apMode = true;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("ESP-OTA-Setup");
  server.on("/", []() {
    server.send(200, "text/html",
      "<html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<body style='font-family:sans-serif;background:#0b1120;color:#fff;padding:20px;max-width:380px;margin:auto;'>"
      "<h3>Cấu hình Wi-Fi nạp OTA (" OTA_ROLE ")</h3>"
      "<form method='POST' action='/save'>Wi-Fi:<br><input name='s' style='width:100%;padding:8px'><br><br>"
      "Mật khẩu:<br><input name='p' type='password' style='width:100%;padding:8px'><br><br>"
      "<button style='width:100%;padding:10px;background:#06b6d4;border:0;color:#fff;font-weight:bold'>Lưu & Nạp OTA</button>"
      "</form></body></html>");
  });
  server.on("/save", HTTP_POST, []() {
    prefs.putString("ssid", server.arg("s"));
    prefs.putString("pass", server.arg("p"));
    server.send(200, "text/plain", "Da luu! Dang khoi dong lai de nap OTA...");
    delay(800);
    ESP.restart();
  });
  server.begin();
  Serial.println("[OTA-BOOT] Phat Wi-Fi 'ESP-OTA-Setup' (192.168.4.1) de nhap Wi-Fi.");
}

bool doFlashUrl(const String &url) {
  Serial.println("[OTA-BOOT] Dang tai firmware: " + url);
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(20000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) { http.end(); return false; }

  int total = http.getSize();
  if (!Update.begin(total > 0 ? total : UPDATE_SIZE_UNKNOWN)) { http.end(); return false; }

  WiFiClient *stream = http.getStreamPtr();
  uint8_t buf[1024];
  int rem = total;
  size_t written = 0;
  unsigned long lastMs = millis();

  while ((http.connected() || stream->available() > 0) && (rem > 0 || rem == -1)) {
    size_t av = stream->available();
    if (av) {
      int c = stream->readBytes(buf, av > sizeof(buf) ? sizeof(buf) : av);
      if (c > 0) {
        if (Update.write(buf, c) != (size_t)c) break;
        written += c;
        if (rem > 0) rem -= c;
        lastMs = millis();
      }
    } else if (millis() - lastMs > 15000) break;
    delay(1);
  }
  http.end();

  bool ok = ((total <= 0) ? (written > 0) : (rem == 0 && written == (size_t)total)) && Update.end(true);
  if (!ok) { Update.abort(); return false; }

  // Tắt cờ notify sau khi nạp xong
  HTTPClient fb;
  if (fb.begin(client, "https://rfid-project-c315c-default-rtdb.asia-southeast1.firebasedatabase.app/OTA/" OTA_ROLE "/notify.json")) {
    fb.PUT("false");
    fb.end();
  }
  Serial.println("[OTA-BOOT] Nap thanh cong! Dang khoi dong lai...");
  delay(800);
  ESP.restart();
  return true;
}

void checkAndInstallOta() {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(client, FB_OTA_URL)) return;
  if (http.GET() == HTTP_CODE_OK) {
    String body = http.getString();
    String url = extractJsonStr(body, "url");
    http.end();
    if (url.startsWith("http")) {
      doFlashUrl(url);
    }
    return;
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  prefs.begin("ota_boot", false);
  String s = prefs.getString("ssid", DEFAULT_SSID);
  String p = prefs.getString("pass", DEFAULT_PASS);
  if (s == "") { startPortal(); return; }

  WiFi.mode(WIFI_STA);
  WiFi.begin(s.c_str(), p.c_str());
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(250);
  if (WiFi.status() != WL_CONNECTED) startPortal();
  else checkAndInstallOta();
}

void loop() {
  if (apMode) { server.handleClient(); return; }
  if (WiFi.status() == WL_CONNECTED && millis() - lastCheck > 15000) {
    lastCheck = millis();
    checkAndInstallOta();
  }
}
