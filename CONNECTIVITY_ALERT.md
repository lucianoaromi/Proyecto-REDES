# Alerta de conectividad

El monitor se habilita después de obtener IPv4 y cerrar el portal. Durante
WiFiManager permanece suspendido. Tiene un margen inicial de 30 segundos.
Wi-Fi o IPv4 ausentes durante 3 segundos confirman la desconexión después de
ese margen. La reconexión sigue a cargo del firmware y WiFiManager existentes.

Con Wi-Fi se realizan consultas DNS A de example.com por UDP a 1.1.1.1 y, si
falla, a 8.8.8.8. Cada destino dispone de 1200 ms. El proceso se atiende desde
loop(), sin esperas activas ni TLS adicional. Las respuestas deben coincidir
en origen, puerto, identificador y pregunta y tener una respuesta DNS exitosa.
Una ronda falla solo si ambos destinos fallan. Tres rondas fallidas confirman
pérdida externa. Las rondas normales se separan 15 segundos desde su finalización.
Tras una conexión confirmada, la detección externa tarda aproximadamente
37–53 segundos, más el tiempo que puedan ocupar operaciones del firmware.

Las conexiones TLS autenticadas de Telegram y las respuestas HTTP de WeatherAPI
aportan evidencia positiva, incluso cuando el servicio responde con un error
HTTP. Una falla aislada de WeatherAPI no cuenta como pérdida de Internet.
Dos muestras exitosas confirman disponibilidad o recuperación. Durante una
alarma las rondas se separan 5 segundos, por lo que la recuperación normalmente
se confirma en 5–13 segundos. Una confirmación se aplica a las salidas al
siguiente paso de loop().

La prioridad de salida es manual, alerta y automatismos. La alerta usa un
Ticker de 500 ms que alterna ambos LEDs y suspende los tres Ticker de lluvia.
D7 conserva PWM 32/255. Los callbacks pendientes comprueban la prioridad antes
de escribir. En manual, el Ticker de alerta deja las salidas al control del
usuario. Al volver a automático durante la falla reaparece la alerta.
Al recuperar conectividad se restaura D6 con la temperatura almacenada y D7
con el estado de lluvia/pronóstico vigente. El pronóstico conserva su caducidad
existente y puede dejar de estar disponible durante una falla prolongada.

Solo se registran transiciones con el prefijo [RED]. Las pruebas nativas usan
transportes, GPIO y temporizadores simulados. Las pruebas físicas deben
desconectar el AP, cortar la WAN conservando el AP, restaurar cada conexión,
probar cortes breves, manual ON/OFF y comprobar HTTP local y DHT durante la
falla. Comparar los tiempos con los registros de [RED] y observar ambos LEDs.

DNS externo es una comprobación de alcance de red, con limitaciones. Un firewall
que bloquee ambos DNS puede producir una alarma aunque permita otros servicios.
Un portal cautivo que intercepte DNS puede responder sin ofrecer acceso general.
Una conexión TLS válida reciente o posterior aporta comprobación adicional.
Las operaciones HTTPS y HTTP síncronas existentes pueden demorar el procesamiento
del monitor. La latencia y el pico de heap durante TLS requieren medición en placa.
