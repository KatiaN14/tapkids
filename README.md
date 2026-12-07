# TapKids — PL2 Computación Ubicua

Pulsera de comunicación asistiva para alumnos con dificultades de comunicación verbal.
El alumno pulsa un botón 1, 2 o 3 veces y el profesor recibe el mensaje en una web:

| Pulsaciones | Mensaje |
|---|---|
| 1 | Necesito ayuda (`HELP`) |
| 2 | Necesito salir un momento (`LEAVE`) |
| 3 | Sí / estoy bien (`YES`) |

La pulsera mide además la luz y el ruido del aula y adapta su respuesta (modos NORMAL, PENUMBRA y RUIDOSO).

Equipo: Roberto García Chazarra · Ekaterina Nováková · Hugo Sachin Rubio Meco · Miguel Vega Gil

---

## Arquitectura

```
ESP32 (pulsera) ──MQTT──► Mosquitto ──► Node-RED ──► MongoDB
       ▲                                  │  ▲
       └────── config / cmd (MQTT) ◄──────┘  └── REST + WebSocket ◄── Web (navegador)
```

Todos los servidores (Mosquitto, Node-RED y MongoDB) corren en **contenedores Docker** con almacenamiento persistente.

| Pieza | Estado |
|---|---|
| Broker MQTT (Mosquitto) | ✅ Funcionando |
| Firmware ESP32 con Wi-Fi + MQTT | ⏳ En desarrollo (de momento solo lógica local, del simulador Wokwi) |
| Node-RED + MongoDB | ⏳ Pendiente |
| Web (`index.html` + `monitor.html`) | ⏳ Pendiente |

## Estructura del repositorio

```
tapkids/
├─ firmware/tapkids/      Código de la ESP32 (Arduino IDE)
│   ├─ tapkids.ino
│   └─ secrets.h          Wi-Fi y contraseñas de la placa (NO se sube a GitHub)
├─ server/                Servidores en Docker
│   ├─ docker-compose.yml Qué contenedores se arrancan y cómo
│   ├─ mosquitto/config/  Configuración del broker
│   │   ├─ mosquitto.conf Comportamiento del broker
│   │   ├─ acl            Qué puede leer/escribir cada usuario
│   │   └─ passwd         Usuarios y contraseñas (NO se sube: cada uno genera el suyo)
│   └─ nodered/           Flujos de Node-RED (pendiente)
├─ web/                   Aplicación web
│   ├─ index.html         Vista del profesor: mensajes recibidos
│   ├─ monitor.html       Vista técnica: sensores, gráficas y control
│   ├─ css/  y  js/
└─ docs/                  Memoria, fotos y enlace al simulador Wokwi
```

---

## Puesta en marcha (primera vez, paso a paso)

### 1. Instalar Docker Desktop (solo una vez por ordenador)

1. Abre **PowerShell como administrador** (tecla Windows → escribe `powershell` → clic derecho → *Ejecutar como administrador*) y ejecuta:
   ```powershell
   wsl --install
   ```
2. **Reinicia el ordenador** (obligatorio).
3. Descarga e instala **Docker Desktop** desde https://www.docker.com/products/docker-desktop/ (si te deja elegir, marca *All-users installation*).
4. Ábrelo, pulsa **Accept** en los términos y sáltate el inicio de sesión (*Skip*).
5. Espera a que abajo a la izquierda ponga **Engine running** y comprueba en una PowerShell normal:
   ```powershell
   docker run hello-world
   ```
   Debe aparecer **"Hello from Docker!"**.

### 2. Descargar el proyecto

- Si ya lo tienes clonado: en GitHub Desktop → **Fetch origin** → **Pull origin**.
- Si no: GitHub Desktop → *File* → *Clone repository* → `KatiaN14/tapkids`.

### 3. Crear los usuarios del broker (solo una vez)

El archivo `server/mosquitto/config/passwd` **no está en GitHub** porque contiene contraseñas.
Cada uno lo genera en su ordenador. **Usad todos las mismas contraseñas** (pasadlas por el grupo, nunca por GitHub): la placa lleva grabada la de `b01` y tiene que coincidir con la del broker al que se conecte.

Con Docker Desktop abierto, en una PowerShell normal (cambia la ruta por la tuya y `CLAVE_...` por las contraseñas acordadas, sin espacios ni tildes):

```powershell
cd "C:\RUTA\A\TU\REPO\tapkids\server"
docker compose run --rm mosquitto mosquitto_passwd -c -b /mosquitto/config/passwd b01 CLAVE_PULSERA
docker compose run --rm mosquitto mosquitto_passwd -b /mosquitto/config/passwd nodered CLAVE_NODERED
```

Debe responder `Adding password for user b01` y `Adding password for user nodered`.
(La primera vez tarda un poco porque descarga la imagen de Mosquitto. Un aviso sobre *permissions* es normal.)

> ⚠️ El `-c` del primer comando **crea el archivo desde cero** (borra los usuarios que hubiera). Úsalo solo la primera vez.

### 4. Arrancar los servidores

Desde la carpeta `server`:

```powershell
docker compose up -d
docker compose ps
```

En la columna **STATUS** debe poner **`Up ...`**. Espera 10 segundos y repite `docker compose ps`: si cambia a `Restarting`, mira la sección *Problemas frecuentes*.

### 5. Comprobar que el broker funciona (MQTT Explorer)

1. Instala **MQTT Explorer** desde https://mqtt-explorer.com/ (fila *Windows* → *installer*).
2. Crea una conexión nueva (**+**):
   - Host: `localhost` · Port: `1883` · Protocol: `mqtt://`
   - Username: `nodered` · Password: la acordada
3. **CONNECT**.
4. En **Publish** (abajo a la derecha): topic `tapkids/aula3B/b01/event`, marca **json**, escribe `{"msg":"HELP","taps":1,"seq":1}` y pulsa **PUBLISH**.
5. A la izquierda debe aparecer `tapkids → aula3B → b01 → event` con el mensaje. ✅

---

## Uso diario

Con **Docker Desktop abierto**, los contenedores arrancan solos (salvo que los hayas parado con `down`).

Desde la carpeta `server`:

| Quiero… | Comando |
|---|---|
| Arrancar los servidores | `docker compose up -d` |
| Ver si están funcionando | `docker compose ps` |
| Ver los últimos mensajes del broker | `docker compose logs --tail 20 mosquitto` |
| Ver los mensajes en directo (Ctrl+C para salir) | `docker compose logs -f mosquitto` |
| Reiniciar el broker (tras cambiar `passwd`, `acl` o `mosquitto.conf`) | `docker compose restart mosquitto` |
| Parar y borrar los contenedores (**los datos no se pierden**) | `docker compose down` |

---

## Pulsera simulada (para trabajar sin la placa)

`server/simulador/simulador.py` se conecta al broker como la pulsera `b01` y manda **los mismos mensajes que la ESP32** (`event`, `ctx`, `status`, `ack`); también obedece `cmd` y `config`. Sirve para desarrollar Node-RED y la web sin hardware, y como plan B en la demo. **No la uses a la vez que la placa real** (las dos serían `b01`).

1. Crea `server/.env` copiando `server/.env.example` y pon la contraseña de `b01` (este archivo no se sube a GitHub).
2. Desde la carpeta `server`:

| Quiero… | Comando |
|---|---|
| Arrancar el simulador | `docker compose --profile sim up -d` |
| Ver lo que hace | `docker compose logs -f simulador` |
| Pararlo | `docker compose stop simulador` |

Manda una pulsación aleatoria cada 20–90 s y luz/ruido cada 30 s (con ratos de penumbra y de aula ruidosa). Órdenes extra solo del simulador, publicadas en `tapkids/aula3B/b01/cmd`:

| Mensaje | Efecto |
|---|---|
| `{"id":"s1","action":"sim_press","taps":2}` | Simula 1, 2 o 3 pulsaciones |
| `{"id":"s2","action":"sim_light","lux":5}` | Fuerza la luz (penumbra) |
| `{"id":"s3","action":"sim_noise","db":80}` | Fuerza el ruido (aula ruidosa) |
| `{"id":"s4","action":"sim_auto"}` | Vuelve a luz y ruido automáticos |

---

## Topics MQTT y permisos

Estructura: `tapkids/<aula>/<pulsera>/<tipo>`

| Topic | Quién publica | Contenido |
|---|---|---|
| `tapkids/aula3B/b01/event` | Pulsera | Pulsación reconocida (HELP / LEAVE / YES) + contexto |
| `tapkids/aula3B/b01/ctx` | Pulsera | Luz, ruido y modo (cada 30 s y al cambiar de modo) |
| `tapkids/aula3B/b01/status` | Pulsera (y *last will*) | `online` / `offline`, batería |
| `tapkids/aula3B/b01/ack` | Pulsera | Confirmación de una orden recibida |
| `tapkids/aula3B/b01/config` | Node-RED | Umbrales y tiempos (retained) |
| `tapkids/aula3B/b01/cmd` | Node-RED | Órdenes: "Atendido", probar LED/buzzer/vibración |

Usuarios (definidos en `server/mosquitto/config/acl`):

- **`b01`** (la pulsera): solo puede **escribir** en sus `event`, `ctx`, `status` y `ack`, y solo puede **leer** sus `config` y `cmd`.
- **`nodered`** (el servidor): puede leer y escribir en todo `tapkids/#`. También se usa en MQTT Explorer para pruebas.

No se admiten conexiones anónimas.

---

## Problemas frecuentes

**Docker Desktop: "Virtual Machine Platform is not enabled"**
No has reiniciado tras `wsl --install`. Reinicia Windows. Si sigue: Administrador de tareas → Rendimiento → CPU → *Virtualización* debe estar **Habilitado** (si no, actívala en la BIOS).

**`docker compose ps` dice `Restarting`**
Mira el motivo con `docker compose logs --tail 20 mosquitto`:
- `Unable to open pwfile` → no has creado el `passwd` (paso 3 de la puesta en marcha).
- Cualquier otro error → pásalo al grupo.

**MQTT Explorer no conecta**
- ¿`docker compose ps` dice `Up`?
- ¿Usuario y contraseña correctos? (`nodered` + la acordada)
- ¿Host `localhost` y puerto `1883`?

**`docker` no se reconoce como comando**
Docker Desktop no está instalado o no está abierto.

---

## Notas técnicas

- `mosquitto.conf`: **los comentarios solo pueden ir en líneas propias**, nunca al final de una línea (Mosquitto los tomaría como parte del valor).
- Al arrancar, el contenedor copia `passwd` y `acl` a `/mosquitto/secure` y les asigna el usuario `mosquitto` con permisos `0600`. Es necesario porque en una carpeta de Windows Linux no puede cambiar permisos y Mosquitto solo lee archivos de contraseñas propios y privados. Por eso, tras modificar `passwd` o `acl`, hay que hacer `docker compose restart mosquitto`.
- Los datos del broker (mensajes *retained* y sesiones) se guardan en el volumen Docker `mosquitto-data`, que sobrevive a `docker compose down`.
