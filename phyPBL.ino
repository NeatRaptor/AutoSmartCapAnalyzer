// ============================================================================
//  SMART CAPACITOR ANALYZER — Arduino Firmware
//  Macroscopic RC Characterization: 3300 µF / 4700 µF @ 47 kΩ
//
//  Wiring:
//    Pin 8  → 47kΩ charge resistor   → Capacitor (+)
//    Pin 9  → 47kΩ discharge resistor → Capacitor (+)
//    A0     → Capacitor (+)  [voltage sense]
//    GND    → Capacitor (-)
//
//  Protocol (115200 baud):
//    Host sends  : 'S'  to begin a test
//    Arduino sends: "C,<time_ms>,<voltage>"  during charging
//                   "D,<time_ms>,<voltage>"  during discharging
//                   "DONE"                   when finished
//    time_ms is always measured from the START of the charging phase.
//    The dashboard computes the discharge offset from the first D-line timestamp.
//
//  Test duration maths:
//    τ (3300 µF) = 47000 × 0.0033 = 155.1 s  →  5τ = 775.5 s
//    τ (4700 µF) = 47000 × 0.0047 = 220.9 s  →  5τ = 1104.5 s
//    Hard cutoff set to 1150 s to safely cover both capacitors.
// ============================================================================

const int   chargePin         = 8;
const int   dischargePin      = 9;
const int   analogPin         = A0;

// Hard time cutoff for both charge and discharge phases (ms)
const unsigned long TEST_DURATION_MS = 1150000UL;   // 1150 seconds

// Phase 1 safety timeout — prevents infinite loop on residual charge
const unsigned long PREDISCHARGE_TIMEOUT_MS = 30000UL;  // 30 seconds max

// Phase 1 floor threshold — raw ADC value
// raw > 10 ≈ 49 mV. Realistic floor for large electrolytics
// (dielectric absorption keeps them above true 0 V even when "discharged")
const int PREDISCHARGE_THRESHOLD = 10;

// ── Setup ───────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  pinMode(chargePin,    OUTPUT);
  pinMode(dischargePin, OUTPUT);

  // Start fully isolated — no current path to or from capacitor
  digitalWrite(chargePin,    LOW);
  digitalWrite(dischargePin, LOW);
}

// ── Main loop — wait for 'S' command ────────────────────────────────────────
void loop() {
  if (Serial.available() > 0) {
    char cmd = Serial.read();
    if (cmd == 'S') {
      runTest();
    }
  }
}

// ── Full test sequence ───────────────────────────────────────────────────────
void runTest() {

  // ── PHASE 1: Silent Pre-discharge ─────────────────────────────────────────
  //
  // Drain any residual charge through the discharge resistor before measuring.
  // A hard 30-second timeout prevents an infinite loop on partially-charged
  // capacitors. Starting slightly above 0 V (≤49 mV) has negligible impact
  // on τ extraction at the 3.16 V threshold.

  pinMode(chargePin,    INPUT);   // Disconnect charge path (high-Z)
  pinMode(dischargePin, OUTPUT);
  digitalWrite(dischargePin, LOW);

  unsigned long phaseOneStart = millis();

  while (analogRead(analogPin) > PREDISCHARGE_THRESHOLD) {
    if (millis() - phaseOneStart >= PREDISCHARGE_TIMEOUT_MS) {
      // Timed out — residual voltage too stubborn, proceed anyway.
      // Dashboard is unaffected; the first C-sample establishes V(0).
      break;
    }
    delay(50);
  }

  // ── PHASE 2: Charging ──────────────────────────────────────────────────────
  //
  // Drive Pin 8 HIGH through the charge resistor.
  // Stream "C,<elapsed_ms>,<voltage>" once per second.
  // Exit when TEST_DURATION_MS elapses (covers 5τ for both capacitor values).

  pinMode(dischargePin, INPUT);   // Disconnect discharge path (high-Z)
  pinMode(chargePin,    OUTPUT);
  digitalWrite(chargePin, HIGH);

  unsigned long startTime   = millis();   // t = 0 for the entire test
  unsigned long currentTime = 0;

  while (true) {
    currentTime = millis() - startTime;

    int   raw     = analogRead(analogPin);
    float voltage = raw * (5.0 / 1023.0);

    Serial.print("C,");
    Serial.print(currentTime);
    Serial.print(",");
    Serial.println(voltage, 4);   // 4 decimal places (e.g. 3.1606)
    Serial.flush();               // Drain TX buffer before sleeping — prevents
                                  // data loss if browser tab briefly stalls

    if (currentTime >= TEST_DURATION_MS) {
      break;
    }

    delay(1000);   // 1 Hz sampling — appropriate for τ values of 150–220 s
  }

  // ── PHASE 3: Discharging ───────────────────────────────────────────────────
  //
  // Drive Pin 9 LOW through the discharge resistor.
  // Stream "D,<elapsed_ms>,<voltage>" once per second.
  // NOTE: currentTime continues from startTime (not reset to 0).
  //       The dashboard reads the first D-line timestamp and subtracts it
  //       as t0d to obtain discharge-relative time. Do NOT reset startTime here.
  // Exit when TEST_DURATION_MS elapses since discharge began.

  pinMode(chargePin,    INPUT);   // Disconnect charge path (high-Z)
  pinMode(dischargePin, OUTPUT);
  digitalWrite(dischargePin, LOW);

  unsigned long dischargeStart = millis();   // separate reference for discharge timeout

  while (true) {
    currentTime = millis() - startTime;   // ← global elapsed — dashboard needs this

    int   raw     = analogRead(analogPin);
    float voltage = raw * (5.0 / 1023.0);

    Serial.print("D,");
    Serial.print(currentTime);
    Serial.print(",");
    Serial.println(voltage, 4);
    Serial.flush();

    if ((millis() - dischargeStart) >= TEST_DURATION_MS) {
      break;
    }

    delay(1000);
  }

  // ── End of test ────────────────────────────────────────────────────────────
  //
  // Return pins to safe idle state before signalling completion.
  // This ensures the capacitor discharges passively through Pin 9
  // even after DONE is received, so the next test starts cleanly.

  pinMode(chargePin,    INPUT);   // Isolate charge path
  // Leave dischargePin LOW — keep bleeding any remaining charge safely

  Serial.println("DONE");
  Serial.flush();
}
