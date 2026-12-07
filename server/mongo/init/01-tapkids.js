// =============================================================================
// TapKids - Inicializacion de la base de datos (MongoDB)
//
// Mongo ejecuta este script automaticamente SOLO la primera vez que arranca
// con el volumen vacio. Se puede volver a lanzar a mano sin romper nada:
//   docker compose exec mongo sh -c 'mongosh -u "$MONGO_INITDB_ROOT_USERNAME" -p "$MONGO_INITDB_ROOT_PASSWORD" /docker-entrypoint-initdb.d/01-tapkids.js'
//
// Colecciones:
//   events    pulsaciones reconocidas (HELP / LEAVE / YES)         <- topic event
//   readings  luz, ruido y modo a lo largo del tiempo (graficas)   <- topic ctx
//   status    historial de estado de la pulsera (online, bateria)  <- topic status
//   commands  ordenes y cambios de configuracion enviados desde la
//             web, con la respuesta (ack) de la pulsera            -> cmd / config
// =============================================================================

const DB_NAME = "tapkids";
const tk = db.getSiblingDB(DB_NAME);
const existentes = tk.getCollectionNames();

function crear(nombre, opciones) {
  if (existentes.includes(nombre)) {
    print(`[tapkids] ${nombre}: ya existe`);
    tk.runCommand({ collMod: nombre, ...(opciones.validator ? { validator: opciones.validator, validationLevel: "moderate" } : {}) });
  } else {
    tk.createCollection(nombre, opciones);
    print(`[tapkids] ${nombre}: creada`);
  }
}

// -----------------------------------------------------------------------------
// 1. Usuario de la aplicacion (Node-RED): solo lee y escribe en la base tapkids
// -----------------------------------------------------------------------------
const appUser = process.env.TAPKIDS_DB_USER || "nodered";
const appPass = process.env.TAPKIDS_DB_PASS;
if (!appPass) {
  print("[tapkids] AVISO: falta TAPKIDS_DB_PASS en server/.env -> no se crea el usuario de la aplicacion");
} else if (tk.getUser(appUser)) {
  print(`[tapkids] usuario ${appUser}: ya existe`);
} else {
  tk.createUser({ user: appUser, pwd: appPass, roles: [{ role: "readWrite", db: DB_NAME }] });
  print(`[tapkids] usuario ${appUser}: creado`);
}

// -----------------------------------------------------------------------------
// 2. events: un documento por mensaje del alumno
// Ejemplo:
// { band:"b01", aula:"aula3B", boot:4, seq:12, msg:"HELP", text:"Necesito ayuda",
//   taps:1, ts:ISODate(...),          <- momento de la pulsacion (recepcion - age_ms)
//   received_at:ISODate(...), age_ms:0,
//   ctx:{ light:320, noise_db:58.4, mode:"NORMAL" },
//   volume:"normal" | "alto",        <- volumen del aviso en el PC del profesor
//   attended_at:null | ISODate(...) } <- cuando el profesor pulsa "Atendido"
// -----------------------------------------------------------------------------
crear("events", {
  validator: {
    $jsonSchema: {
      bsonType: "object",
      required: ["band", "boot", "seq", "msg", "taps", "ts"],
      properties: {
        band:  { bsonType: "string" },
        boot:  { bsonType: ["int", "long", "double"] },
        seq:   { bsonType: ["int", "long", "double"] },
        msg:   { enum: ["HELP", "LEAVE", "YES"] },
        taps:  { bsonType: ["int", "long", "double"], minimum: 1, maximum: 3 },
        ts:    { bsonType: "date" },
        attended_at: { bsonType: ["date", "null"] }
      }
    }
  },
  validationLevel: "moderate"
});
// La pulsera puede reenviar un evento (QoS 1 = "al menos una vez").
// Este indice unico hace que el duplicado se rechace: deduplicacion por boot+seq.
tk.events.createIndex({ band: 1, boot: 1, seq: 1 }, { unique: true, name: "dedup_band_boot_seq" });
tk.events.createIndex({ ts: -1 }, { name: "por_fecha" });
tk.events.createIndex({ attended_at: 1, ts: -1 }, { name: "sin_atender" });

// -----------------------------------------------------------------------------
// 3. readings: coleccion de series temporales (optimizada para graficas)
// Ejemplo:
// { ts:ISODate(...), band:"b01", light:320, light_raw:1800, noise_db:58.4,
//   mic_raw:210, mode:"NORMAL", buzzer:true, buzzer_active:true,
//   faults:{ light:false, mic:false }, reason:"periodic" }
// -----------------------------------------------------------------------------
if (!existentes.includes("readings")) {
  tk.createCollection("readings", {
    timeseries: { timeField: "ts", metaField: "band", granularity: "seconds" }
  });
  print("[tapkids] readings: creada (serie temporal)");
} else {
  print("[tapkids] readings: ya existe");
}
tk.readings.createIndex({ band: 1, ts: -1 }, { name: "por_pulsera_fecha" });

// -----------------------------------------------------------------------------
// 4. status: historial de conexion, bateria, RSSI y configuracion vigente
// Ejemplo:
// { ts:ISODate(...), band:"b01", state:"online", fw:"0.3.0", rssi:-61,
//   bat_v:3.92, queue:0, config:{ lux_on:10, ... } }
// -----------------------------------------------------------------------------
crear("status", {
  validator: {
    $jsonSchema: {
      bsonType: "object",
      required: ["ts", "band", "state"],
      properties: {
        ts:    { bsonType: "date" },
        band:  { bsonType: "string" },
        state: { enum: ["online", "offline"] }
      }
    }
  },
  validationLevel: "moderate"
});
tk.status.createIndex({ band: 1, ts: -1 }, { name: "por_pulsera_fecha" });

// -----------------------------------------------------------------------------
// 5. commands: todas las ordenes enviadas a la pulsera (requisito del apartado 7)
// Ejemplo de orden:
// { ts:ISODate(...), band:"b01", kind:"cmd", ref:"w-1733612345-3",
//   action:"test_led", params:null, source:"web",
//   ack:null }                         <- se rellena cuando la pulsera responde:
//   ack:{ ts:ISODate(...), ok:true, detail:"LED rojo, verde y azul" }
// Ejemplo de configuracion:
// { ..., kind:"config", action:null, params:{ lux_on:8, lux_off:12 }, ... }
// -----------------------------------------------------------------------------
crear("commands", {
  validator: {
    $jsonSchema: {
      bsonType: "object",
      required: ["ts", "band", "kind", "ref"],
      properties: {
        ts:   { bsonType: "date" },
        band: { bsonType: "string" },
        kind: { enum: ["cmd", "config"] },
        ref:  { bsonType: "string" },
        ack:  { bsonType: ["object", "null"] }
      }
    }
  },
  validationLevel: "moderate"
});
// ref es el "id" que viaja en la orden y vuelve en el ack: sirve para emparejarlos
tk.commands.createIndex({ ref: 1 }, { unique: true, name: "por_ref" });
tk.commands.createIndex({ ts: -1 }, { name: "por_fecha" });

print("[tapkids] Base de datos lista: " + tk.getCollectionNames().filter(n => !n.startsWith("system.")).sort().join(", "));
