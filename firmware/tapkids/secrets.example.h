// =============================================================================
// PLANTILLA de secrets.h  (este archivo SI se sube a GitHub, sin datos reales)
//
// Uso: copia este archivo en la misma carpeta con el nombre  secrets.h
//      y rellena los valores. secrets.h esta en .gitignore: NO se sube.
// =============================================================================
#pragma once

// -----------------------------------------------------------------------------
// OPCION A: placa real conectada a TU broker (Docker en tu PC)
// -----------------------------------------------------------------------------
// Wi-Fi de 2,4 GHz en la que esten la placa Y tu PC (por ejemplo, la zona
// Wi-Fi del movil). eduroam NO sirve.
#define WIFI_SSID  "NOMBRE_DE_LA_RED"
#define WIFI_PASS  "CONTRASENA_DE_LA_RED"

// IP de tu PC en esa red: en PowerShell ejecuta  ipconfig  y mira
// "Direccion IPv4" del adaptador Wi-Fi (por ejemplo 192.168.1.35)
#define MQTT_HOST  "192.168.1.35"
#define MQTT_PORT  1883
#define MQTT_USER  "b01"
#define MQTT_PASS  "CONTRASENA_DE_b01"   // la acordada en el grupo (passwd del broker)

// -----------------------------------------------------------------------------
// OPCION B: simulador Wokwi -> broker publico de pruebas (sin usuario)
// (Wokwi no puede llegar a tu PC; usa un broker publico solo para probar)
// -----------------------------------------------------------------------------
// #define WIFI_SSID  "Wokwi-GUEST"
// #define WIFI_PASS  ""
// #define MQTT_HOST  "test.mosquitto.org"
// #define MQTT_PORT  1883
// #define MQTT_USER  ""
// #define MQTT_PASS  ""
