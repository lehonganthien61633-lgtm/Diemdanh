#include <LovyanGFX.hpp>
#include <WiFi.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>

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
  UI_WIFI_LIST,
  UI_KB_WIFI,
  UI_KB_ADMIN,
  UI_WAITING,
  UI_OTA_POPUP
};

UiState uiState = UI_CLOCK;

String rxBuf = "";
bool showingMsg = false;
unsigned long msgClearAt = 0;
unsigned long lastPacketAt = 0;
bool linkLostShown = false;

String lastDate = "", lastTime = "", lastMode = "";

// Biến cảm ứng nút ONLINE/OFFLINE
bool btnTouching = false;
bool btnLongTriggered = false;
unsigned long btnTouchStart = 0;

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

// Biến thông báo cập nhật OTA
bool otaHasUpdate = false;
String otaTargetStr = "";
String otaVerStr = "";

const char* kbRow0[3] = { "qwertyuiop", "QWERTYUIOP", "1234567890" };
const char* kbRow1[3] = { "asdfghjkl",  "ASDFGHJKL",  "@#$%&*-_+"  };
const char* kbRow2[3] = { "zxcvbnm",    "ZXCVBNM",    "!?.,/:="    };

// ===== CÁC HÀM VẼ GIAO DIỆN ĐỒNG HỒ =====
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
  tft.fillRoundRect(191, 9, 28, 24, 6, COL_CARD);
  tft.drawRoundRect(191, 9, 28, 24, 6, otaHasUpdate ? COL_CYAN : COL_BORDER);
  tft.drawCircle(cx, cy, 6, COL_TEXT_MAIN);
  tft.fillCircle(cx, cy, 2, COL_TEXT_MAIN);
  for (int i = 0; i < 8; i++) {
    float a = i * 0.7854f;
    tft.fillCircle(cx + (int)(cos(a) * 7), cy + (int)(sin(a) * 7), 1, COL_TEXT_MAIN);
  }
  if (otaHasUpdate) {
    tft.fillCircle(216, 11, 4, COL_ERR);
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
      l1.indexOf("Loi ") >= 0) {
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

// ===== POPUP CẬP NHẬT PHẦN MỀM (OTA) =====
void drawOtaPopup() {
  uiState = UI_OTA_POPUP;
  showingMsg = false;
  tft.fillScreen(COL_BG);

  tft.fillRoundRect(16, 16, 288, 208, 14, COL_CARD);
  tft.drawRoundRect(16, 16, 288, 208, 14, COL_CYAN);

  // Nút đóng X
  tft.fillRoundRect(272, 22, 26, 24, 6, COL_ERR_DARK);
  tft.drawRoundRect(272, 22, 26, 24, 6, COL_ERR);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("X", 285, 34, &fonts::Font2);

  tft.setTextColor(COL_CYAN, COL_CARD);
  tft.drawString("CAP NHAT PHAN MEM", 146, 34, &fonts::Font2);
  tft.drawFastHLine(28, 52, 264, COL_BORDER);

  if (!otaHasUpdate) {
    tft.setTextColor(COL_TEXT_MUTED, COL_CARD);
    tft.drawString("Khong co ban cap nhat moi", 160, 130, &fonts::Font2);
    return;
  }

  String devLabel = (otaTargetStr == "es3") ? "Man hinh ES3C28P" : "Mach ESP32-S3 RFID";
  tft.setTextColor(COL_TEXT_MAIN, COL_CARD);
  tft.drawString(devLabel + " - v" + otaVerStr, 160, 76, &fonts::Font2);

  // Nút 1: Chỉ tải phần mềm (Lưu vào thẻ SD)
  tft.fillRoundRect(28, 104, 264, 42, 10, COL_SYS_DARK);
  tft.drawRoundRect(28, 104, 264, 42, 10, COL_SYS);
  tft.setTextColor(COL_TEXT_MAIN, COL_SYS_DARK);
  tft.drawString("Chi tai phan mem (SD)", 160, 125, &fonts::Font2);

  // Nút 2: Vừa tải vừa nạp ngay
  tft.fillRoundRect(28, 158, 264, 42, 10, COL_OK_DARK);
  tft.drawRoundRect(28, 158, 264, 42, 10, COL_OK);
  tft.setTextColor(COL_OK, COL_OK_DARK);
  tft.drawString("Vua tai vua nap ngay", 160, 179, &fonts::Font2);
}

// ES3C28P tự kết nối Wi-Fi tạm thời để tải & nạp OTA cho chính nó
void performSelfOTA(String ssid, String pass, String url) {
  uiState = UI_WAITING;
  drawMessageScreen("Dang ket noi Wi-Fi", ssid, 15000, true);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(200);
  }
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect(true);
    uiState = UI_CLOCK;
    drawMessageScreen("Loi ket noi Wi-Fi", "Khong the nap OTA", 3000);
    return;
  }

  drawMessageScreen("Dang nap ES3C28P", "Khong tat nguon!", 30000, true);
  WiFiClientSecure client;
  client.setInsecure();
  httpUpdate.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  t_httpUpdate_return ret = httpUpdate.update(client, url);
  if (ret == HTTP_UPDATE_FAILED) {
    WiFi.disconnect(true);
    uiState = UI_CLOCK;
    drawMessageScreen("Nap OTA That bai", "Kiem tra link .bin", 3000);
  }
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

    String name = wifiSsids[i];
    if (name.length() > 26) name = name.substring(0, 25) + "..";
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
  if (title.length() > 28) title = title.substring(0, 27) + "..";
  tft.drawString(title, 10, 17, &fonts::Font2);

  tft.fillRoundRect(264, 4, 50, 26, 6, COL_ERR_DARK);
  tft.drawRoundRect(264, 4, 50, 26, 6, COL_ERR);
  tft.setTextColor(COL_ERR, COL_ERR_DARK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("Huy", 289, 17, &fonts::Font2);

  drawKbInputBox();
  drawKeyboardKeys();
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
      if (dur > 10000) dur = 10000;
      drawMessageScreen(l1, l2, dur);
    }
  } else if (line == "SETUP|START") {
    if (uiState == UI_CLOCK) {
      wifiCount = 0;
      drawWifiListScreen(true);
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
    uiState = UI_CLOCK;
    showingMsg = false;
    lastDate = ""; lastTime = "";
    drawClockFrame();
  } else if (line == "ADMIN|FAIL") {
    drawMessageScreen("Sai mat khau!", "Thu lai MK Admin", 2000, true);
    delay(2000);
    openKeyboard(UI_KB_ADMIN, "MK Admin (admin@test.com):", "");
  } else if (line.startsWith("OTA|NOTIFY|")) {
    int p = line.indexOf('|', 11);
    if (p > 0) {
      otaTargetStr = line.substring(11, p);
      otaVerStr = line.substring(p + 1);
      otaHasUpdate = true;
      if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
    }
  } else if (line == "OTA|CLEAR") {
    otaHasUpdate = false;
    if (uiState == UI_CLOCK && !showingMsg) drawGearIcon();
  } else if (line.startsWith("OTA|DO|")) {
    int p1 = line.indexOf('|', 7);
    int p2 = line.indexOf('|', p1 + 1);
    if (p1 > 0 && p2 > 0) {
      performSelfOTA(line.substring(7, p1), line.substring(p1 + 1, p2), line.substring(p2 + 1));
    }
  }
}

// ===== XỬ LÝ CẢM ỨNG =====
void handleTouch() {
  uint16_t tx = 0, ty = 0;
  bool touched = tft.getTouch(&tx, &ty);

  // 1. Màn hình đồng hồ: Nút bánh răng & Nút ONLINE/OFFLINE
  if (uiState == UI_CLOCK) {
    if (showingMsg) return;
    if (touched) {
      if (!btnTouching && tx >= 184 && tx <= 221 && ty <= 48) {
        kbWasTouched = true;
        lastTouchMs = millis();
        drawOtaPopup();
        return;
      }
      if (!btnTouching && tx >= 224 && tx <= 320 && ty <= 48) {
        btnTouching = true;
        btnLongTriggered = false;
        btnTouchStart = millis();
        if (lastMode != "") drawModeBadge(lastMode, true);
      } else if (btnTouching && !btnLongTriggered) {
        if (millis() - btnTouchStart >= 3000) {
          btnLongTriggered = true;
          Serial1.println("CMD|SETUP");
          wifiCount = 0;
          drawWifiListScreen(true);
        }
      }
    } else if (btnTouching) {
      unsigned long dur = millis() - btnTouchStart;
      if (!btnLongTriggered && dur >= 40 && dur < 1500) {
        Serial1.println("CMD|TOGGLE");
      }
      if (!showingMsg && lastMode != "") drawModeBadge(lastMode, false);
      btnTouching = false;
      btnLongTriggered = false;
    }
    return;
  }

  // Debounce cho các màn hình Popup / Setup / Bàn phím
  if (!touched) {
    kbWasTouched = false;
    return;
  }
  if (kbWasTouched || (millis() - lastTouchMs < 180)) return;
  kbWasTouched = true;
  lastTouchMs = millis();

  // 2. Popup cập nhật OTA
  if (uiState == UI_OTA_POPUP) {
    if (tx >= 265 && ty <= 55) { // Nút đóng X
      uiState = UI_CLOCK;
      lastDate = ""; lastTime = "";
      drawClockFrame();
    } else if (otaHasUpdate && tx >= 28 && tx <= 292) {
      if (ty >= 104 && ty <= 146) { // Chỉ tải phần mềm về SD
        Serial1.println("CMD|OTA|DOWNLOAD");
        uiState = UI_CLOCK;
        drawMessageScreen("Dang gui lenh...", "Tai phan mem ve SD", 2500);
      } else if (ty >= 158 && ty <= 200) { // Vừa tải vừa nạp ngay
        Serial1.println("CMD|OTA|FLASH");
        uiState = UI_CLOCK;
        drawMessageScreen("Dang chuan bi...", "Vua tai vua nap OTA", 4000);
      }
    }
    return;
  }

  // 3. Màn hình chọn Wi-Fi
  if (uiState == UI_WIFI_LIST) {
    if (ty <= 38) {
      if (tx >= 190 && tx <= 252) {
        wifiCount = 0;
        drawWifiListScreen(true);
        Serial1.println("CMD|SCAN");
      } else if (tx >= 258) {
        Serial1.println("CMD|CANCEL_SETUP");
        uiState = UI_CLOCK;
        lastDate = ""; lastTime = "";
        drawClockFrame();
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

  // 4. Màn hình Bàn phím (Nhập MK Wi-Fi hoặc MK Admin)
  if (uiState == UI_KB_WIFI || uiState == UI_KB_ADMIN) {
    if (ty <= 34 && tx >= 260) {
      drawWifiListScreen(false);
      return;
    }
    if (ty >= 78 && ty <= 113) {
      int col = (tx - 2) / 32;
      if (col >= 0 && col < 10) { kbText += kbRow0[kbMode][col]; drawKbInputBox(); }
    }
    else if (ty >= 117 && ty <= 152) {
      int col = (tx - 18) / 32;
      if (col >= 0 && col < 9) { kbText += kbRow1[kbMode][col]; drawKbInputBox(); }
    }
    else if (ty >= 156 && ty <= 191) {
      if (tx <= 46) {
        kbMode = (kbMode == 1) ? 0 : 1;
        drawKeyboardKeys();
      } else if (tx >= 274) {
        if (kbText.length() > 0) { kbText.remove(kbText.length() - 1); drawKbInputBox(); }
      } else {
        int col = (tx - 49) / 32;
        if (col >= 0 && col < 7) { kbText += kbRow2[kbMode][col]; drawKbInputBox(); }
      }
    }
    else if (ty >= 195 && ty <= 234) {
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
  Serial.begin(115200);
  Serial1.begin(115200, SERIAL_8N1, RX_PIN, TX_PIN);

  tft.init();
  tft.setRotation(1);
  tft.setBrightness(255);

  lastPacketAt = millis();
  drawMessageScreen("San sang", "Dang cho ket noi UART", 2500);
}

void loop() {
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\n') {
      handleLine(rxBuf);
      rxBuf = "";
    } else if (c != '\r') {
      if (rxBuf.length() < 256) rxBuf += c;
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