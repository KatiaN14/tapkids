// Vista del profesor: un recuadro grande por cada mensaje sin atender (con el
// boton "Atendido") y debajo el historial de los ultimos mensajes.
// Funciona con varias pulseras: cada mensaje muestra el nombre del alumno.
//
// Sonido: cuando llega un mensaje nuevo suena un aviso igual para los tres
// mensajes (el significado ya se ve en pantalla). El volumen lo decide el
// sistema segun el contexto que mide la pulsera:
//   - "suave": aula en penumbra (la pulsera no pita; el ordenador avisa bajito)
//   - "normal": aula normal
//   - "alto": aula ruidosa (RF7)
// El volumen general es el del propio ordenador.

let mensajes = [];   // ultimos mensajes, del mas reciente al mas antiguo
let pulseras = {};   // estado de cada pulsera: { b01: {status, ctx}, b02: ... }

// ---------- Sonido del aviso ----------
const audio = new AudioContext();

// Los navegadores no dejan reproducir sonido hasta que se interactua con la
// pagina. Si esta bloqueado, se activa con el primer clic o tecla.
function comprobarSonido() {
  if (audio.state === "running") {
    mostrarAviso("");
  } else {
    mostrarAviso("El navegador ha bloqueado el sonido de los avisos. Haz clic en cualquier parte de la página para activarlo.");
  }
}
document.addEventListener("click", () => audio.resume().then(comprobarSonido));
document.addEventListener("keydown", () => audio.resume().then(comprobarSonido));

// Para que no se mezcle con los pitidos de la pulsera:
// - la pulsera pita ANTES de enviar el mensaje (primero actua y luego publica),
//   asi que cuando llega aqui ya ha terminado; ademas se espera medio segundo;
// - el tono es mas grave y suave (onda senoidal, 523 y 659 Hz) que el del
//   buzzer de la pulsera (880-1318 Hz), para distinguir de donde viene.
const ESPERA_SONIDO_MS = 500;
const VOLUMENES = { suave: 0.08, normal: 0.3, alto: 1.0 };

function sonarAviso(volumen) {
  if (audio.state !== "running") return;
  const ganancia = VOLUMENES[volumen] || VOLUMENES.normal;
  let t = audio.currentTime + ESPERA_SONIDO_MS / 1000;
  for (const [frecuencia, duracion] of [[523, 0.25], [659, 0.4]]) {
    const oscilador = audio.createOscillator();
    const gain = audio.createGain();
    oscilador.type = "sine";
    oscilador.frequency.value = frecuencia;
    gain.gain.setValueAtTime(0.001, t);
    gain.gain.exponentialRampToValueAtTime(ganancia, t + 0.03);
    gain.gain.exponentialRampToValueAtTime(0.001, t + duracion);
    oscilador.connect(gain).connect(audio.destination);
    oscilador.start(t);
    oscilador.stop(t + duracion);
    t += duracion;
  }
}

// ---------- Pintar la pagina ----------
function pintarPendientes() {
  const caja = document.getElementById("pendientes");
  const pendientes = mensajes.filter(m => !m.attended_at);
  document.title = (pendientes.length ? "(" + pendientes.length + ") " : "") + "TapKids - Mensajes";
  if (pendientes.length === 0) {
    caja.innerHTML = "<div class='sin-mensajes'>No hay mensajes sin atender</div>";
    return;
  }
  caja.innerHTML = pendientes.map(m => `
    <div class="mensaje-grande ${MENSAJES[m.msg].clase}">
      <div class="contenido">
        <p class="alumno">${escaparHtml(nombrePulsera(m.band))}</p>
        <p class="texto">${m.text}</p>
        <span class="toques">${puntos(m.taps)}</span>
        <p class="cuando">Enviado ${haceCuanto(m.ts)} (${hora(m.ts)})</p>
      </div>
      <button data-id="${m._id}">Atendido</button>
    </div>`).join("");
}

function pintarHistorial() {
  const lista = document.getElementById("historial");
  if (mensajes.length === 0) {
    lista.innerHTML = "<li>Todavía no hay mensajes.</li>";
    return;
  }
  lista.innerHTML = mensajes.slice(0, 30).map(m => `
    <li class="${MENSAJES[m.msg].clase}">
      <span class="hora">${hora(m.ts)}</span>
      <span class="alumno">${escaparHtml(nombrePulsera(m.band))}</span>
      <span class="toques">${puntos(m.taps)}</span>
      <span>${m.text}</span>
      <span class="estado">${m.attended_at ? "Atendido a las " + hora(m.attended_at) : "Sin atender"}</span>
    </li>`).join("");
}

// Cabecera (estado de cada pulsera), avisos de bateria / desconexion y tabla de alumnos
function pintarPulseras() {
  const bandas = Object.keys(pulseras).sort();
  const cabecera = document.getElementById("pulseras");
  const avisos = document.getElementById("avisos-pulseras");
  const tabla = document.getElementById("alumnos");

  if (bandas.length === 0) {
    cabecera.textContent = "Ninguna pulsera ha enviado datos todavía";
    avisos.innerHTML = "";
    tabla.innerHTML = "<tr><td colspan='3'>Las pulseras aparecerán aquí cuando se conecten.</td></tr>";
    return;
  }

  cabecera.innerHTML = bandas.map(b => {
    const st = pulseras[b].status || {};
    const conectada = st.state === "online";
    return `<span class="chip-pulsera"><span class="punto ${conectada ? "on" : "off"}"></span>${escaparHtml(nombrePulsera(b))}</span>`;
  }).join("");

  // Avisos en pantalla (PL1): bateria baja y perdida de comunicacion con un alumno
  let html = "";
  for (const b of bandas) {
    const st = pulseras[b].status || {};
    if (st.state === "offline") {
      html += `<p class="aviso-pulsera">Se ha perdido la comunicación con ${escaparHtml(nombrePulsera(b))} desde las ${hora(st.ts)}. Los mensajes que envíe llegarán cuando vuelva a conectarse.</p>`;
    } else if (st.bateria_baja) {
      html += `<p class="aviso-pulsera">${escaparHtml(nombrePulsera(b))} tiene la batería baja (${st.bat_v.toFixed(2)} V). Cárgala pronto.</p>`;
    }
  }
  avisos.innerHTML = html;

  // Tabla de alumnos: no se repinta mientras se esta escribiendo un nombre
  if (tabla.contains(document.activeElement)) return;
  const nombres = leerNombres();
  tabla.innerHTML = bandas.map(b => {
    const st = pulseras[b].status || {};
    let estado = st.state === "online" ? "Conectada" : "Desconectada";
    if (st.bat_v) estado += ", batería " + st.bat_v.toFixed(2) + " V";
    return `<tr>
      <td>${b}</td>
      <td><input data-banda="${b}" value="${escaparHtml(nombres[b] || "")}" placeholder="Nombre del alumno"></td>
      <td>${estado}</td>
    </tr>`;
  }).join("");
}

function pintarTodo() {
  pintarPulseras();
  pintarPendientes();
  pintarHistorial();
}

function mostrarAviso(texto) {
  const aviso = document.getElementById("aviso");
  aviso.textContent = texto;
  aviso.hidden = texto === "";
}

// Guardar el nombre del alumno al cambiar la casilla
document.getElementById("alumnos").addEventListener("change", (e) => {
  const input = e.target.closest("input[data-banda]");
  if (!input) return;
  guardarNombre(input.dataset.banda, input.value);
  input.blur();
  pintarTodo();
});

// ---------- Boton "Atendido" ----------
// Marca el mensaje como atendido y la pulsera se lo indica al alumno
// (LED blanco + vibracion larga).
document.getElementById("pendientes").addEventListener("click", async (e) => {
  const boton = e.target.closest("button[data-id]");
  if (!boton) return;
  boton.disabled = true;
  try {
    const respuesta = await api("/api/events/" + boton.dataset.id + "/attended", {});
    marcarAtendido(boton.dataset.id, respuesta.attended_at);
  } catch (error) {
    boton.disabled = false;
    mostrarAviso("No se pudo marcar como atendido: " + error.message);
  }
});

function marcarAtendido(id, cuando) {
  const m = mensajes.find(x => x._id === id);
  if (m && !m.attended_at) {
    m.attended_at = cuando;
    pintarPendientes();
    pintarHistorial();
  }
}

// ---------- Datos ----------
async function cargarDatos() {
  try {
    mensajes = await api("/api/events?limit=30");
    // Los sin atender mas antiguos tambien tienen que salir aunque no esten en los 30 ultimos
    const pendientes = await api("/api/events?pending=1&limit=50");
    for (const p of pendientes) {
      if (!mensajes.some(m => m._id === p._id)) mensajes.push(p);
    }
    const estado = await api("/api/state");
    pulseras = estado.pulseras;
    pintarTodo();
  } catch (error) {
    mostrarAviso("No se pudo conectar con el servidor: " + error.message);
  }
}

// Mensajes en directo desde Node-RED
function alRecibir(datos) {
  const d = datos.data;
  if (datos.type === "event") {
    mensajes.unshift(d);
    pintarPendientes();
    pintarHistorial();
    sonarAviso(d.volume);
  } else if (datos.type === "attended") {
    marcarAtendido(d._id, d.attended_at);   // p. ej. desde otra pestaña
  } else if (datos.type === "status") {
    pulseras[d.band] = Object.assign(pulseras[d.band] || {}, { status: d });
    pintarPulseras();
  }
}

function alCambiarEstado(conectado) {
  if (conectado) {
    cargarDatos();          // al (re)conectar se recarga por si se perdio algo
    comprobarSonido();
  } else {
    mostrarAviso("Se ha perdido la conexión con el servidor. Reintentando...");
  }
}

// El "hace X min" se actualiza cada 5 segundos (sin tocar los botones)
setInterval(() => {
  if (!document.querySelector("#pendientes button:disabled")) pintarPendientes();
}, 5000);

conectarWebSocket(alRecibir, alCambiarEstado);
