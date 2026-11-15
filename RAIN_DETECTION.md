# Detección de lluvia en D7

WeatherAPI se consulta cada 10 minutos mediante el endpoint `forecast.json` ya existente.
El firmware interpreta `current.precip_mm` como lluvia actual cuando es mayor que
0 mm. Si vale 0, acepta solo códigos de condición que describen lluvia presente:
1153, 1168, 1171, 1183, 1189, 1195, 1198, 1201, 1240, 1243, 1246,
1276. Se excluyen códigos de lluvia posible, cercana o intermitente
cuando no hay precipitación medida. Los códigos provienen de la
[lista oficial de WeatherAPI](https://www.weatherapi.com/docs/weather_conditions.json).
Una llovizna puede tener `precip_mm = 0` por el límite de medición o redondeo.

El pronóstico diario permanece separado: `daily_will_it_rain = 1` y además
`daily_chance_of_rain >= 75 %` o `totalprecip_mm >= 0,4 mm`. Lluvia actual
enciende D7 continuamente; solo pronóstico produce el parpadeo original; en
ausencia de ambos, D7 queda apagado. El PWM automático es 64/255, el mismo
brillo que el modo manual; el [core ESP8266 3.1.2](https://arduino-esp8266.readthedocs.io/en/3.1.2/reference.html#analog-output)
define 0–255 por defecto. El modo manual conserva prioridad.

Se exige `current.condition.code` numérico y positivo junto con los demás
campos validados. Un error HTTP, TLS, JSON o de campos deja los últimos valores
válidos; el monitor serie informa el resultado del intento, el criterio, D7
y el modo sin imprimir claves. No se hacen consultas adicionales.

La observación de WeatherAPI puede diferir de la lluvia en el punto donde está
el ESP8266; un episodio breve puede comenzar y terminar entre consultas. Un
LED fijo no equivale a un pluviómetro local. Para comprobarlo físicamente,
registrar durante lluvia real `precip_mm`, `condition.code`, criterio, modo y
estado de D7, junto con hora de consulta y observación local. Verificar también
que el LED sea visible en automático y que manual ON/OFF siga dominando.
