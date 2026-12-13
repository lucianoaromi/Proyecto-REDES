# Control local conjunto de D6 y D7

Implementado en `experiment/wifimanager`. No requiere bibliotecas nuevas.

- El switch **LEDs D6/D7**, en **Sensor local**, pasa a modo manual y enciende o
  apaga ambos LEDs en la misma petición HTTP.
- **Automático** restaura el control independiente según el último clima válido:
  D6 encendido desde 35 °C; D7 fijo con lluvia actual, con ráfagas ante pronóstico
  y apagado si no hay lluvia ni pronóstico.
- Las consultas meteorológicas continúan en manual y actualizan los datos, pero
  no escriben las salidas. Los tres Ticker se desarman y los callbacks y funciones
  automáticas comprueban el modo antes de actuar.
- Al volver a automático, el pronóstico inicia una nueva ráfaga de 60 segundos,
  con alternancia cada 500 ms y repetición cada cinco minutos, como al activar
  originalmente ese patrón. No se retoma una ráfaga a mitad de su fase.
  Repetir una orden de automático estando ya en automático no reinicia los Ticker.
- El modo reside en RAM. Al reiniciar vuelve a automático, con ambos apagados hasta
  recibir datos meteorológicos. No se escribe flash ni SPIFFS para este control.

## PWM y temporizadores

El Core ESP8266 3.1.2 instalado usa por defecto el rango PWM 0..255. El brillo
automático original de D7 permanece en **15/255** (~5,9%). En manual se usa
**32/255** (~12,5%) para aumentar la visibilidad sin llevarlo a conducción continua.
No se cambia el rango, la frecuencia PWM ni el nivel de tensión del GPIO.
D6 conserva HIGH/LOW.

`Ticker::detach()` desarma el temporizador SDK y elimina su callback en este core.
El modo manual se establece antes de desarmar los Ticker y aplicar las salidas.
Se protegen también las entradas de los callbacks, incluido uno pendiente al
comenzar la transición. Al salir de manual se limpian los indicadores del patrón
y se evalúan inmediatamente los datos de lluvia más recientes.

La luminosidad y la corriente admisible no pueden certificarse por software:
el repositorio no especifica las resistencias ni el circuito de cada LED.
La prueba física debe verificar resistencias limitadoras adecuadas y la corriente
de ambos LEDs encendidos. PWM reduce la corriente media, no la corriente de pico.

## Aviso sonoro

El buzzer usa **D8 (GPIO15)** y se atiende desde `loop()`. Emitirá un pitido al
entrar en lluvia actual confirmada y dos al entrar en pronóstico sin lluvia
actual confirmada. Los Ticker de D7 no disparan el buzzer. Una ventana seca
con observación vigente permite anunciar el próximo episodio. Si falla la
consulta, se pierde la conexión o el estado queda indeterminado, se cancela
la secuencia meteorológica y se conserva el último estado conocido para
evitar repetir el aviso al recuperar los datos.

El paso a **Manual ON** emite un solo pitido de prueba. El modo manual silencia
los avisos meteorológicos y sigue observando el estado del clima. Cambiar a
**Manual OFF** o **Automático** cancela la secuencia en curso. Repetir un PUT que
ya dejó los LEDs en Manual ON tampoco repite el sonido.

En el sketch se pueden configurar `BUZZER_ENABLED`, `BUZZER_FREQUENCY_HZ`
(3000 Hz), `BUZZER_DURATION_MS` (150 ms) y `BUZZER_GAP_MS` (180 ms de silencio).
`tone()` del Core 3.1.2 finaliza el pulso por duración. El bucle programa
el segundo pitido con `millis()`, por lo que una operación existente que ocupe
el bucle puede alargar la pausa. El generador de tonos comparte Timer1 con el
PWM del Core, pero solo desactiva el PWM del pin usado por el tono. El PWM
de D7 sigue en GPIO13 y sus Ticker usan temporizadores SDK.

**GPIO15 debe permanecer en LOW al encender o reiniciar el ESP8266**, porque
su nivel interviene en la selección del modo de arranque. Verificar que el
pull-down de la placa mantenga ese nivel con el circuito del buzzer conectado,
incluso si su fuente ya está encendida. Evitar drivers o módulos que eleven
GPIO15 durante el arranque. [Selección del modo de arranque (Espressif)](https://docs.espressif.com/projects/esptool/en/latest/esp8266/advanced-topics/boot-mode-selection.html)

**El consumo del buzzer sigue sin conocerse.** Antes de conectarlo, identificar
el componente y verificar su tensión nominal, polaridad y corriente. Usar D8
solo como señal de 3,3 V para un transistor o MOSFET adecuado. Alimentar el buzzer
desde una fuente acorde con sus especificaciones, unir las masas y evitar que
la tensión de alimentación de la carga llegue a GPIO15. Si la carga es inductiva
y carece de protección, usar un diodo de rueda libre. [Ficha técnica ESP8266EX](https://www.espressif.com/sites/default/files/documentation/0a-esp8266ex_datasheet_en.pdf)

Un transductor pasivo compatible reproduce la frecuencia de excitación. Un
buzzer activo suele generar su propio tono con alimentación continua y puede
responder de forma distinta al ser conmutado a 3000 Hz. El volumen depende
del transductor y de la amplitud de la señal dentro de sus especificaciones.
La frecuencia configura el tono, y el volumen solo puede regularse si el
hardware o su driver admiten ese ajuste.

## HTTP

| Solicitud | Resultado |
| --- | --- |
| `GET /led` | Consulta el estado sin modificarlo |
| `PUT /led?mode=manual&on=1` | D6 y D7 encendidos manualmente |
| `PUT /led?mode=manual&on=0` | D6 y D7 apagados manualmente |
| `PUT /led?mode=auto` | Ambos recuperan su control automático independiente |

Solicitudes sin cuerpo. Respuesta correcta: HTTP 200 y
`{"mode":"manual","on":true,"d6":true,"d7":true}`.
En automático las salidas pueden diferir, por ejemplo:
`{"mode":"auto","on":false,"d6":true,"d7":false}`.
`on` significa que **ambos** están encendidos; `d6` y `d7` indican cada salida.
En automático la etiqueta muestra **Automático** y el título del switch permite
consultar el estado individual. La consulta cada dos segundos es una instantánea;
no representa todas las alternancias de 500 ms del parpadeo.
Parámetros inválidos: HTTP 400 sin modificar las salidas ni Ticker. Métodos no admitidos: HTTP 405.
No se admiten parámetros adicionales, duplicados ni otra ordenación.
Las respuestas de `/led` incluyen `Cache-Control: no-store`.

`/data` conserva sus campos y agrega `led` con el mismo objeto de estado.
La actualización existente cada dos segundos sincroniza los navegadores.
El switch solo cambia al recibir un estado válido; permanece deshabilitado
durante la orden. Se descartan respuestas periódicas iniciadas antes o durante
esa orden. Un error HTTP, de red o de formato muestra **Sin confirmación** y
conserva la última indicación confirmada, hasta recuperar comunicación.
La orden tiene un timeout de ocho segundos en el navegador.

El estado confirma la salida ordenada por el firmware; no mide eléctricamente
los LEDs. Si se pierde una respuesta, la orden podría haberse ejecutado: la próxima
consulta reconciliará el estado. Un timeout del navegador no cancela una orden
que el ESP8266 llegue a recibir después.

## Verificación realizada

- Compilación NodeMCU (`esp8266:esp8266:nodemcuv2`), Core 3.1.2, con una copia
  temporal del sketch y `secrets.example.h` como credenciales ficticias.
- RAM estática: **35.872/80.192 bytes**; flash: **559.912/1.048.576 bytes**;
  IRAM y caché: **61.883/65.536 bytes**. No son mediciones del heap durante TLS.
- El controlador utiliza un pin, tres booleanos y dos punteros a funciones,
  sin asignaciones dinámicas propias ni bibliotecas adicionales.
- `led_control_test.cpp`: 114 comprobaciones con el controlador HTTP real y
  GPIO simulado: encendido, apagado, umbral, manual durante cambios del clima,
  retorno a automático, reinicio, métodos y parámetros inválidos.
- `rain_led_control_test.py`: 55 comprobaciones con funciones del sketch real,
  GPIO y Ticker simulados; PWM manual y automático, las dos salidas, callbacks
  pendientes, inmunidad al clima, restauración de lluvia actual, pronóstico,
  ventanas y repetición, prioridad de lluvia actual y reinicio.
- `weather_endpoint_test.py`: ocho respuestas del bloque `/data` real;
  conserva campos anteriores y comprueba el estado inicial de ambas salidas.
- `web_interface_test.cjs`: Edge/Playwright con servidor local simulado;
  manual/automático, confirmación demorada, error HTTP, fallo de red, JSON
  inválido, sincronización entre dos páginas y rechazo de respuestas anteriores a la orden.
  Cinco anchos entre 320 y 1280 px, sin desbordes ni solapamiento del control.
  Se conservan gráficas, clima, luna, CSV, tarjetas estáticas al hover y actualización cada dos segundos.
- También pasan las pruebas existentes de JSON (234 casos), WiFiManager
  (72 comprobaciones), DHT/historial/alertas (36), caché CSV, tiempos HTTP
  con diagnósticos activos e inactivos, y preservación del código ajeno a los LEDs.
- El compilador continúa informando advertencias en áreas existentes
  (SPIFFS, formatos y posibles valores meteorológicos sin inicializar).
  No se cargó firmware ni se probaron servicios con credenciales reales.

## Prueba pendiente en ESP8266

1. Cargar manualmente el firmware y abrir su IP desde la red local.
2. Confirmar **Automático** al arrancar. Verificar D6 según la temperatura
   exterior y 35 °C, y D7 según la lluvia actual/pronosticada.
3. Conmutar ON y OFF: comprobar que ambos LEDs resultan visibles y luego apagados.
   Verificar el circuito y la corriente antes de prolongar el encendido manual.
4. Mantener cada estado manual durante una consulta de WeatherAPI y por más de
   cinco minutos: ninguna ráfaga ni callback debe alterar las salidas.
   Volver a automático: comprobar el patrón correspondiente al último clima,
   incluidos los 60 segundos de ráfaga y su repetición a los cinco minutos
   cuando exista pronóstico. No modificar los datos meteorológicos reales para
   forzar la prueba: los escenarios ausentes quedan cubiertos solo por simulación.
5. Abrir otro navegador: debe reflejar el estado en la siguiente consulta
   de `/data`. Probar el botón **Automático** y reiniciar estando en manual.
6. Interrumpir la comunicación del navegador y comprobar el aviso de error;
   al recuperarla, verificar la reconciliación con el estado real.
7. Comprobar mediciones, gráficas, historial, portal WiFiManager y HTTPS.

Se conserva el servidor HTTP local sin autenticación: los equipos con acceso
al ESP8266 pueden controlar ambos LEDs. No se habilita CORS y las órdenes usan PUT,
evitando mutaciones por GET y formularios simples de otros sitios.
Las operaciones HTTPS síncronas existentes pueden demorar la atención HTTP;
este cambio no modifica sus tiempos ni prioridades. Dos navegadores que envíen
órdenes distintas se resuelven en el orden en que el dispositivo las procese.

## Contexto web de D6/D7

`GET /data` conserva sus campos y agrega `ledContext`:
`d6` (manual/unavailable/hot/normal), `d7`
(manual/unavailable/test/rain/forecast/dry), `criterion`
(none/precip/condition), `window` (ráfaga activa), `precip` (mm o null),
`code` (código WeatherAPI o null) y `threshold` (35 °C).
Los estados instantáneos siguen en `led.d6` y `led.d7`; fecha, temperatura,
validez y antigüedad se reutilizan de `weather`.

El motivo D6 procede del estado automático calculado por `LedApiControl`;
D7 utiliza los indicadores de lluvia y el criterio de `rain_detection.h`
guardados en la última respuesta válida. JavaScript solo traduce esos motivos.
No evalúa umbrales de precipitación ni códigos meteorológicos.

La tarjeta muestra únicamente dos líneas bajo el switch, una por LED, con
estado y motivo breve. No muestra fechas, códigos ni umbrales en este bloque;
esos datos permanecen en el JSON. En manual indica «Control manual» y en
automático diferencia temperatura normal/elevada, lluvia, pronóstico y ausencia
de datos. D7 se presenta como «Intermitente» durante todo el patrón, con
«Pronóstico (pausa)» entre ráfagas. Los datos antiguos se advierten en la misma
línea; el pronóstico antiguo continúa identificado como tal. Un fallo HTTP local
indica «Sin confirmar — Sin conexión». Tras una orden manual confirmada se informa inmediatamente
el modo; después de regresar a automático se espera el siguiente `/data` para
confirmar el motivo. No se agregan solicitudes ni escrituras en SPIFFS.

El estado de D7 es una muestra cada dos segundos, no una animación de todos
los destellos de 500 ms. El texto de pronóstico explica tanto la ráfaga como
la pausa de cuatro minutos. HTTPS puede retrasar el polling existente.

Para verificar en hardware: comparar el texto con el Monitor Serie y los LEDs,
probar ON/OFF manual y regreso a automático desde dos navegadores, esperar una
ráfaga y su pausa cuando exista pronóstico, y comprobar fecha/aviso tras un fallo
y una recuperación de WeatherAPI. Los casos meteorológicos no presentes deben
considerarse probados solo mediante simulación.

Validación de esta etapa: NodeMCU, Core 3.1.2 y ArduinoJson 6.21.6 compilan.
Frente a la versión previa con detección de lluvia: RAM global
36.872 → 37.028 bytes (+156), IRAM/caché 61.883 bytes (sin cambio), flash
566.228 → 571.552 bytes (+5.324). No son mediciones del heap bajo TLS real.
Pasan 21 respuestas del endpoint real, 55 verificaciones LED/Ticker, interfaz
en cinco anchos, 36 casos DHT/historial, 40 casos CSV, tiempos HTTP con y sin
diagnóstico y comparación de preservación. El navegador de pruebas imprimió
PASS y quedó esperando su cierre; se detuvo después de completar las aserciones.
