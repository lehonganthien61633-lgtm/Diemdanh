#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <addons/TokenHelper.h> 
#include <SPI.h>
#include <MFRC522.h>
#include <time.h> 
#include <Preferences.h>
#include <WebServer.h>
#include <DNSServer.h>
#include "FS.h"
#include "SD_MMC.h"
#include <ThreeWire.h>
#include <RtcDS1302.h>
#include <sys/time.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <FFat.h>
#include <Update.h>
const char* LOCAL_OTA_FILE = "/fw_pending.bin";
bool ffatReady = false;
#define RFID_FW_VERSION "27.0.2"
struct OtaSlot {
  bool pending = false;
  String version = "";
  String url = "";
  unsigned long size = 0;
};
OtaSlot otaEsp32, otaEs3;
#define DS1302_CLK 5
#define DS1302_DAT 6
#define DS1302_RST 7
ThreeWire myWire(DS1302_DAT, DS1302_CLK, DS1302_RST);
RtcDS1302<ThreeWire> Rtc(myWire);
void loadTimeFromDS1302() {
  Rtc.Begin();
  if (Rtc.GetIsWriteProtected()) Rtc.SetIsWriteProtected(false);
  if (!Rtc.GetIsRunning()) Rtc.SetIsRunning(true);
  setenv("TZ", "ICT-7", 1);
  tzset();
  RtcDateTime nowRtc = Rtc.GetDateTime();
  if (nowRtc.IsValid() && nowRtc.Year() >= 2024) {
    struct tm tm;
    tm.tm_year = nowRtc.Year() - 1900;
    tm.tm_mon  = nowRtc.Month() - 1;
    tm.tm_mday = nowRtc.Day();
    tm.tm_hour = nowRtc.Hour();
    tm.tm_min  = nowRtc.Minute();
    tm.tm_sec  = nowRtc.Second();
    tm.tm_isdst = 0;
    time_t t = mktime(&tm);
    struct timeval tv = { .tv_sec = t, .tv_usec = 0 };
    settimeofday(&tv, NULL);
    Serial.printf("\n[✅] Da nap gio tu DS1302: %02d/%02d/%04d %02d:%02d:%02d\n",
                  nowRtc.Day(), nowRtc.Month(), nowRtc.Year(),
                  nowRtc.Hour(), nowRtc.Minute(), nowRtc.Second());
  } else {
    Serial.println("\n[!] DS1302 chua co gio hop le. Cho dong bo NTP...");
  }
}
void saveTimeToDS1302() {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 100)) {
    RtcDateTime ntpTime(
      timeinfo.tm_year + 1900,
      timeinfo.tm_mon + 1,
      timeinfo.tm_mday,
      timeinfo.tm_hour,
      timeinfo.tm_min,
      timeinfo.tm_sec
    );
    Rtc.SetDateTime(ntpTime);
    Serial.println("[✅] Da cap nhat gio chuan NTP vao DS1302.");
  }
}
#define SDMMC_CLK 39 
#define SDMMC_CMD 38 
#define SDMMC_D0  40 
const char* MEMBER_FILE = "/members.json";
const char* OFFLINE_LOG = "/offline_scans.txt";
const char* RECENT_SCANS_FILE = "/recent_scans.txt";
const char* OFFLINE_REG_FILE = "/offline_regs.txt";
const char* CONFIG_BACKUP_FILE = "/device_config.json";
bool offlinePortalActive = false;
bool isOfflineMode = false;
bool bootButtonWasPressed = false;
bool wasOffline = false;
SemaphoreHandle_t lcdMutex = NULL;
unsigned long lcdMessageClearTime = 0;
volatile bool showingTempMessage = false;
String removeVietnameseAccents(String text) {
  String str = text;
  str.replace("á", "a"); str.replace("à", "a"); str.replace("ả", "a"); str.replace("ã", "a"); str.replace("ạ", "a");
  str.replace("ă", "a"); str.replace("ắ", "a"); str.replace("ằ", "a"); str.replace("ẳ", "a"); str.replace("ẵ", "a"); str.replace("ặ", "a");
  str.replace("â", "a"); str.replace("ấ", "a"); str.replace("ầ", "a"); str.replace("ẩ", "a"); str.replace("ẫ", "a"); str.replace("ậ", "a");
  str.replace("đ", "d");
  str.replace("é", "e"); str.replace("è", "e"); str.replace("ẻ", "e"); str.replace("ẽ", "e"); str.replace("ẹ", "e");
  str.replace("ê", "e"); str.replace("ế", "e"); str.replace("ề", "e"); str.replace("ể", "e"); str.replace("ễ", "e"); str.replace("ệ", "e");
  str.replace("í", "i"); str.replace("ì", "i"); str.replace("ỉ", "i"); str.replace("ĩ", "i"); str.replace("ị", "i");
  str.replace("ó", "o"); str.replace("ò", "o"); str.replace("ỏ", "o"); str.replace("õ", "o"); str.replace("ọ", "o");
  str.replace("ô", "o"); str.replace("ố", "o"); str.replace("ồ", "o"); str.replace("ổ", "o"); str.replace("ỗ", "o"); str.replace("ộ", "o");
  str.replace("ơ", "o"); str.replace("ớ", "o"); str.replace("ờ", "o"); str.replace("ở", "o"); str.replace("ỡ", "o"); str.replace("ợ", "o");
  str.replace("ú", "u"); str.replace("ù", "u"); str.replace("ủ", "u"); str.replace("ũ", "u"); str.replace("ụ", "u");
  str.replace("ư", "u"); str.replace("ứ", "u"); str.replace("ừ", "u"); str.replace("ử", "u"); str.replace("ữ", "u"); str.replace("ự", "u");
  str.replace("ý", "y"); str.replace("ỳ", "y"); str.replace("ỷ", "y"); str.replace("ỹ", "y"); str.replace("ỵ", "y");
  str.replace("Á", "A"); str.replace("À", "A"); str.replace("Ả", "A"); str.replace("Ã", "A"); str.replace("Ạ", "A");
  str.replace("Ă", "A"); str.replace("Ắ", "A"); str.replace("Ằ", "A"); str.replace("Ẳ", "A"); str.replace("Ẵ", "A"); str.replace("Ặ", "A");
  str.replace("Â", "A"); str.replace("Ấ", "A"); str.replace("Ầ", "A"); str.replace("Ẩ", "A"); str.replace("Ẫ", "A"); str.replace("Ậ", "A");
  str.replace("Đ", "D");
  str.replace("É", "E"); str.replace("È", "E"); str.replace("Ẻ", "E"); str.replace("Ẽ", "E"); str.replace("Ẹ", "E");
  str.replace("Ê", "E"); str.replace("Ế", "E"); str.replace("Ề", "E"); str.replace("Ể", "E"); str.replace("Ễ", "E"); str.replace("Ệ", "E");
  str.replace("Í", "I"); str.replace("Ì", "I"); str.replace("Ỉ", "I"); str.replace("Ĩ", "I"); str.replace("Ị", "I");
  str.replace("Ó", "O"); str.replace("Ò", "O"); str.replace("Ỏ", "O"); str.replace("Õ", "O"); str.replace("Ọ", "O");
  str.replace("Ô", "O"); str.replace("Ố", "O"); str.replace("Ồ", "O"); str.replace("Ổ", "O"); str.replace("Ỗ", "O"); str.replace("Ộ", "O");
  str.replace("Ơ", "O"); str.replace("Ớ", "O"); str.replace("Ờ", "O"); str.replace("Ở", "O"); str.replace("Ỡ", "O"); str.replace("Ợ", "O");
  str.replace("Ú", "U"); str.replace("Ù", "U"); str.replace("Ủ", "U"); str.replace("Ũ", "U"); str.replace("Ụ", "U");
  str.replace("Ư", "U"); str.replace("Ứ", "U"); str.replace("Ừ", "U"); str.replace("Ử", "U"); str.replace("Ữ", "U"); str.replace("Ự", "U");
  str.replace("Ý", "Y"); str.replace("Ỳ", "Y"); str.replace("Ỷ", "Y"); str.replace("Ỹ", "Y"); str.replace("Ỵ", "Y");
  return str;
}
void lcdShowMessage(String line1, String line2, int durationMs = 2000) {
  lcdMessageClearTime = millis() + durationMs;
  showingTempMessage = true;
  String payload = "MSG|" + line1 + "|" + line2 + "|" + String(durationMs) + "\n";
  if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    Serial1.print(payload);
    xSemaphoreGive(lcdMutex);
  } else {
    Serial1.print(payload);
  }
}
const byte DNS_PORT = 53; 
DNSServer dnsServer;
#include "secrets.h"
#define DATABASE_URL "rfid-project-c315c-default-rtdb.asia-southeast1.firebasedatabase.app"
#define RST_PIN 9
#define SS_PIN 13
#define RGB_PIN 48   
#define BOOT_PIN 0 
#define AUDIO_PIN 4     
FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;
bool signupOK = false;
MFRC522 mfrc522(SS_PIN, RST_PIN);
Preferences prefs;
WebServer server(80);
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 7 * 3600; 
const int   daylightOffset_sec = 0;
unsigned long lastCheckTime = 0;
int currentMode = 0; 
bool rfidEnabled = true;
bool ledEnabled = true;
bool isAdminConfigured = false;
String deviceID = "";
String deviceName = "";
String savedSSID = "";
String savedPASS = "";
String lastScannedUID = "";
unsigned long lastScanTime = 0;
bool inSetupMode = false;
unsigned long bootPressStart = 0;
String targetSSID = "";
String targetPASS = "";
int wifiSetupState = 0; 
unsigned long wifiConnectStart = 0;
void sendWifiToES3() {
  if (savedSSID == "") return;
  String payload = "WIFISTA|" + savedSSID + "|" + savedPASS + "\n";
  if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    Serial1.print(payload);
    xSemaphoreGive(lcdMutex);
  } else {
    Serial1.print(payload);
  }
}

void speakTextOnES3(String text) {
  text.replace("|", " ");
  text.replace(",", " ");
  text.replace("\n", " ");
  text.trim();
  if (text.length() == 0) return;
  String payload = "SAY|" + text + "\n";
  if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    Serial1.print(payload);
    xSemaphoreGive(lcdMutex);
  } else {
    Serial1.print(payload);
  }
}

void speakScanOnES3(String currentStatus, String eval, String fullName) {
  String spokenStatus = "";
  if (eval.startsWith("Vào sớm"))       spokenStatus = "Vào sớm";
  else if (eval.startsWith("Đi trễ"))   spokenStatus = "Đi trễ";
  else if (eval.startsWith("Về sớm"))   spokenStatus = "Về sớm";
  else if (eval.startsWith("Trở lại"))  spokenStatus = "Trở lại ca";
  else if (eval.startsWith("Tăng ca"))  spokenStatus = "Ra ca tăng ca";
  else if (eval.startsWith("Hết ca"))   spokenStatus = "Hết ca chờ xem xét";
  else spokenStatus = (currentStatus == "Vào") ? "Vào ca đúng giờ" : "Ra ca đúng giờ";

  speakTextOnES3(spokenStatus + " " + fullName);
}
void safeNeoPixelWrite(uint8_t r, uint8_t g, uint8_t b) {
  static uint8_t lastR = 255, lastG = 255, lastB = 255;
  if (!ledEnabled) { r = 0; g = 0; b = 0; }
  if (r == lastR && g == lastG && b == lastB) return; 
  lastR = r; lastG = g; lastB = b;
  neopixelWrite(RGB_PIN, r, g, b);
}
void saveConfigToSD() {
  String curSsid = prefs.getString("ssid", "");
  String curPass = prefs.getString("pass", "");
  String curId   = prefs.getString("id", "");
  String curName = prefs.getString("name", "");
  bool curAdmin  = prefs.getBool("admin_ok", false);
  if (!curAdmin || curSsid == "") return;

  FirebaseJson cfg;
  cfg.set("id", curId);
  cfg.set("name", curName);
  cfg.set("ssid", curSsid);
  cfg.set("pass", curPass);
  cfg.set("admin_ok", curAdmin);

  String newJson = String(cfg.raw());
  File rf = SD_MMC.open(CONFIG_BACKUP_FILE, FILE_READ);
  if (rf) {
    String oldJson = rf.readString();
    rf.close();
    if (oldJson == newJson) return;
  }
  File wf = SD_MMC.open(CONFIG_BACKUP_FILE, FILE_WRITE);
  if (wf) { wf.print(newJson); wf.close(); }
}

void restoreConfigFromSDIfNeeded() {
  if (prefs.getBool("admin_ok", false) && prefs.getString("ssid", "") != "") return;
  File f = SD_MMC.open(CONFIG_BACKUP_FILE, FILE_READ);
  if (!f) return;
  String raw = f.readString();
  f.close();
  if (raw.length() == 0) return;

  FirebaseJson cfg;
  cfg.setJsonData(raw);
  FirebaseJsonData d;
  bool okAdmin = (cfg.get(d, "admin_ok") && d.success && d.boolValue);
  String sSsid = (cfg.get(d, "ssid") && d.success) ? d.stringValue : "";
  if (!okAdmin || sSsid == "") return;

  if (cfg.get(d, "id") && d.success && d.stringValue != "") prefs.putString("id", d.stringValue);
  if (cfg.get(d, "name") && d.success && d.stringValue != "") prefs.putString("name", d.stringValue);
  prefs.putString("ssid", sSsid);
  prefs.putString("pass", (cfg.get(d, "pass") && d.success) ? d.stringValue : "");
  prefs.putBool("admin_ok", true);
}
void downloadMembersToSD() {
  if (WiFi.status() != WL_CONNECTED || !signupOK) return;
  Serial.println("\n[!] Tai danh sach thanh vien tu Firebase ve the SD...");
  if (Firebase.RTDB.getJSON(&fbdo, "/Members")) {
      FirebaseJson jsonNode;
      jsonNode.setJsonData(fbdo.to<String>());
      size_t len = jsonNode.iteratorBegin();
      FirebaseJson filteredJson;
      for (size_t i = 0; i < len; i++) {
          int type; String key, val;
          jsonNode.iteratorGet(i, type, key, val);
          if (type != FirebaseJson::JSON_OBJECT) continue;
          FirebaseJson itemJson; itemJson.setJsonData(val);
          FirebaseJsonData resultData;
          if (!itemJson.get(resultData, "name") || !resultData.success || resultData.stringValue == "") continue;
          String name = resultData.stringValue;
          itemJson.get(resultData, "email");
          String email = resultData.success ? resultData.stringValue : "";
          itemJson.get(resultData, "id");
          String mssv = resultData.success ? resultData.stringValue : "";
          itemJson.get(resultData, "p_start");
          String p_start = (resultData.success && resultData.stringValue != "") ? resultData.stringValue : "07:00";
          itemJson.get(resultData, "p_end");
          String p_end = (resultData.success && resultData.stringValue != "") ? resultData.stringValue : "17:00";
          FirebaseJson memberInfo;
          memberInfo.set("name", name);
          memberInfo.set("email", email);
          memberInfo.set("id", mssv);
          memberInfo.set("p_start", p_start);
          memberInfo.set("p_end", p_end);
          itemJson.get(resultData, "perms/entrySupport");
          bool isSup = (resultData.success && resultData.boolValue);
          memberInfo.set("entrySupport", isSup);
          if (itemJson.get(resultData, "tempShifts") && resultData.success) {
              FirebaseJson tsObj;
              tsObj.setJsonData(resultData.stringValue);
              memberInfo.set("tempShifts", tsObj);
          }
          filteredJson.set(key, memberInfo);
      }
      jsonNode.iteratorEnd();
      File file = SD_MMC.open(MEMBER_FILE, FILE_WRITE);
      if (file) {
          file.print(filteredJson.raw());
          file.close();
          Serial.println("[!] Da cap nhat members.json (UID, Ten, Email, MSSV, Ca lam viec)");
      }
  }
}
void syncOfflineData() {
  if (WiFi.status() != WL_CONNECTED || !signupOK) return;
  File file = SD_MMC.open(OFFLINE_LOG, FILE_READ);
  if (file) {
    Serial.println("\n[!] Bat dau dong bo lich su quet Offline len Firebase...");
    while (file.available()) {
      String line = file.readStringUntil('\n');
      line.trim();
      if (line.length() > 0) {
        int p1 = line.indexOf('|');
        int p2 = line.indexOf('|', p1 + 1);
        int p3 = line.indexOf('|', p2 + 1);
        if (p1 != -1 && p2 != -1 && p3 != -1) {
          String uid = line.substring(0, p1);
          String st = line.substring(p1 + 1, p2);
          String ev = line.substring(p2 + 1, p3);
          String ts = line.substring(p3 + 1);
          FirebaseJson jsonLog; 
          jsonLog.set("time", ts); 
          jsonLog.set("status", st + " (" + ev + " - Offline)"); 
          time_t tempNow; time(&tempNow);
          Firebase.RTDB.setString(&fbdo, "/Members/" + uid + "/lastStatus", st);
          Firebase.RTDB.setJSON(&fbdo, "/Members/" + uid + "/Attendance/" + String(tempNow) + "OFFLINE", &jsonLog);
          delay(50); 
        }
      }
    }
    file.close();
    SD_MMC.remove(OFFLINE_LOG);
  }
  File regFile = SD_MMC.open(OFFLINE_REG_FILE, FILE_READ);
  if (regFile) {
    Serial.println("\n[!] Dong bo don dang ky Offline len Firebase...");
    while (regFile.available()) {
      String line = regFile.readStringUntil('\n');
      line.trim();
      if (line.length() == 0) continue;
      int p1 = line.indexOf('|');
      int p2 = line.indexOf('|', p1 + 1);
      int p3 = line.indexOf('|', p2 + 1);
      int p4 = line.indexOf('|', p3 + 1);
      if (p1 != -1 && p2 != -1 && p3 != -1 && p4 != -1) {
        String uid = line.substring(0, p1);
        String type = line.substring(p1 + 1, p2);
        String willRet = line.substring(p2 + 1, p3);
        String ts = line.substring(p3 + 1, p4);
        String reason = line.substring(p4 + 1);
        time_t tempNow; time(&tempNow);
        FirebaseJson regJson;
        regJson.set("timestamp", (long)tempNow);
        regJson.set("reason", "[" + (type == "in" ? String("Vào sớm Offline") : String("Ra sớm Offline")) + " - " + ts + "] " + reason);
        regJson.set("approved", true);
        Firebase.RTDB.setJSON(&fbdo, "/Members/" + uid + "/earlyEntryHistory/" + String(tempNow), &regJson);
        delay(50);
      }
    }
    regFile.close();
    SD_MMC.remove(OFFLINE_REG_FILE);
  }
}
String getLastStatusOffline(String uid) {
  File file = SD_MMC.open(RECENT_SCANS_FILE, FILE_READ);
  if (!file) return "Ra";
  String lastSt = "Ra";
  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.startsWith(uid + "|")) {
      int p1 = line.indexOf('|');
      int p2 = line.indexOf('|', p1 + 1);
      if (p1 != -1 && p2 != -1) {
        lastSt = line.substring(p1 + 1, p2);
      }
    }
  }
  file.close();
  return lastSt;
}
bool hasCompletedShiftTodayOffline(String uid, String today) {
  File file = SD_MMC.open(RECENT_SCANS_FILE, FILE_READ);
  if (!file) return false;
  bool hasIn = false, hasOut = false;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    line.trim();
    if (line.startsWith(uid + "|") && line.indexOf(today) != -1) {
      if (line.indexOf("|Vào|") != -1) hasIn = true;
      if (line.indexOf("|Ra|") != -1) hasOut = true;
    }
  }
  file.close();
  return (hasIn && hasOut);
}
void updateRecentScans(String uid, String status, String timestamp) {
  String otherLines = "";
  String uidLines[5];
  int uidCount = 0;
  File readFile = SD_MMC.open(RECENT_SCANS_FILE, FILE_READ);
  if (readFile) {
    while (readFile.available()) {
      String line = readFile.readStringUntil('\n');
      line.trim();
      if (line.length() == 0) continue;
      if (line.startsWith(uid + "|")) {
        if (uidCount < 5) {
          uidLines[uidCount++] = line;
        } else {
          for (int i = 0; i < 4; i++) uidLines[i] = uidLines[i + 1];
          uidLines[4] = line;
        }
      } else {
        otherLines += line + "\n";
      }
    }
    readFile.close();
  }
  String newEntry = uid + "|" + status + "|" + timestamp;
  if (uidCount < 5) {
    uidLines[uidCount++] = newEntry;
  } else {
    for (int i = 0; i < 4; i++) uidLines[i] = uidLines[i + 1];
    uidLines[4] = newEntry;
  }
  File writeFile = SD_MMC.open(RECENT_SCANS_FILE, FILE_WRITE);
  if (writeFile) {
    writeFile.print(otherLines);
    for (int i = 0; i < uidCount; i++) {
      writeFile.println(uidLines[i]);
    }
    writeFile.close();
  }
} 
void saveScanOffline(String uid, String status, String eval, String timestamp) {
  File file = SD_MMC.open(OFFLINE_LOG, FILE_APPEND);
  if (file) {
    file.println(uid + "|" + status + "|" + eval + "|" + timestamp);
    file.close();
  }
}
bool getMemberShiftOffline(String uid, String today, String &outName, String &outStart, String &outEnd) {
  File file = SD_MMC.open(MEMBER_FILE, FILE_READ);
  if (!file) return false;
  String data = file.readString();
  file.close();
  FirebaseJson root;
  root.setJsonData(data);
  FirebaseJsonData res;
  if (!root.get(res, uid) || !res.success) return false;
  FirebaseJson member;
  member.setJsonData(res.stringValue);
  outName = (member.get(res, "name") && res.success) ? res.stringValue : "Unknown";
  outStart = (member.get(res, "p_start") && res.success && res.stringValue != "") ? res.stringValue : "07:00";
  outEnd = (member.get(res, "p_end") && res.success && res.stringValue != "") ? res.stringValue : "17:00";
  if (member.get(res, "tempShifts") && res.success) {
    FirebaseJson tsJson;
    tsJson.setJsonData(res.stringValue);
    size_t len = tsJson.iteratorBegin();
    for (size_t i = 0; i < len; i++) {
      int type; String key, val;
      tsJson.iteratorGet(i, type, key, val);
      FirebaseJson item; item.setJsonData(val);
      FirebaseJsonData dFrom, dTo, dStart, dEnd;
      item.get(dFrom, "s_from");
      item.get(dTo, "s_to");
      if (dFrom.success && dTo.success && today >= dFrom.stringValue && today <= dTo.stringValue) {
        if (item.get(dStart, "s_start") && dStart.success) outStart = dStart.stringValue;
        if (item.get(dEnd, "s_end") && dEnd.success) outEnd = dEnd.stringValue;
        break;
      }
    }
    tsJson.iteratorEnd();
  }
  return true;
} 
const char CAPTIVE_PORTAL_HTML[] PROGMEM = R"=====(
<!DOCTYPE html>
<html lang="vi">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
  <title>ESP32-S3 Setup</title>
  <style>
    :root { --bg:#0b1120; --card:#131c31; --border:#1e293b; --accent:#06b6d4; --accent2:#3b82f6; --text:#f1f5f9; --muted:#94a3b8; --ok:#10b981; --err:#ef4444; }
    * { box-sizing:border-box; }
    body { font-family:'Segoe UI',system-ui,-apple-system,sans-serif; margin:0; background:radial-gradient(circle at top,#162447 0%,var(--bg) 65%); color:var(--text); min-height:100vh; padding:16px; }
    .wrap { max-width:440px; margin:12px auto; }
    .brand { text-align:center; margin-bottom:18px; }
    .brand .chip { display:inline-block; padding:4px 12px; border-radius:99px; font-size:11px; letter-spacing:1.2px; text-transform:uppercase; background:rgba(6,182,212,.14); color:var(--accent); border:1px solid rgba(6,182,212,.35); margin-bottom:8px; }
    .brand h1 { margin:0; font-size:22px; font-weight:700; letter-spacing:.3px; }
    .card { background:rgba(19,28,49,.92); border:1px solid var(--border); border-radius:16px; padding:20px; box-shadow:0 12px 32px rgba(0,0,0,.45); }
    .screen { display:none; animation:fadeIn .25s ease; }
    .screen.active { display:block; }
    @keyframes fadeIn { from { opacity:0; transform:translateY(6px); } to { opacity:1; transform:translateY(0); } }
    .wifi-list { max-height:360px; overflow-y:auto; margin-top:10px; border-radius:10px; border:1px solid var(--border); background:#0f172a; }
    .wifi-item { display:flex; align-items:center; padding:13px 15px; border-bottom:1px solid var(--border); cursor:pointer; transition:.18s; }
    .wifi-item:last-child { border-bottom:none; }
    .wifi-item:hover, .wifi-item:active { background:rgba(6,182,212,.12); }
    .wifi-icon { width:36px; height:36px; border-radius:10px; background:rgba(59,130,246,.15); display:flex; align-items:center; justify-content:center; margin-right:12px; font-size:18px; }
    .wifi-name { font-size:15px; font-weight:600; color:var(--text); }
    .wifi-status { font-size:12px; color:var(--muted); margin-top:2px; }
    label { display:block; font-size:12px; font-weight:600; color:var(--muted); text-transform:uppercase; letter-spacing:.6px; margin-top:14px; }
    .input-wrap { position:relative; }
    input { width:100%; padding:13px 14px; margin-top:6px; border:1px solid #334155; border-radius:10px; font-size:15px; background:#0f172a; color:var(--text); outline:none; transition:.2s; }
    input:focus { border-color:var(--accent); box-shadow:0 0 0 3px rgba(6,182,212,.18); }
    .eye { position:absolute; right:14px; top:19px; cursor:pointer; font-size:18px; user-select:none; }
    button { width:100%; padding:13px; margin-top:16px; border:none; border-radius:10px; font-size:15px; font-weight:700; cursor:pointer; transition:.2s; }
    .btn-primary { background:linear-gradient(135deg,var(--accent),var(--accent2)); color:#fff; box-shadow:0 4px 14px rgba(6,182,212,.3); }
    .btn-primary:active { transform:scale(.98); }
    .btn-cancel { background:#1e293b; color:var(--muted); margin-top:10px; }
    .noti-err { color:#fca5a5; background:rgba(239,68,68,.15); border:1px solid rgba(239,68,68,.35); padding:10px; border-radius:8px; font-size:13px; margin-top:12px; display:none; text-align:center; }
    .badge-ok { background:rgba(16,185,129,.15); color:#34d399; border:1px solid rgba(16,185,129,.35); padding:10px; border-radius:10px; font-weight:600; font-size:14px; margin-bottom:16px; text-align:center; }
    .spinner { border:3px solid #1e293b; border-top:3px solid var(--accent); border-radius:50%; width:42px; height:42px; animation:spin .9s linear infinite; margin:28px auto; }
    @keyframes spin { to { transform:rotate(360deg); } }
  </style>
</head>
<body>
  <div class="wrap">
    <div class="brand">
      <div class="chip">RFID Attendance Node</div>
      <h1>Cấu Hình Thiết Bị</h1>
    </div>
    <div class="card">
      <div id="screen-wifi" class="screen active">
        <div style="display:flex;justify-content:space-between;align-items:center;">
          <strong style="font-size:15px;color:var(--accent);">Mạng Wi-Fi Khả Dụng</strong>
          <span style="font-size:12px;color:var(--muted);">Tự động quét</span>
        </div>
        <div class="wifi-list" id="wifi-list">
          <div style="text-align:center;padding:24px;color:var(--muted);">Đang quét mạng...</div>
        </div>
      </div>
      <div id="screen-pass" class="screen">
        <div style="font-size:12px;color:var(--muted);">KẾT NỐI TỚI MẠNG</div>
        <h2 id="selected-ssid" style="margin:4px 0 10px 0;color:var(--accent);word-break:break-all;font-size:19px;">SSID</h2>
        <label>Mật khẩu Wi-Fi</label>
        <div class="input-wrap">
          <input type="password" id="wifi-pass" placeholder="Nhập mật khẩu..." style="padding-right:42px;">
          <span id="eye-wifi" class="eye" onclick="toggleVisibility('wifi-pass','eye-wifi')">👁️</span>
        </div>
        <div id="wifi-noti" class="noti-err"></div>
        <button class="btn-primary" onclick="connectWifi()">Kết Nối Ngay</button>
        <button class="btn-cancel" onclick="showScreen('screen-wifi')">Quay Lại</button>
      </div>
      <div id="screen-loading" class="screen" style="text-align:center;padding:24px 0;">
        <h2 style="color:var(--accent);margin:0;">Đang Kết Nối...</h2>
        <p style="color:var(--muted);font-size:14px;">Vui lòng giữ nguyên trang này.</p>
        <div class="spinner"></div>
      </div>
      <div id="screen-admin" class="screen">
        <div class="badge-ok">✓ Đã kết nối Wi-Fi thành công</div>
        <h2 style="margin:0 0 4px 0;font-size:18px;text-align:center;">Xác Thực Hệ Thống</h2>
        <p style="color:var(--muted);font-size:13px;text-align:center;margin-top:0;">Liên kết thiết bị với cơ sở dữ liệu</p>
        <label>Email Quản Trị</label>
        <input type="email" id="admin-email" placeholder="admin@test.com" value="admin@test.com">
        <label>Mật Khẩu</label>
        <div class="input-wrap">
          <input type="password" id="admin-pass" placeholder="Nhập mật khẩu..." style="padding-right:42px;">
          <span id="eye-admin" class="eye" onclick="toggleVisibility('admin-pass','eye-admin')">👁️</span>
        </div>
        <div id="admin-noti" class="noti-err"></div>
        <button class="btn-primary" onclick="verifyAdmin()">Lưu & Khởi Động</button>
      </div>
      <div id="screen-success" class="screen" style="text-align:center;padding:20px 0;">
        <div style="font-size:54px;color:var(--ok);line-height:1;">✓</div>
        <h2 style="margin:12px 0 8px 0;">Cài Đặt Hoàn Tất</h2>
        <p style="color:var(--muted);font-size:14px;">Thiết bị đang khởi động lại và kết nối vào hệ thống. Bạn có thể đóng trang này.</p>
      </div>
    </div>
  </div>
  <script>
    function toggleVisibility(i,e){let p=document.getElementById(i),c=document.getElementById(e);if(p.type==="password"){p.type="text";c.innerText="🙈";}else{p.type="password";c.innerText="👁️";}}
    let currentSsid="";
    function showScreen(id){document.querySelectorAll('.screen').forEach(s=>s.classList.remove('active'));document.getElementById(id).classList.add('active');}
    function fetchNetworks(){if(document.getElementById('screen-wifi').classList.contains('active')){fetch('/scan').then(r=>r.json()).then(d=>{let h='';d.forEach(n=>{let ic=n.secure?'🔒':'📶',st=n.secure?'Bảo mật WPA/WPA2':'Mạng mở';h+=`<div class="wifi-item" onclick="selectWifi('${n.ssid}')"><div class="wifi-icon">${ic}</div><div><div class="wifi-name">${n.ssid}</div><div class="wifi-status">${st}</div></div></div>`;});document.getElementById('wifi-list').innerHTML=h||'<div style="text-align:center;padding:20px;color:#94a3b8;">Không tìm thấy mạng</div>';}).catch(()=>{});}}
    fetchNetworks();setInterval(fetchNetworks,6000);
    function selectWifi(s){currentSsid=s;document.getElementById('selected-ssid').innerText=s;document.getElementById('wifi-pass').value='';document.getElementById('wifi-noti').style.display='none';showScreen('screen-pass');}
    function connectWifi(){let p=document.getElementById('wifi-pass').value;showScreen('screen-loading');let f=new URLSearchParams();f.append('ssid',currentSsid);f.append('pass',p);fetch('/connect',{method:'POST',body:f}).then(()=>checkStatus());}
    function checkStatus(){let ci=setInterval(()=>{fetch('/status').then(r=>r.text()).then(s=>{if(s=="2"){clearInterval(ci);showScreen('screen-admin');}else if(s=="3"){clearInterval(ci);let n=document.getElementById('wifi-noti');n.innerText="Sai mật khẩu hoặc mất sóng!";n.style.display='block';showScreen('screen-pass');}});},2000);}
    function verifyAdmin(){let f=new URLSearchParams();f.append('email',document.getElementById('admin-email').value);f.append('pass',document.getElementById('admin-pass').value);fetch('/saveadmin',{method:'POST',body:f}).then(r=>r.text()).then(res=>{if(res=="ok")showScreen('screen-success');else{let n=document.getElementById('admin-noti');n.innerText="Sai tài khoản quản trị!";n.style.display='block';}});}
  </script>
</body>
</html>
)=====";
unsigned long lastWifiScanPush = 0;

void scanAndSendWifiToES3() {
  int n = WiFi.scanNetworks(false, false);
  if (n < 0) {
    WiFi.scanDelete();
    delay(200);
    n = WiFi.scanNetworks(false, false);
  }
  Serial1.println("WIFI|CLEAR");
  for (int i = 0; i < n && i < 5; i++) {
    String s = WiFi.SSID(i);
    s.replace("|", "");
    String sec = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN) ? "1" : "0";
    Serial1.println("WIFI|ITEM|" + s + "|" + sec);
  }
  WiFi.scanDelete();
  Serial1.println("WIFI|DONE");
  lastWifiScanPush = millis();
}
void handleScan() {
  int n = WiFi.scanNetworks(false, false);
  String json = "[";
  Serial1.println("WIFI|CLEAR");
  for (int i = 0; i < n; ++i) {
    if (i > 0) json += ",";
    String ssid = WiFi.SSID(i);
    bool isSec = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    if (i < 5) {
      String cleanS = ssid;
      cleanS.replace("|", "");
      Serial1.println("WIFI|ITEM|" + cleanS + "|" + String(isSec ? "1" : "0"));
    }
    ssid.replace("\\", "\\\\");
    ssid.replace("\"", "\\\"");
    ssid.replace("'", "");
    json += "{\"ssid\":\"" + ssid + "\",\"secure\":" + String(isSec ? "true" : "false") + "}";
  }
  json += "]";
  Serial1.println("WIFI|DONE");
  lastWifiScanPush = millis();
  WiFi.scanDelete();
  server.send(200, "application/json", json);
}
void handleConnect() {
  targetSSID = server.arg("ssid");
  targetPASS = server.arg("pass");
  WiFi.disconnect(); 
  delay(100);
  wifiSetupState = 1; 
  wifiConnectStart = millis();
  WiFi.begin(targetSSID.c_str(), targetPASS.c_str());
  server.send(200, "text/plain", "connecting");
} 
void handleStatus() {
  if (wifiSetupState == 1) {
    if (WiFi.status() == WL_CONNECTED) {
      wifiSetupState = 2; 
    } else if (millis() - wifiConnectStart > 20000) { 
      wifiSetupState = 3; 
      WiFi.disconnect();
    }
  }
  server.send(200, "text/plain", String(wifiSetupState));
}
void handleSaveAdmin() {
  String email = server.arg("email");
  String apass = server.arg("pass"); 
  if (email == ADMIN_EMAIL && apass == ADMIN_PASS) {
    prefs.putString("ssid", targetSSID);
    prefs.putString("pass", targetPASS);
    prefs.putBool("admin_ok", true);
    saveConfigToSD();
    savedSSID = targetSSID;
  	savedPASS = targetPASS;
  	sendWifiToES3();
  	server.send(200, "text/plain", "ok");
    delay(1000); 
    ESP.restart();
  } else {
    server.send(200, "text/plain", "fail");
  }
}
struct OfflineRegState {
  String uid;
  String date;
  bool isEarlyExit;
  bool willReturn;
  bool exited;
  bool returned;
  long expiresAt; 
  String reason;
};

struct OfflineSupportState {
  String uid;
  String type;  
  long expiresAt; 
  bool used;
};
#define MAX_OFFLINE_STATES 30
OfflineRegState offRegs[MAX_OFFLINE_STATES];
int offRegCount = 0;
OfflineSupportState offSups[MAX_OFFLINE_STATES];
int offSupCount = 0;
int findOffReg(String uid, String today) {
  for (int i = 0; i < offRegCount; i++) {
    if (offRegs[i].uid == uid && offRegs[i].date == today) return i;
  }
  return -1;
}
int findValidOffSup(String uid, String type, long nowSec) {
  for (int i = 0; i < offSupCount; i++) {
    if (offSups[i].uid == uid && offSups[i].type == type && !offSups[i].used && nowSec <= offSups[i].expiresAt) {
      return i;
    }
  }
  return -1;
}
const char OFFLINE_PORTAL_HTML[] PROGMEM = R"=====(
<!DOCTYPE html>
<html lang="vi">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
  <title>Cổng Vào/Ra (Offline)</title>
  <style>
    :root { --bg:#0b1120; --card:#131c31; --border:#1e293b; --accent:#06b6d4; --sup:#f97316; --text:#f1f5f9; --muted:#94a3b8; --ok:#10b981; --err:#ef4444; }
    * { box-sizing:border-box; }
    body { font-family:'Segoe UI',system-ui,-apple-system,sans-serif; margin:0; background:radial-gradient(circle at top,#162447 0%,var(--bg) 65%); color:var(--text); min-height:100vh; padding:16px; }
    .wrap { max-width:460px; margin:10px auto; }
    .brand { text-align:center; margin-bottom:16px; }
    .brand .chip { display:inline-block; padding:4px 12px; border-radius:99px; font-size:11px; letter-spacing:1.2px; text-transform:uppercase; background:rgba(249,115,22,.15); color:var(--sup); border:1px solid rgba(249,115,22,.35); margin-bottom:6px; }
    .brand h1 { margin:0; font-size:21px; font-weight:700; }
    .card { background:rgba(19,28,49,.94); border:1px solid var(--border); border-radius:16px; padding:20px; box-shadow:0 12px 32px rgba(0,0,0,.45); }
    h2 { margin:0 0 12px 0; font-size:18px; text-align:center; color:var(--accent); }
    label { display:block; font-size:12px; font-weight:600; color:var(--muted); text-transform:uppercase; letter-spacing:.5px; margin-top:12px; }
    input, select { width:100%; padding:12px 13px; margin-top:6px; border:1px solid #334155; border-radius:10px; font-size:15px; background:#0f172a; color:var(--text); outline:none; transition:.2s; }
    input:focus, select:focus { border-color:var(--accent); box-shadow:0 0 0 3px rgba(6,182,212,.18); }
    button { width:100%; padding:12px; margin-top:16px; border:none; border-radius:10px; font-size:15px; font-weight:700; cursor:pointer; transition:.2s; color:#fff; background:linear-gradient(135deg,#06b6d4,#3b82f6); }
    button:active { transform:scale(.98); }
    .btn-sup { background:linear-gradient(135deg,#f97316,#ea580c); box-shadow:0 4px 14px rgba(249,115,22,.3); }
    .tabs { display:flex; gap:8px; margin-bottom:16px; background:#0f172a; padding:5px; border-radius:12px; border:1px solid var(--border); }
    .btn-tab { flex:1; margin:0; padding:10px; font-size:13px; background:transparent; color:var(--muted); border-radius:8px; }
    .btn-tab.active-sup { background:var(--sup); color:#fff; }
    .btn-tab.active-reg { background:var(--accent); color:#0b1120; }
    .user-bar { text-align:center; padding:8px 12px; border-radius:10px; background:rgba(16,185,129,.12); border:1px solid rgba(16,185,129,.3); color:#34d399; font-weight:600; font-size:14px; margin-bottom:14px; }
    .picker-btn { display:flex; justify-content:space-between; align-items:center; padding:12px 14px; margin-top:6px; border:1px dashed var(--sup); border-radius:10px; background:rgba(249,115,22,.08); color:#fdba74; font-size:14px; font-weight:600; cursor:pointer; }
    .picker-box { display:none; margin-top:10px; background:#0f172a; border:1px solid #334155; border-radius:12px; padding:10px; }
    .tbl-wrap { max-height:190px; overflow-y:auto; margin-top:8px; border-radius:8px; border:1px solid var(--border); }
    table { width:100%; border-collapse:collapse; font-size:13px; }
    th { position:sticky; top:0; background:#1e293b; color:var(--muted); padding:8px; text-align:left; font-size:11px; text-transform:uppercase; }
    td { padding:9px 8px; border-bottom:1px solid var(--border); }
    tr.m-row { cursor:pointer; transition:.15s; }
    tr.m-row:hover { background:rgba(249,115,22,.16); }
    tr.m-row.sel { background:rgba(249,115,22,.28); }
    .err { color:#fca5a5; background:rgba(239,68,68,.15); border:1px solid rgba(239,68,68,.35); padding:10px; border-radius:8px; font-size:13px; margin-top:12px; display:none; text-align:center; }
    .ok { color:#34d399; background:rgba(16,185,129,.15); border:1px solid rgba(16,185,129,.35); padding:12px; border-radius:8px; font-size:13px; margin-top:12px; display:none; text-align:center; font-weight:600; }
    .note { font-size:12px; color:var(--muted); margin-top:8px; line-height:1.5; }
  </style>
</head>
<body>
  <div class="wrap">
    <div class="brand">
      <div class="chip">M1 • Offline Local Portal</div>
      <h1>Điểm Danh Vào / Ra</h1>
    </div>
    <div class="card" id="box-login">
      <h2>Đăng Nhập Tài Khoản</h2>
      <label>Email</label>
      <input type="email" id="email" placeholder="Nhập email...">
      <label>Mật Khẩu (MSSV)</label>
      <input type="password" id="pass" placeholder="Nhập MSSV...">
      <div id="loginErr" class="err">Sai email hoặc MSSV!</div>
      <button onclick="doLogin()">Đăng Nhập</button>
    </div>
    <div class="card" id="box-main" style="display:none;">
      <div id="userHello" class="user-bar"></div>
      <div id="supTabs" class="tabs" style="display:none;">
        <button id="tBtnSup" class="btn-tab active-sup" onclick="switchOffTab('sup')">⚡ Hỗ Trợ Vào Ca</button>
        <button id="tBtnReg" class="btn-tab" onclick="switchOffTab('reg')">🚪 Vào/Ra Sớm</button>
      </div>
      <!-- Giao diện Hỗ Trợ -->
      <div id="panel-sup" style="display:none;">
        <h2 style="color:var(--sup);">⚡ Hỗ Trợ Vào Ca (15p)</h2>
        <label>1. Thành Viên Cần Hỗ Trợ</label>
        <div class="picker-btn" onclick="toggleMemberPicker()">
          <span id="supSelectedText">Bấm để chọn thành viên...</span>
          <span>▼</span>
        </div>
        <input type="hidden" id="supTargetUid">
        <div id="memberPickerBox" class="picker-box">
          <input type="text" id="supSearch" placeholder="🔍 Gõ tên, MSSV hoặc UID để tìm..." oninput="renderSupTable()" style="margin-top:0;padding:9px 11px;font-size:13px;">
          <div class="tbl-wrap">
            <table>
              <thead><tr><th>Họ và Tên</th><th style="width:90px;">MSSV</th><th style="width:52px;text-align:center;">Chọn</th></tr></thead>
              <tbody id="supTableBody"><tr><td colspan="3" style="text-align:center;color:#94a3b8;">Đang tải...</td></tr></tbody>
            </table>
          </div>
        </div>
        <label>2. Loại Hỗ Trợ</label>
        <select id="supType">
          <option value="early">🕒 Vào sớm</option>
          <option value="late">⏰ Vào trễ quá 30 phút</option>
          <option value="return">🔄 Vào lại ca</option>
        </select>
        <label>3. Lý Do Hỗ Trợ</label>
        <input type="text" id="supReason" placeholder="Nhập lý do cụ thể...">
        <div id="supErr" class="err">Vui lòng chọn thành viên và nhập lý do!</div>
        <div id="supOk" class="ok">✓ Đã cấp quyền hỗ trợ 15 phút! Mời thành viên quét thẻ.</div>
        <button class="btn-sup" onclick="doSupport()">⚡ Cấp Quyền Quét Ngay</button>
      </div>
      <!-- Giao diện Vào/Ra sớm -->
      <div id="panel-reg">
        <h2>Đăng Ký Vào / Ra Sớm</h2>
        <label>Loại Đăng Ký</label>
        <select id="regType" onchange="toggleReturn()">
          <option value="in">Vào sớm</option>
          <option value="out">Về sớm (Ra sớm)</option>
        </select>
        <label>Lý Do</label>
        <input type="text" id="reason" placeholder="Nhập lý do...">
        <div id="returnBox" style="display:none;margin-top:12px;padding:10px;background:#0f172a;border-radius:10px;border:1px solid var(--border);">
          <label style="margin:0;display:flex;align-items:center;gap:8px;cursor:pointer;text-transform:none;color:var(--text);font-size:14px;">
            <input type="checkbox" id="willReturn" style="width:auto;margin:0;transform:scale(1.2);">
            <span>Có quay lại ca hôm nay</span>
          </label>
          <div class="note">• Đơn ra sớm hết hạn sau 15 phút nếu không quét.<br>• Lượt vào lại hết hạn trước giờ tan ca 15 phút.</div>
        </div>
        <div id="regErr" class="err">Vui lòng nhập lý do!</div>
        <div id="regOk" class="ok">✓ Đã gửi thành công! Mời bạn quét thẻ RFID.</div>
        <button onclick="doSubmit()">Gửi Đăng Ký</button>
      </div>
    </div>
  </div>
  <script>
    let curUid = "", isSupUser = false, membersList = [], pingTimer = null;
    function forceExitWeb(title, desc) {
      if (pingTimer) { clearInterval(pingTimer); pingTimer = null; }
      curUid = ""; isSupUser = false;
      try { window.open('', '_self'); window.close(); } catch (e) {}
      document.body.innerHTML = `<div style="max-width:420px;margin:18vh auto;text-align:center;background:#131c31;padding:28px;border-radius:16px;border:1px solid #1e293b;box-shadow:0 12px 32px rgba(0,0,0,.45);">
        <div style="font-size:50px;color:#10b981;line-height:1;">✓</div>
        <h2 style="color:#f1f5f9;margin:14px 0 8px 0;">${title}</h2>
        <p style="color:#94a3b8;font-size:14px;margin:0;">${desc}</p>
      </div>`;
    }
    function startOnlineWatcher() {
      if (pingTimer) clearInterval(pingTimer);
      pingTimer = setInterval(() => {
        fetch('/ping', { cache: 'no-store' })
          .then(r => { if (!r.ok) throw new Error(); })
          .catch(() => {
            forceExitWeb("Đã chuyển sang Online (M2)", "Phiên Offline đã kết thúc và tự động đăng xuất.");
          });
      }, 3000);
    }
    function toggleReturn() {
      document.getElementById('returnBox').style.display = (document.getElementById('regType').value === 'out') ? 'block' : 'none';
    }
    function switchOffTab(t) {
      document.getElementById('panel-sup').style.display = (t === 'sup') ? 'block' : 'none';
      document.getElementById('panel-reg').style.display = (t === 'reg') ? 'block' : 'none';
      document.getElementById('tBtnSup').className = 'btn-tab' + (t === 'sup' ? ' active-sup' : '');
      document.getElementById('tBtnReg').className = 'btn-tab' + (t === 'reg' ? ' active-reg' : '');
    }
    function toggleMemberPicker() {
      let b = document.getElementById('memberPickerBox');
      b.style.display = (b.style.display === 'block') ? 'none' : 'block';
      if (b.style.display === 'block') { renderSupTable(); document.getElementById('supSearch').focus(); }
    }
    function loadMembersForSup() {
      fetch('/offline_members').then(r => r.json()).then(list => {
        membersList = list || [];
        renderSupTable();
      });
    }
    function renderSupTable() {
      let kw = (document.getElementById('supSearch').value || '').trim().toLowerCase();
      let selUid = document.getElementById('supTargetUid').value;
      let tb = document.getElementById('supTableBody');
      tb.innerHTML = '';
      let filtered = membersList.filter(m =>
        !kw || (m.name || '').toLowerCase().includes(kw) || (m.id || '').toLowerCase().includes(kw) || (m.uid || '').toLowerCase().includes(kw)
      );
      if (filtered.length === 0) {
        tb.innerHTML = '<tr><td colspan="3" style="text-align:center;color:#94a3b8;padding:12px;">Không tìm thấy thành viên</td></tr>';
        return;
      }
      filtered.forEach(m => {
        let isSel = (m.uid === selUid);
        let safeName = (m.name || '').replace(/'/g, "\\'");
        let safeId = (m.id || '').replace(/'/g, "\\'");
        tb.innerHTML += `<tr class="m-row ${isSel ? 'sel' : ''}" onclick="pickMember('${m.uid}','${safeName}','${safeId}')">
          <td><strong>${m.name}</strong><div style="font-size:11px;color:#94a3b8;">${m.uid}</div></td>
          <td>${m.id}</td>
          <td style="text-align:center;">${isSel ? '✅' : '<span style="color:#06b6d4;font-weight:700;">Chọn</span>'}</td>
        </tr>`;
      });
    }
    function pickMember(uid, name, id) {
      document.getElementById('supTargetUid').value = uid;
      document.getElementById('supSelectedText').innerText = `✅ ${name} (${id})`;
      document.getElementById('memberPickerBox').style.display = 'none';
      renderSupTable();
    }
    function doLogin() {
      let fd = new URLSearchParams();
      fd.append('email', document.getElementById('email').value.trim());
      fd.append('pass', document.getElementById('pass').value.trim());
      fetch('/offline_login', { method: 'POST', body: fd }).then(r => r.json()).then(d => {
        if (d.ok) {
          curUid = d.uid; isSupUser = d.support;
          document.getElementById('userHello').innerText = "Xin chào: " + d.name + (isSupUser ? " • Quyền Hỗ Trợ" : "");
          document.getElementById('box-login').style.display = 'none';
          document.getElementById('box-main').style.display = 'block';
          document.getElementById('regOk').style.display = 'none';
          document.getElementById('supOk').style.display = 'none';
          if (isSupUser) {
            document.getElementById('supTabs').style.display = 'flex';
            switchOffTab('sup');
            loadMembersForSup();
            startOnlineWatcher();
          } else {
            document.getElementById('supTabs').style.display = 'none';
            switchOffTab('reg');
          }
        } else {
          document.getElementById('loginErr').style.display = 'block';
        }
      });
    }
    function doSubmit() {
      let reason = document.getElementById('reason').value.trim();
      if (!reason) { document.getElementById('regErr').style.display = 'block'; return; }
      document.getElementById('regErr').style.display = 'none';
      let fd = new URLSearchParams();
      fd.append('uid', curUid);
      fd.append('type', document.getElementById('regType').value);
      fd.append('willReturn', document.getElementById('willReturn').checked ? '1' : '0');
      fd.append('reason', reason);
      fetch('/offline_reg', { method: 'POST', body: fd }).then(r => r.text()).then(res => {
        if (res === 'ok') {
          document.getElementById('regOk').style.display = 'block';
          document.getElementById('reason').value = '';
          if (!isSupUser) {
            // Tài khoản thường: tự động đóng/thoát web sau 1.2 giây
            setTimeout(() => forceExitWeb("Đăng ký thành công!", "Phiên đã tự động thoát. Mời bạn quét thẻ trong vòng 15 phút."), 1200);
          }
        }
      });
    }
    function doSupport() {
      let targetUid = document.getElementById('supTargetUid').value;
      let reason = document.getElementById('supReason').value.trim();
      if (!targetUid || !reason) { document.getElementById('supErr').style.display = 'block'; return; }
      document.getElementById('supErr').style.display = 'none';
      let fd = new URLSearchParams();
      fd.append('uid', targetUid);
      fd.append('type', document.getElementById('supType').value);
      fd.append('reason', reason);
      fetch('/offline_support', { method: 'POST', body: fd }).then(r => r.text()).then(res => {
        if (res === 'ok') {
          document.getElementById('supOk').style.display = 'block';
          document.getElementById('supReason').value = '';
        }
      });
    }
  </script>
</body>
</html>
)=====";
void handleOfflineLogin() {
  String email = server.arg("email");
  String pass = server.arg("pass");
  File file = SD_MMC.open(MEMBER_FILE, FILE_READ);
  if (!file) { server.send(200, "application/json", "{\"ok\":false}"); return; }
  String data = file.readString();
  file.close();
  FirebaseJson root;
  root.setJsonData(data);
  size_t len = root.iteratorBegin();
  String foundUid = "", foundName = "";
  bool isSupport = false;
  for (size_t i = 0; i < len; i++) {
    int type; String key, val;
    root.iteratorGet(i, type, key, val);
    FirebaseJson item; item.setJsonData(val);
    FirebaseJsonData dEmail, dId, dName, dSup;
    item.get(dEmail, "email");
    item.get(dId, "id");
    item.get(dName, "name");
    item.get(dSup, "entrySupport");
    if (dEmail.success && dId.success && dEmail.stringValue == email && dId.stringValue == pass) {
      foundUid = key;
      foundName = dName.success ? dName.stringValue : "Thanh vien";
      isSupport = (dSup.success && dSup.boolValue);
      break;
    }
  }
  root.iteratorEnd();
  if (foundUid != "") {
    server.send(200, "application/json", "{\"ok\":true,\"uid\":\"" + foundUid + "\",\"name\":\"" + foundName + "\",\"support\":" + String(isSupport ? "true" : "false") + "}");
  } else {
    server.send(200, "application/json", "{\"ok\":false}");
  }
}
void handleOfflineMembers() {
  File file = SD_MMC.open(MEMBER_FILE, FILE_READ);
  if (!file) { server.send(200, "application/json", "[]"); return; }
  String data = file.readString();
  file.close();
  FirebaseJson root;
  root.setJsonData(data);
  size_t len = root.iteratorBegin();
  String json = "[";
  bool first = true;
  for (size_t i = 0; i < len; i++) {
    int type; String key, val;
    root.iteratorGet(i, type, key, val);
    if (type != FirebaseJson::JSON_OBJECT) continue;
    FirebaseJson item; item.setJsonData(val);
    FirebaseJsonData dName, dId;
    if (!item.get(dName, "name") || !dName.success) continue;
    item.get(dId, "id");
    if (!first) json += ",";
    first = false;
    json += "{\"uid\":\"" + key + "\",\"name\":\"" + dName.stringValue + "\",\"id\":\"" + (dId.success ? dId.stringValue : "N/A") + "\"}";
  }
  root.iteratorEnd();
  json += "]";
  server.send(200, "application/json", json);
}
void handleOfflineReg() {
  String uid = server.arg("uid");
  String type = server.arg("type");
  String willRet = server.arg("willReturn");
  String reason = server.arg("reason");
  time_t nowSec; time(&nowSec);
  struct tm timeinfo;
  String ts = "Offline", today = "";
  if (getLocalTime(&timeinfo, 10)) {
    char buf[20]; strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &timeinfo);
    ts = String(buf);
    today = ts.substring(0, 10);
  }
  int idx = findOffReg(uid, today);
  if (idx == -1 && offRegCount < MAX_OFFLINE_STATES) idx = offRegCount++;
  if (idx != -1) {
    offRegs[idx].uid = uid;
    offRegs[idx].date = today;
    offRegs[idx].isEarlyExit = (type == "out");
    offRegs[idx].willReturn = (willRet == "1");
    offRegs[idx].exited = false;
    offRegs[idx].returned = false;
    offRegs[idx].expiresAt = (long)nowSec + 900;
    offRegs[idx].reason = reason;
  }
  File file = SD_MMC.open(OFFLINE_REG_FILE, FILE_APPEND);
  if (file) {
    file.println(uid + "|" + type + "|" + willRet + "|" + ts + "|" + reason);
    file.close();
  }
  lcdShowMessage("Da nhan dang ky", "Quet trong 15p!", 3000);
  server.send(200, "text/plain", "ok");
}
void handleOfflineSupport() {
  String uid = server.arg("uid");
  String type = server.arg("type");
  String reason = server.arg("reason");
  time_t nowSec; time(&nowSec);
  int idx = -1;
  for (int i = 0; i < offSupCount; i++) {
    if (offSups[i].uid == uid) { idx = i; break; }
  }
  if (idx == -1 && offSupCount < MAX_OFFLINE_STATES) idx = offSupCount++;
  if (idx != -1) {
    offSups[idx].uid = uid;
    offSups[idx].type = type;
    offSups[idx].expiresAt = (long)nowSec + 900;
    offSups[idx].used = false;
  }
  lcdShowMessage("Ho tro Offline", "Hieu luc 15p!", 3000);
  server.send(200, "text/plain", "ok");
}
void handlePortalRoot() {
  if (inSetupMode) {
    server.send(200, "text/html", CAPTIVE_PORTAL_HTML);
  } else {
    server.send(200, "text/html", OFFLINE_PORTAL_HTML);
  }
}

void startOfflinePortal() {
  if (offlinePortalActive) return;
  offlinePortalActive = true;
  inSetupMode = false;
  server.stop();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("Vào/Ra");
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());
  server.on("/", handlePortalRoot);
  server.on("/offline_login", HTTP_POST, handleOfflineLogin);
  server.on("/offline_members", HTTP_GET, handleOfflineMembers);
  server.on("/offline_reg", HTTP_POST, handleOfflineReg);
  server.on("/offline_support", HTTP_POST, handleOfflineSupport);
  server.on("/ping", HTTP_GET, []() { server.send(200, "text/plain", "ok"); });
  server.onNotFound([]() {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
    server.send(302, "text/plain", "");
  });
  server.begin();
  Serial.println("\n[!] Da bat Wi-Fi Offline Portal: Vào/Ra");
}

void stopOfflinePortal() {
  if (!offlinePortalActive) return;
  offlinePortalActive = false;
  server.stop();
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  Serial.println("\n[!] Da tat Wi-Fi Offline Portal.");
}

void startSetupMode() {
  inSetupMode = true;
  offlinePortalActive = false;
  delay(20); // Chờ lcdClockTask dừng hẳn
  server.stop();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false); // Ngắt kết nối STA đang treo để scan không bị lỗi -2
  delay(100);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("ESP32-S3 Setup");
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());
  server.on("/", handlePortalRoot);
  server.on("/scan", handleScan);
  server.on("/connect", HTTP_POST, handleConnect);
  server.on("/status", handleStatus);
  server.on("/saveadmin", HTTP_POST, handleSaveAdmin);
  server.onNotFound([]() {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
    server.send(302, "text/plain", "");
  });
  server.begin();
  Serial1.println("SETUP|START");
  delay(150);
  scanAndSendWifiToES3();
  Serial.println("\n[!] DANG MO CHE DO CAI DAT: ESP32-S3 Setup (Khong mat khau)");
}
#define NOTE_E5  659
#define NOTE_G5  784
#define NOTE_A5  880
#define NOTE_AS5 932
#define NOTE_B5  988
#define NOTE_C6  1047
#define NOTE_D6  1175
#define NOTE_E6  1319
#define NOTE_F6  1397
#define NOTE_G6  1568
#define NOTE_A6  1760
void playStartupMelody() {
  int notes[] = {
    NOTE_E6, NOTE_E6, NOTE_E6, NOTE_C6, NOTE_E6, NOTE_G6, NOTE_G5,
    NOTE_C6, NOTE_G5, NOTE_E5, NOTE_A5, NOTE_B5, NOTE_AS5, NOTE_A5,
    NOTE_G5, NOTE_E6, NOTE_G6, NOTE_A6, NOTE_F6, NOTE_G6, NOTE_E6, NOTE_C6, NOTE_D6, NOTE_B5
  };
  int tempo[] = {
    150, 300, 150, 150, 300, 600, 600,
    450, 150, 450, 300, 300, 150, 300,
    200, 200, 200, 300, 150, 300, 300, 150, 150, 450
  };
  for (int i = 0; i < 24; i++) {
    tone(AUDIO_PIN, notes[i]);
    delay(tempo[i] * 0.8);      
    noTone(AUDIO_PIN);
    delay(tempo[i] * 0.2);      
  }
}
void playSuccessMelody() {
  int notes[] = {NOTE_C6, NOTE_E6, NOTE_G6, NOTE_C6 * 2};
  for(int i = 0; i < 4; i++) {
    tone(AUDIO_PIN, notes[i]);
    delay(100);
    noTone(AUDIO_PIN);
    delay(50);
  }
}
void playWrongMelody() {
  tone(AUDIO_PIN, 300); delay(300); noTone(AUDIO_PIN); delay(50);
  tone(AUDIO_PIN, 150); delay(500); noTone(AUDIO_PIN);
}
long normalizeEpochSec(double raw) {
  if (raw <= 0) return 0;
  if (raw > 100000000000.0) return (long)(raw / 1000.0); // Đổi ms -> giây
  return (long)raw;
}
int timeToMinutes(String hhmm) {
  int colon = hhmm.indexOf(':');
  if (colon == -1) return 0;
  return hhmm.substring(0, colon).toInt() * 60 + hhmm.substring(colon + 1).toInt();
} 
bool onlineInitialized = false;
unsigned long lastWifiRetry = 0;
void initOnlineServices() {
  if (onlineInitialized || WiFi.status() != WL_CONNECTED) return;
  Serial.println("\n-> WiFi Da Ket Noi! IP: " + WiFi.localIP().toString());
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  struct tm timeinfo;
  unsigned long ntpWait = millis();
  while (!getLocalTime(&timeinfo, 100) && millis() - ntpWait < 5000) { delay(200); }
  saveTimeToDS1302();
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  auth.user.email = ADMIN_EMAIL;
  auth.user.password = ADMIN_PASS;
  signupOK = true;
  config.token_status_callback = tokenStatusCallback;
  config.timeout.serverResponse = 3000;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  fbdo.setBSSLBufferSize(16384, 4096);
  fbdo.setResponseSize(8192);
  unsigned long fbWait = millis();
  while (!Firebase.ready() && millis() - fbWait < 10000) { delay(200); }
  String macAddr = WiFi.macAddress();
  String macKey = macAddr;
  macKey.replace(":", "_");
  if (Firebase.RTDB.getString(&fbdo, "/DeviceRegistry/" + macKey + "/deviceID") && fbdo.stringData() != "") {
    deviceID = fbdo.stringData();
    Serial.println("\n[!] Khoi phuc Device ID: " + deviceID);
  } else {
    const char charset[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    deviceID = "";
    for (int i = 0; i < 10; i++) deviceID += charset[esp_random() % 36];
    Firebase.RTDB.setString(&fbdo, "/DeviceRegistry/" + macKey + "/deviceID", deviceID);
    Firebase.RTDB.setString(&fbdo, "/DeviceRegistry/" + macKey + "/mac", macAddr);
  }
  prefs.putString("id", deviceID);
  deviceName = prefs.getString("name", "Cổng " + deviceID.substring(6));
  prefs.putString("name", deviceName);
  saveConfigToSD();       
  FirebaseJson devJson;
  devJson.set("name", deviceName);
  devJson.set("ip", WiFi.localIP().toString());
  devJson.set("mac", WiFi.macAddress());
  devJson.set("ssid", WiFi.SSID());
  devJson.set("modules/rfid", true);
  devJson.set("modules/led", true);
  devJson.set("Command/action", "none");
  Firebase.RTDB.updateNode(&fbdo, "/Devices/" + deviceID, &devJson);
  downloadMembersToSD();
  syncOfflineData();
  sendWifiToES3();
  onlineInitialized = true;
}
void lcdClockTask(void *pvParameters) {
  int lastSec = -1;
  for (;;) {
    if (!inSetupMode && !showingTempMessage && lcdMutex != NULL) {
      struct timeval tv;
      gettimeofday(&tv, NULL);
      struct tm timeinfo;
      localtime_r(&tv.tv_sec, &timeinfo);
      if (timeinfo.tm_year + 1900 >= 2024 && timeinfo.tm_sec != lastSec) {
        lastSec = timeinfo.tm_sec;
        char dateBuff[12], timeBuff[9];
        strftime(dateBuff, sizeof(dateBuff), "%d/%m/%Y", &timeinfo);
        strftime(timeBuff, sizeof(timeBuff), "%H:%M:%S", &timeinfo);
        bool effectiveOffline = isOfflineMode || (WiFi.status() != WL_CONNECTED);
        String modeTag = effectiveOffline ? "M1" : "M2";
        if (xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
          Serial1.printf("CLK|%s|%s|%s\n", dateBuff, timeBuff, modeTag.c_str());
          xSemaphoreGive(lcdMutex);
        }
      }
      vTaskDelay(pdMS_TO_TICKS(200));
    } else {
      if (showingTempMessage && millis() > lcdMessageClearTime) {
        showingTempMessage = false;
      }
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}
String getSdCapacityStr() {
  if (SD_MMC.cardType() == CARD_NONE) return "Khong co the";
  uint64_t totalB = SD_MMC.totalBytes();
  uint64_t usedB  = SD_MMC.usedBytes();
  if (totalB >= 1073741824ULL) {
    return String(usedB / 1073741824.0f, 2) + "/" + String(totalB / 1073741824.0f, 1) + " GB";
  }
  return String(usedB / 1048576.0f, 1) + "/" + String(totalB / 1048576.0f, 1) + " MB";
}

String buildOtaItemsPayload() {
  String s = "OTA|ITEM|esp32|" + String(otaEsp32.pending ? "1" : "0") + "|" + otaEsp32.version + "|" + String(otaEsp32.size) + "\n";
  s += "OTA|ITEM|es3|" + String(otaEs3.pending ? "1" : "0") + "|" + otaEs3.version + "|" + String(otaEs3.size) + "\n";
  return s;
}

void fetchOtaFromFirebase(bool sendCheckDone) {
  if (WiFi.status() != WL_CONNECTED || !Firebase.ready() || !signupOK) {
    if (sendCheckDone) {
      if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        Serial1.println("OTA|CHECK|OFFLINE");
        xSemaphoreGive(lcdMutex);
      } else {
        Serial1.println("OTA|CHECK|OFFLINE");
      }
    }
    return;
  }
  if (Firebase.RTDB.getJSON(&fbdo, "/OTA")) {
    FirebaseJson &otaNode = fbdo.jsonObject();
    FirebaseJsonData oRes;

    otaEsp32.pending = (otaNode.get(oRes, "esp32/notify") && oRes.success && oRes.boolValue);
    if (otaEsp32.pending) {
      if (otaNode.get(oRes, "esp32/version") && oRes.success) otaEsp32.version = oRes.stringValue;
      if (otaNode.get(oRes, "esp32/url") && oRes.success)     otaEsp32.url = oRes.stringValue;
      otaEsp32.size = (otaNode.get(oRes, "esp32/size") && oRes.success) ? (unsigned long)oRes.intValue : 0;
    } else {
      otaEsp32.version = ""; otaEsp32.url = ""; otaEsp32.size = 0;
    }

    otaEs3.pending = (otaNode.get(oRes, "es3/notify") && oRes.success && oRes.boolValue);
    if (otaEs3.pending) {
      if (otaNode.get(oRes, "es3/version") && oRes.success) otaEs3.version = oRes.stringValue;
      if (otaNode.get(oRes, "es3/url") && oRes.success)     otaEs3.url = oRes.stringValue;
      otaEs3.size = (otaNode.get(oRes, "es3/size") && oRes.success) ? (unsigned long)oRes.intValue : 0;
    } else {
      otaEs3.version = ""; otaEs3.url = ""; otaEs3.size = 0;
    }
  }
  String payload = buildOtaItemsPayload();
  if (sendCheckDone) payload += "OTA|CHECK|DONE\n";
  if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    Serial1.print(payload);
    xSemaphoreGive(lcdMutex);
  } else {
    Serial1.print(payload);
  }
}
bool downloadOtaToInternal(String url, String ver) {
  if (!ffatReady || WiFi.status() != WL_CONNECTED) return false;
  fbdo.clear();
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return false;

  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("[OTA] Tai SD/Flash HTTP %d\n", httpCode);
    http.end();
    return false;
  }

  if (FFat.exists(LOCAL_OTA_FILE)) FFat.remove(LOCAL_OTA_FILE);
  File f = FFat.open(LOCAL_OTA_FILE, FILE_WRITE);
  if (!f) { http.end(); return false; }

  WiFiClient *stream = http.getStreamPtr();
  uint8_t buff[1024];
  int total = http.getSize();
  int remaining = total;
  size_t written = 0;
  unsigned long lastDataMs = millis();

  while ((http.connected() || stream->available() > 0) && (remaining > 0 || remaining == -1)) {
    size_t avail = stream->available();
    if (avail) {
      int c = stream->readBytes(buff, (avail > sizeof(buff)) ? sizeof(buff) : avail);
      if (c > 0) {
        f.write(buff, c);
        written += c;
        if (remaining > 0) remaining -= c;
        lastDataMs = millis();
      }
    } else if (millis() - lastDataMs > 15000) {
      break;
    }
    delay(1);
  }
  f.close();
  http.end();

  bool sizeMatch = (total <= 0) ? (written > 0) : (remaining == 0 && written == (size_t)total);
  if (!sizeMatch) {
    FFat.remove(LOCAL_OTA_FILE);
    return false;
  }
  prefs.putString("ota_saved_ver", ver);
  return true;
}

void flashFromInternal() {
  if (!ffatReady || !FFat.exists(LOCAL_OTA_FILE)) {
    lcdShowMessage("Khong co file!", "Chua tai FW", 2500);
    return;
  }
  File f = FFat.open(LOCAL_OTA_FILE, FILE_READ);
  size_t sz = f.size();
  if (sz == 0) { f.close(); lcdShowMessage("File OTA hong!", "Hay tai lai", 2500); return; }

  lcdShowMessage("Dang nap tu Flash", "Khong tat nguon!", 60000);
  if (Update.begin(sz)) {
    size_t written = Update.writeStream(f);
    f.close();
    if (written == sz && Update.end(true)) {
      FFat.remove(LOCAL_OTA_FILE);
      prefs.putString("ota_saved_ver", "");
      lcdShowMessage("Nap thanh cong!", "Khoi dong lai...", 2000);
      delay(1200);
      ESP.restart();
    }
  } else {
    f.close();
  }
  String err = String(Update.errorString());
  Update.abort();
  Serial.printf("[OTA] Flash internal err: %s\n", err.c_str());
  if (err.length() > 20) err = err.substring(0, 20);
  lcdShowMessage("Nap Flash Loi!", err, 4000);
}

void flashSelfOTA(String url) {
  lcdShowMessage("Dang nap OTA...", "Khong tat nguon!", 60000);
  fbdo.clear();
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (!http.begin(client, url)) {
    lcdShowMessage("Nap OTA That bai", "Loi URL HTTPS", 4000);
    return;
  }
  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("[OTA] HTTP err: %d (%s)\n", httpCode, url.c_str());
    http.end();
    lcdShowMessage("Nap OTA That bai", "HTTP Loi: " + String(httpCode), 4000);
    return;
  }

  int total = http.getSize();
  if (!Update.begin(total > 0 ? total : UPDATE_SIZE_UNKNOWN)) {
    String err = String(Update.errorString());
    http.end();
    Serial.printf("[OTA] Update.begin err: %s\n", err.c_str());
    if (err.length() > 20) err = err.substring(0, 20);
    lcdShowMessage("Nap OTA That bai", err, 4000);
    return;
  }

  WiFiClient *stream = http.getStreamPtr();
  uint8_t buff[1024];
  int remaining = total;
  size_t written = 0;
  unsigned long lastDataMs = millis();

  while ((http.connected() || stream->available() > 0) && (remaining > 0 || remaining == -1)) {
    size_t avail = stream->available();
    if (avail) {
      int c = stream->readBytes(buff, (avail > sizeof(buff)) ? sizeof(buff) : avail);
      if (c > 0) {
        if (Update.write(buff, c) != (size_t)c) break;
        written += c;
        if (remaining > 0) remaining -= c;
        lastDataMs = millis();
      }
    } else if (millis() - lastDataMs > 15000) {
      break;
    }
    delay(1);
  }
  http.end();

  bool sizeMatch = (total <= 0) ? (written > 0) : (remaining == 0 && written == (size_t)total);
  if (sizeMatch && Update.end(true)) {
    lcdShowMessage("Nap thanh cong!", "Khoi dong lai...", 2000);
    delay(1200);
    ESP.restart();
  } else {
    String err = sizeMatch ? String(Update.errorString()) : "Mat mang/Thieu byte";
    Update.abort();
    Serial.printf("[OTA] End err: %s (%u/%d)\n", err.c_str(), (unsigned)written, total);
    if (err.length() > 20) err = err.substring(0, 20);
    lcdShowMessage("Nap OTA That bai", err, 4000);
  }
}
void setup() {
  Serial.begin(115200);
  loadTimeFromDS1302();
  Serial1.begin(115200, SERIAL_8N1, 2, 1); // RX = GPIO 2, TX = GPIO 1
delay(50);
  lcdShowMessage("Khoi dong...", "He thong RFID", 3000);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  SPI.begin(12, 10, 11, 13); 
  mfrc522.PCD_Init();
  mfrc522.PCD_SetAntennaGain(mfrc522.RxGain_max);
  pinMode(AUDIO_PIN, OUTPUT);
  digitalWrite(AUDIO_PIN, LOW);
  playStartupMelody();
  SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_D0);
  if (!SD_MMC.begin("/sdcard", true)) {
    Serial.println("\n[❌] LOI: Khong tim thay the SD (SDMMC). Kiem tra chan cam.");
  } else {
    Serial.println("\n[✅] The SD (SDMMC) san sang.");
  }
ffatReady = FFat.begin(true);
  prefs.begin("config", false);
  if (prefs.getBool("deleted", false)) {
    Serial.println("\n[!] THIET BI DANG O TRANG THAI NGHI. Nhan giu BOOT 5 giay de kich hoat lai.");
    while(true) {
      if (digitalRead(BOOT_PIN) == LOW) {
        delay(5000);
        if (digitalRead(BOOT_PIN) == LOW) {
          prefs.putBool("deleted", false);
          Serial.println("\n[!] Khoi dong lai he thong...");
          ESP.restart();
        }
      }
      neopixelWrite(RGB_PIN, 200, 150, 0); delay(500); neopixelWrite(RGB_PIN, 0, 0, 0); delay(500);
    }
  }

  restoreConfigFromSDIfNeeded();

  deviceID = prefs.getString("id", "");
  if (deviceID == "") {
    const char charset[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int i = 0; i < 10; i++) {
      deviceID += charset[esp_random() % 36];
    }
    prefs.putString("id", deviceID);
  }
  deviceName = prefs.getString("name", "Cổng " + deviceID.substring(6));
  isAdminConfigured = prefs.getBool("admin_ok", false);
  savedSSID = prefs.getString("ssid", "");
  savedPASS = prefs.getString("pass", "");

  if (isAdminConfigured && savedSSID != "") saveConfigToSD();
  if (prefs.getString("last_fw", "") != String(RFID_FW_VERSION)) {
    prefs.putString("last_fw", RFID_FW_VERSION);
    if (ffatReady && FFat.exists(LOCAL_OTA_FILE)) FFat.remove(LOCAL_OTA_FILE);
    prefs.putString("ota_saved_ver", "");
  }

  safeNeoPixelWrite(255, 0, 0);
  WiFi.mode(WIFI_STA); WiFi.disconnect(); delay(100);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.setSleep(false);
  if (savedSSID == "" || !isAdminConfigured) {
    startSetupMode();
    return;
  }
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);
  Serial.println("\nDang ket noi Wi-Fi luu: " + savedSSID);
  WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    initOnlineServices();
  } else {
    Serial.println("\n[!] Router chua san sang. Chay tam Offline va tu dong ket noi lai...");
    lastWifiRetry = millis();
  }
  lcdMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(lcdClockTask, "LCDClock", 4096, NULL, 2, NULL, 1);
  showingTempMessage = false;
}
void loop() {
  static String uartCmdBuf = "";
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      uartCmdBuf.trim();
      if (uartCmdBuf == "CMD|TOGGLE" && !inSetupMode) {
        isOfflineMode = !isOfflineMode;
        if (isOfflineMode) {
          lcdShowMessage("MODE: M1", "Che do Offline", 2500);
          WiFi.disconnect(true);
        } else {
          lcdShowMessage("MODE: M2", "Che do Online", 2500);
          WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
          lastWifiRetry = millis();
        }
      } else if (uartCmdBuf == "CMD|SETUP" && !inSetupMode) {
        stopOfflinePortal();
        startSetupMode();
      } else if (uartCmdBuf == "CMD|SCAN") {
        if (millis() - lastWifiScanPush > 2000) {
          scanAndSendWifiToES3();
        }
      } else if (uartCmdBuf.startsWith("CMD|WIFI|")) {
        int p = uartCmdBuf.indexOf('|', 9);
        if (p > 0) {
          targetSSID = uartCmdBuf.substring(9, p);
          targetPASS = uartCmdBuf.substring(p + 1);
          WiFi.disconnect();
          delay(100);
          WiFi.begin(targetSSID.c_str(), targetPASS.c_str());
          unsigned long t0 = millis();
          while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
            delay(200);
          }
          if (WiFi.status() == WL_CONNECTED) {
            Serial1.println("WIFI|OK");
          } else {
            WiFi.disconnect();
            Serial1.println("WIFI|FAIL");
          }
        }
      } else if (uartCmdBuf.startsWith("CMD|ADMIN|")) {
        int p = uartCmdBuf.indexOf('|', 10);
        if (p > 0) {
          String email = uartCmdBuf.substring(10, p);
          String apass = uartCmdBuf.substring(p + 1);
          if (email == ADMIN_EMAIL && apass == ADMIN_PASS) {
            prefs.putString("ssid", targetSSID);
            prefs.putString("pass", targetPASS);
            prefs.putBool("admin_ok", true);
            saveConfigToSD();
            savedSSID = targetSSID;
          	savedPASS = targetPASS;
          	sendWifiToES3();
          	Serial1.println("ADMIN|OK");
            delay(1000);
            ESP.restart();
          } else {
            Serial1.println("ADMIN|FAIL");
          }
        }
      } else if (uartCmdBuf == "CMD|CANCEL_SETUP" && inSetupMode) {
        inSetupMode = false;
        server.stop();
        dnsServer.stop();
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        if (savedSSID != "") WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
      } else if (uartCmdBuf == "CMD|INFO") {
        String fallbackName = (deviceID.length() >= 6) ? ("Cong " + deviceID.substring(6)) : "ESP32-S3 RFID";
        String rawName = (deviceName != "") ? deviceName : prefs.getString("name", fallbackName);
        String cleanName = removeVietnameseAccents(rawName);
        cleanName.replace("|", " ");
        String curSsid = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : (savedSSID != "" ? savedSSID + " (Off)" : "Chua cai dat");
        String curIp   = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "Offline";
        String savedV  = (ffatReady && FFat.exists(LOCAL_OTA_FILE)) ? prefs.getString("ota_saved_ver", "") : "";
        String sdInfo  = getSdCapacityStr();

        String infoMsg = "INFO|" + cleanName + "|" + deviceID + "|" + curSsid + "|" + curIp + "|" + WiFi.macAddress() + "|" + String(RFID_FW_VERSION) + "|" + sdInfo + "\n";
        infoMsg += "OTA|SAVED|esp32|" + savedV + "\n";
        infoMsg += buildOtaItemsPayload();
        if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
          Serial1.print(infoMsg);
          xSemaphoreGive(lcdMutex);
        } else {
          Serial1.print(infoMsg);
        }
        sendWifiToES3();
      } else if (uartCmdBuf == "CMD|WIFI_SCAN_ONLY") {
        scanAndSendWifiToES3();
      } else if (uartCmdBuf.startsWith("CMD|WIFI_CHANGE|")) {
        int p = uartCmdBuf.indexOf('|', 16);
        if (p > 16) {
          String newSsid = uartCmdBuf.substring(16, p);
          String newPass = uartCmdBuf.substring(p + 1);
          WiFi.disconnect(false);
          delay(100);
          WiFi.begin(newSsid.c_str(), newPass.c_str());
          unsigned long t0 = millis();
          while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
            delay(200);
          }
          if (WiFi.status() == WL_CONNECTED) {
            savedSSID = newSsid;
            savedPASS = newPass;
            isOfflineMode = false;
            prefs.putString("ssid", savedSSID);
            prefs.putString("pass", savedPASS);
            saveConfigToSD();
            if (onlineInitialized && Firebase.ready() && signupOK) {
              Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/ip", WiFi.localIP().toString());
              Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/ssid", WiFi.SSID());
            }
            sendWifiToES3();
            String okMsg = "WIFI_CHG|OK|" + savedSSID + "|" + WiFi.localIP().toString() + "\n";
            if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
              Serial1.print(okMsg);
              xSemaphoreGive(lcdMutex);
            } else {
              Serial1.print(okMsg);
            }
          } else {
            WiFi.disconnect(false);
            delay(100);
            if (!isOfflineMode && savedSSID != "") {
              WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
            }
            if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
              Serial1.println("WIFI_CHG|FAIL");
              xSemaphoreGive(lcdMutex);
            } else {
              Serial1.println("WIFI_CHG|FAIL");
            }
          }
        }
      } else if (uartCmdBuf == "CMD|OTA|CHECK") {
        fetchOtaFromFirebase(true);
      } else if (uartCmdBuf.startsWith("CMD|OTA|DOWNLOAD")) {
        String t = (uartCmdBuf.length() > 17) ? uartCmdBuf.substring(17) : "both";
        bool doEsp = (t == "esp32" || t == "both") && otaEsp32.pending;
        bool doEs3 = (t == "es3"   || t == "both") && otaEs3.pending;
        if (doEsp) otaEsp32.pending = false;
        if (doEs3) otaEs3.pending = false;
        if (WiFi.status() == WL_CONNECTED && signupOK) {
          if (doEs3) Firebase.RTDB.setBool(&fbdo, "/OTA/es3/notify", false);
          if (doEsp) Firebase.RTDB.setBool(&fbdo, "/OTA/esp32/notify", false);
        }
        String cmd = buildOtaItemsPayload();
        if (doEs3) cmd += "OTA|SAVE|" + savedSSID + "|" + savedPASS + "|" + otaEs3.url + "|" + otaEs3.version + "\n";
        if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
          Serial1.print(cmd);
          xSemaphoreGive(lcdMutex);
        } else {
          Serial1.print(cmd);
        }
        if (doEsp) {
          if (!doEs3) lcdShowMessage("Dang tai vao Flash", "v" + otaEsp32.version, 60000);
          if (downloadOtaToInternal(otaEsp32.url, otaEsp32.version)) {
            String msg = "OTA|SAVED|esp32|" + otaEsp32.version + "\n";
            if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
              Serial1.print(msg);
              xSemaphoreGive(lcdMutex);
            } else {
              Serial1.print(msg);
            }
            if (!doEs3) lcdShowMessage("Da luu bo nho!", "Vao Phan mem nap", 3000);
          } else if (!doEs3) {
            lcdShowMessage("Tai Flash That bai", "Kiem tra mang", 3000);
          }
        }
      } else if (uartCmdBuf.startsWith("CMD|OTA|FLASH")) {
        String t = (uartCmdBuf.length() > 14) ? uartCmdBuf.substring(14) : "both";
        bool doEsp = (t == "esp32" || t == "both") && otaEsp32.pending;
        bool doEs3 = (t == "es3"   || t == "both") && otaEs3.pending;
        if (doEsp) otaEsp32.pending = false;
        if (doEs3) otaEs3.pending = false;
        if (WiFi.status() == WL_CONNECTED && signupOK) {
          if (doEs3) Firebase.RTDB.setBool(&fbdo, "/OTA/es3/notify", false);
          if (doEsp) Firebase.RTDB.setBool(&fbdo, "/OTA/esp32/notify", false);
        }
        String otaCmd = buildOtaItemsPayload();
        if (doEs3) otaCmd += "OTA|DO|" + savedSSID + "|" + savedPASS + "|" + otaEs3.url + "\n";
        if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
          Serial1.print(otaCmd);
          xSemaphoreGive(lcdMutex);
        } else {
          Serial1.print(otaCmd);
        }
        if (doEsp) {
          if (doEs3) delay(300);
          flashSelfOTA(otaEsp32.url);
        }
      } else if (uartCmdBuf == "CMD|OTA|INSTALL_RFID") {
        flashFromInternal();
      } else if (uartCmdBuf == "CMD|OTA|DELETE_RFID") {
        if (ffatReady && FFat.exists(LOCAL_OTA_FILE)) FFat.remove(LOCAL_OTA_FILE);
        prefs.putString("ota_saved_ver", "");
        if (lcdMutex != NULL && xSemaphoreTake(lcdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
          Serial1.println("OTA|SAVED|esp32|");
          xSemaphoreGive(lcdMutex);
        } else {
          Serial1.println("OTA|SAVED|esp32|");
        }
        lcdShowMessage("Da xoa FW tam", "Bo nho RFID sach", 2500);
      }
      uartCmdBuf = "";
    } else if (c != '\r') {
      if (uartCmdBuf.length() < 128) uartCmdBuf += c;
      else uartCmdBuf = "";
    }
  }
  if (digitalRead(BOOT_PIN) == LOW) {
    if (bootPressStart == 0) {
      bootPressStart = millis();
      bootButtonWasPressed = true;
    } else if (bootButtonWasPressed && (millis() - bootPressStart > 3000) && !inSetupMode) {
      bootButtonWasPressed = false;
      lcdShowMessage("Che Do Cai Dat", "ESP32-S3 Setup", 5000);
      stopOfflinePortal();      
      startSetupMode();
    }
  } else {
    if (bootPressStart != 0 && bootButtonWasPressed) {
      unsigned long pressDuration = millis() - bootPressStart;
      if (pressDuration > 50 && pressDuration < 1000 && !inSetupMode) {
        isOfflineMode = !isOfflineMode;
        if (isOfflineMode) {
          lcdShowMessage("MODE: M1", "Che do Offline", 2500);
          Serial.println("\n[!] BOOT: Chuyen sang che do M1 (OFFLINE)");
          WiFi.disconnect(true);
        } else {
          lcdShowMessage("MODE: M2", "Che do Online", 2500);
          Serial.println("\n[!] BOOT: Chuyen sang che do M2 (ONLINE)");
          WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
          lastWifiRetry = millis();
        }
      }
    }
    bootButtonWasPressed = false;
    bootPressStart = 0;
  }
  if (inSetupMode) {
    dnsServer.processNextRequest(); 
    server.handleClient();
    static unsigned long lastSetupPing = 0;
    if (millis() - lastSetupPing > 3000) {
      lastSetupPing = millis();
      Serial1.println("SETUP|START");
    }
    if (millis() % 1000 < 500) safeNeoPixelWrite(0, 0, 255); else safeNeoPixelWrite(0, 0, 0);
    return;
  }
  if (!isOfflineMode && savedSSID != "" && WiFi.status() != WL_CONNECTED) {
    if (millis() - lastWifiRetry > 15000) {
      lastWifiRetry = millis();
      Serial.println("\n[!] Dang thu ket noi lai Wi-Fi: " + savedSSID);
      WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
    }
  }
  if (!isOfflineMode && WiFi.status() == WL_CONNECTED && !onlineInitialized) {
    initOnlineServices();
  }
  bool effectiveOffline = isOfflineMode || (WiFi.status() != WL_CONNECTED);
  if (!effectiveOffline) {
    if (offlinePortalActive) stopOfflinePortal();
    if (wasOffline) { 
       wasOffline = false;
       syncOfflineData();
       downloadMembersToSD();
    }
  } else {
    wasOffline = true;
    if (!offlinePortalActive) startOfflinePortal();
    dnsServer.processNextRequest();
    server.handleClient();
    if (millis() % 2000 < 100) safeNeoPixelWrite(255, 150, 0); else safeNeoPixelWrite(0, 0, 0); 
  }
  static unsigned long lastMemberSync = 0;
  if (!effectiveOffline && signupOK) {
      if (millis() - lastMemberSync > 180000 || lastMemberSync == 0) {
          lastMemberSync = millis();
          downloadMembersToSD();
      }
  }
  time_t now; time(&now);
  if (!effectiveOffline) {
    if (millis() - lastCheckTime > 15000) {
      lastCheckTime = millis();
      if (Firebase.ready() && signupOK) {
        Firebase.RTDB.setInt(&fbdo, "/Devices/" + deviceID + "/lastPing", now);
        if (Firebase.RTDB.getInt(&fbdo, "/Command/mode")) currentMode = fbdo.intData();
        if (Firebase.RTDB.getJSON(&fbdo, "/Devices/" + deviceID)) {
          FirebaseJson &devNode = fbdo.jsonObject();
          FirebaseJsonData dRes;
          if (devNode.get(dRes, "modules/rfid") && dRes.success) rfidEnabled = dRes.boolValue;
          if (devNode.get(dRes, "modules/led") && dRes.success) ledEnabled = dRes.boolValue;
          if (devNode.get(dRes, "Command/action") && dRes.success) {
            String action = dRes.stringValue;
            if (action == "update_info") {
              if (devNode.get(dRes, "Command/new_name") && dRes.success && dRes.stringValue != "") {
                prefs.putString("name", dRes.stringValue);
                saveConfigToSD();
                Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/Command/action", "none");
                ESP.restart();
              }
            }
            else if (action == "connect_wifi") {
              String nSsid = "", nPass = "";
              if (devNode.get(dRes, "Command/ssid") && dRes.success) nSsid = dRes.stringValue;
              if (devNode.get(dRes, "Command/pass") && dRes.success) nPass = dRes.stringValue;
              if (nSsid != "") {
                Serial.println("\n[!] Dang kiem tra Wi-Fi moi: " + nSsid);
                WiFi.disconnect();
                delay(100);
                WiFi.begin(nSsid.c_str(), nPass.c_str());
                int attempts = 0;
                bool connectSuccess = false;
                while (attempts < 20) {
                  if (WiFi.status() == WL_CONNECTED) { connectSuccess = true; break; }
                  delay(500); Serial.print(".");
                  attempts++;
                }
                if (connectSuccess) {
                  prefs.putString("ssid", nSsid);
                  prefs.putString("pass", nPass);
                  saveConfigToSD();
                  savedSSID = nSsid;
                	savedPASS = nPass;
                	sendWifiToES3();
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/ip", WiFi.localIP().toString());
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/ssid", WiFi.SSID());
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/Command/action", "none");
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/Command/wifi_status", "success");
                } else {
                  WiFi.disconnect();
                  delay(100);
                  WiFi.begin(savedSSID.c_str(), savedPASS.c_str());
                  unsigned long rWait = millis();
                  while (WiFi.status() != WL_CONNECTED && millis() - rWait < 10000) { delay(500); Serial.print("."); }
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/Command/action", "none");
                  Firebase.RTDB.setString(&fbdo, "/Devices/" + deviceID + "/Command/wifi_status", "fail");
                }
              }
            }
            else if (action == "delete") {
              Firebase.RTDB.deleteNode(&fbdo, "/Devices/" + deviceID);
              SD_MMC.remove(CONFIG_BACKUP_FILE);
              prefs.clear();
              prefs.putBool("deleted", true);
              ESP.restart();
            }
          }
        }
        fetchOtaFromFirebase(false);
        delay(15);
      }
    }
  }
if (!effectiveOffline) {
    if (currentMode == 1) safeNeoPixelWrite(0, 255, 0); else safeNeoPixelWrite(255, 0, 0); 
  } 
  if (rfidEnabled) {
    if (!mfrc522.PICC_IsNewCardPresent() || !mfrc522.PICC_ReadCardSerial()) return;
    String uid = "";
    for (byte i = 0; i < mfrc522.uid.size; i++) {
      uid += String(mfrc522.uid.uidByte[i] < 0x10 ? "0" : ""); uid += String(mfrc522.uid.uidByte[i], HEX);
    }
    uid.toUpperCase();
    if (uid == lastScannedUID && (millis() - lastScanTime < 5000)) { mfrc522.PICC_HaltA(); return; }
    lastScannedUID = uid; lastScanTime = millis();
    struct tm timeinfo; 
    if (!getLocalTime(&timeinfo, 10)) return; 
    char timeStringBuff[20]; strftime(timeStringBuff, sizeof(timeStringBuff), "%Y-%m-%d %H:%M:%S", &timeinfo);
    String timestamp = String(timeStringBuff);
    if (effectiveOffline) {
      String memberName = "", activeStart = "07:00", activeEnd = "17:00";
      String today = timestamp.substring(0, 10);
      if (getMemberShiftOffline(uid, today, memberName, activeStart, activeEnd)) {
          String lastSt = getLastStatusOffline(uid);
          String currentStatus = (lastSt == "Vào") ? "Ra" : "Vào";
          int curMin = timeToMinutes(timestamp.substring(11, 16));
          int startMin = timeToMinutes(activeStart);
          int endMin = timeToMinutes(activeEnd);
          String eval = "Đúng giờ";
          String lcdStatus = "Dung gio";
          int regIdx = findOffReg(uid, today);
          if (currentStatus == "Vào") {
              if (regIdx != -1 && offRegs[regIdx].isEarlyExit && offRegs[regIdx].exited) {
                  int supRetIdx = findValidOffSup(uid, "return", (long)now);
                  if (supRetIdx != -1) {
                      eval = "Trở lại (Hỗ trợ)"; lcdStatus = "Tro lai";
                      offSups[supRetIdx].used = true;
                      offRegs[regIdx].returned = true;
                  } else if (!offRegs[regIdx].willReturn || offRegs[regIdx].returned || curMin > endMin - 15) {
                      lcdShowMessage("Het han vao lai!", "Lien he Ho tro", 3000);
                      playWrongMelody();
                      for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                      mfrc522.PICC_HaltA(); return;
                  } else {
                      eval = "Trở lại"; lcdStatus = "Tro lai";
                      offRegs[regIdx].returned = true;
                  }
              }
              else if (hasCompletedShiftTodayOffline(uid, today)) {
                  lcdShowMessage("Da het luot ca!", "Khong the vao", 3000);
                	speakTextOnES3("Đã hết lượt quét trong ca");
                  playWrongMelody();
                  for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                  mfrc522.PICC_HaltA(); return;
              }
              else if (curMin > startMin + 30) {
                  int supLateIdx = findValidOffSup(uid, "late", (long)now);
                  if (supLateIdx != -1) {
                      eval = "Đi trễ (Hỗ trợ)"; lcdStatus = "Vao tre";
                      offSups[supLateIdx].used = true;
                  } else {
                      lcdShowMessage("Tre qua 30 phut!", "Lien he Ho tro", 3000);
                    	speakTextOnES3("Đi trễ quá 30 phút vui lòng liên hệ hỗ trợ");
                      playWrongMelody();
                      for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                      mfrc522.PICC_HaltA(); return;
                  }
              }
              else if (curMin < startMin - 60) {
                  int supEarlyIdx = findValidOffSup(uid, "early", (long)now);
                  if (supEarlyIdx != -1) {
                      eval = "Vào sớm (Hỗ trợ)"; lcdStatus = "Vao som";
                      offSups[supEarlyIdx].used = true;
                  } else if (regIdx != -1 && !offRegs[regIdx].isEarlyExit && (long)now <= offRegs[regIdx].expiresAt) {
                      eval = "Vào sớm"; lcdStatus = "Vao som";
                      offRegs[regIdx].expiresAt = 0; // Đã dùng
                  } else {
                      lcdShowMessage("Vao qua som!", "Lien he Ho tro", 3000);
                    	speakTextOnES3("Vào quá sớm vui lòng liên hệ hỗ trợ");
                      playWrongMelody();
                      for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                      mfrc522.PICC_HaltA(); return;
                  }
              }
              else if (curMin > startMin) { eval = "Đi trễ"; lcdStatus = "Vao tre"; }
              else if (curMin < startMin) { eval = "Vào sớm"; lcdStatus = "Vao som"; }
          } else {
              if (curMin < endMin) {
                  if (regIdx == -1 || !offRegs[regIdx].isEarlyExit || offRegs[regIdx].exited || (long)now > offRegs[regIdx].expiresAt) {
                      lcdShowMessage("Chua DK ra som", "hoac qua 15p!", 3000);
                      playWrongMelody();
                      for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                      mfrc522.PICC_HaltA(); return;
                  }
                  eval = "Về sớm"; lcdStatus = "Ve som";
                  offRegs[regIdx].exited = true;
              } else if (curMin <= endMin + 30) {
                  eval = "Đúng giờ"; lcdStatus = "Dung gio";
              } else {
                  eval = "Tăng ca"; lcdStatus = "Tang ca";
              }
          }
          updateRecentScans(uid, currentStatus, timestamp);
          saveScanOffline(uid, currentStatus, eval, timestamp);
          lcdShowMessage(lcdStatus, removeVietnameseAccents(memberName), 3000);
            speakScanOnES3(currentStatus, eval, memberName);
          playSuccessMelody();
          safeNeoPixelWrite(0, 255, 0); delay(500);
      } else {
          lcdShowMessage("The khong hop le", "", 3000);
        	speakTextOnES3("Thẻ không hợp lệ");
          playWrongMelody();
          for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
      }
    }
     else {
      if (Firebase.ready() && signupOK) {
        if (currentMode == 1) {
          Firebase.RTDB.setString(&fbdo, "/Command/new_uid", uid);
          Firebase.RTDB.setInt(&fbdo, "/Command/mode", 0); currentMode = 0;
          lcdShowMessage("Da them the moi", uid, 3000);
          playSuccessMelody(); 
          for(int i = 0; i < 3; i++) { safeNeoPixelWrite(0,0,0); delay(200); safeNeoPixelWrite(0,255,0); delay(200); }
        } else {
          if (Firebase.RTDB.getJSON(&fbdo, "/Members/" + uid)) {
              FirebaseJson &jsonNode = fbdo.jsonObject(); FirebaseJsonData result;
              jsonNode.get(result, "name");
              if (!result.success) { 
                  lcdShowMessage("The khong hop le", "", 3000);
                	speakTextOnES3("Thẻ không hợp lệ");
                  playWrongMelody(); 
                  for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                  return;
              }
              String memberName = result.stringValue;
              String currentStatus = "Vào";
              jsonNode.get(result, "lastStatus"); if (result.success && result.stringValue == "Vào") currentStatus = "Ra";
              String activeStart = "07:00", activeEnd = "17:00", p_start = "", p_end = "";
              jsonNode.get(result, "p_start"); if (result.success) p_start = result.stringValue;
              jsonNode.get(result, "p_end"); if (result.success) p_end = result.stringValue;
              if (p_start != "") { activeStart = p_start; activeEnd = p_end; }
              String today = timestamp.substring(0, 10);
              jsonNode.get(result, "tempShifts");
              if (result.success) {
                  FirebaseJson tsJson; tsJson.setJsonData(result.stringValue);
                  size_t len = tsJson.iteratorBegin();
                  for (size_t i = 0; i < len; i++) {
                      int type; String key, val; tsJson.iteratorGet(i, type, key, val);
                      FirebaseJson item; item.setJsonData(val); FirebaseJsonData itemData;
                      item.get(itemData, "s_from"); String s_from = itemData.stringValue;
                      item.get(itemData, "s_to"); String s_to = itemData.stringValue;
                      if (today >= s_from && today <= s_to) {
                          item.get(itemData, "s_start"); activeStart = itemData.stringValue;
                          item.get(itemData, "s_end"); activeEnd = itemData.stringValue;
                          break;
                      }
                  }
                  tsJson.iteratorEnd();
              }
              String currentTime = timestamp.substring(11, 16);
              int curMin = timeToMinutes(currentTime);
              int startMin = timeToMinutes(activeStart);
              int endMin = timeToMinutes(activeEnd);
              String eval = "Đúng giờ";
              String exitReason = "";
              String supType = "";
              long supExpires = 0;
              bool supUsed = true;
              if (jsonNode.get(result, "supportOverride/type") && result.success) supType = result.stringValue;
              if (jsonNode.get(result, "supportOverride/expiresAt") && result.success) {
  							supExpires = normalizeEpochSec(result.doubleValue);
							}
              if (jsonNode.get(result, "supportOverride/used") && result.success) supUsed = result.boolValue;
              bool hasValidSupport = (!supUsed && supExpires > 0 && now <= supExpires);
              String lastShiftDate = "";
              if (jsonNode.get(result, "lastShiftDate") && result.success) lastShiftDate = result.stringValue;
              if (currentStatus == "Vào") {
                  String exDate = "";
                  bool exExited = false, exWillReturn = false, exReturned = false;
                  if (jsonNode.get(result, "earlyExit/date") && result.success) exDate = result.stringValue;
                  if (jsonNode.get(result, "earlyExit/exited") && result.success) exExited = result.boolValue;
                  if (jsonNode.get(result, "earlyExit/willReturn") && result.success) exWillReturn = result.boolValue;
                  if (jsonNode.get(result, "earlyExit/returned") && result.success) exReturned = result.boolValue;
                  if (exDate == today && exExited) {
                      if (hasValidSupport && supType == "return") {
                          eval = "Trở lại (Hỗ trợ)";
                          Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/supportOverride/used", true);
                        	Firebase.RTDB.setInt(&fbdo, "/Members/" + uid + "/supportOverride/expiresAt", 0);
                          Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/earlyExit/returned", true);
                      } else if (!exWillReturn || exReturned) {
                          lcdShowMessage("Khong the vao!", "Lien he Ho tro", 3000);
                        	speakTextOnES3("Không thể vào lại ca vui lòng liên hệ hỗ trợ");
                          playWrongMelody();
                          for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                          mfrc522.PICC_HaltA(); return;
                      } else {
                          eval = "Trở lại";
                          Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/earlyExit/returned", true);
                      }
                  }
                  else if (lastShiftDate == today) {
                      lcdShowMessage("Da het luot ca!", "Chi 1 lan/ca", 3000);
                    	speakTextOnES3("Đã hết lượt quét trong ca");
                      playWrongMelody();
                      for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                      mfrc522.PICC_HaltA(); return;
                                              }
                                              else {
                                                  if (curMin < startMin - 60) {
                                                      if (hasValidSupport && supType == "early") {
                              eval = "Vào sớm (Hỗ trợ)";
                              Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/supportOverride/used", true);
                              Firebase.RTDB.setInt(&fbdo, "/Members/" + uid + "/supportOverride/expiresAt", 0); // <-- Thêm ở đây
                            } else {
                              String eeDate = ""; bool isApproved = false, isUsed = true; long approvedAt = 0;
                              if (jsonNode.get(result, "earlyEntry/date") && result.success) eeDate = result.stringValue;
                              if (jsonNode.get(result, "earlyEntry/approved") && result.success) isApproved = result.boolValue;
                              if (jsonNode.get(result, "earlyEntry/used") && result.success) isUsed = result.boolValue;
                              if (jsonNode.get(result, "earlyEntry/approvedAt") && result.success) {
  															approvedAt = normalizeEpochSec(result.doubleValue);
															}
															if (eeDate != today || !isApproved || isUsed || approvedAt <= 0 || (now - approvedAt > 900)) {
 	 															lcdShowMessage("Vao qua som!", "Lien he Ho tro", 3000);
  															speakTextOnES3("Vào quá sớm vui lòng liên hệ hỗ trợ");
  															playWrongMelody();
  														for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
  															mfrc522.PICC_HaltA(); return;
															} else {
  															eval = "Vào sớm";
  															Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/earlyEntry/used", true);
  															Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/earlyEntry/approved", false);
  															Firebase.RTDB.setInt(&fbdo, "/Members/" + uid + "/earlyEntry/approvedAt", 0);
															}
                          }
                      } else if (curMin > startMin + 30) {
                          if (hasValidSupport && supType == "late") {
                              eval = "Đi trễ (Hỗ trợ)";
                              Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/supportOverride/used", true);
                            Firebase.RTDB.setInt(&fbdo, "/Members/" + uid + "/supportOverride/expiresAt", 0); // <-- Thêm ở đây
                          } else {
                              lcdShowMessage("Tre qua 30 phut!", "Lien he Ho tro", 3000);
                            	speakTextOnES3("Đi trễ quá 30 phút vui lòng liên hệ hỗ trợ");
                              playWrongMelody();
                              for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                              mfrc522.PICC_HaltA(); return;
                          }
                      } else if (curMin > startMin) {
                          eval = "Đi trễ";
                      } else {
                          eval = "Đúng giờ";
                      }
                  }
              } 
              else if (currentStatus == "Ra") {
                  if (curMin < endMin) {
                      String exDate = "";
                  bool exExited = false;
                  if (jsonNode.get(result, "earlyExit/date") && result.success) exDate = result.stringValue;
                  if (jsonNode.get(result, "earlyExit/exited") && result.success) exExited = result.boolValue;
                  if (jsonNode.get(result, "earlyExit/reason") && result.success) exitReason = result.stringValue;
                  if (exDate != today || exExited) {
                    lcdShowMessage("Chua dang ky", "ra som!", 3000);
                    speakTextOnES3("Chưa đăng ký ra sớm");
                    playWrongMelody();
                    for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
                    mfrc522.PICC_HaltA();
                    return;
                  }
                      eval = "Về sớm";
                      Firebase.RTDB.setBool(&fbdo, "/Members/" + uid + "/earlyExit/exited", true);
                  } else if (curMin <= endMin + 30) {
                      eval = "Đúng giờ";
                  } else if (curMin <= endMin + 480) {
                      bool hasOTReg = (jsonNode.get(result, "otRegistrations/" + today + "/hours") && result.success);
                      if (hasOTReg) {
                          float regOT = result.floatValue;
                          if (regOT > 4.0) regOT = 4.0;
                          float actualOT = (curMin - endMin) / 60.0;
                          int cappedOutMin = endMin + (int)round(regOT * 60.0);
                          if (curMin < cappedOutMin) cappedOutMin = curMin;
                          char outBuf[6];
                          snprintf(outBuf, sizeof(outBuf), "%02d:%02d", (cappedOutMin / 60) % 24, cappedOutMin % 60);
                          timestamp = today + " " + String(outBuf) + ":00";
                          if (actualOT > regOT && regOT < 4.0) {
                              float extraOT = actualOT - regOT;
                              if (regOT + extraOT > 4.0) extraOT = 4.0 - regOT;
                              eval = "Tăng ca: " + String(regOT, 2) + "h (Chờ duyệt thêm " + String(extraOT, 2) + "h)";
                              FirebaseJson otJson;
                              otJson.set("uid", uid);
                              otJson.set("name", memberName);
                              otJson.set("time", today + " " + currentTime + ":00");
                              otJson.set("shiftEnd", activeEnd);
                              otJson.set("regHours", String(regOT, 2));
                              otJson.set("otHours", String(extraOT, 2));
                              otJson.set("attKey", String(now));
                              otJson.set("status", "pending");
                              Firebase.RTDB.setJSON(&fbdo, "/OvertimeRequests/" + uid + "_" + String(now), &otJson);
                          } else {
                              float finalOT = min(actualOT, regOT);
                              eval = "Tăng ca: " + String(finalOT, 2) + "h";
                          }
                      } else {
                          timestamp = today + " " + activeEnd + ":00";
                          eval = "Hết ca (Chờ xem xét)";
                          FirebaseJson revJson;
                          revJson.set("date", today);
                          revJson.set("shiftEnd", activeEnd);
                          revJson.set("attKey", String(now));
                          revJson.set("createdAt", (long)now);
                          revJson.set("status", "pending");
                          Firebase.RTDB.setJSON(&fbdo, "/Members/" + uid + "/pendingReviews/" + today, &revJson);
                      }
                  } else {
                      timestamp = today + " " + activeEnd + ":00";
                      eval = "Đúng giờ (Quá 8h)";
                  }
              }
              Firebase.RTDB.setString(&fbdo, "/Members/" + uid + "/lastStatus", currentStatus);
              if (currentStatus == "Ra") Firebase.RTDB.setString(&fbdo, "/Members/" + uid + "/lastShiftDate", today);
              String saveStatus = currentStatus + " (" + eval + ")";
              FirebaseJson jsonLog; 
              jsonLog.set("time", timestamp); 
              jsonLog.set("status", saveStatus);
              if (exitReason != "") jsonLog.set("reason", exitReason);
              Firebase.RTDB.setJSON(&fbdo, "/Members/" + uid + "/Attendance/" + String(now), &jsonLog);
              updateRecentScans(uid, currentStatus, timestamp);
              String lcdStatus = "Dung gio";
              if (eval.startsWith("Vào sớm")) lcdStatus = "Vao som";
              else if (eval.startsWith("Đi trễ")) lcdStatus = "Vao tre";
              else if (eval.startsWith("Về sớm")) lcdStatus = "Ve som";
              else if (eval.startsWith("Trở lại")) lcdStatus = "Tro lai";
              else if (eval.startsWith("Tăng ca")) lcdStatus = "Tang ca";
              else if (eval.startsWith("Hết ca")) lcdStatus = "Cho xem xet";
              lcdShowMessage(lcdStatus, removeVietnameseAccents(memberName), 3000);
                speakScanOnES3(currentStatus, eval, memberName);
              playSuccessMelody(); 
              safeNeoPixelWrite(0, 255, 0); delay(500);
          } else {
              lcdShowMessage("The khong hop le", "", 3000);
            	speakTextOnES3("Thẻ không hợp lệ");
              playWrongMelody(); 
              for(int i = 0; i < 4; i++) { safeNeoPixelWrite(0,0,255); delay(150); safeNeoPixelWrite(0,0,0); delay(150); }
          }
        }
      }
    }
    mfrc522.PICC_HaltA(); 
  }
}