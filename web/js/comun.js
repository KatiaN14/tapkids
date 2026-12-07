// Funciones que usan las dos paginas (index.html y monitor.html)

// Texto y color de cada mensaje (el color es el mismo que el LED de la pulsera)
const MENSAJES = {
  HELP:  { texto: "Necesito ayuda",            clase: "help",  led: "rojo"  },
  LEAVE: { texto: "Necesito salir un momento", clase: "leave", led: "azul"  },
  YES:   { texto: "Sí / estoy bien",           clase: "yes",   led: "verde" }
};

// Peticiones a la API de Node-RED. Si se pasa "datos" se hace un POST.
async function api(ruta, datos) {
  let opciones = {};
  if (datos !== undefined) {
    opciones = {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(datos)
    };
  }
  const respuesta = await fetch(ruta, opciones);
  const json = await respuesta.json();
  if (!respuesta.ok) throw new Error(json.error || "Error " + respuesta.status);
  return json;
}

// WebSocket con Node-RED para recibir los datos en directo.
// Si se cae la conexion, se vuelve a intentar cada 3 segundos.
function conectarWebSocket(alRecibir, alCambiarEstado) {
  const ws = new WebSocket("ws://" + location.host + "/ws/live");
  ws.onopen = () => alCambiarEstado(true);
  ws.onmessage = (e) => alRecibir(JSON.parse(e.data));
  ws.onclose = () => {
    alCambiarEstado(false);
    setTimeout(() => conectarWebSocket(alRecibir, alCambiarEstado), 3000);
  };
}

function hora(fecha) {
  return new Date(fecha).toLocaleTimeString("es-ES", { hour: "2-digit", minute: "2-digit" });
}

function horaConSegundos(fecha) {
  return new Date(fecha).toLocaleTimeString("es-ES");
}

// "hace 5 s", "hace 3 min", "hace 1 h 10 min"
function haceCuanto(fecha) {
  const segundos = Math.round((Date.now() - new Date(fecha).getTime()) / 1000);
  if (segundos < 60) return "hace " + Math.max(segundos, 0) + " s";
  const minutos = Math.floor(segundos / 60);
  if (minutos < 60) return "hace " + minutos + " min";
  return "hace " + Math.floor(minutos / 60) + " h " + (minutos % 60) + " min";
}

// Un punto por cada pulsacion
function puntos(n) {
  return "●".repeat(n);
}

// Nombre del alumno de cada pulsera. Como dice la PL1, la relacion pulsera-alumno
// solo se guarda en el ordenador del profesor (en el navegador, localStorage):
// no se envia ni a la pulsera ni al servidor.
function leerNombres() {
  try {
    return JSON.parse(localStorage.getItem("tapkids_nombres")) || {};
  } catch (e) {
    return {};
  }
}

function guardarNombre(banda, nombre) {
  const nombres = leerNombres();
  if (nombre.trim() === "") delete nombres[banda];
  else nombres[banda] = nombre.trim();
  try {
    localStorage.setItem("tapkids_nombres", JSON.stringify(nombres));
  } catch (e) {
    alert("No se pudo guardar el nombre en este navegador.");
  }
}

// "Lucía (b01)" si tiene nombre, o "Pulsera b01" si no
function nombrePulsera(banda) {
  const nombre = leerNombres()[banda];
  return nombre ? nombre + " (" + banda + ")" : "Pulsera " + banda;
}

// Evita que un nombre escrito por el profesor rompa el HTML
function escaparHtml(texto) {
  return String(texto).replace(/[&<>"']/g, c =>
    ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}
