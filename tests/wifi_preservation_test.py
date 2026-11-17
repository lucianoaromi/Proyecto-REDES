"""Comparacion offline del prototipo con el commit de partida; no ejecuta red."""
from pathlib import Path
import re
import subprocess

root = Path(__file__).resolve().parents[1]
base = "53d8c0f"
def original(path):
    return subprocess.check_output(["git", "show", f"{base}:{path}"], cwd=root).decode("utf-8").replace("\r\n", "\n")

def function(source, name):
    match = re.search(r"\b" + name + r"\([^;{}]*\)\s*\{", source)
    assert match, name
    start = match.start()
    tokens = re.compile(r'R"rawliteral\([\s\S]*?\)rawliteral"|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/|[{}]')
    depth = 0
    for token in tokens.finditer(source, match.end() - 1):
        if token.group() == "{": depth += 1
        elif token.group() == "}":
            depth -= 1
            if depth == 0: return source[start:token.end()]
    raise AssertionError(name)

path = "ESP8266_DHT22/ESP8266_DHT22.ino"
before, after = original(path), (root/path).read_text(encoding="utf-8")
assert "pinMode(LED_API, OUTPUT);" in after and "pinMode(LED_RAIN, OUTPUT);" in after
assert after.index("pinMode(LED_RAIN, OUTPUT);") < after.index("ledApi.begin();")
assert after.count("ledApi.weather(tempApi);") == 1
assert "digitalWrite(LED_API" not in after
assert 'ledApi.handleRequest(requestLine.c_str(), client)' in after
# El contador se verifica con el bloque /data real y sus pruebas especificas.
after = re.sub(r"^[^\n]*HTTP_CLIENTS_BEGIN[^\n]*\n[\s\S]*?^[^\n]*HTTP_CLIENTS_END[^\n]*\n", "", after, flags=re.M)
after = after.replace('HttpActiveClients::isDataRequest(requestLine.c_str())', 'requestLine.indexOf("GET /data") >= 0')
after = after.replace("                .then(r => {\n                    if (!r.ok) throw new Error('Error HTTP /data');\n                    return r.json();\n                })", "                .then(r => r.json())")
# El CSV combinado tiene pruebas propias; comparar intacto el resto del servidor.
after = after.replace(function(after, "obtenerNombreCSV"), function(before, "obtenerNombreCSV"))
start_csv, end_csv = "  // /csv\n", "  // /clearcsv\n"
after = after.split(start_csv, 1)[0] + start_csv + before.split(start_csv, 1)[1].split(end_csv, 1)[0] + end_csv + after.split(end_csv, 1)[1]
after = after.replace("                    .then(r => {\n                        if (!r.ok) throw new Error('Error al borrar CSV');\n                        alert('Historial CSV borrado correctamente.');\n                    })", "                    .then(() => alert('Historial CSV borrado correctamente.'))")
# Las sondas temporales son sentencias independientes; comparar la logica sin ellas.
after = re.sub(r"^[ \t]*PERF_[^\n]*\n", "", after, flags=re.M)
# Las adiciones D6/D7 se ejecutan en las pruebas del controlador, lluvia e interfaz.
# Comparar todo el resto del servidor y la interfaz con las mismas protecciones.
after = re.sub(r"^[^\n]*LED_CONTROL_BEGIN[^\n]*\n[\s\S]*?^[^\n]*LED_CONTROL_END[^\n]*\n",
               "", after, flags=re.M)
after = after.replace('class="card-heading local-heading"', 'class="card-heading"')
# Conservar el nodo original de ubicación al retirar su contenedor visual.
after = re.sub(r'^[ \t]*<!-- WEATHER_OBSERVATION_BEGIN -->\n'
               r'[^\n]*class="weather-location-row"[^\n]*\n'
               r'[ \t]*(<div class="weather-location">[^\n]*)\n'
               r'[\s\S]*?^[ \t]*<!-- WEATHER_OBSERVATION_END -->\n',
               r'                \1\n', after, flags=re.M)
after = re.sub(r"^[^\n]*WEATHER_OBSERVATION_BEGIN[^\n]*\n[\s\S]*?^[^\n]*WEATHER_OBSERVATION_END[^\n]*\n",
               "", after, flags=re.M)
after = after.replace(
    "// Contexto de la ultima respuesta valida, exclusivamente informativo.\n"
    "float precipApi = NAN;\nint conditionCodeApi = 0;\n"
    "RainCriterion rainCriterionApi = RainCriterion::None;\n", "")
after = after.replace(
    "RainForecast pronosticoApi;\n"
    "RainForecastState estadoPronosticoApi = RainForecastState::Unavailable;\n", "")
after = after.replace("uint32_t weatherObservedAt = 0;\n", "")
for addition in [
    "LedApiControl ledApi(LED_API, cambiarControlLluvia, estadoLedLluvia);\n",
    "void cambiarControlLluvia(bool manual, bool on);\n", "bool estadoLedLluvia();\n",
    "const uint16_t BRILLO_LLUVIA_MANUAL = 64; // Core 3.1.2: PWM 0..255 (~25%).\n",
]:
    assert addition in after
    after = after.replace(addition, "")
for name in ["toggleRainLed", "stopRainWindow", "startRainWindow", "disableRainPattern",
             "enableRainPattern", "actualizarPatronLluvia"]:
    actual = function(after, name)
    normalized = re.sub(r"^  if \(ledApi.manual\(\)[^\n]*\n", "", actual, flags=re.M)
    normalized = normalized.replace("    rainLedState = true;\n", "")
    assert normalized == function(before, name), name
    after = after.replace(actual, normalized)
old_led = function(before, "actualizarClimaApi").split(
    "  // --------- LED DE TEMPERATURA ----------\n", 1)[1].split(
    "  DIAG_ESTADO(ServicioDiag::WeatherAPI", 1)[0]
assert "  ledApi.weather(tempApi);\n" in after
after = after.replace("  ledApi.weather(tempApi);\n", old_led)
def without_blank_lines(text):
    return "\n".join(line for line in text.splitlines() if line.strip())
functions = ["horaValidaParaTLS", "configurarTLS", "enviarTelegram",
             "actualizarFiltro", "actualizarHistorial",
             "obtenerFechaHora", "urlEncode", "fechaFutura", "calcularLunas", "faseLunar", "faseNombre",
             "faseIcono", "stopRainWindow", "startRainWindow", "disableRainPattern", "enableRainPattern",
             "actualizarPatronLluvia", "actualizarLedRain", "obtenerNombreCSV",
             "imprimirClimaExterior"]
for name in functions:
    assert without_blank_lines(function(before, name)) == without_blank_lines(function(after, name)), f"Funcion modificada: {name}"
for filename in ["tls_certificates.h"]:
    path = "ESP8266_DHT22/" + filename
    assert original(path) == (root/path).read_text(encoding="utf-8"), filename
# El servidor original, salvo los cambios DHT, CSV y grafico de temperatura autorizados.
# leerDHT y sus consumidores se verifican ejecutando el C++ real en dht_history_test.py.
anchor = "  WiFiClient client = server.available();"
expected_server = before.split(anchor, 1)[1]
# El encabezado meteorologico responsive se comprueba en las pruebas de interfaz.
after = re.sub(r"^[^\n]*WEATHER_HEADER_LAYOUT_BEGIN[^\n]*\n[\s\S]*?^[^\n]*WEATHER_HEADER_LAYOUT_END[^\n]*\n",
               "", after, flags=re.M)
expected_server = expected_server.replace("            .weather-status { margin-left: 42px; }\n", "")
# Retirada del hover de tarjetas autorizada en la etapa anterior.
expected_server = expected_server.replace("            transition: transform 0.25s, box-shadow 0.25s;\n", "")
expected_server = expected_server.replace(
    "        @media (hover: hover) {\n"
    "            .environment-card:hover { transform: translateY(-2px); box-shadow: 0 8px 22px rgba(0,0,0,0.15); }\n"
    "        }\n", "")
clear_begin, clear_end = "  // /clearcsv", "  // /csvinfo"
def without_clear_endpoint(text):
    return text.split(clear_begin, 1)[0] + clear_begin + clear_end + text.split(clear_end, 1)[1]
expected_server = without_clear_endpoint(expected_server)
start = expected_server.index("        let bufferTemp = [];")
end = expected_server.index("        function crearGraficos()", start)
expected_server = expected_server[:start] + expected_server[end:]
start = expected_server.index("                    bufferTemp.push(d.temp);")
end = expected_server.index("                    agregarPunto(tempChart", start)
expected_server = expected_server[:start] + expected_server[end:]
expected_server = expected_server.replace("tempSmoothed", "d.temp").replace("humSmoothed", "d.hum")
actual_server = without_clear_endpoint(after.split(anchor, 1)[1])
# Normalizar solo la presentación y campos del promedio de tres minutos.
actual_server = actual_server.replace(
    '    float avgT, avgH;\n    bool avgValid = localAverage.get(millis(), avgT, avgH);\n'
    '    client.print(",\\"tempAvg\\":");\n    if (avgValid) client.print(avgT, 1); else client.print("null");\n'
    '    client.print(",\\"humAvg\\":");\n    if (avgValid) client.print(avgH, 0); else client.print("null");\n', '')
actual_server = actual_server.replace(' <small style="font-size:10px;color:#aaa">Promedio 3 min</small>', '')
actual_server = actual_server.replace('class="card-subtitle">Promedio 3 min', 'class="card-subtitle">DHT22 · ESP8266')
actual_server = actual_server.replace("Number.isFinite(d.tempAvg) ? d.tempAvg.toFixed(1) : '--.-'", "d.temp.toFixed(1)")
actual_server = actual_server.replace("Number.isFinite(d.humAvg) ? d.humAvg.toFixed(0) : '--.-'", "d.hum.toFixed(0)")
actual_server = actual_server.replace(
    "function " + function(actual_server, "actualizarEscalaTemperatura"), "")
expected_server = expected_server.replace(
    "                    tempChart.options.scales.y.min = d.temp - 0.5;\n"
    "                    tempChart.options.scales.y.max = d.temp + 0.5;",
    "                    ESCALA_TEMPORAL();")
actual_server = actual_server.replace("                    actualizarEscalaTemperatura();",
                                      "                    ESCALA_TEMPORAL();")
# La escala de humedad se verifica en web_interface_test.cjs; normalizar solamente
# sus dos funciones, la division de 5 % y la sustitucion del ajuste por muestra.
for name in ["calcularEscalaHumedad", "actualizarEscalaHumedad"]:
    actual = function(actual_server, name)
    actual_server = actual_server.replace("function " + actual, "")
assert actual_server.count("                                stepSize: 5,\n") == 1
actual_server = actual_server.replace("                                stepSize: 5,\n", "")
expected_server = expected_server.replace(
    "                    humChart.options.scales.y.min = d.hum - 2;\n"
    "                    humChart.options.scales.y.max = d.hum + 2;",
    "                    ESCALA_HUMEDAD();")
actual_server = actual_server.replace("                    actualizarEscalaHumedad();",
                                      "                    ESCALA_HUMEDAD();")
def without_temp_chart(text):
    start = "            tempChart = new Chart(tctx, {"
    end = "            humChart = new Chart(hctx, {"
    return text.split(start, 1)[0] + "            GRAFICO_TEMPORAL;\n" + end + text.split(end, 1)[1]
assert without_blank_lines(without_temp_chart(expected_server)) == without_blank_lines(
    without_temp_chart(actual_server)), "Cambio no autorizado en servidor/interfaz"
# Mantener constantes originales salvo adquisicion DHT y brillo automatico D7 autorizados.
anchor = "const uint16_t BRILLO_LLUVIA"
expected_constants = before.split(anchor, 1)[1].split("WiFiServer server(80);", 1)[0]
expected_constants = expected_constants.replace(
    " = 15; ",
    " = 64; // ~25 % del PWM 0..255; igual al brillo manual probado.")
expected_constants = expected_constants.replace("// Variables globales (valor crudo promediado)", "// Variables globales (ultima lectura valida con offsets)")
expected_constants = expected_constants.replace("ALPHA_FILTRO = 0.2;", "ALPHA_FILTRO = 0.5;")
expected_constants = expected_constants.replace("10000UL;  // 10 segundos", "2500UL;   // 2,5 segundos (DHT: minimo 2 s)")
assert expected_constants == after.split(anchor, 1)[1].split("WiFiServer server(80);", 1)[0]
assert "wifiProvisioning.begin(WIFI_CONFIG_AP_PASSWORD, ssid, password);" in after
assert "WiFi.begin(ssid, password)" not in after
assert subprocess.check_output(["git", "ls-files", "--", "ESP8266_DHT22/secrets.h"], cwd=root) == b""
subprocess.run(["git", "check-ignore", "-q", "ESP8266_DHT22/secrets.h"], cwd=root, check=True)
print(f"PASS: {len(functions)} funciones preservadas; certificados TLS y umbrales de D6 intactos; parser JSON y lluvia cubiertos por pruebas dedicadas; servidor/interfaz preservados; secrets.h ignorado.")
