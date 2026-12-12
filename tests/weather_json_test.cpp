// Pruebas nativas sin red: ejecutan el mismo parser y lector que el firmware.
#include "weather_json.h"
#include "rain_detection.h"
#include <cstdlib>
#include <iostream>
#include <string>

struct FakeClock {
  static uint32_t ticks;
  static uint32_t now() { return ticks; }
  static void idle() { ++ticks; }
};
uint32_t FakeClock::ticks = 0;

struct FakeClient {
  std::string body;
  size_t position = 0;
  bool keepOpen = false;
  uint32_t nextByte = 0;
  uint32_t byteDelay = 0;

  int available() const {
    return position < body.size() && static_cast<int32_t>(FakeClock::now() - nextByte) >= 0;
  }
  int read() {
    if (!available()) return -1;
    nextByte = FakeClock::now() + byteDelay;
    return static_cast<unsigned char>(body[position++]);
  }
  bool connected() const { return keepOpen || position < body.size(); }
};

static int cases = 0;
constexpr uint32_t midnight = 1794970800; // 18/11/2026 00:00 en Corrientes
constexpr uint32_t forecastNow = midnight - 1800;

static void require(bool value, const std::string &message) {
  if (!value) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

static bool same(const WeatherReadings &a, const WeatherReadings &b) {
  for (unsigned i = 0; i < sizeof(a.forecast.starts) / sizeof(a.forecast.starts[0]); ++i) {
    if (a.forecast.starts[i] != b.forecast.starts[i]) return false;
  }
  return a.temperature == b.temperature && a.currentPrecip == b.currentPrecip &&
      a.conditionCode == b.conditionCode && a.humidity == b.humidity &&
      a.observedAt == b.observedAt &&
      a.forecast.capturedAt == b.forecast.capturedAt && a.forecast.rainMask == b.forecast.rainMask;
}

static std::string fixture(const std::string &temp = "35", const std::string &precip = "0.85",
                           const std::string &will = "1", const std::string &chance = "75",
                           const std::string &daily = "0.4", int omit = -1,
                           const std::string &humidity = "64", const std::string &code = "1000") {
  const char *keys[] = {"temp_c", "precip_mm", "daily_will_it_rain",
                        "daily_chance_of_rain", "totalprecip_mm", "humidity"};
  std::string values[] = {temp, precip, will, chance, daily, humidity};
  std::string current, day;
  for (int i = 0; i < 6; ++i) {
    if (i == omit) continue;
    std::string &object = (i < 2 || i == 5) ? current : day;
    if (!object.empty()) object += ',';
    object += std::string("\"") + keys[i] + "\":" + values[i];
  }
  return "{\"current\":{" + current + ",\"condition\":{\"code\":" + code + "}},\"forecast\":{\"forecastday\":[{\"day\":{" + day + "}}]}}";
}

static WeatherReadings check(const std::string &label, FakeClient client, int length,
                             WeatherJsonStatus expected, uint32_t start = 0,
                             uint32_t now = forecastNow) {
  ++cases;
  FakeClock::ticks = start;
  if (start) client.nextByte = start;
  WeatherReadings previous = {-20, 9, 1000, 31, {}, 1794939300U};
  previous.forecast.capturedAt = forecastNow;
  previous.forecast.add(midnight, true);
  WeatherReadings output = previous;
  size_t bytesRead = 0;
  WeatherJsonStatus status = readWeatherResponse<FakeClient, FakeClock>(
      client, length, 3000, output, bytesRead, now);
  require(status == expected, label + " / estado " + std::to_string(static_cast<int>(status)));
  if (expected != WeatherJsonStatus::Ok) require(same(output, previous), label + " / estado anterior");
  require(bytesRead <= client.body.size(), label + " / longitud");
  if (expected == WeatherJsonStatus::Ok) require(bytesRead == client.body.size(), label + " / cuerpo completo");
  if (expected == WeatherJsonStatus::Timeout) {
    require(static_cast<uint32_t>(FakeClock::ticks - start) == 3000, label + " / plazo total");
  }
  return output;
}

static WeatherReadings check(const std::string &label, const std::string &body,
                             WeatherJsonStatus expected) {
  FakeClient client;
  client.body = body;
  return check(label, client, static_cast<int>(body.size()), expected);
}

static std::string hour(const std::string &epoch, int will, int chance, const char *precip) {
  return "{\"time_epoch\":" + epoch + ",\"will_it_rain\":" + std::to_string(will) +
      ",\"chance_of_rain\":" + std::to_string(chance) + ",\"precip_mm\":" + precip + "}";
}

static std::string hourlyFixture(const std::string &today, const std::string &tomorrow) {
  return "{\"current\":{\"temp_c\":35,\"precip_mm\":0.08,\"humidity\":64,"
         "\"condition\":{\"code\":1000}},\"forecast\":{\"forecastday\":[{"
         "\"day\":{\"daily_will_it_rain\":1,\"daily_chance_of_rain\":100,\"totalprecip_mm\":20},"
         "\"hour\":[" + today + "]},{\"hour\":[" + tomorrow + "]}]}}";
}

int main() {
  require(RAIN_THRESHOLD_MM == 0.75f, "umbral configurado de lluvia actual: 0,75 mm");
  require(currentRainCriterion(0, 1000) == RainCriterion::None, "sin lluvia");
  require(currentRainCriterion(0, 1030) == RainCriterion::None, "niebla no es lluvia");
  require(currentRainCriterion(0, 1063) == RainCriterion::None, "lluvia posible no es actual");
  require(currentRainCriterion(0, 1150) == RainCriterion::None, "llovizna dispersa no es confirmacion local");
  require(currentRainCriterion(0, 1153) == RainCriterion::Condition, "llovizna informativa sin acumulado");
  require(currentRainCriterion(0, 1183) == RainCriterion::Condition, "lluvia ligera informativa sin acumulado");
  require(currentRainCriterion(0, 1189) == RainCriterion::Condition, "lluvia moderada informativa");
  require(currentRainCriterion(0, 1195) == RainCriterion::Condition, "lluvia intensa informativa");
  require(currentRainCriterion(0, 1240) == RainCriterion::Condition, "chubasco informativo");
  require(currentRainCriterion(0, 1276) == RainCriterion::Condition, "tormenta informativa");
  require(currentRainCriterion(0, 1273) == RainCriterion::None, "tormenta con lluvia dispersa no confirma lluvia local");
  require(currentRainCriterion(0, 1186) == RainCriterion::None, "lluvia intermitente no confirma lluvia actual");
  require(currentRainCriterion(0.02f, 1000) == RainCriterion::BelowThreshold, "0,02 mm bajo umbral");
  require(currentRainCriterion(0.07f, 1000) == RainCriterion::BelowThreshold, "0,07 mm bajo umbral");
  for (float precip : {0.02f, 0.08f, 0.09f, 0.10f, 0.15f, 0.19f, 0.20f, 0.50f, 0.74f}) {
    for (int code : {1000, 1087, 1183}) {
      require(currentRainCriterion(precip, code) == RainCriterion::BelowThreshold,
          "precipitacion inferior a 0,75 mm no confirma lluvia");
    }
  }
  for (float precip : {0.75f, 0.76f, 1.00f, 2.00f, 5.00f}) {
    require(currentRainCriterion(precip, 1000) == RainCriterion::Unconfirmed, "despejado no confirma lluvia");
    require(currentRainCriterion(precip, 1087) == RainCriterion::Unconfirmed, "tormenta posible no confirma lluvia");
    require(currentRainCriterion(precip, 1183) == RainCriterion::Measured, "precipitacion y lluvia ligera");
  }
  require(currentRainCriterion(0.75f, 1189) == RainCriterion::Measured, "0,75 mm y lluvia moderada: limite inclusivo");
  require(currentRainCriterion(0.05f, 1195) == RainCriterion::BelowThreshold, "lluvia intensa bajo umbral");
  for (int code : {1153, 1168, 1171, 1183, 1189, 1195, 1198, 1201, 1240, 1243, 1246, 1276}) {
    require(isCurrentRainCode(code), "codigo de lluvia presente conservado");
    require(currentRainCriterion(0.74f, code) == RainCriterion::BelowThreshold, "codigo de lluvia no anula el limite inferior");
    require(currentRainCriterion(0.75f, code) == RainCriterion::Measured, "lluvia presente en el umbral inclusivo");
    require(currentRainCriterion(0.76f, code) == RainCriterion::Measured, "lluvia presente por encima del umbral");
    require(currentRainCriterion(0, code) == RainCriterion::Condition, "codigo sin precipitacion no confirma");
  }
  require(currentRainCriterion(0.02f, 1183) == RainCriterion::BelowThreshold, "codigo lluvia no anula umbral");
  require(currentRainCriterion(0.07f, 1153) == RainCriterion::BelowThreshold, "llovizna bajo umbral no activa D7");
  require(currentRainCriterion(0.75f, 1063) == RainCriterion::Unconfirmed, "ambos criterios obligatorios");
  const std::string valid = fixture();
  WeatherReadings expected = {35, 0.85f, 1000, 64, {}, 0};
  expected.forecast.capturedAt = forecastNow;
  require(same(check("current sin horas", valid, WeatherJsonStatus::Ok), expected), "valores exactos");
  WeatherReadings zero = {0, 0, 1000, 0, {}, 0};
  zero.forecast.capturedAt = forecastNow;
  require(same(check("ceros validos", fixture("0", "0", "0", "0", "0", -1, "0"), WeatherJsonStatus::Ok), zero),
          "ceros no confundidos con ausencia");
  require(check("temperatura negativa", fixture("-5.25"), WeatherJsonStatus::Ok).temperature == -5.25f,
          "temperatura negativa");
  const auto withObservation = [&](const std::string &value) {
    std::string body = valid;
    const auto start = body.find("{", body.find("\"current\""));
    body.insert(start + 1, "\"last_updated_epoch\":" + value + ",");
    return body;
  };
  require(check("epoch de observacion", withObservation("1794939300"),
      WeatherJsonStatus::Ok).observedAt == 1794939300U, "epoch Unix sin conversion");
  for (const auto &invalid : {"null", "-1", "0", "true", "{}", "[]", "\"1794939300\"",
                              "1794939300.5", "1794939300000"}) {
    const auto reading = check("epoch opcional invalido", withObservation(invalid), WeatherJsonStatus::Ok);
    require(reading.observedAt == 0 && reading.temperature == expected.temperature &&
        reading.humidity == expected.humidity, "epoch invalido no descarta current");
  }
  FakeClient observationOnly;
  observationOnly.body = withObservation("1794939300");
  require(check("epoch con filtro de solo current", observationOnly, -1, WeatherJsonStatus::Ok, 0, 0).observedAt ==
      1794939300U, "guardar observacion aunque el pronostico use el filtro reducido");
  check("codigo de condicion ausente", "{\"current\":{\"temp_c\":20,\"precip_mm\":0,\"humidity\":50},\"forecast\":{\"forecastday\":[{\"day\":{\"daily_will_it_rain\":0,\"daily_chance_of_rain\":0,\"totalprecip_mm\":0}}]}}", WeatherJsonStatus::InvalidFields);
  check("codigo de condicion invalido", fixture("35", "0", "0", "0", "0", -1, "64", "\"rain\""), WeatherJsonStatus::InvalidFields);
  check("codigo de condicion cero", fixture("35", "0", "0", "0", "0", -1, "64", "0"), WeatherJsonStatus::InvalidFields);

  for (int i : {0, 1, 5}) {
    check("campo ausente " + std::to_string(i), fixture("35", "0.85", "1", "75", "0.4", i),
          WeatherJsonStatus::InvalidFields);
    for (const auto &bad : {"null", "\"35\"", "true", "{}", "[]"}) {
      std::string values[] = {"35", "0.85", "1", "75", "0.4", "64"};
      values[i] = bad;
      check("tipo invalido " + std::to_string(i) + " " + bad,
            fixture(values[0], values[1], values[2], values[3], values[4], -1, values[5]), WeatherJsonStatus::InvalidFields);
    }
  }
  check("precipitacion negativa", fixture("35", "-0.1"), WeatherJsonStatus::InvalidFields);
  check("temperatura no finita", fixture("1e100"), WeatherJsonStatus::InvalidFields);
  check("precipitacion no finita", fixture("35", "1e100"), WeatherJsonStatus::InvalidFields);

  check("humedad negativa", fixture("35", "0", "1", "75", "0.4", -1, "-1"), WeatherJsonStatus::InvalidFields);
  check("humedad mayor 100", fixture("35", "0", "1", "75", "0.4", -1, "101"), WeatherJsonStatus::InvalidFields);
  check("humedad fraccionaria", fixture("35", "0", "1", "75", "0.4", -1, "64.5"), WeatherJsonStatus::InvalidFields);
  require(check("humedad 100 valida", fixture("35", "0", "1", "75", "0.4", -1, "100"), WeatherJsonStatus::Ok).humidity == 100,
          "limite superior de humedad");

  for (size_t size = 0; size < valid.size(); ++size) {
    check("truncamiento " + std::to_string(size), valid.substr(0, size), WeatherJsonStatus::InvalidJson);
  }
  check("JSON invalido", "{not-json}", WeatherJsonStatus::InvalidJson);
  check("objeto vacio", "{}", WeatherJsonStatus::InvalidFields);
  check("basura posterior", valid + "garbage", WeatherJsonStatus::IncompleteBody);
  check("dos documentos", valid + valid, WeatherJsonStatus::IncompleteBody);
  check("espacios posteriores", valid + " \r\n\t", WeatherJsonStatus::Ok);
  std::string spaced;
  for (char c : valid) {
    spaced += c;
    if (c == ':') spaced += " \n ";
  }
  check("espacios JSON", spaced, WeatherJsonStatus::Ok);

  // Las claves homonimas horarias preceden a current y los campos utiles estan despues de 8 KiB.
  const std::string large = "{\"forecast\":{\"forecastday\":[{\"hour\":[{\"temp_c\":99,\"precip_mm\":99,"
      "\"unused\":\"" + std::string(24000, 'x') + "\"}],\"day\":{\"daily_will_it_rain\":1,"
      "\"daily_chance_of_rain\":75,\"totalprecip_mm\":0.4}}]},"
      "\"current\":{\"humidity\":64,\"condition\":{\"code\":1000},\"precip_mm\":0.85,\"temp_c\":35}}";
  require(same(check("mas de 24 KiB y orden distinto", large, WeatherJsonStatus::Ok), expected),
          "seleccion por estructura, no por primera coincidencia");
  check("corte en campo descartado", large.substr(0, 8192), WeatherJsonStatus::InvalidJson);

  const auto epoch = [](int hours) { return std::to_string(static_cast<int64_t>(midnight) + hours * 3600); };
  const auto dry = [&](int h) { return hour(epoch(h), 0, 0, "0"); };
  const std::string end = "," + dry(1) + "," + dry(2);
  const auto forecast = [&](const char *label, const std::string &today, const std::string &tomorrow,
                            RainForecastState state) {
    const auto result = check(label, hourlyFixture(today, tomorrow), WeatherJsonStatus::Ok);
    require(result.currentPrecip == 0.08f, "current se conserva con cualquier pronostico");
    require(result.forecast.stateAt(forecastNow) == state, label);
    return result.forecast;
  };
  const auto currentHour = forecast("fraccion de hora actual", hour(epoch(-1), 1, 75, "0"),
      dry(0) + end, RainForecastState::Rain);
  require(currentHour.stateAt(midnight) == RainForecastState::Dry, "la hora lluviosa termina a medianoche");
  forecast("lluvia a medianoche por mm", dry(-1), hour(epoch(0), 1, 74, "0.4") + end, RainForecastState::Rain);
  forecast("tercera hora posterior a medianoche", dry(-1), dry(0) + "," + dry(1) + "," +
      hour(epoch(2), 1, 75, "0"), RainForecastState::Rain);
  const auto later = forecast("lluvia pasada y futura fuera de ventana, diario alto",
      hour(epoch(-2), 1, 100, "1") + "," + dry(-1),
      dry(0) + end + "," + hour(epoch(3), 1, 100, "1"), RainForecastState::Dry);
  require(later.stateAt(midnight) == RainForecastState::Dry, "frontera final exclusiva");
  require(later.stateAt(midnight + 1) == RainForecastState::Rain, "la ventana avanza");
  require(later.stateAt(forecastNow - 1) == RainForecastState::Unavailable, "reloj corregido hacia atras");
  forecast("flag obligatorio", dry(-1), hour(epoch(0), 0, 100, "1") + end, RainForecastState::Dry);
  forecast("umbrales insuficientes", dry(-1), hour(epoch(0), 1, 74, "0.39") + end, RainForecastState::Dry);
  forecast("segundo dia ausente", dry(-1), "", RainForecastState::Unavailable);
  forecast("pronostico parcial con hora lluviosa valida", "", hour(epoch(0), 1, 75, "0"), RainForecastState::Rain);
  for (const auto &invalid : {hour("0", 1, 100, "1"), hour("-1", 1, 100, "1"), hour("\"1794970800\"", 1, 100, "1"),
                              hour(epoch(0), 2, 100, "1"), hour(epoch(0), 1, 101, "1"),
                              hour(epoch(0), 1, 100, "-1"), hour(epoch(0), 1, 100, "1e100"),
                              "{\"time_epoch\":" + epoch(0) + ",\"will_it_rain\":1,\"chance_of_rain\":100}"}) {
    forecast("hora invalida o incompleta", dry(-1), invalid + end, RainForecastState::Unavailable);
  }
  std::string fullToday, fullTomorrow;
  for (int h = -24; h < 24; ++h) {
    auto &day = h < 0 ? fullToday : fullTomorrow;
    if (!day.empty()) day += ",";
    day += dry(h);
  }
  forecast("48 horas filtradas", fullToday, fullTomorrow, RainForecastState::Dry);
  forecast("capacidad de hasta 50 horas filtradas", dry(-25) + "," + fullToday,
      fullTomorrow + "," + dry(24), RainForecastState::Dry);
  const auto reorderedHour = "{\"ignored\":[],\"precip_mm\":0.4,\"chance_of_rain\":4,"
      "\"will_it_rain\":1,\"time_\\u0065poch\":" + epoch(1) + "}";
  const auto reordered = "{\"forecast\":{\"unknown\":{},\"forecastday\":[{\"hour\":[" +
      dry(-1) + "],\"date\":\"2026-11-17\"},{\"hour\":[" + dry(0) + "," +
      reorderedHour + "," + dry(2) + "," + dry(3) + "]}]},\"metadata\":{\"current\":99,"
      R"json("opaque":[[],{},"escaped \n \" \u00F3",null,1.25E-3]},)json"
      "\"curre\\u006et\":{\"humidity\":64,\"condition\":{\"code\":1000},"
      "\"last_updated_epoch\":1794939300,\"precip_mm\":0.08,\"temp_c\":35}}";
  const auto reorderedResult = check("campos reordenados y claves escapadas", reordered, WeatherJsonStatus::Ok);
  require(reorderedResult.observedAt == 1794939300U &&
      reorderedResult.forecast.stateAt(forecastNow) == RainForecastState::Rain,
      "la hora de lluvia del segundo dia permanece disponible");
  require(reorderedResult.forecast.stateAt(midnight + 2 * FORECAST_HOUR_SECONDS) ==
      RainForecastState::Unavailable, "no se declara seca una ventana posterior sin cobertura");
  for (const std::string bad : {"[1,]", "{\"a\":}", "1e+", "01", "\"bad\\x\"", "\"bad\\u00xz\""}) {
    const auto malformed = valid.substr(0, valid.size() - 1) + ",\"unknown\":" + bad + "}";
    check("JSON invalido en campo descartado", malformed, WeatherJsonStatus::InvalidJson);
  }
  check("current duplicado", valid.substr(0, valid.size() - 1) + ",\"current\":null}", WeatherJsonStatus::InvalidJson);
  check("profundidad excesiva", valid.substr(0, valid.size() - 1) + ",\"extra\":" +
      std::string(10, '[') + "0" + std::string(10, ']') + "}", WeatherJsonStatus::InvalidJson);
  const auto damaged = reordered.substr(0, reordered.size() - 2);
  check("lluvia valida seguida de cuerpo truncado", damaged, WeatherJsonStatus::InvalidJson);
  FakeClient noTime;
  noTime.body = hourlyFixture(fullToday, fullTomorrow);
  const auto currentOnly = check("sin NTP o sin espacio", noTime, -1, WeatherJsonStatus::Ok, 0, 0);
  require(currentOnly.currentPrecip == 0.08f &&
      currentOnly.forecast.stateAt(forecastNow) == RainForecastState::Unavailable, "solo current sin NTP");
  check("pronostico truncado en transporte", noTime.body.substr(0, noTime.body.size() - 10), WeatherJsonStatus::InvalidJson);

  FakeClient client;
  client.body = valid;
  client.keepOpen = true;
  check("longitud conocida sin esperar cierre", client, static_cast<int>(valid.size()), WeatherJsonStatus::Ok);
  check("servidor no cierra sin longitud", client, -1, WeatherJsonStatus::Timeout);
  client.keepOpen = false;
  check("longitud desconocida con cierre", client, -1, WeatherJsonStatus::Ok);
  check("cuerpo menor al anunciado", client, static_cast<int>(valid.size() + 10), WeatherJsonStatus::IncompleteBody);
  check("longitud anunciada insuficiente", client, static_cast<int>(valid.size() - 1), WeatherJsonStatus::InvalidJson);
  client.nextByte = 4000;
  check("sin primer byte", client, -1, WeatherJsonStatus::Timeout);
  client.nextByte = 0;
  client.byteDelay = 40;
  check("goteo de bytes", client, -1, WeatherJsonStatus::Timeout);
  check("overflow de millis", client, -1, WeatherJsonStatus::Timeout, UINT32_MAX - 100);
  client.body = hourlyFixture(fullToday, fullTomorrow);
  client.byteDelay = 1;
  check("timeout global durante arreglo horario", client, static_cast<int>(client.body.size()), WeatherJsonStatus::Timeout);

  std::cout << "PASS: " << cases << " casos; current, ventana horaria, tipos, truncamientos, framing y timeout.\n";
}
