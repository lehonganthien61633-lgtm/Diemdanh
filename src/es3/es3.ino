#include <FS.h>
#include "SD_MMC.h"
#include <FFat.h>
#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <Preferences.h>
#include "Audio.h"

#define SD_CLK_PIN 38
#define SD_CMD_PIN 40
#define SD_D0_PIN  39

const char* LOGO_URL  = "https://raw.githubusercontent.com/lehonganthien61633-lgtm/Diemdanh/main/Logo1.png";
const char* LOGO_PATH = "/Logo1.png";

bool sdReady = false;
bool logoScreenActive = false;
bool logoDownloadTried = false;
unsigned long bootLogoUntil = 0;
#define ES3_FW_VERSION "27.0.2"
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel_instance;
  lgfx::Bus_SPI       _bus_instance;
  lgfx::Light_PWM     _light_instance;
  lgfx::Touch_FT5x06  _touch_instance;

public:
  LGFX(void) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = 40000000;
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = 12;
      cfg.pin_mosi    = 11;
      cfg.pin_miso    = 13;
      cfg.pin_dc      = 46;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs       = 10;
      cfg.pin_rst      = -1;
      cfg.pin_busy     = -1;
      cfg.panel_width  = 240;
      cfg.panel_height = 320;
      cfg.offset_x     = 0;
      cfg.offset_y     = 0;
      cfg.invert       = false;
      cfg.rgb_order    = false;
      _panel_instance.config(cfg);
    }
    {
      auto cfg = _light_instance.config();
      cfg.pin_bl      = 45;
      cfg.invert      = false;
      cfg.freq        = 44100;
      cfg.pwm_channel = 7;
      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);
    }
    {
      auto cfg = _touch_instance.config();
      cfg.x_min           = 0;
      cfg.x_max           = 239;
      cfg.y_min           = 0;
      cfg.y_max           = 319;
      cfg.pin_int         = 17;
      cfg.pin_rst         = 18;
      cfg.bus_shared      = false;
      cfg.offset_rotation = 2;
      cfg.i2c_port        = 0;
      cfg.i2c_addr        = 0x38;
      cfg.pin_sda         = 16;
      cfg.pin_scl         = 15;
      cfg.freq            = 400000;
      _touch_instance.config(cfg);
      _panel_instance.setTouch(&_touch_instance);
    }
    setPanel(&_panel_instance);
  }
};
LGFX tft;
#define RX_PIN 44
#define TX_PIN 43
#define ES8311_ADDR  0x18
#define AUDIO_PA_PIN 1
#define AUDIO_PA_ON  LOW
#define AUDIO_PA_OFF HIGH
#define I2S_MCLK     4
#define I2S_BCLK     5
#define I2S_LRCK     7
#define I2S_DOUT     8

Audio audio;
bool isSpeaking = false;
unsigned long speakStartMs = 0;
unsigned long speakEndAt = 0;

uint8_t audioVolume = 18; 
uint8_t lastNonZeroVol = 18;
bool volDirty = false;

String ttsWifiSsid = "";
String ttsWifiPass = "";
unsigned long lastTtsWifiRetry = 0;

#define COL_BG          0x0884
#define COL_CARD        0x10E6
#define COL_BORDER      0x2189
#define COL_HEADER      0x08C5
#define COL_CYAN        0x05BA
#define COL_TEXT_MAIN   0xF7BE
#define COL_TEXT_MUTED  0x9517
#define COL_KEY         0x1948
#define COL_KEY_SPEC    0x29CA

#define COL_OK          0x15D0
#define COL_OK_DARK     0x09C7
#define COL_ERR         0xEA28
#define COL_ERR_DARK    0x3882
#define COL_SYS         0x3C1F
#define COL_SYS_DARK    0x0929
#define COL_WARN        0xFBE0

enum UiState {
  UI_CLOCK,
  UI_VOLUME_SHADE,
  UI_WIFI_LIST,
  UI_KB_WIFI,
  UI_KB_ADMIN,
  UI_WAITING,
  UI_SETTINGS_MENU,
  UI_DEV_INFO,
  UI_WIFI_MENU,
  UI_SW_UPDATE
};

UiState uiState = UI_CLOCK;
#define BAT_ADC_PIN   9
#define BAT_DIVIDER   2.0f
#define DIM_AFTER_MS  20000

extern Preferences es3Prefs;

float batVolt = 4.00f;
float batVMax = 4.18f; 
float batVMin = 3.35f;
int   batPercent = 100;
bool  isChargingMode = true;
bool  isScreenDimmed = false;
unsigned long lastActivityMs = 0;
unsigned long lastBatReadMs  = 0;
unsigned long lastCalSaveMs  = 0;

int lipoNormToPercent(float v) {
  float span = batVMax - batVMin;
  if (span < 0.40f) span = 0.83f; 
  float norm = (v - batVMin) / span; 
  if (norm <= 0.0f) return 0;
  if (norm >= 1.0f) return 100;

  static const float nTable[] = { 0.00f, 0.22f, 0.36f, 0.45f, 0.51f, 0.57f, 0.63f, 0.70f, 0.80f, 0.91f, 1.00f };
  static const int   pTable[] = {     0,    10,    20,    30,    40,    50,    60,    70,    80,    90,   100 };
  const int n = sizeof(nTable) / sizeof(nTable[0]);
  for (int i = 0; i < n - 1; i++) {
    if (norm <= nTable[i + 1]) {
      float r = (norm - nTable[i]) / (nTable[i + 1] - nTable[i]);
      return pTable[i] + (int)roundf(r * (pTable[i + 1] - pTable[i]));
    }
  }
  return 100;
}

void wakeScreen() {
  lastActivityMs = millis();
  if (isScreenDimmed) {
    isScreenDimmed = false;
    tft.setBrightness(isChargingMode ? 255 : 185);
  }
}

void updateBacklightPower() {
  if (isChargingMode || uiState == UI_WAITING || uiState == UI_VOLUME_SHADE) {
    if (isScreenDimmed) {
      isScreenDimmed = false;
      tft.setBrightness(255);
    }
    return;
  }
  if (!isScreenDimmed && (millis() - lastActivityMs > DIM_AFTER_MS)) {
    isScreenDimmed = true;
    tft.setBrightness(35);
  }
}

void updateBatteryStatus(bool force = false) {
  if (!force && millis() - lastBatReadMs < 4000) return;
  lastBatReadMs = millis();

  uint32_t sumMv = 0, minMv = 99999, maxMv = 0;
  for (int i = 0; i < 16; i++) {
    uint32_t mv = analogReadMilliVolts(BAT_ADC_PIN);
    sumMv += mv;
    if (mv < minMv) minMv = mv;
    if (mv > maxMv) maxMv = mv;
  }
  float vRaw = ((sumMv - minMv - maxMv) / 14.0f) * BAT_DIVIDER / 1000.0f;

  if (!isChargingMode) {
    if (!isScreenDimmed) vRaw += 0.03f;
    if (isSpeaking)      vRaw += 0.04f;
  }

  batVolt = force ? vRaw : (batVolt * 0.88f + vRaw * 0.12f);

  bool calChanged = false;
  if (isChargingMode && batVolt > batVMax && batVolt < 4.35f) {
    batVMax = batVMax * 0.8f + batVolt * 0.2f;
    calChanged = true;
  } else if (!isChargingMode && batVolt < batVMin && batVolt > 2.90f) {
    batVMin = batVMin * 0.8f + batVolt * 0.2f;
    calChanged = true;
  }

  if (calChanged && (millis() - lastCalSaveMs > 60000)) {
    lastCalSaveMs = millis();
    es3Prefs.putFloat("bat_vmax", batVMax);
    es3Prefs.putFloat("bat_vmin", batVMin);
  }

  int targetPct = lipoNormToPercent(batVolt);

  if (force) {
    batPercent = targetPct;
  } else if (isChargingMode) {
    if (targetPct > batPercent) batPercent++;
  } else {
    if (targetPct < batPercent) batPercent--;
  }
}

String rxBuf = "";
bool showingMsg = false;
unsigned long msgClearAt = 0;
unsigned long lastPacketAt = 0;
bool linkLostShown = false;
unsigned long linkLostAt = 0;

String lastDate = "", lastTime = "", lastMode = "";

bool btnTouching = false;
bool btnLongTriggered = false;
unsigned long btnTouchStart = 0;

bool topGestureActive = false;
bool topSwipeTriggered = false;
uint16_t topStartX = 0, topStartY = 0;

bool shadeWaitRelease = false;
bool shadeTouching = false;
bool shadeDraggingSlider = false;
uint16_t shadeStartY = 0;

#define MAX_WIFIS 5
String wifiSsids[MAX_WIFIS];
bool wifiSecure[MAX_WIFIS];
int wifiCount = 0;
String selectedSsid = "";

String kbText = "";
int kbMode = 0;
bool kbWasTouched = false;
unsigned long lastTouchMs = 0;

String devNameStr = "Dang tai...";
String devIdStr   = "-";
String devSsidStr = "-";
String devIpStr   = "-";
String devMacStr  = "-";
String devFwStr   = "-";
String devSdStr   = "-";

int  infoTab = 0;          
int  otaTab  = 0;    
bool wifiChangeMode = false;

Preferences es3Prefs;
bool es3FfatReady = false;
const char* ES3_OTA_FILE = "/fw_pending.bin";
String es3SavedVer  = "";
String rfidSavedVer = "";

bool otaHasUpdate   = false;
bool otaRfidPending = false;
bool otaEs3Pending  = false;
String otaRfidVer   = "", otaEs3Ver  = "";
String otaRfidSize  = "Chua ro", otaEs3Size = "Chua ro";
unsigned long otaRfidSizeBytes = 0, otaEs3SizeBytes = 0;
bool otaChecking = false;
unsigned long otaCheckStartMs = 0;

String getEs3FlashStr() {
  if (!es3FfatReady) return "Khong co FFat";
  float usedMB  = FFat.usedBytes() / 1048576.0f;
  float totalMB = FFat.totalBytes() / 1048576.0f;
  return String(usedMB, 2) + "/" + String(totalMB, 1) + " MB";
}
String getEs3SdStr() {
  if (!sdReady || SD_MMC.cardType() == CARD_NONE) return "Khong nhan SD!";
  uint64_t totalB = SD_MMC.totalBytes();
  uint64_t usedB  = SD_MMC.usedBytes();
  if (totalB >= 1073741824ULL) {
    return String(usedB / 1073741824.0f, 2) + "/" + String(totalB / 1073741824.0f, 1) + " GB";
  }
  return String(usedB / 1048576.0f, 1) + "/" + String(totalB / 1048576.0f, 1) + " MB";
}
const char* kbRow0[3] = { "qwertyuiop", "QWERTYUIOP", "1234567890" };
const char* kbRow1[3] = { "asdfghjkl",  "ASDFGHJKL",  "@#$%&*-_+"  };
const char* kbRow2[3] = { "zxcvbnm",    "ZXCVBNM",    "!?.,/:="    };
bool es8311Ok = false;

bool es8311WriteReg(uint8_t reg, uint8_t val) {
  uint8_t buf[2] = { reg, val };
  return lgfx::i2c::transactionWrite(0, ES8311_ADDR, buf, 2, 100000).has_value();
}

void initES8311() {
  pinMode(AUDIO_PA_PIN, OUTPUT);
	digitalWrite(AUDIO_PA_PIN, AUDIO_PA_OFF);
  es8311Ok = es8311WriteReg(0x00, 0x1F); 
  delay(20);
  es8311WriteReg(0x45, 0x00);
  es8311WriteReg(0x01, 0x30);
  es8311WriteReg(0x02, 0x00); 
  es8311WriteReg(0x03, 0x10); 
  es8311WriteReg(0x04, 0x10); 
  es8311WriteReg(0x05, 0x00);
  es8311WriteReg(0x0B, 0x00);
  es8311WriteReg(0x0C, 0x00);
  es8311WriteReg(0x10, 0x1F);
  es8311WriteReg(0x11, 0x7F);
  es8311WriteReg(0x00, 0x80);
  es8311WriteReg(0x01, 0x3F); 
  es8311WriteReg(0x06, 0x03);
  es8311WriteReg(0x07, 0x00);
  es8311WriteReg(0x08, 0xFF);
  es8311WriteReg(0x09, 0x0C);
  es8311WriteReg(0x0A, 0x0C);
  es8311WriteReg(0x0D, 0x01);
  es8311WriteReg(0x0E, 0x02); 
  es8311WriteReg(0x12, 0x00); 
  es8311WriteReg(0x13, 0x10); 
  es8311WriteReg(0x14, 0x1A);
  es8311WriteReg(0x12, 0x00);
  es8311WriteReg(0x31, 0x00); 
  es8311WriteReg(0x32, 0xE0); 
  es8311WriteReg(0x37, 0x08); 
  es8311WriteReg(0x44, 0x08);
  es8311WriteReg(0x44, 0x58); 
}

void stopSpeakingNow() {
  if (isSpeaking || audio.isRunning()) {
    audio.stopSong();
  }
  isSpeaking = false;
  speakEndAt = 0;
	digitalWrite(AUDIO_PA_PIN, AUDIO_PA_OFF);}

void applyAudioVolume(uint8_t v, bool markDirty = true) {
  if (v > 21) v = 21;
  audioVolume = v;
  if (v > 0) lastNonZeroVol = v;
  audio.setVolume(audioVolume);
  if (audioVolume == 0) {
    stopSpeakingNow();
  }
  if (markDirty) volDirty = true;
}

void persistVolumeIfNeeded() {
  if (volDirty) {
    volDirty = false;
    es3Prefs.putUChar("vol", audioVolume);
  }
}

void startTtsWiFiNonBlocking() {
  if (ttsWifiSsid == "") return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ttsWifiSsid) return;
  if (WiFi.status() == WL_CONNECTED) WiFi.disconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.begin(ttsWifiSsid.c_str(), ttsWifiPass.c_str());
  lastTtsWifiRetry = millis();
}
String getTtsCachePath(const String& text) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < text.length(); i++) {
    h ^= (uint8_t)text[i];
    h *= 16777619u;
  }
  char buf[24];
  snprintf(buf, sizeof(buf), "/tts/%08lx.mp3", (unsigned long)h);
  return String(buf);
}

String urlEncodeTTS(const String& str) {
  String out = "";
  const char* hex = "0123456789ABCDEF";
  for (size_t i = 0; i < str.length(); i++) {
    uint8_t c = (uint8_t)str[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else if (c == ' ') {
      out += "%20";
    } else {
      out += '%';
      out += hex[(c >> 4) & 0x0F];
      out += hex[c & 0x0F];
    }
  }
  return out;
}

bool downloadTtsToSD(const String& text, const String& path) {
  if (!sdReady || WiFi.status() != WL_CONNECTED) return false;
  if (!SD_MMC.exists("/tts")) SD_MMC.mkdir("/tts");

  String url = "https://translate.google.com/translate_tts?ie=UTF-8&tl=vi&client=tw-ob&q=" + urlEncodeTTS(text);
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  bool ok = false;
  if (http.begin(client, url)) {
    if (http.GET() == HTTP_CODE_OK) {
      File f = SD_MMC.open(path, FILE_WRITE);
      if (f) {
        WiFiClient* stream = http.getStreamPtr();
        uint8_t buff[512];
        int remaining = http.getSize();
        size_t written = 0;
        unsigned long lastData = millis();

        while ((http.connected() || stream->available() > 0) && (remaining > 0 || remaining == -1)) {
          size_t avail = stream->available();
          if (avail) {
            int c = stream->readBytes(buff, (avail > sizeof(buff)) ? sizeof(buff) : avail);
            if (c > 0) {
              f.write(buff, c);
              written += c;
              if (remaining > 0) remaining -= c;
              lastData = millis();
            }
          } else if (millis() - lastData > 4000) {
            break;
          }
          delay(1);
        }
        f.close();
        if (written > 500) ok = true;
        else SD_MMC.remove(path);
      }
    }
    http.end();
  }
  return ok;
}
const char* PRELOAD_TTS_LIST[] = {
  "Thẻ không hợp lệ",
  "Chưa đăng ký ra sớm",
  "Đi trễ quá 30 phút vui lòng liên hệ hỗ trợ",
  "Vào quá sớm vui lòng liên hệ hỗ trợ",
  "Đã hết lượt quét trong ca",
  "Không thể vào lại ca vui lòng liên hệ hỗ trợ"
};
const int PRELOAD_TTS_COUNT = sizeof(PRELOAD_TTS_LIST) / sizeof(PRELOAD_TTS_LIST[0]);
int preloadTtsIdx = 0;

void preloadErrorTtsStep() {
  if (!sdReady || WiFi.status() != WL_CONNECTED || isSpeaking || uiState == UI_WAITING) return;
  if (preloadTtsIdx >= PRELOAD_TTS_COUNT) return;

  String text = String(PRELOAD_TTS_LIST[preloadTtsIdx]);
  String path = getTtsCachePath(text);
  if (!SD_MMC.exists(path)) {
    downloadTtsToSD(text, path);
  }
  preloadTtsIdx++; // Mỗi vòng chỉ tải 1 câu để màn hình không bị khựng
}
void preloadErrorTtsStep() {
  if (!sdReady || WiFi.status() != WL_CONNECTED || isSpeaking || uiState == UI_WAITING) return;
  if (preloadTtsIdx >= PRELOAD_TTS_COUNT) return;

  String text = String(PRELOAD_TTS_LIST[preloadTtsIdx]);
  String path = getTtsCachePath(text);
  if (!SD_MMC.exists(path)) {
    downloadTtsToSD(text, path);
  }
  preloadTtsIdx++; // Mỗi vòng chỉ tải 1 câu để màn hình không bị khựng
}
int speakVietnamese(String text) {
  text.trim();
  if (text.length() == 0 || uiState == UI_WAITING || audioVolume == 0) return -1;
  if (!es8311Ok) {
    initES8311();
    if (!es8311Ok) return -2;
  }

  String cachePath = getTtsCachePath(text);
  bool hasCache = (sdReady && SD_MMC.exists(cachePath));

  // Nếu chưa có file trên thẻ nhớ thì cần Wi-Fi để tải
  if (!hasCache) {
    if (WiFi.status() != WL_CONNECTED) {
      if (ttsWifiSsid == "") Serial1.println("CMD|INFO");
      else startTtsWiFiNonBlocking();
      return -3;
    }
    hasCache = downloadTtsToSD(text, cachePath);
  }

  audio.stopSong();
  audio.setVolume(audioVolume);
  digitalWrite(AUDIO_PA_PIN, AUDIO_PA_ON);
  delay(20);

  bool started = false;
  if (hasCache) {
    started = audio.connecttoFS(SD_MMC, cachePath.c_str());
  } else {
    // Dự phòng: phát trực tiếp qua mạng nếu thẻ nhớ lỗi
    started = audio.connecttospeech(text.c_str(), "vi");
  }

  if (started) {
    isSpeaking = true;
    speakStartMs = millis();
    speakEndAt = 0;
    return 0;
  }
  digitalWrite(AUDIO_PA_PIN, AUDIO_PA_OFF);
  return -4;
}
String formatByteSize(String raw) {
  raw.trim();
  if (raw.length() == 0 || raw == "0") return "Chua ro";
  bool isNumeric = true;
  for (size_t i = 0; i < raw.length(); i++) {
    if (!isDigit(raw[i])) { isNumeric = false; break; }
  }
  if (!isNumeric) return raw;
  unsigned long bytes = strtoul(raw.c_str(), NULL, 10);
  if (bytes == 0) return "Chua ro";
  if (bytes >= 1048576UL) return "~" + String(bytes / 1048576.0f, 2) + " MB";
  if (bytes >= 1024UL)    return "~" + String(bytes / 1024.0f, 1) + " KB";
  return String(bytes) + " B";
}

String clipText(String s, int maxLen) {
  if ((int)s.length() <= maxLen) return s;
  return s.substring(0, maxLen - 2) + "..";
}

void drawFooter(String text, uint16_t textCol, uint16_t dotCol) {
  tft.fillRoundRect(16, 198, 288, 30, 15, COL_CARD);
  tft.drawRoundRect(16, 198, 288, 30, 15, COL_BORDER);
  tft.fillCircle(32, 213, 4, dotCol);
  tft.setTextColor(textCol, COL_CARD);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(text, 166, 213, &fonts::Font2);
}
void drawBatteryBadge() {
  uint16_t fillCol = isChargingMode ? COL_CYAN
                   : (batPercent > 50 ? COL_OK : (batPercent > 20 ? COL_WARN : COL_ERR));

  tft.fillRect(142, 11, 46, 20, COL_HEADER);
  tft.drawRoundRect(144, 14, 24, 14, 2, COL_TEXT_MAIN);
  tft.fillRect(168, 17, 3, 8, COL_TEXT_MAIN);
  tft.fillRect(146, 16, 20, 10, COL_BG);

  int fillW = (20 * batPercent) / 100;
  if (fillW > 0) tft.fillRect(146, 16, fillW, 10, fillCol);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(fillCol, COL_HEADER);
  tft.drawString(isChargingMode ? "CHG" : (String(batPercent) + "%"), 172, 21, &fonts::Font0);
}
void drawGearIcon() {
  int cx = 205, cy = 21;
  bool hasLocal = (es3SavedVer != "" || rfidSavedVer != "");
  tft.fillRoundRect(191, 9, 28, 24, 6, COL_CARD);
  tft.drawRoundRect(191, 9, 28, 24, 6, (otaHasUpdate || hasLocal) ? COL_CYAN : COL_BORDER);
  tft.drawCircle(cx, cy, 6, COL_TEXT_MAIN);
  tft.fillCircle(cx, cy, 2, COL_TEXT_MAIN);
  for (int i = 0; i < 8; i++) {
    float a = i * 0.7854f;
    tft.fillCircle(cx + (int)(cos(a) * 7), cy + (int)(sin(a) * 7), 1, COL_TEXT_MAIN);
  }
  if (otaHasUpdate) {
    tft.fillCircle(216, 11, 4, COL_ERR);
  } else if (hasLocal) {
    tft.fillCircle(216, 11, 4, COL_WARN);
  }
}

void drawModeBadge(String modeTag, bool pressed = false) {
  bool isOnline = (modeTag == "M2");
  uint16_t pillBg  = pressed ? COL_BORDER : (isOnline ? COL_OK_DARK : 0x4180);
  uint16_t pillCol = isOnline ? COL_OK : COL_WARN;
  String label     = isOnline ? "ONLINE" : "OFFLINE";

  tft.fillRoundRect(226, 9, 82, 24, 12, pillBg);
  tft.drawRoundRect(226, 9, 82, 24, 12, pillCol);
  tft.fillCircle(238, 21, 3, pillCol);
  tft.setTextColor(pillCol, pillBg);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(label, 246, 21, &fonts::Font2);
}
void initSDCard() {
  SD_MMC.setPins(SD_CLK_PIN, SD_CMD_PIN, SD_D0_PIN);
  sdReady = SD_MMC.begin("/sdcard", true);
}

void drawLogoScreen(String statusText) {
  logoScreenActive = true;
  showingMsg = false;
  lastDate = "";
  lastTime = "";

  tft.fillScreen(COL_BG);
  bool drawn = false;
  if (sdReady && SD_MMC.exists(LOGO_PATH)) {
    drawn = tft.drawPngFile(SD_MMC, LOGO_PATH, 0, 4, 320, 188, 0, 0, 0.2f, 0.2f, datum_t::middle_center);
  }
  if (!drawn) {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_CYAN, COL_BG);
    tft.drawString("RFID ATTENDANCE", 160, 96, &fonts::Font4);
  }
  drawFooter(statusText, COL_TEXT_MUTED, COL_CYAN);
}
int lastOtaPct = -1;

void drawAppleOtaScreen(String statusText = "") {
  logoScreenActive = true;
  showingMsg = false;
  lastOtaPct = -1;

  tft.fillScreen(0x0000); // Nền đen tuyền kiểu Apple
  bool drawn = false;
  if (sdReady && SD_MMC.exists(LOGO_PATH)) {
    drawn = tft.drawPngFile(SD_MMC, LOGO_PATH, 0, 12, 320, 148, 0, 0, 0.2f, 0.2f, datum_t::middle_center);
  }
  if (!drawn) {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(0xFFFF, 0x0000);
    tft.drawString("RFID ATTENDANCE", 160, 86, &fonts::Font4);
  }

  // Khung thanh tiến trình mảnh, bo tròn (x: 50..270, y: 176, cao 8px)
  tft.fillRoundRect(50, 176, 220, 8, 4, 0x2104);
  tft.drawRoundRect(50, 176, 220, 8, 4, 0x4208);

  if (statusText.length() > 0) {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(0x9492, 0x0000);
    tft.drawString(statusText, 160, 206, &fonts::Font2);
  }
}

void updateAppleOtaProgress(int pct) {
  pct = constrain(pct, 0, 100);
  if (pct == lastOtaPct) return;
  lastOtaPct = pct;

  int fillW = (216 * pct) / 100;
  if (fillW > 0) {
    tft.fillRoundRect(52, 178, fillW, 4, 2, 0xFFFF); // Thanh chạy màu trắng
  }
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(0xBDF7, 0x0000);
  tft.setTextPadding(120);
  tft.drawString(String(pct) + "%", 160, 206, &fonts::Font2);
  tft.setTextPadding(0);
}
void downloadLogoFromGitHubIfNeeded() {
  if (!sdReady || logoDownloadTried || WiFi.status() != WL_CONNECTED) return;
  if (SD_MMC.exists(LOGO_PATH)) {
    logoDownloadTried = true;
    return;
  }

  logoDownloadTried = true; // Chỉ thử tải 1 lần mỗi phiên chạy để không làm khựng mạch
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (http.begin(client, LOGO_URL)) {
    if (http.GET() == HTTP_CODE_OK) {
      File f = SD_MMC.open(LOGO_PATH, FILE_WRITE);
      if (f) {
        WiFiClient *stream = http.getStreamPtr();
        uint8_t buff[1024];
        int total = http.getSize();
        int remaining = total;
        unsigned long lastData = millis();

        while ((http.connected() || stream->available() > 0) && (remaining > 0 || remaining == -1)) {
          size_t avail = stream->available();
          if (avail) {
            int c = stream->readBytes(buff, (avail > sizeof(buff)) ? sizeof(buff) : avail);
            if (c > 0) {
              f.write(buff, c);
              if (remaining > 0) remaining -= c;
              lastData = millis();
            }
          } else if (millis() - lastData > 8000) {
            break;
          }
          delay(1);
        }
        f.close();

        // Nếu đang ở màn hình chờ logo thì vẽ lại ngay để hiện ảnh vừa tải
        if (logoScreenActive) {
          drawLogoScreen("Dang cho tin hieu UART...");
        }
      }
    }
    http.end();
  }
}
void drawClockFrame() {
  tft.fillScreen(COL_BG);
  tft.fillRect(0, 0, 320, 42, COL_HEADER);
  tft.drawFastHLine(0, 42, 320, COL_BORDER);
  tft.fillRoundRect(142, 3, 36, 3, 1, COL_BORDER);
  tft.fillRoundRect(12, 12, 5, 18, 2, COL_CYAN);
  tft.setTextColor(COL_TEXT_MAIN, COL_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("RFID ATTENDANCE", 24, 21, &fonts::Font2);

  tft.fillRoundRect(16, 54, 288, 134, 14, COL_CARD);
  tft.drawRoundRect(16, 54, 288, 134, 14, COL_BORDER);
  tft.drawFastHLine(36, 94, 248, COL_BORDER);
  if (sdReady && SD_MMC.exists(LOGO_PATH)) {
    tft.drawPngFile(SD_MMC, LOGO_PATH, 22, 57, 34, 34, 0, 0, 0.05f, 0.05f, datum_t::middle_center);
  }

  drawFooter("Moi quet the RFID...", COL_TEXT_MUTED, COL_CYAN);
  drawBatteryBadge();
  drawGearIcon();
  if (lastMode != "") drawModeBadge(lastMode);
}

void drawClockScreen(String dateStr, String timeStr, String modeTag) {
  if (showingMsg || uiState != UI_CLOCK) return;

  if (lastDate == "") drawClockFrame();

  if (modeTag != lastMode) {
    lastMode = modeTag;
    drawModeBadge(modeTag);
  }
  if (dateStr != lastDate) {
    lastDate = dateStr;
    tft.fillRect(62, 62, 196, 26, COL_CARD);
    tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(dateStr, 160, 75, &fonts::Font4);
  }
  if (timeStr != lastTime) {
    lastTime = timeStr;
    tft.setTextColor(COL_CYAN, COL_CARD);
    tft.setTextDatum(MC_DATUM);
    tft.setTextPadding(268);
    tft.drawString(timeStr, 160, 140, &fonts::Font7);
    tft.setTextPadding(0);
  }
  if (linkLostShown) {
    linkLostShown = false;
    drawFooter("Moi quet the RFID...", COL_TEXT_MUTED, COL_CYAN);
  }
}
LGFX_Sprite volSpr(&tft);

void drawVolumeShadeFooter(String msg, uint16_t col) {
  tft.startWrite();
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(col, COL_BG);
  tft.setTextPadding(304);
  tft.drawString(msg, 160, 214, &fonts::Font2);
  tft.setTextPadding(0);
  tft.endWrite();
}

void drawVolumeControlsOnly() {
  int pct = (audioVolume * 100 + 10) / 21;
  bool muted = (audioVolume == 0);
  uint16_t activeCol = muted ? COL_ERR : COL_CYAN;

  if (volSpr.width() == 0) {
    volSpr.setColorDepth(16);
    volSpr.createSprite(292, 42);
  }

  const int trackX = 14; 
  const int trackY = 14; 
  const int trackW = 264;
  const int trackH = 14;
  int fillW = (trackW * audioVolume) / 21;
  int knobX = trackX + fillW;

  volSpr.fillSprite(COL_CARD);
  volSpr.fillRoundRect(trackX, trackY, trackW, trackH, 7, COL_BG);
  volSpr.drawRoundRect(trackX, trackY, trackW, trackH, 7, COL_BORDER);
  if (fillW >= 8) {
    volSpr.fillRoundRect(trackX, trackY, fillW, trackH, 7, activeCol);
  } else if (fillW > 0) {
    volSpr.fillRect(trackX + 2, trackY + 2, fillW, trackH - 4, activeCol);
  }
  volSpr.fillCircle(knobX, trackY + trackH / 2, 12, COL_TEXT_MAIN);
  volSpr.drawCircle(knobX, trackY + trackH / 2, 12, activeCol);
  volSpr.fillCircle(knobX, trackY + trackH / 2, 5, activeCol);

  tft.startWrite();
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(activeCol, COL_CARD);
  tft.setTextPadding(108);
  tft.drawString(muted ? "TAT TIENG" : (String(pct) + "%"), 260, 29, &fonts::Font2);
  tft.setTextPadding(0);

  volSpr.pushSprite(14, 62);

  uint16_t mBg  = muted ? COL_ERR_DARK : COL_KEY;
  uint16_t mCol = muted ? COL_ERR : COL_TEXT_MAIN;
  tft.fillRoundRect(78, 122, 92, 36, 8, mBg);
  tft.drawRoundRect(78, 122, 92, 36, 8, muted ? COL_ERR : COL_BORDER);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(mCol, mBg);
  tft.drawString(muted ? "Bat loa" : "Tat tieng", 124, 140, &fonts::Font2);
uint16_t pBg  = isChargingMode ? COL_OK_DARK : 0x4180;
uint16_t pCol = isChargingMode ? COL_OK : COL_WARN;
String pTxt   = (isChargingMode ? "SAC PIN (" : "DUNG PIN (")
              + String(batPercent) + "% - " + String(batVolt, 2) + "V)";
tft.fillRoundRect(22, 162, 276, 22, 6, pBg);
tft.drawRoundRect(22, 162, 276, 22, 6, pCol);
tft.setTextDatum(MC_DATUM);
tft.setTextColor(pCol, pBg);
tft.drawString(pTxt, 160, 173, &fonts::Font2);
  tft.endWrite();
}

void drawVolumeShade() {
  uiState = UI_VOLUME_SHADE;
  showingMsg = false;
  shadeWaitRelease = true;
  shadeTouching = false;
  shadeDraggingSlider = false;

  tft.startWrite();
  tft.fillScreen(COL_BG);
  tft.fillRoundRect(10, 8, 300, 188, 14, COL_CARD);
  tft.drawRoundRect(10, 8, 300, 188, 14, COL_CYAN);

  tft.fillRoundRect(22, 20, 5, 18, 2, COL_CYAN);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("AM LUONG LOA", 34, 29, &fonts::Font2);

  tft.fillRoundRect(272, 16, 28, 24, 6, COL_ERR_DARK);
  tft.drawRoundRect(272, 16, 28, 24, 6, COL_ERR);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.drawString("X", 286, 28, &fonts::Font2);

  tft.drawFastHLine(22, 48, 276, COL_BORDER);

  tft.fillRoundRect(22, 122, 48, 36, 8, COL_KEY);
  tft.drawRoundRect(22, 122, 48, 36, 8, COL_BORDER);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_KEY);
  tft.drawString("-", 46, 140, &fonts::Font4);

  tft.fillRoundRect(178, 122, 68, 36, 8, COL_SYS_DARK);
  tft.drawRoundRect(178, 122, 68, 36, 8, COL_SYS);
  tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
  tft.drawString("Thu loa", 212, 140, &fonts::Font2);

  tft.fillRoundRect(254, 122, 44, 36, 8, COL_KEY);
  tft.drawRoundRect(254, 122, 44, 36, 8, COL_BORDER);
  tft.setTextColor(COL_TEXT_MAIN, COL_KEY);
  tft.drawString("+", 276, 140, &fonts::Font4);

  tft.fillRoundRect(136, 188, 48, 4, 2, COL_BORDER);
  tft.endWrite();

  if (WiFi.status() == WL_CONNECTED) {
    drawVolumeShadeFooter("Vuot len hoac cham day de dong", COL_TEXT_MUTED);
  } else {
    drawVolumeShadeFooter("ES3 chua co Wi-Fi (TTS can mang)", COL_WARN);
  }
  drawVolumeControlsOnly();
}
void drawStatusIcon(int type, int cx, int cy, uint16_t col, uint16_t bgCol) {
  tft.fillCircle(cx, cy, 26, bgCol);
  tft.drawCircle(cx, cy, 26, col);
  tft.drawCircle(cx, cy, 25, col);
  if (type == 0) {
    tft.drawWideLine(cx - 11, cy + 1, cx - 3, cy + 10, 3.0f, col);
    tft.drawWideLine(cx - 3, cy + 10, cx + 13, cy - 9, 3.0f, col);
  } else if (type == 1) {
    tft.drawWideLine(cx - 10, cy - 10, cx + 10, cy + 10, 3.0f, col);
    tft.drawWideLine(cx + 10, cy - 10, cx - 10, cy + 10, 3.0f, col);
  } else {
    tft.fillCircle(cx, cy - 10, 3, col);
    tft.fillRoundRect(cx - 2, cy - 2, 5, 16, 2, col);
  }
}

void drawMessageScreen(String l1, String l2, int durationMs, bool stayWaiting = false) {
  showingMsg = !stayWaiting;
  msgClearAt = millis() + durationMs;
  lastDate = "";
  lastTime = "";
  linkLostShown = false;

  int iconType = 0;
  uint16_t accent = COL_OK, iconBg = COL_OK_DARK;

  if (l1.indexOf("khong") >= 0 || l1.indexOf("Khong") >= 0 ||
      l1.indexOf("Tre") >= 0   || l1.indexOf("som!") >= 0 ||
      l1.indexOf("Chua") >= 0  || l1.indexOf("Het") >= 0 ||
      l1.indexOf("het") >= 0   || l1.indexOf("LOI") >= 0 ||
      l1.indexOf("Sai") >= 0   || l1.indexOf("That bai") >= 0 ||
      l1.indexOf("Loi") >= 0) {
    iconType = 1; accent = COL_ERR; iconBg = COL_ERR_DARK;
  } else if (l1.startsWith("MODE") || l1.startsWith("Che Do") ||
             l1.startsWith("Khoi dong") || l1.startsWith("San sang") ||
             l1.startsWith("Dang ")) {
    iconType = 2; accent = COL_SYS; iconBg = COL_SYS_DARK;
  }

  tft.fillScreen(COL_BG);
  tft.fillRoundRect(16, 16, 288, 208, 16, COL_CARD);
  tft.drawRoundRect(16, 16, 288, 208, 16, accent);
  tft.fillRoundRect(16, 16, 288, 8, 4, accent);
  drawStatusIcon(iconType, 160, 68, accent, iconBg);

  tft.setTextDatum(MC_DATUM);
  const lgfx::IFont* font1 = (l1.length() > 16) ? (const lgfx::IFont*)&fonts::Font2 : (const lgfx::IFont*)&fonts::Font4;
  const lgfx::IFont* font2 = (l2.length() > 18) ? (const lgfx::IFont*)&fonts::Font2 : (const lgfx::IFont*)&fonts::Font4;

  if (l2.length() == 0) {
    tft.setTextColor(accent, COL_CARD);
    tft.drawString(l1, 160, 148, font1);
  } else {
    tft.setTextColor(accent, COL_CARD);
    tft.drawString(l1, 160, 128, font1);
    tft.drawFastHLine(56, 152, 208, COL_BORDER);
    tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
    tft.drawString(l2, 160, 180, font2);
  }
}

void drawSubHeader(String title, bool showBack) {
  tft.fillScreen(COL_BG);
  tft.fillRect(0, 0, 320, 38, COL_HEADER);
  tft.drawFastHLine(0, 38, 320, COL_BORDER);

  if (showBack) {
    tft.fillRoundRect(8, 6, 34, 26, 6, COL_CARD);
    tft.drawRoundRect(8, 6, 34, 26, 6, COL_BORDER);
    tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("<", 25, 19, &fonts::Font2);
  }

  tft.setTextColor(COL_CYAN, COL_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(title, showBack ? 50 : 14, 19, &fonts::Font2);

  tft.fillRoundRect(280, 6, 32, 26, 6, COL_ERR_DARK);
  tft.drawRoundRect(280, 6, 32, 26, 6, COL_ERR);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("X", 296, 19, &fonts::Font2);
}

void drawSettingsMenu(bool full = true) {
  uiState = UI_SETTINGS_MENU;
  showingMsg = false;
  tft.startWrite();
  if (full) drawSubHeader("CAI DAT HE THONG", false);
  bool hasLocal = (es3SavedVer != "" || rfidSavedVer != "");

  tft.fillRoundRect(14, 46, 292, 54, 10, COL_CARD);
  tft.drawRoundRect(14, 46, 292, 54, 10, COL_BORDER);
  tft.fillRoundRect(24, 55, 36, 36, 8, COL_SYS_DARK);
  tft.drawRoundRect(24, 55, 36, 36, 8, COL_SYS);
  tft.setTextColor(COL_SYS, COL_SYS_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("i", 42, 73, &fonts::Font4);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("Thong tin thiet bi", 70, 64, &fonts::Font2);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString("Xem tung mach (RFID / ES3)", 70, 83, &fonts::Font2);
  tft.setTextDatum(MR_DATUM);
  tft.drawString(">", 294, 73, &fonts::Font4);

  tft.fillRoundRect(14, 108, 292, 54, 10, COL_CARD);
  tft.drawRoundRect(14, 108, 292, 54, 10, COL_BORDER);
  tft.fillRoundRect(24, 117, 36, 36, 8, COL_OK_DARK);
  tft.drawRoundRect(24, 117, 36, 36, 8, COL_OK);
  tft.setTextColor(COL_OK, COL_OK_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("WF", 42, 135, &fonts::Font2);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("Mang Wi-Fi", 70, 126, &fonts::Font2);
  tft.setTextColor(COL_OK, COL_CARD);
  tft.drawString(clipText(devSsidStr, 22), 70, 145, &fonts::Font2);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(">", 294, 135, &fonts::Font4);

  tft.fillRoundRect(14, 170, 292, 54, 10, COL_CARD);
  tft.drawRoundRect(14, 170, 292, 54, 10, (otaHasUpdate || hasLocal) ? COL_CYAN : COL_BORDER);
  tft.fillRoundRect(24, 179, 36, 36, 8, otaHasUpdate ? COL_OK_DARK : COL_SYS_DARK);
  tft.drawRoundRect(24, 179, 36, 36, 8, otaHasUpdate ? COL_OK : COL_CYAN);
  tft.setTextColor(otaHasUpdate ? COL_OK : COL_CYAN, otaHasUpdate ? COL_OK_DARK : COL_SYS_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("FW", 42, 197, &fonts::Font2);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("Phan mem (OTA)", 70, 188, &fonts::Font2);
  if (otaHasUpdate) {
    String badge = (otaRfidPending && otaEs3Pending) ? "Co ban moi: Ca 2 mach"
                 : (otaRfidPending ? ("RFID: v" + clipText(otaRfidVer, 12))
                                   : ("ES3: v" + clipText(otaEs3Ver, 12)));
    tft.setTextColor(COL_OK, COL_CARD);
    tft.drawString(badge, 70, 207, &fonts::Font2);
    tft.fillCircle(272, 197, 5, COL_ERR);
  } else if (hasLocal) {
    tft.setTextColor(COL_WARN, COL_CARD);
    tft.drawString("Co ban FW da tai san", 70, 207, &fonts::Font2);
    tft.fillCircle(272, 197, 5, COL_WARN);
  } else {
    tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
    tft.drawString("Kiem tra & cap nhat tung mach", 70, 207, &fonts::Font2);
  }
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(">", 294, 197, &fonts::Font4);
  tft.endWrite();
}

void drawInfoRow(int y, String label, String val, uint16_t valCol = COL_TEXT_MAIN, bool divider = true) {
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(label, 22, y, &fonts::Font2);

  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(valCol, COL_CARD);
  tft.drawString(clipText(val, 21), 298, y, &fonts::Font2);

  if (divider) tft.drawFastHLine(22, y + 12, 276, COL_BORDER);
}

void drawDeviceInfoScreen(bool full = true) {
  uiState = UI_DEV_INFO;
  showingMsg = false;
  tft.startWrite();
  if (full) drawSubHeader("THONG TIN THIET BI", true);

  uint16_t bg0 = (infoTab == 0) ? COL_SYS_DARK : COL_CARD;
  uint16_t bd0 = (infoTab == 0) ? COL_CYAN     : COL_BORDER;
  uint16_t bg1 = (infoTab == 1) ? COL_SYS_DARK : COL_CARD;
  uint16_t bd1 = (infoTab == 1) ? COL_CYAN     : COL_BORDER;

  tft.fillRoundRect(12, 44, 144, 26, 7, bg0);
  tft.drawRoundRect(12, 44, 144, 26, 7, bd0);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor((infoTab == 0) ? COL_CYAN : COL_TEXT_MUTED, bg0);
  tft.drawString("ESP32-S3 RFID", 84, 57, &fonts::Font2);

  tft.fillRoundRect(164, 44, 144, 26, 7, bg1);
  tft.drawRoundRect(164, 44, 144, 26, 7, bd1);
  tft.setTextColor((infoTab == 1) ? COL_CYAN : COL_TEXT_MUTED, bg1);
  tft.drawString("ES3C28P LCD", 236, 57, &fonts::Font2);

  tft.fillRoundRect(12, 76, 296, 156, 10, COL_CARD);
  tft.drawRoundRect(12, 76, 296, 156, 10, COL_BORDER);

  if (infoTab == 0) {
    drawInfoRow(90,  "Ten thiet bi:", devNameStr, COL_CYAN);
    drawInfoRow(115, "Ma thiet bi:",  devIdStr,   COL_TEXT_MAIN);
    drawInfoRow(140, "Dia chi MAC:",  devMacStr,  COL_TEXT_MAIN);
    drawInfoRow(165, "Dia chi IP:",   devIpStr,   COL_OK);
    drawInfoRow(190, "Phien ban FW:", devFwStr,   COL_WARN);
    drawInfoRow(215, "Dung luong SD:", devSdStr,  COL_CYAN, false);
  } else {
    String es3Ip = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "Offline";
    drawInfoRow(90,  "Ten thiet bi:", "Man hinh ES3C28P",        COL_CYAN);
    drawInfoRow(115, "Ma thiet bi:",  devIdStr + "-LCD",         COL_TEXT_MAIN);
    drawInfoRow(140, "Dia chi MAC:",  WiFi.macAddress(),         COL_TEXT_MAIN);
    drawInfoRow(165, "Dia chi IP:",   es3Ip,                     COL_OK);
    drawInfoRow(190, "Phien ban FW:", "v" + String(ES3_FW_VERSION), COL_WARN);
    drawInfoRow(215, "The nho SD:", getEs3SdStr(), sdReady ? COL_OK : COL_ERR, false);
  }
  tft.endWrite();
}

void drawWifiMenuScreen(bool full = true) {
  uiState = UI_WIFI_MENU;
  showingMsg = false;
  tft.startWrite();
  if (full) drawSubHeader("CAI DAT WI-FI", true);
  tft.fillRoundRect(12, 46, 296, 120, 12, COL_CARD);
  tft.drawRoundRect(12, 46, 296, 120, 12, COL_BORDER);

  bool rfidOnline = (devIpStr != "-" && devIpStr != "Offline");
  String es3Ip = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "Offline";

  drawInfoRow(64,  "Wi-Fi hien tai:", devSsidStr,                          COL_CYAN);
  drawInfoRow(91,  "Trang thai:",     rfidOnline ? "Da ket noi" : "Offline", rfidOnline ? COL_OK : COL_WARN);
  drawInfoRow(118, "IP Mach RFID:",   devIpStr,                            COL_TEXT_MAIN);
  drawInfoRow(145, "IP Man hinh:",    es3Ip,                               COL_TEXT_MAIN, false);

  tft.fillRoundRect(24, 178, 272, 40, 10, COL_SYS_DARK);
  tft.drawRoundRect(24, 178, 272, 40, 10, COL_CYAN);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_CYAN, COL_SYS_DARK);
  tft.drawString("Doi mang Wi-Fi moi", 160, 198, &fonts::Font2);
  tft.endWrite();
}

void drawSoftwareUpdateScreen(bool full = true) {
  uiState = UI_SW_UPDATE;
  showingMsg = false;
  tft.startWrite();
  if (full) drawSubHeader("BAN CAP NHAT PHAN MEM", true);
  // 3 Tab: RFID | ES3 | Tat ca (y: 44..70)
  const char* labels[3] = { "RFID", "ES3", "Tat ca" };
  int xs[3] = { 12, 112, 212 };
  bool dots[3] = { otaRfidPending, otaEs3Pending, (otaRfidPending || otaEs3Pending) };

  for (int i = 0; i < 3; i++) {
    uint16_t bg = (otaTab == i) ? COL_SYS_DARK : COL_CARD;
    uint16_t bd = (otaTab == i) ? COL_CYAN     : COL_BORDER;
    tft.fillRoundRect(xs[i], 44, 94, 26, 7, bg);
    tft.drawRoundRect(xs[i], 44, 94, 26, 7, bd);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor((otaTab == i) ? COL_CYAN : COL_TEXT_MUTED, bg);
    tft.drawString(labels[i], xs[i] + 47, 57, &fonts::Font2);
    if (dots[i]) tft.fillCircle(xs[i] + 85, 51, 3, COL_ERR);
  }

  bool tabPending = (otaTab == 0) ? otaRfidPending
                  : (otaTab == 1) ? otaEs3Pending
                                  : (otaRfidPending || otaEs3Pending);
  bool tabLocal   = (otaTab == 0) ? (rfidSavedVer != "")
                  : (otaTab == 1) ? (es3SavedVer != "")
                                  : (rfidSavedVer != "" || es3SavedVer != "");

  tft.fillRoundRect(12, 76, 296, 156, 10, COL_CARD);
  tft.drawRoundRect(12, 76, 296, 156, 10, (tabPending || tabLocal) ? COL_CYAN : COL_BORDER);

  if (otaChecking) {
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_CYAN, COL_CARD);
    tft.drawString("Dang kiem tra ban cap nhat...", 160, 146, &fonts::Font2);
    tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
    tft.drawString("Vui long cho trong giay lat", 160, 170, &fonts::Font2);
    tft.endWrite();
    return;
  }

  if (tabPending) {
    String devLabel, verLabel, szLabel;
    if (otaTab == 0) {
      devLabel = "Mach ESP32-S3 RFID";
      verLabel = "v" + otaRfidVer;
      szLabel  = otaRfidSize;
    } else if (otaTab == 1) {
      devLabel = "Man hinh ES3C28P";
      verLabel = "v" + otaEs3Ver;
      szLabel  = otaEs3Size;
    } else {
      if (otaRfidPending && otaEs3Pending) {
        devLabel = "Ca 2 (RFID + ES3)";
        verLabel = "R:" + otaRfidVer + " E:" + otaEs3Ver;
        szLabel  = formatByteSize(String(otaRfidSizeBytes + otaEs3SizeBytes));
      } else if (otaRfidPending) {
        devLabel = "Chi co RFID moi";
        verLabel = "v" + otaRfidVer;
        szLabel  = otaRfidSize;
      } else {
        devLabel = "Chi co ES3 moi";
        verLabel = "v" + otaEs3Ver;
        szLabel  = otaEs3Size;
      }
    }

    drawInfoRow(92,  "Thiet bi:",   devLabel, COL_CYAN);
    drawInfoRow(115, "Phien ban:",  verLabel, COL_OK);
    drawInfoRow(138, "Dung luong:", szLabel,  COL_WARN, true);

    tft.fillRoundRect(24, 154, 272, 32, 8, COL_SYS_DARK);
    tft.drawRoundRect(24, 154, 272, 32, 8, COL_SYS);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
    tft.drawString("Chi tai ve bo nho may", 160, 170, &fonts::Font2);

    tft.fillRoundRect(24, 192, 272, 32, 8, COL_OK_DARK);
    tft.drawRoundRect(24, 192, 272, 32, 8, COL_OK);
    tft.setTextColor(COL_OK, COL_OK_DARK);
    tft.drawString((otaTab == 2) ? "Cap nhat tat ca ngay" : "Cap nhat ngay", 160, 208, &fonts::Font2);
    tft.endWrite();
    return;
  }

  if (tabLocal) {
    String devLabel, verLabel;
    if (otaTab == 0) {
      devLabel = "Mach ESP32-S3 RFID";
      verLabel = "v" + rfidSavedVer;
    } else if (otaTab == 1) {
      devLabel = "Man hinh ES3C28P";
      verLabel = "v" + es3SavedVer;
    } else {
      bool bothL = (rfidSavedVer != "" && es3SavedVer != "");
      devLabel = bothL ? "Ca 2 (RFID + ES3)" : (es3SavedVer != "" ? "Man hinh ES3C28P" : "Mach ESP32-S3 RFID");
      verLabel = bothL ? ("R:" + rfidSavedVer + " E:" + es3SavedVer) : ("v" + (es3SavedVer != "" ? es3SavedVer : rfidSavedVer));
    }

    drawInfoRow(92,  "Thiet bi:",   devLabel,          COL_CYAN);
    drawInfoRow(115, "Da tai san:", verLabel,          COL_OK);
    drawInfoRow(138, "Luu tru:",    "Bo nho Flash",    COL_WARN, true);

    tft.fillRoundRect(24, 154, 272, 32, 8, COL_OK_DARK);
    tft.drawRoundRect(24, 154, 272, 32, 8, COL_OK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_OK, COL_OK_DARK);
    tft.drawString("Cai dat ngay (Tu bo nho)", 160, 170, &fonts::Font2);

    tft.fillRoundRect(24, 192, 272, 32, 8, COL_ERR_DARK);
    tft.drawRoundRect(24, 192, 272, 32, 8, COL_ERR);
    tft.setTextColor(COL_ERR, COL_ERR_DARK);
    tft.drawString("Xoa ban da tai", 160, 208, &fonts::Font2);
    tft.endWrite();
    return;
  }

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_OK, COL_CARD);
  tft.drawString("Phan mem da moi nhat", 160, 102, &fonts::Font2);

  String curVerTxt = (otaTab == 0) ? ("RFID hien tai: " + devFwStr)
                   : (otaTab == 1) ? ("ES3 hien tai: v" + String(ES3_FW_VERSION))
                                   : ("RFID: " + devFwStr + " | ES3: v" + String(ES3_FW_VERSION));
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(curVerTxt, 160, 128, &fonts::Font2);

  tft.fillRoundRect(36, 160, 248, 38, 9, COL_SYS_DARK);
  tft.drawRoundRect(36, 160, 248, 38, 9, COL_CYAN);
  tft.setTextColor(COL_CYAN, COL_SYS_DARK);
  tft.drawString("Kiem tra ban cap nhat", 160, 179, &fonts::Font2);
  tft.endWrite();
}

void ensureWifiForOTA(String ssid, String pass) {
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid) return;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(ssid.c_str(), pass.c_str());
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(200);
  }
}

void performSelfOTA(String ssid, String pass, String url) {
  stopSpeakingNow();
  uiState = UI_WAITING;
  drawMessageScreen("Dang ket noi Wi-Fi", ssid, 15000, true);
  ensureWifiForOTA(ssid, pass);
  if (WiFi.status() != WL_CONNECTED) {
    uiState = UI_CLOCK;
    drawMessageScreen("Loi ket noi Wi-Fi", "Khong the nap OTA", 3500);
    return;
  }

  drawAppleOtaScreen("0%");
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (!http.begin(client, url)) {
    uiState = UI_CLOCK;
    drawMessageScreen("Nap OTA That bai", "Loi URL HTTPS", 4000);
    return;
  }

  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    http.end();
    uiState = UI_CLOCK;
    drawMessageScreen("Nap OTA That bai", "HTTP Loi: " + String(httpCode), 4000);
    return;
  }

  int total = http.getSize();
  if (!Update.begin(total > 0 ? total : UPDATE_SIZE_UNKNOWN)) {
    String err = clipText(String(Update.errorString()), 20);
    http.end();
    uiState = UI_CLOCK;
    drawMessageScreen("Nap OTA That bai", err, 4000);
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
      if (total > 0) {
        updateAppleOtaProgress((int)((written * 100ULL) / total));
      }
    }
    } else if (millis() - lastDataMs > 15000) {
      break;
    }
    delay(1);
  }
  http.end();

  bool sizeMatch = (total <= 0) ? (written > 0) : (remaining == 0 && written == (size_t)total);
  if (sizeMatch && Update.end(true)) {
  updateAppleOtaProgress(100);
  delay(1200);
  ESP.restart();
  } else {
    String err = sizeMatch ? clipText(String(Update.errorString()), 20) : "Mat mang/Thieu byte";
    Update.abort();
    uiState = UI_CLOCK;
    drawMessageScreen("Nap OTA That bai", err, 4000);
  }
}

void downloadSelfOtaToFlash(String ssid, String pass, String url, String ver) {
  stopSpeakingNow();
  if (!es3FfatReady) {
    uiState = UI_CLOCK;
    drawMessageScreen("Loi bo nho Flash", "Sai Partition FFat", 3500);
    return;
  }
  uiState = UI_WAITING;
  drawMessageScreen("Dang ket noi Wi-Fi", ssid, 15000, true);
  ensureWifiForOTA(ssid, pass);
  if (WiFi.status() != WL_CONNECTED) {
    uiState = UI_CLOCK;
    drawMessageScreen("Loi ket noi Wi-Fi", "Khong tai duoc FW", 3500);
    return;
  }

  drawMessageScreen("Dang tai vao Flash", "ES3 v" + ver, 60000, true);
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  bool ok = false;
  String errDetail = "Thu lai sau";

  if (http.begin(client, url)) {
    int httpCode = http.GET();
    if (httpCode == HTTP_CODE_OK) {
      if (FFat.exists(ES3_OTA_FILE)) FFat.remove(ES3_OTA_FILE);
      File f = FFat.open(ES3_OTA_FILE, FILE_WRITE);
      if (f) {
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

        bool sizeMatch = (total <= 0) ? (written > 0) : (remaining == 0 && written == (size_t)total);
        if (sizeMatch) {
          es3SavedVer = ver;
          es3Prefs.putString("saved_ver", ver);
          ok = true;
        } else {
          FFat.remove(ES3_OTA_FILE);
          errDetail = "Tai thieu byte";
        }
      } else {
        errDetail = "Loi mo file Flash";
      }
    } else {
      errDetail = "HTTP Loi: " + String(httpCode);
    }
    http.end();
  }

  uiState = UI_CLOCK;
  drawMessageScreen(ok ? "Da luu bo nho ES3" : "Tai Flash That bai",
                    ok ? ("v" + ver + " - Vao Phan mem") : errDetail, 3500);
}

void installSelfFromFlash() {
  stopSpeakingNow();
  if (!es3FfatReady || !FFat.exists(ES3_OTA_FILE)) {
    uiState = UI_CLOCK;
    drawMessageScreen("Khong co file!", "Chua tai FW", 2500);
    return;
  }
  File f = FFat.open(ES3_OTA_FILE, FILE_READ);
  size_t sz = f.size();
  uiState = UI_WAITING;
  drawAppleOtaScreen("0%");
if (sz > 0 && Update.begin(sz)) {
  uint8_t buff[1024];
  size_t written = 0;
  while (f.available()) {
    size_t c = f.read(buff, sizeof(buff));
    if (c > 0) {
      if (Update.write(buff, c) != c) break;
      written += c;
      updateAppleOtaProgress((int)((written * 100ULL) / sz));
    }
    delay(1);
  }
  f.close();
  if (written == sz && Update.end(true)) {
    updateAppleOtaProgress(100);
    FFat.remove(ES3_OTA_FILE);
    es3Prefs.putString("saved_ver", "");
    delay(1000);
    ESP.restart();
  }
} else {
  f.close();
}
  String err = clipText(String(Update.errorString()), 20);
  Update.abort();
  uiState = UI_CLOCK;
  drawMessageScreen("Nap Flash Loi!", err, 4000);
}

void drawWifiListScreen(bool scanning = false) {
  uiState = UI_WIFI_LIST;
  showingMsg = false;
  tft.fillScreen(COL_BG);

  tft.fillRect(0, 0, 320, 38, COL_HEADER);
  tft.drawFastHLine(0, 38, 320, COL_BORDER);
  tft.setTextColor(COL_CYAN, COL_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("CHON MANG WI-FI", 12, 19, &fonts::Font2);

  tft.fillRoundRect(190, 6, 62, 26, 6, COL_SYS_DARK);
  tft.drawRoundRect(190, 6, 62, 26, 6, COL_SYS);
  tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("Quet", 221, 19, &fonts::Font2);

  tft.fillRoundRect(258, 6, 54, 26, 6, COL_ERR_DARK);
  tft.drawRoundRect(258, 6, 54, 26, 6, COL_ERR);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.drawString("Thoat", 285, 19, &fonts::Font2);

  if (scanning) {
    tft.setTextColor(COL_TEXT_MUTED, COL_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Dang quet mang Wi-Fi...", 160, 130, &fonts::Font2);
    return;
  }

  if (wifiCount == 0) {
    tft.setTextColor(COL_WARN, COL_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Khong tim thay Wi-Fi! Bam Quet lai.", 160, 130, &fonts::Font2);
    return;
  }

  for (int i = 0; i < wifiCount; i++) {
    int y = 46 + i * 38;
    tft.fillRoundRect(10, y, 300, 33, 8, COL_CARD);
    tft.drawRoundRect(10, y, 300, 33, 8, COL_BORDER);

    String name = clipText(wifiSsids[i], 26);
    tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(name, 20, y + 16, &fonts::Font2);

    tft.setTextColor(wifiSecure[i] ? COL_WARN : COL_OK, COL_CARD);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(wifiSecure[i] ? "[WPA]" : "[OPEN]", 300, y + 16, &fonts::Font2);
  }
}

void drawKbInputBox() {
  tft.fillRoundRect(8, 38, 304, 34, 8, COL_CARD);
  tft.drawRoundRect(8, 38, 304, 34, 8, COL_CYAN);
  String disp = kbText + "_";
  if (disp.length() > 26) disp = disp.substring(disp.length() - 26);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(disp, 16, 55, &fonts::Font2);
}

void drawKey(int x, int y, int w, int h, String label, uint16_t bg, uint16_t fg = COL_TEXT_MAIN) {
  tft.fillRoundRect(x, y, w, h, 5, bg);
  tft.drawRoundRect(x, y, w, h, 5, COL_BORDER);
  tft.setTextColor(fg, bg);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(label, x + w / 2, y + h / 2, &fonts::Font2);
}

void drawKeyboardKeys() {
  tft.fillRect(0, 76, 320, 164, COL_BG);

  for (int i = 0; i < 10; i++) {
    drawKey(2 + i * 32, 78, 29, 35, String(kbRow0[kbMode][i]), COL_KEY);
  }
  for (int i = 0; i < 9; i++) {
    drawKey(18 + i * 32, 117, 29, 35, String(kbRow1[kbMode][i]), COL_KEY);
  }
  drawKey(2, 156, 44, 35, (kbMode == 1) ? "ABC" : "abc", (kbMode == 1) ? COL_SYS_DARK : COL_KEY_SPEC);
  for (int i = 0; i < 7; i++) {
    drawKey(49 + i * 32, 156, 29, 35, String(kbRow2[kbMode][i]), COL_KEY);
  }
  drawKey(274, 156, 44, 35, "DEL", COL_ERR_DARK, COL_ERR);

  drawKey(2, 195, 66, 37, (kbMode == 2) ? "ABC" : "123/#", (kbMode == 2) ? COL_SYS_DARK : COL_KEY_SPEC);
  drawKey(72, 195, 160, 37, "SPACE", COL_KEY);
  drawKey(236, 195, 82, 37, "OK", COL_OK_DARK, COL_OK);
}

void openKeyboard(UiState targetState, String title, String initialText = "") {
  uiState = targetState;
  showingMsg = false;
  kbText = initialText;
  kbMode = 0;

  tft.fillScreen(COL_BG);
  tft.fillRect(0, 0, 320, 34, COL_HEADER);
  tft.setTextColor(COL_CYAN, COL_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString(clipText(title, 28), 10, 17, &fonts::Font2);

  tft.fillRoundRect(264, 4, 50, 26, 6, COL_ERR_DARK);
  tft.drawRoundRect(264, 4, 50, 26, 6, COL_ERR);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("Huy", 289, 17, &fonts::Font2);

  drawKbInputBox();
  drawKeyboardKeys();
}
void returnToClock() {
  persistVolumeIfNeeded();
  logoScreenActive = false;
  linkLostShown = false;
  uiState = UI_CLOCK;
  showingMsg = false;
  lastDate = "";
  lastTime = "";
  drawClockFrame();
}

void handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  lastPacketAt = millis();

  if (line.startsWith("CLK|")) {
    if (millis() < bootLogoUntil) return;
    if (logoScreenActive) {
      logoScreenActive = false;
      linkLostShown = false;
      lastDate = "";
      lastTime = "";
    }
    if (uiState != UI_CLOCK) return;
    int p1 = line.indexOf('|', 4);
    int p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      drawClockScreen(line.substring(4, p1), line.substring(p1 + 1, p2), line.substring(p2 + 1));
    }
  } else if (line.startsWith("MSG|")) {
    if (millis() < bootLogoUntil) return;
    logoScreenActive = false;
    linkLostShown = false;
    wakeScreen();
    if (uiState != UI_CLOCK) return;
    int p1 = line.indexOf('|', 4);
    int p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      String l1 = line.substring(4, p1);
      String l2 = line.substring(p1 + 1, p2);
      int dur = line.substring(p2 + 1).toInt();
      if (dur < 500) dur = 2000;
      if (dur > 60000) dur = 60000;
      drawMessageScreen(l1, l2, dur);
    }
  } else if (line.startsWith("SAY|")) {
    speakVietnamese(line.substring(4));
  } else if (line.startsWith("WIFISTA|")) {
    int p = line.indexOf('|', 8);
    if (p > 8) {
      String s = line.substring(8, p);
      String pw = line.substring(p + 1);
      if (s != "" && (s != ttsWifiSsid || pw != ttsWifiPass)) {
        ttsWifiSsid = s;
        ttsWifiPass = pw;
        es3Prefs.putString("wifi_ssid", ttsWifiSsid);
        es3Prefs.putString("wifi_pass", ttsWifiPass);
        startTtsWiFiNonBlocking();
      } else if (WiFi.status() != WL_CONNECTED) {
        startTtsWiFiNonBlocking();
      }
    }
  } else if (line == "SETUP|START") {
    if (uiState == UI_CLOCK) {
      wifiCount = 0;
      drawWifiListScreen(true);
      Serial1.println("CMD|SCAN");
    } else if (uiState == UI_WIFI_LIST && wifiCount == 0) {
      Serial1.println("CMD|SCAN");
    }
  } else if (line == "WIFI|CLEAR") {
    wifiCount = 0;
  } else if (line.startsWith("WIFI|ITEM|")) {
    int p = line.lastIndexOf('|');
    if (p > 10 && wifiCount < MAX_WIFIS) {
      wifiSsids[wifiCount] = line.substring(10, p);
      wifiSecure[wifiCount] = (line.substring(p + 1) == "1");
      wifiCount++;
    }
  } else if (line == "WIFI|DONE") {
    if (uiState == UI_WIFI_LIST) drawWifiListScreen(false);
  } else if (line == "WIFI|OK") {
    openKeyboard(UI_KB_ADMIN, "MK Admin (admin@test.com):", "");
  } else if (line == "WIFI|FAIL") {
    drawMessageScreen("Ket noi That bai", "Sai mat khau Wi-Fi!", 2000, true);
    delay(2000);
    openKeyboard(UI_KB_WIFI, "MK Wi-Fi: " + selectedSsid, "");
  } else if (line == "ADMIN|OK") {
    drawMessageScreen("Cai dat Thanh cong", "Dang khoi dong lai...", 3000, true);
    delay(3000);
    returnToClock();
  } else if (line == "ADMIN|FAIL") {
    drawMessageScreen("Sai mat khau!", "Thu lai MK Admin", 2000, true);
    delay(2000);
    openKeyboard(UI_KB_ADMIN, "MK Admin (admin@test.com):", "");
  } else if (line.startsWith("INFO|")) {
    int p1 = line.indexOf('|', 5);
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    int p4 = line.indexOf('|', p3 + 1);
    int p5 = line.indexOf('|', p4 + 1);
    if (p1 > 0 && p2 > 0 && p3 > 0 && p4 > 0 && p5 > 0) {
      int p6 = line.indexOf('|', p5 + 1);
      String nName = line.substring(5, p1);
      String nId   = line.substring(p1 + 1, p2);
      String nSsid = line.substring(p2 + 1, p3);
      String nIp   = line.substring(p3 + 1, p4);
      String nMac  = line.substring(p4 + 1, p5);
      String nFw   = (p6 > 0) ? ("v" + line.substring(p5 + 1, p6)) : ("v" + line.substring(p5 + 1));
      String nSd   = (p6 > 0) ? line.substring(p6 + 1) : devSdStr;

      bool changed = (nName != devNameStr || nId != devIdStr || nSsid != devSsidStr ||
                      nIp != devIpStr || nMac != devMacStr || nFw != devFwStr || nSd != devSdStr);
      if (changed) {
        devNameStr = nName; devIdStr = nId; devSsidStr = nSsid;
        devIpStr = nIp; devMacStr = nMac; devFwStr = nFw; devSdStr = nSd;
        if (uiState == UI_DEV_INFO) drawDeviceInfoScreen(false);
        else if (uiState == UI_WIFI_MENU) drawWifiMenuScreen(false);
        else if (uiState == UI_SETTINGS_MENU) drawSettingsMenu(false);
        else if (uiState == UI_SW_UPDATE && !otaHasUpdate) drawSoftwareUpdateScreen(false);
      }
    }
  } else if (line.startsWith("OTA|ITEM|")) {
    int p1 = line.indexOf('|', 9);
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    if (p1 > 0 && p2 > 0 && p3 > 0) {
      String target = line.substring(9, p1);
      bool pend     = (line.substring(p1 + 1, p2) == "1");
      String ver    = line.substring(p2 + 1, p3);
      String rawSz  = line.substring(p3 + 1);
      unsigned long szB = strtoul(rawSz.c_str(), NULL, 10);

      bool changed = false;
      if (target == "esp32") {
        changed = (pend != otaRfidPending || ver != otaRfidVer || szB != otaRfidSizeBytes);
        otaRfidPending = pend; otaRfidVer = ver;
        otaRfidSizeBytes = szB; otaRfidSize = formatByteSize(rawSz);
      } else if (target == "es3") {
        changed = (pend != otaEs3Pending || ver != otaEs3Ver || szB != otaEs3SizeBytes);
        otaEs3Pending = pend; otaEs3Ver = ver;
        otaEs3SizeBytes = szB; otaEs3Size = formatByteSize(rawSz);
      }
      otaHasUpdate = (otaRfidPending || otaEs3Pending);
      if (changed) {
        if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
        else if (uiState == UI_SETTINGS_MENU) drawSettingsMenu(false);
        else if (uiState == UI_SW_UPDATE && !otaChecking) drawSoftwareUpdateScreen(false);
      }
    }
  } else if (line == "OTA|CHECK|DONE") {
    otaChecking = false;
    if (uiState == UI_SW_UPDATE) drawSoftwareUpdateScreen(false);
  } else if (line == "OTA|CHECK|OFFLINE") {
    otaChecking = false;
    if (uiState == UI_SW_UPDATE) {
      drawMessageScreen("Khong co Internet", "Kiem tra ket noi Wi-Fi", 2000, true);
      delay(2000);
      drawSoftwareUpdateScreen();
    }
  } else if (line.startsWith("WIFI_CHG|OK|")) {
    wifiChangeMode = false;
    int p = line.indexOf('|', 12);
    if (p > 12) {
      devSsidStr = line.substring(12, p);
      devIpStr   = line.substring(p + 1);
    }
    drawMessageScreen("Doi Wi-Fi Thanh cong", devSsidStr, 2000, true);
    delay(2000);
    drawWifiMenuScreen();
  } else if (line == "WIFI_CHG|FAIL") {
    drawMessageScreen("Ket noi That bai", "Da giu lai Wi-Fi cu", 2200, true);
    delay(2200);
    openKeyboard(UI_KB_WIFI, "Doi Wi-Fi: " + selectedSsid, "");
  } else if (line.startsWith("OTA|DO|")) {
    int p1 = line.indexOf('|', 7);
    int p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      performSelfOTA(line.substring(7, p1), line.substring(p1 + 1, p2), line.substring(p2 + 1));
    }
  } else if (line.startsWith("OTA|SAVE|")) {
    int p1 = line.indexOf('|', 9);
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    if (p1 > 0 && p2 > 0 && p3 > 0) {
      downloadSelfOtaToFlash(line.substring(9, p1), line.substring(p1 + 1, p2),
                             line.substring(p2 + 1, p3), line.substring(p3 + 1));
    }
  } else if (line.startsWith("OTA|SAVED|esp32|")) {
    String nv = line.substring(16);
    if (nv != rfidSavedVer) {
      rfidSavedVer = nv;
      if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
      else if (uiState == UI_SETTINGS_MENU && !otaHasUpdate) drawSettingsMenu(false);
      else if (uiState == UI_SW_UPDATE && !otaHasUpdate) drawSoftwareUpdateScreen(false);
    }
  }
}

void handleTouch() {
  static unsigned long lastTouchPoll = 0;
  if (millis() - lastTouchPoll < 20) return;
  lastTouchPoll = millis();

  uint16_t tx = 0, ty = 0;
  bool touched = tft.getTouch(&tx, &ty);
  if (touched) wakeScreen();
  if (uiState == UI_CLOCK) {
    if (showingMsg) return;
    if (touched) {
      if (!btnTouching && !topGestureActive) {
        if (ty <= 48) {
          if (tx >= 224) {
            btnTouching = true;
            btnLongTriggered = false;
            btnTouchStart = millis();
            topStartY = ty;
            if (lastMode != "") drawModeBadge(lastMode, true);
          } else {
            topGestureActive = true;
            topSwipeTriggered = false;
            topStartX = tx;
            topStartY = ty;
          }
        }
      } else if (topGestureActive && !topSwipeTriggered) {
        if ((int)ty - (int)topStartY >= 34) {
          topSwipeTriggered = true;
          topGestureActive = false;
          drawVolumeShade();
          return;
        }
      } else if (btnTouching && !btnLongTriggered) {
        if ((int)ty - (int)topStartY >= 38) {
          btnTouching = false;
          drawVolumeShade();
          return;
        }
        if (millis() - btnTouchStart >= 3000) {
          btnLongTriggered = true;
          Serial1.println("CMD|SETUP");
          wifiCount = 0;
          drawWifiListScreen(true);
        }
      }
    } else {
      if (topGestureActive) {
        if (!topSwipeTriggered && topStartX >= 184 && topStartX <= 221) {
          kbWasTouched = true;
          lastTouchMs = millis();
          Serial1.println("CMD|INFO");
          drawSettingsMenu();
        }
        topGestureActive = false;
        topSwipeTriggered = false;
      }
      if (btnTouching) {
        unsigned long dur = millis() - btnTouchStart;
        if (!btnLongTriggered && dur >= 40 && dur < 1500) {
          Serial1.println("CMD|TOGGLE");
        }
        if (!showingMsg && lastMode != "") drawModeBadge(lastMode, false);
        btnTouching = false;
        btnLongTriggered = false;
      }
    }
    return;
  }

  if (uiState == UI_VOLUME_SHADE) {
    if (shadeWaitRelease) {
      if (!touched) shadeWaitRelease = false;
      return;
    }

    if (touched) {
      if (!shadeTouching) {
        shadeTouching = true;
        shadeStartY = ty;
        shadeDraggingSlider = (ty >= 56 && ty <= 112 && tx >= 14 && tx <= 306);

        if (!shadeDraggingSlider) {
          if ((tx >= 266 && ty <= 48) || ty >= 200) {
            shadeTouching = false;
            returnToClock();
            return;
          }
          if (ty >= 118 && ty <= 164 && (millis() - lastTouchMs >= 160)) {
            lastTouchMs = millis();
            if (tx >= 20 && tx <= 72) {
              applyAudioVolume(audioVolume > 1 ? audioVolume - 2 : 0);
              drawVolumeControlsOnly();
            } else if (tx >= 76 && tx <= 172) {
              applyAudioVolume(audioVolume > 0 ? 0 : (lastNonZeroVol > 0 ? lastNonZeroVol : 15));
              drawVolumeControlsOnly();
            } else if (tx >= 176 && tx <= 248) {
              if (audioVolume == 0) {
                applyAudioVolume(lastNonZeroVol > 0 ? lastNonZeroVol : 15);
                drawVolumeControlsOnly();
              }
              drawVolumeShadeFooter("Dang ket noi thu loa...", COL_CYAN);
              int pct = (audioVolume * 100 + 10) / 21;
              int st = speakVietnamese("Âm lượng " + String(pct) + " phần trăm");
              if (st == 0)       drawVolumeShadeFooter("Dang phat thu loa...", COL_OK);
              else if (st == -2) drawVolumeShadeFooter("Loi I2C chip loa ES8311!", COL_ERR);
              else if (st == -3) drawVolumeShadeFooter("Chua co Wi-Fi! Dang lay lai...", COL_WARN);
              else               drawVolumeShadeFooter("Loi TTS! Kiem tra Internet", COL_ERR);
            } else if (tx >= 252 && tx <= 302) {
              applyAudioVolume(audioVolume <= 19 ? audioVolume + 2 : 21);
              drawVolumeControlsOnly();
            }
          }
          if (ty >= 162 && ty <= 190 && (millis() - lastTouchMs >= 200)) {
            lastTouchMs = millis();
            isChargingMode = !isChargingMode;
            es3Prefs.putBool("chg_mode", isChargingMode);
            isScreenDimmed = false;
            tft.setBrightness(isChargingMode ? 255 : 185);
            lastActivityMs = millis();
            drawVolumeControlsOnly();
            drawVolumeShadeFooter(
              isChargingMode ? "Che do SAC PIN: Luon sang 100%" : "Che do DUNG PIN: Tu giam sang 20s",
              isChargingMode ? COL_OK : COL_WARN
            );
          }
        }
      }

      if (shadeDraggingSlider) {
        int clampedX = constrain((int)tx, 28, 292);
        uint8_t newVol = (uint8_t)((((clampedX - 28) * 21) + 132) / 264);
        if (newVol != audioVolume) {
          applyAudioVolume(newVol);
          drawVolumeControlsOnly();
        }
      } else if ((int)shadeStartY - (int)ty >= 30) {
        // Vuốt lên để đóng bảng
        shadeTouching = false;
        returnToClock();
        return;
      }
    } else if (shadeTouching) {
      shadeTouching = false;
      shadeDraggingSlider = false;
      persistVolumeIfNeeded();
    }
    return;
  }

  if (!touched) {
    kbWasTouched = false;
    return;
  }
  if (kbWasTouched || (millis() - lastTouchMs < 180)) return;
  kbWasTouched = true;
  lastTouchMs = millis();
  if (uiState == UI_SETTINGS_MENU) {
    if (tx >= 272 && ty <= 44) {
      returnToClock();
    } else if (tx >= 14 && tx <= 306 && ty >= 46 && ty <= 100) {
      Serial1.println("CMD|INFO");
      drawDeviceInfoScreen();
    } else if (tx >= 14 && tx <= 306 && ty >= 108 && ty <= 162) {
      Serial1.println("CMD|INFO");
      drawWifiMenuScreen();
    } else if (tx >= 14 && tx <= 306 && ty >= 170 && ty <= 224) {
      drawSoftwareUpdateScreen();
    }
    return;
  }

  if (uiState == UI_DEV_INFO) {
    if (tx <= 52 && ty <= 44) {
      drawSettingsMenu();
    } else if (tx >= 272 && ty <= 44) {
      returnToClock();
    } else if (ty >= 42 && ty <= 74) {
      int newTab = (tx < 160) ? 0 : 1;
      if (newTab != infoTab) {
        infoTab = newTab;
        if (infoTab == 0) Serial1.println("CMD|INFO");
        drawDeviceInfoScreen(false);
      }
    }
    return;
  }

  if (uiState == UI_WIFI_MENU) {
    if (tx <= 52 && ty <= 44) {
      drawSettingsMenu();
    } else if (tx >= 272 && ty <= 44) {
      returnToClock();
    } else if (tx >= 24 && tx <= 296 && ty >= 176 && ty <= 220) {
      wifiChangeMode = true;
      wifiCount = 0;
      drawWifiListScreen(true);
      Serial1.println("CMD|WIFI_SCAN_ONLY");
    }
    return;
  }

  if (uiState == UI_SW_UPDATE) {
    if (tx <= 52 && ty <= 44) {
      otaChecking = false;
      drawSettingsMenu();
    } else if (tx >= 272 && ty <= 44) {
      otaChecking = false;
      returnToClock();
    } else if (ty >= 42 && ty <= 74) {
      int newTab = (tx < 110) ? 0 : ((tx < 210) ? 1 : 2);
      if (newTab != otaTab) {
        otaTab = newTab;
       drawSoftwareUpdateScreen(false);
      }
      return;
    }

    if (otaChecking) return;

    bool tabPending = (otaTab == 0) ? otaRfidPending
                    : (otaTab == 1) ? otaEs3Pending
                                    : (otaRfidPending || otaEs3Pending);
    bool tabLocal   = (otaTab == 0) ? (rfidSavedVer != "")
                    : (otaTab == 1) ? (es3SavedVer != "")
                                    : (rfidSavedVer != "" || es3SavedVer != "");
    String tgtArg   = (otaTab == 0) ? "esp32" : ((otaTab == 1) ? "es3" : "both");

    if (tabPending && tx >= 24 && tx <= 296) {
      if (ty >= 152 && ty <= 188) {
        Serial1.println("CMD|OTA|DOWNLOAD|" + tgtArg);
        uiState = UI_CLOCK;
        drawMessageScreen("Dang gui lenh...", "Tai ve bo nho may", 3000);
      } else if (ty >= 190 && ty <= 226) {
        Serial1.println("CMD|OTA|FLASH|" + tgtArg);
        uiState = UI_CLOCK;
        drawMessageScreen("Dang chuan bi...", "Cap nhat OTA", 4000);
      }
    } else if (tabLocal && tx >= 24 && tx <= 296) {
      bool doRfid = (otaTab == 0 || otaTab == 2) && (rfidSavedVer != "");
      bool doEs3  = (otaTab == 1 || otaTab == 2) && (es3SavedVer != "");
      if (ty >= 152 && ty <= 188) {
        if (doRfid) Serial1.println("CMD|OTA|INSTALL_RFID");
        if (doEs3) {
          if (doRfid) delay(200);
          installSelfFromFlash();
        } else {
          uiState = UI_CLOCK;
          drawMessageScreen("Dang nap RFID...", "Tu bo nho Flash", 10000);
        }
      } else if (ty >= 190 && ty <= 226) {
        if (doEs3) {
          if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) FFat.remove(ES3_OTA_FILE);
          es3SavedVer = "";
          es3Prefs.putString("saved_ver", "");
        }
        if (doRfid) {
          Serial1.println("CMD|OTA|DELETE_RFID");
          rfidSavedVer = "";
        }
        drawSoftwareUpdateScreen();
      }
    } else if (!tabPending && !tabLocal && tx >= 36 && tx <= 284 && ty >= 156 && ty <= 202) {
      otaChecking = true;
      otaCheckStartMs = millis();
      drawSoftwareUpdateScreen();
      Serial1.println("CMD|OTA|CHECK");
    }
    return;
  }

  if (uiState == UI_WIFI_LIST) {
    if (ty <= 38) {
      if (tx >= 190 && tx <= 252) {
        wifiCount = 0;
        drawWifiListScreen(true);
        Serial1.println(wifiChangeMode ? "CMD|WIFI_SCAN_ONLY" : "CMD|SCAN");
      } else if (tx >= 258) {
        if (wifiChangeMode) {
          wifiChangeMode = false;
          drawWifiMenuScreen();
        } else {
          Serial1.println("CMD|CANCEL_SETUP");
          returnToClock();
        }
      }
      return;
    }
    int idx = (ty - 46) / 38;
    if (idx >= 0 && idx < wifiCount) {
      selectedSsid = wifiSsids[idx];
      if (!wifiSecure[idx]) {
        uiState = UI_WAITING;
        drawMessageScreen("Dang ket noi...", selectedSsid, 16000, true);
        Serial1.println((wifiChangeMode ? "CMD|WIFI_CHANGE|" : "CMD|WIFI|") + selectedSsid + "|");
      } else {
        openKeyboard(UI_KB_WIFI, (wifiChangeMode ? "Doi Wi-Fi: " : "Wi-Fi: ") + selectedSsid, "");
      }
    }
    return;
  }

  if (uiState == UI_KB_WIFI || uiState == UI_KB_ADMIN) {
    if (ty <= 34 && tx >= 260) {
      drawWifiListScreen(false);
      return;
    }
    if (ty >= 78 && ty <= 113) {
      int col = (tx - 2) / 32;
      if (col >= 0 && col < 10) { kbText += kbRow0[kbMode][col]; drawKbInputBox(); }
    } else if (ty >= 117 && ty <= 152) {
      int col = (tx - 18) / 32;
      if (col >= 0 && col < 9) { kbText += kbRow1[kbMode][col]; drawKbInputBox(); }
    } else if (ty >= 156 && ty <= 191) {
      if (tx <= 46) {
        kbMode = (kbMode == 1) ? 0 : 1;
        drawKeyboardKeys();
      } else if (tx >= 274) {
        if (kbText.length() > 0) { kbText.remove(kbText.length() - 1); drawKbInputBox(); }
      } else {
        int col = (tx - 49) / 32;
        if (col >= 0 && col < 7) { kbText += kbRow2[kbMode][col]; drawKbInputBox(); }
      }
    } else if (ty >= 195 && ty <= 234) {
      if (tx <= 68) {
        kbMode = (kbMode == 2) ? 0 : 2;
        drawKeyboardKeys();
      } else if (tx >= 72 && tx <= 232) {
        kbText += " ";
        drawKbInputBox();
      } else if (tx >= 236) {
        if (uiState == UI_KB_WIFI) {
          uiState = UI_WAITING;
          drawMessageScreen("Dang ket noi...", selectedSsid, 20000, true);
          Serial1.println((wifiChangeMode ? "CMD|WIFI_CHANGE|" : "CMD|WIFI|") + selectedSsid + "|" + kbText);
        } else {
          uiState = UI_WAITING;
          drawMessageScreen("Dang xac thuc...", "admin@test.com", 5000, true);
          Serial1.println("CMD|ADMIN|admin@test.com|" + kbText);
        }
      }
    }
  }
}
void audio_info(const char *info) {
  if (uiState == UI_VOLUME_SHADE && info) {
    String s = String(info);
    s.trim();
    if (s.length() > 0) {
      drawVolumeShadeFooter(clipText(s, 32), COL_WARN);
    }
  }
}

void audio_eof_speech(const char *info) {
  if (uiState == UI_VOLUME_SHADE) {
    drawVolumeShadeFooter("Da phat xong TTS!", COL_OK);
  }
}
void setup() {
  Serial1.setRxBufferSize(1024);
  Serial1.begin(115200, SERIAL_8N1, RX_PIN, TX_PIN);

  tft.init();
  tft.setRotation(1);
  tft.setBrightness(255);
  initSDCard();
  analogReadResolution(12);
analogSetAttenuation(ADC_11db);
lastActivityMs = millis();
  es3FfatReady = FFat.begin(true);
  es3Prefs.begin("es3_cfg", false);
  isChargingMode = es3Prefs.getBool("chg_mode", true);
tft.setBrightness(isChargingMode ? 255 : 185);
  updateBatteryStatus(true);

  if (es3Prefs.getString("last_fw", "") != String(ES3_FW_VERSION)) {
    es3Prefs.putString("last_fw", ES3_FW_VERSION);
    if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) FFat.remove(ES3_OTA_FILE);
    es3Prefs.putString("saved_ver", "");
  }
  if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) {
    es3SavedVer = es3Prefs.getString("saved_ver", "");
  }

  audioVolume = es3Prefs.getUChar("vol", 18);
  if (audioVolume > 21) audioVolume = 21;
  if (audioVolume > 0) lastNonZeroVol = audioVolume;

  initES8311();
	audio.setPinout(I2S_BCLK, I2S_LRCK, I2S_DOUT, I2S_MCLK);
  audio.forceMono(true);
  audio.setVolume(audioVolume);

  ttsWifiSsid = es3Prefs.getString("wifi_ssid", "");
  ttsWifiPass = es3Prefs.getString("wifi_pass", "");
  if (ttsWifiSsid != "") {
    startTtsWiFiNonBlocking();
  } else {
    Serial1.println("CMD|INFO");
  }

  lastPacketAt = millis();
  drawLogoScreen("Dang cho tin hieu UART...");
  bootLogoUntil = millis() + 5000;
}

void loop() {
  audio.loop();

  if (isSpeaking && (millis() - speakStartMs > 4000)) {
    if (isSpeaking && uiState == UI_VOLUME_SHADE) {
    static unsigned long lastDbgMs = 0;
    if (millis() - lastDbgMs > 400) {
      lastDbgMs = millis();
      String dbg = "RUN:" + String(audio.isRunning() ? 1 : 0)
                 + " SR:" + String(audio.getSampleRate())
                 + " CH:" + String(audio.getChannels());
      drawVolumeShadeFooter(dbg, COL_CYAN);
    }
  }
  if (!audio.isRunning()) {
    if (speakEndAt == 0) {
      speakEndAt = millis() + 250;
    } else if (millis() >= speakEndAt) {
      isSpeaking = false;
      speakEndAt = 0;
			digitalWrite(AUDIO_PA_PIN, AUDIO_PA_OFF);      
      if (uiState == UI_VOLUME_SHADE) {
      drawVolumeShadeFooter("Vuot len hoac cham day de dong", COL_TEXT_MUTED);
      }
    }
  } else {
    speakEndAt = 0;
  }
}

static unsigned long lastWifiInfoReq = 0;
if (uiState != UI_WAITING && ttsWifiSsid == "" && millis() - lastWifiInfoReq > 8000) {
  lastWifiInfoReq = millis();
  Serial1.println("CMD|INFO");
}

  if (uiState != UI_WAITING && ttsWifiSsid != "" && (WiFi.status() != WL_CONNECTED || WiFi.SSID() != ttsWifiSsid)) {
    if (millis() - lastTtsWifiRetry > 20000) {
      startTtsWiFiNonBlocking();
    }
  }
  if (uiState != UI_WAITING && WiFi.status() == WL_CONNECTED) {
    downloadLogoFromGitHubIfNeeded();
    preloadErrorTtsStep();
  }

  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      handleLine(rxBuf);
      rxBuf = "";
    } else if (c != '\r') {
      if (rxBuf.length() < 512) rxBuf += c;
      else rxBuf = "";
    }
  }

  handleTouch();
  static int lastShownBat = -1;
static bool lastShownChg = true;
updateBatteryStatus(false);
updateBacklightPower();
if (uiState == UI_CLOCK && !showingMsg && !logoScreenActive && !linkLostShown && (batPercent != lastShownBat || isChargingMode != lastShownChg)) {
  lastShownBat = batPercent;
  lastShownChg = isChargingMode;
  drawBatteryBadge();
}
  if (otaChecking && millis() - otaCheckStartMs > 12000) {
    otaChecking = false;
    if (uiState == UI_SW_UPDATE) drawSoftwareUpdateScreen(false);
  }

  if (uiState == UI_CLOCK && showingMsg && millis() > msgClearAt) {
    showingMsg = false;
    lastDate = "";
    lastTime = "";
    drawClockFrame();
  }

  if (uiState == UI_CLOCK && !showingMsg && (millis() - lastPacketAt > 6000)) {
  if (!linkLostShown && !logoScreenActive) {
    drawMessageScreen("Mat ket noi UART", "Dang cho tin hieu...", 5000, true);
    linkLostShown = true; // Đặt SAU drawMessageScreen để không bị reset về false
    linkLostAt = millis();
  } else if (linkLostShown && !logoScreenActive && (millis() - linkLostAt >= 5000)) {
    drawLogoScreen("Dang cho tin hieu UART...");
  }
}
}