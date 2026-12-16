#include <Arduino.h>
#include <M5Cardputer.h>
#include <SPI.h>
#include <SD.h>
#include <Preferences.h>

// Keep receiver code enabled. Arduino-IRremote uses ESP32 LEDC carrier output
// alongside its independent IR receive sampler; the separate RX sensor is
// required for actual incoming-signal detection.
#define NO_LED_FEEDBACK_CODE
#include <IRremote.hpp>

#include <algorithm>
#include <vector>

// Cardputer ADV pinout from M5Stack's official documentation.
static constexpr int PIN_IR_INTERNAL = 44;
static constexpr int PIN_GROVE_Y = 2;  // HY2.0 yellow wire
static constexpr int PIN_GROVE_W = 1;  // HY2.0 white wire
static constexpr int PIN_IR_RX = PIN_GROVE_W;
static constexpr int PIN_SD_SCK = 40;
static constexpr int PIN_SD_MISO = 39;
static constexpr int PIN_SD_MOSI = 14;
static constexpr int PIN_SD_CS = 12;
static constexpr char DB_PATH[] = "/IRRemote/remotes.csv";
static constexpr size_t MAX_CODES_PER_BRAND = 220;

Preferences prefs;
bool sdReady = false;
uint8_t txPin = PIN_GROVE_Y;
size_t dbRows = 0;
uint32_t rxCount = 0;
uint32_t ignoreRxUntil = 0;
String lastRxProtocol = "No signal yet";
String lastRxAddress = "--";
String lastRxCommand = "--";
String lastRxBits = "--";

struct RemoteCode {
  String category;
  String brand;
  String model;
  String functionName;
  String protocolName;
  uint16_t address = 0;
  uint16_t command = 0;
  uint8_t bits = 32;
};

struct CsvFields {
  String f[8];
  bool valid = false;
};

std::vector<String> brands;
std::vector<RemoteCode> codes;
String selectedCategory;
String selectedBrand;
String brandFilter;
int selectedIndex = 0;
int firstVisible = 0;

// 0 = home, 1 = brand list, 2 = command list, 3 = settings,
// 4 = power-code scanner, 5 = IR receiver monitor.
int view = 0;
String scanCategory = "tv";
int scanIndex = 0;
int scanTotal = 0;
RemoteCode scanCurrent;
bool scanHasCurrent = false;

auto &display = M5Cardputer.Display;

bool sendRemoteCode(const RemoteCode &code);
void refreshView();

String pinName(uint8_t pin) {
  if (pin == PIN_IR_INTERNAL) return "Internal GPIO44";
  if (pin == PIN_GROVE_W) return "Grove White GPIO1";
  if (pin == PIN_GROVE_Y) return "Grove Yellow GPIO2";
  return "GPIO" + String(pin);
}

String categoryName(const String &key) {
  if (key == "tv") return "TVs";
  if (key == "projector") return "Projectors";
  if (key == "audio") return "Audio / Video";
  return "All remotes";
}

String hexValue(uint64_t value) {
  char buf[19];
  snprintf(buf, sizeof(buf), "0x%llX", (unsigned long long)value);
  return String(buf);
}

bool supportedProtocol(const String &name) {
  String p = name;
  p.toUpperCase();
  return p == "NEC" || p == "NECEXT" || p == "NEC42" || p == "NEC2" ||
         p == "SAMSUNG" || p == "SAMSUNG32" || p == "SAMSUNG48" ||
         p == "SONY" || p == "SIRC" || p == "SIRC15" || p == "SIRC20" ||
         p == "RC5" || p == "RC6" || p == "LG" || p == "JVC" ||
         p == "PANASONIC" || p == "KASEIKYO" || p == "DENON" ||
         p == "SHARP" || p == "ONKYO";
}

bool isPowerFunction(const String &name) {
  String n = name;
  n.toLowerCase();
  n.trim();
  return n == "power" || n == "power toggle" || n == "power on/off" ||
         n == "on" || n == "off" || n == "standby" || n == "poweron" ||
         n == "poweroff" || n.indexOf("power") >= 0 ||
         n.indexOf("standby") >= 0;
}

CsvFields parseFields(String line) {
  CsvFields out;
  line.trim();
  if (line.length() == 0 || line[0] == '#') return out;
  int start = 0;
  for (int i = 0; i < 8; ++i) {
    int sep = line.indexOf(';', start);
    if (i == 7) {
      out.f[i] = line.substring(start);
    } else {
      if (sep < 0) return out;
      out.f[i] = line.substring(start, sep);
      start = sep + 1;
    }
    out.f[i].trim();
  }
  out.valid = true;
  return out;
}

bool parseCodeLine(const String &line, RemoteCode &out) {
  CsvFields f = parseFields(line);
  if (!f.valid) return false;
  if (f.f[0] == "category") return false;
  out.category = f.f[0];
  out.brand = f.f[1];
  out.model = f.f[2];
  out.functionName = f.f[3];
  out.protocolName = f.f[4];
  out.address = (uint16_t)strtoul(f.f[5].c_str(), nullptr, 0);
  out.command = (uint16_t)strtoul(f.f[6].c_str(), nullptr, 0);
  out.bits = (uint8_t)constrain(f.f[7].toInt(), 1, 64);
  return out.brand.length() && out.protocolName.length();
}

bool categoryMatches(const String &rowCategory, const String &wanted) {
  return wanted.length() == 0 || rowCategory.equalsIgnoreCase(wanted);
}

void scanDatabaseCount() {
  dbRows = 0;
  if (!sdReady) return;
  File file = SD.open(DB_PATH, FILE_READ);
  if (!file) return;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    RemoteCode code;
    if (parseCodeLine(line, code)) ++dbRows;
  }
  file.close();
}

int countPowerCandidates(const String &category) {
  if (!sdReady) return 0;
  int count = 0;
  File file = SD.open(DB_PATH, FILE_READ);
  if (!file) return 0;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    RemoteCode code;
    if (!parseCodeLine(line, code)) continue;
    if (!categoryMatches(code.category, category) ||
        !isPowerFunction(code.functionName) ||
        !supportedProtocol(code.protocolName)) continue;
    ++count;
  }
  file.close();
  return count;
}

bool readPowerCandidate(const String &category, int wantedIndex, RemoteCode &out) {
  if (!sdReady || wantedIndex < 0) return false;
  int current = 0;
  File file = SD.open(DB_PATH, FILE_READ);
  if (!file) return false;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    RemoteCode code;
    if (!parseCodeLine(line, code)) continue;
    if (!categoryMatches(code.category, category) ||
        !isPowerFunction(code.functionName) ||
        !supportedProtocol(code.protocolName)) continue;
    if (current++ == wantedIndex) {
      out = code;
      file.close();
      return true;
    }
  }
  file.close();
  return false;
}

void saveConfirmedPowerCode(const RemoteCode &code) {
  if (!sdReady) return;
  if (!SD.exists("/IRRemote")) SD.mkdir("/IRRemote");
  bool exists = SD.exists("/IRRemote/confirmed.csv");
  File file = SD.open("/IRRemote/confirmed.csv", FILE_APPEND);
  if (!file) return;
  if (!exists) file.println("category;brand;model;function;protocol;address;command;bits");
  file.printf("%s;%s;%s;%s;%s;0x%X;0x%X;%u\n",
              code.category.c_str(), code.brand.c_str(), code.model.c_str(),
              code.functionName.c_str(), code.protocolName.c_str(),
              code.address, code.command, code.bits);
  file.close();
}

void beginPowerScan(const String &category) {
  scanCategory = category;
  scanIndex = 0;
  scanTotal = countPowerCandidates(scanCategory);
  scanHasCurrent = readPowerCandidate(scanCategory, scanIndex, scanCurrent);
  view = 4;
  if (scanHasCurrent) {
    sendRemoteCode(scanCurrent);
    ignoreRxUntil = millis() + 180;
  }
  refreshView();
}

void nextPowerCandidate(int direction) {
  if (scanTotal <= 0) return;
  scanIndex += direction;
  if (scanIndex < 0) scanIndex = scanTotal - 1;
  if (scanIndex >= scanTotal) scanIndex = 0;
  scanHasCurrent = readPowerCandidate(scanCategory, scanIndex, scanCurrent);
  if (scanHasCurrent) {
    sendRemoteCode(scanCurrent);
    ignoreRxUntil = millis() + 180;
  }
  refreshView();
}

bool loadBrandList(const String &category) {
  brands.clear();
  if (!sdReady) return false;
  File file = SD.open(DB_PATH, FILE_READ);
  if (!file) return false;
  while (file.available()) {
    String line = file.readStringUntil('\n');
    RemoteCode code;
    if (!parseCodeLine(line, code) || !categoryMatches(code.category, category)) continue;
    bool found = false;
    for (const String &b : brands) {
      if (b.equalsIgnoreCase(code.brand)) { found = true; break; }
    }
    if (!found) brands.push_back(code.brand);
  }
  file.close();
  std::sort(brands.begin(), brands.end(), [](const String &a, const String &b) {
    return a.compareTo(b) < 0;
  });
  brandFilter = "";
  selectedIndex = 0;
  firstVisible = 0;
  return true;
}

std::vector<String> filteredBrands() {
  std::vector<String> out;
  String lowerFilter = brandFilter;
  lowerFilter.toLowerCase();
  for (const String &brand : brands) {
    String lowerBrand = brand;
    lowerBrand.toLowerCase();
    if (!lowerFilter.length() || lowerBrand.indexOf(lowerFilter) >= 0) out.push_back(brand);
  }
  return out;
}

bool loadCodesForBrand(const String &category, const String &brand) {
  codes.clear();
  if (!sdReady) return false;
  File file = SD.open(DB_PATH, FILE_READ);
  if (!file) return false;
  while (file.available() && codes.size() < MAX_CODES_PER_BRAND) {
    String line = file.readStringUntil('\n');
    RemoteCode code;
    if (!parseCodeLine(line, code)) continue;
    if (!categoryMatches(code.category, category)) continue;
    if (!code.brand.equalsIgnoreCase(brand)) continue;
    codes.push_back(code);
  }
  file.close();
  std::sort(codes.begin(), codes.end(), [](const RemoteCode &a, const RemoteCode &b) {
    int c = a.functionName.compareTo(b.functionName);
    if (c != 0) return c < 0;
    return a.model.compareTo(b.model) < 0;
  });
  selectedIndex = 0;
  firstVisible = 0;
  return !codes.empty();
}

void drawHeader(const String &title, const String &subtitle = "") {
  display.fillScreen(TFT_BLACK);
  display.setTextSize(1);
  display.setTextColor(TFT_GREEN, TFT_BLACK);
  display.drawString("IR POCKET REMOTE", 4, 2);
  display.setTextColor(TFT_DARKGREY, TFT_BLACK);
  display.drawRightString("ADV", 236, 2);
  display.drawFastHLine(4, 15, 232, TFT_DARKGREEN);
  display.setTextColor(TFT_CYAN, TFT_BLACK);
  display.drawString(title, 4, 20);
  if (subtitle.length()) {
    display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display.drawString(subtitle, 4, 33);
  }
}

void drawFooter(const String &left = " ,/. MOVE   ENTER SELECT", const String &right = "DEL BACK") {
  display.drawFastHLine(4, 119, 232, TFT_DARKGREEN);
  display.setTextColor(TFT_DARKGREY, TFT_BLACK);
  display.drawString(left, 4, 123);
  display.drawRightString(right, 236, 123);
}

void drawHome() {
  drawHeader("UNIVERSAL IR", "TVs / projectors / AV devices");
  const char *items[] = {"TV remote library", "Projector library", "Audio / Video", "All remotes",
                         "Scan TV power codes", "Scan projector power", "IR receiver monitor", "I/O settings"};
  for (int i = 0; i < 8; ++i) {
    int y = 37 + i * 9;
    if (i == selectedIndex) {
      display.fillRect(3, y - 1, 234, 9, 0x0320);
      display.setTextColor(TFT_WHITE, 0x0320);
    } else {
      display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    }
    display.drawString(String(i + 1) + ". " + items[i], 7, y);
  }
  display.setTextColor(TFT_DARKGREY, TFT_BLACK);
  display.drawString("TX " + pinName(txPin) + "   RX Grove GPIO1", 4, 111);
  drawFooter(" ,/. MOVE   ENTER OPEN", "DB " + String(dbRows));
}

void drawBrandList() {
  std::vector<String> visible = filteredBrands();
  drawHeader(categoryName(selectedCategory), String(visible.size()) + " brands  Filter: " + (brandFilter.length() ? brandFilter : "(type to search)"));
  if (!sdReady) {
    display.setTextColor(TFT_RED, TFT_BLACK);
    display.drawString("SD card not ready", 5, 58);
    drawFooter();
    return;
  }
  if (visible.empty()) {
    display.setTextColor(TFT_YELLOW, TFT_BLACK);
    display.drawString("No matching brands", 5, 60);
    display.setTextColor(TFT_DARKGREY, TFT_BLACK);
    display.drawString("Press * to clear filter", 5, 77);
    drawFooter("TYPE TO FILTER", "DEL BACK");
    return;
  }
  if (selectedIndex >= (int)visible.size()) selectedIndex = visible.size() - 1;
  if (selectedIndex < 0) selectedIndex = 0;
  if (selectedIndex < firstVisible) firstVisible = selectedIndex;
  if (selectedIndex >= firstVisible + 5) firstVisible = selectedIndex - 4;
  for (int row = 0; row < 5 && firstVisible + row < (int)visible.size(); ++row) {
    int idx = firstVisible + row;
    int y = 51 + row * 13;
    bool active = idx == selectedIndex;
    if (active) {
      display.fillRect(3, y - 1, 234, 12, 0x0320);
      display.setTextColor(TFT_WHITE, 0x0320);
    } else display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display.drawString(visible[idx], 7, y);
  }
  drawFooter("TYPE FILTER  * CLEAR", "DEL BACK");
}

void drawCodeList() {
  drawHeader(selectedBrand, String(codes.size()) + " commands (max " + String(MAX_CODES_PER_BRAND) + ")");
  if (codes.empty()) {
    display.setTextColor(TFT_YELLOW, TFT_BLACK);
    display.drawString("No supported parsed codes", 5, 58);
    drawFooter();
    return;
  }
  if (selectedIndex >= (int)codes.size()) selectedIndex = codes.size() - 1;
  if (selectedIndex < 0) selectedIndex = 0;
  if (selectedIndex < firstVisible) firstVisible = selectedIndex;
  if (selectedIndex >= firstVisible + 5) firstVisible = selectedIndex - 4;
  for (int row = 0; row < 5 && firstVisible + row < (int)codes.size(); ++row) {
    int idx = firstVisible + row;
    const RemoteCode &code = codes[idx];
    int y = 51 + row * 13;
    bool active = idx == selectedIndex;
    if (active) {
      display.fillRect(3, y - 1, 234, 12, 0x0320);
      display.setTextColor(TFT_WHITE, 0x0320);
    } else display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    String label = code.functionName + "  " + code.model;
    if (label.length() > 33) label = label.substring(0, 33);
    display.drawString(label, 7, y);
  }
  drawFooter("ENTER SEND SELECTED", "DEL BACK");
}

void drawSettings() {
  drawHeader("IR OUTPUT", "Select which signal pin drives your IR module");
  // GPIO1 is reserved for the external IR receiver while RX monitoring is on.
  const uint8_t pins[] = {PIN_GROVE_Y, PIN_IR_INTERNAL};
  const char *desc[] = {"External Grove Y / GPIO2", "Built-in IR / GPIO44"};
  int active = 0;
  for (int i = 0; i < 2; ++i) if (pins[i] == txPin) active = i;
  for (int i = 0; i < 2; ++i) {
    int y = 58 + i * 18;
    if (i == active) {
      display.fillRect(3, y - 1, 234, 15, 0x0320);
      display.setTextColor(TFT_WHITE, 0x0320);
    } else display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display.drawString(String(i == active ? "> " : "  ") + desc[i], 7, y);
  }
  display.setTextColor(TFT_YELLOW, TFT_BLACK);
  display.drawString("RX receiver: Grove W / GPIO1", 4, 104);
  drawFooter(" ,/. CHANGE   ENTER SAVE", "DEL BACK");
}

void drawPowerScanner() {
  drawHeader("POWER SCANNER", categoryName(scanCategory));
  display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  display.drawString("TX " + pinName(txPin) + " RX1 " + String(rxCount), 4, 43);
  if (!sdReady) {
    display.setTextColor(TFT_RED, TFT_BLACK);
    display.drawString("SD card not ready", 4, 65);
  } else if (scanTotal == 0 || !scanHasCurrent) {
    display.setTextColor(TFT_YELLOW, TFT_BLACK);
    display.drawString("No supported POWER codes", 4, 62);
    display.drawString("Check /IRRemote/remotes.csv", 4, 78);
  } else {
    display.setTextColor(TFT_CYAN, TFT_BLACK);
    display.drawString("CODE " + String(scanIndex + 1) + " / " + String(scanTotal), 4, 58);
    int barWidth = (int)((long)(scanIndex + 1) * 224 / max(1, scanTotal));
    display.drawRect(4, 72, 224, 7, TFT_DARKGREY);
    display.fillRect(4, 72, max(2, barWidth), 7, TFT_GREEN);
    display.setTextColor(TFT_WHITE, TFT_BLACK);
    String brand = scanCurrent.brand;
    if (brand.length() > 25) brand = brand.substring(0, 25);
    display.drawString(brand + " / " + scanCurrent.model.substring(0, min((int)scanCurrent.model.length(), 16)), 4, 84);
    display.setTextColor(TFT_YELLOW, TFT_BLACK);
    display.drawString(scanCurrent.protocolName + "  " + hexValue(scanCurrent.command), 4, 98);
    display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display.drawString("Did it respond? ENTER=YES  .=NEXT", 4, 109);
  }
  drawFooter(", PREV   . NEXT / SEND", "DEL EXIT");
}

void drawReceiverMonitor() {
  drawHeader("IR RECEIVER", "Listening on Grove white / GPIO1");
  display.setTextColor(TFT_GREEN, TFT_BLACK);
  display.drawString("RX ACTIVE   SIGNALS: " + String(rxCount), 4, 45);
  display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  display.drawString("Protocol: " + lastRxProtocol, 4, 63);
  display.drawString("Address:  " + lastRxAddress, 4, 78);
  display.drawString("Command:  " + lastRxCommand, 4, 93);
  display.drawString("Bits: " + lastRxBits, 4, 108);
  drawFooter("POINT A REMOTE AT RX", "DEL BACK");
}

void refreshView() {
  if (view == 0) drawHome();
  else if (view == 1) drawBrandList();
  else if (view == 2) drawCodeList();
  else if (view == 3) drawSettings();
  else if (view == 4) drawPowerScanner();
  else drawReceiverMonitor();
}

bool sendRemoteCode(const RemoteCode &code) {
  decode_type_t proto = UNKNOWN;
  String p = code.protocolName;
  p.toUpperCase();
  if (p == "NEC") proto = NEC;
  else if (p == "NECEXT") proto = ONKYO;
  else if (p == "NEC42") proto = NEC;
  else if (p == "NEC2") proto = NEC2;
  else if (p == "SAMSUNG" || p == "SAMSUNG32") proto = SAMSUNG;
  else if (p == "SAMSUNG48") proto = SAMSUNG48;
  else if (p == "SONY" || p == "SIRC" || p == "SIRC15" || p == "SIRC20") proto = SONY;
  else if (p == "RC5") proto = RC5;
  else if (p == "RC6") proto = RC6;
  else if (p == "LG") proto = LG;
  else if (p == "JVC") proto = JVC;
  else if (p == "PANASONIC" || p == "KASEIKYO") proto = PANASONIC;
  else if (p == "DENON") proto = DENON;
  else if (p == "SHARP") proto = SHARP;
  else if (p == "ONKYO") proto = ONKYO;

  if (proto == UNKNOWN) return false;

  IRData ir = {};
  ir.protocol = proto;
  ir.address = code.address;
  ir.command = code.command;
  ir.numberOfBits = code.bits;
  ir.flags = IRDATA_FLAGS_EMPTY;
  return IrSender.write(&ir, 0) > 0;
}

void showSent(const RemoteCode &code, bool ok) {
  drawHeader(ok ? "IR SENT" : "UNSUPPORTED", code.brand + " / " + code.functionName);
  display.setTextColor(ok ? TFT_GREEN : TFT_RED, TFT_BLACK);
  display.drawString(ok ? "Signal transmitted" : "Protocol not supported", 5, 62);
  display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  display.drawString("Protocol: " + code.protocolName, 5, 81);
  display.drawString("TX: " + pinName(txPin), 5, 97);
  delay(650);
  drawCodeList();
}

void serviceIrReceiver() {
  if (!IrReceiver.decode()) return;
  const IRData &data = IrReceiver.decodedIRData;
  // Ignore the receiver's likely optical pickup of our own emitter during
  // and immediately after a send. This is not a TV acknowledgement filter.
  if ((int32_t)(millis() - ignoreRxUntil) >= 0 &&
      (data.flags & IRDATA_FLAGS_IS_REPEAT) == 0) {
    ++rxCount;
    lastRxProtocol = String(IrReceiver.getProtocolString());
    lastRxAddress = hexValue(data.address);
    lastRxCommand = hexValue(data.command);
    lastRxBits = String(data.numberOfBits);
    if (view == 5) drawReceiverMonitor();
    else if (view == 4) drawPowerScanner();
  }
  IrReceiver.resume();
}

void changeTxPin(int delta) {
  // GPIO1 is reserved for RX, so never select it as TX at the same time.
  const uint8_t pins[] = {PIN_GROVE_Y, PIN_IR_INTERNAL};
  int idx = 0;
  for (int i = 0; i < 2; ++i) if (pins[i] == txPin) idx = i;
  idx = (idx + delta + 2) % 2;
  txPin = pins[idx];
  prefs.putUChar("txpin", txPin);
  IrSender.setSendPin(txPin);
}

void onEnter() {
  if (view == 0) {
    if (selectedIndex == 7) {
      view = 3;
      refreshView();
      return;
    }
    if (selectedIndex == 4) { beginPowerScan("tv"); return; }
    if (selectedIndex == 5) { beginPowerScan("projector"); return; }
    if (selectedIndex == 6) { view = 5; refreshView(); return; }
    if (selectedIndex == 0) selectedCategory = "tv";
    else if (selectedIndex == 1) selectedCategory = "projector";
    else if (selectedIndex == 2) selectedCategory = "audio";
    else selectedCategory = "";
    if (loadBrandList(selectedCategory)) {
      view = 1;
    } else {
      view = 1;
    }
    refreshView();
  } else if (view == 1) {
    std::vector<String> visible = filteredBrands();
    if (selectedIndex < 0 || selectedIndex >= (int)visible.size()) return;
    selectedBrand = visible[selectedIndex];
    loadCodesForBrand(selectedCategory, selectedBrand);
    view = 2;
    refreshView();
  } else if (view == 2) {
    if (selectedIndex < 0 || selectedIndex >= (int)codes.size()) return;
    bool ok = sendRemoteCode(codes[selectedIndex]);
    showSent(codes[selectedIndex], ok);
  } else if (view == 3) {
    prefs.putUChar("txpin", txPin);
    IrSender.setSendPin(txPin);
    view = 0;
    refreshView();
  } else if (view == 4) {
    if (scanHasCurrent) {
      saveConfirmedPowerCode(scanCurrent);
      drawHeader("MATCH SAVED", scanCurrent.brand + " / " + scanCurrent.model);
      display.setTextColor(TFT_GREEN, TFT_BLACK);
      display.drawString("Saved to confirmed.csv", 4, 65);
      display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
      display.drawString("This is a user-confirmed match.", 4, 83);
      delay(900);
    }
    view = 0;
    selectedIndex = (scanCategory == "projector") ? 5 : 4;
    refreshView();
  }
}

void handleKeys() {
  if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) return;
  Keyboard_Class::KeysState state = M5Cardputer.Keyboard.keysState();

  if (state.del) {
    if (view == 2) view = 1;
    else if (view == 1) { view = 0; brandFilter = ""; }
    else if (view == 3 || view == 4 || view == 5) view = 0;
    else { brandFilter = ""; }
    selectedIndex = 0;
    firstVisible = 0;
    refreshView();
    return;
  }

  for (char c : state.word) {
    if (c == ',') {
      if (view == 3) changeTxPin(-1);
      else if (view == 4) nextPowerCandidate(-1);
      else if (selectedIndex > 0) --selectedIndex;
      refreshView();
    } else if (c == '.') {
      int maxIndex = 0;
      if (view == 0) maxIndex = 7;
      else if (view == 1) maxIndex = (int)filteredBrands().size() - 1;
      else if (view == 2) maxIndex = (int)codes.size() - 1;
      else maxIndex = 2;
      if (view == 3) changeTxPin(1);
      else if (view == 4) nextPowerCandidate(1);
      else if (selectedIndex < maxIndex) ++selectedIndex;
      refreshView();
    } else if (view == 1 && c == '*') {
      brandFilter = "";
      selectedIndex = 0;
      firstVisible = 0;
      refreshView();
    } else if ((view == 1) && (isalnum((unsigned char)c) || c == '-' || c == '_')) {
      if (brandFilter.length() < 18) brandFilter += (char)tolower((unsigned char)c);
      selectedIndex = 0;
      firstVisible = 0;
      refreshView();
    }
  }

  if (state.enter) onEnter();
}

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  display.setRotation(0);
  if (display.width() < display.height()) display.setRotation(3);
  display.setTextSize(1);
  display.setTextColor(TFT_GREEN, TFT_BLACK);

  prefs.begin("irremote", false);
  txPin = prefs.getUChar("txpin", PIN_GROVE_Y);
  if (txPin != PIN_GROVE_Y && txPin != PIN_IR_INTERNAL) txPin = PIN_GROVE_Y;

  IrSender.begin(txPin);
  IrSender.setSendPin(txPin);
  IrReceiver.begin(PIN_IR_RX);

  SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  sdReady = SD.begin(PIN_SD_CS, SPI, 25000000);
  if (sdReady) scanDatabaseCount();

  selectedIndex = 0;
  view = 0;
  refreshView();
}

void loop() {
  M5Cardputer.update();
  serviceIrReceiver();
  handleKeys();
  delay(8);
}
