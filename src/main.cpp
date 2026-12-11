#include <Arduino.h>
#include "LoadModel.h"

// Pin map (docs/ASSIGNMENT.md 5.1)
constexpr uint8_t PIN_V1    = 25;
constexpr uint8_t PIN_V2    = 26;
constexpr uint8_t PIN_V3    = 27;
constexpr uint8_t PIN_PUMP  = 33;
constexpr uint8_t PIN_START = 18;
constexpr uint8_t PIN_STOP  = 19;
constexpr uint8_t PIN_RESET = 4;          // not 21/22: keep I2C free for later stages
constexpr uint8_t PIN_DIGITALERROR = 23;
constexpr uint8_t PIN_FLOW  = 13;         // simulated flow sensor: LOW = flow

// Timing in ms (docs/ASSIGNMENT.md 5.2)
constexpr unsigned long T_FLUID_1 = 10000;
constexpr unsigned long T_FLUID_2 = 8000;
constexpr unsigned long T_FLUID_3 = 15000;
constexpr unsigned long SWITCH_DELAY = 3000;  /// valve wait in a changeover

// Flow supervision (docs/ASSIGNMENT.md 6)
constexpr unsigned long FLOW_START_TIMEOUT = 3000;  /// max wait for flow after pump ON
constexpr unsigned long FLOW_STOP_TIMEOUT  = 3000;  /// max wait for flow to stop after pump OFF
constexpr unsigned long FLOW_DEBOUNCE      = 50;    /// FLOW must be stable this long to count

enum State {
  IDLE,
  RUNNING,
  ERROR_STATE
};

// Steps of the wash sequence inside RUNNING
enum Phase {
  PREPARE_FLUID_1,
  FLUID_1,
  CHANGE_1_TO_2,
  FLUID_2,
  CHANGE_2_TO_3,
  FLUID_3,
  COMPLETE
};

// Global variables
State state = IDLE;
Phase phase = PREPARE_FLUID_1; /// current step of the sequence, only used in RUNNING
int step = 0;                 /// sub-step inside the current phase (used by changeovers)
unsigned long startTime = 0;  /// millis() when the current state, phase or step began
bool errorFlag = false;       /// set when an unsafe condition is detected
bool lastStartLevel = HIGH;   /// previous START level, for edge detection
bool flowStable = false;      /// debounced FLOW state
bool flowRaw = false;         /// last raw FLOW reading
unsigned long flowChangeTime = 0; /// millis() of the last raw FLOW change

const char* stateName(State s) {
  switch (s) {
    case IDLE:        return "IDLE";
    case RUNNING:     return "RUNNING";
    case ERROR_STATE: return "ERROR";
  }
  return "?";
}

const char* phaseName(Phase p) {
  switch (p) {
    case PREPARE_FLUID_1: return "PREPARE_FLUID_1";
    case FLUID_1:         return "FLUID_1";
    case CHANGE_1_TO_2:   return "CHANGE_1_TO_2";
    case FLUID_2:         return "FLUID_2";
    case CHANGE_2_TO_3:   return "CHANGE_2_TO_3";
    case FLUID_3:         return "FLUID_3";
    case COMPLETE:        return "COMPLETE";
  }
  return "?";
}

// ---- Observers (energy model etc.) ----
// Observers get every output/state change; they must never change outputs.
typedef void (*OutputObserver)(uint8_t mask, bool inCycle, unsigned long nowMs);
constexpr uint8_t MAX_OBSERVERS = 4;
OutputObserver observers[MAX_OBSERVERS];
uint8_t observerCount = 0;
uint8_t outputMask = 0;           /// current OUT_* mask, written only by applyOutputs()
bool lastInCycle = false;         /// last inCycle value reported to the observers

LoadModel loadModel;              /// all component numbers live in LoadModel.cpp

void addObserver(OutputObserver o) {
  if (observerCount < MAX_OBSERVERS) observers[observerCount++] = o;
}

bool inCycle() { return state != IDLE; }  // ERROR keeps the ESP32 awake

// Report to observers; force = true also when nothing changed (profile/param change)
void notifyObservers(bool force = false) {
  bool cyc = inCycle();
  static uint8_t lastMask = 0xFF;
  if (!force && outputMask == lastMask && cyc == lastInCycle) return;
  lastMask = outputMask;
  lastInCycle = cyc;
  unsigned long now = millis();
  for (uint8_t i = 0; i < observerCount; i++) observers[i](outputMask, cyc, now);
}

// Temporary observer (Task 1): print the new instantaneous power
void printPowerObserver(uint8_t mask, bool cyc, unsigned long) {
  PowerBreakdown pw = loadModel.power(mask, cyc);
  Serial.printf("POWER: P_load = %lu.%03lu mW | P_supply = %lu.%03lu mW (profile %c, %s)\r\n",
                pw.load_uW / 1000, pw.load_uW % 1000, pw.supply_uW / 1000, pw.supply_uW % 1000,
                'A' + loadModel.profile, cyc ? "in cycle" : "between cycles");
}

// Only place that writes the outputs, so the safety rules are enforced here
void applyOutputs(bool pump, bool v1, bool v2, bool v3) {
  bool unsafe = (v1 + v2 + v3 > 1) || (pump && !(v1 || v2 || v3));
  if (unsafe) {
    pump = v1 = v2 = v3 = false;
    errorFlag = true;
    Serial.println("ERROR: unsafe output combination blocked");
  }

  // Pump OFF before valves change, pump ON only after valves are set
  if (!pump) digitalWrite(PIN_PUMP, LOW);
  digitalWrite(PIN_V1, v1);
  digitalWrite(PIN_V2, v2);
  digitalWrite(PIN_V3, v3);
  if (pump) digitalWrite(PIN_PUMP, HIGH);

  Serial.printf("Pump: %s | V1: %s | V2: %s | V3: %s\r\n",
                pump ? "ON" : "OFF", v1 ? "ON" : "OFF",
                v2 ? "ON" : "OFF", v3 ? "ON" : "OFF");

  outputMask = (v1 ? OUT_V1 : 0) | (v2 ? OUT_V2 : 0) | (v3 ? OUT_V3 : 0) | (pump ? OUT_PUMP : 0);
  notifyObservers();
}

void allOutputsOff() {
  applyOutputs(false, false, false, false);
}

void enterState(State s) {
  state = s;
  step = 0;
  startTime = millis();
  notifyObservers();  // in-cycle/standby may change without an output change
  if (s == RUNNING) return;  // the phases print their own "STATE:" line
  Serial.print("STATE: ");
  Serial.println(stateName(s));
}

void enterPhase(Phase p) {
  phase = p;
  step = 0;
  startTime = millis();
  Serial.print("STATE: ");
  Serial.println(phaseName(p));
}

void nextStep() {
  step++;
  startTime = millis();  // restart the timer once, on step change
}

bool waitDone(unsigned long ms) {
  return millis() - startTime >= ms;
}

// True only on the press (HIGH -> LOW), not while the button is held
bool startPressed() {
  bool level = digitalRead(PIN_START);
  bool pressed = (lastStartLevel == HIGH && level == LOW);
  lastStartLevel = level;
  return pressed;
}

// Debounce FLOW: accept a new level only after it is stable for FLOW_DEBOUNCE
void updateFlow() {
  bool raw = digitalRead(PIN_FLOW) == LOW;
  if (raw != flowRaw) {
    flowRaw = raw;
    flowChangeTime = millis();
  } else if (raw != flowStable && millis() - flowChangeTime >= FLOW_DEBOUNCE) {
    flowStable = raw;
  }
}

bool flowDetected() {
  return flowStable;
}

// Latches a fault; stateMachine() switches everything OFF and enters ERROR
void raiseError(const char* reason) {
  Serial.print("ERROR: ");
  Serial.println(reason);
  errorFlag = true;
}

// Pump is ON: wait for flow, then run the fluid timer while flow stays present
void fluidPhase(unsigned long duration, Phase next) {
  if (step == 0) {
    if (flowDetected()) {
      Serial.println("Flow detected");
      nextStep();  // fluid timer starts now
    } else if (waitDone(FLOW_START_TIMEOUT)) {
      raiseError("no flow after pump ON");
    }
  } else if (!flowDetected()) {
    raiseError("flow lost during fluid phase");
  } else if (waitDone(duration)) {
    enterPhase(next);
  }
}

// Steps 0-1: pump OFF -> wait until flow stops -> close valve.
// Returns true on the loop the valve is closed.
bool pumpOffThenClose(int valve) {
  if (step == 0) {
    applyOutputs(false, valve == 1, valve == 2, valve == 3);  // pump OFF, valve still open
    nextStep();
  } else if (step == 1) {
    if (!flowDetected()) {
      Serial.println("Flow stopped");
      allOutputsOff();                                       // close valve
      return true;
    }
    if (waitDone(FLOW_STOP_TIMEOUT)) raiseError("flow persists after pump OFF");
  }
  return false;
}

// Pump OFF -> wait for no flow -> close valve -> wait -> open next valve -> wait -> pump ON
void changeover(int from, int to, Phase next) {
  if (step <= 1) {
    if (pumpOffThenClose(from)) nextStep();
  } else if (flowDetected()) {
    raiseError("flow while pump OFF");                     // pump is OFF in steps 2-3
  } else if (step == 2 && waitDone(SWITCH_DELAY)) {
    applyOutputs(false, to == 1, to == 2, to == 3);         // open next valve
    nextStep();
  } else if (step == 3 && waitDone(SWITCH_DELAY)) {
    applyOutputs(true, to == 1, to == 2, to == 3);          // pump ON
    enterPhase(next);
  }
}

void runningState() {
  switch (phase) {
    case PREPARE_FLUID_1:
      // Everything is already OFF: open V1 -> wait -> pump ON
      if (step == 0) {
        applyOutputs(false, true, false, false);
        nextStep();
      } else if (flowDetected()) {
        raiseError("flow while pump OFF");
      } else if (waitDone(SWITCH_DELAY)) {
        applyOutputs(true, true, false, false);
        enterPhase(FLUID_1);
      }
      break;

    case FLUID_1:
      fluidPhase(T_FLUID_1, CHANGE_1_TO_2);
      break;

    case CHANGE_1_TO_2:
      changeover(1, 2, FLUID_2);
      break;

    case FLUID_2:
      fluidPhase(T_FLUID_2, CHANGE_2_TO_3);
      break;

    case CHANGE_2_TO_3:
      changeover(2, 3, FLUID_3);
      break;

    case FLUID_3:
      fluidPhase(T_FLUID_3, COMPLETE);
      break;

    case COMPLETE:
      if (pumpOffThenClose(3)) {
        Serial.println("All outputs OFF");
        enterState(IDLE);
      }
      break;
  }
}

void stateMachine() {
  bool start = startPressed();  // read every loop to keep edge detection correct and not get triggerd by a signal thats stuck low for a long time
  updateFlow();

  // Faults latch into ERROR until RESET is pressed
  if (digitalRead(PIN_DIGITALERROR) == LOW && state != ERROR_STATE) {
    Serial.println("ERROR: digital error input active");
    errorFlag = true;
  }
  if (errorFlag && state != ERROR_STATE) {
    allOutputsOff();
    enterState(ERROR_STATE);
    return;
  }

  // STOP has priority while running
  if (digitalRead(PIN_STOP) == LOW && state == RUNNING) {
    Serial.println("STOP received");
    allOutputsOff();
    enterState(IDLE);
    return;
  }

  switch (state) {
    case IDLE:
      // Pump is OFF, so flow means a leak or sensor fault.
      // Grace period after STOP, so the flow can run down first.
      if (flowDetected()) {
        if (waitDone(FLOW_STOP_TIMEOUT)) raiseError("flow detected while idle");
        break;  // no START while there is still flow
      }
      if (start && digitalRead(PIN_STOP) == HIGH) {  // ignore START while STOP is held
        Serial.println("START received");
        enterState(RUNNING);
        enterPhase(PREPARE_FLUID_1);
      }
      break;

    case RUNNING:
      runningState();
      break;

    case ERROR_STATE:
      if (digitalRead(PIN_RESET) == LOW && digitalRead(PIN_DIGITALERROR) == HIGH &&
          !flowDetected()) {
        Serial.println("RESET received");
        errorFlag = false;
        enterState(IDLE);
      }
      break;
  }
}

// ---- Serial commands (Task 1): profile, set, show params, t3 ----

void showParams() {
  const LoadParams& p = loadModel.p;
  Serial.println("PARAMS (Basic model, integers):");
  for (int i = 0; i < 3; i++) Serial.printf("  pump%d.I   = %lu mA\r\n", i + 1, p.pumpI_mA[i]);
  Serial.printf("  valve.I   = %lu mA\r\n", p.valveI_mA);
  Serial.printf("  relay.P   = %lu mW per channel\r\n", p.relayP_mW);
  Serial.printf("  rds       = %lu mOhm\r\n", p.rdsOn_mOhm);
  Serial.printf("  esp.act   = %lu mW\r\n", p.espAct_mW);
  Serial.printf("  esp.stby  = %lu mW\r\n", p.espStby_mW);
  Serial.printf("  eta       = %lu permille\r\n", p.eta5V_pm);
  Serial.printf("  eta.stby  = %lu permille\r\n", p.eta5VStby_pm);
  Serial.printf("  vs        = %lu mV\r\n", p.vs_mV);
  Serial.printf("  profile   = %s\r\n", profileName(loadModel.profile));
}

// T3: instantaneous load power, profile A, default table (model check, independent of live params)
bool runT3() {
  LoadModel ref;  // defaults, profile A
  struct { const char* name; uint8_t mask; uint32_t expect_uW; } cases[] = {
    {"spraying (pump + V1)", OUT_PUMP | OUT_V1, 16800000},
    {"valve only (V1)",      OUT_V1,             4450000},
    {"all off",              0,                   500000},
  };
  bool all = true;
  Serial.println("T3: instantaneous power, profile A, 12.0 V (P_load)");
  for (auto& c : cases) {
    uint32_t got = ref.power(c.mask, true).load_uW;
    bool ok = got == c.expect_uW;
    all &= ok;
    Serial.printf("  %-22s expected %5lu mW  got %5lu.%03lu mW  %s\r\n", c.name,
                  c.expect_uW / 1000, got / 1000, got % 1000, ok ? "PASS" : "FAIL");
  }
  Serial.printf("T3 RESULT: %s\r\n", all ? "PASS" : "FAIL");
  return all;
}

void handleCommand(char* line) {
  char* cmd = strtok(line, " \t");
  if (!cmd) return;
  char* a1 = strtok(nullptr, " \t");
  char* a2 = strtok(nullptr, " \t");
  Serial.printf("> %s%s%s%s%s\r\n", cmd, a1 ? " " : "", a1 ? a1 : "", a2 ? " " : "", a2 ? a2 : "");

  if (!strcmp(cmd, "profile") && a1 && a1[1] == 0 && toupper(a1[0]) >= 'A' && toupper(a1[0]) <= 'D') {
    loadModel.profile = (Profile)(toupper(a1[0]) - 'A');
    Serial.printf("OK profile %s\r\n", profileName(loadModel.profile));
    notifyObservers(true);  // Task 2: integrate with old profile first
  } else if (!strcmp(cmd, "set") && a1 && a2) {
    char* end;
    long v = strtol(a2, &end, 10);
    if (*end == 0 && loadModel.set(a1, v)) {
      Serial.printf("OK %s = %ld\r\n", a1, v);
      notifyObservers(true);  // Task 2: integrate with old value first
    } else {
      Serial.println("ERR set: unknown parameter or bad value (see 'show params')");
    }
  } else if (!strcmp(cmd, "show") && a1 && !strcmp(a1, "params")) {
    showParams();
  } else if (!strcmp(cmd, "t3")) {
    runT3();
  } else {
    Serial.println("ERR commands: profile A|B|C|D, set <param> <value>, show params, t3");
  }
}

// Non-blocking line reader
void pollSerial() {
  static char buf[48];
  static uint8_t len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (len) { buf[len] = 0; handleCommand(buf); len = 0; }
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = c;
    }
  }
}

void setup() {
  for (uint8_t pin : {PIN_PUMP, PIN_V1, PIN_V2, PIN_V3}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
  pinMode(PIN_START, INPUT_PULLUP);
  pinMode(PIN_STOP, INPUT_PULLUP);
  pinMode(PIN_RESET, INPUT_PULLUP);
  pinMode(PIN_DIGITALERROR, INPUT_PULLUP);
  pinMode(PIN_FLOW, INPUT_PULLUP);

  Serial.begin(115200);
  addObserver(printPowerObserver);
  allOutputsOff();
  Serial.println("SYSTEM READY");
  enterState(IDLE);
  runT3();
}

void loop() {
  pollSerial();
  stateMachine();
}
