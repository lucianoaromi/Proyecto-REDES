// =============================
//  LINEAS IMPORTANTES:
// =============================
// const float UMBRAL_LED = 38.0;  // (umbral temperatura API)
// const unsigned long WEATHER_INTERVAL = 30000UL; // (30 segundos) °°°°°°°°°°° 10UL * 60UL * 1000UL // (10 min)

// const float UMBRAL_PRECIP_ACTUAL = 0.5f; // Umbral de precipitación más estricto (mm)

// const unsigned long RAIN_BURST_DURATION  = 60UL * 1000UL;  // Duración de la ráfaga: 60 s

// °°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°

#include <ESP8266WiFi.h>
#include <WiFiClientSecure.h>
#include <ESP8266HTTPClient.h>
#include <DHT.h>
#include <Ticker.h>
#include <time.h>
#include <coredecls.h>
#include <FS.h>
#include <algorithm>
#include "csv_spiffs.h"
#include <math.h>
#include "secrets.h"
#include "csv_clear_auth.h"
#include "http_request_reader.h"
#include "tls_certificates.h"
#include "weather_json.h"
#include "weather_observation.h"
#include "wifi_provisioning.h"
#include "http_timing_diagnostics.h"
#include "led_api_control.h"
#include "weather_buzzer.h"
// CONNECTIVITY_ALERT_BEGIN
#include "connectivity_monitor.h"
#include "connectivity_probe.h"
ConnectivityProbe connectivityProbe;
ConnectivityMonitor<ConnectivityProbe> connectivity(connectivityProbe);
Ticker connectivityTicker;
// CONNECTIVITY_ALERT_END
// HTTP_CLIENTS_BEGIN
#include "http_active_clients.h"
#include "csv_weather_format.h"
#include "rain_detection.h"
#include "local_average.h"
LocalAverage localAverage;
HttpActiveClients httpClients;
// HTTP_CLIENTS_END

// Diagnostico temporal: cambiar a 0 para compilar sin trazas de conexion.
#define DIAGNOSTICO_CONEXIONES 1

// =============================
// Brillo del LED de lluvia (Core 3.1.2: 0 = apagado, 255 = máximo)
// =============================
const uint16_t BRILLO_LLUVIA = 32; // ~12,5 % del PWM 0..255; igual al brillo manual probado.
const uint16_t BRILLO_LLUVIA_MANUAL = 32; // Core 3.1.2: PWM 0..255 (~12,5%).


// =============================
// CONSTANTES PARA REGULAR TEMPERATURA Y HUMEDAD
// =============================
const float OFFSET_TEMP    = 0;  // en °C, ajustar para igualar al otro sensor
const float OFFSET_HUM     = -12.8;  // en %, ajustar para igualar al otro sensor


// =============================
// CONTANTES PARA PROBAR LED DE LLUVIA
// =============================
const bool MODO_PRUEBA_LLUVIA = false;   // <-- true para forzar lluvia


// =============================
// PATRÓN LED LLUVIA:
// - Si hay PRONÓSTICO de lluvia (lluviaPronosticoApi == true):
//     * Cada 5 minutos se abre una ventana de 60 s
//     * Dentro de esos 60 s parpadea cada 500 ms (ON/OFF)
// =============================
const unsigned long RAIN_BLINK_INTERVAL  = 500UL;              // Parpadeo interno: 500 ms
const unsigned long RAIN_BURST_DURATION  = 60UL * 1000UL;      // Duración de la ráfaga: 60 s
const unsigned long RAIN_BURST_PERIOD    = 5UL * 60UL * 1000UL;// Cada 5 min se inicia una ráfaga


// =============================
// CONFIG WIFI
// =============================
// Credenciales cargadas desde secrets.h (archivo local ignorado por Git)

// =============================
// CONFIG DHT22
// =============================
#define SENSOR D5
#define DHTTYPE DHT22
DHT dht(SENSOR, DHTTYPE);

// Declaraciones adelantadas de funciones de control de LED de lluvia
void actualizarLedsClima(unsigned long ahora);
void actualizarPatronLluvia();

// Variables globales (ultima lectura valida con offsets)
float TEMPERATURA = 0;
float HUMEDAD     = 0;

// Variables filtradas (suavizadas)
float tempFiltrada = NAN;
float humFiltrada  = NAN;
const float ALPHA_FILTRO = 0.5;   // 0.1 = más suave, 0.5 = más rápido

float tempMax = -100, tempMin = 200;
float humMax  = 0,    humMin  = 100;

unsigned long lastRead = 0;

// =============================
// INTERVALOS DE TIEMPO
// =============================
const unsigned long READ_INTERVAL_MS      = 2500UL;   // 2,5 segundos (DHT: minimo 2 s)
const unsigned long HIST_MINUTE_INTERVAL  = 60000UL;  // 1 minuto
const unsigned long CSV_SAVE_INTERVAL_MS  = 300000UL; // 5 minutos

// =============================
// HISTORIAL 1 HORA (60 puntos)
// =============================
const int HOUR_POINTS = 60;
float histTemp[HOUR_POINTS];
float histHum[HOUR_POINTS];
int   histCount = 0;  // cantidad de muestras válidas
int   histIndex = 0;  // índice circular

struct MinutoHistorico {
  uint32_t inicio = 0;
  float sumaT = 0, sumaH = 0;
  uint16_t muestras = 0;

  void reiniciar(uint32_t ahora) {
    inicio = ahora;
    sumaT = sumaH = 0;
    muestras = 0;
  }

  bool agregar(uint32_t ahora, float t, float h, float &mediaT, float &mediaH) {
    sumaT += t;
    sumaH += h;
    ++muestras;
    if (uint32_t(ahora - inicio) < HIST_MINUTE_INTERVAL) return false;
    mediaT = sumaT / muestras;
    mediaH = sumaH / muestras;
    reiniciar(inicio + HIST_MINUTE_INTERVAL);
    return true;
  }
};

// SNTP puede habilitar el CSV en mitad de un minuto ya iniciado por la gráfica.
MinutoHistorico minutoGrafica, minutoCsv;
bool intervaloCsvActivo = false;
float csvTempSum = 0;
float csvHumSum  = 0;
uint16_t csvCount = 0;

// =============================
// LED + WeatherAPI
// =============================
const uint8_t LED_API  = D6;  // LED temp API
const uint8_t LED_RAIN = D7;  // LED lluvia API
void cambiarControlLluvia(bool manual, bool on);
bool estadoLedLluvia();
LedApiControl ledApi(LED_API, cambiarControlLluvia, estadoLedLluvia);

float tempApi   = NAN;   // última temperatura desde la API
float humApi    = NAN;
// Contexto de la ultima respuesta valida, exclusivamente informativo.
float precipApi = NAN;
int conditionCodeApi = 0;
RainCriterion rainCriterionApi = RainCriterion::None;
time_t weatherLastSuccessTime = 0;
uint32_t weatherObservedAt = 0;
WeatherObservation::State estadoObservacion = WeatherObservation::State::Unverified;
bool weatherQueryError = false;
unsigned long weatherLastSuccessMillis = 0;
bool weatherLastAttemptOk = false;
RainForecast pronosticoApi;
RainForecastState estadoPronosticoApi = RainForecastState::Unavailable;
bool  lluviaApi = false; // lluvia AHORA (estado actual)
bool  lluviaPronosticoApi = false; // lluvia PRONOSTICADA (próximas horas)
bool  rainWindowActive = false;     // indica si estamos dentro de la ráfaga de parpadeo
bool  rainPatternEnabled = false;    // indica si el patrón de pronóstico está habilitado

// Tickers para patrón de lluvia
Ticker rainBlinkTicker;      // parpadeo cada 500 ms durante la ventana
Ticker rainWindowEndTicker;  // fin de ventana (60 s)
Ticker rainBurstTicker;      // programa la próxima ventana (cada 5 min)

// Estado para el patrón de ráfagas de lluvia
unsigned long lastRainBurst   = 0;   // Cuándo empezó la última ráfaga de 30 s
unsigned long lastBlinkToggle = 0;   // Último cambio ON/OFF dentro de la ráfaga
bool          rainLedState    = false;

unsigned long lastWeatherCheck = 0;
const unsigned long WEATHER_INTERVAL = 10UL * 60UL * 1000UL; // cada 10 minutos

// WEATHER_API_KEY se carga desde secrets.h
const char* WEATHER_CITY    = "Corrientes,Argentina";


// =============================
// TELEGRAM CONFIG
// =============================
// TELEGRAM_TOKEN y CHAT_ID se cargan desde secrets.h

const float ALERTA_TEMP = 35.0;              // UMBRAL DE ALERTA
unsigned long lastAlert = 0;                 // tiempo del último aviso
const unsigned long ALERT_INTERVAL = 300000; // 5 MINUTOS

WiFiServer server(80);
WifiProvisioning wifiProvisioning;
bool serviciosRedIniciados = false;
// Diagnostico temporal: eventos STA sin SSID, claves ni otros datos sensibles.
WiFiEventHandler wifiAsociadaDiag;
WiFiEventHandler wifiDesconectadaDiag;
WiFiEventHandler wifiIpv4Diag;
WiFiEventHandler wifiDhcpDiag;

constexpr bool BUZZER_ENABLED = true;
constexpr uint8_t BUZZER_PIN = D8; // GPIO15, debe estar en LOW durante el arranque.
constexpr unsigned int BUZZER_FREQUENCY_HZ = 3000;
constexpr uint16_t BUZZER_DURATION_MS = 150;
constexpr uint16_t BUZZER_GAP_MS = 180;
static_assert(BUZZER_FREQUENCY_HZ > 0 && BUZZER_FREQUENCY_HZ <= 20000, "Frecuencia fuera del rango de tone()");
static_assert(BUZZER_DURATION_MS > 0 && BUZZER_DURATION_MS <= 10000, "Duracion fuera del rango seguro de tone()");
WeatherBuzzer weatherBuzzer(BUZZER_ENABLED, BUZZER_PIN, BUZZER_FREQUENCY_HZ,
                            BUZZER_DURATION_MS, BUZZER_GAP_MS);

// Con cola HTTP, conceder un turno externo tras un periodo de polling de /data.
constexpr uint32_t EXTERNAL_MAX_HTTP_WAIT_MS = 2000;
const unsigned long EXTERNAL_RETRY_MS = 30000UL;
const uint16_t EXTERNAL_IO_TIMEOUT_MS = 5000;
const time_t MIN_TLS_TIME = 1704067200; // 01/01/2024 UTC: control de plausibilidad
bool horaSincronizada = false;
bool avisoInicioPendiente = true;
bool climaInicialPendiente = true;
String alertaPendiente;
bool intentoTelegramRealizado = false;
bool intentoWeatherRealizado = false;
unsigned long ultimoIntentoTelegram = 0;
unsigned long ultimoIntentoWeather = 0;
unsigned long ultimoIntentoWifi = 0;

time_t horaSincronizadaActual() {
  if (!horaSincronizada) return 0;
  const time_t instante = time(nullptr);
  return instante >= MIN_TLS_TIME ? instante : 0;
}

bool horaValidaParaTLS() {
  return horaSincronizadaActual() != 0;
}

bool puedeIniciarTLS() {
  if (!serviciosRedIniciados || wifiProvisioning.portalActive()) return false;
  if (WiFi.status() != WL_CONNECTED || !horaValidaParaTLS()) return false;
  // RX de 16 KiB evita depender de MFLN. Reservar margen para TLS y las estructuras JSON.
  return ESP.getFreeHeap() >= 35000 && ESP.getMaxFreeBlockSize() >= 17000;
}

void configurarTLS(WiFiClientSecure &client, const BearSSL::X509List &ca) {
  client.setTrustAnchors(&ca);
  client.setSSLVersion(BR_TLS12, BR_TLS12);
  client.setX509Time(time(nullptr));
  client.setTimeout(EXTERNAL_IO_TIMEOUT_MS);
  client.setBufferSizes(16384, 512);
}

#include "connection_diagnostics.h"
#include "reset_diagnostics.h"
ResetDiagnostics resetDiagnostics;

// =============================
// LOG EN SPIFFS (HASTA ~1 MES)
// =============================
// El archivo anterior permanece sin modificar durante la actualizacion.
const char* LEGACY_LOG_FILE = "/historial.csv";
const char* LOG_FILE = "/historial_clima.csv";
const char* LOG_TEMP_FILE = "/historial_clima.tmp";
const char* LOG_BACKUP_FILE = "/historial_clima.bak";
bool csvReady = false;
bool csvReadable = false;
WeatherCsv::StorageState csvStorageState = WeatherCsv::StorageState::Unconfirmed;
char primeraFechaLegacy[11] = "";
char ultimaFechaLegacy[11] = "";
const unsigned long MAX_LOG_LINES = 8640UL; // 24 × 60 / 5 * 30
bool spiffsOk = false;
unsigned long logLines = 0;
char primeraFechaCSV[11] = "";
char ultimaFechaCSV[11] = "";

void reiniciarFechasCSV() {
  primeraFechaCSV[0] = '\0';
  ultimaFechaCSV[0] = '\0';
}

void registrarFechaCSV(const String &linea) {
  if (linea.length() <= 5) return;
  if (primeraFechaCSV[0] == '\0') {
    linea.toCharArray(primeraFechaCSV, sizeof(primeraFechaCSV));
  }
  linea.toCharArray(ultimaFechaCSV, sizeof(ultimaFechaCSV));
}

// =============================
// HORA NTP (ARGENTINA GMT-3)
// =============================
String obtenerFechaHora(time_t now) {
  struct tm* timeinfo = localtime(&now);
  if (!timeinfo) return "Sin hora";

  char buffer[32];
  sprintf(buffer, "%02d/%02d/%04d %02d:%02d:%02d",
          timeinfo->tm_mday,
          timeinfo->tm_mon + 1,
          timeinfo->tm_year + 1900,
          timeinfo->tm_hour,
          timeinfo->tm_min,
          timeinfo->tm_sec);
  return String(buffer);
}

String obtenerFechaHora() {
  return obtenerFechaHora(time(nullptr));
}

//-------------------------------------------------------------------------------------------------

// =============================
// ENCODER URL PARA TELEGRAM
// =============================
String urlEncode(const String &text) {
  String encoded = "";
  char c;
  char buf[4];

  for (int i = 0; i < text.length(); i++) {
    c = text.charAt(i);
    if (('a' <= c && c <= 'z') ||
        ('A' <= c && c <= 'Z') ||
        ('0' <= c && c <= '9')) {
      encoded += c;
    } else {
      sprintf(buf, "%%%02X", (unsigned char)c);
      encoded += buf;
    }
  }
  return encoded;
}

//-------------------------------------------------------------------------------------------------

// =============================
// ENVIAR MENSAJE TELEGRAM
// =============================
bool enviarTelegram(const String &mensaje) {
  DIAG_MEMORIA(ServicioDiag::Telegram);
  if (!puedeIniciarTLS()) {
    DIAG_APLAZAMIENTO_TLS(ServicioDiag::Telegram);
    return false;
  }
  DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Habilitada,
              F("HABILITADA"), F("WiFi, hora y memoria aptos"));
  // La CA debe vivir tanto como el cliente que la utiliza.
  BearSSL::X509List ca(TELEGRAM_ROOT_CA);
  WiFiClientSecure client;
  configurarTLS(client, ca);

  Serial.println(F("📡 Conectando a Telegram..."));

  unsigned long inicioConexion = millis();
  DIAG_MARCAR_INTENTO_TG();
  DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Intento,
              F("INTENTO"), F("DNS/TCP/TLS iniciado"));
  if (!client.connect("api.telegram.org", 443)) {
    DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::ErrorConexion,
                F("ERROR_CONEXION"), F("DNS/TCP/TLS fallido"));
    Serial.printf_P(PSTR("[Telegram] Conexion TLS rechazada/fallida (codigo %d).\n"),
                  client.getLastSSLError());
    return false;
  }
  DIAG_TLS_CONECTADA(ServicioDiag::Telegram, inicioConexion);
  // CONNECTIVITY_ALERT_BEGIN
  connectivity.externalSuccess(millis());
  // CONNECTIVITY_ALERT_END

  String url = "/bot" + TELEGRAM_TOKEN +
               "/sendMessage?chat_id=" + CHAT_ID +
               "&text=" + urlEncode(mensaje);

  client.print(
    String("GET ") + url + " HTTP/1.1\r\n" +
    "Host: api.telegram.org\r\n" +
    "User-Agent: ESP8266\r\n" +
    "Connection: close\r\n\r\n"
  );

  Serial.println(F("📨 Enviando mensaje a Telegram..."));

  // Limitar longitud y tiempo total; no registrar respuestas remotas con posibles secretos.
  String line;
  unsigned long inicioRespuesta = millis();
  while (millis() - inicioRespuesta < EXTERNAL_IO_TIMEOUT_MS && line.length() < 96) {
    if (client.available()) {
      char c = client.read();
      if (c == '\n') break;
      line += c;
    } else if (!client.connected()) {
      break;
    }
    delay(1);
  }
  bool enviado = line.startsWith("HTTP/1.1 200");
  if (enviado) {
    DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Exito,
                F("EXITO"), F("respuesta HTTP 200"));
    Serial.println(F("[Telegram] Respuesta HTTP 200 recibida."));
  } else {
    DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::ErrorRespuesta,
                F("ERROR_RESPUESTA"), F("sin confirmacion HTTP 200"));
    Serial.println(F("[Telegram] Sin confirmacion HTTP 200; se reintentara."));
  }

  client.stop();
  return enviado;
}

// =============================
// FILTRO EXPONENCIAL SUAVIZADO
// =============================
void actualizarFiltro() {
  if (isnan(tempFiltrada) || isnan(humFiltrada)) {
    tempFiltrada = TEMPERATURA;
    humFiltrada  = HUMEDAD;
  } else {
    tempFiltrada = ALPHA_FILTRO * TEMPERATURA + (1.0 - ALPHA_FILTRO) * tempFiltrada;
    humFiltrada  = ALPHA_FILTRO * HUMEDAD     + (1.0 - ALPHA_FILTRO) * humFiltrada;
  }
}

//-------------------------------------------------------------------------------------------------

// =============================
// LECTURA DEL DHT22
// =============================
bool leerDHT() {
  // DHT conserva la trama durante 2 s: ambos valores pertenecen a una sola lectura.
  const float t = dht.readTemperature();
  const float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) return false;

  TEMPERATURA = t;
  HUMEDAD     = h;

  TEMPERATURA += OFFSET_TEMP;
  HUMEDAD     += OFFSET_HUM;

  if (HUMEDAD < 0)   HUMEDAD = 0;
  if (HUMEDAD > 100) HUMEDAD = 100;

  actualizarFiltro();

  float tUso = isnan(tempFiltrada) ? TEMPERATURA : tempFiltrada;
  float hUso = isnan(humFiltrada)  ? HUMEDAD     : humFiltrada;

  if (tUso > tempMax) tempMax = tUso;
  if (tUso < tempMin) tempMin = tUso;

  if (hUso > humMax) humMax = hUso;
  if (hUso < humMin) humMin = hUso;

  return true;
}

//-------------------------------------------------------------------------------------------------

// =============================
// INICIALIZAR LOG EN SPIFFS
// =============================
bool escribirCabeceraVaciaCSV(const char *path) {
  const auto entry = CsvSpiffs::inspect(path);
  if (entry.state != CsvSpiffs::State::Present || entry.bytes != 0) return false;
  File f = SPIFFS.open(path, "r+");
  // Un fstat fallido en el Core deja tanto el nombre como el tamaño a cero.
  if (!f || !f.name() || strcmp(f.name(), path) != 0 || f.size() != 0) return false;
  // El descriptor obtiene el final real independientemente del tamaño de stat.
  if (!f.seek(0, SeekEnd) || f.position() != 0) return false;
  const size_t expected = strlen(WeatherCsv::HEADER) + 2;
  const bool ok = f.println(WeatherCsv::HEADER) == expected && f.getWriteError() == 0;
  f.flush();
  const bool flushed = f.getWriteError() == 0;
  f.close();
  return ok && flushed;
}

bool crearCabeceraCSV(const char *path) {
  return CsvSpiffs::createExclusive(path) && escribirCabeceraVaciaCSV(path);
}

bool cabeceraNuevaValida(const char *path) {
  // El reemplazo que prepara rotarCSV consta exactamente de la cabecera y CRLF.
  const size_t expected = sizeof(WeatherCsv::HEADER) - 1 + 2;
  const auto entry = CsvSpiffs::inspect(path);
  if (entry.state != CsvSpiffs::State::Present || entry.bytes != expected) return false;
  File f = SPIFFS.open(path, "r");
  if (!f || f.size() != expected) return false;
  for (const char *p = WeatherCsv::HEADER; *p; ++p) {
    if (f.read() != *p) return false;
  }
  return f.read() == '\r' && f.read() == '\n' && f.position() == expected && f.read() < 0;
}

bool prepararRotacionCSV() {
  // Preparar y verificar el reemplazo antes de apartar el archivo lleno.
  if (CsvSpiffs::inspect(LOG_BACKUP_FILE).state != CsvSpiffs::State::Missing ||
      !crearCabeceraCSV(LOG_TEMP_FILE) ||
      !cabeceraNuevaValida(LOG_TEMP_FILE)) return false;
  if (!SPIFFS.rename(LOG_FILE, LOG_BACKUP_FILE)) return false;
  if (!SPIFFS.rename(LOG_TEMP_FILE, LOG_FILE)) {
    SPIFFS.rename(LOG_BACKUP_FILE, LOG_FILE);
    return false;
  }
  return cabeceraNuevaValida(LOG_FILE);
}

bool finalizarRotacionCSV() {
  if (!SPIFFS.remove(LOG_BACKUP_FILE)) return false;
  logLines = 0;
  memcpy(primeraFechaCSV, primeraFechaLegacy, sizeof(primeraFechaCSV));
  memcpy(ultimaFechaCSV, ultimaFechaLegacy, sizeof(ultimaFechaCSV));
  return true;
}

bool rotarCSV() {
  return prepararRotacionCSV() && finalizarRotacionCSV();
}

// El mismo análisis sirve al arranque y antes de emitir las cabeceras HTTP.
bool resumirCSV(const char *path, CsvSpiffs::Entry entry, bool legacy, File &f, WeatherCsv::Summary &s) {
  using WeatherCsv::Status;
  if (entry.state == CsvSpiffs::State::Missing) return true;
  s.status = Status::ReadError;
  if (entry.state == CsvSpiffs::State::Present) {
    f = SPIFFS.open(path, "r");
    if (f && f.name() && strcmp(f.name(), path) == 0 && f.size() == entry.bytes &&
        f.seek(0, SeekEnd) && f.position() == entry.bytes && f.seek(0, SeekSet)) {
      s.status = WeatherCsv::scan(f, entry.bytes, legacy, s, [](const char *, size_t, bool) { return true; });
    }
  }
  switch (s.status) {
    case Status::BadHeader: Serial.printf_P(PSTR("[CSV] Cabecera incorrecta en %s.\n"), path); return false;
    case Status::BadRow: Serial.printf_P(PSTR("[CSV] Fila invalida en %s.\n"), path); return false;
    case Status::ReadError: Serial.printf_P(PSTR("[CSV] Error de lectura o metadatos en %s.\n"), path); return false;
    default: return true;
  }
}

void aplicarResumenCSV(const WeatherCsv::Summary &legacy, const WeatherCsv::Summary &active) {
  memcpy(primeraFechaLegacy, legacy.first, sizeof(primeraFechaLegacy));
  memcpy(ultimaFechaLegacy, legacy.last, sizeof(ultimaFechaLegacy));
  memcpy(primeraFechaCSV, legacy.rows ? legacy.first : active.first, sizeof(primeraFechaCSV));
  memcpy(ultimaFechaCSV, active.rows ? active.last : legacy.last, sizeof(ultimaFechaCSV));
  logLines = active.rows;
}

bool prepararHistorialCSV() {
  using CsvSpiffs::State;
  const auto legacy = CsvSpiffs::inspect(LEGACY_LOG_FILE);
  const auto active = CsvSpiffs::inspect(LOG_FILE);
  const auto backup = CsvSpiffs::inspect(LOG_BACKUP_FILE);
  const auto temp = CsvSpiffs::inspect(LOG_TEMP_FILE);
  if (legacy.state == State::Error || active.state == State::Error ||
      backup.state == State::Error || temp.state == State::Error) return false;
  if (backup.state == State::Present && active.state == State::Present) {
    Serial.println(F("[CSV] Activo y respaldo presentes; revisar ambos antes de continuar."));
    return false;
  }
  if (temp.state == State::Present && !cabeceraNuevaValida(LOG_TEMP_FILE)) return false;
  WeatherCsv::Summary anterior, actual;
  File f;
  if (!resumirCSV(LEGACY_LOG_FILE, legacy, true, f, anterior)) return false;
  f.close();
  const bool restaurar = backup.state == State::Present;
  if (!resumirCSV(restaurar ? LOG_BACKUP_FILE : LOG_FILE, restaurar ? backup : active, false, f, actual)) return false;
  f.close();
  if (anterior.status == WeatherCsv::Status::Tail || actual.status == WeatherCsv::Status::Tail) {
    if (!restaurar && temp.state == State::Missing && WeatherCsv::recoverable(anterior, actual)) {
      aplicarResumenCSV(anterior, actual);
      csvReadable = true;
      Serial.println(F("[CSV] Ultima fila incompleta; /csv parcial, registro suspendido."));
    } else Serial.println(F("[CSV] Cola sin prefijo recuperable o rotacion ambigua."));
    return false;
  }
  aplicarResumenCSV(anterior, actual);
  if (restaurar) {
    if (actual.status != WeatherCsv::Status::Valid || !SPIFFS.rename(LOG_BACKUP_FILE, LOG_FILE)) return false;
  } else if (active.state == State::Missing || actual.status == WeatherCsv::Status::Empty) {
    if (temp.state == State::Present) return false;
    const bool created = active.state == State::Missing ? crearCabeceraCSV(LOG_FILE) :
                                                         escribirCabeceraVaciaCSV(LOG_FILE);
    return created && cabeceraNuevaValida(LOG_FILE);
  }
  return temp.state == State::Missing || SPIFFS.remove(LOG_TEMP_FILE);
}

void iniciarLog() {
  reiniciarFechasCSV();
  logLines = 0;
  csvReadable = false;
  csvReady = prepararHistorialCSV();
  csvReadable = csvReadable || csvReady;
  if (!csvReadable) {
    reiniciarFechasCSV();
    logLines = 0;
  }
  Serial.printf_P(PSTR("[CSV] registros nuevos=%lu, almacenamiento=%s\n"), logLines,
                csvReady ? "listo" : (csvReadable ? "solo lectura parcial" : "no disponible; archivos conservados"));
}

//-------------------------------------------------------------------------------------------------

// =============================
// AGREGAR REGISTRO AL LOG
// =============================
bool verificarFilaCSV(size_t inicio, const char *fila, size_t longitud) {
  File lectura = SPIFFS.open(LOG_FILE, "r");
  if (!lectura) return false;
  const size_t fin = lectura.size();
  if (fin < inicio || fin - inicio != longitud || !lectura.seek(inicio, SeekSet)) return false;

  uint8_t bloque[32];
  size_t comparados = 0;
  while (comparados < longitud) {
    const size_t cantidad = std::min(sizeof(bloque), longitud - comparados);
    if (lectura.read(bloque, cantidad) != static_cast<int>(cantidad) ||
        memcmp(bloque, fila + comparados, cantidad) != 0) return false;
    comparados += cantidad;
  }
  // Se comparó también el CRLF. Comprobar el final con el descriptor reabierto.
  return lectura.position() == fin && lectura.read() < 0;
}

// Solo diagnóstico en RAM. No habilita escrituras ni modifica la política CSV.
void informarAlmacenamientoCSV(WeatherCsv::StorageState estado, size_t disponibles, size_t requeridos) {
  using WeatherCsv::StorageState;
  if (estado == csvStorageState) return;
  if (estado == StorageState::InfoError) {
    Serial.println(F("[CSV] Error al consultar SPIFFS o informacion incoherente; muestra omitida."));
  } else {
    if (estado == StorageState::LowSpace) {
      Serial.println(F("[CSV] Espacio insuficiente; muestra omitida, archivos conservados."));
    } else if (csvStorageState == StorageState::Unconfirmed) {
      Serial.println(F("[CSV] Registro normal; fila confirmada."));
    } else {
      Serial.println(F("[CSV] Registro reanudado; fila confirmada."));
    }
    Serial.printf_P(PSTR("[CSV] Espacio previo disponible=%lu B; requerido=%lu B (fila + bloque).\n"),
                  static_cast<unsigned long>(disponibles), static_cast<unsigned long>(requeridos));
  }
  csvStorageState = estado;
}

void agregarRegistroLog(const String &fechaHora, float t, float h) {
  if (!spiffsOk || !csvReady) return;
  // Al arrancar solo se recuperan datos. Si se restauró un archivo lleno,
  // la rotación normal se reanuda al llegar la próxima muestra válida.
  char row[WeatherCsv::ROW_SIZE];
  const size_t length = WeatherCsv::row(row, sizeof(row), fechaHora.c_str(), t, h,
                                       tempApi, humApi, weatherLastSuccessTime);
  if (!length) return;
  FSInfo info;
  if (!SPIFFS.info(info) || info.usedBytes > info.totalBytes) {
    informarAlmacenamientoCSV(WeatherCsv::StorageState::InfoError, 0, 0);
    return;
  }
  const size_t disponibles = info.totalBytes - info.usedBytes;
  const size_t requeridos = length + info.blockSize;
  if (disponibles < requeridos) {
    informarAlmacenamientoCSV(WeatherCsv::StorageState::LowSpace, disponibles, requeridos);
    return;
  }
  const bool llenoAlArrancar = logLines >= MAX_LOG_LINES;
  if (llenoAlArrancar) {
    // Mantener el historial anterior en .bak hasta confirmar la primera fila nueva.
    csvReady = false;
    if (!prepararRotacionCSV()) {
      Serial.println(F("[CSV] No se pudo preparar la rotacion; registro suspendido."));
      return;
    }
    csvReadable = false;
  }
  File f = SPIFFS.open(LOG_FILE, "r+"); // Solo un activo existente; escribir desde el final comprobado.
  if (!f) {
    Serial.println(F("No se pudo abrir log para escribir."));
    return;
  }
  const size_t inicio = f.size();
  if (inicio < sizeof(WeatherCsv::HEADER) || !f.seek(0, SeekEnd) || f.position() != inicio) {
    csvReady = csvReadable = false;
    Serial.println(F("[CSV] No se pudo comprobar el final del historial; registro suspendido."));
    return;
  }
  const size_t bytesEscritos = f.write(reinterpret_cast<const uint8_t *>(row), length);
  f.flush();
  const bool escrito = bytesEscritos == length && f.getWriteError() == 0;
  f.close();
  if (!escrito || !verificarFilaCSV(inicio, row, length)) {
    csvReady = false;
    csvReadable = false;
    Serial.println(escrito ? F("[CSV] Fallo al verificar la fila tras el cierre; registro suspendido.")
                           : F("[CSV] Escritura incompleta o fallida; registro suspendido."));
    return;
  }
  if (llenoAlArrancar) {
    if (!finalizarRotacionCSV()) {
      Serial.println(F("[CSV] No se pudo finalizar la rotacion; revisar el respaldo."));
      return;
    }
    csvReady = csvReadable = true;
  }
  ++logLines;
  registrarFechaCSV(fechaHora);
  if (logLines >= MAX_LOG_LINES) {
    Serial.println(F("[CSV] limite del archivo nuevo alcanzado; rotando solo ese archivo."));
    csvReady = rotarCSV();
  }
  if (csvReady) informarAlmacenamientoCSV(WeatherCsv::StorageState::Normal, disponibles, requeridos);
}

//-------------------------------------------------------------------------------------------------

// =============================
// GUARDAR MUESTRA EN HISTORIAL
// =============================
void actualizarHistorial(float t, float h, uint32_t ahora, time_t horaMuestra) {
  float mediaT, mediaH;
  if (minutoGrafica.agregar(ahora, t, h, mediaT, mediaH)) {
    histTemp[histIndex] = mediaT;
    histHum[histIndex] = mediaH;
    histIndex = (histIndex + 1) % HOUR_POINTS;
    if (histCount < HOUR_POINTS) ++histCount;
  }

  if (!horaMuestra) return;
  if (!intervaloCsvActivo) {
    minutoCsv.reiniciar(ahora);
    csvTempSum = csvHumSum = 0;
    csvCount = 0;
    intervaloCsvActivo = true;
  }
  if (!minutoCsv.agregar(ahora, t, h, mediaT, mediaH)) return;
  csvTempSum += mediaT;
  csvHumSum += mediaH;
  if (++csvCount == CSV_SAVE_INTERVAL_MS / HIST_MINUTE_INTERVAL) {
    const String fecha = obtenerFechaHora(horaMuestra);
    if (fecha.length() == 19) agregarRegistroLog(fecha, csvTempSum / csvCount, csvHumSum / csvCount);
    csvTempSum = csvHumSum = 0;
    csvCount = 0;
  }
}

//-------------------------------------------------------------------------------------------------

// ==========================================================
//                    CÁLCULO DE FASE LUNAR
// ==========================================================
double edadLunar() {
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);

  int d = t->tm_mday;
  int m = t->tm_mon + 1;
  int y = t->tm_year + 1900;

  if (m < 3) {
    y--;
    m += 12;
  }

  long a = y / 100;
  long b = a / 4;
  long c = 2 - a + b;
  long e = (long)(365.25 * (y + 4716));
  long f = (long)(30.6001 * (m + 1));

  long jd = c + d + e + f - 1524.5;
  double daysSinceNew = jd - 2451549.5;

  double age = fmod(daysSinceNew, 29.53058867);
  if (age < 0) age += 29.53058867;

  return age;
}

String fechaFutura(double dias) {
  time_t now = time(nullptr);
  now += (long)(dias * 86400);

  struct tm* t = localtime(&now);

  char buf[20];
  sprintf(buf, "%02d/%02d/%04d",
          t->tm_mday,
          t->tm_mon + 1,
          t->tm_year + 1900);

  return String(buf);
}

void calcularLunas(String &proximaNueva, String &proximaLlena) {
  double edad  = edadLunar();
  double ciclo = 29.53058867;

  double dn = ciclo - edad;
  double dl = 14.765 - edad;

  if (dl < 0) dl += ciclo;

  proximaNueva = fechaFutura(dn);
  proximaLlena = fechaFutura(dl);
}

int faseLunar() {
  double age  = edadLunar();
  double frac = age / 29.53058867;

  if (frac < 0.0625) return 0;
  if (frac < 0.1875) return 1;
  if (frac < 0.3125) return 2;
  if (frac < 0.4375) return 3;
  if (frac < 0.5625) return 4;
  if (frac < 0.6875) return 5;
  if (frac < 0.8125) return 6;
  if (frac < 0.9375) return 7;
  return 0;
}

String faseNombre(int f) {
  switch (f) {
    case 0: return "Luna nueva";
    case 1: return "Creciente cóncava";
    case 2: return "Cuarto creciente";
    case 3: return "Gibosa creciente";
    case 4: return "Luna llena";
    case 5: return "Gibosa menguante";
    case 6: return "Cuarto menguante";
    case 7: return "Menguante cóncava";
  }
  return "Desconocida";
}

String faseIcono(int f) {
  switch (f) {
    case 0: return "🌑";
    case 1: return "🌘";
    case 2: return "🌗";
    case 3: return "🌖";
    case 4: return "🌕";
    case 5: return "🌔";
    case 6: return "🌓";
    case 7: return "🌒";
  }
  return "🌑";
}

//-------------------------------------------------------------------------------------------------

// =============================
// -----------------------------
// Ticker callbacks para patrón de lluvia
// -----------------------------
void IRAM_ATTR toggleRainLed() {
  if (ledApi.automaticBlocked() || !rainWindowActive) return;
  rainLedState = !rainLedState;
  analogWrite(LED_RAIN, rainLedState ? BRILLO_LLUVIA : 0);
}

void stopRainWindow() {
  if (ledApi.automaticBlocked()) return;
  rainWindowActive = false;
  rainLedState = false;
  rainBlinkTicker.detach();
  analogWrite(LED_RAIN, 0);
}

void startRainWindow() {
  if (ledApi.automaticBlocked() || !rainPatternEnabled) return;
  rainWindowActive = true;
  rainLedState = false;
  analogWrite(LED_RAIN, 0);
  lastRainBurst = millis();

  rainBlinkTicker.detach();
  rainBlinkTicker.attach_ms(RAIN_BLINK_INTERVAL, toggleRainLed);

  rainWindowEndTicker.detach();
  rainWindowEndTicker.once_ms(RAIN_BURST_DURATION, stopRainWindow);
}

void disableRainPattern() {
  if (ledApi.automaticBlocked()) return;
  rainPatternEnabled = false;
  rainBurstTicker.detach();
  rainWindowEndTicker.detach();
  rainBlinkTicker.detach();
  stopRainWindow();
}

void enableRainPattern() {
  if (ledApi.automaticBlocked()) return;
  rainPatternEnabled = true;
  startRainWindow();            // arranca inmediatamente la primera ráfaga
  rainBurstTicker.detach();
  rainBurstTicker.attach_ms(RAIN_BURST_PERIOD, startRainWindow);
}

// Controla el patrón según lluvia actual / pronóstico / modo prueba
void actualizarPatronLluvia() {
  if (ledApi.automaticBlocked()) return;
  if (MODO_PRUEBA_LLUVIA) {
    disableRainPattern();
    rainLedState = true;
    analogWrite(LED_RAIN, BRILLO_LLUVIA);
    return;
  }

  // Lluvia actual: LED fijo encendido, sin parpadeo
  if (lluviaApi) {
    disableRainPattern();
    rainLedState = true;
    analogWrite(LED_RAIN, BRILLO_LLUVIA);
    return;
  }

  // Pronóstico de lluvia: patrón con ráfagas de 60 s cada 5 min
  if (lluviaPronosticoApi) {
    if (!rainPatternEnabled) {
      enableRainPattern();
    }
    return;
  }

  // Sin lluvia ni pronóstico: todo apagado
  disableRainPattern();
}

// Transiciones llamadas desde loop(), sin espera ni escritura en flash.
void cambiarControlLluvia(bool manual, bool on) {
  rainBurstTicker.detach();
  rainWindowEndTicker.detach();
  rainBlinkTicker.detach();
  rainPatternEnabled = false;
  rainWindowActive = false;
  rainLedState = false;
  if (manual) {
    rainLedState = on;
    analogWrite(LED_RAIN, on ? BRILLO_LLUVIA_MANUAL : 0);
  } else {
    actualizarPatronLluvia();
  }
}

bool estadoLedLluvia() {
  return rainLedState;
}

// CONNECTIVITY_ALERT_BEGIN
void parpadearAlertaRed() {
  ledApi.tickConnectionAlert();
}

void atenderConectividad() {
  connectivity.process(millis(), serviciosRedIniciados && !wifiProvisioning.portalActive(),
      WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0));
  static ConnectivityState previous = ConnectivityState::Starting;
  const ConnectivityState state = connectivity.state();
  if (state != previous) {
    if (state == ConnectivityState::Online) {
      if (previous == ConnectivityState::WifiLost || previous == ConnectivityState::ExternalLost)
        Serial.println(F("[RED] Conexión restablecida"));
      Serial.println(F("[RED] Internet disponible"));
    } else if (state == ConnectivityState::WifiLost) {
      Serial.println(F("[RED] Wi-Fi desconectado"));
    } else if (state == ConnectivityState::ExternalLost) {
      Serial.println(F("[RED] Sin conectividad externa"));
    }
    previous = state;
  }
  static bool active = false;
  if (connectivity.alarm() != active) {
    active = connectivity.alarm();
    if (!active) {
      connectivityTicker.detach();
      actualizarLedsClima(millis()); // Preparar las salidas antes de liberar la alerta.
    }
    ledApi.connectionAlert(active);
    if (active) connectivityTicker.attach_ms(500, parpadearAlertaRed);
  }
}
// CONNECTIVITY_ALERT_END

//-------------------------------------------------------------------------------------------------

// =============================
// WeatherAPI → temperatura + lluvia → LEDs
// =============================
struct WeatherJsonClock {
  static uint32_t now() { return millis(); }
  static void idle() { delay(1); }
};

uint32_t horaParaPronostico() {
  return horaValidaParaTLS() ? static_cast<uint32_t>(time(nullptr)) : 0;
}

void actualizarLedsClima(unsigned long ahora) {
  const time_t epoch = horaSincronizadaActual();
  estadoObservacion = WeatherObservation::classify(weatherObservedAt, epoch, MIN_TLS_TIME);
  const bool vigente = estadoObservacion == WeatherObservation::State::Current;
  ledApi.weather(vigente ? tempApi : NAN);
  lluviaApi = vigente && rainCriterionApi == RainCriterion::Measured;

  estadoPronosticoApi = RainForecastState::Unavailable;
  if (weatherLastAttemptOk && ahora - weatherLastSuccessMillis < WEATHER_INTERVAL) {
    estadoPronosticoApi = pronosticoApi.stateAt(static_cast<uint32_t>(epoch));
  }
  lluviaPronosticoApi = estadoPronosticoApi == RainForecastState::Rain;
  actualizarPatronLluvia();
}

bool actualizarClimaApi() {
  weatherLastAttemptOk = false;
  DIAG_MEMORIA(ServicioDiag::WeatherAPI);
  if (!puedeIniciarTLS()) {
    DIAG_APLAZAMIENTO_TLS(ServicioDiag::WeatherAPI);
    return false;
  }
  DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Habilitada,
              F("HABILITADA"), F("WiFi, hora y memoria aptos"));

  BearSSL::X509List ca(WEATHER_ROOT_CA);
  WiFiClientSecure client;
  configurarTLS(client, ca);
  HTTPClient http;

  {
    // Core 3.1.2 copia host y URI en begin(); liberar la URL antes de TLS.
    String url = F("https://api.weatherapi.com/v1/forecast.json?key=");
    url += WEATHER_API_KEY;
    url += F("&q=");
    url += WEATHER_CITY;
    url += F("&lang=es&aqi=no&days=2&hour_fields=time_epoch,will_it_rain,chance_of_rain,precip_mm");

    Serial.println(F("[API] Consultando WeatherAPI (forecast + current)..."));

    // IMPORTANTE: evitar chunked y problemas raros
    http.useHTTP10(true);
    http.setTimeout(EXTERNAL_IO_TIMEOUT_MS);
    http.setReuse(false);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);

    // La operación es síncrona. Cualquier salida desde aquí es un fallo hasta
    // publicar una respuesta completa. Un aplazamiento previo no cambia el resultado.
    weatherQueryError = true;
    if (!http.begin(client, url)) {
      DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::ErrorRespuesta,
                  F("ERROR_PREPARACION"), F("http.begin fallido; sin conexion"));
      Serial.println(F("[API] Error en http.begin()"));
      return false;
    }

  }

  unsigned long inicioConexion = millis();
  DIAG_MARCAR_INTENTO_WEATHER();
  DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Intento,
              F("INTENTO"), F("HTTP GET HTTPS iniciado; DNS/TCP/TLS"));
  int httpCode = http.GET();
  // CONNECTIVITY_ALERT_BEGIN
  // Cualquier respuesta HTTP recibida sobre TLS validado demuestra acceso externo.
  if (httpCode > 0) connectivity.externalSuccess(millis());
  // CONNECTIVITY_ALERT_END
  DIAG_CABECERAS_WEATHER(httpCode, inicioConexion);
  Serial.printf_P(PSTR("[API] httpCode = %d\n"), httpCode);

  if (httpCode != HTTP_CODE_OK) {
    DIAG_ESTADO(ServicioDiag::WeatherAPI,
                httpCode < 0 ? EstadoDiag::ErrorConexion : EstadoDiag::ErrorRespuesta,
                httpCode < 0 ? F("ERROR_CONEXION") : F("ERROR_RESPUESTA"),
                F("HTTP GET sin codigo 200"));
    Serial.printf_P(PSTR("[API] Error HTTP: %d\n"), httpCode);
    http.end();
    return false;
  }

  WiFiClient *stream = http.getStreamPtr();
  if (!stream) {
    DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::ErrorRespuesta,
                F("ERROR_RESPUESTA"), F("flujo HTTP no disponible"));
    http.end();
    return false;
  }

  WeatherReadings readings;
  size_t bytesRead = 0;
  // Mantener el margen para la red aunque el parser ya no reserve heap.
  const bool espacioPronostico = ESP.getFreeHeap() >= 2048;
  const uint32_t horaPronostico = espacioPronostico ? horaParaPronostico() : 0;
  WeatherJsonStatus status = readWeatherResponse<WiFiClient, WeatherJsonClock>(
      *stream, http.getSize(), 3000, readings, bytesRead, horaPronostico);
  http.end();
  Serial.printf_P(PSTR("[API] bytes procesados = %u\n"), static_cast<unsigned>(bytesRead));
  if (status != WeatherJsonStatus::Ok) {
    DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::ErrorRespuesta,
                F("ERROR_RESPUESTA"), status == WeatherJsonStatus::NoMemory ? F("memoria JSON") :
                status == WeatherJsonStatus::Timeout ? F("plazo del cuerpo agotado") :
                status == WeatherJsonStatus::IncompleteBody ? F("cuerpo HTTP incompleto o con datos extra") :
                status == WeatherJsonStatus::InvalidFields ? F("observacion invalida o incompleta") :
                F("JSON invalido o truncado"));
    Serial.printf_P(PSTR("[API] Respuesta descartada (estado JSON %u); se conserva el clima anterior.\n"),
                  static_cast<unsigned>(status));
    return false;
  }

  // Publicar current aunque falten horas válidas para el pronóstico.
  tempApi = readings.temperature;
  humApi = readings.humidity;
  weatherLastSuccessTime = time(nullptr);
  weatherObservedAt = readings.observedAt;
  weatherLastSuccessMillis = millis();
  weatherLastAttemptOk = true;
  weatherQueryError = false;
  const RainCriterion criterioActual = currentRainCriterion(readings.currentPrecip, readings.conditionCode);
  precipApi = readings.currentPrecip;
  conditionCodeApi = readings.conditionCode;
  rainCriterionApi = criterioActual;
  pronosticoApi = readings.forecast;
  actualizarLedsClima(millis());

  Serial.printf_P(PSTR("[API] Temp API = %.1f C\n"), tempApi);
  Serial.printf_P(PSTR("[API] Precip_mm (actual) = %.2f\n"), readings.currentPrecip);
  Serial.printf_P(PSTR("[API] umbral cumplido = %s | codigo lluvia presente = %s\n"),
                readings.currentPrecip >= RAIN_THRESHOLD_MM ? "SI" : "NO",
                isCurrentRainCode(readings.conditionCode) ? "SI" : "NO");
  Serial.printf_P(PSTR("[API] condition.code = %d | criterio actual = %s (umbral %.2f mm)\n"), readings.conditionCode,
                criterioActual == RainCriterion::Measured ? "precipitacion y codigo confirman lluvia" :
                criterioActual == RainCriterion::Unconfirmed ? "precipitacion sin codigo de lluvia presente" :
                criterioActual == RainCriterion::BelowThreshold ? "precipitacion bajo umbral" :
                criterioActual == RainCriterion::Condition ? "codigo lluvia bajo umbral" : "sin indicio actual",
                RAIN_THRESHOLD_MM);
  Serial.printf_P(PSTR("[API] lluvia actual para D7 = %s | pronostico 3 h = %s\n"),
                lluviaApi ? "SI" : "NO", lluviaPronosticoApi ? "SI" :
                estadoPronosticoApi == RainForecastState::Dry ? "NO" : "NO DISPONIBLE");
  Serial.printf_P(PSTR("[API] D7 = %s | modo = %s | patron = %s | ultima consulta = OK\n"),
                rainLedState ? "ON" : "OFF", ledApi.manual() ? "MANUAL" : "AUTO",
                rainPatternEnabled ? "PRONOSTICO" : lluviaApi ? "LLUVIA ACTUAL" : "APAGADO");

  if (!espacioPronostico) {
    Serial.println(F("[API] Pronostico omitido: margen de heap insuficiente."));
  } else if (!horaPronostico) {
    Serial.println(F("[API] Pronostico omitido: hora no valida."));
  } else if (estadoPronosticoApi == RainForecastState::Unavailable) {
    Serial.println(F("[API] Pronostico no disponible: cobertura horaria insuficiente."));
  }

  DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Exito,
              F("EXITO"), F("HTTP 200 y JSON valido"));
  return true;
}

// ============================= Fin de actualizarClimaApi() ======================================

// Sin espera de NTP en loop(): el callback del core habilita TLS cuando llega la hora.
// Devuelve true si consumio el turno. loop() ya excluyo el portal y atendio el DHT.
bool atenderServiciosExternos(bool httpPendiente) {
  static bool esperandoTurno = false;
  static uint32_t desdeEspera = 0;
  static bool ultimoFueTelegram = false;
  const uint32_t ahora = millis();
  bool telegramPendiente = avisoInicioPendiente || alertaPendiente.length() > 0;
  bool weatherPendiente = climaInicialPendiente || ahora - lastWeatherCheck >= WEATHER_INTERVAL;
  DIAG_WEATHER_PERIODICO(ahora);
  if (WiFi.status() != WL_CONNECTED) {
    if (telegramPendiente) {
      DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Wifi,
                  F("APLAZADA"), F("WiFi desconectado"));
    }
    if (weatherPendiente) {
      DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Wifi,
                  F("APLAZADA"), F("WiFi desconectado"));
    }
    if (ahora - ultimoIntentoWifi >= EXTERNAL_RETRY_MS) {
      ultimoIntentoWifi = ahora;
      DIAG_RECONEXION_WIFI();
      WiFi.reconnect();
    }
    esperandoTurno = false;
    return false;
  }
  if (!horaValidaParaTLS()) {
    if (telegramPendiente) {
      DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Ntp,
                  F("APLAZADA"), F("hora NTP no valida"));
    }
    if (weatherPendiente) {
      DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Ntp,
                  F("APLAZADA"), F("hora NTP no valida"));
    }
    esperandoTurno = false;
    return false;
  }

  const bool telegramListo = telegramPendiente &&
      (!intentoTelegramRealizado || ahora - ultimoIntentoTelegram >= EXTERNAL_RETRY_MS);
  const bool weatherListo = weatherPendiente && !rainWindowActive &&
      (!intentoWeatherRealizado || ahora - ultimoIntentoWeather >= EXTERNAL_RETRY_MS);
  if (telegramPendiente && !telegramListo) {
    DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Reintento,
                F("APLAZADA"), F("esperando intervalo de reintento 30000 ms"));
  }
  if (weatherPendiente && rainWindowActive) {
    DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Lluvia,
                F("APLAZADA"), F("ventana del LED de lluvia activa"));
  } else if (weatherPendiente && !weatherListo) {
    DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Reintento,
                F("APLAZADA"), F("esperando intervalo de reintento 30000 ms"));
  }
  if (!telegramListo && !weatherListo) {
    esperandoTurno = false;
    return false;
  }

  const bool turnoTelegram = telegramListo && (!weatherListo || !ultimoFueTelegram);
  if (httpPendiente) {
    if (!esperandoTurno) {
      desdeEspera = ahora;
      esperandoTurno = true;
    }
    if (ahora - desdeEspera < EXTERNAL_MAX_HTTP_WAIT_MS) {
      DIAG_ESTADO(turnoTelegram ? ServicioDiag::Telegram : ServicioDiag::WeatherAPI,
                  EstadoDiag::HttpLocal, F("APLAZADA"), F("cliente HTTP local en atencion"));
      return false;
    }
  }
  esperandoTurno = false;
  if (telegramListo && weatherListo) {
    DIAG_ESTADO(turnoTelegram ? ServicioDiag::WeatherAPI : ServicioDiag::Telegram,
                EstadoDiag::Prioridad, F("APLAZADA"),
                turnoTelegram ? F("turno de Telegram") : F("turno de WeatherAPI"));
  }
  // Un Ticker puede abrir la rafaga mientras se emiten los diagnosticos.
  if (!turnoTelegram && rainWindowActive) return false;
  ultimoFueTelegram = turnoTelegram;
  if (turnoTelegram) {
    intentoTelegramRealizado = true;
    ultimoIntentoTelegram = ahora;
    DIAG_REINICIAR_INTENTO_TG();
    unsigned long inicioOperacion = millis();
    bool enviado = false;
    if (avisoInicioPendiente) {
      enviado = enviarTelegram("🤖 Sistema iniciado correctamente.\nIP: " + WiFi.localIP().toString());
      if (enviado) {
        avisoInicioPendiente = false;
      }
    } else {
      enviado = enviarTelegram(alertaPendiente);
      if (enviado) alertaPendiente = "";
    }
    DIAG_FIN(ServicioDiag::Telegram, inicioOperacion, enviado, DIAG_HUBO_INTENTO_TG());
    if (!enviado) {
      DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Pendiente,
                  F("PENDIENTE"), F("reintento de Telegram"));
    }
  } else {
    intentoWeatherRealizado = true;
    ultimoIntentoWeather = ahora;
    lastWeatherCheck = ahora;
    DIAG_REARMAR_WEATHER();
    DIAG_REINICIAR_INTENTO_WEATHER();
    unsigned long inicioOperacion = millis();
    bool actualizado = actualizarClimaApi();
    if (!actualizado) {
      actualizarLedsClima(millis());
      Serial.printf_P(PSTR("[API] D7 = %s | modo = %s | ultima consulta = ERROR; se conserva el ultimo clima valido\n"),
                    rainLedState ? "ON" : "OFF", ledApi.manual() ? "MANUAL" : "AUTO");
    }
    if (actualizado) climaInicialPendiente = false;
    DIAG_FIN(ServicioDiag::WeatherAPI, inicioOperacion, actualizado,
             DIAG_HUBO_INTENTO_WEATHER());
    if (!actualizado) {
      DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Pendiente,
                  F("PENDIENTE"), climaInicialPendiente ?
                  F("reintento inicial") : F("siguiente consulta periodica"));
    }
  }
  return true;
}

// =============================
// CSV nombre e info
// =============================
String obtenerNombreCSV() {
  PERF_CSV_BEGIN(F("CSV_NOMBRE"));
  if (!primeraFechaCSV[0] || !ultimaFechaCSV[0]) return "historial_sin_datos.csv";
  auto normalizar = [](String f) {
    return f.substring(6, 10) + f.substring(3, 5) + f.substring(0, 2);
  };
  return "historial_" + normalizar(String(primeraFechaCSV)) + "_" +
         normalizar(String(ultimaFechaCSV)) + ".csv";
}

void obtenerFechasCSV(String &primera, String &ultima) {
  PERF_CSV_BEGIN(F("CSV_FECHAS"));
  primera = primeraFechaCSV;
  ultima = ultimaFechaCSV;
}

//-------------------------------------------------------------------------------------------------

// =============================
// SETUP
// =============================
void setup() {
  Serial.begin(115200);
  {
    const String reason = ESP.getResetReason();
    resetDiagnostics.capture(reason.c_str());
    Serial.print(F("[ARRANQUE] resetReason="));
    Serial.println(reason);
  }
  Serial.print(F("[ARRANQUE] resetInfo="));
  Serial.println(ESP.getResetInfo());
  WifiProvisioning::memory(F("ARRANQUE"));
  dht.begin();

  pinMode(LED_API, OUTPUT);
  pinMode(LED_RAIN, OUTPUT);   // NUEVO
  ledApi.begin();
  weatherBuzzer.begin();

  DIAG_ESTADO(ServicioDiag::Telegram, EstadoDiag::Pendiente,
              F("PENDIENTE"), F("aviso de inicio"));
  DIAG_ESTADO(ServicioDiag::WeatherAPI, EstadoDiag::Pendiente,
              F("PENDIENTE"), F("primera consulta"));
  wifiAsociadaDiag = WiFi.onStationModeConnected([](const WiFiEventStationModeConnected &) {
    Serial.print(F("[WM +")); Serial.print(millis()); Serial.println(F(" ms] STA_ASOCIADA"));
  });
  wifiDesconectadaDiag = WiFi.onStationModeDisconnected([](const WiFiEventStationModeDisconnected &event) {
    Serial.print(F("[WM +")); Serial.print(millis());
    Serial.print(F(" ms] STA_DESCONECTADA motivo="));
    Serial.println(static_cast<int>(event.reason));
  });
  wifiIpv4Diag = WiFi.onStationModeGotIP([](const WiFiEventStationModeGotIP &) {
    Serial.print(F("[WM +")); Serial.print(millis()); Serial.println(F(" ms] STA_IPV4_OBTENIDA"));
  });
  wifiDhcpDiag = WiFi.onStationModeDHCPTimeout([]() {
    Serial.print(F("[WM +")); Serial.print(millis()); Serial.println(F(" ms] STA_DHCP_TIMEOUT"));
  });
  DIAG_INICIO_WIFI();
  wifiProvisioning.begin(WIFI_CONFIG_AP_PASSWORD, ssid, password);
  ultimoIntentoWifi = millis();

  settimeofday_cb([](bool desdeSntp) {
    if (desdeSntp) {
      horaSincronizada = true;
      DIAG_MARCAR_NTP();
    }
  });
  for (int i = 0; i < HOUR_POINTS; i++) {
    histTemp[i] = NAN;
    histHum[i]  = NAN;
  }

  // Tambien una particion nueva requiere inicializacion explicita fuera de este arranque.
  // Fallar sin montar si el core no acepta deshabilitar el autoformateo.
  SPIFFSConfig spiffsConfig(false);
  if (SPIFFS.setConfig(spiffsConfig) && SPIFFS.begin()) {
    spiffsOk = true;
    Serial.println(F("SPIFFS montado correctamente."));
    iniciarLog();
  } else {
    spiffsOk = false;
    csvReady = false;
    csvReadable = false;
    Serial.println(F("[SPIFFS] Error de configuracion o montaje; sin formatear. Historial deshabilitado."));
    Serial.println(F("[SPIFFS] Si la particion es nueva, requiere inicializacion explicita. El sistema continua."));
  }

  // HTTP y NTP se inician desde loop() al obtener IPv4 y cerrar el portal.

  // La notificacion de inicio y la primera consulta se atienden desde loop().

  // Inicializa el patrón de lluvia (apagado por defecto)
  actualizarPatronLluvia();
}

//-------------------------------------------------------------------------------------------------

// =============================
// LOOP PRINCIPAL
// =============================
static void atenderBuzzer() {
  WeatherSound sound = WeatherSound::Unavailable;
  if (!MODO_PRUEBA_LLUVIA && weatherLastAttemptOk && !weatherQueryError &&
      WiFi.status() == WL_CONNECTED && !connectivity.alarm()) {
    if (lluviaApi) sound = WeatherSound::Rain;
    else if (lluviaPronosticoApi) sound = WeatherSound::Forecast;
    else if (estadoObservacion == WeatherObservation::State::Current &&
             estadoPronosticoApi == RainForecastState::Dry) sound = WeatherSound::Dry;
  }
  weatherBuzzer.tick(millis(), sound, ledApi.manual(), ledApi.manualOn());
}

// Mantener los buffers del servidor fuera de la pila de las operaciones HTTPS.
static void atenderClienteHTTP() __attribute__((noinline));

void imprimirClimaExterior(Print &output) {
  bool valid = weatherLastSuccessTime > 0 && isfinite(tempApi) && isfinite(humApi);
  const bool stale = valid && estadoObservacion != WeatherObservation::State::Current;
  char updated[20] = {};
  if (valid) {
    struct tm *date = localtime(&weatherLastSuccessTime);
    if (date) strftime(updated, sizeof(updated), "%d/%m/%Y %H:%M:%S", date);
  }
  // WEATHER_OBSERVATION_BEGIN
  char observed[12] = {};
  if (valid && estadoObservacion != WeatherObservation::State::Unverified) {
    const time_t now = time(nullptr);
    const time_t observationTime = static_cast<time_t>(weatherObservedAt);
    const struct tm *today = localtime(&now);
    if (today) {
      const int year = today->tm_year;
      const int day = today->tm_yday;
      const struct tm *observation = localtime(&observationTime);
      if (observation) {
        const bool sameDay = observation->tm_year == year && observation->tm_yday == day;
        strftime(observed, sizeof(observed), sameDay ? "%H:%M" : "%d/%m %H:%M", observation);
      }
    }
  }
  // WEATHER_OBSERVATION_END
  output.print(",\"weather\":{\"valid\":");
  output.print(valid ? "true" : "false");
  output.print(",\"temp\":");
  if (valid) output.print(tempApi, 1); else output.print("null");
  output.print(",\"hum\":");
  if (valid) output.print(humApi, 0); else output.print("null");
  output.print(",\"updated\":");
  if (updated[0]) {
    output.print('"');
    output.print(updated);
    output.print('"');
  } else {
    output.print("null");
  }
  // WEATHER_OBSERVATION_BEGIN
  output.print(",\"observed\":");
  if (observed[0]) {
    output.print('"');
    output.print(observed);
    output.print('"');
  } else {
    output.print("null");
  }
  // WEATHER_OBSERVATION_END
  output.print(",\"stale\":");
  output.print(stale ? "true" : "false");
  output.print(F(",\"observationStatus\":\""));
  output.print(estadoObservacion == WeatherObservation::State::Current ? F("current") :
               estadoObservacion == WeatherObservation::State::Old ? F("old") : F("unverified"));
  output.print(F("\",\"queryError\":"));
  output.print(weatherQueryError ? "true}" : "false}");
}

void imprimirContextoLed(Print &output) {
  const bool valid = weatherLastSuccessTime > 0 && isfinite(tempApi) && isfinite(humApi);
  const bool manual = ledApi.manual();
  const bool connectionAlert = !manual && ledApi.automaticBlocked();
  output.print(",\"ledContext\":{\"d6\":\"");
  const bool usable = valid && estadoObservacion == WeatherObservation::State::Current;
  output.print(manual ? "manual" : connectionAlert ? "connection_alert" : !usable ? "unavailable" :
               ledApi.automaticOn() ? "hot" : "normal");
  output.print("\",\"d7\":\"");
  output.print(manual ? "manual" : connectionAlert ? "connection_alert" : MODO_PRUEBA_LLUVIA ? "test" : !valid ? "unavailable" :
               lluviaApi ? "rain" : lluviaPronosticoApi ? "forecast" :
               !usable ? "unavailable" :
               rainCriterionApi == RainCriterion::Unconfirmed ? "rain_unconfirmed" :
               estadoPronosticoApi == RainForecastState::Unavailable ? "forecast_unavailable" :
               rainCriterionApi == RainCriterion::BelowThreshold ||
               rainCriterionApi == RainCriterion::Condition ? "below_threshold" : "dry");
  output.print("\",\"criterion\":\"");
  output.print(!valid ? "none" : rainCriterionApi == RainCriterion::Measured ? "precip" :
               rainCriterionApi == RainCriterion::Unconfirmed ? "unconfirmed" :
               rainCriterionApi == RainCriterion::BelowThreshold ? "below_threshold" :
               rainCriterionApi == RainCriterion::Condition ? "condition" : "none");
  output.print("\",\"window\":");
  output.print(rainWindowActive ? "true" : "false");
  output.print(",\"precip\":");
  if (valid && isfinite(precipApi)) output.print(precipApi, 2); else output.print("null");
  output.print(",\"code\":");
  if (valid && conditionCodeApi > 0) output.print(conditionCodeApi); else output.print("null");
  output.print(",\"threshold\":");
  output.print(LedApiControl::TEMPERATURE_THRESHOLD_C, 2);
  output.print("}");
}

void loop() {
  wifiProvisioning.process();
  if (!serviciosRedIniciados && wifiProvisioning.ready()) {
    // WiFiManager ya fue destruido: unico servidor en TCP 80.
    server.begin();
    serviciosRedIniciados = true;
    Serial.print(F("[WM] HTTP listo; IPv4="));
    Serial.println(WiFi.localIP());
    DIAG_INICIO_NTP();
    configTime(-3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    Serial.println(F("[NTP] TLS pendiente hasta recibir una hora valida; sin espera bloqueante."));
  }
  unsigned long ahora = millis();
  DIAG_OBSERVAR_NTP();
  DIAG_OBSERVAR_WIFI();
  // CONNECTIVITY_ALERT_BEGIN
  atenderConectividad();
  // CONNECTIVITY_ALERT_END

// 1) SIEMPRE: actualizar LED de lluvia primero (rápido, sin bloqueos)
  actualizarLedsClima(ahora);
  atenderBuzzer();

// 2) Lectura DHT + alerta
  if (ahora - lastRead > READ_INTERVAL_MS) {
    lastRead = ahora;
    PERF_DHT_ATTEMPT();

    // Una sincronización durante la lectura habilita el CSV desde la muestra siguiente.
    const time_t horaMuestra = horaSincronizadaActual();
    const bool lecturaValida = leerDHT();
    const uint32_t muestraMs = millis();
    if (!localAverage.fresh(muestraMs)) {
      minutoGrafica.reiniciar(muestraMs);
      intervaloCsvActivo = false;
    }
    if (!horaMuestra) intervaloCsvActivo = false;
    if (lecturaValida) {
      float tUso = isnan(tempFiltrada) ? TEMPERATURA : tempFiltrada;
      float hUso = isnan(humFiltrada)  ? HUMEDAD     : humFiltrada;
      localAverage.add(muestraMs, tUso, hUso);

      Serial.printf_P(PSTR("Temp (filtrada): %.1f C | Hum (filtrada): %.0f %%\n"), tUso, hUso);

      actualizarHistorial(tUso, hUso, muestraMs, horaMuestra);

      if (tUso >= ALERTA_TEMP &&
          (lastAlert == 0 || (ahora - lastAlert > ALERT_INTERVAL))) {

        lastAlert = ahora;

        String alerta = "ALERTA: Temperatura alta!\n";
        alerta += "🌡 Temp: " + String(tUso) + " °C\n";
        alerta += "💧 Hum: " + String(hUso, 0) + " %\n";
        alerta += "🕒 " + obtenerFechaHora();

        // Conservar el aviso hasta poder enviarlo con WiFi, hora y TLS validos.
        if (alertaPendiente.length() == 0) {
          DIAG_EVENTO(ServicioDiag::Telegram, F("PENDIENTE"),
                      F("alerta de temperatura"));
        }
        alertaPendiente = alerta;
      }
    }
  }

//-------------------------------------------------------------------------------------------------
  // =============================
  // SERVIDOR WEB
  // =============================
  // HTTP_CLIENTS_BEGIN
  httpClients.expire(millis());
  // HTTP_CLIENTS_END
  if (!serviciosRedIniciados || wifiProvisioning.portalActive()) return;
  // Inspeccionar la cola sin retirar el cliente mientras se decide el turno.
  const bool httpPendiente = server.hasClient();
  if (atenderServiciosExternos(httpPendiente) || !httpPendiente) return;
  atenderClienteHTTP();
}

static void atenderClienteHTTP() {
  WiFiClient client = server.available();
  if (!client) return;
  const uint32_t receptionStarted = millis();
  PERF_HTTP_REQUEST();

  PERF_HTTP_PHASE(Recepcion);
  char requestLine[HttpRequest::MAX_REQUEST_BYTES + 1];
  int clearStatus = 0;
  {
    CsvClearAuth::Headers clearHeaders;
    const int error = HttpRequest::receive(client, receptionStarted, requestLine,
        [&](const char *name, const char *value) {
          if (CsvClearAuth::isRequest(requestLine)) clearHeaders.add(name, value);
        });
    if (error) {
      PERF_HTTP_PHASE(Respuesta);
      if (client.connected()) {
        client.setTimeout(50);
        client.print(HttpRequest::errorResponse(error));
      }
      PERF_HTTP_PHASE(Cierre);
      client.stop(50);
      return;
    }
    if (CsvClearAuth::isRequest(requestLine))
      clearStatus = clearHeaders.authorize(requestLine, CSV_CLEAR_PASSWORD);
  }

  PERF_HTTP_PHASE(Preparacion);
  // LED_CONTROL_BEGIN
  // La recepción HTTP puede haber cruzado el vencimiento. Refrescar también
  // antes del PUT que restituye el automático y del GET que publica sus salidas.
  actualizarLedsClima(millis());
  if (ledApi.handleRequest(requestLine, client)) {
    PERF_HTTP_ROUTE(F("/led"));
    PERF_HTTP_PHASE(Cierre);
    client.stop();
    return;
  }
  // LED_CONTROL_END
  // /data
  if (HttpActiveClients::isDataRequest(requestLine)) {
    PERF_HTTP_ROUTE(F("/data"));
    // HTTP_CLIENTS_BEGIN
    httpClients.record(static_cast<uint32_t>(client.remoteIP()), millis());
    // HTTP_CLIENTS_END
    String fechaHora = obtenerFechaHora();

    float tOut = isnan(tempFiltrada) ? TEMPERATURA : tempFiltrada;
    float hOut = isnan(humFiltrada)  ? HUMEDAD     : humFiltrada;

    PERF_HTTP_PHASE(Respuesta);
    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.println();

    client.print("{\"temp\":");
    const bool sensorValid = localAverage.fresh(millis());
    if (sensorValid) client.print(tOut, 1); else client.print("null");
    client.print(",\"hum\":");
    if (sensorValid) client.print(hOut, 0); else client.print("null");
    client.print(",\"sampleId\":");
    if (localAverage.hasSample()) client.print(localAverage.sampleId()); else client.print("null");
    client.print(",\"sampleAge\":");
    if (localAverage.hasSample()) client.print(localAverage.sampleAge(millis())); else client.print("null");
    float avgT, avgH;
    bool avgValid = localAverage.get(millis(), avgT, avgH);
    client.print(",\"tempAvg\":");
    if (avgValid) client.print(avgT, 1); else client.print("null");
    client.print(",\"humAvg\":");
    if (avgValid) client.print(avgH, 0); else client.print("null");
    client.print(",\"tmin\":");
    if (localAverage.hasSample()) client.print(tempMin, 1); else client.print("null");
    client.print(",\"tmax\":");
    if (localAverage.hasSample()) client.print(tempMax, 1); else client.print("null");
    client.print(",\"hmin\":");
    if (localAverage.hasSample()) client.print(humMin, 0); else client.print("null");
    client.print(",\"hmax\":");
    if (localAverage.hasSample()) client.print(humMax, 0); else client.print("null");
    client.print(",\"time\":\"");
    client.print(fechaHora);
    client.print("\",\"hcount\":");
    client.print(histCount);

    int f = faseLunar();
    client.print(",\"moonIcon\":\"");
    client.print(faseIcono(f));
    client.print("\",\"moonName\":\"");
    client.print(faseNombre(f));

    String lunaNueva, lunaLlena;
    PERF_HTTP_MOON_BEGIN();
    calcularLunas(lunaNueva, lunaLlena);
    PERF_HTTP_MOON_END();

    client.print("\",\"nextNewMoon\":\"");
    client.print(lunaNueva);
    client.print("\",\"nextFullMoon\":\"");
    client.print(lunaLlena);
    client.print("\"");

    client.print(",\"histT\":[");
    for (int i = 0; i < histCount; i++) {
      int idx = (histIndex - histCount + i + HOUR_POINTS) % HOUR_POINTS;
      if (i > 0) client.print(",");
      client.print(histTemp[idx], 1);
    }

    client.print("],\"histH\":[");
    for (int i = 0; i < histCount; i++) {
      int idx = (histIndex - histCount + i + HOUR_POINTS) % HOUR_POINTS;
      if (i > 0) client.print(",");
      client.print(histHum[idx], 0);
    }
    client.print("]");
    imprimirClimaExterior(client);
    // HTTP_CLIENTS_BEGIN
    client.print(",\"clients\":");
    httpClients.printState(client);
    // HTTP_CLIENTS_END
    // LED_CONTROL_BEGIN
    client.print(",\"led\":");
    ledApi.printState(client);
    imprimirContextoLed(client);
    // LED_CONTROL_END
    client.print(F(",\"diagnostics\":"));
    resetDiagnostics.printState(client, millis(), ESP);
    client.println("}");

    PERF_HTTP_PHASE(Cierre);
    client.stop();
    return;
  }

  // /csv
  if (strncmp(requestLine, "GET /csv ", 9) == 0) {
    PERF_HTTP_ROUTE(F("/csv"));
    File legacy, active;
    WeatherCsv::Summary anterior, actual;
    const bool archivos = spiffsOk &&
        CsvSpiffs::inspect(LOG_BACKUP_FILE).state == CsvSpiffs::State::Missing &&
        CsvSpiffs::inspect(LOG_TEMP_FILE).state == CsvSpiffs::State::Missing &&
        resumirCSV(LEGACY_LOG_FILE, CsvSpiffs::inspect(LEGACY_LOG_FILE), true, legacy, anterior) &&
        resumirCSV(LOG_FILE, CsvSpiffs::inspect(LOG_FILE), false, active, actual);
    const bool cola = anterior.status == WeatherCsv::Status::Tail || actual.status == WeatherCsv::Status::Tail;
    const bool parcial = archivos && cola && WeatherCsv::recoverable(anterior, actual);
    const bool completo = archivos && !cola && csvReadable && actual.status == WeatherCsv::Status::Valid;
    if ((!completo && !parcial) || (anterior.end && !legacy.seek(0, SeekSet)) ||
        (actual.end && !active.seek(0, SeekSet))) {
      if (csvReady) Serial.println(F("[CSV] No se pudo verificar el historial; registro suspendido."));
      csvReady = false;
      PERF_HTTP_PHASE(Respuesta);
      client.println(F("HTTP/1.1 500 Internal Server Error"));
      client.println(F("Content-Type: text/plain"));
      client.println(F("Connection: close"));
      client.println();
      client.println(F("No se pudo verificar el historial CSV"));
      PERF_HTTP_PHASE(Cierre);
      client.stop();
      return;
    }
    if (parcial) {
      if (csvReady || !csvReadable) Serial.println(F("[CSV] Ultima fila incompleta; descarga parcial, registro suspendido."));
      csvReady = false;
      csvReadable = true;
      aplicarResumenCSV(anterior, actual);
    }
    PERF_HTTP_PHASE(Respuesta);
    client.println(F("HTTP/1.1 200 OK"));
    client.println(F("Content-Type: text/csv; charset=utf-8"));
    if (parcial) client.println(F("X-CSV-Estado: parcial"));
    client.print(F("Content-Disposition: attachment; filename=\""));
    if (parcial) client.print(F("parcial_"));
    client.println(obtenerNombreCSV() + "\"");
    const size_t longitud = sizeof(WeatherCsv::HEADER) - 1 + 2 + anterior.wireBytes + actual.wireBytes;
    client.print(F("Content-Length: "));
    client.println(longitud);
    client.println(F("Connection: close"));
    client.println();
    WeatherCsv::ExportBuffer<decltype(client)> salida(client, longitud);
    auto emitir = [&](const char *line, size_t n, bool antiguo) {
      return salida.append(line, n) && salida.append(antiguo ? ",,,\r\n" : "\r\n", antiguo ? 5 : 2);
    };
    auto enviar = [&](File &f, const WeatherCsv::Summary &resumen, bool antiguo) {
      if (!resumen.end) return true;
      WeatherCsv::Summary enviado;
      return WeatherCsv::scan(f, resumen.end, antiguo, enviado, emitir) == WeatherCsv::Status::Valid &&
             enviado.wireBytes == resumen.wireBytes;
    };
    if (!salida.append(WeatherCsv::HEADER, sizeof(WeatherCsv::HEADER) - 1) || !salida.append("\r\n", 2) ||
        !enviar(legacy, anterior, true) || !enviar(active, actual, false) || salida.remaining || !salida.flush()) {
      if (salida.sendFailed) Serial.println(F("[CSV] Transferencia interrumpida por el cliente."));
      else {
        csvReady = false;
        Serial.println(F("[CSV] Error al releer el historial; descarga incompleta y registro suspendido."));
      }
    }
    PERF_HTTP_PHASE(Cierre);
    client.stop();
    return;
  }

  // /clearcsv
  if (clearStatus != 0) {
    PERF_HTTP_ROUTE(F("/clearcsv"));
    if (clearStatus != 200 || !spiffsOk) {
      PERF_HTTP_PHASE(Respuesta);
      CsvClearAuth::reject(client, clearStatus != 200 ? clearStatus : 503);
      PERF_HTTP_PHASE(Cierre);
      client.stop();
      return;
    }
    bool reiniciado = spiffsOk;
    if (reiniciado && SPIFFS.exists(LEGACY_LOG_FILE)) reiniciado = SPIFFS.remove(LEGACY_LOG_FILE);
    if (reiniciado && SPIFFS.exists(LOG_FILE)) reiniciado = SPIFFS.remove(LOG_FILE);
    if (reiniciado && SPIFFS.exists(LOG_BACKUP_FILE)) reiniciado = SPIFFS.remove(LOG_BACKUP_FILE);
    if (reiniciado && SPIFFS.exists(LOG_TEMP_FILE)) reiniciado = SPIFFS.remove(LOG_TEMP_FILE);
    if (reiniciado) reiniciado = crearCabeceraCSV(LOG_FILE);
    if (spiffsOk) iniciarLog();
    reiniciado = reiniciado && csvReady;
    Serial.println(reiniciado ? "[CSV] historial borrado manualmente." : "[CSV] fallo al borrar historial.");
    PERF_HTTP_PHASE(Respuesta);
    client.println(reiniciado ? "HTTP/1.1 200 OK" : "HTTP/1.1 500 Internal Server Error");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println(reiniciado ? "CSV borrado correctamente" : "No se pudo borrar el historial CSV");
    PERF_HTTP_PHASE(Cierre);
    client.stop();
    return;
  }

  // /csvinfo
  if (strncmp(requestLine, "GET /csvinfo ", 13) == 0) {
    PERF_HTTP_ROUTE(F("/csvinfo"));
    String f1, f2;
    obtenerFechasCSV(f1, f2);

    PERF_HTTP_PHASE(Respuesta);
    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.println();

    client.print("{\"first\":\"" + f1 + "\",");
    client.print("\"last\":\"" + f2 + "\"}");

    PERF_HTTP_PHASE(Cierre);
    client.stop();
    return;
  }

  // Página principal (HTML simple de prueba)
  PERF_HTTP_ROUTE(F("HTML"));
  PERF_HTTP_PHASE(Respuesta);
  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html");
  client.println("Connection: close");
  client.println();

  // El mismo HTML se envia desde flash para dejar RAM disponible para TLS.
  client.println(F(R"rawliteral(


<!-- ============================================================================================= -->



<!DOCTYPE html>
<html lang="es">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Monitor Ambiental ESP8266/DHT22</title>

    <script id="chartLibrary" async src="https://cdn.jsdelivr.net/npm/chart.js"></script>

    <style>
        *, *::before, *::after { box-sizing: border-box; }
        body {
            background: #0d0f1a;
            color: #e0e0e0;
            font-family: Segoe UI, sans-serif;
            text-align: center;
            margin: 0;
            padding: 28px;
        }

        h1 {
            margin-bottom: 5px;
        }

        h2 {
            margin-top: 0;
            color: #aaa;
        }

        .panel {
            margin: 16px auto;
            display: inline-block;
            text-align: left;
            padding: 12px 20px;
            border-radius: 16px;
            background: #1b1d2b;
            min-width: 300px;
        }

        .header-panel {
            display: flex;
            justify-content: space-between;
            align-items: center;
            gap: 10px;
            padding: 11px 15px;
            width: 100%;
            max-width: 1000px;
        }

        .header-info {
            display: flex;
            align-items: center;
            gap: 14px;
        }

        /* LOCAL_ICONS_BEGIN */
        .icon-sprite { position: absolute; width: 0; height: 0; overflow: hidden; }
        .local-icon { display: inline-flex; width: 1em; height: 1em; flex-shrink: 0;
            font-size: 24px; line-height: 1; vertical-align: middle; }
        .local-icon svg { width: 100%; height: 100%; fill: none; stroke: currentColor;
            stroke-width: 1.8; stroke-linecap: round; stroke-linejoin: round; }
        /* LOCAL_ICONS_END */
        .header-icon {
            font-size: 42px;
            color: #ff8b5d;
        }

        .header-text h1 {
            margin: 0;
            font-size: 22px;
            letter-spacing: -0.01em;
        }

        .header-subtitle {
            margin: 0;
            font-size: 10px;
            text-transform: uppercase;
            letter-spacing: 0.16em;
            color: rgba(224, 224, 224, 0.62);
        }

        .header-update {
            display: flex;
            flex-direction: column;
            align-items: flex-end;
            gap: 2px;
        }

        /* HTTP_CLIENTS_BEGIN */
        .http-clients { display: flex; align-items: center; gap: 5px; margin-top: 5px;
            font-size: 11px; color: #AAA; }
        .http-clients .local-icon { font-size: 16px; }
        /* HTTP_CLIENTS_END */
        .update-label {
            font-size: 9px;
            letter-spacing: 0.16em;
            text-transform: uppercase;
            color: rgba(224, 224, 224, 0.52);
        }

        .update-value {
            font-size: 14px;
            font-weight: 600;
        }

        .section-title {
            font-size: 18.7px;
            margin-bottom: 6px;
            display: flex;
            align-items: center;
            gap: 6px;
            font-weight: bold;
        }

        .icon {
            font-size: 28px;
            vertical-align: middle;
        }

        #temp {
            color: #FFD700;
            font-size: 26px;
            font-weight: 700;
        }

        #hum {
            color: #00B4FF;
            font-size: 26px;
            font-weight: 700;
        }

        .icon-temp {
            color: #FFC107;
        }

        .icon-hum {
            color: #03A9F4;
        }

        .icon-time {
            color: #4CAF50;
        }

        .label {
            margin: 4px 0;
            font-size: 15.4px;
        }

        .value {
            font-size: 17.6px;
            font-weight: bold;
        }

        .charts {
            max-width: 1000px;
            margin: 14px auto;
            display: flex;
            flex-wrap: wrap;
            justify-content: space-around;
            gap: 18px;
        }

        canvas {
            background: #141622;
            border-radius: 10px;
            padding: 8px;
        }

        .footer {
            margin-top: 25px;
            font-size: 16px;
            font-family: Georgia, serif;
            color: #DAA5;
            font-style: italic;
            text-shadow: 0 0 3px rgba(255, 215, 0, 0.25);
        }

        .chart-block {
            flex: 1;
            min-width: 280px;
        }

        /* CHART_AVAILABILITY_BEGIN */
        .chart-message { position: absolute; inset: 0; display: grid; place-items: center;
            margin: 0; padding: 12px; text-align: center; font-size: 12px; color: #aaa; }
        .chart-message[hidden] { display: none; }
        /* CHART_AVAILABILITY_END */
        .chart-canvas {
            position: relative;
            width: 100%;
            aspect-ratio: 2 / 1;
            min-height: 150px;
        }

        /* ======== Estilo iPhone Lunar Card ======== */
        .lunar-ios {
            background: rgba(255, 255, 255, 0.04);
            padding: 28px;
            border-radius: 22px;
            box-shadow:
                inset 0 0 12px rgba(255, 255, 255, 0.05),
                0 8px 22px rgba(0, 0, 0, 0.35);
            -webkit-backdrop-filter: blur(10px);
            backdrop-filter: blur(10px);
            transition: 0.25s;
            min-width: 320px;
        }

        .lunar-ios:hover {
            transform: scale(1.02);
            box-shadow:
                inset 0 0 16px rgba(255, 255, 255, 0.07),
                0 12px 30px rgba(0, 0, 0, 0.45);
        }

        .lunar-header {
            display: flex;
            align-items: center;
            gap: 10px;
            margin-bottom: 15px;
        }

        .lunar-icon-title {
            font-size: 28px;
            color: #C8C9CC;
        }

        .lunar-title {
            font-size: 22px;
            font-weight: 600;
            color: #EEE;
        }

        .lunar-moon-icon {
            display: flex;
            justify-content: center;
            margin-bottom: 10px;
        }

        .moon-emoji {
            font-size: 60px;
            filter: drop-shadow(0 4px 6px rgba(0, 0, 0, 0.5));
        }

        .lunar-phase-name {
            text-align: center;
            font-size: 20px;
            font-weight: 600;
            color: #DCDCDC;
            margin-bottom: 15px;
        }

        .divider {
            width: 100%;
            height: 1px;
            background: rgba(255, 255, 255, 0.10);
            margin: 12px 0 18px 0;
        }

        .lunar-row {
            display: flex;
            justify-content: space-between;
            padding: 4px 0;
        }

        .label-ios {
            font-size: 14px;
            color: #B7B7B7;
        }

        .value-ios {
            font-size: 15px;
            font-weight: 600;
            color: #EEE;
        }

        /* Botones responsive */
        #btnCSV,
        #btnClear {
            width: clamp(44px, 5.5vw, 60px);
            height: clamp(44px, 5.5vw, 60px);
            border-radius: 50%;
        }

        #btnCSV span.local-icon,
        #btnClear span.local-icon {
            font-size: clamp(16px, 2.6vw, 24px);
        }

        #btnCSV .btn-label,
        #btnClear .btn-label {
            font-size: clamp(5.5px, 1.4vw, 8px);
        }

        @media (max-width: 480px) {
            #btnCSV,
            #btnClear {
                width: clamp(48px, 6.2vw, 64px);
                height: clamp(48px, 6.2vw, 64px);
            }
        }

        .heading-main {
            color: #A05C1F;
            font-size: 22px;
        }

        .monitoring-layout {
            width: 100%;
            max-width: 1000px;
            margin: 0 auto;
        }

        .environment-grid {
            display: grid;
            grid-template-columns: repeat(2, minmax(0, 1fr));
            gap: 18px;
            margin: 18px 0;
        }

        .environment-card {
            display: flex;
            flex-direction: column;
            min-width: 0;
            min-height: 300px;
            margin: 0;
            padding: 22px;
            border: 1px solid rgba(255,255,255,0.06);
        }

        .card-heading, .card-title-group {
            display: flex;
            align-items: center;
            gap: 12px;
        }

        /* LED_CONTROL_BEGIN */
        .card-heading.local-heading { align-items: flex-start; flex-wrap: wrap; gap: 8px; }
        .local-heading .card-title-group { flex: 1; }
        .local-heading .card-title-group > div { min-width: 0; }
        .environment-card[aria-labelledby="weatherTitle"] .card-heading { margin-bottom: 12px; }
        .led-context { min-width: 0; margin-bottom: 12px; font-size: 11px; line-height: 1.4; color: #AAA; }
        .led-context span { display: block; white-space: nowrap; }
        .led-context span::before { content: ''; display: inline-block; width: 7px; height: 7px;
            margin: 0 5px 1px 0; border-radius: 50%; vertical-align: middle; }
        #ledD6Info::before { background: #E65A5A; }
        #ledD7Info::before { background: #E8C45A; }
        .led-control { margin-left: auto; text-align: right; font-size: 11px; color: #AAA; }
        .led-switch { display: flex; align-items: center; gap: 6px; margin-left: auto;
            background: none; border: 0; padding: 6px 0; min-height: 44px; color: #EEE; cursor: pointer; font: inherit; }
        .led-track { width: 34px; height: 20px; border-radius: 12px; background: #555; padding: 3px; }
        .led-track::after { content: ''; display: block; width: 14px; height: 14px;
            background: #FFF; border-radius: 50%; }
        .led-switch[aria-checked="true"] .led-track { background: #16A085; }
        .led-switch[aria-checked="true"] .led-track::after { transform: translateX(14px); }
        .led-switch:disabled { opacity: .55; cursor: wait; }
        .led-auto { display: block; margin: 3px 0 0 auto; background: none; border: 0;
            padding: 4px 0; color: #82CFC0; text-decoration: underline; font: inherit; cursor: pointer; }
        .led-auto:disabled { color: #999; text-decoration: none; cursor: default; }
        #ledError { display: block; max-width: 140px; color: #FFB4A9; }
        @media (max-width: 400px) {
            .led-context { font-size: 10px; }
            .local-heading .card-title-group { gap: 6px; }
            .local-heading h2 { font-size: 16px; }
            .local-heading .card-symbol { font-size: 24px; }
            .led-control { max-width: 100px; flex-shrink: 0; }
        }
        /* LED_CONTROL_END */
        .card-heading { justify-content: space-between; margin-bottom: 25px; }
        .card-title-group { min-width: 0; }
        .card-symbol { color: #ff8b5d; font-size: 30px; }
        .card-heading h2 { margin: 0 0 5px; color: #EEE; font-size: 20px; font-weight: 600; }
        .card-subtitle { margin: 0; color: #aaa; font-size: 11px; letter-spacing: 0.07em; }
        .metric-grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 14px; }
        .metric-grid .section-title { color: #bdc2cc; font-size: 14px; font-weight: 500; }
        .metric-grid .icon { font-size: 22px; }
        .reading { display: flex; align-items: baseline; gap: 5px; margin-top: 8px; }
        .reading .value, .reading #temp, .reading #hum { font-size: 38px; font-weight: 600; line-height: 1.2; }
        .temp-reading { color: #FFD700; }
        .hum-reading { color: #00B4FF; }
        .reading-unit { color: #aaa; font-size: 18px; }
        .card-details { margin-top: auto; padding-top: 20px; }
        .card-details::before { content: ''; display: block; height: 1px; margin-bottom: 14px; background: rgba(255,255,255,0.08); }
        .extrema-row { display: flex; justify-content: space-between; gap: 10px; margin-top: 8px; font-size: 13px; color: #aaa; }
        .extrema-row .value { font-size: 15px; color: #e0e0e0; }
        .extrema-values { white-space: nowrap; color: #aaa; }
        .weather-status { flex-shrink: 0; padding: 5px 8px; border-radius: 20px; background: rgba(255,255,255,0.05); color: #aaa; font-size: 10px; }
        .weather-status[data-state="current"] { background: rgba(76,175,80,0.10); color: #98c69b; }
        .weather-status[data-state="stale"] { background: rgba(255,193,7,0.10); color: #d4b675; }
        .weather-location { display: flex; align-items: center; gap: 6px; color: #bdc2cc; font-size: 13px; }
        .weather-location .local-icon { font-size: 17px; color: #ff8b5d; }
        /* WEATHER_OBSERVATION_BEGIN */
        .weather-location-row { display: flex; align-items: center; justify-content: space-between; flex-wrap: wrap; gap: 2px 6px; }
        .weather-observation { margin-left: auto; white-space: nowrap; font-size: clamp(9px, 2.8vw, 11px); color: #9096a4; }
        .weather-observation span { color: #bdc2cc; }
        /* WEATHER_OBSERVATION_END */
        .weather-updated { display: flex; justify-content: space-between; flex-wrap: wrap; gap: 6px 12px; margin-top: 10px; font-size: 11px; color: #9096a4; }
        .weather-updated time { color: #bdc2cc; font-size: 12px; }

        .lunar-card {
            display: grid;
            grid-template-columns: minmax(0, 1.2fr) repeat(2, minmax(0, 1fr));
            align-items: center;
            gap: 24px;
            width: 100%;
            min-width: 0;
            margin: 0 0 22px;
            padding: 22px;
            border: 1px solid rgba(255,255,255,0.06);
        }

        .lunar-overview { display: flex; align-items: center; gap: 18px; min-width: 0; }
        .lunar-card .lunar-header { gap: 7px; margin-bottom: 5px; }
        .lunar-card .lunar-title { font-size: 14px; color: #aaa; font-weight: 500; }
        .lunar-card .lunar-icon-title { font-size: 20px; }
        .lunar-card .lunar-phase-name { margin: 0; text-align: left; font-size: 18px; }
        .lunar-card .moon-emoji { font-size: 52px; }
        .lunar-event { display: flex; flex-direction: column; gap: 8px; padding-left: 22px; border-left: 1px solid rgba(255,255,255,0.08); }
        .lunar-event .label-ios { font-size: 12px; }
        .lunar-event .value-ios { font-size: 17px; font-weight: 600; }

        @media (max-width: 680px) {
            body { padding: 18px 16px; }
            .panel.header-panel { width: 100%; min-width: 0; padding: 16px; gap: 12px; }
            .header-info { gap: 9px; }
            .header-icon { font-size: 32px; }
            .header-text h1 { font-size: 19px; }
            .header-subtitle { font-size: 9px; letter-spacing: 0.09em; }
            .header-update { gap: 4px; }
            .update-label { font-size: 8px; }
            .update-value { font-size: 11px; }
            .environment-grid { grid-template-columns: minmax(0, 1fr); gap: 14px; margin: 14px 0; }
            .environment-card { min-height: 280px; padding: 20px; }
            .reading .value, .reading #temp, .reading #hum { font-size: 36px; }
            .lunar-card { grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 18px; padding: 20px; }
            .lunar-overview { grid-column: 1 / -1; }
            .lunar-event { border-left: 0; border-top: 1px solid rgba(255,255,255,0.08); padding: 15px 0 0; }
            .lunar-event .value-ios { font-size: 16px; }
            .chart-block { min-width: 0; width: 100%; flex-basis: 100%; }
            .charts { gap: 18px; }
            canvas { max-width: 100%; }
        }

        @media (max-width: 400px) {
            .panel.header-panel { flex-direction: column; align-items: flex-start; }
            .header-update { align-items: flex-start; margin-left: 41px; }
            .card-heading { flex-wrap: wrap; gap: 10px; }
            .environment-card { padding: 18px; }
            .reading .value, .reading #temp, .reading #hum { font-size: 34px; }
            .extrema-row { font-size: 12px; }
        }

        /* WEATHER_HEADER_LAYOUT_BEGIN */
        @media (min-width: 681px) {
            .environment-card[aria-labelledby="weatherTitle"] .card-heading { margin-bottom: 24px; }
            .environment-card[aria-labelledby="weatherTitle"] .led-context { margin-bottom: 8px; }
            .environment-card .metric-grid { padding-top: 12px; }
            .environment-card .card-details { padding-top: 8px; }
        }
        @media (max-width: 680px) {
            /* El espacio flexible queda sobre las mediciones; ambos pies reservan lo mismo. */
            .environment-grid { grid-auto-rows: 1fr; }
            .environment-card .metric-grid { margin-top: auto; }
            .environment-card .card-details { margin-top: 0; min-height: 5.25rem; }
            .environment-card[aria-labelledby="weatherTitle"] .card-heading {
                display: grid; grid-template-columns: minmax(0, 1fr) auto;
                align-items: start; gap: 8px;
            }
            .environment-card[aria-labelledby="weatherTitle"] .card-title-group { gap: 6px; }
            .environment-card[aria-labelledby="weatherTitle"] .card-title-group > div { min-width: 0; }
            .environment-card[aria-labelledby="weatherTitle"] .card-symbol { flex-shrink: 0; }
            .weather-status { white-space: nowrap; padding: 5px 6px; }
        }
        /* WEATHER_HEADER_LAYOUT_END */

        .panel-csv {
            max-width: 220px;
            width: clamp(180px, 52%, 220px);
            min-width: 0;
            margin: 14px auto;
            background: #11131d;
            text-align: center;
            padding: 8px 10px;
        }

        .csv-title {
            text-align: center;
            margin-bottom: 8px;
            font-size: 17px;
        }

        .csv-row {
            margin-bottom: 3px;
            font-size: 13px;
            color: #adb1bc;
        }

        .csv-row-large {
            margin-bottom: 6px;
        }

        .csv-row strong {
            font-weight: 400;
            color: #a1a5af;
        }

        .csv-row span {
            color: #9096a4;
        }

        .csv-row span.value-bold {
            font-weight: 600;
            color: #bdc2cc;
        }

        .csv-actions {
            display: flex;
            justify-content: center;
            gap: 12px;
            margin-top: 10px;
        }

        hr {
            border: none;
            height: 1px;
            background: rgba(255, 255, 255, 0.08);
            margin: 10px 0;
        }

        .circular-btn {
            width: 70px;
            height: 70px;
            border-radius: 50%;
            cursor: pointer;
            display: flex;
            flex-direction: column;
            align-items: center;
            justify-content: center;
            gap: 4px;
            border: 1px solid rgba(255, 255, 255, 0.06);
            background: #141620;
            transition: transform 0.18s ease, background-color 0.18s ease, border-color 0.18s ease;
        }

        .circular-btn:hover {
            transform: translateY(-2px);
            background: #1c1f2b;
            border-color: rgba(255, 255, 255, 0.12);
        }

        .btn-clear {
            background: #1f1419;
            border-color: rgba(200, 90, 110, 0.26);
        }

        .btn-clear:hover {
            background: #271a21;
            border-color: rgba(200, 90, 110, 0.4);
        }

        .btn-csv {
            background: #111d18;
            border-color: rgba(96, 164, 132, 0.26);
        }

        .btn-csv:hover {
            background: #16251f;
            border-color: rgba(96, 164, 132, 0.4);
        }

        .btn-icon {
            font-size: 24px;
            color: #a3a8b4;
        }

        .btn-label {
            font-size: 8px;
            letter-spacing: 0.36px;
            color: #9398a3;
        }

        #btnClear .btn-icon {
            color: #9a5764;
        }

        #btnClear .btn-label {
            color: #82616a;
        }

        #btnCSV .btn-icon {
            color: #46755d;
        }

        #btnCSV .btn-label {
            color: #5f7f6d;
        }
    </style>
</head>
<body>
    <!-- LOCAL_ICONS_BEGIN -->
    <svg class="icon-sprite" xmlns="http://www.w3.org/2000/svg" aria-hidden="true" focusable="false">
        <symbol id="icon-sensors" viewBox="-2 -2 28 28"><circle cx="12" cy="12" r="2"/><path d="M8 7a7 7 0 0 0 0 10m8-10a7 7 0 0 1 0 10M4 3a12 12 0 0 0 0 18M20 3a12 12 0 0 1 0 18"/></symbol>
        <symbol id="icon-devices" viewBox="0 0 24 24"><path d="M14 17H2V4h18v5M1 20h12"/><rect x="16" y="11" width="6" height="10" rx="1"/></symbol>
        <symbol id="icon-wb_sunny" viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M5 19l1.5-1.5m11-11L19 5"/></symbol>
        <symbol id="icon-water_drop" viewBox="0 0 24 24"><path d="M12 2S5 10 5 15a7 7 0 0 0 14 0c0-5-7-13-7-13Z M8 15a4 4 0 0 0 4 4"/></symbol>
        <symbol id="icon-partly_cloudy_day" viewBox="0 0 24 24"><path d="M4 14a5 5 0 1 1 9-4M7 2v1M1 8h1m1-5 1 1m8-1-1 1M3 13l1-1"/><path d="M9 21a4 4 0 1 1 1-8 5 5 0 0 1 9 1 3.5 3.5 0 0 1 0 7Z"/></symbol>
        <symbol id="icon-location_on" viewBox="0 0 24 24"><path d="M19 10c0 5-7 12-7 12S5 15 5 10a7 7 0 0 1 14 0Z"/><circle cx="12" cy="10" r="2"/></symbol>
        <symbol id="icon-nightlight" viewBox="0 0 24 24"><path d="M20 15a9 9 0 0 1-11-12 9.5 9.5 0 1 0 11 12Z"/></symbol>
        <symbol id="icon-delete" viewBox="0 0 24 24"><path d="M3 6h18M9 6V3h6v3M5 6l1 15h12l1-15M10 10v7m4-7v7"/></symbol>
        <symbol id="icon-table" viewBox="0 0 24 24"><rect x="3" y="3" width="18" height="18" rx="2"/><path d="M3 9h18M3 15h18M9 3v18"/></symbol>
    </svg>
    <!-- LOCAL_ICONS_END -->
    <div class="panel header-panel">
        <div class="header-info">
            <span class="local-icon header-icon" aria-hidden="true"><svg focusable="false"><use href="#icon-sensors"></use></svg></span>
            <div class="header-text">
                <h1>Monitor Ambiental</h1>
                <p class="header-subtitle">ESP8266 · DHT22</p>
            </div>
        </div>
        <div class="header-update">
            <span class="update-label">Actualización de pantalla</span>
            <span id="time" class="update-value">--/--/---- --:--:--</span>
            <!-- HTTP_CLIENTS_BEGIN -->
            <span class="http-clients" title="IPv4 distintas con GET /data en los últimos 30 s; + indica límite de registros">
                <span class="local-icon" aria-hidden="true"><svg focusable="false"><use href="#icon-devices"></use></svg></span>
                <span id="httpClients" role="status" aria-live="polite">Clientes activos: --</span>
            </span>
            <!-- HTTP_CLIENTS_END -->
        </div>
    </div>

    <main class="monitoring-layout">
    <section class="environment-grid" aria-label="Monitoreo ambiental">
        <article class="panel environment-card" aria-labelledby="localTitle">
            <header class="card-heading local-heading">
                <div class="card-title-group">
                    <span class="local-icon card-symbol" aria-hidden="true"><svg focusable="false"><use href="#icon-sensors"></use></svg></span>
                    <div>
                        <h2 id="localTitle">Sensor local</h2>
                        <p class="card-subtitle" id="sensorStatus" title="Promedio 3 min">Esperando primera lectura</p>
                    </div>
                </div>
                <!-- LED_CONTROL_BEGIN -->
                <div class="led-control">
                    <button id="ledSwitch" class="led-switch" type="button" role="switch"
                            aria-checked="false" aria-label="LEDs D6/D7" disabled>
                        <span class="led-track" aria-hidden="true"></span><span>LEDs D6/D7</span>
                    </button>
                    <span id="ledStatus" role="status" aria-live="polite">Sin confirmar</span>
                    <button id="ledAuto" class="led-auto" type="button" disabled>Automático</button>
                    <span id="ledError" role="alert"></span>
                </div>
                <!-- LED_CONTROL_END -->
            </header>
            <div class="metric-grid">
                <div>
                    <div class="section-title"><span class="local-icon icon icon-temp" aria-hidden="true"><svg focusable="false"><use href="#icon-wb_sunny"></use></svg></span>Temperatura</div>
                    <div class="reading"><span id="temp" class="value temp-reading">--.-</span><span class="reading-unit">°C</span></div>
                </div>
                <div>
                    <div class="section-title"><span class="local-icon icon icon-hum" aria-hidden="true"><svg focusable="false"><use href="#icon-water_drop"></use></svg></span>Humedad</div>
                    <div class="reading"><span id="hum" class="value hum-reading">--.-</span><span class="reading-unit">%</span></div>
                </div>
            </div>
            <div class="card-details">
                <div class="extrema-row"><span>Temperatura mín. / máx.</span><span class="extrema-values"><span id="tmin" class="value">--.-</span> / <span id="tmax" class="value">--.-</span> °C</span></div>
                <div class="extrema-row"><span>Humedad mín. / máx.</span><span class="extrema-values"><span id="hmin" class="value">--.-</span> / <span id="hmax" class="value">--.-</span> %</span></div>
            </div>
        </article>

        <article class="panel environment-card" aria-labelledby="weatherTitle">
            <header class="card-heading">
                <div class="card-title-group">
                    <span class="local-icon card-symbol" aria-hidden="true"><svg focusable="false"><use href="#icon-partly_cloudy_day"></use></svg></span>
                    <div>
                        <h2 id="weatherTitle">Clima exterior</h2>
                        <p class="card-subtitle" id="weatherSource">Corrientes · WeatherAPI</p>
                    </div>
                </div>
                <span id="weatherStatus" class="weather-status" data-state="empty" role="status">Sin datos</span>
            </header>
            <!-- LED_CONTROL_BEGIN -->
            <div class="led-context" aria-label="Estado y motivos de los LEDs">
                <span id="ledD6Info">Rojo · Sin confirmar</span>
                <span id="ledD7Info">Amarillo · Sin confirmar</span>
            </div>
            <!-- LED_CONTROL_END -->
            <div class="metric-grid">
                <div>
                    <div class="section-title"><span class="local-icon icon icon-temp" aria-hidden="true"><svg focusable="false"><use href="#icon-wb_sunny"></use></svg></span>Temperatura</div>
                    <div class="reading"><span id="weatherTemp" class="value temp-reading">--</span><span class="reading-unit">°C</span></div>
                </div>
                <div>
                    <div class="section-title"><span class="local-icon icon icon-hum" aria-hidden="true"><svg focusable="false"><use href="#icon-water_drop"></use></svg></span>Humedad</div>
                    <div class="reading"><span id="weatherHum" class="value hum-reading">--</span><span class="reading-unit">%</span></div>
                </div>
            </div>
            <div class="card-details">
                <!-- WEATHER_OBSERVATION_BEGIN -->
                <div class="weather-location-row">
                    <div class="weather-location"><span class="local-icon" aria-hidden="true"><svg focusable="false"><use href="#icon-location_on"></use></svg></span>Corrientes, Argentina</div>
                    <span class="weather-observation">Observación <span id="weatherObserved">sin hora</span></span>
                </div>
                <!-- WEATHER_OBSERVATION_END -->
                <div class="weather-updated"><span>Última consulta exitosa</span><time id="weatherUpdated">Sin datos</time></div>
            </div>
        </article>
    </section>

    <section class="panel lunar-card" aria-label="Fases lunares">
        <div class="lunar-overview">
            <span id="moonIcon" class="moon-emoji" aria-hidden="true">🌑</span>
            <div>
                <div class="lunar-header"><span class="local-icon lunar-icon-title" aria-hidden="true"><svg focusable="false"><use href="#icon-nightlight"></use></svg></span><span class="lunar-title">Fase Lunar</span></div>
                <div class="lunar-phase-name"><span id="moonName">--</span></div>
            </div>
        </div>
        <div class="lunar-event"><span class="label-ios">Próxima luna nueva</span><span id="nextNewMoon" class="value-ios">--/--/----</span></div>
        <div class="lunar-event"><span class="label-ios">Próxima luna llena</span><span id="nextFullMoon" class="value-ios">--/--/----</span></div>
    </section>

    <!-- ===========================
             GRÁFICOS
             =========================== -->
    <div class="charts">
        <div class="chart-block">
            <h3>Temperatura (últimos segundos)</h3>
            <div class="chart-canvas"><canvas id="tempChart"></canvas><p class="chart-message" role="status">Gráficas no disponibles sin Internet</p></div>
        </div>
        <div class="chart-block">
            <h3>Humedad (últimos segundos)</h3>
            <div class="chart-canvas"><canvas id="humChart"></canvas><p class="chart-message" role="status">Gráficas no disponibles sin Internet</p></div>
        </div>
    </div>

    <div class="charts">
        <div class="chart-block">
            <h3>Temperatura (última hora)</h3>
            <div class="chart-canvas"><canvas id="tempHourChart"></canvas><p class="chart-message" role="status">Gráficas no disponibles sin Internet</p></div>
        </div>
        <div class="chart-block">
            <h3>Humedad (última hora)</h3>
            <div class="chart-canvas"><canvas id="humHourChart"></canvas><p class="chart-message" role="status">Gráficas no disponibles sin Internet</p></div>
        </div>
    </div>

    <script>
        let tempChart, humChart;
        let tempHourChart, humHourChart;
        // CHART_AVAILABILITY_BEGIN
        let graficosDisponibles = false;
        function protegerGraficos(operacion, grafico = null) {
            const mensajes = grafico ?
                [grafico.canvas.parentElement.querySelector('.chart-message')] :
                document.querySelectorAll('.chart-message');
            try {
                operacion();
                if (grafico) mensajes.forEach(mensaje => { mensaje.hidden = true; });
            } catch (error) {
                console.error('Error de gráfica', grafico ? grafico.canvas.id : 'inicialización o datos', error);
                mensajes.forEach(mensaje => {
                    mensaje.textContent = 'Gráfica no disponible temporalmente';
                    mensaje.hidden = false;
                });
            }
        }
        function inicializarGraficos() {
            if (graficosDisponibles || typeof Chart !== 'function') return;
            protegerGraficos(() => {
                try {
                    crearGraficos();
                } catch (error) {
                    for (const id of ['tempChart', 'humChart', 'tempHourChart', 'humHourChart']) {
                        try { Chart.getChart(id)?.destroy(); }
                        catch (cleanupError) { console.error('Error al liberar gráfica', id, cleanupError); }
                    }
                    throw error;
                }
                graficosDisponibles = true;
                document.querySelectorAll('.chart-message').forEach(message => { message.hidden = true; });
            });
        }
        document.getElementById('chartLibrary').addEventListener('load', inicializarGraficos);
        // CHART_AVAILABILITY_END

        const HOUR_POINTS = 60;
        function crearGraficos() {
            const tctx = document.getElementById('tempChart').getContext('2d');
            const hctx = document.getElementById('humChart').getContext('2d');

            tempChart = new Chart(tctx, {
                type: 'line',
                data: {
                    labels: [],
                    datasets: [{
                        label: 'Temperatura (°C)',
                        data: [],
                        borderColor: 'rgba(255,99,132,1)',
                        backgroundColor: 'rgba(255,99,132,0.25)',
                        tension: 0,
                        pointRadius: 0
                    }]
                },
                options: {
                    animation: false,
                    scales: {
                        x: {
                            display: false,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            }
                        },
                        y: {
                            beginAtZero: false,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            },
                            ticks: {
                                stepSize: 0.5,
                                callback: function (v) {
                                    return v.toFixed(1);
                                }
                            }
                        }
                    }
                }
            });

            humChart = new Chart(hctx, {
                type: 'line',
                data: {
                    labels: [],
                    datasets: [{
                        label: 'Humedad (%)',
                        data: [],
                        borderColor: 'rgba(54,162,235,1)',
                        backgroundColor: 'rgba(54,162,235,0.25)',
                        tension: 0.4,
                        pointRadius: 0
                    }]
                },
                options: {
                    animation: false,
                    scales: {
                        x: {
                            display: false,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            }
                        },
                        y: {
                            beginAtZero: false,
                            suggestedMax: 100,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            },
                            ticks: {
                                stepSize: 5,
                                callback: function (v) {
                                    return v.toFixed(0);
                                }
                            }
                        }
                    }
                }
            });

            const thctx = document.getElementById('tempHourChart').getContext('2d');
            const hhctx = document.getElementById('humHourChart').getContext('2d');

            tempHourChart = new Chart(thctx, {
                type: 'scatter',
                data: {
                    datasets: [{
                        label: 'Temp 1h (°C)',
                        data: [],
                        borderColor: 'rgba(255,99,132,1)',
                        backgroundColor: 'rgba(255,99,132,1)',
                        showLine: false,
                        pointRadius: 3
                    }]
                },
                options: {
                    animation: false,
                    scales: {
                        x: {
                            type: 'linear',
                            min: 0,
                            max: HOUR_POINTS - 1,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            }
                        },
                        y: {
                            beginAtZero: false,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            },
                            ticks: {
                                callback: function (v) {
                                    return v.toFixed(1);
                                }
                            }
                        }
                    }
                }
            });

            humHourChart = new Chart(hhctx, {
                type: 'scatter',
                data: {
                    datasets: [{
                        label: 'Hum 1h (%)',
                        data: [],
                        borderColor: 'rgba(54,162,235,1)',
                        backgroundColor: 'rgba(54,162,235,1)',
                        showLine: false,
                        pointRadius: 3
                    }]
                },
                options: {
                    animation: false,
                    scales: {
                        x: {
                            type: 'linear',
                            min: 0,
                            max: HOUR_POINTS - 1,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            }
                        },
                        y: {
                            beginAtZero: false,
                            suggestedMax: 100,
                            grid: {
                                color: 'rgba(255,255,255,0.12)',
                                lineWidth: 1
                            },
                            ticks: {
                                callback: function (v) {
                                    return v.toFixed(0);
                                }
                            }
                        }
                    }
                }
            });
        }

        function agregarPunto(chart, label, value, maxPts) {
            chart.data.labels.push(label);
            chart.data.datasets[0].data.push(value);

            if (chart.data.labels.length > maxPts) {
                chart.data.labels.shift();
                chart.data.datasets[0].data.shift();
            }

            protegerGraficos(() => chart.update(), chart);
        }

        function actualizarEscalaTemperatura() {
            const valores = tempChart.data.datasets[0].data.filter(Number.isFinite);
            if (!valores.length) return;

            const minimo = Math.min(...valores);
            const maximo = Math.max(...valores);
            const eje = tempChart.options.scales.y;

            if (eje.min === undefined || eje.max === undefined) {
                const centro = Math.round(((minimo + maximo) / 2) * 2) / 2;
                eje.min = centro - 1.5;
                eje.max = centro + 1.5;
            }

            if (minimo <= eje.min || maximo >= eje.max ||
                (eje.max - eje.min > 3 && maximo - minimo <= 1)) {
                if (maximo - minimo <= 1) {
                    const centro = Math.round(((minimo + maximo) / 2) * 2) / 2;
                    eje.min = centro - 1.5;
                    eje.max = centro + 1.5;
                } else {
                    eje.min = Math.floor((minimo - 0.5) * 2) / 2;
                    eje.max = Math.max(eje.min + 3, Math.ceil((maximo + 0.5) * 2) / 2);
                }
            }
        }

        function calcularEscalaHumedad(minimo, maximo) {
            const paso = 5;
            const rangoMinimo = 20;
            let inferior = Math.floor(minimo / paso) * paso;
            let superior = Math.ceil(maximo / paso) * paso;

            if (superior - inferior < rangoMinimo) {
                const centro = Math.round(((minimo + maximo) / 2) / paso) * paso;
                inferior = centro - rangoMinimo / 2;
                superior = centro + rangoMinimo / 2;
            }

            if (inferior < 0) {
                superior -= inferior;
                inferior = 0;
            }
            if (superior > 100) {
                inferior -= superior - 100;
                superior = 100;
            }

            return {
                min: Math.max(0, inferior),
                max: Math.min(100, superior)
            };
        }

        function actualizarEscalaHumedad() {
            const valores = humChart.data.datasets[0].data.filter(Number.isFinite);
            if (!valores.length) return;

            const minimo = Math.max(0, Math.min(...valores));
            const maximo = Math.min(100, Math.max(...valores));
            const eje = humChart.options.scales.y;
            const escalaNecesaria = calcularEscalaHumedad(minimo, maximo);

            if (eje.min === undefined || eje.max === undefined) {
                eje.min = escalaNecesaria.min;
                eje.max = escalaNecesaria.max;
                return;
            }

            const fueraDeEscala = minimo < eje.min || maximo > eje.max;
            const puedeReducirse = eje.max - eje.min > 20 &&
                escalaNecesaria.max - escalaNecesaria.min <= eje.max - eje.min - 10 &&
                minimo >= eje.min + 5 && maximo <= eje.max - 5;

            if (fueraDeEscala || puedeReducirse) {
                eje.min = escalaNecesaria.min;
                eje.max = escalaNecesaria.max;
            }
        }

        function actualizarClimaExterior(weather, offline = false) {
            const status = document.getElementById('weatherStatus');
            if (offline) {
                status.textContent = 'Sin conexión local';
                status.dataset.state = 'stale';
                return;
            }
            const valid = weather && weather.valid === true &&
                Number.isFinite(weather.temp) && Number.isFinite(weather.hum);
            document.getElementById('weatherTemp').textContent = valid ? weather.temp.toFixed(1) : '--';
            document.getElementById('weatherHum').textContent = valid ? weather.hum.toFixed(0) : '--';
            document.getElementById('weatherUpdated').textContent = valid ? (weather.updated || 'Sin fecha') : 'Sin datos';
            // WEATHER_OBSERVATION_BEGIN
            document.getElementById('weatherObserved').textContent = valid && weather.observed ? weather.observed : 'sin hora';
            // WEATHER_OBSERVATION_END
            document.getElementById('weatherSource').textContent = weather && weather.queryError ?
                'Error de consulta WeatherAPI' : 'Corrientes · WeatherAPI';
            status.textContent = !valid ? 'Sin datos' : weather.observationStatus === 'current' ?
                'Observación vigente' : weather.observationStatus === 'old' ? 'Observación antigua' : 'Hora sin verificar';
            status.dataset.state = !valid ? 'empty' : weather.observationStatus === 'current' ? 'current' : 'stale';
        }

        // LED_CONTROL_BEGIN
        let ledConfirmed = null;
        let ledPending = false;
        let ledGeneration = 0;

        function mostrarLed(state) {
            if (!state || !['auto', 'manual'].includes(state.mode) || typeof state.on !== 'boolean' ||
                typeof state.d6 !== 'boolean' || typeof state.d7 !== 'boolean' ||
                state.on !== (state.d6 && state.d7) ||
                (state.mode === 'manual' && state.d6 !== state.d7)) {
                throw new Error('Estado LED inválido');
            }
            ledConfirmed = state;
            document.getElementById('ledSwitch').setAttribute('aria-checked', String(state.on));
            document.getElementById('ledStatus').textContent =
                state.mode === 'auto' ? 'Automático' : `Manual · ${state.on ? 'ON' : 'OFF'}`;
            document.getElementById('ledSwitch').title =
                `D6 ${state.d6 ? 'ON' : 'OFF'} · D7 ${state.d7 ? 'ON' : 'OFF'}`;
            document.getElementById('ledSwitch').disabled = ledPending;
            document.getElementById('ledAuto').disabled = ledPending || state.mode === 'auto';
            mostrarContextoLed(state);
        }

        function mostrarContextoLed(state, context = null, weather = null) {
            const manual = state.mode === 'manual';
            const connectionAlert = !manual && context && context.d6 === 'connection_alert' && context.d7 === 'connection_alert';
            let d6 = 'Confirmando motivo';
            let d7 = 'Confirmando motivo';
            let d6State = state.d6 ? 'Encendido' : 'Apagado';
            let d7State = state.d7 ? 'Encendido' : 'Apagado';
            const forecast = !manual && context && context.d7 === 'forecast';
            if (forecast) d7State = context.window ? 'Parpadeando' : 'Apagado';
            if (manual) {
                d6 = d7 = 'Control manual';
            } else if (connectionAlert) {
                d6State = d7State = 'Parpadeando';
                d6 = d7 = 'Sin conexión';
            } else if (context && weather) {
                if (!weather.valid) d6 = d7 = 'Sin datos meteorológicos';
                else if (weather.observationStatus !== 'current') {
                    d6 = weather.observationStatus === 'old' ? 'Observación antigua' : 'Hora sin verificar';
                    d7 = forecast ? 'Lluvia prevista en 3 h' : d6;
                } else {
                    if (['hot', 'normal'].includes(context.d6) && Number.isFinite(context.threshold))
                        d6 = `Temperatura ${context.d6 === 'hot' ? '≥' : 'menor a'} ${context.threshold.toLocaleString('es-AR')} °C`;
                    if (context.d7 === 'rain') d7 = 'Lluvia reportada' + (Number.isFinite(context.precip) ? ` (${context.precip.toLocaleString('es-AR', {maximumFractionDigits: 2})} mm)` : '');
                    else if (forecast) d7 = 'Lluvia prevista en 3 h';
                    else if (context.d7 === 'forecast_unavailable') d7 = 'Pronóstico 3 h no disponible';
                    else if (context.d7 === 'rain_unconfirmed') d7 = 'Lluvia sin confirmar';
                    else if (context.d7 === 'below_threshold') d7 = context.criterion === 'condition' ?
                        'Condición de lluvia bajo umbral' :
                        `Precipitación bajo umbral (${context.precip.toLocaleString('es-AR', {maximumFractionDigits: 2})} mm)`;
                    else if (context.d7 === 'dry') d7 = 'Sin lluvia reportada';
                    else if (context.d7 === 'test') d7 = 'Prueba de lluvia';
                }
            }
            document.getElementById('ledD6Info').textContent = `Rojo · ${d6State} — ${d6}`;
            document.getElementById('ledD7Info').textContent = `Amarillo · ${d7State} — ${d7}`;
        }

        function errorLed() {
            document.getElementById('ledD6Info').textContent = 'Rojo · Sin confirmar — Sin conexión';
            document.getElementById('ledD7Info').textContent = 'Amarillo · Sin confirmar — Sin conexión';
            document.getElementById('ledError').textContent = 'Sin confirmación. Reintentá.';
            document.getElementById('ledSwitch').disabled = true;
            document.getElementById('ledAuto').disabled = true;
        }

        async function cambiarLed(auto = false) {
            if (ledPending || !ledConfirmed) return;
            ledPending = true;
            ++ledGeneration;
            mostrarLed(ledConfirmed);
            document.getElementById('ledError').textContent = '';
            document.getElementById('ledStatus').textContent = 'Confirmando…';
            const controller = new AbortController();
            const timeout = setTimeout(() => controller.abort(), 8000);
            try {
                const query = auto ? 'mode=auto' : `mode=manual&on=${ledConfirmed.on ? 0 : 1}`;
                const response = await fetch(`/led?${query}`, {
                    method: 'PUT', cache: 'no-store', signal: controller.signal
                });
                if (!response.ok) throw new Error('Error HTTP');
                const state = await response.json();
                // Validar antes de habilitar controles o sustituir el ultimo estado confirmado.
                mostrarLed(state);
                ledPending = false;
                mostrarLed(state);
            } catch (error) {
                ledPending = false;
                mostrarLed(ledConfirmed);
                errorLed();
            } finally {
                clearTimeout(timeout);
                ++ledGeneration; // Descarta consultas /data iniciadas durante el comando.
            }
        }
        // LED_CONTROL_END

        // HTTP_CLIENTS_BEGIN
        function mostrarClientes(state) {
            const valid = state && Number.isInteger(state.active) && state.active >= 0 &&
                state.active <= 8 && typeof state.limited === 'boolean';
            document.getElementById('httpClients').textContent = valid ?
                `Clientes activos: ${state.active}${state.limited ? '+' : ''}` :
                'Clientes activos: sin conexión';
        }
        // HTTP_CLIENTS_END
        const HTTP_POLL_TIMEOUT_MS = 15000;
        let datosPendientes = false;
        let csvInfoPendiente = false;
        let ultimaMuestraLocal = null;
        let huecoLocal = false;
        const LOCAL_COMM_GRACE_MS = 20000;
        let ultimaRespuestaLocal = null;
        let muestraLocalHasta = null;
        let muestraRecibida = null;
        let hayValoresLocales = false;
        let ultimoUptimeLocal = null;

        function estadoSensorLocal(mensaje, esperando = false) {
            document.getElementById('sensorStatus').textContent = mensaje;
            for (const id of ['temp', 'hum']) {
                document.getElementById(id).style.opacity = esperando ? '0.65' : '';
            }
        }

        function esperarDatosLocales(error = false) {
            const ahora = performance.now();
            if (ultimaRespuestaLocal === null) {
                if (error) invalidarDatosLocales('Error de comunicación /data');
                return;
            }
            if (ahora - ultimaRespuestaLocal > LOCAL_COMM_GRACE_MS) {
                invalidarDatosLocales('Sin respuesta reciente de /data');
            } else if (hayValoresLocales && (error || ahora > muestraLocalHasta)) {
                estadoSensorLocal(error ? 'Último dato recibido · error de /data' :
                    'Último dato recibido · esperando /data', true);
                marcarHuecoLocal();
            }
        }

        function recibirMuestraLocal(d) {
            const ahora = performance.now();
            const uint32 = n => Number.isInteger(n) && n >= 0 && n <= 0xffffffff;
            if (!d || ![d.temp, d.hum, d.tempAvg, d.humAvg].every(n => n === null || Number.isFinite(n)) ||
                !(d.sampleId === null || uint32(d.sampleId)) ||
                !(d.sampleAge === null || uint32(d.sampleAge))) {
                throw new Error('Medición local inválida');
            }
            const uptime = d.diagnostics && d.diagnostics.uptimeMs;
            const retroceso = (actual, previo) => previo !== null && ((actual - previo) >>> 0) > 0x7fffffff;
            const reinicio = uint32(uptime) ? retroceso(uptime, ultimoUptimeLocal) :
                d.sampleId !== null && retroceso(d.sampleId, muestraRecibida);
            if (reinicio) {
                marcarHuecoLocal();
                ultimaMuestraLocal = muestraRecibida = muestraLocalHasta = null;
            }
            if (uint32(uptime)) ultimoUptimeLocal = uptime;
            const repetida = d.sampleId !== null && d.sampleId === muestraRecibida;
            const limite = uint32(d.sampleAge) ? ahora + 10000 - d.sampleAge : null;
            muestraLocalHasta = repetida && muestraLocalHasta !== null && limite !== null ?
                Math.min(muestraLocalHasta, limite) : limite;
            muestraRecibida = d.sampleId;
            ultimaRespuestaLocal = ahora;
            const disponible = uint32(d.sampleId) && uint32(d.sampleAge) &&
                Number.isFinite(d.temp) && Number.isFinite(d.hum) && ahora <= muestraLocalHasta;
            document.getElementById('temp').textContent = disponible && Number.isFinite(d.tempAvg) ? d.tempAvg.toFixed(1) : '--.-';
            document.getElementById('hum').textContent = disponible && Number.isFinite(d.humAvg) ? d.humAvg.toFixed(0) : '--.-';
            hayValoresLocales = disponible && (Number.isFinite(d.tempAvg) || Number.isFinite(d.humAvg));
            if (disponible) {
                estadoSensorLocal(Number.isFinite(d.tempAvg) && Number.isFinite(d.humAvg) ?
                    'Mediciones disponibles' : 'Datos desactualizados');
            } else {
                invalidarDatosLocales(d.sampleId === null ? 'Esperando primera lectura' : 'Datos desactualizados');
            }
            return disponible;
        }

        function invalidarDatosLocales(mensaje) {
            hayValoresLocales = false;
            document.getElementById('temp').textContent = '--.-';
            document.getElementById('hum').textContent = '--.-';
            estadoSensorLocal(mensaje);
            marcarHuecoLocal();
        }

        function marcarHuecoLocal() {
            if (graficosDisponibles && ultimaMuestraLocal !== null && !huecoLocal) {
                protegerGraficos(() => {
                    agregarPunto(tempChart, '', null, 40);
                    agregarPunto(humChart, '', null, 40);
                });
                huecoLocal = true;
            }
        }

        function actualizarDatos() {
            esperarDatosLocales();
            if (datosPendientes) return;
            datosPendientes = true;
            const controller = new AbortController();
            const timeout = setTimeout(() => controller.abort(), HTTP_POLL_TIMEOUT_MS);
            // LED_CONTROL_BEGIN
            const ledVersion = ledGeneration;
            // LED_CONTROL_END
            fetch('/data', { signal: controller.signal })
                .then(r => {
                    if (!r.ok) throw new Error('Error HTTP /data');
                    return r.json();
                })
                .then(d => {
                    if (controller.signal.aborted) return;
                    const disponible = recibirMuestraLocal(d);
                    document.getElementById('tmin').textContent = Number.isFinite(d.tmin) ? d.tmin.toFixed(1) : '--.-';
                    document.getElementById('tmax').textContent = Number.isFinite(d.tmax) ? d.tmax.toFixed(1) : '--.-';
                    document.getElementById('hmin').textContent = Number.isFinite(d.hmin) ? d.hmin.toFixed(0) : '--.-';
                    document.getElementById('hmax').textContent = Number.isFinite(d.hmax) ? d.hmax.toFixed(0) : '--.-';
                    document.getElementById('time').textContent = d.time;
                    actualizarClimaExterior(d.weather);
                    // HTTP_CLIENTS_BEGIN
                    mostrarClientes(d.clients);
                    // HTTP_CLIENTS_END
                    // LED_CONTROL_BEGIN
                    if (!ledPending && ledVersion === ledGeneration) {
                        try {
                            mostrarLed(d.led);
                            mostrarContextoLed(d.led, d.ledContext, d.weather);
                            document.getElementById('ledError').textContent = '';
                        } catch (error) { errorLed(); }
                    }
                    // LED_CONTROL_END

                    document.getElementById('moonIcon').textContent = d.moonIcon;
                    document.getElementById('moonName').textContent = d.moonName;
                    document.getElementById('nextNewMoon').textContent = d.nextNewMoon;
                    document.getElementById('nextFullMoon').textContent = d.nextFullMoon;

                    if (!graficosDisponibles) return; // CHART_AVAILABILITY_GUARD
                    protegerGraficos(() => {
                        if (disponible && d.sampleId !== ultimaMuestraLocal) {
                            if (ultimaMuestraLocal !== null && !huecoLocal &&
                                ((d.sampleId - ultimaMuestraLocal) >>> 0) > 10000) {
                                marcarHuecoLocal();
                            }
                            agregarPunto(tempChart, d.time, d.temp, 40);
                            agregarPunto(humChart, d.time, d.hum, 40);
                            ultimaMuestraLocal = d.sampleId;
                            huecoLocal = false;
                        }

                        actualizarEscalaTemperatura();
                        actualizarEscalaHumedad();

                        protegerGraficos(() => tempChart.update(), tempChart);
                        protegerGraficos(() => humChart.update(), humChart);

                        const hc = d.hcount;

                        tempHourChart.data.datasets[0].data = [];
                        humHourChart.data.datasets[0].data = [];

                        for (let i = 0; i < hc; i++) {
                            tempHourChart.data.datasets[0].data.push({ x: i, y: d.histT[i] });
                            humHourChart.data.datasets[0].data.push({ x: i, y: d.histH[i] });
                        }

                        if (hc > 2) {
                            const minT = Math.min(...d.histT);
                            const maxT = Math.max(...d.histT);
                            tempHourChart.options.scales.y.min = minT - 4;
                            tempHourChart.options.scales.y.max = maxT + 4;

                            const minH = Math.min(...d.histH);
                            const maxH = Math.max(...d.histH);
                            humHourChart.options.scales.y.min = minH - 20;
                            humHourChart.options.scales.y.max = maxH + 20;
                        }

                        protegerGraficos(() => tempHourChart.update(), tempHourChart);
                        protegerGraficos(() => humHourChart.update(), humHourChart);
                    });
                })
                .catch(err => {
                    console.error('Error al obtener /data', err);
                    esperarDatosLocales(true);
                    // HTTP_CLIENTS_BEGIN
                    mostrarClientes(null);
                    // HTTP_CLIENTS_END
                    actualizarClimaExterior(null, true);
                    // LED_CONTROL_BEGIN
                    if (!ledPending && ledVersion === ledGeneration) errorLed();
                    // LED_CONTROL_END
                })
                .finally(() => {
                    clearTimeout(timeout);
                    datosPendientes = false;
                });
        }

        document.addEventListener('DOMContentLoaded', () => {
            // LED_CONTROL_BEGIN
            document.getElementById('ledSwitch').addEventListener('click', () => cambiarLed());
            document.getElementById('ledAuto').addEventListener('click', () => cambiarLed(true));
            // LED_CONTROL_END
            inicializarGraficos();
            actualizarDatos();
            setInterval(actualizarDatos, 2000);
            cargarInfoCSV();
            setInterval(cargarInfoCSV, 5000);
        });

        function cargarInfoCSV() {
            if (csvInfoPendiente) return;
            csvInfoPendiente = true;
            const controller = new AbortController();
            const timeout = setTimeout(() => controller.abort(), HTTP_POLL_TIMEOUT_MS);
            fetch('/csvinfo', { signal: controller.signal })
                .then(r => {
                    if (!r.ok) throw new Error('Error HTTP /csvinfo');
                    return r.json();
                })
                .then(d => {
                    if (controller.signal.aborted) return;
                    document.getElementById('csvFirst').textContent = d.first || '--/--/----';
                    document.getElementById('csvLast').textContent = d.last || '--/--/----';
                })
                .catch(err => console.error('Error al obtener /csvinfo', err))
                .finally(() => {
                    clearTimeout(timeout);
                    csvInfoPendiente = false;
                });
        }
    </script>

    <!-- ===== TARJETA DE INFORME DEL CSV ===== -->
    <div class="panel panel-csv">
        <h2 class="csv-title">Historial CSV</h2>

        <div class="csv-row">
            <strong>Primer registro:</strong>
            <span id="csvFirst" class="value-bold">--/--/----</span>
        </div>

        <div class="csv-row csv-row-large">
            <strong>Último registro:</strong>
            <span id="csvLast" class="value-bold">--/--/----</span>
        </div>

        <div class="csv-actions">
            <!-- ========== BOTÓN CLEAR (ROJO) ========== -->
            <button id="btnClear" class="circular-btn btn-clear">
                <span class="local-icon btn-icon" aria-hidden="true"><svg focusable="false"><use href="#icon-delete"></use></svg></span>
                <span class="btn-label">Clear</span>
            </button>

            <!-- ========== BOTÓN CSV (VERDE) ========== -->
            <button id="btnCSV" class="circular-btn btn-csv">
                <span class="local-icon btn-icon" aria-hidden="true"><svg focusable="false"><use href="#icon-table"></use></svg></span>
                <span class="btn-label">.CSV</span>
            </button>
        </div>
    </div>

    </main>

    <div class="footer">by: Luciano Aromi</div>

    <script>
        document.getElementById('btnCSV').addEventListener('click', function () {
            window.location.href = '/csv';
        });

        document.getElementById('btnClear').addEventListener('click', function () {
            if (confirm('¿Seguro que deseas borrar TODO el historial del CSV?')) {
                let key = prompt('Clave de borrado del historial:');
                if (key === null) return;
                if (!/^[\x21-\x7E]{1,64}$/.test(key)) {
                    alert('Ingresá una clave de 1 a 64 caracteres ASCII sin espacios.');
                    return;
                }
                const operation = fetch('/clearcsv', {
                    method: 'POST', headers: {Authorization: `Bearer ${key}`}, cache: 'no-store'
                });
                key = '';
                operation
                    .then(r => {
                        if (!r.ok) throw new Error('Error al borrar CSV');
                        alert('Historial CSV borrado correctamente.');
                    })
                    .catch(() => alert('Error al borrar el CSV.'));
            }
        });
    </script>
</body>
</html>



<!-- ============================================================================================= -->


)rawliteral"));

  PERF_HTTP_PHASE(Cierre);
  client.stop();
}
