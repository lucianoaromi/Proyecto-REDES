// UI real extraida del sketch; servidor y mediciones simulados, sin ESP8266 ni claves.
// PLAYWRIGHT_MODULE_PATH permite usar Playwright instalado fuera del repositorio.
const { chromium } = require(process.env.PLAYWRIGHT_MODULE_PATH || 'playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');

(async () => {
    const source = fs.readFileSync(path.join(__dirname, '../ESP8266_DHT22/ESP8266_DHT22.ino'), 'utf8');
    const html = source.match(/R"rawliteral\(([\s\S]*?)\)rawliteral"/)[1];
    assert.doesNotMatch(html, /fonts\.googleapis|fonts\.gstatic|Material Symbols|material-symbols-rounded/);
    const output = process.env.WEB_TEST_OUTPUT || path.join(require('node:os').tmpdir(), 'redes-web-test');
    fs.mkdirSync(output, { recursive: true });
    const ledState = (mode, d6, d7 = d6) => ({ mode, on: d6 && d7, d6, d7 });
    const state = {
        weather: { valid: false, temp: null, hum: null, updated: null, observationStatus: 'unverified', queryError: false },
        temp: 26.8, hum: 52, offline: false, clears: 0, csvRequests: 0, clearFailure: false,
        led: ledState('auto', false), ledFailure: false, clients: { active: 1, limited: false }
    };
    const stamp = '18/10/2026 05:10:00';
    const payload = () => ({
        sampleId: Date.now() >>> 0, sampleAge: 0, temp: state.temp, hum: state.hum, tempAvg: state.tempAvg === undefined ? state.temp : state.tempAvg, humAvg: state.humAvg === undefined ? state.hum : state.humAvg, tmin: 24.1, tmax: 28.4, hmin: 48, hmax: 60,
        time: '18/10/2026 05:12:00', hcount: 3, histT: [26.2, 26.6, 26.8], histH: [51, 52, 52],
        moonIcon: '🌓', moonName: 'Cuarto creciente', nextNewMoon: '09/11/2026', nextFullMoon: '26/10/2026',
        weather: state.weather, led: state.led, clients: state.clients,
        ledContext: state.ledContext || { d6: 'unavailable', d7: 'unavailable', criterion: 'none', window: false, precip: null, code: null, threshold: 35 }
    });
    const server = http.createServer((req, res) => {
        if (req.url === '/') { res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' }); return res.end(html); }
        if (req.url.startsWith('/led?')) {
            assert.equal(req.method, 'PUT');
            if (state.ledFailure) { res.writeHead(503); return res.end('unavailable'); }
            const query = new URL(req.url, 'http://localhost').searchParams;
            state.led = query.get('mode') === 'auto' ?
                ledState('auto', state.weather.valid && state.weather.observationStatus === 'current' && state.weather.temp >= 35, false) :
                ledState('manual', query.get('on') === '1');
            res.writeHead(200, { 'Content-Type': 'application/json' });
            return res.end(JSON.stringify(state.led));
        }
        if (req.url === '/data') {
            res.writeHead(state.offline ? 503 : 200, { 'Content-Type': 'application/json' });
            return res.end(state.offline ? 'unavailable' : JSON.stringify(payload()));
        }
        if (req.url === '/csvinfo') { res.writeHead(200, { 'Content-Type': 'application/json' }); return res.end(JSON.stringify({ first: '18/10/2026', last: '18/10/2026' })); }
        if (req.url === '/csv') {
            state.csvRequests++;
            res.writeHead(200, { 'Content-Type': 'text/csv', 'Content-Disposition': 'attachment; filename="historial_prueba.csv"' });
            return res.end('FechaHora,TemperaturaLocal_C,HumedadLocal_pct,TemperaturaExterior_C,HumedadExterior_pct,FechaHoraWeatherAPI\r\n18/10/2026 05:10:00,26.8,52,,,\r\n01/11/2026 12:00:00,27.1,54,32.4,64,01/11/2026 11:55:00\r\n');
        }
        if (req.url === '/clearcsv') {
            assert.equal(req.method, 'POST');
            if (req.headers.authorization !== 'Bearer fixture-clear-password') {
                res.writeHead(403); return res.end('Solicitud de borrado rechazada.');
            }
            if (!state.clearFailure) state.clears++;
            res.writeHead(state.clearFailure ? 500 : 200);
            return res.end(state.clearFailure ? 'Error CSV' : 'CSV borrado correctamente');
        }
        res.writeHead(404); res.end();
    });
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    let browser;
    try {
        browser = await chromium.launch({ channel: 'msedge', headless: true });
        const context = await browser.newContext({ viewport: { width: 1280, height: 900 }, acceptDownloads: true });
        const page = await context.newPage();
        const errors = [];
        const requests = [];
        page.on('pageerror', error => errors.push(error.message));
        page.on('request', req => requests.push(req.url()));
        const dialogs = [];
        let clearPrompt = 'fixture-clear-password';
        let cancelClear = false;
        let cancelClearPrompt = false;
        page.on('dialog', dialog => {
            dialogs.push(dialog.message());
            if ((dialog.type() === 'confirm' && cancelClear) ||
                (dialog.type() === 'prompt' && cancelClearPrompt)) dialog.dismiss();
            else dialog.accept(dialog.type() === 'prompt' ? clearPrompt : undefined);
        });
        const chartDownload = page.waitForResponse(response => response.url().includes('cdn.jsdelivr.net/npm/chart.js'));
        await page.goto(`http://127.0.0.1:${server.address().port}`, { waitUntil: 'load' });
        const chartFixture = await (await chartDownload).body();
        await page.waitForFunction(() => typeof Chart !== 'undefined' && document.getElementById('temp').textContent === '26.8');
        await page.evaluate(() => document.fonts.ready);
        await page.evaluate(() => {
            window.originalTempUpdate = tempChart.update;
            tempChart.update = () => { throw new Error('simulated Chart.js rendering error'); };
            actualizarDatos();
        });
        await page.waitForFunction(() => !document.querySelector('#tempChart').parentElement.querySelector('.chart-message').hidden);
        assert.equal(await page.locator('#temp').textContent(), '26.8');
        assert.equal(await page.locator('#sensorStatus').textContent(), 'Mediciones disponibles');
        assert.equal(await page.locator('#httpClients').textContent(), 'Clientes activos: 1');
        await page.evaluate(() => { tempChart.update = window.originalTempUpdate; actualizarDatos(); });
        await page.waitForFunction(() => document.querySelector('#tempChart').parentElement.querySelector('.chart-message').hidden);
        assert.equal(await page.locator('.local-icon').count(), 12);
        assert.equal(await page.locator('.icon-sprite symbol').count(), 9);
        assert.equal(await page.locator('#weatherTemp').textContent(), '--');
        assert.equal(await page.locator('#weatherUpdated').textContent(), 'Sin datos');
        assert.equal(await page.locator('#weatherObserved').textContent(), 'sin hora');
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-label'), 'LEDs D6/D7');
        assert.equal(await page.locator('#httpClients').textContent(), 'Clientes activos: 1');
        state.clients = { active: 2, limited: false };
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('httpClients').textContent === 'Clientes activos: 2');
        state.clients = { active: 8, limited: true };
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('httpClients').textContent === 'Clientes activos: 8+');
        state.offline = true;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('httpClients').textContent === 'Clientes activos: sin conexión');
        state.offline = false;
        state.clients = { active: 1, limited: false };
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('httpClients').textContent === 'Clientes activos: 1');


        // El switch espera al ESP; no cambia optimistamente ni ante HTTP fallido.
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'false');
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · ON');
        assert.deepEqual(state.led, ledState('manual', true));
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · OFF');
        state.ledFailure = true;
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledError').textContent.includes('Sin confirmación'));
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'false');
        assert.deepEqual(state.led, ledState('manual', false));
        state.ledFailure = false;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => !document.getElementById('ledSwitch').disabled);
        await page.locator('#ledAuto').click();
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Automático');
        // En automatico cada salida es independiente; no afirmar que ambas estan ON.
        state.led = ledState('auto', true, false);
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('ledSwitch').title === 'D6 ON · D7 OFF');
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'false');
        state.led = ledState('auto', false, true);
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('ledSwitch').title === 'D6 OFF · D7 ON');
        // Segundo navegador real: envia la orden y el primero recibe /data.
        const peer = await context.newPage();
        await peer.goto(`http://127.0.0.1:${server.address().port}`, { waitUntil: 'load' });
        await peer.waitForFunction(() => !document.getElementById('ledSwitch').disabled);
        await peer.locator('#ledSwitch').click();
        await peer.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · ON');
        await page.bringToFront(); // Evitar throttling de requestAnimationFrame en la pagina de fondo.
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · ON');
        assert.equal(await peer.locator('#ledSwitch').getAttribute('aria-checked'), 'true');
        await peer.close();

        // Respuesta demorada: conserva ON hasta recibir confirmacion de OFF.
        let release;
        let started;
        const requested = new Promise(resolve => { started = resolve; });
        const held = new Promise(resolve => { release = resolve; });
        await page.route('**/led?*', async route => {
            started(); await held;
            state.led = ledState('manual', false);
            await route.fulfill({ json: state.led });
        });
        await page.locator('#ledSwitch').click();
        await requested;
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'true');
        assert.ok(await page.locator('#ledSwitch').isDisabled());
        await page.evaluate(() => actualizarDatos());
        release();
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · OFF');
        await page.unroute('**/led?*');
        await page.route('**/led?*', route => route.abort());
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledError').textContent.includes('Sin confirmación'));
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'false');
        await page.unroute('**/led?*');
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => !document.getElementById('ledSwitch').disabled);

        // Una respuesta /data anterior al comando no puede revertir su confirmacion.
        let releaseData;
        let dataStarted;
        const dataRequested = new Promise(resolve => { dataStarted = resolve; });
        const dataHeld = new Promise(resolve => { releaseData = resolve; });
        const oldPayload = JSON.stringify(payload());
        await page.route('**/data', async route => {
            dataStarted(); await dataHeld;
            await route.fulfill({ contentType: 'application/json', body: oldPayload });
        }, { times: 1 });
        await page.evaluate(() => actualizarDatos());
        await dataRequested;
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · ON');
        const oldResponse = page.waitForResponse(response => response.url().endsWith('/data'));
        releaseData();
        await oldResponse;
        await page.waitForTimeout(100);
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'true');

        // HTTP 200 con JSON invalido tampoco confirma el cambio.
        await page.route('**/led?*', route => route.fulfill({ json: { mode: 'manual' } }));
        await page.locator('#ledSwitch').click();
        await page.waitForFunction(() => document.getElementById('ledError').textContent.includes('Sin confirmación'));
        assert.equal(await page.locator('#ledSwitch').getAttribute('aria-checked'), 'true');
        await page.unroute('**/led?*');
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => !document.getElementById('ledSwitch').disabled);

        state.weather.queryError = true;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherSource').textContent === 'Error de consulta WeatherAPI');
        assert.equal(await page.locator('#weatherStatus').textContent(), 'Sin datos');
        state.weather = { valid: true, temp: 32.4, hum: 0, updated: stamp, observed: '05:00', observationStatus: 'current', queryError: false };
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherTemp').textContent === '32.4');
        assert.equal(await page.locator('#weatherHum').textContent(), '0');
        assert.equal(await page.locator('#weatherUpdated').textContent(), stamp);
        assert.equal(await page.locator('#weatherObserved').textContent(), '05:00');
        assert.notEqual(await page.locator('#time').textContent(), stamp);
        state.weather.observed = '17/10 23:58';
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherObserved').textContent === '17/10 23:58');
        assert.equal(await page.locator('#weatherUpdated').textContent(), stamp);
        state.weather.observed = null;
        state.weather.observationStatus = 'unverified';
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherObserved').textContent === 'sin hora');
        assert.equal(await page.locator('#weatherUpdated').textContent(), stamp);
        assert.equal(await page.locator('#weatherStatus').textContent(), 'Hora sin verificar');
        state.weather.hum = 64;
        state.weather.observed = '17/10 23:58';
        state.weather.observationStatus = 'old';
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherStatus').textContent === 'Observación antigua');
        assert.equal(await page.locator('#weatherTemp').textContent(), '32.4');
        assert.equal(await page.locator('#weatherUpdated').textContent(), stamp);

        state.offline = true;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherStatus').textContent === 'Sin conexión local');
        assert.equal(await page.locator('#weatherUpdated').textContent(), stamp);
        state.offline = false;
        state.weather.observationStatus = 'current';
        state.weather.queryError = true;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherStatus').textContent === 'Observación vigente');
        assert.equal(await page.locator('#weatherSource').textContent(), 'Error de consulta WeatherAPI');
        assert.equal(await page.locator('#weatherTemp').textContent(), '32.4');
        state.weather.queryError = false;

        assert.equal(await page.locator('#moonName').textContent(), 'Cuarto creciente');
        assert.equal(await page.locator('#nextNewMoon').textContent(), '09/11/2026');
        assert.equal(await page.locator('#nextFullMoon').textContent(), '26/10/2026');
        assert.equal(await page.locator('#csvFirst').textContent(), '18/10/2026');
        assert.equal(await page.locator('#csvLast').textContent(), '18/10/2026');
        assert.equal(await page.evaluate(() => Object.keys(Chart.instances).length), 4);
        assert.equal(await page.evaluate(() => tempHourChart.data.datasets[0].data.length), 3);
        assert.ok(await page.evaluate(() => tempChart.data.datasets[0].data.length > 0));

        // La ventana inicial distingue 0,1 y 0,5 C sin exagerar la curva.
        const escalaInicial = await page.evaluate(() => ({
            min: tempChart.options.scales.y.min,
            max: tempChart.options.scales.y.max,
            step: tempChart.options.scales.y.ticks.stepSize,
            tension: tempChart.data.datasets[0].tension,
            humTension: humChart.data.datasets[0].tension,
            ticks: tempChart.scales.y.ticks.map(t => t.value),
            pixelDelta01: Math.abs(tempChart.scales.y.getPixelForValue(26.8) -
                tempChart.scales.y.getPixelForValue(26.7)),
            pixelDelta05: Math.abs(tempChart.scales.y.getPixelForValue(26.8) -
                tempChart.scales.y.getPixelForValue(26.3)),
            chartHeight: tempChart.chartArea.bottom - tempChart.chartArea.top
        }));
        assert.equal(escalaInicial.max - escalaInicial.min, 3);
        assert.equal(escalaInicial.step, 0.5);
        assert.equal(escalaInicial.tension, 0);
        assert.equal(escalaInicial.humTension, 0.4);
        assert.ok(escalaInicial.ticks.slice(1).every((tick, i) =>
            Math.abs(tick - escalaInicial.ticks[i] - 0.5) < 0.001));
        assert.ok(escalaInicial.pixelDelta01 > escalaInicial.chartHeight * 0.025);
        assert.ok(escalaInicial.pixelDelta01 < escalaInicial.chartHeight * 0.045);
        assert.ok(escalaInicial.pixelDelta05 > escalaInicial.chartHeight * 0.15);
        assert.ok(escalaInicial.pixelDelta05 < escalaInicial.chartHeight * 0.20);

        // La humedad usa una ventana estable minima de 20 puntos, con divisiones de 5 %.
        const escalaHumedadInicial = await page.evaluate(() => ({
            min: humChart.options.scales.y.min,
            max: humChart.options.scales.y.max,
            step: humChart.options.scales.y.ticks.stepSize,
            ticks: humChart.scales.y.ticks.map(t => t.value),
            delta2: Math.abs(humChart.scales.y.getPixelForValue(54) -
                humChart.scales.y.getPixelForValue(52)),
            delta3: Math.abs(humChart.scales.y.getPixelForValue(55) -
                humChart.scales.y.getPixelForValue(52)),
            delta6: Math.abs(humChart.scales.y.getPixelForValue(58) -
                humChart.scales.y.getPixelForValue(52)),
            delta8: Math.abs(humChart.scales.y.getPixelForValue(60) -
                humChart.scales.y.getPixelForValue(52)),
            alto: humChart.chartArea.bottom - humChart.chartArea.top
        }));
        assert.deepEqual(
            { min: escalaHumedadInicial.min, max: escalaHumedadInicial.max },
            { min: 40, max: 60 });
        assert.equal(escalaHumedadInicial.step, 5);
        assert.ok(escalaHumedadInicial.ticks.slice(1).every((tick, i) =>
            Math.abs(tick - escalaHumedadInicial.ticks[i] - 5) < 0.001));
        assert.ok(escalaHumedadInicial.delta2 <= escalaHumedadInicial.alto * 0.11);
        assert.ok(escalaHumedadInicial.delta3 <= escalaHumedadInicial.alto * 0.16);
        assert.ok(escalaHumedadInicial.delta6 >= escalaHumedadInicial.alto * 0.29);
        assert.ok(escalaHumedadInicial.delta8 >= escalaHumedadInicial.alto * 0.39);

        const probarEscalaHumedad = values => page.evaluate(valores => {
            humChart.data.labels = valores.map((_, i) => `humedad-${i}`);
            humChart.data.datasets[0].data = valores;
            actualizarEscalaHumedad();
            humChart.update();
            const eje = humChart.options.scales.y;
            return { min: eje.min, max: eje.max };
        }, values);
        assert.deepEqual(await probarEscalaHumedad([49, 52, 54, 55]),
            { min: 40, max: 60 });
        assert.deepEqual(await probarEscalaHumedad([1, 3, 8]), { min: 0, max: 20 });
        assert.deepEqual(await probarEscalaHumedad([92, 97, 99]), { min: 80, max: 100 });
        const humedadAmplia = await probarEscalaHumedad([8, 64, 92]);
        assert.ok(humedadAmplia.min <= 8 && humedadAmplia.max >= 92);
        assert.ok(humedadAmplia.min >= 0 && humedadAmplia.max <= 100);
        assert.deepEqual(await probarEscalaHumedad([9, 63, 91]), humedadAmplia);
        assert.deepEqual(await probarEscalaHumedad([51, 52, 53]), { min: 40, max: 60 });
        assert.deepEqual(await probarEscalaHumedad([50, 52, 54]), { min: 40, max: 60 });

        for (const temp of [26.7, 26.2, 26.7]) {
            state.temp = temp;
            await page.evaluate(() => actualizarDatos());
            await page.waitForFunction(value => tempChart.data.datasets[0].data.at(-1) === value, temp);
            const escala = await page.evaluate(() => ({
                min: tempChart.options.scales.y.min, max: tempChart.options.scales.y.max
            }));
            assert.deepEqual(escala, { min: escalaInicial.min, max: escalaInicial.max });
            assert.equal(await page.locator('#temp').textContent(), temp.toFixed(1));
        }

        state.temp = 23.8;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => tempChart.data.datasets[0].data.at(-1) === 23.8);
        const escalaAmpliada = await page.evaluate(() => ({
            min: tempChart.options.scales.y.min, max: tempChart.options.scales.y.max
        }));
        assert.ok(escalaAmpliada.min < 23.8 && escalaAmpliada.max > 26.8);
        for (const temp of [23.7, 23.8, 23.7]) {
            state.temp = temp;
            await page.evaluate(() => actualizarDatos());
            await page.waitForFunction(value => tempChart.data.datasets[0].data.at(-1) === value, temp);
            assert.deepEqual(await page.evaluate(() => ({
                min: tempChart.options.scales.y.min, max: tempChart.options.scales.y.max
            })), escalaAmpliada);
        }

        state.temp = 30.8;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => tempChart.data.datasets[0].data.at(-1) === 30.8);
        assert.ok(await page.evaluate(() => {
            const values = tempChart.data.datasets[0].data.filter(Number.isFinite);
            const y = tempChart.options.scales.y;
            return y.max - y.min >= 3 && Math.min(...values) > y.min &&
                Math.max(...values) < y.max && values.at(-1) === 30.8;
        }));
        await page.evaluate(() => {
            tempChart.data.labels = Array(40).fill('muestra estable');
            tempChart.data.datasets[0].data = Array(40).fill(26.8);
            actualizarEscalaTemperatura();
            tempChart.update();
        });
        assert.equal(await page.evaluate(() =>
            tempChart.options.scales.y.max - tempChart.options.scales.y.min), 3);

        // Un escalon de /data debe llegar sin otro filtro a ambas curvas.
        for (const [temp, hum] of [[34.8, 80], [20.8, 35], [26.8, 52]]) {
            state.temp = temp; state.hum = hum;
            await page.evaluate(() => actualizarDatos());
            await page.waitForFunction(([t, h]) =>
                tempChart.data.datasets[0].data.at(-1) === t &&
                humChart.data.datasets[0].data.at(-1) === h, [temp, hum]);
            assert.equal(await page.locator('#temp').textContent(), temp.toFixed(1));
            assert.equal(await page.locator('#hum').textContent(), hum.toFixed(0));
        }
        assert.deepEqual(await page.evaluate(() => tempHourChart.data.datasets[0].data.map(p => p.y)), [26.2, 26.6, 26.8]);
        assert.deepEqual(await page.evaluate(() => humHourChart.data.datasets[0].data.map(p => p.y)), [51, 52, 52]);
        assert.match(html, /setInterval\(actualizarDatos, 2000\)/);
        state.tempAvg = 22.5; state.humAvg = 47;
        state.temp = 26.8; state.hum = 52;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('temp').textContent === '22.5');
        assert.equal(await page.locator('#hum').textContent(), '47');
        assert.equal(await page.evaluate(() => tempChart.data.datasets[0].data.at(-1)), 26.8);
        assert.equal(await page.evaluate(() => humChart.data.datasets[0].data.at(-1)), 52);
        state.tempAvg = null; state.humAvg = null;
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('temp').textContent === '--.-');
        assert.equal(await page.locator('#hum').textContent(), '--.-');
        delete state.tempAvg; delete state.humAvg;

        // Explicaciones suministradas por el firmware: no inferir lluvia en el navegador.
        const contextCheck = async (led, context, weather = {valid:true,temp:35,hum:64,updated:stamp,observationStatus:'current'}) => {
            state.led = led; state.ledContext = context; state.weather = weather;
            await page.evaluate(() => actualizarDatos());
            await page.waitForFunction(expected => document.getElementById('ledD7Info').textContent === expected,
                led.mode === 'manual' ? `Amarillo · ${led.d7 ? 'Encendido' : 'Apagado'} — Control manual` :
                context.d7 === 'connection_alert' ? 'Amarillo · Parpadeando — Sin conexión' :
                !weather.valid ? 'Amarillo · Apagado — Sin datos meteorológicos' :
                context.d7 === 'forecast' ? `Amarillo · ${context.window ? 'Parpadeando' : 'Apagado'} — Lluvia prevista en 3 h` :
                weather.observationStatus === 'old' ? 'Amarillo · Apagado — Observación antigua' :
                weather.observationStatus !== 'current' ? 'Amarillo · Apagado — Hora sin verificar' :
                context.d7 === 'rain' ? 'Amarillo · Encendido — Lluvia reportada (0,75 mm)' :
                context.d7 === 'forecast_unavailable' ? 'Amarillo · Apagado — Pronóstico 3 h no disponible' :
                context.d7 === 'rain_unconfirmed' ? 'Amarillo · Apagado — Lluvia sin confirmar' :
                context.d7 === 'below_threshold' ? `Amarillo · Apagado — ${context.criterion === 'condition' ? 'Condición de lluvia bajo umbral' : `Precipitación bajo umbral (${context.precip.toLocaleString('es-AR', {maximumFractionDigits: 2})} mm)`}` :
                'Amarillo · Apagado — Sin lluvia reportada');
        };
        const rainContext = {d6:'hot',d7:'rain',criterion:'precip',window:false,precip:0.75,code:1183,threshold:35};
        await contextCheck(ledState('auto', true, true), rainContext);
        assert.equal(await page.locator('#ledD6Info').textContent(), 'Rojo · Encendido — Temperatura ≥ 35 °C');
        assert.equal(await page.locator('#ledD6Info').evaluate(el => getComputedStyle(el, '::before').backgroundColor), 'rgb(230, 90, 90)');
        assert.equal(await page.locator('#ledD7Info').evaluate(el => getComputedStyle(el, '::before').backgroundColor), 'rgb(232, 196, 90)');
        assert.equal(await page.locator('.led-context').locator('span').count(), 2);
        const localCard = page.locator('[aria-labelledby="localTitle"]');
        const weatherCard = page.locator('[aria-labelledby="weatherTitle"]');
        assert.equal(await localCard.locator('.led-context').count(), 0);
        assert.equal(await weatherCard.locator('.led-context').count(), 1);
        for (const id of ['ledD6Info', 'ledD7Info']) {
            assert.equal(await page.locator(`#${id}`).count(), 1);
            assert.equal(await weatherCard.locator(`#${id}`).count(), 1);
        }
        assert.equal(await localCard.locator('#ledSwitch').count(), 1);
        assert.equal(await localCard.locator('#ledAuto').count(), 1);
        assert.equal(await localCard.locator('.card-subtitle').textContent(), 'Mediciones disponibles');
        assert.equal(await page.locator('.led-context p, .led-context small, .led-context br').count(), 0);
        assert.doesNotMatch(await page.locator('.led-context').textContent(), /Código|Umbral|Última consulta|1153/);
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'normal',d7:'below_threshold',criterion:'below_threshold',precip:0.02}, state.weather);
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Apagado — Precipitación bajo umbral (0,02 mm)');
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'normal',d7:'below_threshold',criterion:'condition',precip:0,code:1153}, state.weather);
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Apagado — Condición de lluvia bajo umbral');
        for (const code of [1087, 1000]) {
            await contextCheck(ledState('auto', false, false),
                {...rainContext,d6:'normal',d7:'rain_unconfirmed',criterion:'unconfirmed',precip:0.75,code});
            assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Apagado — Lluvia sin confirmar');
        }
        await contextCheck(ledState('auto', false, false),
            {...rainContext,d6:'normal',d7:'forecast',criterion:'unconfirmed',precip:0.75,code:1087,window:true});
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Parpadeando — Lluvia prevista en 3 h');
        for (const on of [true, false]) {
            await contextCheck(ledState('auto', false, on), {...rainContext,d6:'normal',d7:'forecast',window:true});
            assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Parpadeando — Lluvia prevista en 3 h');
        }
        assert.equal(await page.locator('#ledD6Info').textContent(), 'Rojo · Apagado — Temperatura menor a 35 °C');
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'normal',d7:'forecast',window:false});
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Apagado — Lluvia prevista en 3 h');
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'normal',d7:'forecast_unavailable'});
        const alertContext = {...rainContext,d6:'connection_alert',d7:'connection_alert'};
        for (const on of [true, false]) for (const weather of [
            {valid:true,temp:35,hum:64,updated:stamp,observationStatus:'current'},
            {valid:true,temp:35,hum:64,updated:stamp,observationStatus:'old'},
            {valid:false,temp:null,hum:null,updated:null,observationStatus:'unverified'}
        ]) {
            await contextCheck(ledState('auto', on), alertContext, weather);
            assert.equal(await page.locator('#ledD6Info').textContent(), 'Rojo · Parpadeando — Sin conexión');
        }
        for (const on of [true, false]) {
            await contextCheck(ledState('manual', on), alertContext);
            assert.equal(await page.locator('#ledD6Info').textContent(), `Rojo · ${on ? 'Encendido' : 'Apagado'} — Control manual`);
        }
        // Recuperacion: el siguiente /data restituye el motivo automatico confirmado.
        await contextCheck(ledState('auto', true, true), rainContext);
        assert.equal(await page.locator('#ledD6Info').textContent(), 'Rojo · Encendido — Temperatura ≥ 35 °C');
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'normal',d7:'dry'});
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Apagado — Sin lluvia reportada');
        for (const threshold of [30, 35.5]) for (const hot of [false, true]) {
            await contextCheck(ledState('auto', hot, false),
                {...rainContext, d6:hot ? 'hot' : 'normal', d7:'dry', threshold},
                {valid:true,temp:hot ? 40 : 23,hum:64,updated:stamp,observationStatus:'current'});
            await page.waitForFunction(expected => document.getElementById('ledD6Info').textContent === expected,
                `Rojo · ${hot ? 'Encendido' : 'Apagado'} — Temperatura ${hot ? '≥' : 'menor a'} ${String(threshold).replace('.', ',')} °C`);
        }
        await contextCheck(ledState('auto', false, false), {...rainContext,d6:'unavailable',d7:'unavailable'}, {...state.weather,observationStatus:'old'});
        assert.match(await page.locator('#ledD6Info').textContent(), /Observación antigua/);
        await contextCheck(ledState('auto', false, true), {...rainContext,d6:'unavailable',d7:'forecast',window:true}, state.weather);
        assert.equal(await page.locator('#ledD7Info').textContent(), 'Amarillo · Parpadeando — Lluvia prevista en 3 h');
        assert.doesNotMatch(await page.locator('.led-context').textContent(), /18\/10\/2026/);
        for (const on of [true, false]) {
            await contextCheck(ledState('manual', on), {...rainContext,d6:'manual',d7:'manual'});
            assert.equal(await page.locator('#ledD6Info').textContent(), `Rojo · ${on ? 'Encendido' : 'Apagado'} — Control manual`);
            assert.equal(await page.locator('#ledD7Info').textContent(), `Amarillo · ${on ? 'Encendido' : 'Apagado'} — Control manual`);
        }
        await contextCheck(ledState('auto', false, false), {d6:'unavailable',d7:'unavailable'}, {valid:false,temp:null,hum:null,updated:null,stale:false});
        assert.match(await page.locator('#ledD6Info').textContent(), /Sin datos/);
        await contextCheck(ledState('auto', true, true), rainContext);
        assert.doesNotMatch(await page.locator('.led-context').textContent(), /antiguos|Sin datos/);

        const layouts = [];
        await page.mouse.move(0, 0);
        const cardBase = await page.locator('.environment-card').evaluateAll(cards => cards.map(card => {
            const style = getComputedStyle(card);
            return { transform: style.transform, transition: style.transition, shadow: style.boxShadow };
        }));
        for (const card of await page.locator('.environment-card').all()) {
            await card.hover();
            await page.waitForTimeout(50);
            const cardHover = await page.locator('.environment-card').evaluateAll(cards => cards.map(card => {
                const style = getComputedStyle(card);
                return { transform: style.transform, shadow: style.boxShadow };
            }));
            assert.deepEqual(cardHover, cardBase.map(({ transform, shadow }) => ({ transform, shadow })));
        }
        assert.ok(cardBase.every(({ transition }) => !/transform|box-shadow/.test(transition)));
        const clearBase = await page.locator('#btnClear').evaluate(button => ({
            transform: getComputedStyle(button).transform, background: getComputedStyle(button).backgroundColor
        }));
        await page.locator('#btnClear').hover();
        await page.waitForTimeout(250);
        const clearHover = await page.locator('#btnClear').evaluate(button => ({
            transform: getComputedStyle(button).transform, background: getComputedStyle(button).backgroundColor
        }));
        assert.notDeepEqual(clearHover, clearBase);
        await page.mouse.move(0, 0);
        state.weather.observed = '17/10 23:58';
        await page.evaluate(() => actualizarDatos());
        await page.waitForFunction(() => document.getElementById('weatherObserved').textContent === '17/10 23:58');
        for (const width of [1280, 768, 680, 430, 390, 360, 320]) {
            await page.setViewportSize({ width, height: 900 });
            await page.waitForTimeout(300); // Permitir el resize de Chart.js y las fuentes.
            const layout = await page.evaluate(() => {
                const cards = [...document.querySelectorAll('.environment-card')].map(e => e.getBoundingClientRect().toJSON());
                return { width: innerWidth, scroll: document.documentElement.scrollWidth, cards,
                    moon: document.querySelector('.lunar-card').getBoundingClientRect().toJSON(),
                    charts: document.querySelector('.charts').getBoundingClientRect().toJSON(),
                    canvases: [...document.querySelectorAll('.chart-canvas')].map(e => ({
                        container: e.getBoundingClientRect().width,
                        canvas: e.querySelector('canvas').getBoundingClientRect().width
                    })),
                    clear: document.getElementById('btnClear').getBoundingClientRect().toJSON() };
            });
            assert.ok(layout.scroll <= width, `overflow horizontal a ${width}px`);
            const observationFits = await weatherCard.evaluate(card => {
                const row = card.querySelector('.weather-location-row').getBoundingClientRect();
                const location = card.querySelector('.weather-location').getBoundingClientRect();
                const observation = card.querySelector('.weather-observation').getBoundingClientRect();
                const consultation = card.querySelector('.weather-updated').getBoundingClientRect();
                return observation.right <= row.right && location.right <= row.right &&
                    consultation.top >= observation.bottom &&
                    observation.left >= location.right && observation.top < location.bottom;
            });
            assert.ok(observationFits, `observación junto a la ubicación sin desbordar a ${width}px`);
            // Comparar con el espaciado previo sin modificar la pagina del firmware.
            const spacing = await page.evaluate(() => {
                const measure = () => [...document.querySelectorAll('.environment-card')].map(card => {
                    const box = card.getBoundingClientRect();
                    const top = el => el.getBoundingClientRect().top - box.top;
                    const details = card.querySelector('.card-details');
                    return { height: box.height, header: top(card.querySelector('.card-heading')),
                        leds: card.querySelector('.led-context') ? top(card.querySelector('.led-context')) : null,
                        titles: [...card.querySelectorAll('.metric-grid .section-title')].map(top),
                        readings: [...card.querySelectorAll('.reading')].map(top),
                        divider: top(details) + parseFloat(getComputedStyle(details).paddingTop),
                        lower: [...details.children].map(top),
                        gap: top(details) + parseFloat(getComputedStyle(details).paddingTop) -
                            (card.querySelector('.metric-grid').getBoundingClientRect().bottom - box.top) };
                });
                const after = measure();
                const baseline = document.createElement('style');
                baseline.textContent = '.environment-card .metric-grid { padding-top: 0 !important; }' +
                    '.environment-card .card-details { padding-top: 20px !important; }';
                document.head.appendChild(baseline);
                const before = measure();
                baseline.remove();
                return { before, after };
            });
            const expectedShift = width > 680 ? 12 : 0;
            spacing.after.forEach((card, index) => {
                const before = spacing.before[index];
                for (const key of ['height', 'header', 'divider', 'leds']) {
                    assert.ok(Math.abs(card[key] - before[key]) < 0.1, `${key} conservado a ${width}px`);
                }
                card.lower.forEach((top, i) => assert.ok(Math.abs(top - before.lower[i]) < 0.1));
                for (const key of ['titles', 'readings']) card[key].forEach((top, i) =>
                    assert.ok(Math.abs(top - before[key][i] - expectedShift) < 0.1,
                        `${key} desplazado ${expectedShift}px a ${width}px`));
                assert.ok(card.gap >= 8, `separacion de la divisoria a ${width}px`);
            });
            for (const key of ['titles', 'readings']) {
                spacing.after[0][key].forEach((top, i) => assert.ok(
                    Math.abs(top - spacing.after[1][key][i]) <= 1,
                    `${key} alineado respecto del borde de cada tarjeta a ${width}px`));
            }
            layout.spacing = spacing;
            const weatherHeading = await weatherCard.evaluate(card => {
                const heading = card.querySelector('.card-heading').getBoundingClientRect();
                const title = card.querySelector('.card-title-group').getBoundingClientRect();
                const badge = card.querySelector('.weather-status');
                const rect = badge.getBoundingClientRect();
                return { heading: heading.toJSON(), title: title.toJSON(), badge: rect.toJSON(),
                    fits: badge.scrollWidth <= badge.clientWidth && badge.scrollHeight <= badge.clientHeight };
            });
            assert.ok(weatherHeading.badge.left >= weatherHeading.title.right,
                `estado meteorologico a la derecha sin solapar el titulo a ${width}px`);
            assert.ok(Math.abs(weatherHeading.badge.right - weatherHeading.heading.right) < 1,
                `estado meteorologico alineado al borde derecho a ${width}px`);
            assert.ok(weatherHeading.badge.top < weatherHeading.title.bottom && weatherHeading.fits,
                `estado meteorologico en la misma fila y texto completo a ${width}px`);
            if (width <= 680) assert.ok(Math.abs(weatherHeading.badge.top - weatherHeading.heading.top) < 1,
                `estado meteorologico en la esquina superior a ${width}px`);
            const compact = await page.evaluate(() => {
                const checks = [];
                for (const observationStatus of ['current', 'old', 'unverified']) for (const window of [false, true]) for (const hot of [false, true]) {
                    mostrarContextoLed({mode:'auto',d6:hot,d7:false},
                        {d6:hot ? 'hot' : 'normal',d7:'forecast',window,threshold:35}, {valid:true,temp:hot ? 36.2 : 23,observationStatus});
                    const box = document.querySelector('.led-context');
                    checks.push(box.getBoundingClientRect().height <= 32 &&
                        [...box.children].every(line => line.scrollWidth <= line.clientWidth));
                }
                mostrarContextoLed({mode:'auto',d6:true,d7:true},
                    {d6:'hot',d7:'rain',precip:0.75,threshold:35}, {valid:true,temp:36.2,observationStatus:'current'});
                checks.push(document.getElementById('ledD7Info').textContent === 'Amarillo · Encendido — Lluvia reportada (0,75 mm)');
                mostrarContextoLed({mode:'auto',d6:false,d7:false},
                    {d6:'normal',d7:'rain_unconfirmed',threshold:35}, {valid:true,temp:23,observationStatus:'current'});
                const box = document.querySelector('.led-context');
                checks.push(box.getBoundingClientRect().height <= 32 &&
                    [...box.children].every(line => line.scrollWidth <= line.clientWidth));
                checks.push(document.getElementById('ledD7Info').textContent === 'Amarillo · Apagado — Lluvia sin confirmar');
                for (const mode of ['auto', 'manual']) for (const on of [true, false]) {
                    mostrarContextoLed({mode,d6:on,d7:on},
                        {d6:'connection_alert',d7:'connection_alert'}, {valid:false,stale:false});
                    checks.push(box.getBoundingClientRect().height <= 32 &&
                        [...box.children].every(line => line.scrollWidth <= line.clientWidth));
                    const label = mode === 'manual' ? `${on ? 'Encendido' : 'Apagado'} — Control manual` : 'Parpadeando — Sin conexión';
                    checks.push(document.getElementById('ledD6Info').textContent === `Rojo · ${label}` &&
                        document.getElementById('ledD7Info').textContent === `Amarillo · ${label}`);
                }
                return checks.every(Boolean);
            });
            assert.ok(compact, `dos lineas completas y compactas a ${width}px`);
            const indicatorLayout = await weatherCard.evaluate(card => {
                const rect = selector => card.querySelector(selector).getBoundingClientRect().toJSON();
                return { heading: rect('.card-heading'), metrics: rect('.metric-grid'), indicators: rect('.led-context'),
                    details: rect('.card-details'), card: card.getBoundingClientRect().toJSON() };
            });
            const headingGap = indicatorLayout.indicators.top - indicatorLayout.heading.bottom;
            const metricsGap = indicatorLayout.metrics.top - indicatorLayout.indicators.bottom;
            const expectedHeadingGap = width > 680 ? 24 : 12;
            const expectedMetricsGap = width > 680 ? 8 : 12;
            assert.ok(Math.abs(headingGap - expectedHeadingGap) <= 1,
                `indicadores debajo del encabezado con separacion compacta a ${width}px`);
            assert.ok(width > 680 ? Math.abs(metricsGap - expectedMetricsGap) <= 1 : metricsGap >= 12,
                `indicadores antes de las mediciones con separacion compacta a ${width}px`);
            if (width > 680) {
                const localMetricsTop = await localCard.locator('.metric-grid').evaluate(el => el.getBoundingClientRect().top);
                assert.ok(Math.abs(localMetricsTop - indicatorLayout.metrics.top) <= 2,
                    `mediciones locales y exteriores alineadas a ${width}px`);
            }
            assert.ok(indicatorLayout.metrics.bottom <= indicatorLayout.details.top,
                `mediciones sin solapar ubicacion ni ultima consulta a ${width}px`);
            assert.ok(indicatorLayout.details.bottom <= indicatorLayout.card.bottom,
                `informacion inferior dentro de la tarjeta a ${width}px`);
            const ledLayout = await page.evaluate(() => {
                const a = document.querySelector('.local-heading .card-title-group').getBoundingClientRect();
                const b = document.querySelector('.led-control').getBoundingClientRect();
                return { titleRight: a.right, controlLeft: b.left, topDelta: Math.abs(a.top - b.top) };
            });
            assert.ok(ledLayout.controlLeft >= ledLayout.titleRight, `LED solapado a ${width}px`);
            assert.ok(ledLayout.topDelta < 2, `LED fuera del encabezado a ${width}px`);
            const counter = await page.locator('#httpClients').boundingBox();
            assert.ok(counter.x >= 0 && counter.x + counter.width <= width, `contador fuera de pantalla a ${width}px`);
            if (width > 680) {
                assert.ok(Math.abs(layout.cards[0].top - layout.cards[1].top) < 1);
                assert.ok(Math.abs(layout.cards[0].height - layout.cards[1].height) < 1);
            } else {
                assert.ok(layout.cards[1].top >= layout.cards[0].bottom);
                assert.ok(Math.abs(layout.cards[0].height - layout.cards[1].height) < 1,
                    `tarjetas moviles de igual altura a ${width}px`);
                assert.ok(Math.abs(spacing.after[0].gap - spacing.after[1].gap) < 1,
                    `separacion equilibrada hasta las divisorias a ${width}px`);
            }
            assert.ok(layout.moon.top >= Math.max(...layout.cards.map(c => c.bottom)));
            assert.ok(layout.charts.top >= layout.moon.bottom);
            assert.ok(layout.clear.width >= 44 && layout.clear.height >= 44);
            assert.ok(layout.canvases.every(c => c.canvas >= c.container * 0.9), `graficos pequenos a ${width}px`);
            layouts.push(layout);
            await weatherCard.screenshot({ path: path.join(output, `weather-${width}.png`) });
            if (width === 1280) {
                await page.screenshot({ path: path.join(output, 'desktop.png'), fullPage: true });
                await page.screenshot({ path: path.join(output, 'desktop-top.png'), clip: { x: 0, y: 0, width: 1280, height: 680 } });
            }
            if (width === 390) await page.screenshot({ path: path.join(output, 'mobile.png'), fullPage: true });
        }

        const downloadPromise = page.waitForEvent('download');
        await page.locator('#btnCSV').click();
        const download = await downloadPromise;
        assert.equal(download.suggestedFilename(), 'historial_prueba.csv');
        assert.ok(state.csvRequests > 0);
        const csvFile = path.join(output, 'historial_prueba.csv');
        await download.saveAs(csvFile);
        const csvLines = fs.readFileSync(csvFile, 'utf8').trimEnd().split('\r\n');
        assert.equal(csvLines.length, 3);
        assert.ok(csvLines.every(line => line.split(',').length === 6));
        assert.equal(csvLines[1], '18/10/2026 05:10:00,26.8,52,,,');
        assert.equal(csvLines[2], '01/11/2026 12:00:00,27.1,54,32.4,64,01/11/2026 11:55:00');
        const clearRequests = () => requests.filter(url => url.endsWith('/clearcsv')).length;
        const beforeCancel = clearRequests();
        cancelClear = true;
        await page.locator('#btnClear').click();
        cancelClear = false;
        cancelClearPrompt = true;
        await page.locator('#btnClear').click();
        cancelClearPrompt = false;
        assert.equal(clearRequests(), beforeCancel);
        assert.equal(state.clears, 0);
        clearPrompt = 'incorrect-fixture';
        const unauthorized = page.waitForResponse(res => res.url().endsWith('/clearcsv'));
        await page.locator('#btnClear').click();
        assert.equal((await unauthorized).status(), 403);
        assert.equal(state.clears, 0);
        clearPrompt = 'fixture-clear-password';
        const clearRequest = page.waitForRequest(req => req.url().endsWith('/clearcsv'));
        await page.locator('#btnClear').click();
        const sentClear = await clearRequest;
        assert.equal(sentClear.method(), 'POST');
        assert.equal(sentClear.headers().authorization, 'Bearer fixture-clear-password');
        assert.equal(sentClear.postData(), null);
        assert.ok(!sentClear.url().includes(clearPrompt));
        assert.ok(!html.includes(clearPrompt));
        assert.equal(await page.evaluate(() => localStorage.length), 0);
        assert.equal((await context.cookies()).length, 0);
        assert.ok(state.clears > 0); // Solo borra la fixture de este servidor local.
        state.clearFailure = true;
        const clearError = page.waitForEvent('dialog', dialog => dialog.message() === 'Error al borrar el CSV.');
        await page.locator('#btnClear').click();
        await clearError;
        assert.ok(dialogs.includes('Error al borrar el CSV.'));
        assert.deepEqual(errors, []);
        assert.equal(requests.filter(url => /api\.(weatherapi|telegram)\./.test(url)).length, 0);
        // Contextos nuevos sin cache. La copia descargada simula una biblioteca
        // disponible en cache y permite controlar una descarga lenta sin reintentos.
        state.offline = false;
        state.temp = 28; state.hum = 60; state.tempAvg = 26; state.humAvg = 50;
        state.weather = {valid:true,temp:32,hum:64,updated:stamp,observationStatus:'current'};
        state.led = ledState('auto', false);
        state.ledContext = {...rainContext,d6:'normal',d7:'dry'};
        for (const width of [390, 1280]) {
            const isolated = await browser.newContext({viewport: {width, height: 900}});
            const failedChartPage = await isolated.newPage();
            const errors = [];
            let dataRequests = 0;
            failedChartPage.on('request', request => { if (request.url().endsWith('/data')) dataRequests++; });
            failedChartPage.on('pageerror', error => errors.push(error.message));
            await failedChartPage.route(`http://127.0.0.1:${server.address().port}/`, route =>
                route.fulfill({contentType: 'text/html', body: html.replace('crearGraficos();',
                    "crearGraficos(); throw new Error('simulated chart creation failure');")}));
            await failedChartPage.route('https://**/*', route => route.request().url().includes('chart.js') ?
                route.fulfill({contentType: 'application/javascript', body: chartFixture}) : route.abort());
            await failedChartPage.goto(`http://127.0.0.1:${server.address().port}/`);
            await failedChartPage.waitForFunction(() => document.getElementById('temp').textContent === '26.0');
            assert.equal(await failedChartPage.evaluate(() => Object.keys(Chart.instances).length), 0);
            assert.equal(await failedChartPage.locator('.chart-message:visible').count(), 4);
            const requestsBefore = dataRequests;
            await failedChartPage.waitForTimeout(5200);
            assert.ok(dataRequests > requestsBefore);
            assert.equal(await failedChartPage.locator('#sensorStatus').textContent(), 'Mediciones disponibles');
            assert.ok(await failedChartPage.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
            assert.deepEqual(errors, []);
            await isolated.close();
        }
        for (const [scenario, width] of [
            ...[320,360,390,430,680,768,1280].map(width => ['blocked',width]),
            ['delayed',390], ['cached',390]
        ]) {
            const isolated = await browser.newContext({viewport:{width,height:900}});
            const offlinePage = await isolated.newPage();
            const failures = [];
            let chartRequests = 0, dataRequests = 0, releaseChart;
            const chartReady = new Promise(resolve => { releaseChart = resolve; });
            offlinePage.on('pageerror', error => failures.push(error.message));
            offlinePage.on('dialog', dialog => dialog.type() === 'confirm' ? dialog.dismiss() : dialog.accept());
            offlinePage.on('request', request => { if (request.url().endsWith('/data')) dataRequests++; });
            await offlinePage.route('https://**/*', async route => {
                if (!route.request().url().includes('cdn.jsdelivr.net/npm/chart.js')) return route.abort();
                chartRequests++;
                if (scenario === 'blocked') return route.abort();
                if (scenario === 'delayed') await chartReady;
                return route.fulfill({status:200,contentType:'application/javascript',body:chartFixture});
            });
            await offlinePage.goto(`http://127.0.0.1:${server.address().port}`, {waitUntil:'domcontentloaded'});
            await offlinePage.waitForFunction(() => document.getElementById('temp').textContent === '26.0');
            const icons = await offlinePage.locator('.local-icon').evaluateAll(elements => elements.map(el => {
                const svg = el.querySelector('svg');
                const use = svg.querySelector('use');
                const symbol = document.querySelector(use.getAttribute('href'));
                const box = el.getBoundingClientRect();
                const drawing = use.getBBox();
                return el.textContent.trim() === '' && el.getAttribute('aria-hidden') === 'true' &&
                    symbol && drawing.width > 0 && drawing.height > 0 && box.width > 0 && box.height > 0 &&
                    box.left >= 0 && box.right <= innerWidth;
            }));
            assert.equal(icons.length, 12);
            assert.ok(icons.every(Boolean), `SVG locales completos a ${width}px`);
            assert.ok(await offlinePage.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
            const metricIconsFit = await offlinePage.locator('.section-title').evaluateAll(titles => titles.every(title => {
                const icon = title.querySelector('.local-icon').getBoundingClientRect();
                const range = document.createRange(); range.selectNodeContents(title.lastChild);
                return icon.right <= range.getBoundingClientRect().left;
            }));
            assert.ok(metricIconsFit, `iconos y etiquetas sin superposicion a ${width}px`);
            const waitingFits = await offlinePage.evaluate(() => {
                const temperature = document.getElementById('temp').textContent;
                estadoSensorLocal('Último dato recibido · esperando /data', true);
                const status = document.getElementById('sensorStatus');
                const fits = status.getBoundingClientRect().right <= innerWidth &&
                    document.documentElement.scrollWidth <= innerWidth &&
                    document.getElementById('temp').textContent === temperature &&
                    document.getElementById('temp').style.opacity === '0.65';
                estadoSensorLocal('Mediciones disponibles');
                return fits;
            });
            assert.ok(waitingFits, `último dato identificado sin overflow a ${width}px`);

            await offlinePage.getByRole('button', {name:'Clear',exact:true}).isVisible().then(assert.ok);
            await offlinePage.getByRole('button', {name:'.CSV',exact:true}).isVisible().then(assert.ok);
            assert.equal(await offlinePage.locator('#hum').textContent(), '50');
            assert.equal(await offlinePage.locator('#weatherTemp').textContent(), '32.0');
            await offlinePage.waitForFunction(() => document.getElementById('csvFirst').textContent === '18/10/2026');
            assert.match(await offlinePage.locator('#ledD7Info').textContent(), /Sin lluvia reportada/);
            await offlinePage.locator('#ledSwitch').click();
            await offlinePage.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Manual · ON');
            await offlinePage.locator('#ledAuto').click();
            await offlinePage.waitForFunction(() => document.getElementById('ledStatus').textContent === 'Automático');
            state.ledContext = {...rainContext,d6:'connection_alert',d7:'connection_alert'};
            await offlinePage.evaluate(() => actualizarDatos());
            await offlinePage.waitForFunction(() => document.getElementById('ledD7Info').textContent === 'Amarillo · Parpadeando — Sin conexión');
            assert.equal(await offlinePage.locator('#ledD6Info').textContent(), 'Rojo · Parpadeando — Sin conexión');
            state.ledContext = {...rainContext,d6:'normal',d7:'dry'};
            const csvDownload = offlinePage.waitForEvent('download');
            await offlinePage.locator('#btnCSV').click();
            assert.equal((await csvDownload).suggestedFilename(), 'historial_prueba.csv');
            const clearsBeforeCancel = state.clears;
            await offlinePage.locator('#btnClear').click();
            assert.equal(state.clears, clearsBeforeCancel);
            state.offline = true;
            await offlinePage.evaluate(() => actualizarDatos());
            await offlinePage.waitForFunction(() => document.getElementById('weatherStatus').textContent === 'Sin conexión local');
            state.offline = false;
            await offlinePage.evaluate(() => actualizarDatos());
            await offlinePage.waitForFunction(() => document.getElementById('weatherStatus').textContent === 'Observación vigente');
            assert.ok(dataRequests >= 3);
            if (scenario !== 'cached') {
                assert.equal(await offlinePage.locator('.chart-message:visible').count(), 4);
                assert.equal(await offlinePage.evaluate(() => typeof tempChart), 'undefined');
                await offlinePage.screenshot({path:path.join(output,`charts-${scenario}-${width}.png`),fullPage:true});
            }
            if (scenario === 'delayed') releaseChart();
            if (scenario === 'blocked') {
                // Recuperacion explicita al recargar, sin reintentos en segundo plano.
                await offlinePage.unroute('https://**/*');
                await offlinePage.route('https://**/*', route => route.request().url().includes('cdn.jsdelivr.net/npm/chart.js') ?
                    route.fulfill({status:200,contentType:'application/javascript',body:chartFixture}) : route.abort());
                await offlinePage.reload({waitUntil:'domcontentloaded'});
            }
            await offlinePage.waitForFunction(() => graficosDisponibles && tempChart.data.datasets[0].data.length > 0);
            const chartCount = await offlinePage.evaluate(() => {
                inicializarGraficos(); inicializarGraficos();
                return Object.keys(Chart.instances).length;
            });
            assert.equal(chartCount, 4);
            assert.equal(await offlinePage.locator('.chart-message:visible').count(), 0);
            assert.equal(chartRequests, 1);
            assert.deepEqual(failures, []);
            await isolated.close();
        }
        fs.writeFileSync(path.join(output, 'layout-results.json'), JSON.stringify(layouts, null, 2));
        console.log('PASS: LED manual/auto, confirmaciones, errores HTTP/red y sincronizacion; escalones sin EWMA, historicos y polling 2 s; estados meteorologicos, luna, 4 graficos, CSV y 7 anchos sin overflow.');
        console.log('Capturas y resultados:', output);
    } finally {
        if (browser) await browser.close();
        await new Promise(resolve => {
            server.close(resolve);
            // Las pruebas de fallo de red pueden dejar sockets del fixture abiertos.
            server.closeAllConnections();
        });
    }
})().catch(error => { console.error(error); process.exitCode = 1; });
