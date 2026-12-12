# Detección de lluvia en D7

WeatherAPI se consulta cada 10 minutos mediante el endpoint `forecast.json` ya existente.
`RAIN_THRESHOLD_MM` está centralizado en `0,75 mm`. D7 se enciende de forma fija
cuando se cumplen simultáneamente `current.precip_mm >= RAIN_THRESHOLD_MM`
y `isCurrentRainCode(current.condition.code)`. Con precipitación suficiente
y un código que no confirma lluvia, se informa «Lluvia sin confirmar» cuando
el pronóstico no activa su patrón. Por ejemplo, 0,75 mm con
1087 (posibles tormentas eléctricas) o 1000 (despejado) no activan el encendido fijo.
Con una medición positiva inferior a 0,75 mm, la interfaz informa
«Precipitación bajo umbral» cuando el pronóstico está disponible y no activa su
patrón. Si `precip_mm` vale 0, los códigos de condición que
describen lluvia presente se conservan como información complementaria bajo umbral:
1153, 1168, 1171, 1183, 1189, 1195, 1198, 1201, 1240, 1243, 1246,
1276. Se excluyen códigos de lluvia posible, cercana o intermitente aunque
la precipitación alcance el umbral. Los códigos provienen de la
[lista oficial de WeatherAPI](https://www.weatherapi.com/docs/weather_conditions.json).
Una llovizna puede tener `precip_mm = 0` por el límite de medición o redondeo, pero
ese código por sí solo no anula el umbral ni activa D7.
Una precipitación desde el umbral acompañada por uno de los códigos admitidos
se muestra como «Lluvia reportada», con los milímetros recibidos.
La comparación es inclusiva (`>=`). Con el código 1183, 0,74 mm queda bajo
el umbral, mientras que 0,75 mm y 0,76 mm confirman lluvia actual.
El monitor serie muestra ambos resultados de validación, el criterio combinado,
el pronóstico y el estado de D7.

El pronóstico usa las próximas tres horas. Se solicita `days=2` para cubrir
medianoche en la misma petición HTTPS y `hour_fields` para limitar la respuesta
a `time_epoch`, `will_it_rain`, `chance_of_rain` y `precip_mm` por hora.
Se compara el intervalo de cada hora con `[ahora, ahora + 3 h)` en tiempo Unix,
incluida la parte restante de la hora actual. Basta una hora válida con
`will_it_rain == 1` y con probabilidad de al menos 75 % o precipitación de
al menos 0,4 mm. Las dos constantes están en `rain_forecast.h`.

La lluvia actual tiene prioridad y enciende D7 continuamente. Con solo
pronóstico, D7 parpadea cada 500 ms en ráfagas de 60 segundos cada 5 minutos.
El PWM automático es 32/255, el mismo
brillo que el modo manual; el [core ESP8266 3.1.2](https://arduino-esp8266.readthedocs.io/en/3.1.2/reference.html#analog-output)
define 0–255 por defecto. El modo manual conserva prioridad.

La ventana se recalcula con la hora NTP. Sin hora válida, tras un intento
fallido o al vencer los 10 minutos de vigencia, el pronóstico deja de activar
el parpadeo. Si faltan horas y ninguna hora válida indica lluvia, la interfaz
informa «Pronóstico 3 h no disponible» en lugar de asumir que la ventana
está seca. Un cuerpo válido permite actualizar las mediciones actuales aunque
el pronóstico no esté disponible. Un fallo HTTP, TLS o de integridad del JSON
conserva las últimas mediciones válidas.

El lector recorre el flujo HTTPS hora por hora. ArduinoJson 6.21.6 decodifica
los valores numéricos seleccionados y se conservan hasta cinco horas en RAM
entre consultas. Se comprueba el cuerpo completo antes de publicar los datos.
Con menos de 2.048 bytes de heap libre o sin hora válida, se omite el pronóstico.
El monitor serie distingue falta de memoria, errores del cuerpo y cobertura
insuficiente.

La observación de WeatherAPI puede diferir de la lluvia en el punto donde está
el ESP8266; un episodio breve puede comenzar y terminar entre consultas. Un
LED fijo no equivale a un pluviómetro local. Para comprobarlo físicamente,
registrar durante lluvia real `precip_mm`, `condition.code`, criterio, modo y
estado de D7, junto con hora de consulta y observación local. Verificar también
que el LED sea visible en automático y que manual ON/OFF siga dominando.
El pronóstico horario describe la hora completa. WeatherAPI no precisa en qué
minuto lloverá dentro de una hora que solo se solapa en parte con la ventana.
