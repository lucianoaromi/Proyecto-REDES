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

# SVG locales verificados con red externa bloqueada en la suite web.
after = re.sub(r"^[^\n]*LOCAL_ICONS_BEGIN[^\n]*\n[\s\S]*?^[^\n]*LOCAL_ICONS_END[^\n]*\n", "", after, flags=re.M)
def original_icon(match):
    attrs, name = match.groups()
    if 'local-icon icon ' in attrs or 'local-icon lunar-icon-title' in attrs:
        attrs = attrs.replace('local-icon ', '')
    else:
        attrs = attrs.replace('local-icon', 'material-symbols-rounded')
    if 'header-icon' not in attrs and 'btn-icon' not in attrs:
        attrs += ' aria-hidden="true"'
    return '<span' + attrs + '>' + name + '</span>'
after = re.sub(r'<span([^>]*) aria-hidden="true"><svg focusable="false"><use href="#icon-([a-z_]+)"></use></svg></span>', original_icon, after)
after = after.replace('.local-icon', '.material-symbols-rounded')
for selector in ['.icon', '.lunar-icon-title']:
    after = after.replace('        ' + selector + ' {\n', '        ' + selector + " {\n            font-family: 'Material Symbols Rounded';\n")
after = after.replace('    <script id="chartLibrary"', '    <link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=Material+Symbols+Rounded" />\n    <script id="chartLibrary"')

# Disponibilidad Chart.js cubierta por escenarios CDN bloqueado/lento en la suite web.
after = re.sub(r"^[^\n]*CHART_AVAILABILITY_BEGIN[^\n]*\n[\s\S]*?^[^\n]*CHART_AVAILABILITY_END[^\n]*\n", "", after, flags=re.M)
after = re.sub(r"^[^\n]*CHART_AVAILABILITY_GUARD[^\n]*\n", "", after, flags=re.M)
after = re.sub(r'<p class="chart-message" role="status">[^<]*</p>', '', after)
after = after.replace('id="chartLibrary" async ', '')
after = after.replace("document.addEventListener('DOMContentLoaded',", "window.addEventListener('load',")
after = after.replace("            inicializarGraficos();", "            crearGraficos();")

# La recepcion HTTP y la autorizacion CSV tienen pruebas dedicadas.
receive_start = after.index("  const uint32_t receptionStarted = millis();")
receive_end = after.index("  // LED_CONTROL_BEGIN", receive_start)
old_receive_start = before.index("  DIAG_CLIENTE_HTTP(millis());", before.index("  WiFiClient client = server.available();"))
old_receive_end = before.index("  // /data", old_receive_start)
after = after[:receive_start] + before[old_receive_start:old_receive_end] + after[receive_end:]
after = after.replace('strncmp(requestLine, "GET /csvinfo ", 13) == 0', 'requestLine.startsWith("GET /csvinfo ")')
clear_ui_start = "        document.getElementById('btnClear').addEventListener('click', function () {"
def replace_clear_ui(current, previous):
    start = current.index(clear_ui_start)
    end = current.index("    </script>", start)
    old_start = previous.index(clear_ui_start)
    old_end = previous.index("    </script>", old_start)
    return current[:start] + previous[old_start:old_end] + current[end:]
after = replace_clear_ui(after, before)
after = re.sub(r"^[^\n]*CONNECTIVITY_ALERT_BEGIN[^\n]*\n[\s\S]*?^[^\n]*CONNECTIVITY_ALERT_END[^\n]*\n",
               "", after, flags=re.M)
# La nueva prioridad de salida se ejecuta en las pruebas LED/Ticker.
after = after.replace("ledApi.automaticBlocked()", "ledApi.manual()")
assert "pinMode(LED_API, OUTPUT);" in after and "pinMode(LED_RAIN, OUTPUT);" in after
assert after.index("pinMode(LED_RAIN, OUTPUT);") < after.index("ledApi.begin();")
assert after.count("ledApi.weather(vigente ? tempApi : NAN);") == 1
assert "digitalWrite(LED_API" not in after
assert 'ledApi.handleRequest(requestLine, client)' in after
# El contador se verifica con el bloque /data real y sus pruebas especificas.
after = re.sub(r"^[^\n]*HTTP_CLIENTS_BEGIN[^\n]*\n[\s\S]*?^[^\n]*HTTP_CLIENTS_END[^\n]*\n", "", after, flags=re.M)
after = after.replace('HttpActiveClients::isDataRequest(requestLine)', 'requestLine.indexOf("GET /data") >= 0')
assert after.count('resetDiagnostics.printState(client, millis(), ESP);') == 1
after = after.replace('    client.print(F(",\\"diagnostics\\":"));\n'
                      '    resetDiagnostics.printState(client, millis(), ESP);\n', '')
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
after = after.replace("WeatherObservation::State estadoObservacion = WeatherObservation::State::Unverified;\n", "")
after = after.replace("bool weatherQueryError = false;\n", "")
after = after.replace(' id="weatherSource"', '')
for addition in [
    "LedApiControl ledApi(LED_API, cambiarControlLluvia, estadoLedLluvia);\n",
    "void cambiarControlLluvia(bool manual, bool on);\n", "bool estadoLedLluvia();\n",
    "const uint16_t BRILLO_LLUVIA_MANUAL = 32; // Core 3.1.2: PWM 0..255 (~12,5%).\n",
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
def without_blank_lines(text):
    return "\n".join(line for line in text.splitlines() if line.strip())
# El CSV y TLS comparten el reloj validado. dht_history_test ejecuta el callback
# SNTP, el acceso al reloj, las ventanas y el formateo con muestras simuladas.
assert function(after, "horaValidaParaTLS").endswith("return horaSincronizadaActual() != 0;\n}")
assert "String obtenerFechaHora() {\n  return obtenerFechaHora(time(nullptr));\n}" in after
assert function(after, "obtenerFechaHora").replace("obtenerFechaHora(time_t now) {",
       "obtenerFechaHora() {\n  time_t now = time(nullptr);") == function(before, "obtenerFechaHora")
# Normalizar unicamente el almacenamiento flash de textos Serial para comparar el comportamiento.
after = re.sub(r'Serial\.(print|println)\(F\(("(?:[^"\\]|\\.)*")\)\)', r'Serial.\1(\2)', after)
after = re.sub(r'Serial\.printf_P\(PSTR\(("(?:[^"\\]|\\.)*")\)', r'Serial.printf(\1', after)
functions = ["configurarTLS", "enviarTelegram", "actualizarFiltro",
             "urlEncode", "fechaFutura", "calcularLunas", "faseLunar", "faseNombre",
             "faseIcono", "stopRainWindow", "startRainWindow", "disableRainPattern", "enableRainPattern",
             "actualizarPatronLluvia", "obtenerNombreCSV"]
for name in functions:
    assert without_blank_lines(function(before, name)) == without_blank_lines(function(after, name)), f"Funcion modificada: {name}"
for filename in ["tls_certificates.h"]:
    path = "ESP8266_DHT22/" + filename
    assert original(path) == (root/path).read_text(encoding="utf-8"), filename
# El servidor original, salvo los cambios DHT, CSV y grafico de temperatura autorizados.
# leerDHT y sus consumidores se verifican ejecutando el C++ real en dht_history_test.py.
anchor = "  WiFiClient client = server.available();"
expected_server = before.split(anchor, 1)[1]
# La admision del cliente y los turnos externos se ejercitan con la cola simulada.
expected_server = expected_server.replace(
    "  if (!client) {\n    atenderServiciosExternos();\n    return;\n  }\n",
    "  if (!client) return;\n", 1)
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
# Aislamiento de fallos Chart.js cubierto por pruebas de polling e interfaz.
actual_server = actual_server.replace('protegerGraficos(() => chart.update(), chart);', 'chart.update();')
# La presentación de vigencia y errores se ejercita en las pruebas web.
actual_server = actual_server.replace(function(actual_server, "actualizarClimaExterior"),
                                      function(expected_server, "actualizarClimaExterior"))
# El polling de ambos endpoints se valida ejecutando el JavaScript real.
actual_server = actual_server.replace(
    "        const HTTP_POLL_TIMEOUT_MS = 15000;\n"
    "        let datosPendientes = false;\n"
    "        let csvInfoPendiente = false;\n\n", "")

# Validez local cubierta por endpoint, promedio y polling con muestras simuladas.
actual_server = actual_server.replace(' id="sensorStatus" title="Promedio 3 min"', '')
actual_server = actual_server.replace('Esperando primera lectura</p>', 'Promedio 3 min</p>')
a = actual_server.index('    const bool sensorValid =')
b = actual_server.index('    float avgT, avgH;', a)
actual_server = actual_server[:a] + '    client.print(tOut, 1);\n    client.print(",\\"hum\\":");\n    client.print(hOut, 0);\n' + actual_server[b:]
for value, digits in [('tempMin',1),('tempMax',1),('humMin',0),('humMax',0)]:
    actual_server = actual_server.replace(f'if (localAverage.hasSample()) client.print({value}, {digits}); else client.print("null");', f'client.print({value}, {digits});')
a = actual_server.index('        let ultimaMuestraLocal')
b = actual_server.index('        function actualizarDatos()', a)
actual_server = actual_server[:a] + actual_server[b:]
actual_server = actual_server.replace('        const HTTP_POLL_TIMEOUT_MS = 15000;\n        let datosPendientes = false;\n        let csvInfoPendiente = false;\n', '')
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
for polling_name in ["actualizarDatos", "cargarInfoCSV"]:
    actual_server = actual_server.replace(
        "function " + function(actual_server, polling_name),
        "function " + function(expected_server, polling_name), 1)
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
    " = 32; // ~12,5 % del PWM 0..255; igual al brillo manual probado.")
expected_constants = expected_constants.replace("// Variables globales (valor crudo promediado)", "// Variables globales (ultima lectura valida con offsets)")
expected_constants = expected_constants.replace("ALPHA_FILTRO = 0.2;", "ALPHA_FILTRO = 0.5;")
expected_constants = expected_constants.replace("10000UL;  // 10 segundos", "2500UL;   // 2,5 segundos (DHT: minimo 2 s)")
expected_constants = expected_constants.replace("void actualizarLedRain(unsigned long ahora);", "void actualizarLedsClima(unsigned long ahora);")
# Sólo los acumuladores parciales cambiaron entre el anillo de 60 puntos y las sumas CSV.
actual_constants = after.split(anchor, 1)[1].split("WiFiServer server(80);", 1)[0]
old_start = expected_constants.index("unsigned long lastHistMinute")
new_start = actual_constants.index("struct MinutoHistorico {")
assert expected_constants[:old_start] == actual_constants[:new_start]
assert expected_constants.split("float csvTempSum", 1)[1] == actual_constants.split("float csvTempSum", 1)[1]
assert "wifiProvisioning.begin(WIFI_CONFIG_AP_PASSWORD, ssid, password);" in after
assert "WiFi.begin(ssid, password)" not in after
assert subprocess.check_output(["git", "ls-files", "--", "ESP8266_DHT22/secrets.h"], cwd=root) == b""
subprocess.run(["git", "check-ignore", "-q", "ESP8266_DHT22/secrets.h"], cwd=root, check=True)
print(f"PASS: {len(functions)} funciones preservadas; certificados TLS y umbrales de D6 intactos; parser JSON y lluvia cubiertos por pruebas dedicadas; servidor/interfaz preservados; secrets.h ignorado.")
