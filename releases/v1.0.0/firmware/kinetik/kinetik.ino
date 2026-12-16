/*
  ============================================================
   KINETIK - 8 EKSENLI ROBOT KOL HAREKET CEKIRDEGI v4.0
  ============================================================
   Hareket hatti (her eksen, 100 Hz):
     hedef -> trapez planlayici (ivme sinirli, ayrik zamanda kesin frenleme)
           -> hareketli ortalama ("zimpara"): trapezi S-egrisine cevirir, sarsintiyi sinirlar
           -> hafif ustel filtre (son puruzler) -> trim (kalibrasyon) -> mikrosaniye PWM
   Hareketli ortalama monoton girdiyi monoton tutar: hedef asla asilmaz ve tam hedefte biter.

   Ozellikler:
   - Sabit zaman adimli (100 Hz) hareket dongusu, dongu suresi olcumu
   - S-egrisi hiz profili: ivme de rampalanir, kalkis ve durus darbesiz
     (sarsinti = ivme / yumusatma suresi; varsayilan 160 ms)
   - Ayrik zaman fren formulu: son adimda hedefe carpma yok
   - Hareket sirasinda yeni hedef gelirse konum ve hiz surekli kalir (kopma yok)
   - Cikista hafif ustel filtre + durusta titreme (dither) bastirma
   - Omuz cifti (A7/A8) tek profilden surulur: iki motor birbirine asla karsi itmez
   - Eksen basina trim: ikiz omuz motorlarindaki montaj farkini duzeltir
   - Son pozu EEPROM'a kaydeder; acilista (ve her USB baglantisinda kart
     yeniden basladiginda) servolar HOME'a sicramaz, kaldigi yerden baslar
   - Ayarlari (hiz, ivme, yumusatma, trim, filtre) EEPROM'a SAVE ile kalici yazma
   - Istege bagli baglanti bekcisi: bilgisayar susarsa kontrollu durus
   - Seri hatta gurultu baytlarini yok sayma, katı sayisal komut dogrulamasi
   - String yerine char tampon (heap parcalanmasi yok)
   - Asamali baslatma (yol acilis akim sicramasini azaltir)

   SERI KOMUTLAR (115200 baud, satir sonu \n veya \r):
     A1 / S1 = Agiz, A2 / S2 = Agiz döndüren, A3 / S3 = Kafa
     A4 / S4 = Gövde ileri geri, A5 / S5 = Eklemli sol kol, A6 / S6 = Taban dönüşü
     A7 / S7 = Omuz sag motor, A8 / S8 = Omuz sol motor (ortak hedef)
     S<n>:<aci>        Tek eksen               ornek: S7:90
     A:a1,a2,...,a8    Tum eksenler            ornek: A:67,105,*,66,97,82,90,90
                       ('*' = o ekseni degistirme)
     HOME / CENTER     Baslangic konumuna don
     STOP              Kontrollu durdur (yavaslayarak)
     ESTOP             Aninda durdur (servolar o anki konumda kilitlenir)
     SPD<n>:<deg/s>    Eksen max hizi          ornek: SPD1:80      (5-360)
     ACC<n>:<deg/s2>   Eksen ivmesi            ornek: ACC1:200     (10-2000)
     SMOOTH<n>:<ms>    Eksen yumusatma suresi  ornek: SMOOTH1:160  (10-200, buyuk = daha yumusak)
     TRIM<n>:<deg>     Eksen kalibrasyon payi  ornek: TRIM8:-1.5   (-20..20)
     SPEED:<1-100>     Genel hiz yuzdesi       ornek: SPEED:50
     FILT:<0.02-1.0>   Son ustel filtre (1.0 = kapali, kucuk = daha yumusak ama daha gecikmeli)
     LINK:<ms>         Baglanti bekcisi: bu sure veri gelmezse kontrollu durus (0 = kapali, 200-60000)
     TELEM:<0|1>       Planlayici pozisyon telemetrisi (10 Hz)
     SAVE              Ayarlari EEPROM'a kaydet     LOAD  Kayitli ayarlari yukle
     FACTORY           Fabrika ayarlarina don (EEPROM'daki ayarlari gecersiz yapar)
     PARK              Su anki pozu hemen EEPROM'a yaz (normalde 3 sn durunca otomatik)
     PING              Baglanti testi (PONG)
     POS?              Anlik acilari yazdir
     STAT?             Durum: hareket, en uzun dongu suresi, gecikme sayisi
     INFO?             Ayarlari yazdir
   Cikti: READY, OK, ERR:..., WARN:..., BOOT:..., POS:..., STAT:..., DONE (hareket bitince)
  ============================================================
*/

#include <Servo.h>
#include <EEPROM.h>
#include <math.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

#define FW_VERSION "4.0"

// ----------------------------------------------------------
//  DONANIM AYARLARI
// ----------------------------------------------------------
const uint8_t NUM_SERVOS = 8;
const uint8_t SERVO_PINS[NUM_SERVOS] = {2, 3, 4, 5, 6, 7, 8, 9};
// A8 (D9) karsi montajli oldugu icin PWM yonunu tersle; arayuzde hedef A7 ile aynidir.
const bool SERVO_REVERSED[NUM_SERVOS] = {false, false, false, false, false, false, false, true};
const char *const AXIS_NAMES[NUM_SERVOS] = {
  "Agiz", "Agiz donduren", "Kafa", "Govde ileri geri",
  "Eklemli sol kol", "Taban donusu", "Omuz sag motor", "Omuz sol motor"
};
const uint8_t SHOULDER_A = 6;   // A7: omuz ciftinin "lider" ekseni
const uint8_t SHOULDER_B = 7;   // A8: lideri birebir izler

// Baslangic (HOME) acilari
const float HOME_ANGLE[NUM_SERVOS] = {67, 105, 65, 66, 97, 82, 90, 90};

// Yazilim limitleri; omuz cifti icin iki servonun ortak guvenli araligi
const float MIN_ANGLE[NUM_SERVOS] = {0, 0, 0, 0, 0, 0, 47, 47};
const float MAX_ANGLE[NUM_SERVOS] = {180, 180, 180, 180, 180, 180, 131, 131};

// Servo darbe genisligi (kendi servonuza gore ayarlayin)
const uint16_t PULSE_MIN_US = 544;    // 0 derece
const uint16_t PULSE_MAX_US = 2400;   // 180 derece

// ----------------------------------------------------------
//  HAREKET AYARLARI
// ----------------------------------------------------------
const uint32_t CONTROL_PERIOD_US = 10000UL;   // 10 ms -> 100 Hz
const float    CONTROL_DT        = 0.010f;

const float   DEFAULT_VMAX  = 60.0f;      // derece/saniye
const float   DEFAULT_ACCEL = 150.0f;     // derece/saniye^2
const uint8_t SMOOTH_MAX_N  = 20;         // hareketli ortalama en fazla 20 adim = 200 ms
const uint8_t DEFAULT_SMOOTH_N = 16;      // 160 ms: 150 deg/s2 ivmede sarsinti ~940 deg/s3
const float   DEFAULT_FILTER_ALPHA = 0.7f;   // 0.02 .. 1.0

const float POS_EPS     = 0.05f;      // hedefe varis toleransi (derece)
const float VEL_EPS     = 1.0f;       // durma hizi esigi (derece/s)
const float FILT_SNAP   = 0.001f;     // durusta filtre bu kadar yakinsa otur (servo cozunurlugunun cok altinda)
const float MIN_BRAKE_ACCEL = 10.0f;  // kontrollu durus icin alt frenleme ivmesi

const uint16_t STARTUP_STAGGER_MS = 120;  // servolar arasi baslatma gecikmesi
const uint16_t TELEMETRY_PERIOD_MS = 100;
const uint16_t PARK_IDLE_MS = 3000;       // bu kadar hareketsiz kalinca pozu EEPROM'a yaz
const float    PARK_MIN_CHANGE = 0.5f;    // daha kucuk degisimler icin EEPROM'u yorma

// ----------------------------------------------------------
//  EEPROM YERLESIMI
// ----------------------------------------------------------
const uint16_t EE_SETTINGS_ADDR = 0;
const uint16_t EE_POSE_ADDR     = 256;
const uint16_t EE_MAGIC         = 0xA54D;
const uint8_t  EE_LAYOUT        = 2;

struct Settings {
  uint16_t magic;
  uint8_t  layout;
  float    vMax[NUM_SERVOS];
  float    aMax[NUM_SERVOS];
  uint8_t  smoothN[NUM_SERVOS];
  float    trim[NUM_SERVOS];
  float    filterAlpha;
  float    speedScale;
  uint16_t crc;
};

struct PoseRecord {
  uint16_t magic;
  float    angle[NUM_SERVOS];
  uint16_t crc;
};

// ----------------------------------------------------------
//  VERI YAPILARI
// ----------------------------------------------------------
struct Axis {
  Servo    servo;
  float    pos;        // planlayici konumu
  float    vel;        // planlayici hizi
  float    target;     // hedef
  float    out;        // servoya giden aci (filtre cikisi)
  float    vMax;       // max hiz
  float    aMax;       // max ivme
  float    trim;       // kalibrasyon payi (derece)
  uint16_t lastUs;     // son yazilan darbe
  int16_t  ring[SMOOTH_MAX_N];  // hareketli ortalama: santiderece halka tampon
  int32_t  ringSum;
  uint8_t  ringIdx;
  uint8_t  smoothN;
};

Axis axes[NUM_SERVOS];

float speedScale  = 1.0f;
float filterAlpha = DEFAULT_FILTER_ALPHA;
bool  wasMoving   = false;
bool  completionPending = false;
bool  telemetryEnabled = false;

uint32_t lastTickUs = 0;
uint32_t lastTelemetryMs = 0;

// Baglanti bekcisi
uint32_t linkTimeoutMs = 0;      // 0 = kapali
uint32_t lastRxMs = 0;
bool     linkTripped = false;

// Dongu sagligi
uint16_t loopOverruns = 0;
uint32_t maxTickUs = 0;

// Otomatik poz kaydi (bloklamayan, her dongude en fazla 1 bayt)
uint32_t idleSinceMs = 0;
float    parkedPose[NUM_SERVOS];
uint8_t  parkBuf[sizeof(PoseRecord)];
int16_t  parkWriteIdx = -1;      // -1 = yazma yok

char    rxBuf[80];
uint8_t rxLen = 0;
bool    rxOverflow = false;

// ----------------------------------------------------------
//  YARDIMCI FONKSIYONLAR
// ----------------------------------------------------------
static inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

static inline float limitAngle(uint8_t i, float a) {
  return clampf(a, MIN_ANGLE[i], MAX_ANGLE[i]);
}

static inline int16_t toCenti(float a) {
  return (int16_t)lroundf(a * 100.0f);
}

bool parseFloatStrict(const char *text, float &value) {
  if (!text || !*text) return false;
  char *end = nullptr;
  value = (float)strtod(text, &end);
  return end != text && *end == '\0' && isfinite(value);
}

bool parseIntStrict(const char *text, long &value) {
  if (!text || !*text) return false;
  char *end = nullptr;
  value = strtol(text, &end, 10);
  return end != text && *end == '\0';
}

uint16_t crc16(const uint8_t *data, uint16_t len) {
  uint16_t crc = 0xFFFF;
  while (len--) {
    crc ^= *data++;
    for (uint8_t b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : (crc >> 1);
  }
  return crc;
}

static inline uint16_t angleToUs(float a) {
  float us = PULSE_MIN_US + (a / 180.0f) * (PULSE_MAX_US - PULSE_MIN_US);
  return (uint16_t)(us + 0.5f);
}

void writeAxis(uint8_t i, bool force = false) {
  float a = clampf(axes[i].out + axes[i].trim, 0.0f, 180.0f);
  float servoAngle = SERVO_REVERSED[i] ? 180.0f - a : a;
  uint16_t us = angleToUs(servoAngle);
  if (force || us != axes[i].lastUs) {
    axes[i].servo.writeMicroseconds(us);
    axes[i].lastUs = us;
  }
}

// Hareketli ortalama tamponunu tek bir aciyla doldur (baslatma, ESTOP, pencere degisimi)
void fillRing(Axis &a, float angle) {
  int16_t c = toCenti(angle);
  for (uint8_t k = 0; k < SMOOTH_MAX_N; k++) a.ring[k] = c;
  a.ringSum = (int32_t)c * a.smoothN;
  a.ringIdx = 0;
}

void setTarget(uint8_t i, float angle) {
  if (i == SHOULDER_A || i == SHOULDER_B) {
    float shared = limitAngle(SHOULDER_A, angle);
    axes[SHOULDER_A].target = shared;
    axes[SHOULDER_B].target = shared;
    return;
  }
  axes[i].target = limitAngle(i, angle);
}

// Omuz ciftinde iki motor ayni profili paylasir: B, A'nin kopyasidir (trim haric).
void syncShoulderPair() {
  Axis &a = axes[SHOULDER_A], &b = axes[SHOULDER_B];
  b.pos = a.pos; b.vel = a.vel; b.target = a.target; b.out = a.out;
  b.vMax = a.vMax; b.aMax = a.aMax; b.smoothN = a.smoothN;
}

void printPositions() {
  Serial.print(F("POS:"));
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Serial.print(axes[i].out, 1);
    if (i < NUM_SERVOS - 1) Serial.print(',');
  }
  Serial.println();
}

void printStatus() {
  Serial.print(F("STAT:moving=")); Serial.print(wasMoving ? 1 : 0);
  Serial.print(F(",tick_max_us=")); Serial.print(maxTickUs);
  Serial.print(F(",overruns=")); Serial.print(loopOverruns);
  Serial.print(F(",link_ms=")); Serial.print(linkTimeoutMs);
  Serial.print(F(",link_tripped=")); Serial.println(linkTripped ? 1 : 0);
  maxTickUs = 0;
}

void printInfo() {
  Serial.print(F("FW:")); Serial.println(F(FW_VERSION));
  Serial.print(F("SPEED:")); Serial.print((int)(speedScale * 100 + 0.5f)); Serial.println('%');
  Serial.print(F("FILT:")); Serial.println(filterAlpha, 2);
  Serial.println(F("MODE:TRAPEZ+MOVING_AVG(S-CURVE)+SHOULDER_PAIR"));
  Serial.print(F("TELEM:")); Serial.println(telemetryEnabled ? 1 : 0);
  Serial.print(F("LINK:")); Serial.println(linkTimeoutMs);
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Serial.print(F("A")); Serial.print(i + 1); Serial.print(' ');
    Serial.print(AXIS_NAMES[i]);
    Serial.print(F(" pin=")); Serial.print(SERVO_PINS[i]);
    Serial.print(F(" vmax=")); Serial.print(axes[i].vMax, 0);
    Serial.print(F(" acc=")); Serial.print(axes[i].aMax, 0);
    Serial.print(F(" smooth_ms=")); Serial.print(axes[i].smoothN * 10);
    Serial.print(F(" trim=")); Serial.print(axes[i].trim, 1);
    Serial.print(F(" lim="));  Serial.print(MIN_ANGLE[i], 0);
    Serial.print('-');         Serial.println(MAX_ANGLE[i], 0);
  }
}

// ----------------------------------------------------------
//  EEPROM: AYARLAR VE POZ
// ----------------------------------------------------------
void applyDefaults() {
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    axes[i].vMax = DEFAULT_VMAX;
    axes[i].aMax = DEFAULT_ACCEL;
    axes[i].smoothN = DEFAULT_SMOOTH_N;
    axes[i].trim = 0;
  }
  filterAlpha = DEFAULT_FILTER_ALPHA;
  speedScale = 1.0f;
}

bool loadSettings() {
  Settings s;
  EEPROM.get(EE_SETTINGS_ADDR, s);
  if (s.magic != EE_MAGIC || s.layout != EE_LAYOUT) return false;
  if (s.crc != crc16((const uint8_t *)&s, sizeof(Settings) - sizeof(uint16_t))) return false;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    if (!(s.vMax[i] >= 5 && s.vMax[i] <= 360 && s.aMax[i] >= 10 && s.aMax[i] <= 2000 &&
          s.smoothN[i] >= 1 && s.smoothN[i] <= SMOOTH_MAX_N && s.trim[i] >= -20 && s.trim[i] <= 20)) return false;
  }
  if (!(s.filterAlpha >= 0.02f && s.filterAlpha <= 1.0f && s.speedScale >= 0.01f && s.speedScale <= 1.0f)) return false;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    axes[i].vMax = s.vMax[i]; axes[i].aMax = s.aMax[i]; axes[i].trim = s.trim[i];
    if (axes[i].smoothN != s.smoothN[i]) { axes[i].smoothN = s.smoothN[i]; fillRing(axes[i], axes[i].out); }
  }
  filterAlpha = s.filterAlpha;
  speedScale = s.speedScale;
  return true;
}

void saveSettings() {
  Settings s;
  s.magic = EE_MAGIC;
  s.layout = EE_LAYOUT;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    s.vMax[i] = axes[i].vMax; s.aMax[i] = axes[i].aMax; s.smoothN[i] = axes[i].smoothN; s.trim[i] = axes[i].trim;
  }
  s.filterAlpha = filterAlpha;
  s.speedScale = speedScale;
  s.crc = crc16((const uint8_t *)&s, sizeof(Settings) - sizeof(uint16_t));
  EEPROM.put(EE_SETTINGS_ADDR, s);   // put = update: yalnizca degisen baytlari yazar
}

bool loadPose(float out[NUM_SERVOS]) {
  PoseRecord r;
  EEPROM.get(EE_POSE_ADDR, r);
  if (r.magic != EE_MAGIC) return false;
  if (r.crc != crc16((const uint8_t *)&r, sizeof(PoseRecord) - sizeof(uint16_t))) return false;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    if (!isfinite(r.angle[i]) || r.angle[i] < MIN_ANGLE[i] || r.angle[i] > MAX_ANGLE[i]) return false;
    out[i] = r.angle[i];
  }
  return fabsf(out[SHOULDER_A] - out[SHOULDER_B]) < 0.01f;
}

// Pozu bloklamadan yazmaya basla: her dongude en fazla 1 bayt (seri veri kacmaz)
void beginPark() {
  PoseRecord r;
  r.magic = EE_MAGIC;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) { r.angle[i] = axes[i].pos; parkedPose[i] = axes[i].pos; }
  r.crc = crc16((const uint8_t *)&r, sizeof(PoseRecord) - sizeof(uint16_t));
  memcpy(parkBuf, &r, sizeof(PoseRecord));
  parkWriteIdx = 0;
}

void serviceParkWrite() {
  if (parkWriteIdx < 0) return;
  EEPROM.update(EE_POSE_ADDR + parkWriteIdx, parkBuf[parkWriteIdx]);
  if (++parkWriteIdx >= (int16_t)sizeof(PoseRecord)) parkWriteIdx = -1;
}

// ----------------------------------------------------------
//  KOMUT ISLEME
// ----------------------------------------------------------
void controlledStop() {
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Axis &a = axes[i];
    float aLim = max(a.aMax * speedScale, MIN_BRAKE_ACCEL);
    float stopDist = a.vel * fabsf(a.vel) / (2.0f * aLim);
    setTarget(i, a.pos + stopDist);
  }
}

void emergencyStop() {
  // Servolar o an fiziksel olarak nerede ise orada kilitlenir (filtre kuyrugu da kesilir)
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Axis &a = axes[i];
    a.vel = 0;
    a.pos = a.target = a.out;
    fillRing(a, a.out);
  }
  syncShoulderPair();
  for (uint8_t i = 0; i < NUM_SERVOS; i++) writeAxis(i, true);
}

// "SPD3:80" gibi eksenli komutlari ayristirir. Basarida eksen indeksini (0..7) dondurur.
int8_t parseAxisCommand(char *line, uint8_t prefixLen, float &value) {
  char *colon = strchr(line, ':');
  if (!colon) return -1;
  *colon = '\0';
  long n;
  if (!parseIntStrict(line + prefixLen, n) || n < 1 || n > NUM_SERVOS || !parseFloatStrict(colon + 1, value)) return -1;
  return (int8_t)(n - 1);
}

void setSmooth(uint8_t i, uint8_t n) {
  // pencere degisirken sicrama olmasin: tampon mevcut cikisla yeniden doldurulur
  axes[i].smoothN = n;
  fillRing(axes[i], axes[i].out);
}

void handleLine(char *line) {
  for (char *p = line; *p; ++p) *p = toupper((unsigned char)*p);
  if (!*line) return;

  // --- Parametresiz komutlar ---
  if (!strcmp(line, "HOME") || !strcmp(line, "CENTER")) {
    for (uint8_t i = 0; i < NUM_SERVOS; i++) setTarget(i, HOME_ANGLE[i]);
    completionPending = true;
    Serial.println(F("OK"));
    return;
  }
  if (!strcmp(line, "STOP"))  { controlledStop(); completionPending = true; Serial.println(F("OK")); return; }
  if (!strcmp(line, "ESTOP")) { emergencyStop(); completionPending = true; Serial.println(F("OK")); return; }
  if (!strcmp(line, "POS?"))  { printPositions(); return; }
  if (!strcmp(line, "STAT?")) { printStatus(); return; }
  if (!strcmp(line, "INFO?")) { printInfo(); return; }
  if (!strcmp(line, "PING"))  { Serial.println(F("PONG")); return; }
  if (!strcmp(line, "VERSION?")) { Serial.print(F("FW:")); Serial.println(F(FW_VERSION)); return; }
  if (!strcmp(line, "SAVE"))  { saveSettings(); Serial.println(F("OK")); return; }
  if (!strcmp(line, "LOAD"))  { if (loadSettings()) Serial.println(F("OK")); else Serial.println(F("ERR:NO_SAVED_SETTINGS")); return; }
  if (!strcmp(line, "FACTORY")) {
    applyDefaults();
    for (uint8_t i = 0; i < NUM_SERVOS; i++) fillRing(axes[i], axes[i].out);
    EEPROM.update(EE_SETTINGS_ADDR, 0xFF);   // isareti boz: kayitli ayar gecersiz olur
    Serial.println(F("OK"));
    return;
  }
  if (!strcmp(line, "PARK"))  { beginPark(); Serial.println(F("OK")); return; }

  // --- Genel ayarlar ---
  if (!strncmp(line, "SPEED:", 6)) {
    float pct;
    if (!parseFloatStrict(line + 6, pct) || pct < 1.0f || pct > 100.0f) { Serial.println(F("ERR:SPEED_RANGE")); return; }
    speedScale = pct / 100.0f;
    Serial.println(F("OK"));
    return;
  }
  if (!strncmp(line, "TELEM:", 6)) {
    if ((line[6] != '0' && line[6] != '1') || line[7] != '\0') { Serial.println(F("ERR:TELEM_FORMAT")); return; }
    telemetryEnabled = line[6] == '1';
    lastTelemetryMs = millis();
    Serial.println(F("OK"));
    return;
  }
  if (!strncmp(line, "FILT:", 5)) {
    float alpha;
    if (!parseFloatStrict(line + 5, alpha) || alpha < 0.02f || alpha > 1.0f) { Serial.println(F("ERR:FILT_RANGE")); return; }
    filterAlpha = alpha;
    Serial.println(F("OK"));
    return;
  }
  if (!strncmp(line, "LINK:", 5)) {
    long ms;
    if (!parseIntStrict(line + 5, ms) || (ms != 0 && (ms < 200 || ms > 60000))) { Serial.println(F("ERR:LINK_RANGE")); return; }
    linkTimeoutMs = (uint32_t)ms;
    linkTripped = false;
    Serial.println(F("OK"));
    return;
  }

  // --- Eksen basina hiz / ivme / yumusatma / trim ---
  bool isSpd = !strncmp(line, "SPD", 3), isAcc = !strncmp(line, "ACC", 3);
  bool isSmooth = !strncmp(line, "SMOOTH", 6), isTrim = !strncmp(line, "TRIM", 4);
  if (isSpd || isAcc || isSmooth || isTrim) {
    float v;
    int8_t i = parseAxisCommand(line, isSmooth ? 6 : (isTrim ? 4 : 3), v);
    if (i < 0) { Serial.println(F("ERR:AXIS_FORMAT")); return; }
    bool pair = (i == SHOULDER_A || i == SHOULDER_B);
    if (isSpd) {
      if (v < 5.0f || v > 360.0f) { Serial.println(F("ERR:SPEED_RANGE")); return; }
      if (pair) axes[SHOULDER_A].vMax = axes[SHOULDER_B].vMax = v; else axes[i].vMax = v;
    } else if (isAcc) {
      if (v < 10.0f || v > 2000.0f) { Serial.println(F("ERR:ACCEL_RANGE")); return; }
      if (pair) axes[SHOULDER_A].aMax = axes[SHOULDER_B].aMax = v; else axes[i].aMax = v;
    } else if (isSmooth) {
      if (v < 10.0f || v > SMOOTH_MAX_N * 10.0f) { Serial.println(F("ERR:SMOOTH_RANGE")); return; }
      uint8_t n = (uint8_t)lroundf(v / 10.0f);
      if (pair) { setSmooth(SHOULDER_A, n); setSmooth(SHOULDER_B, n); } else setSmooth(i, n);
    } else {
      // Trim omuz ciftinde de motor basinadir: amac iki motoru tam ayni noktaya getirmek
      if (v < -20.0f || v > 20.0f) { Serial.println(F("ERR:TRIM_RANGE")); return; }
      axes[i].trim = v;
      writeAxis(i, true);
    }
    Serial.println(F("OK"));
    return;
  }

  // --- Tum eksenler: A:67,105,*,66,... ---
  if (line[0] == 'A' && line[1] == ':') {
    float vals[NUM_SERVOS];
    bool  use[NUM_SERVOS];
    uint8_t count = 0;
    char *save = nullptr;
    char *tok = strtok_r(line + 2, ",", &save);
    while (tok) {
      if (count >= NUM_SERVOS) { Serial.println(F("ERR:AXIS_COUNT")); return; }
      if (!strcmp(tok, "*")) {
        use[count] = false;
        vals[count] = 0;
      } else {
        use[count] = true;
        if (!parseFloatStrict(tok, vals[count]) || vals[count] < 0.0f || vals[count] > 180.0f) {
          Serial.println(F("ERR:ANGLE_FORMAT")); return;
        }
      }
      count++;
      tok = strtok_r(nullptr, ",", &save);
    }
    if (count != NUM_SERVOS) { Serial.println(F("ERR:AXIS_COUNT")); return; }
    if (use[SHOULDER_A] && use[SHOULDER_B] && fabsf(vals[SHOULDER_A] - vals[SHOULDER_B]) > 0.01f) {
      Serial.println(F("ERR:SHOULDER_PAIR_MISMATCH")); return;
    }
    for (uint8_t i = 0; i < SHOULDER_A; i++) {
      if (use[i]) setTarget(i, vals[i]);
    }
    if (use[SHOULDER_A] || use[SHOULDER_B]) setTarget(SHOULDER_A, use[SHOULDER_A] ? vals[SHOULDER_A] : vals[SHOULDER_B]);
    completionPending = true;
    Serial.println(F("OK"));
    return;
  }

  // --- Tek eksen: S7:90 ---
  if (line[0] == 'S') {
    char *colon = strchr(line, ':');
    if (!colon || colon == line + 1) { Serial.println(F("ERR:AXIS_FORMAT")); return; }
    *colon = '\0';
    long n;
    float angle;
    if (!parseIntStrict(line + 1, n) || n < 1 || n > NUM_SERVOS ||
        !parseFloatStrict(colon + 1, angle) || angle < 0.0f || angle > 180.0f) {
      Serial.println(F("ERR:ANGLE_RANGE")); return;
    }
    setTarget(n - 1, angle);
    completionPending = true;
    Serial.println(F("OK"));
    return;
  }

  Serial.println(F("ERR:UNKNOWN_COMMAND"));
}

void readSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    lastRxMs = millis();
    linkTripped = false;
    if (c == '\n' || c == '\r') {
      if (rxOverflow) {
        Serial.println(F("ERR:LINE_TOO_LONG"));
      } else if (rxLen > 0) {
        rxBuf[rxLen] = '\0';
        handleLine(rxBuf);
      }
      rxLen = 0;
      rxOverflow = false;
    } else if ((uint8_t)c < 0x20 || (uint8_t)c > 0x7E) {
      // gurultu / gecersiz bayt: yok say (kablo parazitine karsi)
    } else if (rxLen < sizeof(rxBuf) - 1) {
      rxBuf[rxLen++] = c;
    } else {
      rxOverflow = true;
    }
  }
}

// ----------------------------------------------------------
//  HAREKET MOTORU (TRAPEZ + HAREKETLI ORTALAMA = S-EGRISI)
// ----------------------------------------------------------
// Tek eksen icin bir zaman adimi. true = hala hareket ediyor.
bool stepAxis(Axis &a, uint8_t i, float dt) {
  float err = a.target - a.pos;
  float d   = fabsf(err);

  float vLim = a.vMax * speedScale;
  float aLim = max(a.aMax * speedScale, MIN_BRAKE_ACCEL);

  // 1) Trapez planlayici
  if (d < POS_EPS && fabsf(a.vel) < VEL_EPS) {
    a.pos = a.target;
    a.vel = 0;
  } else {
    float dir = (err > 0) ? 1.0f : -1.0f;

    // Ayrik zamanda kalan mesafede durabilecegimiz en yuksek hiz:
    //   v <= a*dt*(sqrt(1/4 + 2d/(a*dt^2)) - 1/2)
    // (surekli formul sqrt(2ad) son adimda hedefe hizla carptirir)
    float vBrake = aLim * dt * (sqrtf(0.25f + 2.0f * d / (aLim * dt * dt)) - 0.5f);
    float vDesired = dir * min(vLim, vBrake);

    float maxDv = aLim * dt;
    a.vel += clampf(vDesired - a.vel, -maxDv, maxDv);

    float step = a.vel * dt;
    if ((err > 0 && a.pos + step >= a.target) || (err < 0 && a.pos + step <= a.target)) {
      a.pos = a.target;
      a.vel = 0;
    } else {
      a.pos += step;
    }
  }

  // 2) Hareketli ortalama: trapezin ivme basamaklarini rampaya cevirir (S-egrisi)
  int16_t c = toCenti(a.pos);
  a.ringSum += (int32_t)c - a.ring[a.ringIdx];
  a.ring[a.ringIdx] = c;
  if (++a.ringIdx >= a.smoothN) a.ringIdx = 0;
  float smooth = (float)a.ringSum / (100.0f * a.smoothN);
  bool ringSettled = (a.ringSum == (int32_t)c * a.smoothN);

  // 3) Hafif ustel filtre; durusta son kirintiyi temizle (servo titremez)
  a.out += filterAlpha * (smooth - a.out);
  bool atRest = (a.vel == 0 && a.pos == a.target && ringSettled);
  if (atRest && fabsf(a.pos - a.out) < FILT_SNAP) a.out = a.pos;
  a.out = limitAngle(i, a.out);

  return !atRest || a.out != a.pos;
}

bool updateMotion(float dt) {
  bool moving = false;
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    if (i == SHOULDER_B) continue;            // omuz B, A'yi izler
    if (stepAxis(axes[i], i, dt)) moving = true;
  }
  syncShoulderPair();
  for (uint8_t i = 0; i < NUM_SERVOS; i++) writeAxis(i);
  return moving;
}

// ----------------------------------------------------------
//  SETUP / LOOP
// ----------------------------------------------------------
void setup() {
  Serial.begin(115200);

  // Varsayilanlar, sonra varsa kayitli ayarlar
  for (uint8_t i = 0; i < NUM_SERVOS; i++) axes[i].out = limitAngle(i, HOME_ANGLE[i]);
  applyDefaults();
  bool settingsLoaded = loadSettings();

  // Kayitli poz varsa oradan basla: kart her USB baglantisinda yeniden baslasa bile kol sicramaz
  float startPose[NUM_SERVOS];
  bool poseRestored = loadPose(startPose);
  if (!poseRestored) for (uint8_t i = 0; i < NUM_SERVOS; i++) startPose[i] = limitAngle(i, HOME_ANGLE[i]);

  // Asamali baslatma: servolari tek tek bagla (akim sicramasini azaltir)
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Axis &a = axes[i];
    float h = startPose[i];
    a.pos = a.target = a.out = h;
    a.vel = 0;
    fillRing(a, h);
    parkedPose[i] = h;
    float servoAngle = clampf(h + a.trim, 0.0f, 180.0f);
    a.lastUs = angleToUs(SERVO_REVERSED[i] ? 180.0f - servoAngle : servoAngle);
    a.servo.attach(SERVO_PINS[i], PULSE_MIN_US, PULSE_MAX_US);
    writeAxis(i, true);
    delay(STARTUP_STAGGER_MS);
  }

  lastTickUs = micros();
  idleSinceMs = lastRxMs = millis();
  Serial.println(F("READY"));
  Serial.print(F("FW:")); Serial.println(F(FW_VERSION));
  Serial.println(settingsLoaded ? F("BOOT:SETTINGS_SAVED") : F("BOOT:SETTINGS_DEFAULT"));
  Serial.println(poseRestored ? F("BOOT:POSE_RESTORED") : F("BOOT:POSE_HOME"));
}

void loop() {
  readSerial();

  uint32_t now = micros();
  if ((uint32_t)(now - lastTickUs) >= CONTROL_PERIOD_US) {
    lastTickUs += CONTROL_PERIOD_US;

    // Dongu cok geciktiyse zamani yeniden senkronla (birikmis adimlarla ani sicrama yapma)
    if ((uint32_t)(now - lastTickUs) > 5UL * CONTROL_PERIOD_US) {
      lastTickUs = now;
      if (loopOverruns < 65535) loopOverruns++;
    }

    uint32_t t0 = micros();
    bool moving = updateMotion(CONTROL_DT);
    uint32_t took = micros() - t0;
    if (took > maxTickUs) maxTickUs = took;

    if ((wasMoving || completionPending) && !moving) {
      Serial.println(F("DONE"));
      completionPending = false;
    }
    if (moving) idleSinceMs = millis();
    wasMoving = moving;

    serviceParkWrite();
  }

  uint32_t nowMs = millis();

  // Baglanti bekcisi: hareket sirasinda bilgisayar susarsa kontrollu dur
  if (linkTimeoutMs && !linkTripped && wasMoving && (uint32_t)(nowMs - lastRxMs) > linkTimeoutMs) {
    linkTripped = true;
    controlledStop();
    Serial.println(F("WARN:LINK_LOST_STOP"));
  }

  // Hareketsiz kalinca pozu EEPROM'a yaz (yalnizca anlamli degisim varsa: EEPROM omru korunur)
  if (!wasMoving && parkWriteIdx < 0 && (uint32_t)(nowMs - idleSinceMs) > PARK_IDLE_MS) {
    float maxDiff = 0;
    for (uint8_t i = 0; i < NUM_SERVOS; i++) maxDiff = max(maxDiff, fabsf(axes[i].pos - parkedPose[i]));
    if (maxDiff >= PARK_MIN_CHANGE) beginPark();
    idleSinceMs = nowMs;
  }

  if (telemetryEnabled && (uint32_t)(nowMs - lastTelemetryMs) >= TELEMETRY_PERIOD_MS) {
    lastTelemetryMs = nowMs;
    printPositions();
  }
}
