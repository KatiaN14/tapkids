// Monitor: estado de la pulsera, sensores, actuadores, graficas y control.

const NOMBRES_ORDEN = {
  test_led: "Probar LED",
  test_buzzer: "Probar buzzer",
  test_vibration: "Probar vibración",
  attended: "Atendido (desde la vista del profesor)"
};

let banda = null;            // pulsera elegida en el selector
let estadoPulsera = null;   // ultimo "status" (incluye la configuracion)
let lecturas = [];          // lecturas de la ultima hora para las graficas
let ordenes = [];

function mostrarAviso(texto) {
  const aviso = document.getElementById("aviso");
  aviso.textContent = texto;
  aviso.hidden = texto === "";
}

// ---------- Estado general ----------
function pintarEstado(estado) {
  estadoPulsera = estado;
  const conectada = estado.state === "online";
  document.getElementById("punto-pulsera").className = "punto " + (conectada ? "on" : "off");
  document.getElementById("pulsera").textContent = conectada ? "conectada" : "desconectada desde las " + hora(estado.ts);
  const bateria = document.getElementById("bateria");
  bateria.textContent = estado.bat_v ? estado.bat_v.toFixed(2) + " V" : "-";
  if (estado.bateria_baja) bateria.innerHTML += " <span class='error'>(batería baja)</span>";
  document.getElementById("rssi").textContent = conectada && estado.rssi ? estado.rssi + " dBm" : "-";
  if (estado.config) {
    document.getElementById("check-buzzer").checked = estado.config.buzzer;
    rellenarUmbrales(estado.config);
  }
}

function pintarMqtt(conectado) {
  document.getElementById("punto-mqtt").className = "punto " + (conectado ? "on" : "off");
  document.getElementById("mqtt").textContent = conectado ? "conectado" : "desconectado";
}

// ---------- Sensores y actuadores ----------
function pintarSensores(ctx) {
  document.getElementById("luz").textContent = ctx.light;
  document.getElementById("ruido").textContent = ctx.noise_db;
  document.getElementById("modo").textContent = ctx.mode;
  document.getElementById("actualizado").textContent = horaConSegundos(ctx.ts);

  let fallos = [];
  if (ctx.faults && ctx.faults.light) fallos.push("el sensor de luz no da lecturas válidas");
  if (ctx.faults && ctx.faults.mic) fallos.push("el micrófono no da lecturas válidas");
  document.getElementById("fallos").textContent = fallos.length ? "Atención: " + fallos.join(" y ") : "";

  // Buzzer: puede estar desactivado desde la web o silenciado por la penumbra
  let textoBuzzer = ctx.buzzer ? "activado" : "desactivado";
  if (ctx.buzzer && !ctx.buzzer_active) textoBuzzer += " (silenciado por penumbra)";
  document.getElementById("buzzer").textContent = textoBuzzer;
}

// Lo que hizo la pulsera la ultima vez que el alumno envio un mensaje
function pintarUltimaAccion(evento) {
  const info = MENSAJES[evento.msg];
  let texto = "LED " + info.led + ", " + evento.taps + " vibración(es)";
  const buzzerActivado = !estadoPulsera || !estadoPulsera.config || estadoPulsera.config.buzzer;
  if (evento.ctx && evento.ctx.mode === "PENUMBRA") texto += ", sin pitidos (penumbra)";
  else if (!buzzerActivado) texto += ", sin pitidos (buzzer desactivado)";
  else texto += ", " + evento.taps + " pitido(s)";
  document.getElementById("ultima-accion").textContent = texto + " a las " + hora(evento.ts);
}

// ---------- Graficas ----------
function crearGrafica(id, color) {
  return new Chart(document.getElementById(id), {
    type: "line",
    data: {
      datasets: [
        { data: [], borderColor: color, pointRadius: 2, borderWidth: 2 },
        { data: [], borderColor: "#888", borderDash: [6, 4], pointRadius: 0, borderWidth: 1 }   // umbral
      ]
    },
    options: {
      maintainAspectRatio: false,
      animation: false,
      plugins: { legend: { display: false } },
      scales: {
        x: {
          type: "linear",
          ticks: { callback: (valor) => hora(valor) }
        }
      }
    }
  });
}

const graficaLuz = crearGrafica("grafica-luz", "#c08a00");
const graficaRuido = crearGrafica("grafica-ruido", "#2a62c9");

function pintarGraficas() {
  const ahora = Date.now();
  const haceUnaHora = ahora - 60 * 60 * 1000;
  lecturas = lecturas.filter(l => new Date(l.ts).getTime() > haceUnaHora);

  graficaLuz.data.datasets[0].data = lecturas.map(l => ({ x: new Date(l.ts).getTime(), y: l.light }));
  graficaRuido.data.datasets[0].data = lecturas.map(l => ({ x: new Date(l.ts).getTime(), y: l.noise_db }));

  // Linea horizontal con el umbral actual
  if (estadoPulsera && estadoPulsera.config) {
    const c = estadoPulsera.config;
    graficaLuz.data.datasets[1].data = [{ x: haceUnaHora, y: c.lux_on }, { x: ahora, y: c.lux_on }];
    graficaRuido.data.datasets[1].data = [{ x: haceUnaHora, y: c.db_on }, { x: ahora, y: c.db_on }];
  }
  for (const g of [graficaLuz, graficaRuido]) {
    g.options.scales.x.min = haceUnaHora;
    g.options.scales.x.max = ahora;
    g.update();
  }
}

// ---------- Ordenes ----------
function pintarOrdenes() {
  const tabla = document.getElementById("ordenes");
  if (ordenes.length === 0) {
    tabla.innerHTML = "<tr><td colspan='3'>Todavía no se ha enviado ninguna orden.</td></tr>";
    return;
  }
  tabla.innerHTML = ordenes.slice(0, 15).map(o => {
    let nombre = o.kind === "config" ? "Cambiar configuración" : NOMBRES_ORDEN[o.action];
    let respuesta = "<span class='nota'>Esperando respuesta...</span>";
    if (o.ack) {
      respuesta = o.ack.ok
        ? "<span class='ok'>OK</span> " + o.ack.detail
        : "<span class='error'>Error</span> " + o.ack.detail;
    } else if (Date.now() - new Date(o.ts).getTime() > 10000) {
      respuesta = "<span class='error'>Sin respuesta</span> (¿pulsera desconectada?)";
    }
    return `<tr><td>${horaConSegundos(o.ts)}</td><td>${nombre}</td><td>${respuesta}</td></tr>`;
  }).join("");
}

// Botones de probar LED / buzzer / vibracion
document.querySelectorAll("button[data-orden]").forEach(boton => {
  boton.addEventListener("click", async () => {
    try {
      await api("/api/cmd", { band: banda, action: boton.dataset.orden });
    } catch (error) {
      mostrarAviso("No se pudo enviar la orden: " + error.message);
    }
  });
});

// Activar / desactivar el buzzer
document.getElementById("check-buzzer").addEventListener("change", async (e) => {
  try {
    await api("/api/config", { band: banda, buzzer: e.target.checked });
  } catch (error) {
    mostrarAviso("No se pudo cambiar el buzzer: " + error.message);
  }
});

// Umbrales
let editandoUmbrales = false;
const CAMPOS = ["lux_on", "lux_off", "db_on", "db_off"];
CAMPOS.forEach(c => document.getElementById(c).addEventListener("input", () => editandoUmbrales = true));

function rellenarUmbrales(config) {
  if (editandoUmbrales) return;   // no pisar lo que el usuario esta escribiendo
  CAMPOS.forEach(c => document.getElementById(c).value = config[c]);
}

document.getElementById("form-umbrales").addEventListener("submit", async (e) => {
  e.preventDefault();
  const resultado = document.getElementById("resultado-umbrales");
  const datos = { band: banda };
  CAMPOS.forEach(c => datos[c] = document.getElementById(c).value);
  try {
    await api("/api/config", datos);
    resultado.className = "nota";
    resultado.textContent = "Enviado a la pulsera...";
    editandoUmbrales = false;
  } catch (error) {
    resultado.className = "error";
    resultado.textContent = error.message;
  }
});

// ---------- Datos ----------
// Lista de pulseras en el selector (con el nombre del alumno si el profesor lo ha puesto)
function pintarSelector(bandas) {
  const selector = document.getElementById("selector-pulsera");
  if (bandas.length === 0) {
    selector.innerHTML = "<option>Ninguna pulsera conectada todavía</option>";
    return;
  }
  if (!banda || !bandas.includes(banda)) banda = bandas[0];
  selector.innerHTML = bandas.map(b =>
    `<option value="${b}" ${b === banda ? "selected" : ""}>${escaparHtml(nombrePulsera(b))}</option>`).join("");
}

document.getElementById("selector-pulsera").addEventListener("change", (e) => {
  banda = e.target.value;
  estadoPulsera = null;
  editandoUmbrales = false;
  document.getElementById("ultima-accion").textContent = "-";
  ["luz", "ruido", "modo", "bateria", "rssi", "actualizado", "buzzer"].forEach(id => document.getElementById(id).textContent = "-");
  document.getElementById("resultado-umbrales").textContent = "";
  cargarDatos();
});

async function cargarDatos() {
  try {
    const estado = await api("/api/state");
    pintarMqtt(estado.servidor.mqtt);
    pintarSelector(Object.keys(estado.pulseras).sort());
    if (!banda) return;   // todavia no hay ninguna pulsera
    const pulsera = estado.pulseras[banda];
    if (pulsera && pulsera.status) pintarEstado(pulsera.status);
    if (pulsera && pulsera.ctx) pintarSensores(pulsera.ctx);

    const eventos = await api("/api/events?limit=1&band=" + banda);
    if (eventos.length > 0) pintarUltimaAccion(eventos[0]);

    lecturas = await api("/api/readings?minutes=60&band=" + banda);
    pintarGraficas();

    ordenes = await api("/api/commands?limit=15&band=" + banda);
    pintarOrdenes();
  } catch (error) {
    mostrarAviso("No se pudo conectar con el servidor: " + error.message);
  }
}

function alRecibir(datos) {
  const d = datos.data;
  // Una pulsera nueva que aun no esta en el selector: se recarga la lista
  if (d.band && !document.querySelector(`#selector-pulsera option[value="${d.band}"]`)) {
    cargarDatos();
    return;
  }
  if (d.band && d.band !== banda) return;   // solo se muestra la pulsera elegida
  if (datos.type === "status") {
    pintarEstado(d);
    pintarGraficas();
  } else if (datos.type === "ctx") {
    pintarSensores(d);
    lecturas.push(d);
    pintarGraficas();
  } else if (datos.type === "event") {
    pintarUltimaAccion(d);
  } else if (datos.type === "command") {
    ordenes.unshift(d);
    pintarOrdenes();
  } else if (datos.type === "ack") {
    const orden = ordenes.find(o => o.ref === d.ref);
    if (orden) {
      orden.ack = { ok: d.ok, detail: d.detail };
      pintarOrdenes();
    }
    if (d.kind === "config") {
      const resultado = document.getElementById("resultado-umbrales");
      resultado.className = d.ok ? "ok" : "error";
      resultado.textContent = d.ok ? "Guardado en la pulsera" : d.detail;
    }
  }
}

function alCambiarEstado(conectado) {
  if (conectado) {
    mostrarAviso("");
    cargarDatos();
  } else {
    mostrarAviso("Se ha perdido la conexión con el servidor. Reintentando...");
  }
}

// Cada 10 s se refresca la tabla de ordenes (para marcar las que no responden)
// y cada 30 s todo lo demas (por ejemplo, el estado del broker)
setInterval(pintarOrdenes, 10000);
setInterval(cargarDatos, 30000);

conectarWebSocket(alRecibir, alCambiarEstado);
