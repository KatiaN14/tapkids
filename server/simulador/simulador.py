"""
TapKids - Pulsera simulada (paso 3b de la PL2)

Se conecta al broker como la pulsera b01 y publica EXACTAMENTE los mismos
mensajes que el firmware de la ESP32 (event, ctx, status, ack), y obedece las
ordenes (cmd) y la configuracion (config). Sirve para desarrollar y probar
Node-RED, la base de datos y la web sin la placa, y como plan B en la demo.

Node-RED y la web no distinguen este simulador de la pulsera real.
No lo ejecutes a la vez que la placa real: las dos serian "b01".

Ordenes extra solo del simulador (en el topic cmd):
  {"id":"s1","action":"sim_press","taps":2}   -> simula 1, 2 o 3 pulsaciones
  {"id":"s2","action":"sim_light","lux":5}    -> fuerza la luz (p. ej. penumbra)
  {"id":"s3","action":"sim_noise","db":80}    -> fuerza el ruido (p. ej. aula ruidosa)
  {"id":"s4","action":"sim_auto"}             -> vuelve a luz y ruido automaticos
"""

import json
import math
import os
import random
import threading
import time

import paho.mqtt.client as mqtt

# ---------------------------------------------------------------------------
# Configuracion (variables de entorno, ver docker-compose.yml)
# ---------------------------------------------------------------------------
MQTT_HOST = os.getenv("MQTT_HOST", "localhost")
MQTT_PORT = int(os.getenv("MQTT_PORT", "1883"))
MQTT_USER = os.getenv("MQTT_USER", "b01")
MQTT_PASS = os.getenv("MQTT_PASS", "")
AULA_ID = os.getenv("AULA_ID", "aula3B")
BANDA_ID = os.getenv("BANDA_ID", "b01")
EVENT_MIN_S = float(os.getenv("SIM_EVENT_MIN_S", "20"))   # pulsacion aleatoria cada 20-90 s
EVENT_MAX_S = float(os.getenv("SIM_EVENT_MAX_S", "90"))
FW_VERSION = "sim-0.3.0"

BASE = f"tapkids/{AULA_ID}/{BANDA_ID}/"
T_EVENT, T_CTX, T_STATUS, T_ACK = BASE + "event", BASE + "ctx", BASE + "status", BASE + "ack"
T_CONFIG, T_CMD = BASE + "config", BASE + "cmd"

MSG = {1: ("HELP", "Necesito ayuda"), 2: ("LEAVE", "Necesito salir un momento"), 3: ("YES", "Si / estoy bien")}

# Misma configuracion por defecto que el firmware (seccion 3)
cfg = {"lux_on": 10.0, "lux_off": 15.0, "db_on": 70.0, "db_off": 65.0,
       "win_ms": 500, "dwell_s": 5, "ctx_period_s": 30, "buzzer": True}

lock = threading.Lock()
boot_id = int(time.time()) % 100000        # identifica esta "sesion" de la pulsera
seq = 0
start = time.time()

# Estado de los sensores simulados
light, noise = 300.0, 50.0
forced_light, forced_noise = None, None
mode, candidate, candidate_since = "NORMAL", "NORMAL", time.time()
ctx_dirty, ctx_reason = False, ""


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


# ---------------------------------------------------------------------------
# Sensores simulados y decision de modo (misma histeresis que el firmware)
# ---------------------------------------------------------------------------
def simulate_sensors(t):
    """Luz y ruido que cambian solos de forma realista."""
    global light, noise
    # Luz: aula iluminada (~250-400 lux) con una "proyeccion" a oscuras de vez en cuando
    target_light = 320 + 60 * math.sin(t / 300)
    if int(t / 180) % 5 == 4:                 # 1 de cada 5 tramos de 3 min: penumbra
        target_light = 6
    # Ruido: aula tranquila (~45-58 dB) con ratos de jaleo
    target_noise = 52 + 5 * math.sin(t / 40) + random.uniform(-3, 3)
    if int(t / 120) % 4 == 3:                 # 1 de cada 4 tramos de 2 min: ruidosa
        target_noise = 76 + random.uniform(-2, 2)
    if forced_light is not None:
        target_light = forced_light
    if forced_noise is not None:
        target_noise = forced_noise
    # Filtro de media movil exponencial, como el firmware (alfa = 0.2)
    light = 0.2 * target_light + 0.8 * light
    noise = 0.2 * target_noise + 0.8 * noise


def update_mode(now):
    global mode, candidate, candidate_since, ctx_dirty, ctx_reason
    target = mode
    if mode == "PENUMBRA":
        if light > cfg["lux_off"]:
            target = "NORMAL"
    elif light < cfg["lux_on"]:
        target = "PENUMBRA"
    if target != "PENUMBRA":
        if mode == "RUIDOSO":
            if noise < cfg["db_off"]:
                target = "NORMAL"
        elif noise > cfg["db_on"]:
            target = "RUIDOSO"
    if target != mode:
        if target != candidate:
            candidate, candidate_since = target, now
        elif now - candidate_since >= cfg["dwell_s"]:
            mode = candidate
            log(f"[CONTEXTO] Nuevo modo: {mode} (luz {light:.0f} lux, ruido {noise:.0f} dB)")
            ctx_dirty, ctx_reason = True, "mode_change"
    else:
        candidate = mode


# ---------------------------------------------------------------------------
# Mensajes (mismo formato JSON que el firmware, seccion 16)
# ---------------------------------------------------------------------------
def publish(client, topic, data, retain=False, qos=0):
    payload = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
    client.publish(topic, payload, qos=qos, retain=retain)
    log("->", topic, payload)


def publish_event(client, taps):
    global seq
    with lock:
        seq += 1
        code, text = MSG[taps]
        log(f"EVENTO SIMULADO: {text} ({taps} pulsaciones) seq={seq} modo={mode}")
        publish(client, T_EVENT, {
            "id": BANDA_ID, "aula": AULA_ID, "boot": boot_id, "seq": seq,
            "msg": code, "taps": taps, "age_ms": 0,
            "ctx": {"light": round(light), "noise_db": round(noise, 1), "mode": mode},
        }, qos=1)


def publish_ctx(client, reason):
    publish(client, T_CTX, {
        "id": BANDA_ID, "aula": AULA_ID, "boot": boot_id,
        "light": round(light), "light_raw": max(0, min(4095, round(4095 - light * 8))),
        "noise_db": round(noise, 1), "mic_raw": round((noise - 35) / 60 * 4095),
        "mode": mode, "buzzer": cfg["buzzer"],
        "buzzer_active": cfg["buzzer"] and mode != "PENUMBRA",
        "faults": {"light": False, "mic": False}, "reason": reason,
    }, qos=0)


def publish_status(client):
    publish(client, T_STATUS, {
        "id": BANDA_ID, "aula": AULA_ID, "state": "online", "fw": FW_VERSION,
        "boot": boot_id, "ip": "simulador", "rssi": -50,
        "uptime_s": int(time.time() - start), "queue": 0, "bat_v": 3.9,
        "config": cfg,
    }, retain=True, qos=1)


def publish_ack(client, type_, ref, action, ok, detail):
    publish(client, T_ACK, {"id": BANDA_ID, "type": type_, "ref": ref,
                            "action": action, "ok": ok, "detail": detail}, qos=1)


# ---------------------------------------------------------------------------
# Configuracion y ordenes recibidas (misma validacion que el firmware)
# ---------------------------------------------------------------------------
def validate(c):
    if not 0 <= c["lux_on"] <= 1000: return "lux_on fuera de rango (0-1000)"
    if not (c["lux_on"] < c["lux_off"] <= 2000): return "lux_off debe ser mayor que lux_on"
    if not 30 <= c["db_on"] <= 120: return "db_on fuera de rango (30-120)"
    if not (20 <= c["db_off"] < c["db_on"]): return "db_off debe ser menor que db_on"
    if not 200 <= c["win_ms"] <= 2000: return "win_ms fuera de rango (200-2000)"
    if not 0 <= c["dwell_s"] <= 60: return "dwell_s fuera de rango (0-60)"
    if not 5 <= c["ctx_period_s"] <= 600: return "ctx_period_s fuera de rango (5-600)"
    return ""


def apply_config(client, data):
    global cfg, ctx_dirty, ctx_reason
    ref = str(data.get("id", ""))
    new = dict(cfg)
    try:
        for k in ("lux_on", "lux_off", "db_on", "db_off"):
            if k in data: new[k] = float(data[k])
        for k in ("win_ms", "dwell_s", "ctx_period_s"):
            if k in data: new[k] = int(data[k])
        if "buzzer" in data: new["buzzer"] = bool(data["buzzer"])
    except (TypeError, ValueError):
        publish_ack(client, "config", ref, "", False, "Valor no numerico")
        return
    error = validate(new)
    if error:
        log("[CONFIG] Rechazada:", error)
        publish_ack(client, "config", ref, "", False, error)
        return
    cfg = new
    log("[CONFIG] Aplicada:", cfg)
    publish_ack(client, "config", ref, "", True, "Configuracion aplicada")
    publish_status(client)
    ctx_dirty, ctx_reason = True, "config"


def run_command(client, data):
    global forced_light, forced_noise, ctx_dirty, ctx_reason
    ref, action = str(data.get("id", "")), str(data.get("action", ""))
    ok, detail = True, ""
    if action == "attended":
        detail = "LED blanco + vibracion larga"
    elif action == "test_led":
        detail = "LED rojo, verde y azul"
    elif action == "test_buzzer":
        detail = "2 pitidos (prueba manual: suena aunque el buzzer este desactivado)"
    elif action == "test_vibration":
        detail = "3 vibraciones"
    elif action in ("ping", "ctx"):
        ctx_dirty, ctx_reason = True, "request"
        detail = "Contexto enviado"
    elif action == "sim_press" and int(data.get("taps", 1)) in (1, 2, 3):
        taps = int(data.get("taps", 1))
        publish_event(client, taps)
        detail = f"Pulsacion simulada ({taps})"
    elif action == "sim_light":
        forced_light = float(data.get("lux", 5))
        detail = f"Luz forzada a {forced_light:.0f} lux"
    elif action == "sim_noise":
        forced_noise = float(data.get("db", 80))
        detail = f"Ruido forzado a {forced_noise:.0f} dB"
    elif action == "sim_auto":
        forced_light = forced_noise = None
        detail = "Luz y ruido automaticos"
    else:
        ok, detail = False, f"Accion desconocida: {action}"
    log(f"[CMD] {action} -> {detail}")
    publish_ack(client, "cmd", ref, action, ok, detail)


# ---------------------------------------------------------------------------
# Conexion MQTT
# ---------------------------------------------------------------------------
def on_connect(client, userdata, flags, reason_code, properties):
    global ctx_dirty, ctx_reason
    if reason_code.is_failure:
        log(f"[MQTT] Conexion rechazada: {reason_code} (revisa usuario/contrasena de b01)")
        return
    log(f"[MQTT] Conectado a {MQTT_HOST}:{MQTT_PORT} como '{MQTT_USER}'")
    client.subscribe([(T_CONFIG, 1), (T_CMD, 1)])
    publish_status(client)
    ctx_dirty, ctx_reason = True, "connect"


def on_disconnect(client, userdata, flags, reason_code, properties):
    log(f"[MQTT] Desconectado ({reason_code}). Reintentando...")


def on_message(client, userdata, msg):
    text = msg.payload.decode("utf-8", errors="replace")
    log("<-", msg.topic, text)
    try:
        data = json.loads(text)
        if not isinstance(data, dict):
            raise ValueError
    except ValueError:
        kind = "config" if msg.topic == T_CONFIG else "cmd"
        publish_ack(client, kind, "", "", False, "JSON invalido")
        return
    if msg.topic == T_CONFIG:
        apply_config(client, data)
    elif msg.topic == T_CMD:
        run_command(client, data)


def main():
    global ctx_dirty
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                         client_id=f"tapkids-{BANDA_ID}-sim", clean_session=False)
    if MQTT_USER:
        client.username_pw_set(MQTT_USER, MQTT_PASS)
    # Last will: si el simulador se cae, el broker publica "offline" (igual que la placa)
    client.will_set(T_STATUS, json.dumps({"id": BANDA_ID, "aula": AULA_ID, "state": "offline"},
                                       separators=(",", ":")),
                    qos=1, retain=True)
    client.on_connect, client.on_disconnect, client.on_message = on_connect, on_disconnect, on_message
    client.reconnect_delay_set(min_delay=2, max_delay=30)

    log(f"TapKids - pulsera simulada '{BANDA_ID}' -> {MQTT_HOST}:{MQTT_PORT}")
    while True:
        try:
            client.connect(MQTT_HOST, MQTT_PORT, keepalive=30)
            break
        except OSError as e:
            log(f"[MQTT] Broker no disponible ({e}). Reintento en 5 s")
            time.sleep(5)
    client.loop_start()

    last_ctx = last_status = time.time()
    next_event = time.time() + random.uniform(EVENT_MIN_S, EVENT_MAX_S)
    while True:
        now = time.time()
        simulate_sensors(now - start)
        update_mode(now)
        if client.is_connected():
            if ctx_dirty:
                ctx_dirty = False
                last_ctx = now
                publish_ctx(client, ctx_reason)
            elif now - last_ctx >= cfg["ctx_period_s"]:
                last_ctx = now
                publish_ctx(client, "periodic")
            if now - last_status >= 60:
                last_status = now
                publish_status(client)
            if now >= next_event:
                publish_event(client, random.choices([1, 2, 3], weights=[5, 3, 2])[0])
                next_event = now + random.uniform(EVENT_MIN_S, EVENT_MAX_S)
        time.sleep(0.1)                       # muestreo a 10 Hz, como el firmware


if __name__ == "__main__":
    main()
