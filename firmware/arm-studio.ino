/*
  ============================================================
   8 EKSENLI ROBOT KOL - ARM STUDIO MOTION CORE v3.0
  ============================================================
   Ozellikler:
   - Sabit zaman adimli (100 Hz) hareket dongusu
   - Trapezoidal hiz profili (ivmelenme / sabit hiz / frenleme = RAMP)
   - Ivme sinirli, hedefe yaklasirken sqrt tabanli yumusak frenleme
   - Cikista ustel alcak geciren filtre (jitter ve titreme sonumleme)
   - Bagimsiz eksen hareketi ve tek hedefli omuz motor cifti (A7/A8)
   - 10 Hz planlayici telemetrisi (fiziksel sensor geri bildirimi degildir)
   - Katı sayisal komut dogrulamasi ve acik hata kodlari
   - Mikrosaniye cozunurlukte PWM (writeMicroseconds)
   - Eksen basina min/max yazilim limitleri
   - Kontrollu STOP ve aninda ESTOP
   - String yerine char tampon (heap parcalanmasi yok)
   - Asamali baslatma (yol acilis akim sicramasini azaltir)

   SERI KOMUTLAR (115200 baud, satir sonu \n veya \r):
     A1 / S1 = Agiz, A2 / S2 = Agiz döndüren, A3 / S3 = Kafa
     A4 / S4 = Gövde ileri geri, A5 / S5 = Eklemli sol kol, A6 / S6 = Taban dönüşü
     A7 / S7 = Omuz sag motor, A8 / S8 = Omuz sol motor (ortak hedef)
     S<n>:<aci>        Tek eksen            ornek: S7:90
     A:a1,a2,...,a8    Tum eksenler         ornek: A:67,105,*,66,97,82,90,90
                       ('*' = o ekseni degistirme)
     HOME / CENTER     Baslangic konumuna don
     STOP              Kontrollu durdur (ivmeyle yavaslayarak)
     ESTOP             Aninda durdur
     SPD<n>:<deg/s>    Eksen max hizi       ornek: SPD1:80
     ACC<n>:<deg/s2>   Eksen ivmesi         ornek: ACC1:200
     SPEED:<1-100>     Genel hiz yuzdesi    ornek: SPEED:50
     FILT:<0.02-1.0>   Filtre katsayisi (1.0 = filtre kapali, kucuk = daha yumusak)
     TELEM:<0|1>       Planlayici pozisyon telemetrisi
     PING              Baglanti testi (PONG)
     POS?              Anlik acilari yazdir
     INFO?             Ayarlari yazdir
   Cikti: READY, OK, ERR, POS:..., DONE (hareket bitince)
  ============================================================
*/

#include <Servo.h>
#include <math.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

#define FW_VERSION "3.1"

// ----------------------------------------------------------
//  DONANIM AYARLARI
// ----------------------------------------------------------
const uint8_t NUM_SERVOS = 8;
const uint8_t SERVO_PINS[NUM_SERVOS] = {2, 3, 4, 5, 6, 7, 8, 9};
// A8 (D9) karsi montajli oldugu icin PWM yonunu tersle; arayuzde hedef A7 ile aynidir.
const bool SERVO_REVERSED[NUM_SERVOS] = {false, false, false, false, false, false, false, true};
const char *const AXIS_NAMES[NUM_SERVOS] = {
  "Agiz", "Agiz döndüren", "Kafa", "Gövde ileri geri",
  "Eklemli sol kol", "Taban dönüşü", "Omuz sag motor", "Omuz sol motor"
};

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

const float DEFAULT_VMAX  = 60.0f;    // derece/saniye
const float DEFAULT_ACCEL = 150.0f;   // derece/saniye^2
const float DEFAULT_FILTER_ALPHA = 0.30f;  // 0.02 .. 1.0

const float POS_EPS     = 0.05f;      // hedefe varis toleransi (derece)
const float VEL_EPS     = 1.0f;       // durma hizi esigi (derece/s)
const float MIN_BRAKE_ACCEL = 10.0f;  // kontrollu durus icin alt frenleme ivmesi

const uint16_t STARTUP_STAGGER_MS = 120;  // servolar arasi baslatma gecikmesi

// ----------------------------------------------------------
//  VERI YAPILARI
// ----------------------------------------------------------
struct Axis {
  Servo    servo;
  float    pos;        // profil (ideal) konum
  float    vel;        // profil hizi
  float    target;     // hedef
  float    filt;       // filtrelenmis cikis
  float    vMax;       // max hiz
  float    aMax;       // ivme
  uint16_t lastUs;     // son yazilan darbe
};

Axis axes[NUM_SERVOS];

float speedScale  = 1.0f;
float filterAlpha = DEFAULT_FILTER_ALPHA;
bool  wasMoving   = false;
bool  completionPending = false;
bool  telemetryEnabled = false;

uint32_t lastTickUs = 0;
uint32_t lastTelemetryMs = 0;
const uint16_t TELEMETRY_PERIOD_MS = 100;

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

static inline uint16_t angleToUs(float a) {
  float us = PULSE_MIN_US + (a / 180.0f) * (PULSE_MAX_US - PULSE_MIN_US);
  return (uint16_t)(us + 0.5f);
}

void writeAxis(uint8_t i, bool force = false) {
  float servoAngle = SERVO_REVERSED[i] ? 180.0f - axes[i].filt : axes[i].filt;
  uint16_t us = angleToUs(servoAngle);
  if (force || us != axes[i].lastUs) {
    axes[i].servo.writeMicroseconds(us);
    axes[i].lastUs = us;
  }
}

void setTarget(uint8_t i, float angle) {
  if (i == 6 || i == 7) {
    float shared = clampf(angle, 47.0f, 131.0f);
    axes[6].target = shared;
    axes[7].target = shared;
    return;
  }
  axes[i].target = limitAngle(i, angle);
}

void printPositions() {
  Serial.print(F("POS:"));
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Serial.print(axes[i].filt, 1);
    if (i < NUM_SERVOS - 1) Serial.print(',');
  }
  Serial.println();
}

void printInfo() {
  Serial.print(F("FW:")); Serial.println(F(FW_VERSION));
  Serial.print(F("SPEED:")); Serial.print((int)(speedScale * 100)); Serial.println('%');
  Serial.print(F("FILT:")); Serial.println(filterAlpha, 2);
  Serial.println(F("MODE:INDEPENDENT+SHOULDER_PAIR"));
  Serial.print(F("TELEM:")); Serial.println(telemetryEnabled ? 1 : 0);
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Serial.print(F("A")); Serial.print(i + 1); Serial.print(' ');
    Serial.print(AXIS_NAMES[i]);
    Serial.print(F(" pin=")); Serial.print(SERVO_PINS[i]);
    Serial.print(F(" vmax=")); Serial.print(axes[i].vMax, 0);
    Serial.print(F(" acc=")); Serial.print(axes[i].aMax, 0);
    Serial.print(F(" lim="));  Serial.print(MIN_ANGLE[i], 0);
    Serial.print('-');         Serial.println(MAX_ANGLE[i], 0);
  }
}

// ----------------------------------------------------------
//  KOMUT ISLEME
// ----------------------------------------------------------
void controlledStop() {
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    float aLim = max(axes[i].aMax * speedScale, MIN_BRAKE_ACCEL);
    float stopDist = axes[i].vel * fabsf(axes[i].vel) / (2.0f * aLim);
    setTarget(i, axes[i].pos + stopDist);
  }
}

void emergencyStop() {
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    axes[i].vel = 0;
    axes[i].target = axes[i].pos;
  }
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
  if (!strcmp(line, "INFO?")) { printInfo(); return; }
  if (!strcmp(line, "PING")) { Serial.println(F("PONG")); return; }
  if (!strcmp(line, "VERSION?")) { Serial.print(F("FW:")); Serial.println(F(FW_VERSION)); return; }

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

  // --- Eksen basina hiz / ivme ---
  if (!strncmp(line, "SPD", 3) || !strncmp(line, "ACC", 3)) {
    bool isSpd = (line[0] == 'S');
    char *colon = strchr(line, ':');
    if (!colon) { Serial.println(F("ERR:AXIS_FORMAT")); return; }
    *colon = '\0';
    long n;
    float v;
    if (!parseIntStrict(line + 3, n) || n < 1 || n > NUM_SERVOS || !parseFloatStrict(colon + 1, v)) {
      Serial.println(F("ERR:AXIS_FORMAT")); return;
    }
    if (isSpd) {
      if (v < 5.0f || v > 360.0f) { Serial.println(F("ERR:SPEED_RANGE")); return; }
      if (n == 7 || n == 8) axes[6].vMax = axes[7].vMax = v;
      else axes[n - 1].vMax = v;
    } else {
      if (v < 10.0f || v > 2000.0f) { Serial.println(F("ERR:ACCEL_RANGE")); return; }
      if (n == 7 || n == 8) axes[6].aMax = axes[7].aMax = v;
      else axes[n - 1].aMax = v;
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
    if (use[6] && use[7] && fabsf(vals[6] - vals[7]) > 0.01f) {
      Serial.println(F("ERR:SHOULDER_PAIR_MISMATCH")); return;
    }
    for (uint8_t i = 0; i < 6; i++) {
      if (use[i]) setTarget(i, vals[i]);
    }
    if (use[6] || use[7]) setTarget(6, use[6] ? vals[6] : vals[7]);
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
    if (c == '\n' || c == '\r') {
      if (rxOverflow) {
        Serial.println(F("ERR:LINE_TOO_LONG"));
      } else if (rxLen > 0) {
        rxBuf[rxLen] = '\0';
        handleLine(rxBuf);
      }
      rxLen = 0;
      rxOverflow = false;
    } else if (rxLen < sizeof(rxBuf) - 1) {
      rxBuf[rxLen++] = c;
    } else {
      rxOverflow = true;
    }
  }
}

// ----------------------------------------------------------
//  HAREKET MOTORU (BAĞIMSIZ EKSEN + RAMP + FILTRE)
// ----------------------------------------------------------
bool updateMotion(float dt) {
  bool moving = false;

  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    Axis &a = axes[i];
    float err = a.target - a.pos;
    float d   = fabsf(err);

    float vLim = a.vMax * speedScale;
    float aLim = a.aMax * speedScale;

    if (d < POS_EPS && fabsf(a.vel) < VEL_EPS) {
      // Hedefe vardi
      a.pos = a.target;
      a.vel = 0;
    } else {
      float dir = (err > 0) ? 1.0f : -1.0f;

      // Frenleme mesafesine gore izin verilen hiz: v = sqrt(2*a*d)
      float vDecel = sqrtf(2.0f * aLim * d);
      float vDesired = dir * min(vLim, vDecel);

      // Ivme sinirlamasi (RAMP)
      float maxDv = aLim * dt;
      float dv = clampf(vDesired - a.vel, -maxDv, maxDv);
      a.vel += dv;

      float step = a.vel * dt;

      // Asim (overshoot) korumasi
      if ((err > 0 && a.pos + step >= a.target) ||
          (err < 0 && a.pos + step <= a.target)) {
        a.pos = a.target;
        a.vel = 0;
      } else {
        a.pos += step;
      }
    }

    // 2) Cikis yumusatma filtresi (ustel alcak geciren)
    a.filt += filterAlpha * (a.pos - a.filt);
    if (fabsf(a.pos - a.filt) < 0.02f) a.filt = a.pos;

    a.filt = limitAngle(i, a.filt);
    writeAxis(i);

    if (a.vel != 0 || a.pos != a.target || a.filt != a.pos) moving = true;
  }

  return moving;
}

// ----------------------------------------------------------
//  SETUP / LOOP
// ----------------------------------------------------------
void setup() {
  Serial.begin(115200);

  // Asamali baslatma: servolari tek tek bagla (akim sicramasini azaltir)
  for (uint8_t i = 0; i < NUM_SERVOS; i++) {
    float h = limitAngle(i, HOME_ANGLE[i]);
    axes[i].pos    = h;
    axes[i].filt   = h;
    axes[i].target = h;
    axes[i].vel    = 0;
    axes[i].vMax   = DEFAULT_VMAX;
    axes[i].aMax   = DEFAULT_ACCEL;
    float servoHome = SERVO_REVERSED[i] ? 180.0f - h : h;
    axes[i].lastUs = angleToUs(servoHome);

    axes[i].servo.attach(SERVO_PINS[i], PULSE_MIN_US, PULSE_MAX_US);
    writeAxis(i, true);
    delay(STARTUP_STAGGER_MS);
  }

  lastTickUs = micros();
  Serial.println(F("READY"));
  Serial.print(F("FW:")); Serial.println(F(FW_VERSION));
}

void loop() {
  readSerial();

  uint32_t now = micros();
  if ((uint32_t)(now - lastTickUs) >= CONTROL_PERIOD_US) {
    lastTickUs += CONTROL_PERIOD_US;

    // Dongu cok geciktiyse zamani yeniden senkronla
    if ((uint32_t)(now - lastTickUs) > 5UL * CONTROL_PERIOD_US) {
      lastTickUs = now;
    }

    bool moving = updateMotion(CONTROL_DT);

    if ((wasMoving || completionPending) && !moving) {
      Serial.println(F("DONE"));
      completionPending = false;
    }
    wasMoving = moving;
  }

  uint32_t nowMs = millis();
  if (telemetryEnabled && (uint32_t)(nowMs - lastTelemetryMs) >= TELEMETRY_PERIOD_MS) {
    lastTelemetryMs = nowMs;
    printPositions();
  }
}