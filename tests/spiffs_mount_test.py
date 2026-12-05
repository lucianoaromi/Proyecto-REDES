"""Ejecuta el bloque real de montaje de setup() con una particion simulada."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--compiler", required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
source = (root / "ESP8266_DHT22/ESP8266_DHT22.ino").read_text(encoding="utf-8")
setup = source.split("void setup() {", 1)[1].split("// HTTP y NTP se inician", 1)[0]
mount = "  SPIFFSConfig" + setup.split("  SPIFFSConfig", 1)[1]

prefix = r'''
#include <cassert>
#include <iostream>
#include <string>
#define F(text) text
struct SPIFFSConfig {
  bool autoFormat;
  explicit SPIFFSConfig(bool enabled = true) : autoFormat(enabled) {}
};
struct FakeSPIFFS {
  bool acceptsConfig = true, mountable = true, autoFormat = true;
  int configCalls = 0, beginCalls = 0, formatCalls = 0;
  std::string partition = "historial existente y metadatos";
  bool setConfig(const SPIFFSConfig &config) {
    ++configCalls;
    if (!acceptsConfig) return false;
    autoFormat = config.autoFormat;
    return true;
  }
  bool begin() {
    ++beginCalls;
    assert(configCalls == 1);
    if (mountable) return true;
    // Modela la rama peligrosa del Core 3.1.2. El firmware debe impedirla.
    if (autoFormat) {
      ++formatCalls;
      partition.clear();
      return true;
    }
    return false;
  }
} SPIFFS;
struct FakeSerial {
  std::string log;
  void println(const char *text) { log += text; log += '\n'; }
} Serial;
bool spiffsOk = false, csvReady = false, csvReadable = false;
int logInitializations = 0;
bool historyValid = true;
void iniciarLog() { ++logInitializations; csvReady = csvReadable = historyValid; }
bool continued = false;
void bootStorage() {
'''
suffix = r'''
  continued = true;
}
void scenario(bool accepts, bool mountable, const std::string &partition, bool valid = true) {
  SPIFFS = FakeSPIFFS{};
  SPIFFS.acceptsConfig = accepts;
  SPIFFS.mountable = mountable;
  SPIFFS.partition = partition;
  Serial.log.clear();
  logInitializations = 0;
  historyValid = valid;
  continued = false;
  spiffsOk = csvReady = csvReadable = true;
  bootStorage();
  assert(continued);
  assert(SPIFFS.configCalls == 1);
  assert(SPIFFS.beginCalls == (accepts ? 1 : 0));
  assert(SPIFFS.formatCalls == 0 && SPIFFS.partition == partition);
  const bool success = accepts && mountable;
  assert(spiffsOk == success);
  assert(csvReady == (success && valid) && csvReadable == (success && valid));
  assert(logInitializations == (success ? 1 : 0));
  if (!success) {
    assert(Serial.log.find("sin formatear") != std::string::npos);
    assert(Serial.log.find("inicializacion explicita") != std::string::npos);
  }
}
int main() {
  scenario(true, true, "CSV legado y actual intactos");
  scenario(true, true, "activo y respaldo ambiguos", false);
  scenario(true, false, "particion ilegible con datos recuperables");
  scenario(true, false, ""); // Particion nueva sin sistema de archivos.
  scenario(false, true, "configuracion rechazada: no intentar montaje");
  std::cout << "PASS: montaje correcto, fallido, particion nueva y configuracion rechazada; sin formateo ni perdida, arranque continua.\n";
}
'''
args.output.mkdir(parents=True, exist_ok=True)
cpp = args.output / "spiffs_mount_under_test.cpp"
cpp.write_text(prefix + mount + suffix, encoding="utf-8")
binary = cpp.with_suffix(".exe")
if Path(args.compiler).stem.lower() == "cl":
    command = [args.compiler, "/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/utf-8",
               str(cpp), "/Fo:" + str(cpp.with_suffix(".obj")), "/Fe:" + str(binary)]
else:
    command = [args.compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", str(cpp), "-o", str(binary)]
subprocess.run(command, check=True)
subprocess.run([str(binary)], check=True)
