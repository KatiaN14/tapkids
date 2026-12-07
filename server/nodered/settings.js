/**
 * TapKids - Configuracion de Node-RED
 *
 * - El editor de flujos esta en   http://localhost:1880/admin
 * - La web (carpeta web/) se sirve en   http://localhost:1880/
 * - La API para la web esta en   http://localhost:1880/api/...
 * - Los datos en directo van por WebSocket en   ws://localhost:1880/ws/live
 *
 * Las contrasenas NO estan aqui ni en los flujos: llegan como variables de
 * entorno desde docker-compose.yml (que las lee de server/.env).
 */
const path = require("path");

// El driver de MongoDB se instala en la imagen (ver Dockerfile)
const mongodb = require(require.resolve("mongodb", {
  paths: ["/usr/src/node-red", __dirname, process.cwd()]
}));

// Un unico cliente compartido por todos los nodos "function".
// Se conecta solo en la primera consulta y se reconecta si Mongo se reinicia.
const mongoUrl = process.env.MONGO_URL || "mongodb://localhost:27017/tapkids";
const mongoClient = new mongodb.MongoClient(mongoUrl, { serverSelectionTimeoutMS: 5000 });

module.exports = {
  flowFile: "flows.json",
  flowFilePretty: true,          // flows.json legible (mejor para git)
  credentialSecret: false,       // flows_cred.json solo contiene ${VARIABLES}, no secretos

  uiPort: process.env.PORT || 1880,
  httpAdminRoot: "/admin",       // editor
  httpNodeRoot: "/",             // API (nodos http in)
  httpStatic: process.env.WEB_DIR || "/web",   // la web del proyecto

  // Disponible en los nodos function como global.get("db") / global.get("ObjectId")
  functionGlobalContext: {
    db: mongoClient.db("tapkids"),
    ObjectId: mongodb.ObjectId
  },

  logging: { console: { level: "info", metrics: false, audit: false } },
  editorTheme: { projects: { enabled: false }, tours: false },
  diagnostics: { enabled: false }
};
