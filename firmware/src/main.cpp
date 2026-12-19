// TV off for the M5Stack CoreS3 with an M5Stack IR Unit on Port A.
//
// A TV-B-Gone that tries the TVs it can see first. It listens over Bluetooth and Wi-Fi for
// smart TVs nearby and lists them. One press of Go sends the power codes for those TVs first,
// then the rest of TV-B-Gone's list, so any TV in range turns off, the likely ones in seconds.
// Stop ends it at any point.
//
// The codes are TV-B-Gone's, by Mitch Altman and Limor Fried, Arduino port by Ken Shirriff
// (CC BY-SA 2.5): the full list in codes.h, and the ones named by make in tv_codes.h. They're
// sent with the IRremote library.
//
// Serial: "shot" sends the screen to tools/screenshot.py; "tap X Y" touches it; "heard" lists
// the TVs found; "check" sends every named code and "checklist" every code in TV-B-Gone's
// list, printing what the unit's own receiver decoded; "ir" says whether the IR Unit is plugged in.

#include <M5Unified.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <IRremote.hpp>
#include "codes.h"
#include "tv_codes.h"

static const int IR_TX = 2;                         // Port A yellow wire: the unit's IR LED
static const int IR_RX = 1;                         // Port A white wire: the unit's IR receiver
static const int W = 240, H = 320;
static const uint16_t GO = 0x0560, STOP = 0xB000, GREY = 0x8410;
static const uint32_t GAP_MS = 205;                 // between codes, as TV-B-Gone

// Which of TV-B-Gone's lists to send. The European one (the default) is for Europe, the Middle
// East, Australia, New Zealand and parts of Africa and South America; the North American one is
// for North America, Asia and the rest of the world. Build with -DTV_REGION_NA for that one.
#ifdef TV_REGION_NA
static const IrCode *const *LIST = NA_CODES;
static const int LIST_N = NA_COUNT;
#else
static const IrCode *const *LIST = EU_CODES;
static const int LIST_N = EU_COUNT;
#endif

// ---- is the IR Unit plugged in? ----

// The unit's receiver holds its output high when idle. With a pull-down on the pin, a plugged-in
// unit still reads high and an empty Port A reads low. A burst of IR pulls the line low for a
// moment, so most samples high counts as plugged in.
static bool irPlugged = true;
static int irMillivolts = 0;                        // for "ir"

static void checkIr() {
  pinMode(IR_RX, INPUT_PULLDOWN);
  delayMicroseconds(300);
  int high = 0;
  for (int i = 0; i < 8; i++) { high += digitalRead(IR_RX); delayMicroseconds(100); }
  irMillivolts = analogReadMilliVolts(IR_RX);
  pinMode(IR_RX, INPUT);
  irPlugged = high >= 6;
}

// ---- sending ----

static void sendNamed(const Power &p) {
  switch (p.proto) {
    case P_NEC: IrSender.sendNEC(p.address, p.command, 1); break;
    case P_NECX: IrSender.sendOnkyo(p.address, p.command, 1); break;     // NEC with 16-bit address and command
    case P_SAMSUNG: IrSender.sendSamsung(p.address, p.command, 1); break;
    case P_SONY: IrSender.sendSony(p.address, p.command, 2, SIRCS_12_PROTOCOL); break;   // Sony sends it three times
    case P_PANA: IrSender.sendPanasonic(p.address, p.command, 1); break;
  }
}

// One of TV-B-Gone's codes, from its on/off times.
static uint16_t rawBuf[2 * 140];

static int unpack(const IrCode *c) {
  int n = 0, left = 0;
  const uint8_t *p = c->codes;
  uint8_t byte = 0;
  for (int k = 0; k < c->pairs; k++) {
    int idx = 0;
    for (int i = 0; i < c->bits; i++) {             // packed from the top bit of each byte
      if (!left) { byte = *p++; left = 8; }
      left--;
      idx = idx << 1 | (byte >> left & 1);
    }
    rawBuf[n++] = c->times[idx * 2] * 10;           // in units of 10 us
    rawBuf[n++] = c->times[idx * 2 + 1] * 10;
  }
  return n;
}

static void sendRaw(const IrCode *c) {
  int n = unpack(c);
  if (c->freq) {
    IrSender.sendRaw(rawBuf, n, (c->freq + 500) / 1000);
    return;
  }
  // No carrier: IRremote can't send these, so the LED is switched straight on and off, as
  // TV-B-Gone does. Then IRremote is made to attach its carrier again, by asking for two
  // frequencies in turn (it only re-attaches when the frequency changes).
  ledcDetach(IR_TX);
  pinMode(IR_TX, OUTPUT);
  for (int i = 0; i < n; i++) {
    digitalWrite(IR_TX, i % 2 ? LOW : HIGH);
    delayMicroseconds(rawBuf[i]);
  }
  digitalWrite(IR_TX, LOW);
  IrSender.enableIROut(30);
  IrSender.enableIROut(31);
}

// ---- which make a name belongs to ----

static int findMake(const char *name) {
  for (int i = 0; i < NMAKE; i++)
    if (!strcasecmp(MAKES[i].name, name)) return i;
  return -1;
}

// Names TVs give themselves without the make's name in them.
static const struct { const char *tag, *make; } TAGS[] = {
    {"webOS", "LG"}, {"[LG]", "LG"}, {"BRAVIA", "Sony"}, {"VIERA", "Panasonic"},
    {"AQUOS", "Sharp"}, {"VIDAA", "Hisense"}, {"SmartCast", "Vizio"}, {"[TV]", "Samsung"},
};

// The make of a TV's Bluetooth or Wi-Fi Direct name, or -1 if it isn't a TV we have a code for.
static int makeOf(const std::string &n) {
  for (auto &t : TAGS)
    if (n.find(t.tag) != std::string::npos) return findMake(t.make);
  bool tv = false;
  int make = -1;
  char word[32];
  for (size_t i = 0; i < n.size();) {               // look at each word of the name
    size_t j = i;
    while (j < n.size() && isalnum((unsigned char)n[j])) j++;
    if (j > i && j - i < sizeof word) {
      memcpy(word, n.data() + i, j - i);
      word[j - i] = 0;
      if (!strcasecmp(word, "TV") || !strcasecmp(word, "Television")) tv = true;
      else if (make < 0) make = findMake(word);
    }
    i = j + 1;
  }
  return tv ? make : -1;
}

// ---- the TVs found ----

enum Via : uint8_t { BY_NAME, BY_LG_ID, BY_WIFI };  // how a TV was found
struct Tv { char id[40]; int make; Via via; char name[28]; int rssi; uint32_t at; };
static const int MAXTV = 16;
static Tv tvs[MAXTV];
static int ntv = 0;
static const uint32_t KEEP_FOR = 60000;              // forget a TV not heard for a minute
static SemaphoreHandle_t tvLock;                    // the Bluetooth task writes the list, the loop reads it

// Keeps only printable characters, so a garbled advert name can't upset the screen.
static void clean(char *out, size_t n, const char *in) {
  size_t k = 0;
  for (; *in && k + 1 < n; in++)
    if (*in >= 0x20 && *in < 0x7F) out[k++] = *in;
  out[k] = 0;
}

static void found(const char *id, int make, Via via, const char *name, int rssi) {
  xSemaphoreTake(tvLock, portMAX_DELAY);
  int i = 0;
  while (i < ntv && strcmp(tvs[i].id, id)) i++;
  if (i == ntv) {
    if (ntv < MAXTV) ntv++;
    else {                                          // full: reuse the one heard longest ago
      i = 0;
      for (int k = 1; k < ntv; k++) if (tvs[k].at < tvs[i].at) i = k;
    }
    snprintf(tvs[i].id, sizeof tvs[i].id, "%s", id);
    tvs[i].name[0] = 0;
  }
  tvs[i].make = make;
  tvs[i].via = via;
  if (name[0]) clean(tvs[i].name, sizeof tvs[i].name, name);
  tvs[i].rssi = rssi;
  tvs[i].at = millis();
  xSemaphoreGive(tvLock);
}

static bool live(const Tv &t) { return millis() - t.at < KEEP_FOR; }

class Heard : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice *d) override {
    std::string n = d->getName();
    int make = makeOf(n);
    Via via = BY_NAME;
    std::string m = d->getManufacturerData();
    if (make < 0 && m.size() >= 2 && (uint8_t)m[0] == 0xC4 && (uint8_t)m[1] == 0x00) {   // LG's company ID
      make = findMake("LG");
      via = BY_LG_ID;
    }
    if (make < 0) return;
    // A private Bluetooth address changes every few minutes, so key those by what the TV says
    // instead; otherwise one TV would show up again each time it changed.
    char id[40];
    const NimBLEAddress &a = d->getAddress();
    if (a.isRpa()) snprintf(id, sizeof id, "rpa %d %s", make, n.c_str());
    else snprintf(id, sizeof id, "%s", a.toString().c_str());
    found(id, make, via, n.c_str(), d->getRSSI());
  }
  void onScanEnd(const NimBLEScanResults &, int) override { NimBLEDevice::getScan()->start(0, false, true); }
};

// Smart TVs with Wi-Fi Direct (for screen mirroring) broadcast a network name such as
// "DIRECT-xx-[LG] webOS TV" or "DIRECT-xx-[TV] Samsung Q60", which a plain scan sees.
static void checkWifi() {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    int make = makeOf(s.c_str());
    if (make >= 0) found(WiFi.BSSIDstr(i).c_str(), make, BY_WIFI, s.c_str(), WiFi.RSSI(i));
  }
  WiFi.scanDelete();
  WiFi.scanNetworks(true);                          // start the next one; it runs in the background
}

// ---- the run: the TVs found first, then the rest of the list ----

static volatile bool running = false, stopNow = false, finished = false;
static volatile int done = 0, total = 0;
static volatile uint32_t runStart = 0;
static char nowSending[32] = "";
static int runMakes[NMAKE], nRunMakes = 0;         // the makes found when Go was pressed

static void gap() {
  for (uint32_t t = 0; t < GAP_MS && !stopNow; t += 5) delay(5);
}

static void runner(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (int i = 0; i < nRunMakes && !stopNow; i++) {
      const Make &m = MAKES[runMakes[i]];
      snprintf(nowSending, sizeof nowSending, "%s, nearby", m.name);
      for (int k = 0; k < m.n && !stopNow; k++) {
        sendNamed(m.codes[k]);
        done = done + 1;
        gap();
      }
    }
    snprintf(nowSending, sizeof nowSending, "TV-B-Gone list");
    for (int i = 0; i < LIST_N && !stopNow; i++) {
      sendRaw(LIST[i]);
      done = done + 1;
      gap();
    }
    running = false;
    finished = true;
  }
}

static TaskHandle_t runnerTask;

static void go() {
  xSemaphoreTake(tvLock, portMAX_DELAY);
  bool seen[NMAKE] = {};
  nRunMakes = 0;
  int extra = 0;
  // Loudest first: the nearest TV is the likeliest one in front of the board.
  Tv order[MAXTV];
  int n = 0;
  for (int i = 0; i < ntv; i++) if (live(tvs[i])) order[n++] = tvs[i];
  xSemaphoreGive(tvLock);
  for (int i = 1; i < n; i++)
    for (int j = i; j > 0 && order[j].rssi > order[j - 1].rssi; j--) std::swap(order[j], order[j - 1]);
  for (int i = 0; i < n; i++)
    if (!seen[order[i].make]) {
      seen[order[i].make] = true;
      runMakes[nRunMakes++] = order[i].make;
      extra += MAKES[order[i].make].n;
    }
  total = extra + LIST_N;
  done = 0;
  stopNow = false;
  finished = false;
  runStart = millis();
  running = true;
  xTaskNotifyGive(runnerTask);
}

// ---- screen ----

static const int ROW_Y = 40, ROW_H = 36, LINES = 3, GO_X = W / 2, GO_Y = 238, GO_R = 36;
static M5Canvas frame(&M5.Display);                // drawn off screen, then pushed in one go

static void draw() {
  xSemaphoreTake(tvLock, portMAX_DELAY);
  Tv shown[MAXTV];
  int n = 0;
  for (int i = 0; i < ntv; i++) if (live(tvs[i])) shown[n++] = tvs[i];
  xSemaphoreGive(tvLock);

  frame.fillScreen(TFT_BLACK);
  frame.setTextDatum(top_center);
  frame.setFont(&fonts::FreeSansBold12pt7b);
  frame.setTextColor(TFT_WHITE);
  frame.drawString("TV off", W / 2, 6);

  char s[48];
  for (int r = 0; r < n && r < LINES; r++) {
    const Tv &t = shown[r];
    int y = ROW_Y + r * ROW_H;
    frame.setFont(&fonts::FreeSans9pt7b);
    frame.setTextDatum(top_left);
    frame.setTextColor(TFT_YELLOW);
    snprintf(s, sizeof s, t.via == BY_LG_ID ? "%s" : "%s TV", MAKES[t.make].name);
    frame.drawString(s, 8, y);
    frame.setFont(&fonts::Font2);
    frame.setTextColor(GREY);
    static const char *VIA[] = {"Bluetooth", "Bluetooth ID", "Wi-Fi"};
    snprintf(s, sizeof s, "%s, %d dBm", VIA[t.via], t.rssi);
    frame.drawString(s, 8, y + 18);
  }
  frame.setTextDatum(top_center);
  frame.setFont(&fonts::Font2);
  frame.setTextColor(GREY);
  if (n > LINES) { snprintf(s, sizeof s, "and %d more", n - LINES); frame.drawString(s, W / 2, ROW_Y + LINES * ROW_H); }
  if (!n) frame.drawString("No TVs found nearby yet", W / 2, ROW_Y + 6);

  // Progress, or what Go will do.
  int py = 166;                                     // below the rows and "and N more"
  if (running) {
    frame.drawRoundRect(20, py, W - 40, 12, 4, GREY);
    if (total) frame.fillRoundRect(22, py + 2, (W - 44) * done / total, 8, 3, GO);
    frame.setTextColor(TFT_WHITE);
    snprintf(s, sizeof s, "%d of %d: %s", (int)done, (int)total, nowSending);
    frame.drawString(s, W / 2, py + 16);
  } else if (finished) {
    frame.setTextColor(TFT_WHITE);
    snprintf(s, sizeof s, stopNow ? "Stopped after %d of %d" : "Done: sent all %d", (int)done, (int)total);
    frame.drawString(s, W / 2, py + 16);
  } else if (!irPlugged) {
    frame.setTextColor(TFT_ORANGE);
    frame.drawString("Plug the IR Unit into Port A", W / 2, py + 16);
  } else {
    frame.drawString(n ? "Go tries these first, then the rest" : "Go sends all of TV-B-Gone's codes", W / 2, py + 16);
  }

  bool canGo = running || irPlugged;
  frame.fillCircle(GO_X, GO_Y, GO_R, running ? STOP : canGo ? GO : 0x2104);
  frame.setTextDatum(middle_center);
  frame.setFont(&fonts::FreeSansBold12pt7b);
  frame.setTextColor(canGo ? TFT_WHITE : GREY);
  frame.drawString(running ? "Stop" : "Go", GO_X, GO_Y + 1);

  frame.setTextDatum(top_center);
  frame.setFont(&fonts::Font2);
  frame.setTextColor(GREY);
  frame.drawString("TV-B-Gone codes by Mitch Altman,", W / 2, 284);
  frame.drawString("Limor Fried and Ken Shirriff", W / 2, 300);
  frame.pushSprite(0, 0);                          // the whole frame at once, so nothing flickers
}

// ---- serial, for screenshots and testing ----

static int fakeX = -1, fakeY = -1;

static void check() {
  for (int m = 0; m < NMAKE; m++)
    for (int k = 0; k < MAKES[m].n; k++) {
      sendNamed(MAKES[m].codes[k]);
      delay(150);
      Serial.printf("%s code %d: ", MAKES[m].name, k + 1);
      if (IrReceiver.decode()) { IrReceiver.printIRResultShort(&Serial); IrReceiver.resume(); }
      else Serial.println("receiver got nothing");
    }
}

// Sends every code in TV-B-Gone's list and prints what the receiver made of each. After a
// code with no carrier (which the receiver can't see) it sends Samsung's code, to show the
// carrier came back for the codes after it.
static void checkList() {
  int got = 0, none = 0;
  for (int i = 0; i < LIST_N; i++) {
    sendRaw(LIST[i]);
    delay(150);
    Serial.printf("list %d (%u kHz): ", i + 1, (unsigned)(LIST[i]->freq / 1000));
    if (IrReceiver.decode()) { got++; IrReceiver.printIRResultShort(&Serial); IrReceiver.resume(); }
    else { none++; Serial.println("receiver got nothing"); }
    if (!LIST[i]->freq) {
      sendNamed(MAKES[findMake("Samsung")].codes[0]);
      delay(150);
      Serial.print("  then Samsung: ");
      if (IrReceiver.decode()) { IrReceiver.printIRResultShort(&Serial); IrReceiver.resume(); }
      else Serial.println("receiver got nothing");
    }
  }
  Serial.printf("list done: %d received, %d not\n", got, none);
}

static void serial() {
  static char line[24];
  static int len;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (len < 23) line[len++] = c; continue; }
    line[len] = 0;
    len = 0;
    if (!strcmp(line, "shot")) {
      static uint16_t row[W];
      Serial.printf("SHOT %d %d\n", W, H);
      for (int y = 0; y < H; y++) {
        M5.Display.readRect(0, y, W, 1, row);
        Serial.write((const uint8_t *)row, W * 2);
      }
      Serial.flush();
    }
    if (!strncmp(line, "tap ", 4)) sscanf(line + 4, "%d %d", &fakeX, &fakeY);
    if (!strcmp(line, "heard")) {
      xSemaphoreTake(tvLock, portMAX_DELAY);
      for (int i = 0; i < ntv; i++)
        Serial.printf("%s  %s  \"%s\"  %d dBm  %u s ago\n", tvs[i].id, MAKES[tvs[i].make].name, tvs[i].name, tvs[i].rssi, (unsigned)((millis() - tvs[i].at) / 1000));
      xSemaphoreGive(tvLock);
    }
    if (!strcmp(line, "ir")) Serial.printf("ir unit %s, %d mV with pull-down\n", irPlugged ? "plugged in" : "missing", irMillivolts);
    if (!strcmp(line, "check") && !running) check();
    if (!strcmp(line, "checklist") && !running) checkList();
  }
}

void setup() {
  M5.begin();
  Serial.begin(115200);
  M5.Display.setRotation(1);                        // portrait, as the other CoreS3 apps
  tvLock = xSemaphoreCreateMutex();
  IrSender.begin(IR_TX);
  IrReceiver.begin(IR_RX);                          // used by "check" and to see the unit is there
  checkIr();
  // Above the loop's priority, so each code goes out without being interrupted; it waits
  // between codes, which is when the screen and Stop get their turn.
  xTaskCreatePinnedToCore(runner, "runner", 4096, nullptr, 2, &runnerTask, 1);

  NimBLEDevice::init("");
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(new Heard(), true);
  scan->setMaxResults(0);                           // callbacks only: a scan that never ends would otherwise keep every result
  scan->setActiveScan(false);
  scan->setInterval(100);
  scan->setWindow(100);
  scan->start(0, false, true);
  WiFi.mode(WIFI_STA);
  WiFi.scanNetworks(true);
  frame.setPsram(true);
  frame.createSprite(W, H);
  draw();
}

void loop() {
  M5.update();
  serial();
  int x = -1, y = -1;
  auto t = M5.Touch.getDetail();
  if (t.wasClicked()) { x = t.x; y = t.y; }
  if (fakeX >= 0) { x = fakeX; y = fakeY; fakeX = -1; }
  int dx = x - GO_X, dy = y - GO_Y;
  if (x >= 0 && dx * dx + dy * dy <= (GO_R + 10) * (GO_R + 10)) {
    if (running) stopNow = true;
    else {
      checkIr();
      if (irPlugged) go();
    }
    draw();
  }
  checkWifi();
  static uint32_t last;
  if (millis() - last > (running ? 200 : 1000)) {   // keep the list and progress current
    last = millis();
    if (!running) checkIr();                        // while sending, the receiver sees our own codes
    draw();
  }
  delay(10);
}
