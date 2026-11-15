#pragma once

// Codigos de lluvia presente de WeatherAPI; se excluyen "possible", "patchy"
// y "at times" cuando precip_mm es cero para reducir falsos positivos.
// Lista oficial: https://www.weatherapi.com/docs/weather_conditions.json
enum class RainCriterion { None, Measured, Condition };

inline bool isCurrentRainCode(int code) {
  switch (code) {
    case 1153: case 1168: case 1171: // llovizna
    case 1183: case 1189: case 1195: // lluvia continua
    case 1198: case 1201:             // lluvia helada
    case 1240: case 1243: case 1246: // chubascos
    case 1276:                        // lluvia con tormenta
      return true;
    default:
      return false;
  }
}

inline RainCriterion currentRainCriterion(float precipMm, int conditionCode) {
  if (precipMm > 0.0f) return RainCriterion::Measured;
  return isCurrentRainCode(conditionCode) ? RainCriterion::Condition : RainCriterion::None;
}
