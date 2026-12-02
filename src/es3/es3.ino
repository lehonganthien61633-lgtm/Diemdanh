#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <FFat.h>
#include <Update.h>
#include <Preferences.h>
#include "Audio.h" // Thư viện schreibfaul1/ESP32-audioI2S

#define ES3_FW_VERSION "26.0" // Tự động cập nhật khi build trên ota.html

// ===== CẤU HÌNH MÀN HÌNH & CẢM ỨNG ES3C28P (ILI9341 + FT6336U) =====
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

// ===== CẤU HÌNH CHÂN UART =====
#define RX_PIN 44
#define TX_PIN 43

// ===== CẤU HÌNH ÂM THANH ES3C28P (ES8311 + NS4150B) =====
#define ES8311_ADDR  0x18
#define AUDIO_PA_PIN 1
#define I2S_MCLK     4
#define I2S_BCLK     5
#define I2S_LRCK     7
#define I2S_DOUT     8

Audio audio;
bool isSpeaking = false;
unsigned long speakStartMs = 0;
unsigned long speakEndAt = 0;

uint8_t audioVolume = 18;    // Mức loa 0..21
uint8_t lastNonZeroVol = 18; // Nhớ mức trước khi tắt tiếng
bool volDirty = false;

String ttsWifiSsid = "";
String ttsWifiPass = "";
unsigned long lastTtsWifiRetry = 0;

// ===== BẢNG MÀU DARK-TECH (RGB565) =====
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

// ===== TRẠNG THÁI GIAO DIỆN =====
enum UiState {
  UI_CLOCK,
  UI_VOLUME_SHADE,
  UI_WIFI_LIST,
  UI_KB_WIFI,
  UI_KB_ADMIN,
  UI_WAITING,
  UI_SETTINGS_MENU,
  UI_DEV_INFO,
  UI_SW_UPDATE
};

UiState uiState = UI_CLOCK;

String rxBuf = "";
bool showingMsg = false;
unsigned long msgClearAt = 0;
unsigned long lastPacketAt = 0;
bool linkLostShown = false;

String lastDate = "", lastTime = "", lastMode = "";

// Biến cảm ứng màn hình đồng hồ & cử chỉ vuốt từ trên xuống
bool btnTouching = false;
bool btnLongTriggered = false;
unsigned long btnTouchStart = 0;

bool topGestureActive = false;
bool topSwipeTriggered = false;
uint16_t topStartX = 0, topStartY = 0;

// Biến cảm ứng bảng điều chỉnh âm lượng
bool shadeWaitRelease = false;
bool shadeTouching = false;
bool shadeDraggingSlider = false;
uint16_t shadeStartY = 0;

// Biến Setup Wi-Fi & Bàn phím
#define MAX_WIFIS 5
String wifiSsids[MAX_WIFIS];
bool wifiSecure[MAX_WIFIS];
int wifiCount = 0;
String selectedSsid = "";

String kbText = "";
int kbMode = 0; // 0: chữ thường, 1: chữ hoa, 2: số & ký tự
bool kbWasTouched = false;
unsigned long lastTouchMs = 0;

// Biến Thông tin thiết bị (nhận từ ESP32-S3 qua UART)
String devNameStr = "Dang tai...";
String devIdStr   = "-";
String devSsidStr = "-";
String devIpStr   = "-";
String devMacStr  = "-";
String devFwStr   = "-";

// Biến OTA & Lưu trữ Flash nội (FFat)
Preferences es3Prefs;
bool es3FfatReady = false;
const char* ES3_OTA_FILE = "/fw_pending.bin";
String es3SavedVer  = "";
String rfidSavedVer = "";

bool otaHasUpdate = false;
String otaTargetStr = "";
String otaVerStr    = "";
String otaSizeStr   = "Chua ro";

const char* kbRow0[3] = { "qwertyuiop", "QWERTYUIOP", "1234567890" };
const char* kbRow1[3] = { "asdfghjkl",  "ASDFGHJKL",  "@#$%&*-_+"  };
const char* kbRow2[3] = { "zxcvbnm",    "ZXCVBNM",    "!?.,/:="    };

// ===== KHỞI TẠO CODEC ES8311 & ĐỌC GIỌNG NÓI TTS =====
void es8311WriteReg(uint8_t reg, uint8_t val) {
  uint8_t buf[2] = { reg, val };
  lgfx::i2c::transactionWrite(0, ES8311_ADDR, buf, 2, 400000);
}

void initES8311() {
  pinMode(AUDIO_PA_PIN, OUTPUT);
  digitalWrite(AUDIO_PA_PIN, LOW);

  es8311WriteReg(0x00, 0x1F); // Soft reset
  delay(20);
  es8311WriteReg(0x00, 0x80); // Power up, Slave mode
  es8311WriteReg(0x01, 0x3F); // Bật MCLK, BCLK, DAC clock
  es8311WriteReg(0x02, 0x00); // MCLK pre-div = 1
  es8311WriteReg(0x03, 0x10); // Single-speed mode
  es8311WriteReg(0x04, 0x10); // DAC OSR
  es8311WriteReg(0x05, 0x00); // Clock divider = 1
  es8311WriteReg(0x06, 0x03); // BCLK divider
  es8311WriteReg(0x07, 0x00);
  es8311WriteReg(0x08, 0xFF);
  es8311WriteReg(0x09, 0x0C); // DAC I2S 16-bit
  es8311WriteReg(0x0A, 0x0C); // ADC I2S 16-bit
  es8311WriteReg(0x0D, 0x01); // Bật khối analog
  es8311WriteReg(0x0E, 0x02); // Bật bias/DAC analog
  es8311WriteReg(0x12, 0x00); // Bật DAC
  es8311WriteReg(0x13, 0x10); // Bật ngõ ra loa
  es8311WriteReg(0x14, 0x1A); // Cấu hình analog
  es8311WriteReg(0x31, 0x00); // Bỏ tắt tiếng DAC
  es8311WriteReg(0x32, 0xC8); // Mức âm lượng DAC (0xBF = 0dB, tăng lên 0xD5 nếu muốn to hơn)
  es8311WriteReg(0x37, 0x08); // DAC ramp
}

void stopSpeakingNow() {
  if (isSpeaking || audio.isRunning()) {
    audio.stopSong();
  }
  isSpeaking = false;
  speakEndAt = 0;
  digitalWrite(AUDIO_PA_PIN, LOW);
}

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
  if (ttsWifiSsid == "" || uiState == UI_WAITING) return;
  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ttsWifiSsid) return;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.begin(ttsWifiSsid.c_str(), ttsWifiPass.c_str());
  lastTtsWifiRetry = millis();
}

void speakVietnamese(String text) {
  text.trim();
  if (text.length() == 0 || uiState == UI_WAITING || audioVolume == 0) return;
  if (WiFi.status() != WL_CONNECTED) {
    startTtsWiFiNonBlocking();
    return;
  }

  audio.stopSong();
  audio.setVolume(audioVolume);
  digitalWrite(AUDIO_PA_PIN, HIGH);
  delay(15); // Chờ ampli NS4150B ổn định

  if (audio.connecttospeech(text.c_str(), "vi")) {
    isSpeaking = true;
    speakStartMs = millis();
    speakEndAt = 0;
  } else {
    digitalWrite(AUDIO_PA_PIN, LOW);
  }
}

// ===== TIỆN ÍCH ĐỊNH DẠNG =====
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

// ===== GIAO DIỆN ĐỒNG HỒ =====
void drawFooter(String text, uint16_t textCol, uint16_t dotCol) {
  tft.fillRoundRect(16, 198, 288, 30, 15, COL_CARD);
  tft.drawRoundRect(16, 198, 288, 30, 15, COL_BORDER);
  tft.fillCircle(32, 213, 4, dotCol);
  tft.setTextColor(textCol, COL_CARD);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(text, 166, 213, &fonts::Font2);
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

void drawClockFrame() {
  tft.fillScreen(COL_BG);
  tft.fillRect(0, 0, 320, 42, COL_HEADER);
  tft.drawFastHLine(0, 42, 320, COL_BORDER);
  tft.fillRoundRect(142, 3, 36, 3, 1, COL_BORDER); // Thanh gợi ý kéo xuống chỉnh loa
  tft.fillRoundRect(12, 12, 5, 18, 2, COL_CYAN);
  tft.setTextColor(COL_TEXT_MAIN, COL_HEADER);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("RFID ATTENDANCE", 24, 21, &fonts::Font2);

  tft.fillRoundRect(16, 54, 288, 134, 14, COL_CARD);
  tft.drawRoundRect(16, 54, 288, 134, 14, COL_BORDER);
  tft.drawFastHLine(36, 94, 248, COL_BORDER);

  drawFooter("Moi quet the RFID...", COL_TEXT_MUTED, COL_CYAN);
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
    tft.fillRect(36, 62, 248, 26, COL_CARD);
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

// ===== BẢNG KÉO TỪ TRÊN XUỐNG: ĐIỀU CHỈNH ÂM LƯỢNG LOA =====
void drawVolumeControlsOnly() {
  int pct = (audioVolume * 100 + 10) / 21;
  bool muted = (audioVolume == 0);
  uint16_t activeCol = muted ? COL_ERR : COL_CYAN;

  // Cập nhật số phần trăm
  tft.fillRect(156, 16, 108, 26, COL_CARD);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(activeCol, COL_CARD);
  tft.drawString(muted ? "TAT TIENG" : (String(pct) + "%"), 260, 29, &fonts::Font2);

  // Vẽ lại thanh trượt mượt (không chớp cả màn hình)
  const int trackX = 28;
  const int trackY = 76;
  const int trackW = 264;
  const int trackH = 14;
  int fillW = (trackW * audioVolume) / 21;
  int knobX = trackX + fillW;

  tft.fillRect(14, 62, 292, 42, COL_CARD);
  tft.fillRoundRect(trackX, trackY, trackW, trackH, 7, COL_BG);
  tft.drawRoundRect(trackX, trackY, trackW, trackH, 7, COL_BORDER);
  if (fillW >= 8) {
    tft.fillRoundRect(trackX, trackY, fillW, trackH, 7, activeCol);
  } else if (fillW > 0) {
    tft.fillRect(trackX + 2, trackY + 2, fillW, trackH - 4, activeCol);
  }

  tft.fillCircle(knobX, trackY + trackH / 2, 12, COL_TEXT_MAIN);
  tft.drawCircle(knobX, trackY + trackH / 2, 12, activeCol);
  tft.fillCircle(knobX, trackY + trackH / 2, 5, activeCol);

  // Cập nhật nút Tắt tiếng / Bật loa
  uint16_t mBg  = muted ? COL_ERR_DARK : COL_KEY;
  uint16_t mCol = muted ? COL_ERR : COL_TEXT_MAIN;
  tft.fillRoundRect(78, 122, 92, 36, 8, mBg);
  tft.drawRoundRect(78, 122, 92, 36, 8, muted ? COL_ERR : COL_BORDER);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(mCol, mBg);
  tft.drawString(muted ? "Bat loa" : "Tat tieng", 124, 140, &fonts::Font2);
}

void drawVolumeShade() {
  uiState = UI_VOLUME_SHADE;
  showingMsg = false;
  shadeWaitRelease = true;
  shadeTouching = false;
  shadeDraggingSlider = false;

  tft.fillScreen(COL_BG);

  // Thẻ điều khiển kéo từ cạnh trên xuống
  tft.fillRoundRect(10, 8, 300, 180, 14, COL_CARD);
  tft.drawRoundRect(10, 8, 300, 180, 14, COL_CYAN);

  tft.fillRoundRect(22, 20, 5, 18, 2, COL_CYAN);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("AM LUONG LOA", 34, 29, &fonts::Font2);

  // Nút X đóng nhanh
  tft.fillRoundRect(272, 16, 28, 24, 6, COL_ERR_DARK);
  tft.drawRoundRect(272, 16, 28, 24, 6, COL_ERR);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.drawString("X", 286, 28, &fonts::Font2);

  tft.drawFastHLine(22, 48, 276, COL_BORDER);

  // Nút giảm (-)
  tft.fillRoundRect(22, 122, 48, 36, 8, COL_KEY);
  tft.drawRoundRect(22, 122, 48, 36, 8, COL_BORDER);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_KEY);
  tft.drawString("-", 46, 140, &fonts::Font4);

  // Nút thử loa
  tft.fillRoundRect(178, 122, 68, 36, 8, COL_SYS_DARK);
  tft.drawRoundRect(178, 122, 68, 36, 8, COL_SYS);
  tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
  tft.drawString("Thu loa", 212, 140, &fonts::Font2);

  // Nút tăng (+)
  tft.fillRoundRect(254, 122, 44, 36, 8, COL_KEY);
  tft.drawRoundRect(254, 122, 44, 36, 8, COL_BORDER);
  tft.setTextColor(COL_TEXT_MAIN, COL_KEY);
  tft.drawString("+", 276, 140, &fonts::Font4);

  // Thanh tay cầm vuốt lên
  tft.fillRoundRect(136, 174, 48, 4, 2, COL_BORDER);

  // Ghi chú đóng phía dưới
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_BG);
  tft.drawString("Vuot len hoac cham day de dong", 160, 214, &fonts::Font2);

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

// ===== HEADER CHUNG CHO CÁC TRANG CÀI ĐẶT =====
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

// ===== TRANG 1: MENU CÀI ĐẶT (BÁNH RĂNG) =====
void drawSettingsMenu() {
  uiState = UI_SETTINGS_MENU;
  showingMsg = false;
  drawSubHeader("CAI DAT HE THONG", false);

  bool hasLocal = (es3SavedVer != "" || rfidSavedVer != "");

  // Mục 1: Thông tin thiết bị (y: 52..116)
  tft.fillRoundRect(14, 52, 292, 64, 10, COL_CARD);
  tft.drawRoundRect(14, 52, 292, 64, 10, COL_BORDER);
  tft.fillRoundRect(24, 64, 38, 40, 8, COL_SYS_DARK);
  tft.drawRoundRect(24, 64, 38, 40, 8, COL_SYS);
  tft.setTextColor(COL_SYS, COL_SYS_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("i", 43, 84, &fonts::Font4);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("Thong tin thiet bi", 72, 74, &fonts::Font2);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString("Ten, ID, Wi-Fi, IP, MAC, FW", 72, 95, &fonts::Font2);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(">", 294, 84, &fonts::Font4);

  // Mục 2: Phần mềm (y: 128..192)
  tft.fillRoundRect(14, 128, 292, 64, 10, COL_CARD);
  tft.drawRoundRect(14, 128, 292, 64, 10, (otaHasUpdate || hasLocal) ? COL_CYAN : COL_BORDER);
  tft.fillRoundRect(24, 140, 38, 40, 8, otaHasUpdate ? COL_OK_DARK : COL_SYS_DARK);
  tft.drawRoundRect(24, 140, 38, 40, 8, otaHasUpdate ? COL_OK : COL_CYAN);
  tft.setTextColor(otaHasUpdate ? COL_OK : COL_CYAN, otaHasUpdate ? COL_OK_DARK : COL_SYS_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("FW", 43, 160, &fonts::Font2);

  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString("Phan mem", 72, 150, &fonts::Font2);
  if (otaHasUpdate) {
    tft.setTextColor(COL_OK, COL_CARD);
    tft.drawString("Co ban cap nhat: v" + clipText(otaVerStr, 10), 72, 171, &fonts::Font2);
    tft.fillCircle(272, 160, 5, COL_ERR);
  } else if (hasLocal) {
    String savedV = (es3SavedVer != "") ? es3SavedVer : rfidSavedVer;
    tft.setTextColor(COL_WARN, COL_CARD);
    tft.drawString("Da tai san: v" + clipText(savedV, 12), 72, 171, &fonts::Font2);
    tft.fillCircle(272, 160, 5, COL_WARN);
  } else {
    tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
    tft.drawString("Ban cap nhat phan mem (OTA)", 72, 171, &fonts::Font2);
  }
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(">", 294, 160, &fonts::Font4);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_BG);
  tft.drawString("ES3C28P v" + String(ES3_FW_VERSION) + "  |  Cham muc de mo", 160, 218, &fonts::Font2);
}

// ===== TRANG 2: THÔNG TIN THIẾT BỊ =====
void drawInfoRow(int y, String label, String val, uint16_t valCol = COL_TEXT_MAIN, bool divider = true) {
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString(label, 22, y, &fonts::Font2);

  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(valCol, COL_CARD);
  tft.drawString(clipText(val, 22), 298, y, &fonts::Font2);

  if (divider) tft.drawFastHLine(22, y + 14, 276, COL_BORDER);
}

void drawDeviceInfoScreen() {
  uiState = UI_DEV_INFO;
  showingMsg = false;
  drawSubHeader("THONG TIN THIET BI", true);

  tft.fillRoundRect(12, 46, 296, 184, 12, COL_CARD);
  tft.drawRoundRect(12, 46, 296, 184, 12, COL_BORDER);

  drawInfoRow(64,  "Ten thiet bi:", devNameStr, COL_CYAN);
  drawInfoRow(93,  "Ma thiet bi:",  devIdStr,   COL_TEXT_MAIN);
  drawInfoRow(122, "Mang Wi-Fi:",   devSsidStr, COL_OK);
  drawInfoRow(151, "Dia chi IP:",   devIpStr,   COL_TEXT_MAIN);
  drawInfoRow(180, "MAC RFID:",     devMacStr,  COL_TEXT_MAIN);
  drawInfoRow(209, "FW LCD/RFID:",  "v" + String(ES3_FW_VERSION) + " / " + devFwStr, COL_WARN, false);
}

// ===== TRANG 3: PHẦN MỀM - BẢN CẬP NHẬT PHẦN MỀM =====
void drawSoftwareUpdateScreen() {
  uiState = UI_SW_UPDATE;
  showingMsg = false;
  drawSubHeader("BAN CAP NHAT PHAN MEM", true);

  bool hasLocal = (es3SavedVer != "" || rfidSavedVer != "");
  tft.fillRoundRect(12, 46, 296, 184, 12, COL_CARD);
  tft.drawRoundRect(12, 46, 296, 184, 12, (otaHasUpdate || hasLocal) ? COL_CYAN : COL_BORDER);

  if (otaHasUpdate) {
    String devLabel = (otaTargetStr == "both") ? "Ca 2 (RFID + ES3)"
                    : (otaTargetStr == "es3")  ? "Man hinh ES3C28P"
                                               : "Mach ESP32-S3 RFID";
    String verLabel = (otaTargetStr == "both") ? otaVerStr : ("v" + otaVerStr);
    drawInfoRow(64,  "Thiet bi:",   devLabel,   COL_CYAN);
    drawInfoRow(91,  "Phien ban:",  verLabel,   COL_OK);
    drawInfoRow(118, "Dung luong:", otaSizeStr, COL_WARN, true);

    tft.fillRoundRect(24, 142, 272, 36, 9, COL_SYS_DARK);
    tft.drawRoundRect(24, 142, 272, 36, 9, COL_SYS);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
    tft.drawString("Chi tai ve bo nho may", 160, 160, &fonts::Font2);

    tft.fillRoundRect(24, 185, 272, 36, 9, COL_OK_DARK);
    tft.drawRoundRect(24, 185, 272, 36, 9, COL_OK);
    tft.setTextColor(COL_OK, COL_OK_DARK);
    tft.drawString("Vua tai vua nap ngay", 160, 203, &fonts::Font2);
    return;
  }

  if (hasLocal) {
    bool bothLocal = (es3SavedVer != "" && rfidSavedVer != "");
    String devLabel = bothLocal ? "Ca 2 (RFID + ES3)" : (es3SavedVer != "" ? "Man hinh ES3C28P" : "Mach ESP32-S3 RFID");
    String verLabel = bothLocal ? ("R:" + rfidSavedVer + " E:" + es3SavedVer) : ("v" + (es3SavedVer != "" ? es3SavedVer : rfidSavedVer));
    drawInfoRow(64,  "Thiet bi:",   devLabel,               COL_CYAN);
    drawInfoRow(91,  "Da tai san:", verLabel,               COL_OK);
    drawInfoRow(118, "Luu tru:",    "Bo nho trong (Flash)", COL_WARN, true);

    tft.fillRoundRect(24, 142, 272, 36, 9, COL_OK_DARK);
    tft.drawRoundRect(24, 142, 272, 36, 9, COL_OK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(COL_OK, COL_OK_DARK);
    tft.drawString("Cai dat ngay (Tu bo nho)", 160, 160, &fonts::Font2);

    tft.fillRoundRect(24, 185, 272, 36, 9, COL_ERR_DARK);
    tft.drawRoundRect(24, 185, 272, 36, 9, COL_ERR);
    tft.setTextColor(COL_ERR, COL_ERR_DARK);
    tft.drawString("Xoa ban da tai", 160, 203, &fonts::Font2);
    return;
  }

  drawStatusIcon(0, 160, 96, COL_OK, COL_OK_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(COL_OK, COL_CARD);
  tft.drawString("Phan mem da moi nhat", 160, 146, &fonts::Font2);
  tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
  tft.drawString("ES3C28P: v" + String(ES3_FW_VERSION) + "  |  RFID: " + devFwStr, 160, 174, &fonts::Font2);
  tft.drawString("Chua co ban cap nhat OTA moi", 160, 198, &fonts::Font2);
}

// ===== OTA TRỰC TIẾP & LƯU FLASH NỘI CHO ES3C28P =====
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

  drawMessageScreen("Dang nap ES3C28P", "Khong tat nguon!", 60000, true);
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
      }
    } else if (millis() - lastDataMs > 15000) {
      break;
    }
    delay(1);
  }
  http.end();

  bool sizeMatch = (total <= 0) ? (written > 0) : (remaining == 0 && written == (size_t)total);
  if (sizeMatch && Update.end(true)) {
    drawMessageScreen("Nap thanh cong!", "Khoi dong lai...", 2000, true);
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
  drawMessageScreen("Dang nap tu Flash", "Khong tat nguon!", 60000, true);
  if (sz > 0 && Update.begin(sz)) {
    size_t written = Update.writeStream(f);
    f.close();
    if (written == sz && Update.end(true)) {
      FFat.remove(ES3_OTA_FILE);
      es3Prefs.putString("saved_ver", "");
      drawMessageScreen("Nap thanh cong!", "Khoi dong lai...", 2000, true);
      delay(1200);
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

// ===== GIAO DIỆN DANH SÁCH WI-FI =====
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

// ===== GIAO DIỆN BÀN PHÍM CẢM ỨNG QWERTY =====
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
  uiState = UI_CLOCK;
  showingMsg = false;
  lastDate = "";
  lastTime = "";
  drawClockFrame();
}

// ===== PHÂN TÍCH GÓI TIN UART TỪ ESP32-S3 =====
void handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  lastPacketAt = millis();

  if (line.startsWith("CLK|")) {
    if (uiState != UI_CLOCK) return;
    int p1 = line.indexOf('|', 4);
    int p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      drawClockScreen(line.substring(4, p1), line.substring(p1 + 1, p2), line.substring(p2 + 1));
    }
  } else if (line.startsWith("MSG|")) {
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
    // Đọc thông tin tình trạng quét + họ tên tiếng Việt có dấu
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
    // Định dạng: INFO|name|id|ssid|ip|mac|fw
    int p1 = line.indexOf('|', 5);
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    int p4 = line.indexOf('|', p3 + 1);
    int p5 = line.indexOf('|', p4 + 1);
    if (p1 > 0 && p2 > 0 && p3 > 0 && p4 > 0 && p5 > 0) {
      devNameStr = line.substring(5, p1);
      devIdStr   = line.substring(p1 + 1, p2);
      devSsidStr = line.substring(p2 + 1, p3);
      devIpStr   = line.substring(p3 + 1, p4);
      devMacStr  = line.substring(p4 + 1, p5);
      devFwStr   = "v" + line.substring(p5 + 1);
      if (uiState == UI_DEV_INFO) drawDeviceInfoScreen();
      else if (uiState == UI_SW_UPDATE && !otaHasUpdate) drawSoftwareUpdateScreen();
    }
  } else if (line.startsWith("OTA|NOTIFY|")) {
    int p1 = line.indexOf('|', 11);
    if (p1 > 0) {
      otaTargetStr = line.substring(11, p1);
      int p2 = line.indexOf('|', p1 + 1);
      if (p2 > 0) {
        otaVerStr  = line.substring(p1 + 1, p2);
        otaSizeStr = formatByteSize(line.substring(p2 + 1));
      } else {
        otaVerStr  = line.substring(p1 + 1);
        otaSizeStr = "Chua ro";
      }
      otaHasUpdate = true;
      if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
      else if (uiState == UI_SETTINGS_MENU) drawSettingsMenu();
      else if (uiState == UI_SW_UPDATE) drawSoftwareUpdateScreen();
    }
  } else if (line == "OTA|CLEAR") {
    otaHasUpdate = false;
    if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
    else if (uiState == UI_SETTINGS_MENU) drawSettingsMenu();
    else if (uiState == UI_SW_UPDATE) drawSoftwareUpdateScreen();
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
    rfidSavedVer = line.substring(16);
    if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
    else if (uiState == UI_SETTINGS_MENU && !otaHasUpdate) drawSettingsMenu();
    else if (uiState == UI_SW_UPDATE && !otaHasUpdate) drawSoftwareUpdateScreen();
  }
}

// ===== XỬ LÝ CẢM ỨNG =====
void handleTouch() {
  uint16_t tx = 0, ty = 0;
  bool touched = tft.getTouch(&tx, &ty);

  // 1. Màn hình đồng hồ: Vuốt từ cạnh trên xuống chỉnh loa, nút bánh răng & ONLINE/OFFLINE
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

  // 1B. Bảng kéo từ trên xuống: Điều chỉnh âm lượng loa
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
          // Chạm nút X hoặc vùng dưới để đóng
          if ((tx >= 266 && ty <= 48) || ty >= 192) {
            shadeTouching = false;
            returnToClock();
            return;
          }
          // Hàng nút nhanh (-, Tắt tiếng, Thử loa, +)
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
              int pct = (audioVolume * 100 + 10) / 21;
              speakVietnamese("Âm lượng " + String(pct) + " phần trăm");
            } else if (tx >= 252 && tx <= 302) {
              applyAudioVolume(audioVolume <= 19 ? audioVolume + 2 : 21);
              drawVolumeControlsOnly();
            }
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

  // Debounce cho các màn hình Cài đặt / Setup / Bàn phím
  if (!touched) {
    kbWasTouched = false;
    return;
  }
  if (kbWasTouched || (millis() - lastTouchMs < 180)) return;
  kbWasTouched = true;
  lastTouchMs = millis();

  // 2. Menu Cài đặt chính (Bánh răng)
  if (uiState == UI_SETTINGS_MENU) {
    if (tx >= 272 && ty <= 44) {
      returnToClock();
    } else if (tx >= 14 && tx <= 306 && ty >= 52 && ty <= 116) {
      Serial1.println("CMD|INFO");
      drawDeviceInfoScreen();
    } else if (tx >= 14 && tx <= 306 && ty >= 128 && ty <= 192) {
      drawSoftwareUpdateScreen();
    }
    return;
  }

  // 3. Trang Thông tin thiết bị
  if (uiState == UI_DEV_INFO) {
    if (tx <= 52 && ty <= 44) {
      drawSettingsMenu();
    } else if (tx >= 272 && ty <= 44) {
      returnToClock();
    }
    return;
  }

  // 4. Trang Phần mềm / Bản cập nhật phần mềm
  if (uiState == UI_SW_UPDATE) {
    if (tx <= 52 && ty <= 44) {
      drawSettingsMenu();
    } else if (tx >= 272 && ty <= 44) {
      returnToClock();
    } else if (otaHasUpdate && tx >= 24 && tx <= 296) {
      if (ty >= 140 && ty <= 180) {
        Serial1.println("CMD|OTA|DOWNLOAD");
        uiState = UI_CLOCK;
        drawMessageScreen("Dang gui lenh...", "Tai ve bo nho may", 3000);
      } else if (ty >= 184 && ty <= 224) {
        Serial1.println("CMD|OTA|FLASH");
        uiState = UI_CLOCK;
        drawMessageScreen("Dang chuan bi...", "Vua tai vua nap OTA", 4000);
      }
    } else if ((es3SavedVer != "" || rfidSavedVer != "") && tx >= 24 && tx <= 296) {
      if (ty >= 140 && ty <= 180) {
        if (rfidSavedVer != "") Serial1.println("CMD|OTA|INSTALL_RFID");
        if (es3SavedVer != "") {
          if (rfidSavedVer != "") delay(200);
          installSelfFromFlash();
        } else {
          uiState = UI_CLOCK;
          drawMessageScreen("Dang nap RFID...", "Tu bo nho Flash", 10000);
        }
      } else if (ty >= 184 && ty <= 224) {
        if (es3SavedVer != "") {
          if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) FFat.remove(ES3_OTA_FILE);
          es3SavedVer = "";
          es3Prefs.putString("saved_ver", "");
        }
        if (rfidSavedVer != "") {
          Serial1.println("CMD|OTA|DELETE_RFID");
          rfidSavedVer = "";
        }
        drawSoftwareUpdateScreen();
      }
    }
    return;
  }

  // 5. Màn hình chọn Wi-Fi
  if (uiState == UI_WIFI_LIST) {
    if (ty <= 38) {
      if (tx >= 190 && tx <= 252) {
        wifiCount = 0;
        drawWifiListScreen(true);
        Serial1.println("CMD|SCAN");
      } else if (tx >= 258) {
        Serial1.println("CMD|CANCEL_SETUP");
        returnToClock();
      }
      return;
    }
    int idx = (ty - 46) / 38;
    if (idx >= 0 && idx < wifiCount) {
      selectedSsid = wifiSsids[idx];
      if (!wifiSecure[idx]) {
        uiState = UI_WAITING;
        drawMessageScreen("Dang ket noi...", selectedSsid, 15000, true);
        Serial1.println("CMD|WIFI|" + selectedSsid + "|");
      } else {
        openKeyboard(UI_KB_WIFI, "Wi-Fi: " + selectedSsid, "");
      }
    }
    return;
  }

  // 6. Màn hình Bàn phím (Nhập MK Wi-Fi hoặc MK Admin)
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
          Serial1.println("CMD|WIFI|" + selectedSsid + "|" + kbText);
        } else {
          uiState = UI_WAITING;
          drawMessageScreen("Dang xac thuc...", "admin@test.com", 5000, true);
          Serial1.println("CMD|ADMIN|admin@test.com|" + kbText);
        }
      }
    }
  }
}

void setup() {
  Serial1.setRxBufferSize(1024);
  Serial1.begin(115200, SERIAL_8N1, RX_PIN, TX_PIN);

  tft.init();
  tft.setRotation(1);
  tft.setBrightness(255);

  es3FfatReady = FFat.begin(true);
  es3Prefs.begin("es3_cfg", false);
  if (es3Prefs.getString("last_fw", "") != String(ES3_FW_VERSION)) {
    es3Prefs.putString("last_fw", ES3_FW_VERSION);
    if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) FFat.remove(ES3_OTA_FILE);
    es3Prefs.putString("saved_ver", "");
  }
  if (es3FfatReady && FFat.exists(ES3_OTA_FILE)) {
    es3SavedVer = es3Prefs.getString("saved_ver", "");
  }

  // Đọc mức âm lượng đã lưu và khởi tạo ES8311 + I2S loa
  audioVolume = es3Prefs.getUChar("vol", 18);
  if (audioVolume > 21) audioVolume = 21;
  if (audioVolume > 0) lastNonZeroVol = audioVolume;

  initES8311();
  audio.setPinout(I2S_BCLK, I2S_LRCK, I2S_DOUT, I2S_MCLK);
  audio.setVolume(audioVolume);

  ttsWifiSsid = es3Prefs.getString("wifi_ssid", "");
  ttsWifiPass = es3Prefs.getString("wifi_pass", "");
  if (ttsWifiSsid != "") {
    startTtsWiFiNonBlocking();
  } else {
    Serial1.println("CMD|INFO"); // Yêu cầu ESP32-S3 gửi Wi-Fi sang ngay
  }

  lastPacketAt = millis();
  drawMessageScreen("San sang", "Dang cho ket noi UART", 2500);
}

void loop() {
  audio.loop();

  if (isSpeaking && (millis() - speakStartMs > 400)) {
    if (!audio.isRunning()) {
      if (speakEndAt == 0) {
        speakEndAt = millis() + 200;
      } else if (millis() >= speakEndAt) {
        isSpeaking = false;
        speakEndAt = 0;
        digitalWrite(AUDIO_PA_PIN, LOW); // Tắt ampli tránh nhiễu nền
      }
    } else {
      speakEndAt = 0;
    }
  }

  if (uiState != UI_WAITING && ttsWifiSsid != "" && WiFi.status() != WL_CONNECTED) {
    if (millis() - lastTtsWifiRetry > 20000) {
      startTtsWiFiNonBlocking();
    }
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

  if (uiState == UI_CLOCK && showingMsg && millis() > msgClearAt) {
    showingMsg = false;
    lastDate = "";
    lastTime = "";
    drawClockFrame();
  }

  if (uiState == UI_CLOCK && !showingMsg && !linkLostShown && (millis() - lastPacketAt > 6000)) {
    linkLostShown = true;
    drawFooter("Dang cho tin hieu RFID...", COL_WARN, COL_WARN);
  }
}