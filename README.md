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
| Firmware ESP32 con Wi-Fi + MQTT | ✅ Funcionando (falta pasar a `MODO_WOKWI 0` y calibrar con la placa) |
| Pulsera simulada (Python) | ✅ Funcionando |
| Base de datos (MongoDB) | ✅ Contenedor, colecciones e índices |
| Node-RED (MQTT ↔ MongoDB ↔ web) | ✅ Flujos y API |
| Web (`index.html` + `monitor.html`) | ✅ Vista del profesor y monitor |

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
│   ├─ mongo/init/        Script que crea las colecciones de MongoDB la primera vez
│   └─ nodered/           Node-RED: flows.json (flujos), settings.js, Dockerfile
├─ web/                   Aplicación web (la sirve Node-RED en http://localhost:1880/)
│   ├─ index.html         Vista del profesor: último mensaje y mensajes anteriores
│   ├─ monitor.html       Vista técnica: estado, sensores, actuadores, gráficas y control
│   ├─ css/  y  js/       Estilos y código (js/comun.js lo usan las dos páginas)
│   └─ js/vendor/         Chart.js (librería de gráficas, incluida para que funcione sin internet)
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

En `server/.env` (cópialo de `.env.example`) pon **las mismas** contraseñas: `B01_PASS` = la de `b01` y `NODERED_MQTT_PASS` = la de `nodered`. Node-RED y el simulador las leen de ahí.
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
| Ver qué hace Node-RED (errores, mensajes descartados) | `docker compose logs -f nodered` |
| Parar y borrar los contenedores (**los datos no se pierden**) | `docker compose down` |
| Ver los mensajes de la base de datos | `docker compose logs --tail 20 mongo` |

---

## Base de datos (MongoDB)

Guarda **todo** lo que pasa en el sistema para poder mostrar históricos y gráficas en la web. La escribe Node-RED; la pulsera no se conecta a ella.

### Primera vez

1. En `server/.env` (cópialo de `.env.example` si aún no lo tienes) añade las tres contraseñas de Mongo: `MONGO_ROOT_USER`, `MONGO_ROOT_PASS` y `MONGO_APP_PASS`. Usad todos las mismas.
2. Desde la carpeta `server`: `docker compose up -d`
3. En `docker compose logs mongo` debe aparecer la línea `[tapkids] Base de datos lista: commands, events, readings, status`.
4. Para ver los datos: instala **MongoDB Compass** y conéctate a `mongodb://nodered:MONGO_APP_PASS@localhost:27017/tapkids`.

> El script `mongo/init/01-tapkids.js` solo se ejecuta **la primera vez** (con el volumen vacío). Si se cambia, se puede relanzar sin perder datos:
> `docker compose exec mongo sh -c 'mongosh -u "$MONGO_INITDB_ROOT_USERNAME" -p "$MONGO_INITDB_ROOT_PASSWORD" /docker-entrypoint-initdb.d/01-tapkids.js'`
>
> ⚠️ `docker compose down -v` (con **-v**) **borra la base de datos**. `docker compose down` a secas no.

### Colecciones

| Colección | Qué guarda | Viene de | Para qué la usa la web |
|---|---|---|---|
| `events` | Cada mensaje del alumno: `msg`, `text`, `taps`, contexto (luz, ruido, modo), volumen del aviso y `attended_at` | topic `event` | Mensajes sin atender, "Atendido" e historial |
| `readings` | Luz, ruido, modo, buzzer y fallos de sensores (serie temporal) | topic `ctx` | Valores actuales y gráficas |
| `status` | Online/offline, batería (y si está baja), RSSI, firmware y configuración vigente | topic `status` | Estado de cada pulsera y avisos |
| `commands` | Toda orden o cambio de configuración enviado desde la web, con la respuesta de la pulsera (`ack`) | web → `cmd` / `config`, y topic `ack` | Historial de órdenes y su confirmación |

- **Duplicados**: `events` tiene un índice único sobre `band + boot + seq`. Si la pulsera reenvía un evento (QoS 1), Mongo lo rechaza y no se muestra dos veces.
- **Orden ↔ respuesta**: cada orden lleva un `id` que la pulsera devuelve en el `ack` como `ref`. Node-RED lo usa para rellenar el campo `ack` de la orden en `commands`.
- **Usuarios**: `admin` (administrador, solo mantenimiento) y `nodered` (solo lee y escribe en la base `tapkids`).

---

## Node-RED (el "cerebro" del servidor)

| Dirección | Qué hay |
|---|---|
| http://localhost:1880/ | La web del proyecto (carpeta `web/`) |
| http://localhost:1880/admin | Editor de flujos de Node-RED |

Desde otro equipo de la misma red, cambia `localhost` por la IP del PC que ejecuta Docker.

**Flujo 1 — Pulsera → Base de datos.** Se suscribe a `tapkids/+/+/event`, `ctx`, `status` y `ack`, valida cada mensaje, lo guarda en MongoDB y lo reenvía en directo a la web por WebSocket (`/ws/live`). Con cada evento además:
- traduce `HELP` / `LEAVE` / `YES` al texto que ve el profesor;
- calcula la **hora real** de la pulsación (si estuvo en la cola sin red, resta `age_ms`);
- decide el **volumen del aviso** en el ordenador: suave en penumbra, alto si el ruido supera `db_on` (RF7), normal en el resto;
- descarta los **duplicados** (mismo `boot` + `seq`).

**Flujo 2 — API de la web.**

| Petición | Qué hace |
|---|---|
| `GET /api/state` | Estado actual de la pulsera (online, batería, configuración, últimos luz/ruido/modo) |
| `GET /api/events?limit=50` | Últimos mensajes de los alumnos |
| `GET /api/readings?minutes=60` | Lecturas de luz y ruido para las gráficas |
| `GET /api/commands?limit=30` | Órdenes enviadas y la respuesta de la pulsera |
| `POST /api/cmd` `{"action":"test_led"}` | Envía una orden de prueba: `test_led`, `test_buzzer` o `test_vibration` |
| `POST /api/config` `{"lux_on":8,"lux_off":12,"buzzer":false}` | Valida y envía la configuración (umbrales y buzzer) |
| `POST /api/events/<id>/attended` | Marca un mensaje como atendido y avisa a la pulsera (orden `attended`: LED blanco + vibración larga) |

Todas las órdenes se guardan en la colección `commands` y, cuando la pulsera responde por `ack`, se les añade la respuesta.

- Las contraseñas no están en los flujos: `flows_cred.json` solo contiene `${MQTT_USER}` y `${MQTT_PASS}`, que Docker rellena desde `server/.env`.
- Si cambias algo en el editor, pulsa **Deploy**: se guarda en `server/nodered/flows.json` y se sube a GitHub como cualquier otro archivo.
- Tras cambiar el `Dockerfile` o `settings.js`: `docker compose up -d --build nodered`.

---

## Aplicación web

Se abre en el navegador, sin instalar nada: **http://localhost:1880/** (o la IP del PC en lugar de `localhost`). La sirve Node-RED, así que no funciona abriendo el archivo directamente.

**Mensajes (`index.html`), para el profesor.** Cada mensaje sin atender aparece en un recuadro grande con el nombre del alumno, el color del LED de la pulsera, los toques y hace cuánto se envió. Con **Atendido** el mensaje pasa al historial y la pulsera se lo indica al alumno (LED blanco + vibración larga). En la cabecera se ve qué pulseras están conectadas y, si una pierde la conexión o tiene la **batería baja** (menos de 3,5 V, medida por GPIO35), aparece un aviso en pantalla. Al final está la tabla de **Alumnos** para poner el nombre de cada pulsera.

Cuando llega un mensaje suena un aviso, el mismo para los tres (el significado se lee en pantalla). El volumen depende del contexto que mide la pulsera: **suave** en penumbra (la pulsera no pita), **normal** en un aula normal y **alto** en un aula ruidosa (RF7); el volumen general es el del ordenador. Para no mezclarse con la pulsera, suena medio segundo después de que la pulsera termine (la pulsera pita antes de enviar el mensaje) y con un tono más grave y suave que el buzzer. Los navegadores no dejan reproducir sonido hasta que se hace un clic en la página, así que al abrirla hay que hacer clic una vez (la página lo indica).

**Monitor (`monitor.html`).** Con un selector para elegir la pulsera: estado de la pulsera (con aviso de batería baja) y del broker, valores actuales de luz, ruido y modo, estado del buzzer y último aviso de LED y vibración, gráficas de la última hora con los umbrales, botones para probar LED, buzzer y vibración, activar o desactivar el buzzer, cambiar los umbrales, y la lista de órdenes enviadas con la respuesta de la pulsera.

---

## Varias pulseras (varios alumnos)

El servidor y la web funcionan con cualquier número de pulseras. Para añadir una (por ejemplo `b02`):

1. Crea su usuario en el broker y reinícialo:
   ```
   docker compose run --rm mosquitto mosquitto_passwd -b /mosquitto/config/passwd b02 CLAVE_b02
   docker compose restart mosquitto
   ```
2. En el firmware de esa placa: `BANDA_ID = "b02"` (en `tapkids.ino`) y `MQTT_USER "b02"` / `MQTT_PASS` (en `secrets.h`).
3. En la vista del profesor, sección **Alumnos**, escribe el nombre del alumno que la lleva. El nombre se guarda solo en el navegador de ese ordenador (no viaja por MQTT ni se guarda en la base de datos), como dice la PL1.

Para probar con una segunda pulsera **simulada**:
```
docker compose run -d --name tapkids-simulador-b02 -e BANDA_ID=b02 -e MQTT_USER=b02 -e MQTT_PASS=CLAVE_b02 simulador
docker rm -f tapkids-simulador-b02      # para quitarla
```

---

## Pulsera simulada (para trabajar sin la placa)

`server/simulador/simulador.py` se conecta al broker como la pulsera `b01` y manda **los mismos mensajes que la ESP32** (`event`, `ctx`, `status`, `ack`); también obedece `cmd` y `config`. Sirve para desarrollar Node-RED y la web sin hardware, y como plan B en la demo. **No la uses a la vez que la placa real** (las dos serían `b01`). Con el simulador en marcha, la web y Node-RED funcionan exactamente igual que con la pulsera.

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

- **Pulseras** (`b01`, `b02`, ...): cada una se conecta con un usuario igual a su identificador. El ACL usa patrones (`%u` = usuario), así que cada pulsera solo puede **escribir** en sus `event`, `ctx`, `status` y `ack`, y solo puede **leer** sus `config` y `cmd`. No puede hacerse pasar por otra ni leer sus órdenes.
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
- Los datos del broker (mensajes *retained* y sesiones) se guardan en el volumen Docker `mosquitto-data`, y los de MongoDB en `mongo-data`. Los dos sobreviven a `docker compose down`.
