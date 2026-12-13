// GrainGuard AI - Prototype v1 firmware (ESP32 DevKit V1, Arduino IDE)
// Direct Wire I2C support for 2x AHT10 sensors on bus 0 (21/22) and bus 1 (32/33)
// Libraries required: OneWire, DallasTemperature (built-in: Wire, WiFi, WebServer)

#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFi.h>
#include <WebServer.h>

// ---------- Pins ----------
const int PIN_ONEWIRE = 4; // 6x DS18B20 data, 4.7k pull-up to 3V3
const int PIN_FAN = 25; // MOSFET gate (via 100 ohm)
const int PIN_BUZZ = 26; // active buzzer
const int PIN_LED_G = 27;
const int PIN_LED_R = 14;
const int PIN_SHUNT = 34; // reads the voltage across the 1 ohm shunt (fan current)
const int SDA0 = 21, SCL0 = 22; // I2C bus 0: in-grain AHT10
const int SDA1 = 32, SCL1 = 33; // I2C bus 1: ambient AHT10

// ---------- Settings: tune these from your 24 h baseline run ----------
const int NZ = 6; // zones 1-3 = column A (top, mid, low), 4-6 = column B
float tOffset[NZ] = {0, 0, 0, 0, 0, 0}; // per-probe calibration offset in C (reading minus reference)
const float DEV_WATCH = 2.0, DEV_HIGH = 4.0; // C above the median of all zones
const float RATE_WATCH = 0.5, RATE_HIGH = 1.5; // C rise per about 10 min
const float RH_WATCH = 65, RH_HIGH = 75; // in-grain relative humidity, %
const float FAN_DELTA_ON = 3.0, FAN_DELTA_OFF = 1.0; // hottest zone minus ambient, C
const float AMB_RH_MAX = 75; // do not aerate with air wetter than this
const unsigned long FAN_MAX_MS = 10UL * 60000UL; // longest single fan run
const unsigned long FAN_COOL_MS = 5UL * 60000UL; // rest after each run
const int FAN_MIN_MV = 80; // shunt mV that proves the fan draws current

// ---------- State ----------
OneWire ow(PIN_ONEWIRE);
DallasTemperature ds(&ow);
WebServer server(80);
bool okBin = false, okAmb = false;
float T[NZ], hist[NZ][10], medT = 0;
bool valid[NZ];
int risk[NZ], worst = 0, tempRiskMax = 0, histN = 0, shuntMv = 0;
float binT = NAN, binRH = NAN, ambT = NAN, ambRH = NAN;
enum FanState { F_IDLE, F_RUN, F_COOL, F_FAULT } fan = F_IDLE;
unsigned long fanT = 0, lastHist = 0, lastRead = 0, lastLog = 0, lastBeep = 0;

bool readRawAHT10(TwoWire &bus, float &tempC, float &humRH) {
  bus.beginTransmission(0x38);
  bus.write(0xAC);
  bus.write(0x33);
  bus.write(0x00);
  if (bus.endTransmission() != 0) return false;

  delay(80);
  if (bus.requestFrom(0x38, 6) != 6) return false;

  uint8_t d[6];
  for (int i = 0; i < 6; i++) d[i] = bus.read();

  uint32_t rawH = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
  uint32_t rawT = (((uint32_t)d[3] & 0x0F) << 16) | ((uint32_t)d[4] << 8) | d[5];

  humRH = (rawH * 100.0f) / 1048576.0f;
  tempC = ((rawT * 200.0f) / 1048576.0f) - 50.0f;
  return (humRH >= 0.0f && humRH <= 100.0f);
}

float median(float *a, int n) {
  float b[NZ];
  for (int i = 0; i < n; i++) b[i] = a[i];
  for (int i = 0; i < n; i++)
    for (int j = i + 1; j < n; j++)
      if (b[j] < b[i]) { float t = b[i]; b[i] = b[j]; b[j] = t; }
  return (n % 2) ? b[n / 2] : (b[n / 2 - 1] + b[n / 2]) / 2;
}

void readSensors() {
  ds.requestTemperatures();
  for (int i = 0; i < NZ; i++) {
    float t = ds.getTempCByIndex(i);
    valid[i] = (t > -100 && t != 85.0); // -127 = probe missing, 85.0 = power-on value
    T[i] = valid[i] ? t - tOffset[i] : NAN;
  }

  float tVal = NAN, hVal = NAN;
  if (readRawAHT10(Wire, tVal, hVal)) {
    okBin = true;
    binT = tVal;
    binRH = hVal;
  } else {
    okBin = false;
    binT = NAN;
    binRH = NAN;
  }

  if (readRawAHT10(Wire1, tVal, hVal)) {
    okAmb = true;
    ambT = tVal;
    ambRH = hVal;
  } else {
    okAmb = false;
    ambT = NAN;
    ambRH = NAN;
  }
}

void updateHist() { // one sample per minute, 10 samples kept
  if (millis() - lastHist < 60000) return;
  lastHist = millis();
  for (int i = 0; i < NZ; i++) {
    for (int k = 0; k < 9; k++) hist[i][k] = hist[i][k + 1];
    hist[i][9] = T[i];
  }
  if (histN < 10) histN++;
}

void evaluate() {
  float v[NZ]; int n = 0;
  for (int i = 0; i < NZ; i++) { risk[i] = 0; if (valid[i]) v[n++] = T[i]; }
  worst = 0; tempRiskMax = 0;
  if (n < 3) return; // too few probes to judge
  medT = median(v, n);
  for (int i = 0; i < NZ; i++) {
    if (!valid[i]) continue;
    float dev = T[i] - medT;
    float rate = (histN >= 10 && !isnan(hist[i][0])) ? (T[i] - hist[i][0]) * 10.0 / 9.0 : 0;
    if (dev >= DEV_HIGH || rate >= RATE_HIGH) risk[i] = 2;
    else if (dev >= DEV_WATCH || rate >= RATE_WATCH) risk[i] = 1;
    if (risk[i] > tempRiskMax) tempRiskMax = risk[i];
  }
  int rh = 0;
  if (okBin && !isnan(binRH)) rh = (binRH >= RH_HIGH) ? 2 : (binRH >= RH_WATCH) ? 1 : 0;
  worst = max(tempRiskMax, rh);
}

float hottest() {
  float m = -1000;
  for (int i = 0; i < NZ; i++) if (valid[i] && T[i] > m) m = T[i];
  return m;
}

int readShuntMv() {
  long s = 0;
  for (int i = 0; i < 16; i++) s += analogReadMilliVolts(PIN_SHUNT);
  return s / 16;
}

void setFan(bool on) { digitalWrite(PIN_FAN, on ? HIGH : LOW); }

void fanLogic() {
  float hot = hottest();
  bool airOk = okAmb && !isnan(ambT) && !isnan(ambRH) && (hot - ambT >= FAN_DELTA_ON) && (ambRH <= AMB_RH_MAX);
  switch (fan) {
    case F_IDLE:
      if (tempRiskMax >= 1 && airOk) { setFan(true); fan = F_RUN; fanT = millis(); }
      break;
    case F_RUN: {
      if (millis() - fanT > 3000) { // give the fan 3 s to spin up, then verify current
        shuntMv = readShuntMv();
        if (shuntMv < FAN_MIN_MV) { setFan(false); fan = F_FAULT; break; }
      }
      bool done = (hot - medT < FAN_DELTA_OFF) || (hot - ambT < FAN_DELTA_OFF) ||
                  (ambRH > AMB_RH_MAX) || (millis() - fanT > FAN_MAX_MS);
      if (done) { setFan(false); fan = F_COOL; fanT = millis(); }
      break;
    }
    case F_COOL:
      if (millis() - fanT > FAN_COOL_MS) fan = F_IDLE;
      break;
    case F_FAULT:
      break; // cleared from the dashboard (/reset)
  }
}

void alerts() {
  bool bad = (worst > 0) || (fan == F_FAULT);
  digitalWrite(PIN_LED_G, !bad);
  digitalWrite(PIN_LED_R, bad);
  if ((worst == 2 || fan == F_FAULT) && millis() - lastBeep > 5000) {
    lastBeep = millis();
    digitalWrite(PIN_BUZZ, HIGH); delay(150); digitalWrite(PIN_BUZZ, LOW);
  }
}

const char *RN[] = {"Normal", "Watch", "High"};
const char *RC[] = {"#2e7d32", "#f9a825", "#c62828"};
const char *FS[] = {"idle", "RUNNING", "cooldown", "FAN FAILED"};

String page() {
  String h = "<html><head><meta name=viewport content='width=device-width,initial-scale=1'>";
  h += "<meta http-equiv=refresh content=5><style>body{font-family:sans-serif;margin:12px}";
  h += ".g{display:grid;grid-template-columns:1fr 1fr;gap:8px}.t{padding:12px;border-radius:8px;color:#fff;font-weight:bold}";
  h += "</style></head><body><h3>GrainGuard AI</h3><div class=g>";
  for (int i = 0; i < NZ; i++) {
    h += "<div class=t style='background:";
    h += valid[i] ? RC[risk[i]] : "#555";
    h += "'>Zone " + String(i + 1) + "<br>";
    h += valid[i] ? (String(T[i], 1) + " C") : String("probe fault");
    h += "<br>" + String(valid[i] ? RN[risk[i]] : "-") + "</div>";
  }
  h += "</div><p>Grain RH " + String(binRH, 0) + "% | Air " + String(ambT, 1) + " C, " + String(ambRH, 0) + "%</p>";
  h += "<p>Fan: " + String(FS[fan]) + " | shunt " + String(shuntMv) + " mV</p>";
  if (fan == F_FAULT) h += "<p><a href=/reset>Reset fault</a></p>";
  return h + "</body></html>";
}

void logLine() { // CSV to the serial monitor; save it to a file on your laptop
  Serial.print(millis());
  for (int i = 0; i < NZ; i++) { Serial.print(','); Serial.print(valid[i] ? T[i] : NAN, 2); }
  Serial.printf(",%.1f,%.0f,%.1f,%.0f,%d,%d,%d\n", binT, binRH, ambT, ambRH, worst, (int)fan, shuntMv);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_FAN, OUTPUT); setFan(false);
  pinMode(PIN_BUZZ, OUTPUT); pinMode(PIN_LED_G, OUTPUT); pinMode(PIN_LED_R, OUTPUT);
  analogSetPinAttenuation(PIN_SHUNT, ADC_11db);
  Wire.begin(SDA0, SCL0);
  Wire1.begin(SDA1, SCL1);
  ds.begin(); ds.setResolution(10);
  for (int i = 0; i < NZ; i++) for (int k = 0; k < 10; k++) hist[i][k] = NAN;
  readSensors();
  WiFi.softAP("GrainGuard", "grain1234"); // phone joins this Wi-Fi, then open http://192.168.4.1[span_2](start_span)[span_2](end_span)
  server.on("/", []() { server.send(200, "text/html", page()); });
  server.on("/reset", []() {
    if (fan == F_FAULT) fan = F_IDLE;
    server.sendHeader("Location", "/"); server.send(302);
  });
  server.begin();
  Serial.printf("# probes found: %d (expected %d), bin sensor: %d, ambient sensor: %d\n", ds.getDeviceCount(), NZ, okBin, okAmb);
  Serial.println("ms,T1,T2,T3,T4,T5,T6,binT,binRH,ambT,ambRH,risk,fan,shunt_mV");
}

void loop() {
  server.handleClient();
  if (millis() - lastRead >= 2000) {
    lastRead = millis();
    readSensors(); updateHist(); evaluate();
    if (fan == F_IDLE) shuntMv = readShuntMv();
    fanLogic(); alerts();
    if (millis() - lastLog >= 10000) { lastLog = millis(); logLine(); }
  }
}