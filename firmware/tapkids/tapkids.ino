#include <WiFi.h>

// ============================================================================
// 1. DEFINICIÓN DE PINES (Esquema de conexionado PECL1)
// ============================================================================
const int PIN_BUTTON = 27;  // Pulsador táctil (INPUT_PULLUP)
const int PIN_LDR    = 34;  // Sensor de luz LDR (ADC1)
const int PIN_MIC    = 36;  // Pin VP: Potenciómetro en Wokwi (simula MAX4466)

const int PIN_LED_R  = 25;  // LED RGB - Canal Rojo
const int PIN_LED_G  = 26;  // LED RGB - Canal Verde
const int PIN_LED_B  = 33;  // LED RGB - Canal Azul
const int PIN_BUZZER = 13;  // Buzzer piezoeléctrico pasivo
const int PIN_MOTOR  = 18;  // Motor de vibración (LED rojo testigo en Wokwi)

const bool WOKWI_LDR_MODULE = true;

// ============================================================================
// 2. PARÁMETROS DE TIEMPO Y UMBRALES
// ============================================================================
const unsigned long DEBOUNCE_MS      = 15;    // Antirrebote (30 ms en físico)
const unsigned long MIN_PRESS_MS     = 20;    // Duración mínima (50 ms en físico)
const unsigned long MAX_PRESS_MS     = 3000;  // Filtro botón atascado (3 s)
const unsigned long WIN_MS           = 500;   // Ventana entre pulsaciones
const unsigned long DWELL_MS         = 5000;  // Histéresis temporal cambio modo (5 s)
const unsigned long SENSOR_SAMPLE_MS = 100;   // Muestreo sensores cada 100 ms

const float LUX_ON   = 10.0;  // Entrada en PENUMBRA (< 10 lux)
const float LUX_OFF  = 15.0;  // Salida de PENUMBRA (> 15 lux)
const float DB_ON    = 70.0;  // Entrada en RUIDOSO (> 70 dB)
const float DB_OFF   = 65.0;  // Salida de RUIDOSO (< 65 dB)

// ============================================================================
// 3. VARIABLES DE ESTADO
// ============================================================================
enum ContextMode { MODO_NORMAL, MODO_PENUMBRA, MODO_RUIDOSO };
ContextMode currentMode = MODO_NORMAL;
ContextMode candidateMode = MODO_NORMAL;
unsigned long candidateStartMs = 0;

int lastRawButtonState = HIGH;
int stableButtonState  = HIGH;
unsigned long lastDebounceTime = 0;
unsigned long pressStartTime   = 0;
unsigned long lastReleaseTime  = 0;
int tapCount = 0;
bool buttonStuck = false;

float currentLux = 300.0;
float currentDb  = 50.0;
bool isActuating = false;
unsigned long seqCounter = 0;
unsigned long lastSensorSampleMs = 0;
unsigned long lastTelemetryMs = 0;

// ============================================================================
// 4. INICIALIZACIÓN
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_LED_R, OUTPUT);
  pinMode(PIN_LED_G, OUTPUT);
  pinMode(PIN_LED_B, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_MOTOR, OUTPUT);

  setLedColor(false, false, false);
  digitalWrite(PIN_MOTOR, LOW);
  noTone(PIN_BUZZER);

  Serial.println("\n==========================================");
  Serial.println("   TapKids - Simulación Wokwi Iniciada    ");
  Serial.println("==========================================");
  Serial.printf("[DIAGNOSTICO] Estado inicial GPIO27: %s\n",
                digitalRead(PIN_BUTTON) == HIGH ? "HIGH (Correcto)" : "LOW (Revisar cable)");
  Serial.println("Pulsa el boton azul (o la tecla '1') 1, 2 o 3 veces.\n");
}

// ============================================================================
// 5. BUCLE PRINCIPAL
// ============================================================================
void loop() {
  unsigned long now = millis();

  handleButton(now);

  if (now - lastSensorSampleMs >= SENSOR_SAMPLE_MS) {
    lastSensorSampleMs = now;
    updateContext(now);
  }

  if (now - lastTelemetryMs >= 30000) {
    lastTelemetryMs = now;
    Serial.printf("[TELEMETRIA 30s] Luz: %.1f lux | Ruido: %.1f dB | Modo: %s\n",
                  currentLux, currentDb, getModeName(currentMode));
  }
}

// ============================================================================
// 6. LÓGICA DEL PULSADOR
// ============================================================================
void handleButton(unsigned long now) {
  int reading = digitalRead(PIN_BUTTON);

  if (reading != lastRawButtonState) {
    lastDebounceTime = now;
  }

  if ((now - lastDebounceTime) > DEBOUNCE_MS) {
    if (reading != stableButtonState) {
      stableButtonState = reading;

      if (stableButtonState == LOW) {
        pressStartTime = now;
        buttonStuck = false;
      } else {
        unsigned long pressDuration = now - pressStartTime;
        if (!buttonStuck && pressDuration >= MIN_PRESS_MS) {
          if (tapCount < 3) {
            tapCount++;
          }
          lastReleaseTime = now;
          Serial.printf("  -> Pulsacion detectada (%d/3)\n", tapCount);
        }
      }
    }
  }

  if (stableButtonState == LOW && !buttonStuck && (now - pressStartTime) > MAX_PRESS_MS) {
    buttonStuck = true;
    tapCount = 0;
    Serial.println("[AVISO SEGURIDAD] Pulsador atascado (>3s). Pulsacion ignorada.");
  }

  if (tapCount > 0 && stableButtonState == HIGH && (now - lastReleaseTime) >= WIN_MS) {
    int finalTaps = tapCount;
    tapCount = 0;
    processEvent(finalTaps);
  }

  lastRawButtonState = reading;
}

// ============================================================================
// 7. LECTURA DE SENSORES E HISTÉRESIS DE CONTEXTO
// ============================================================================
void updateContext(unsigned long now) {
  int rawLdr = analogRead(PIN_LDR);
  if (WOKWI_LDR_MODULE) {
    currentLux = map(constrain(rawLdr, 32, 4063), 4063, 32, 0, 500);
  } else {
    currentLux = map(rawLdr, 0, 4095, 0, 500);
  }

  if (!isActuating) {
    int rawMic = analogRead(PIN_MIC);
    currentDb = map(rawMic, 0, 4095, 35, 95);
  }

  ContextMode targetMode = currentMode;

  if (currentMode == MODO_PENUMBRA) {
    if (currentLux > LUX_OFF) targetMode = MODO_NORMAL;
  } else {
    if (currentLux < LUX_ON) targetMode = MODO_PENUMBRA;
  }

  if (targetMode != MODO_PENUMBRA) {
    if (currentMode == MODO_RUIDOSO) {
      if (currentDb < DB_OFF) targetMode = MODO_NORMAL;
    } else if (currentDb > DB_ON) {
      targetMode = MODO_RUIDOSO;
    }
  }

  if (targetMode != currentMode) {
    if (targetMode != candidateMode) {
      candidateMode = targetMode;
      candidateStartMs = now;
    } else if ((now - candidateStartMs) >= DWELL_MS) {
      currentMode = candidateMode;
      Serial.printf("\n[CONTEXTO ACTUALIZADO] Nuevo modo: %s (Luz: %.0f lux | Ruido: %.0f dB)\n\n",
                    getModeName(currentMode), currentLux, currentDb);
    }
  } else {
    candidateMode = currentMode;
  }
}

// ============================================================================
// 8. EJECUCIÓN DE ACTUADORES Y TRAMA JSON
// ============================================================================
void processEvent(int taps) {
  seqCounter++;
  const char* msgCode = "";
  const char* msgText = "";
  bool r = false, g = false, b = false;
  int toneFreq = 1000;

  if (taps == 1) {
    msgCode = "HELP";
    msgText = "Necesito ayuda";
    r = true; g = false; b = false;
    toneFreq = 880;
  } else if (taps == 2) {
    msgCode = "LEAVE";
    msgText = "Necesito salir un momento";
    r = false; g = false; b = true;
    toneFreq = 1046;
  } else {
    msgCode = "YES";
    msgText = "Si / estoy bien";
    r = false; g = true; b = false;
    toneFreq = 1318;
  }

  Serial.println("--------------------------------------------------");
  Serial.printf("EVENTO RECONOCIDO: %s (%d pulsaciones)\n", msgText, taps);
  Serial.printf("JSON MQTT -> {\"aula\":\"aula3B\",\"banda\":\"b01\",\"msg\":\"%s\",\"taps\":%d,\"seq\":%lu,\"ctx\":{\"lux\":%.0f,\"noise_db\":%.0f,\"mode\":\"%s\"}}\n",
                msgCode, taps, seqCounter, currentLux, currentDb, getModeName(currentMode));
  Serial.println("--------------------------------------------------");

  isActuating = true;

  for (int i = 0; i < taps; i++) {
    digitalWrite(PIN_MOTOR, HIGH);
    setLedColor(r, g, b);

    if (currentMode != MODO_PENUMBRA) {
      tone(PIN_BUZZER, toneFreq);
    }

    delay(180);

    digitalWrite(PIN_MOTOR, LOW);
    setLedColor(false, false, false);
    noTone(PIN_BUZZER);

    if (i < taps - 1) {
      delay(150);
    }
  }

  isActuating = false;
}

// ============================================================================
// 9. FUNCIONES AUXILIARES
// ============================================================================
void setLedColor(bool r, bool g, bool b) {
  digitalWrite(PIN_LED_R, r ? HIGH : LOW);
  digitalWrite(PIN_LED_G, g ? HIGH : LOW);
  digitalWrite(PIN_LED_B, b ? HIGH : LOW);
}

const char* getModeName(ContextMode m) {
  switch (m) {
    case MODO_PENUMBRA: return "PENUMBRA";
    case MODO_RUIDOSO:  return "RUIDOSO";
    default:            return "NORMAL";
  }
}