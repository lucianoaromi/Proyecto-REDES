"""Ejecuta las funciones DHT/filtro/historial y el bloque de alertas reales, sin placa ni red."""
import argparse
import os
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--compiler", required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
source = (root / "ESP8266_DHT22/ESP8266_DHT22.ino").read_text(encoding="utf-8")

def function(name):
    start = re.search(r"^(?:bool|void|String|time_t) " + name + r"\([^\n]*\) \{", source, re.M).start()
    return source[start:source.index("\n}", start) + 2]

globals_cpp = source[source.index("float TEMPERATURA ="):source.index("// LED + WeatherAPI")]
for name in ["OFFSET_TEMP", "OFFSET_HUM", "ALERTA_TEMP", "ALERT_INTERVAL", "MIN_TLS_TIME"]:
    globals_cpp += re.search(r"^const [^\n]*\b" + name + r"\s*=[^;]*;", source, re.M).group() + "\n"
read_loop = source.split("// 2) Lectura DHT + alerta\n", 1)[1].split("//-------------------------------------------------------------------------------------------------", 1)[0]
callback = re.search(r"  settimeofday_cb\(\[\]\(bool desdeSntp\).*?\n  \}\);", source, re.S).group()
prefix = r'''
#define PSTR(s) s
#define printf_P printf
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <string>
#include <vector>
using std::isnan;
#include "local_average.h"
LocalAverage localAverage;
struct String : std::string {
  using std::string::string;
  using std::string::operator=;
  String(float v, int = 0) : std::string(std::to_string(v)) {}
};
unsigned long ticks = 0, lastAlert = 0;
unsigned long millis() { return ticks; }
String alertaPendiente;
const time_t syncedBase = 1735693200; // 01/01/2025 01:00 UTC, aún 31/12 en Corrientes.
time_t epochBase = syncedBase;
uint64_t elapsedMs = 0;
time_t testTime(time_t*) { return epochBase + static_cast<time_t>(elapsedMs / 1000); }
#define time testTime
bool horaSincronizada = false;
void (*notifyClock)(bool) = nullptr;
void settimeofday_cb(void (*cb)(bool)) { notifyClock = cb; }
#define DIAG_MARCAR_NTP() ((void)0)
struct { template<class... T> void printf(const char*, T...) {} } Serial;
#define DIAG_EVENTO(...) ((void)0)
#define PERF_DHT_ATTEMPT() ((void)0)
struct FakeDHT {
  float t = 20, h = 50;
  int temperatureReads = 0, humidityReads = 0;
  bool syncDuringRead = false;
  float readTemperature() {
    ++temperatureReads;
    if (syncDuringRead) { notifyClock(true); syncDuringRead = false; }
    return t;
  }
  float readHumidity() { ++humidityReads; return h; }
} dht;
struct Row { String stamp; float t, h; uint32_t at; };
std::vector<Row> csv;
void agregarRegistroLog(const String& stamp, float t, float h) {
  csv.push_back({stamp, t, h, static_cast<uint32_t>(ticks)});
}
int checks = 0;
void check(bool ok, const char* message) {
  ++checks;
  if (!ok) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
bool near(float a, float b) { return std::fabs(a-b) < 0.001f; }
'''
suffix = r'''
void reset(bool synced = true, bool preserveFile = false) {
  localAverage = LocalAverage{};
  ticks = lastRead = lastAlert = 0;
  minutoGrafica = {}; minutoCsv = {}; intervaloCsvActivo = false;
  epochBase = syncedBase; elapsedMs = 0; horaSincronizada = false; notifyClock(synced);
  TEMPERATURA = HUMEDAD = 0;
  tempFiltrada = humFiltrada = NAN;
  tempMin = 200; tempMax = -100; humMin = 100; humMax = 0;
  csvTempSum = csvHumSum = 0;
  csvCount = 0; histCount = histIndex = 0;
  alertaPendiente.clear(); if (!preserveFile) csv.clear(); dht = FakeDHT{};
}
void after(uint32_t ms, float t, float h) {
  dht.t = t - OFFSET_TEMP; dht.h = h - OFFSET_HUM;
  elapsedMs += ms; ticks = static_cast<uint32_t>(ticks + ms); sample();
}
void reading(float t, float h) { after(READ_INTERVAL_MS + 1, t, h); }
void repeat(int n, float t, float h) { while (n-- > 0) reading(t,h); }

// Partiendo de la primera muestra habilitada, comprobamos la fila con las
// lecturas filtradas realmente adquiridas después del corte y un reloj independiente.
void checkNewWindow(float t, float h) {
  const auto rows = csv.size();
  const uint32_t start = static_cast<uint32_t>(ticks);
  double sumT = tempFiltrada, sumH = humFiltrada, meansT = 0, meansH = 0;
  unsigned count = 1;
  bool premature = false;
  for (int minute = 0; minute < 5; ++minute) {
    for (int i = 0; i < 24; ++i) {
      reading(t,h);
      if (minute != 4 || i != 23) premature |= csv.size() != rows;
      sumT += tempFiltrada; sumH += humFiltrada; ++count;
    }
    meansT += sumT/count; meansH += sumH/count;
    sumT = sumH = 0; count = 0;
  }
  check(!premature && csv.size() == rows + 1 && uint32_t(csv.back().at - start) == 120 * 2501,
        "primera fila tras cinco minutos de muestras posteriores");
  check(near(csv.back().t, float(meansT/5)) && near(csv.back().h, float(meansH/5)),
        "CSV usa solo sus cinco minutos habilitados");
  const time_t end = testTime(nullptr);
  char expected[20] = {};
  std::strftime(expected, sizeof(expected), "%d/%m/%Y %H:%M:%S", std::localtime(&end));
  check(csv.back().stamp == expected, "marca local del cierre");
}
int main() {
  registerClockCallback();
  check(READ_INTERVAL_MS == 2500 && READ_INTERVAL_MS >= 2000, "intervalo DHT");
  check(near(ALPHA_FILTRO, 0.5f), "alpha");
  check(HIST_MINUTE_INTERVAL == 60000 && CSV_SAVE_INTERVAL_MS == 300000, "periodos historicos");
  reset(); ticks = READ_INTERVAL_MS; sample();
  check(dht.temperatureReads == 0, "no lectura prematura");
  reset(); reading(20, 50);
  check(dht.temperatureReads == 1 && dht.humidityReads == 1, "una pareja de lecturas por ciclo");
  check(near(tempFiltrada,20) && near(humFiltrada,50), "primera muestra y offsets");
  reading(30,70);
  check(near(tempFiltrada,25) && near(humFiltrada,60), "escalon filtrado");
  const auto count = minutoGrafica.muestras;
  reading(NAN,10); reading(10,NAN); reading(NAN,NAN);
  check(near(TEMPERATURA,30) && near(HUMEDAD,70), "NaN conserva crudos");
  check(near(tempFiltrada,25) && near(humFiltrada,60), "NaN conserva filtro");
  check(minutoGrafica.muestras == count && near(tempMax,25) && near(humMax,60), "NaN no afecta historial/extremos");
  reset(); reading(NAN,50);
  check(isnan(tempFiltrada) && minutoGrafica.muestras == 0 && alertaPendiente.empty(), "primer fallo sin datos ni alerta");
  reading(20,150); check(near(HUMEDAD,100), "limite humedad alto");
  reading(20,-10); check(near(HUMEDAD,0), "limite humedad bajo");

  // Cinco minutos nominales: 24 muestras por minuto, dos invalidas por ventana.
  reset(); reading(20,40); float ft = 20, fh = 40, totalT = 0, totalH = 0;
  for (int minute = 0; minute < 5; ++minute) {
    float sumT = minute == 0 ? ft : 0, sumH = minute == 0 ? fh : 0; int valid = minute == 0 ? 1 : 0;
    for (int i = 0; i < 24; ++i) {
      float t = 20.0f + minute + static_cast<float>(i) / 10.0f;
      float h = 40.0f + minute + static_cast<float>(i) / 5.0f;
      if (i == 5 || i == 10) { reading(NAN,h); continue; }
      ft = isnan(ft) ? t : (t+ft)/2; fh = isnan(fh) ? h : (h+fh)/2;
      sumT += ft; sumH += fh; ++valid; reading(t,h);
    }
    check(histCount == minute+1 && minutoGrafica.muestras == 0, "un punto por minuto y reinicio acumulador");
    check(near(histTemp[minute],sumT/valid) && near(histHum[minute],sumH/valid), "promedio usa cantidad valida");
    totalT += sumT/valid; totalH += sumH/valid;
    check(csv.size() == (minute == 4 ? 1U : 0U), "un CSV a cinco minutos");
  }
  check(near(csv[0].t,totalT/5) && near(csv[0].h,totalH/5), "CSV promedio de cinco promedios");
  check(csvCount == 0 && near(csvTempSum,0), "CSV reinicia acumuladores");
  while (histCount < HOUR_POINTS) reading(25,50);
  for (int i=0;i<24;++i) reading(25,50);
  check(histCount == 60 && histIndex == 1, "historial circular conserva 60 puntos");

  reset(); reading(20,50); reading(NAN,50); reading(20,50);
  after(9999,20,50); after(10000,20,50);
  check(minutoGrafica.muestras == 4 && minutoCsv.muestras == 4, "un fallo aislado y pausas hasta 10 s conservan muestras");
  after(10001,30,70); sample();
  check(minutoGrafica.muestras == 1 && minutoCsv.muestras == 1 && near(tempFiltrada,25),
        "pausa mayor a 10 s sin duplicar y sin reiniciar el filtro");
  checkNewWindow(30,70);

  // Interrupción junto al cierre de la segunda fila. La primera fila y los
  // minutos ya visibles sobreviven tanto a cinco minutos como a varios períodos vacíos.
  for (int failures : {0, 120, 360}) {
    reset(); repeat(240,12,30);
    check(csv.size() == 1 && csvCount == 4, "hay una fila y cuatro minutos pendientes");
    const Row saved = csv[0]; const int points = histCount;
    repeat(failures,NAN,70);
    check(csv.size() == 1 && histCount == points, "cortes sin relleno ni filas nuevas");
    after(10001,32,70);
    check(histCount == points && near(histTemp[0],12) && csvCount == 0 &&
          minutoGrafica.muestras == 1 && near(minutoGrafica.sumaT,22), "recuperacion separa ventanas");
    checkNewWindow(32,70);
    check(csv[0].stamp == saved.stamp && csv[0].at == saved.at && csv[0].t == saved.t &&
          csv[0].h == saved.h, "fila previa intacta");
    // Escalón filtrado 12 -> 32 y 30 -> 70; primera media de 25 lecturas.
    check(near(histTemp[points],31.2f) && near(histHum[points],68.4f),
          "primer minuto recuperado usa solo muestras filtradas posteriores");
  }

  // Hora plausible sin callback SNTP; callback SNTP con hora de 1970.
  reset(false); repeat(135,10,30);
  check(csv.empty() && !intervaloCsvActivo && histCount == 5, "graficas siguen sin sincronizacion");
  epochBase = 0; notifyClock(true); repeat(5,10,30);
  check(csv.empty() && !horaValidaParaTLS(), "SNTP sin fecha plausible");
  epochBase = syncedBase; reading(30,70);
  check(csvCount == 0 && minutoCsv.muestras == 1 && histCount == 5, "NTP inicia su propio minuto");
  const unsigned graphSamples = minutoGrafica.muestras;
  check(graphSamples > 1 && near(minutoGrafica.sumaT,10.0f * (graphSamples-1) + 20.0f),
        "NTP conserva las muestras del minuto grafico ya abierto");
  checkNewWindow(30,70);
  check(csv[0].stamp.substr(0,10) == "31/12/2024", "zona local en el cambio de dia UTC");
  repeat(120,30,70);
  check(csv.size() == 2, "reloj sincronizado conserva la cadencia sin red ni nuevos callbacks");
  const Row oldRow = csv.back(); reset(false,true); epochBase = 0; repeat(180,12,30);
  check(csv.size() == 2 && csv.back().stamp == oldRow.stamp, "reinicio sin fecha conserva CSV previo");

  reset(false); repeat(50,12,30); repeat(140,NAN,30); notifyClock(true);
  repeat(140,NAN,30); check(csv.empty(), "NTP durante fallo DHT no abre registros");
  reading(32,70); checkNewWindow(32,70);
  reset(false); repeat(50,12,30); repeat(140,NAN,30); repeat(30,32,70);
  check(csv.empty(), "sensor recuperado antes de NTP");
  dht.syncDuringRead = true; reading(32,70);
  check(!intervaloCsvActivo, "sin retrofechar una adquisicion durante la sincronizacion");
  reading(32,70); checkNewWindow(32,70);
  repeat(58,10,30); epochBase = 0; reading(10,30);
  check(!intervaloCsvActivo, "hora que pierde plausibilidad interrumpe el periodo");
  epochBase = syncedBase; reading(30,70); checkNewWindow(30,70);

  reset(); ticks = lastRead = UINT32_MAX - 95000U; reading(20,50);
  checkNewWindow(20,50);

  reset(); reading(30,50); reading(40,50);
  check(near(tempFiltrada,35) && lastAlert == ticks && !alertaPendiente.empty(), "alerta a 35 tras primer escalon");
  const auto firstAlert = lastAlert;
  for (int i=0;i<119;++i) reading(40,50);
  check(lastAlert == firstAlert, "sin adelantar intervalo de alertas");
  reading(40,50);
  check(lastAlert > firstAlert && lastAlert-firstAlert > ALERT_INTERVAL, "alerta posterior a cinco minutos");
  std::cout << "PASS: " << checks << " verificaciones DHT, NaN, offsets, filtro, historial, CSV y alertas; C++ real, sin hardware.\n";
}
'''
args.output.mkdir(parents=True, exist_ok=True)
cpp = args.output / "dht_under_test.cpp"
cpp.write_text(prefix + globals_cpp + "\nvoid registerClockCallback() {\n" + callback + "\n}\n" +
               "\n".join(function(n) for n in ["horaSincronizadaActual", "horaValidaParaTLS",
               "actualizarFiltro", "leerDHT"]) + "\n" +
               source[source.index("String obtenerFechaHora("):source.index("//---", source.index("String obtenerFechaHora("))] +
               function("actualizarHistorial") +
               "\nvoid sample() { unsigned long ahora = millis();\n" + read_loop + "}\n" + suffix,
               encoding="utf-8")
binary = args.output / "dht_test.exe"
if Path(args.compiler).stem.lower() == "cl":
    # El firmware usa literales double en operaciones float; tolerar esos avisos MSVC.
    cmd = [args.compiler, "/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
           "/wd4244", "/wd4305", "/I" + str(root / "ESP8266_DHT22"),
           str(cpp), "/Fo:" + str(args.output / "dht_test.obj"), "/Fe:" + str(binary)]
else:
    cmd = [args.compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(root / "ESP8266_DHT22"), str(cpp), "-o", str(binary)]
subprocess.run(cmd, check=True)
subprocess.run([str(binary)], check=True, env={**os.environ, "TZ": "ART3"})
