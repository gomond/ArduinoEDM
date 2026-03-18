#include <Arduino.h>
#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
#include <EEPROM.h>
#include "7semi_HX711.h"
#include "edm_shared.h"

// --- USER CONFIGURATION ---
extern const bool STEP_DIR_SWAP = true;
extern const bool ENC_DIR_SWAP = false;
extern const bool ENC_HAS_Z = false;  // set true only if encoder index (Z) is physically wired
extern const bool ALARM_ACTIVE_LOW = true;
extern const bool LIMIT_ACTIVE_LOW = true;

// --- EEPROM Persistence (survives reboots/reflash) ---
extern const uint16_t EEPROM_MAGIC = 0xABCD;
extern const uint16_t EEPROM_MAGIC_ADDR = 0;
extern const uint16_t EEPROM_JAM_THRESH_ADDR = 2;          // int16_t
extern const uint16_t EEPROM_SPARK_ENTER_ADDR = 4;        // int16_t
extern const uint16_t EEPROM_SHORT_ENTER_ADDR = 6;        // int16_t
extern const uint16_t EEPROM_USED = 8;

// --- Hardware Pins (UNO R4 Minima/WiFi) ---
extern const int STEP_PIN = 5;
extern const int DIR_PIN = 6;
extern const int ALARM_PIN = 7;
extern const int LOWER_LIMIT_PIN = 8;  // Optional: for additional safety limit switch input
extern const int UPPER_LIMIT_PIN = 9;  // Optional: for additional safety limit switch input

// Scale connection per your recommended pinout.
extern const int encA = 2;  // Scale A -> D2 (interrupt)
extern const int encB = 3;  // Scale B -> D3 (interrupt)
extern const int encZ = 4;  // Scale Z -> D4 (index, optional)

// --- Mechanical Specs ---
float ticksPerMm = 53.0;  // Runtime calibration value (ticks/mm)
extern const float STEPS_PER_MM = 400.0;  // 2000 ppr / 5 mm pitch = 400 steps/mm
extern const float SOFT_LIMIT_MIN_MM = 0.0;
extern const float SOFT_LIMIT_MAX_MM = 255.0;

// --- Pulse and Motion Limits ---
extern const unsigned int STEP_PULSE_US = 4;
extern const double MAX_STEP_RATE = 50000.0;   // steps/sec (increased 10x for recalibrated encoder)
extern const double MIN_STEP_RATE = 20.0;    // low crawl speed for precise final settle
extern const double DEFAULT_MOVE_STEP_RATE = 20000.0;  // default cruise speed when m[mm] is used without speed
extern const double HOME_STEP_RATE = 18000.0;  // dedicated homing speed (steps/sec) (increased 10x)
extern const long POSITION_DEADBAND_TICKS = 1;  // 1 encoder tick stop window for high precision
extern const long SPEED_RAMP_TICKS = 800;  // decelerate over final travel to reduce overshoot in speed mode

// --- Fault/Stall Checks ---
extern const unsigned long STALL_DETECT_MS = 1800;  // no-encoder-motion window before fault
extern const unsigned long STALL_ARM_DELAY_MS = 1200;  // grace time after a move command before stall checks arm
extern const unsigned long HOME_STALL_DETECT_MS = 350;  // homing-specific encoder stall window
extern const unsigned long HOME_STALL_ARM_DELAY_MS = 120;  // grace time before homing stall checks arm
extern const unsigned long HOME_TIMEOUT_MS = 45000;
extern const float HOME_BACKOFF_MM = 1.0;  // back off switch after homing so normal moves are unblocked
extern const unsigned long HOME_JAM_SAMPLE_MS = 15;  // HX711 sample cadence during homing jam checks (80 SPS hardware)
extern const unsigned long HOME_JAM_ARM_DELAY_MS = 350;  // wait after homing starts before checking jam threshold
extern const uint8_t HOME_JAM_TRIP_SAMPLES = 3;  // require consecutive over-threshold samples to fault
extern const float JOG_TEST_MM = 0.50;  // per-command jog distance for safe testing
extern const unsigned long JOG_TIMEOUT_MS = 3000;

// --- HX711 Sampling Stability ---
extern const unsigned long HX_READ_INTERVAL_MS = 12;  // min interval between HX reads; tuned for 80 SPS HX711 (~12.5 ms/sample)
extern const long HX_OUTLIER_ABS_CG = 12000;  // reject single-sample jumps larger than this (centi-g)

// --- EDM Gap Simulation (HX711 + load cell) ---
extern const int HX_DOUT_PIN = 10;
extern const int HX_SCK_PIN = 11;
float hx711ScaleFactor = 230.0f;  // raw units per gram (same meaning as your working HX711 sketch)
bool edmFeedTowardLower = true;  // true: feed toward lower end, false: feed toward upper end
long gapSparkEnter = 1200;
long gapSparkExit = 900;
long gapShortEnter = 3500;
long gapShortExit = 2500;
long gapTargetHorizonTicks = 2500;
double edmFeedRate = 800.0;   // steps/sec while "gap open"
double edmSparkRate = 120.0;   // steps/sec while in "spark" band
double edmRetractRate = 3000.0;  // steps/sec while "short/contact"
extern const float LOADCELL_ALPHA = 0.18f;
HX711_7semi scale(HX_DOUT_PIN, HX_SCK_PIN);

// --- Motion Variables ---
double output = 0, target = 0;

volatile long encoderCount = 0;
volatile bool indexPulseSeen = false;
volatile unsigned long indexPulseCount = 0;

bool isEnabled = false;
bool systemFault = false;
bool isHomed = false;
double commandSpeedLimit = 0.0;  // 0 = no limit; >0 = max steps/sec for current move
long lastMoveStartTicks = 0;
bool hasMoveForCalibration = false;

unsigned long lastMotionMs = 0;
unsigned long motionCommandStartedMs = 0;
long lastEncoderForStall = 0;

bool stepPinHigh = false;
unsigned long pulseStartedUs = 0;
unsigned long lastStepUs = 0;

bool edmSimEnabled = false;
bool edmLoadCellReady = false;
long loadCellTare = 0;
long loadCellInstantRaw = 0;
long loadCellInstantDeltaAbs = 0;
long loadCellRaw = 0;
float loadCellFiltered = 0.0f;
long loadCellRawDeltaAbs = 0;
long loadCellDeltaAbs = 0;
long loadCellSignedDelta = 0;
long gapSignal = 0;
bool edmInvertHxSignal = true;
bool edmCycleComplete = false;
long edmRetractPulseTicks = 530;  // ~10.0 mm at default 53 ticks/mm
bool edmShortRetractActive = false;
long edmShortRetractTarget = 0;
unsigned long edmShortPauseMs = 30;
bool edmShortPauseActive = false;
unsigned long edmShortPauseUntilMs = 0;
HxFilterState hxFilterState = {0, false, 0, {0, 0, 0, 0, 0}, 0, 0};
bool homeJamCheckEnabled = true;
long homeJamThresholdAbs = 6000;  // centi-g abs delta from tare during homing
unsigned long homeJamStartMs = 0;
unsigned long homeJamLastSampleMs = 0;
uint8_t homeJamOverThresholdCount = 0;
long homeJamPeakDeltaAbs = 0;
bool ansiDashboardEnabled = false;
bool ansiDashboardNeedsClear = false;
GapState gapState = GAP_OPEN;
PanelProtocolState panelState = {false, 100, 0, 2000, true, 0, false, false};

bool isLowerLimitActive();
bool isUpperLimitActive();
bool isDirectionTowardLower(bool dirCmd);
bool isDirectionBlockedByLimit(bool dirCmd);
bool readHxRaw(long &rawValue);
long medianOf5(long *values, uint8_t count);
bool refreshHxSample(bool forceRead);
bool checkHomeJamFault();
bool checkHomeEncoderStall(unsigned long stageStartMs, long &lastEncoder, unsigned long &lastEncoderMotionMs);
bool handleHomingSerialAbort();
void updateLoadCellGapModel();
void applyEdmGapControl();
const char* gapStateName();
void printEdmSettings();
void renderAnsiDashboard();
bool tryHandlePanelHeartbeat(char firstChar);
bool tryHandleStructuredPanelCommand(char firstChar);
void emitPanelStat();
void sendPanelAck(char cmd);
void sendPanelErr(char cmd, const char *code, const char *reason);
void sendPanelAckCmd(const char *cmdId, const char *op);
void sendPanelErrCmd(const char *cmdId, const char *op, const char *code, const char *reason);
void sendPanelRspCmd(const char *cmdId, const char *op, const char *payload);
void loadConfigFromEeprom();
void saveJamThresholdToEeprom();
void factoryResetEeprom();
void processSerialCommand();
void runStepGenerator(double requestedRate);
void homeAxisToIndex();
void safeJogTest(float jogMm);
void checkGlobalSafety();
bool isAlarmActive();
void readEncoderA();

#line 167 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long mmToTicks(float mm);
#line 171 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
float ticksToMm(long ticks);
#line 175 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMinTicks();
#line 179 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMaxTicks();
#line 183 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void setup();
#line 218 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void loop();
#line 167 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long mmToTicks(float mm) {
  return (long)(mm * ticksPerMm);
}

float ticksToMm(long ticks) {
  return (float)ticks / ticksPerMm;
}

long softLimitMinTicks() {
  return mmToTicks(SOFT_LIMIT_MIN_MM);
}

long softLimitMaxTicks() {
  return mmToTicks(SOFT_LIMIT_MAX_MM);
}

void setup() {
  Serial.begin(115200);

  pinMode(STEP_PIN, OUTPUT);
  pinMode(DIR_PIN, OUTPUT);
  pinMode(ALARM_PIN, INPUT_PULLUP);
  pinMode(LOWER_LIMIT_PIN, INPUT_PULLUP);
  pinMode(UPPER_LIMIT_PIN, INPUT_PULLUP);
  pinMode(HX_DOUT_PIN, INPUT);
  pinMode(HX_SCK_PIN, OUTPUT);
  digitalWrite(HX_SCK_PIN, LOW);

  pinMode(encA, INPUT_PULLUP);
  pinMode(encB, INPUT_PULLUP);
  if (ENC_HAS_Z) {
    pinMode(encZ, INPUT_PULLUP);
  }
  attachInterrupt(digitalPinToInterrupt(encA), readEncoderA, RISING);

  scale.begin();
  scale.setGain(GAIN_128);
  scale.setTimeout(20);   // 80 SPS hardware should present data within ~12.5 ms; keep timeout short
  scale.setScale(hx711ScaleFactor);

  digitalWrite(STEP_PIN, LOW);
  digitalWrite(DIR_PIN, LOW);

  lastMotionMs = millis();

  loadConfigFromEeprom();

  Serial.println("\n--- STEP/DIR SERVO READY ---");
  printMenu();
}

void loop() {
  if (Serial.available() > 0) {
    processSerialCommand();
  }

  updateIndexPulse();
  checkGlobalSafety();

  refreshHxSample(false);  // keep HX pipeline warm regardless of EDM sim mode
  if (edmSimEnabled) {
    updateLoadCellGapModel();
  }

  if (panelState.enabled && panelState.heartbeatSeen && !panelState.heartbeatTimedOut) {
    if (millis() - panelState.lastHeartbeatMs > panelState.heartbeatTimeoutMs) {
      panelState.heartbeatTimedOut = true;
      isEnabled = false;
      commandSpeedLimit = 0.0;
      edmShortRetractActive = false;
      edmShortPauseActive = false;
      edmShortPauseUntilMs = 0;
      if (panelState.heartbeatDisableSim) {
        edmSimEnabled = false;
      }
      stopPulses();
      if (panelState.heartbeatDisableSim) {
        Serial.println("EVT,0,LINK_LOST,WARN,panel heartbeat timeout hold-lock sim-off");
      } else {
        Serial.println("EVT,0,LINK_LOST,WARN,panel heartbeat timeout hold-lock");
      }
    }
  }

  if (systemFault || !isEnabled) {
    stopPulses();
  } else {
    if (edmSimEnabled) {
      applyEdmGapControl();
    }
    applySoftLimits();
    long posErr = (long)target - encoderCount;
    double targetRate = (commandSpeedLimit > 0.0) ? commandSpeedLimit : DEFAULT_MOVE_STEP_RATE;
    long absErr = labs(posErr);
    double desiredRate = targetRate;
    if (absErr < SPEED_RAMP_TICKS) {
      desiredRate = ((double)absErr / (double)SPEED_RAMP_TICKS) * targetRate;
      if (desiredRate < MIN_STEP_RATE) desiredRate = MIN_STEP_RATE;
    }
    output = (posErr >= 0) ? desiredRate : -desiredRate;

    runStepGenerator(output);
  }

  if (panelState.enabled && (millis() - panelState.lastStatMs >= panelState.statIntervalMs)) {
    emitPanelStat();
    panelState.lastStatMs = millis();
  }

  static unsigned long lastPrint = 0;
  static unsigned long lastIndexPulseCount = 0;
  if (!panelState.enabled && (millis() - lastPrint > 500)) {
    bool zPinHigh = ENC_HAS_Z ? (digitalRead(encZ) == HIGH) : false;
    unsigned long pulseCountSnapshot = indexPulseCount;
    bool newIndexEdge = (pulseCountSnapshot != lastIndexPulseCount);

    if (ansiDashboardEnabled) {
      renderAnsiDashboard();
    } else {
      Serial.print("Pos: ");
      Serial.print(ticksToMm(encoderCount), 3);
      Serial.print("mm | Target: ");
      Serial.print(ticksToMm((long)target), 3);
      Serial.print("mm | Cmd: ");
      Serial.print(output, 0);
      Serial.print(" st/s");
      Serial.print(" | Zpin: ");
      if (ENC_HAS_Z) Serial.print(zPinHigh ? "HIGH" : "LOW");
      else Serial.print("N/A");
      Serial.print(" | Zedge: ");
      if (ENC_HAS_Z) Serial.print(newIndexEdge ? "HIT" : "-");
      else Serial.print("N/A");
      Serial.print(" | Zcount: ");
      if (ENC_HAS_Z) Serial.print(pulseCountSnapshot);
      else Serial.print("N/A");
      Serial.print(" | LIM L:");
      Serial.print(isLowerLimitActive() ? "ON" : "off");
      Serial.print(" U:");
      Serial.print(isUpperLimitActive() ? "ON" : "off");
      Serial.print(" | Scale:");
      Serial.print(ticksPerMm, 3);
      Serial.print(" t/mm");
      if (edmSimEnabled) {
        Serial.print(" | GAP:");
        Serial.print(gapStateName());
        Serial.print(" | LC|");
        Serial.print(loadCellDeltaAbs);
      }
      if (systemFault) Serial.print(" | !! FAULT (send 'r') !!");
      else if (!isEnabled) Serial.print(" | [LOCKED]");
      Serial.println();
    }
    lastIndexPulseCount = pulseCountSnapshot;
    lastPrint = millis();
  }
}



// --- EEPROM Configuration Persistence ---

void loadConfigFromEeprom() {
  uint16_t magic = 0;
  EEPROM.get(EEPROM_MAGIC_ADDR, magic);
  
  if (magic != EEPROM_MAGIC) {
    // First boot or corrupted EEPROM; use defaults and save them
    Serial.println(">> EEPROM not initialized; using defaults.");
    factoryResetEeprom();
    return;
  }

  int16_t val16;

  // Load jam threshold
  EEPROM.get(EEPROM_JAM_THRESH_ADDR, val16);
  if (val16 > 0) {
    homeJamThresholdAbs = val16;
    Serial.print(">> Loaded jam threshold from EEPROM: ");
    Serial.print(homeJamThresholdAbs);
    Serial.println(" centi-g");
  }

  // Load spark enter threshold
  EEPROM.get(EEPROM_SPARK_ENTER_ADDR, val16);
  if (val16 > 0) {
    gapSparkEnter = val16;
    Serial.print(">> Loaded gap spark enter from EEPROM: ");
    Serial.println(gapSparkEnter);
  }

  // Load short enter threshold
  EEPROM.get(EEPROM_SHORT_ENTER_ADDR, val16);
  if (val16 > 0) {
    gapShortEnter = val16;
    Serial.print(">> Loaded gap short enter from EEPROM: ");
    Serial.println(gapShortEnter);
  }
}

void saveJamThresholdToEeprom() {
  // Save magic + threshold
  EEPROM.put(EEPROM_MAGIC_ADDR, EEPROM_MAGIC);
  EEPROM.put(EEPROM_JAM_THRESH_ADDR, (int16_t)homeJamThresholdAbs);
}

void factoryResetEeprom() {
  // Wipe EEPROM and write defaults
  EEPROM.put(EEPROM_MAGIC_ADDR, EEPROM_MAGIC);
  EEPROM.put(EEPROM_JAM_THRESH_ADDR, (int16_t)6000);
  EEPROM.put(EEPROM_SPARK_ENTER_ADDR, (int16_t)1200);
  EEPROM.put(EEPROM_SHORT_ENTER_ADDR, (int16_t)3500);
}




