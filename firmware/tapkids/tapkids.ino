/*
 * =============================================================================
 *  Librerias necesarias (Arduino IDE > Herramientas > Gestionar librerias):
 *    - "MQTT" de Joel Gaehwiler (arduino-mqtt): permite publicar con QoS 1
 *    - "ArduinoJson" de Benoit Blanchon (version 6 o 7)
 *  Placa: "ESP32 Dev Module" (o "LOLIN D32")
 *
 *  Antes de compilar: copia secrets.example.h como secrets.h y rellenalo.
 * =============================================================================
 */

#include <WiFi.h>
#include <MQTT.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "secrets.h"

// ============================================================================
// 0. MODO DE FUNCIONAMIENTO
// ============================================================================
// 1 = simulador Wokwi (sensor LDR de Wokwi, potenciometro en lugar de microfono)
// 0 = placa real (LDR GL5528 + 10k, microfono MAX4466, medida de bateria)
#define MODO_WOKWI 1

const char* FW_VERSION = "0.3.0";
const char* AULA_ID    = "aula3B";
const char* BANDA_ID   = "b01";

// Compatibilidad ArduinoJson 6 / 7
#if ARDUINOJSON_VERSION_MAJOR >= 7
  #define JSON_DOC(nombre, bytes) JsonDocument nombre
#else
  #define JSON_DOC(nombre, bytes) StaticJsonDocument<bytes> nombre
#endif

// ============================================================================
// 1. DEFINICION DE PINES (Esquema de conexionado PECL1)
// ============================================================================
const int PIN_BUTTON = 27;  // Pulsador tactil (INPUT_PULLUP)
const int PIN_LDR    = 34;  // Sensor de luz LDR (ADC1)
const int PIN_MIC    = 36;  // MAX4466 (en Wokwi: potenciometro)
const int PIN_BAT    = 35;  // LOLIN D32: tension de bateria (divisor interno 1/2)

const int PIN_LED_R  = 25;  // LED RGB - Canal Rojo
const int PIN_LED_G  = 26;  // LED RGB - Canal Verde
const int PIN_LED_B  = 33;  // LED RGB - Canal Azul
const int PIN_BUZZER = 13;  // Buzzer piezoelectrico pasivo
const int PIN_MOTOR  = 18;  // Motor de vibracion via 2N2222 (LED testigo en Wokwi)

// ============================================================================
// 2. PARAMETROS FIJOS DE TIEMPO Y CALIBRACION
// ============================================================================
#if MODO_WOKWI
const unsigned long DEBOUNCE_MS  = 15;    // Antirrebote (simulador)
const unsigned long MIN_PRESS_MS = 20;    // Duracion minima de pulsacion (simulador)
#else
const unsigned long DEBOUNCE_MS  = 30;    // Antirrebote (PL1)
const unsigned long MIN_PRESS_MS = 50;    // Duracion minima de pulsacion (PL1)
#endif
const unsigned long MAX_PRESS_MS     = 3000;   // Filtro de boton atascado (3 s)
const unsigned long SENSOR_SAMPLE_MS = 100;    // Muestreo de sensores: 10 Hz
const unsigned long STATUS_PERIOD_MS = 60000;  // Refresco del estado (bateria, RSSI)
const unsigned long WIFI_RETRY_MS    = 15000;  // Reintento de Wi-Fi
const unsigned long MQTT_RETRY_MIN   = 2000;   // Reintento MQTT: empieza en 2 s...
const unsigned long MQTT_RETRY_MAX   = 30000;  // ...y se duplica hasta 30 s
const unsigned long MIC_MUTE_MS      = 250;    // Pausa del micro tras actuar (evita oir el buzzer)
const float EMA_ALPHA = 0.2;                   // Filtro de media movil exponencial (0..1)
const int   FAULT_SAMPLES = 50;                // 50 muestras = 5 s de lecturas imposibles -> fallo

// Calibracion de sensores reales (valores de partida: AJUSTAR con la placa)
const float LDR_R_FIJA    = 10000.0;  // Resistencia fija del divisor (ohm)
const float LDR_R_10LUX   = 10000.0;  // Resistencia del GL5528 a 10 lux (datasheet: 8-20k)
const float LDR_GAMMA     = 0.7;      // Pendiente del GL5528 (datasheet: 0.5-0.8)
const float MIC_DB_OFFSET = 30.0;     // dB = OFFSET + 20*log10(pico a pico). Calibrar con sonometro

// ============================================================================
// 3. CONFIGURACION MODIFICABLE DESDE LA WEB (topic config) - se guarda en NVS
// ============================================================================
struct Config {
  float    luxOn      = 10.0;  // Entrada en PENUMBRA (< luxOn)
  float    luxOff     = 15.0;  // Salida de PENUMBRA (> luxOff)
  float    dbOn       = 70.0;  // Entrada en RUIDOSO (> dbOn)
  float    dbOff      = 65.0;  // Salida de RUIDOSO (< dbOff)
  uint32_t winMs      = 500;   // Ventana entre pulsaciones (ms)
  uint32_t dwellS     = 5;     // Permanencia minima antes de cambiar de modo (s)
  uint32_t ctxPeriodS = 30;    // Periodo de envio del contexto (s)
  bool     buzzerOn   = true;  // Buzzer activado/desactivado desde la web
};
Config cfg;

// ============================================================================
// 4. VARIABLES DE ESTADO
// ============================================================================
enum ContextMode { MODO_NORMAL, MODO_PENUMBRA, MODO_RUIDOSO };
ContextMode currentMode   = MODO_NORMAL;
ContextMode candidateMode = MODO_NORMAL;
unsigned long candidateStartMs = 0;

// --- Pulsador ---
int lastRawButtonState = HIGH;
int stableButtonState  = HIGH;
unsigned long lastDebounceTime = 0;
unsigned long pressStartTime   = 0;
unsigned long lastReleaseTime  = 0;
int  tapCount    = 0;
bool buttonStuck = false;

// --- Sensores ---
float currentLux = 300.0;
float currentDb  = 50.0;
bool  firstSample = true;
int   lastLdrRaw = 0;
int   lastMicRaw = 0;       // Wokwi: lectura directa; real: pico a pico
int   micMin = 4095, micMax = 0;
unsigned long micMuteUntil = 0;
int   ldrBadCount = 0, micBadCount = 0;
bool  lightFault = false, micFault = false;
bool  isActuating = false;

// --- Eventos y cola sin conexion ---
struct PendingEvent {
  uint32_t      seq;
  uint8_t       taps;
  unsigned long tMs;    // millis() del momento en que se reconocio
  float         lux;
  float         db;
  ContextMode   mode;
};
const int QUEUE_MAX = 5;
PendingEvent eventQueue[QUEUE_MAX];
int qCount = 0;
uint32_t seqCounter = 0;
uint32_t bootId = 0;    // contador de arranques (NVS): seq + boot identifican cada evento

// --- Mensajes recibidos (se procesan en loop, no dentro del callback) ---
struct InMsg { String topic; String payload; };
const int INBOX_MAX = 4;
InMsg inbox[INBOX_MAX];
int inCount = 0;

// --- Comunicaciones ---
WiFiClient  net;
MQTTClient  mqtt(1024);   // buffer de 1 KB para los mensajes
Preferences prefs;
String clientId, tEvent, tCtx, tStatus, tAck, tConfig, tCmd, lwtPayload;
bool wifiWasConnected = false;
bool mqttWasConnected = false;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;
unsigned long mqttRetryMs     = MQTT_RETRY_MIN;
unsigned long lastSensorSampleMs = 0;
unsigned long lastCtxMs       = 0;
unsigned long lastStatusMs    = 0;
unsigned long lastTelemetryMs = 0;
bool   ctxDirty  = false;     // hay que publicar el contexto ya
String ctxReason = "";

// ============================================================================
// 5. PROTOTIPOS
// ============================================================================
void handleButton(unsigned long now);
void processEvent(int taps);
void updateContext(unsigned long now);
void sampleMic();
void resetMicWindow();
float readLux(int raw);
float readBatteryV();
void actuatePattern(int pulses, unsigned long onMs, unsigned long offMs,
                    bool motor, bool r, bool g, bool b, int freq);
void setLedColor(bool r, bool g, bool b);
const char* getModeName(ContextMode m);
const char* msgCodeFor(int taps);
const char* msgTextFor(int taps);
void maintainWifi(unsigned long now);
void maintainMqtt(unsigned long now);
void onMqttMessage(String &topic, String &payload);
void processInbox();
void applyConfig(const String &payload);
void runCommand(const String &payload);
String validateConfig(const Config &c);
void loadConfig();
void saveConfig();
void enqueueEvent(const PendingEvent &e);
void flushQueue();
bool publishEvent(const PendingEvent &e);
void publishCtx(const String &reason);
void publishStatus();
void publishAck(const char* type, const char* ref, const char* action,
                bool ok, const String &detail);
bool publishJson(const String &topic, JsonDocument &doc, bool retained, int qos);

// ============================================================================
// 6. INICIALIZACION
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);

  // --- GPIO ---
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
  Serial.printf("   TapKids %s  (%s)\n", FW_VERSION, MODO_WOKWI ? "modo Wokwi" : "placa real");
  Serial.println("==========================================");

  // --- Configuracion guardada y contador de arranques ---
  loadConfig();
  Serial.printf("[NVS] Arranque n.%lu | luz %.0f/%.0f lux | ruido %.0f/%.0f dB | ventana %lu ms\n",
                (unsigned long)bootId, cfg.luxOn, cfg.luxOff, cfg.dbOn, cfg.dbOff,
                (unsigned long)cfg.winMs);

  // --- Topics MQTT: tapkids/<aula>/<banda>/<tipo> ---
  String base = String("tapkids/") + AULA_ID + "/" + BANDA_ID + "/";
  tEvent  = base + "event";
  tCtx    = base + "ctx";
  tStatus = base + "status";
  tAck    = base + "ack";
  tConfig = base + "config";
  tCmd    = base + "cmd";
  clientId = String("tapkids-") + BANDA_ID;   // fijo -> sesion persistente
  lwtPayload = String("{\"id\":\"") + BANDA_ID + "\",\"aula\":\"" + AULA_ID +
               "\",\"state\":\"offline\"}";

  // --- Wi-Fi ---
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(clientId.c_str());
  Serial.printf("[WIFI] Conectando a %s...\n", WIFI_SSID);
#if MODO_WOKWI
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);   // Wokwi-GUEST usa el canal 6 (conecta mas rapido)
#else
  WiFi.begin(WIFI_SSID, WIFI_PASS);
#endif
  lastWifiAttempt = millis();

  // --- MQTT ---
  mqtt.begin(MQTT_HOST, MQTT_PORT, net);
  mqtt.onMessage(onMqttMessage);
  // Last will: si la pulsera desaparece sin despedirse, el broker publica "offline"
  mqtt.setWill(tStatus.c_str(), lwtPayload.c_str(), true, 1);
  // keep-alive 30 s, sesion persistente (cleanSession=false), timeout 2 s
  mqtt.setOptions(30, false, 2000);

  Serial.printf("[DIAGNOSTICO] GPIO27: %s\n",
                digitalRead(PIN_BUTTON) == HIGH ? "HIGH (Correcto)" : "LOW (Revisar cable)");
  Serial.println("Pulsa el boton 1, 2 o 3 veces.\n");
}

// ============================================================================
// 7. BUCLE PRINCIPAL (no bloqueante: la pulsera funciona aunque no haya red)
// ============================================================================
void loop() {
  unsigned long now = millis();

  // 1) Percepcion y logica local (siempre, con o sin red)
  handleButton(now);
#if !MODO_WOKWI
  sampleMic();
#endif
  if (now - lastSensorSampleMs >= SENSOR_SAMPLE_MS) {
    lastSensorSampleMs = now;
    updateContext(now);
  }

  // 2) Comunicaciones
  now = millis();
  maintainWifi(now);
  maintainMqtt(now);

  if (mqtt.connected()) {
    processInbox();     // ordenes y configuracion recibidas
    flushQueue();       // eventos pendientes
    now = millis();
    if (ctxDirty) {
      ctxDirty = false;
      lastCtxMs = now;
      publishCtx(ctxReason);
    } else if (now - lastCtxMs >= cfg.ctxPeriodS * 1000UL) {
      lastCtxMs = now;
      publishCtx("periodic");
    }
    if (now - lastStatusMs >= STATUS_PERIOD_MS) {
      lastStatusMs = now;
      publishStatus();
    }
  }

  // 3) Telemetria por el puerto serie (depuracion)
  if (now - lastTelemetryMs >= 30000) {
    lastTelemetryMs = now;
    Serial.printf("[TELEMETRIA 30s] Luz: %.1f lux | Ruido: %.1f dB | Modo: %s | Wi-Fi: %s | MQTT: %s | Cola: %d\n",
                  currentLux, currentDb, getModeName(currentMode),
                  WiFi.status() == WL_CONNECTED ? "si" : "no",
                  mqtt.connected() ? "si" : "no", qCount);
  }
}

// ============================================================================
// 8. LOGICA DEL PULSADOR (maquina de estados de la PL1)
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

  if (tapCount > 0 && stableButtonState == HIGH && (now - lastReleaseTime) >= cfg.winMs) {
    int finalTaps = tapCount;
    tapCount = 0;
    processEvent(finalTaps);
  }

  lastRawButtonState = reading;
}

// ============================================================================
// 9. EVENTO RECONOCIDO: primero actua en local, despues lo envia
// ============================================================================
void processEvent(int taps) {
  unsigned long tEventMs = millis();
  seqCounter++;

  bool r = false, g = false, b = false;
  int toneFreq = 1000;
  if (taps == 1)      { r = true; toneFreq = 880;  }   // HELP  -> rojo
  else if (taps == 2) { b = true; toneFreq = 1046; }   // LEAVE -> azul
  else                { g = true; toneFreq = 1318; }   // YES   -> verde

  Serial.println("--------------------------------------------------");
  Serial.printf("EVENTO RECONOCIDO: %s (%d pulsaciones) seq=%lu modo=%s\n",
                msgTextFor(taps), taps, (unsigned long)seqCounter, getModeName(currentMode));

  // 1) Respuesta local inmediata (RNF1: < 500 ms). Funciona aunque no haya red.
  //    En PENUMBRA, o si la web ha desactivado el buzzer, no suena.
  bool sonar = (currentMode != MODO_PENUMBRA) && cfg.buzzerOn;
  actuatePattern(taps, 180, 150, true, r, g, b, sonar ? toneFreq : 0);

  // 2) Se guarda en la cola y se envia en cuanto haya conexion
  PendingEvent e;
  e.seq  = seqCounter;
  e.taps = (uint8_t)taps;
  e.tMs  = tEventMs;
  e.lux  = currentLux;
  e.db   = currentDb;
  e.mode = currentMode;
  enqueueEvent(e);
  flushQueue();
  Serial.println("--------------------------------------------------");
}

// ============================================================================
// 10. SENSORES E HISTERESIS DE CONTEXTO
// ============================================================================
// Muestreo continuo del microfono real: guarda el minimo y el maximo de la onda.
void sampleMic() {
  if (isActuating || millis() < micMuteUntil) return;
  int v = analogRead(PIN_MIC);
  if (v < micMin) micMin = v;
  if (v > micMax) micMax = v;
}

void resetMicWindow() {
  micMin = 4095;
  micMax = 0;
}

// Convierte la lectura del ADC del LDR en lux aproximados
float readLux(int raw) {
#if MODO_WOKWI
  // Modulo LDR de Wokwi: a mas luz, menor lectura
  return map(constrain(raw, 32, 4063), 4063, 32, 0, 500);
#else
  // Divisor 3V3 -> LDR -> GPIO34 -> 10k -> GND: a mas luz, mayor lectura
  if (raw < 1) raw = 1;
  if (raw > 4094) raw = 4094;
  float rLdr = LDR_R_FIJA * (4095.0f / raw - 1.0f);           // resistencia del LDR (ohm)
  return 10.0f * powf(LDR_R_10LUX / rLdr, 1.0f / LDR_GAMMA);  // curva del GL5528
#endif
}

float readBatteryV() {
  // LOLIN D32: divisor 100k/100k -> la bateria se lee a la mitad
  return analogReadMilliVolts(PIN_BAT) * 2.0f / 1000.0f;
}

void updateContext(unsigned long now) {
  // --- Luz ---
  int rawLdr = analogRead(PIN_LDR);
  lastLdrRaw = rawLdr;
  float lux = readLux(rawLdr);
#if !MODO_WOKWI
  // Lectura pegada a los extremos durante 5 s -> LDR desconectado o en corto
  ldrBadCount = (rawLdr <= 2 || rawLdr >= 4093) ? ldrBadCount + 1 : 0;
  lightFault = ldrBadCount >= FAULT_SAMPLES;
#endif

  // --- Ruido (no se mide mientras actuan buzzer/motor ni justo despues) ---
  bool micValid = false;
  float db = currentDb;
  if (!isActuating && now >= micMuteUntil) {
#if MODO_WOKWI
    int rawMic = analogRead(PIN_MIC);
    lastMicRaw = rawMic;
    db = map(rawMic, 0, 4095, 35, 95);
    micValid = true;
#else
    if (micMax >= micMin) {                 // hay muestras en esta ventana de 100 ms
      int p2p = micMax - micMin;            // amplitud pico a pico de la onda
      lastMicRaw = p2p;
      db = MIC_DB_OFFSET + 20.0f * log10f((float)max(p2p, 1));
      micBadCount = (p2p <= 1) ? micBadCount + 1 : 0;   // onda plana -> micro desconectado
      micFault = micBadCount >= FAULT_SAMPLES * 2;
      micValid = true;
    }
#endif
  }
#if !MODO_WOKWI
  resetMicWindow();
#endif

  // --- Filtrado (media movil exponencial): suaviza picos sueltos ---
  if (firstSample) {
    currentLux = lux;
    if (micValid) currentDb = db;
    firstSample = false;
  } else {
    currentLux = EMA_ALPHA * lux + (1 - EMA_ALPHA) * currentLux;
    if (micValid) currentDb = EMA_ALPHA * db + (1 - EMA_ALPHA) * currentDb;
  }

  // --- Decision de modo con histeresis (PENUMBRA tiene prioridad) ---
  // Si un sensor falla se ignora (modo NORMAL por defecto, PL1)
  float luxForMode = lightFault ? 100000.0f : currentLux;
  float dbForMode  = micFault   ? 0.0f      : currentDb;

  ContextMode targetMode = currentMode;
  if (currentMode == MODO_PENUMBRA) {
    if (luxForMode > cfg.luxOff) targetMode = MODO_NORMAL;
  } else {
    if (luxForMode < cfg.luxOn) targetMode = MODO_PENUMBRA;
  }
  if (targetMode != MODO_PENUMBRA) {
    if (currentMode == MODO_RUIDOSO) {
      if (dbForMode < cfg.dbOff) targetMode = MODO_NORMAL;
    } else if (dbForMode > cfg.dbOn) {
      targetMode = MODO_RUIDOSO;
    }
  }

  // --- Ventana temporal: el nuevo modo debe mantenerse dwellS segundos (RF11) ---
  if (targetMode != currentMode) {
    if (targetMode != candidateMode) {
      candidateMode = targetMode;
      candidateStartMs = now;
    } else if ((now - candidateStartMs) >= cfg.dwellS * 1000UL) {
      currentMode = candidateMode;
      Serial.printf("\n[CONTEXTO ACTUALIZADO] Nuevo modo: %s (Luz: %.0f lux | Ruido: %.0f dB)\n\n",
                    getModeName(currentMode), currentLux, currentDb);
      ctxDirty = true;
      ctxReason = "mode_change";
    }
  } else {
    candidateMode = currentMode;
  }
}

// ============================================================================
// 11. ACTUADORES
// ============================================================================
// Repite "pulses" veces: enciende (motor/LED/buzzer) onMs y apaga offMs.
// freq = 0 -> sin sonido.
void actuatePattern(int pulses, unsigned long onMs, unsigned long offMs,
                    bool motor, bool r, bool g, bool b, int freq) {
  isActuating = true;
  for (int i = 0; i < pulses; i++) {
    if (motor) digitalWrite(PIN_MOTOR, HIGH);
    setLedColor(r, g, b);
    if (freq > 0) tone(PIN_BUZZER, freq);

    delay(onMs);

    digitalWrite(PIN_MOTOR, LOW);
    setLedColor(false, false, false);
    noTone(PIN_BUZZER);

    if (i < pulses - 1) delay(offMs);
  }
  isActuating = false;
  micMuteUntil = millis() + MIC_MUTE_MS;
  resetMicWindow();
}

void setLedColor(bool r, bool g, bool b) {
  digitalWrite(PIN_LED_R, r ? HIGH : LOW);
  digitalWrite(PIN_LED_G, g ? HIGH : LOW);
  digitalWrite(PIN_LED_B, b ? HIGH : LOW);
}

// ============================================================================
// 12. CONEXIONES (Wi-Fi y MQTT) - reconexion sin bloquear la pulsera
// ============================================================================
void maintainWifi(unsigned long now) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      Serial.printf("[WIFI] Conectado. IP: %s  RSSI: %d dBm\n",
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
    return;
  }
  if (wifiWasConnected) {
    wifiWasConnected = false;
    lastWifiAttempt = now;
    Serial.println("[WIFI] Conexion perdida. La pulsera sigue funcionando en local.");
  }
  if (now - lastWifiAttempt >= WIFI_RETRY_MS) {
    lastWifiAttempt = now;
    Serial.printf("[WIFI] Reintentando conexion a %s...\n", WIFI_SSID);
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

void maintainMqtt(unsigned long now) {
  if (WiFi.status() != WL_CONNECTED) {
    mqttWasConnected = false;
    return;
  }
  if (mqtt.connected()) {
    mqtt.loop();            // atiende al broker: recibe mensajes y mantiene viva la conexion
    return;
  }
  if (mqttWasConnected) {
    mqttWasConnected = false;
    Serial.printf("[MQTT] Conexion perdida (error %d). Los eventos se guardan en cola.\n",
                  (int)mqtt.lastError());
  }
  if (lastMqttAttempt != 0 && now - lastMqttAttempt < mqttRetryMs) return;
  lastMqttAttempt = now;

  Serial.printf("[MQTT] Conectando a %s:%d como '%s'...\n", MQTT_HOST, MQTT_PORT, MQTT_USER);
  bool ok;
  if (strlen(MQTT_USER) > 0) ok = mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS);
  else                       ok = mqtt.connect(clientId.c_str());

  if (!ok) {
    // returnCode 4/5 = usuario/contrasena incorrectos o no autorizado
    Serial.printf("[MQTT] Fallo (error %d, codigo %d). Reintento en %lu s\n",
                  (int)mqtt.lastError(), (int)mqtt.returnCode(), mqttRetryMs / 1000);
    mqttRetryMs = min(mqttRetryMs * 2, MQTT_RETRY_MAX);   // espera cada vez mas
    return;
  }

  mqttWasConnected = true;
  mqttRetryMs = MQTT_RETRY_MIN;
  Serial.println("[MQTT] Conectado al broker");
  mqtt.subscribe(tConfig.c_str(), 1);
  mqtt.subscribe(tCmd.c_str(), 1);
  publishStatus();
  lastStatusMs = millis();
  ctxDirty = true;
  ctxReason = "connect";
}

// Callback de la libreria: solo guarda el mensaje (no se debe publicar desde aqui)
void onMqttMessage(String &topic, String &payload) {
  if (inCount < INBOX_MAX) {
    inbox[inCount].topic   = topic;
    inbox[inCount].payload = payload;
    inCount++;
  } else {
    Serial.println("[MQTT] Bandeja de entrada llena: mensaje descartado");
  }
}

void processInbox() {
  while (inCount > 0) {
    String topic   = inbox[0].topic;
    String payload = inbox[0].payload;
    for (int i = 1; i < inCount; i++) inbox[i - 1] = inbox[i];
    inCount--;

    Serial.printf("[MQTT] Recibido %s -> %s\n", topic.c_str(), payload.c_str());
    if (topic == tConfig)   applyConfig(payload);
    else if (topic == tCmd) runCommand(payload);
  }
}

// ============================================================================
// 13. ORDENES Y CONFIGURACION RECIBIDAS DESDE LA WEB
// ============================================================================
// Ejemplo: {"id":"c1","lux_on":8,"lux_off":12,"buzzer":false}
// Solo se cambian los campos presentes. Si algo no es valido, no se aplica nada.
void applyConfig(const String &payload) {
  JSON_DOC(doc, 512);
  DeserializationError err = deserializeJson(doc, payload);
  if (err) {
    publishAck("config", "", "", false, String("JSON invalido: ") + err.c_str());
    return;
  }
  const char* ref = doc["id"] | "";

  Config n = cfg;   // copia: se valida antes de aplicar (evita estados incorrectos)
  if (!doc["lux_on"].isNull())       n.luxOn      = doc["lux_on"].as<float>();
  if (!doc["lux_off"].isNull())      n.luxOff     = doc["lux_off"].as<float>();
  if (!doc["db_on"].isNull())        n.dbOn       = doc["db_on"].as<float>();
  if (!doc["db_off"].isNull())       n.dbOff      = doc["db_off"].as<float>();
  if (!doc["win_ms"].isNull())       n.winMs      = doc["win_ms"].as<long>();
  if (!doc["dwell_s"].isNull())      n.dwellS     = doc["dwell_s"].as<long>();
  if (!doc["ctx_period_s"].isNull()) n.ctxPeriodS = doc["ctx_period_s"].as<long>();
  if (!doc["buzzer"].isNull())       n.buzzerOn   = doc["buzzer"].as<bool>();

  String error = validateConfig(n);
  if (error.length() > 0) {
    Serial.printf("[CONFIG] Rechazada: %s\n", error.c_str());
    publishAck("config", ref, "", false, error);
    return;
  }

  cfg = n;
  saveConfig();
  Serial.println("[CONFIG] Aplicada y guardada en NVS");
  publishAck("config", ref, "", true, "Configuracion aplicada");
  publishStatus();          // el status (retained) lleva la configuracion vigente
  ctxDirty = true;
  ctxReason = "config";
}

String validateConfig(const Config &c) {
  if (c.luxOn < 0 || c.luxOn > 1000)            return "lux_on fuera de rango (0-1000)";
  if (c.luxOff <= c.luxOn || c.luxOff > 2000)   return "lux_off debe ser mayor que lux_on";
  if (c.dbOn < 30 || c.dbOn > 120)              return "db_on fuera de rango (30-120)";
  if (c.dbOff >= c.dbOn || c.dbOff < 20)        return "db_off debe ser menor que db_on";
  if (c.winMs < 200 || c.winMs > 2000)          return "win_ms fuera de rango (200-2000)";
  if (c.dwellS > 60)                            return "dwell_s fuera de rango (0-60)";
  if (c.ctxPeriodS < 5 || c.ctxPeriodS > 600)   return "ctx_period_s fuera de rango (5-600)";
  return "";
}

// Ejemplo: {"id":"k7","action":"attended"}
void runCommand(const String &payload) {
  JSON_DOC(doc, 256);
  if (deserializeJson(doc, payload)) {
    publishAck("cmd", "", "", false, "JSON invalido");
    return;
  }
  const char* ref    = doc["id"] | "";
  const char* action = doc["action"] | "";
  String a = action;
  bool ok = true;
  String detail;

  if (a == "attended") {
    // El profesor ha visto el mensaje: LED blanco + una vibracion larga al alumno
    actuatePattern(1, 600, 0, true, true, true, true, 0);
    detail = "LED blanco + vibracion larga";
  } else if (a == "test_led") {
    actuatePattern(1, 300, 0, false, true, false, false, 0);
    actuatePattern(1, 300, 0, false, false, true, false, 0);
    actuatePattern(1, 300, 0, false, false, false, true, 0);
    detail = "LED rojo, verde y azul";
  } else if (a == "test_buzzer") {
    actuatePattern(2, 200, 150, false, false, false, false, 1000);
    detail = "2 pitidos (prueba manual: suena aunque el buzzer este desactivado)";
  } else if (a == "test_vibration") {
    actuatePattern(3, 300, 200, true, false, false, false, 0);
    detail = "3 vibraciones";
  } else if (a == "ping" || a == "ctx") {
    ctxDirty = true;
    ctxReason = "request";
    detail = "Contexto enviado";
  } else {
    ok = false;
    detail = String("Accion desconocida: ") + a;
  }

  Serial.printf("[CMD] %s -> %s\n", a.c_str(), detail.c_str());
  publishAck("cmd", ref, action, ok, detail);
}

// ============================================================================
// 14. MEMORIA NO VOLATIL (NVS): sobrevive a reinicios y falta de bateria
// ============================================================================
void loadConfig() {
  prefs.begin("tapkids", false);
  bootId = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", bootId);
  cfg.luxOn      = prefs.getFloat("luxOn",  cfg.luxOn);
  cfg.luxOff     = prefs.getFloat("luxOff", cfg.luxOff);
  cfg.dbOn       = prefs.getFloat("dbOn",   cfg.dbOn);
  cfg.dbOff      = prefs.getFloat("dbOff",  cfg.dbOff);
  cfg.winMs      = prefs.getUInt("winMs",   cfg.winMs);
  cfg.dwellS     = prefs.getUInt("dwellS",  cfg.dwellS);
  cfg.ctxPeriodS = prefs.getUInt("ctxS",    cfg.ctxPeriodS);
  cfg.buzzerOn   = prefs.getBool("buzzer",  cfg.buzzerOn);
}

void saveConfig() {
  prefs.putFloat("luxOn",  cfg.luxOn);
  prefs.putFloat("luxOff", cfg.luxOff);
  prefs.putFloat("dbOn",   cfg.dbOn);
  prefs.putFloat("dbOff",  cfg.dbOff);
  prefs.putUInt("winMs",   cfg.winMs);
  prefs.putUInt("dwellS",  cfg.dwellS);
  prefs.putUInt("ctxS",    cfg.ctxPeriodS);
  prefs.putBool("buzzer",  cfg.buzzerOn);
}

// ============================================================================
// 15. COLA DE EVENTOS SIN CONEXION (hasta 5, PL1)
// ============================================================================
void enqueueEvent(const PendingEvent &e) {
  if (qCount == QUEUE_MAX) {
    Serial.printf("[COLA] Llena: se descarta el evento mas antiguo (seq=%lu)\n",
                  (unsigned long)eventQueue[0].seq);
    for (int i = 1; i < QUEUE_MAX; i++) eventQueue[i - 1] = eventQueue[i];
    qCount--;
  }
  eventQueue[qCount++] = e;
  if (!mqtt.connected()) {
    Serial.printf("[COLA] Sin conexion: evento guardado (%d/%d)\n", qCount, QUEUE_MAX);
  }
}

void flushQueue() {
  while (qCount > 0 && mqtt.connected()) {
    if (!publishEvent(eventQueue[0])) break;     // si falla, se reintenta mas tarde
    for (int i = 1; i < qCount; i++) eventQueue[i - 1] = eventQueue[i];
    qCount--;
  }
}

// ============================================================================
// 16. MENSAJES MQTT (JSON)
// ============================================================================
// event (QoS 1): perder una peticion de ayuda no es aceptable
bool publishEvent(const PendingEvent &e) {
  JSON_DOC(doc, 384);
  doc["id"]     = BANDA_ID;
  doc["aula"]   = AULA_ID;
  doc["boot"]   = bootId;
  doc["seq"]    = e.seq;
  doc["msg"]    = msgCodeFor(e.taps);
  doc["taps"]   = (int)e.taps;
  doc["age_ms"] = (uint32_t)(millis() - e.tMs);   // > 0 si estuvo en la cola
  doc["ctx"]["light"]    = (int)roundf(e.lux);
  doc["ctx"]["noise_db"] = roundf(e.db * 10) / 10.0f;
  doc["ctx"]["mode"]     = getModeName(e.mode);
  return publishJson(tEvent, doc, false, 1);
}

// ctx (QoS 0): se publica periodicamente; perder una muestra no importa
void publishCtx(const String &reason) {
  JSON_DOC(doc, 384);
  doc["id"]        = BANDA_ID;
  doc["aula"]      = AULA_ID;
  doc["boot"]      = bootId;
  doc["light"]     = (int)roundf(currentLux);
  doc["light_raw"] = lastLdrRaw;
  doc["noise_db"]  = roundf(currentDb * 10) / 10.0f;
  doc["mic_raw"]   = lastMicRaw;
  doc["mode"]      = getModeName(currentMode);
  doc["buzzer"]    = cfg.buzzerOn;                                     // activado desde la web
  doc["buzzer_active"] = cfg.buzzerOn && currentMode != MODO_PENUMBRA; // sonaria ahora mismo
  doc["faults"]["light"] = lightFault;
  doc["faults"]["mic"]   = micFault;
  doc["reason"]    = reason;
  publishJson(tCtx, doc, false, 0);
}

// status (retained, QoS 1): ultimo estado conocido + configuracion vigente
void publishStatus() {
  JSON_DOC(doc, 512);
  doc["id"]       = BANDA_ID;
  doc["aula"]     = AULA_ID;
  doc["state"]    = "online";
  doc["fw"]       = FW_VERSION;
  doc["boot"]     = bootId;
  doc["ip"]       = WiFi.localIP().toString();
  doc["rssi"]     = WiFi.RSSI();
  doc["uptime_s"] = (uint32_t)(millis() / 1000);
  doc["queue"]    = qCount;
#if !MODO_WOKWI
  doc["bat_v"]    = roundf(readBatteryV() * 100) / 100.0f;
#endif
  doc["config"]["lux_on"]       = cfg.luxOn;
  doc["config"]["lux_off"]      = cfg.luxOff;
  doc["config"]["db_on"]        = cfg.dbOn;
  doc["config"]["db_off"]       = cfg.dbOff;
  doc["config"]["win_ms"]       = cfg.winMs;
  doc["config"]["dwell_s"]      = cfg.dwellS;
  doc["config"]["ctx_period_s"] = cfg.ctxPeriodS;
  doc["config"]["buzzer"]       = cfg.buzzerOn;
  publishJson(tStatus, doc, true, 1);
}

// ack (QoS 1): confirma a la web que una orden o configuracion se ha aplicado
void publishAck(const char* type, const char* ref, const char* action,
                bool ok, const String &detail) {
  JSON_DOC(doc, 384);
  doc["id"]     = BANDA_ID;
  doc["type"]   = type;
  doc["ref"]    = ref;
  doc["action"] = action;
  doc["ok"]     = ok;
  doc["detail"] = detail;
  publishJson(tAck, doc, false, 1);
}

bool publishJson(const String &topic, JsonDocument &doc, bool retained, int qos) {
  char buf[600];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  if (n == 0 || n >= sizeof(buf) - 1) {
    Serial.println("[MQTT] Mensaje demasiado grande, no se envia");
    return false;
  }
  if (!mqtt.connected()) return false;
  bool ok = mqtt.publish(topic.c_str(), buf, retained, qos);
  Serial.printf("[MQTT] %s %s %s\n", ok ? "->" : "ERROR al publicar en", topic.c_str(), buf);
  return ok;
}

// ============================================================================
// 17. FUNCIONES AUXILIARES
// ============================================================================
const char* getModeName(ContextMode m) {
  switch (m) {
    case MODO_PENUMBRA: return "PENUMBRA";
    case MODO_RUIDOSO:  return "RUIDOSO";
    default:            return "NORMAL";
  }
}

const char* msgCodeFor(int taps) {
  if (taps == 1) return "HELP";
  if (taps == 2) return "LEAVE";
  return "YES";
}

const char* msgTextFor(int taps) {
  if (taps == 1) return "Necesito ayuda";
  if (taps == 2) return "Necesito salir un momento";
  return "Si / estoy bien";
}
