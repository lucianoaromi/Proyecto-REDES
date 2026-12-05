// Prueba los dos pollers reales con reloj y respuestas HTTP controladas.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

const source = fs.readFileSync(path.join(__dirname, '../ESP8266_DHT22/ESP8266_DHT22.ino'), 'utf8');
const start = source.indexOf('const HTTP_POLL_TIMEOUT_MS =');
const end = source.indexOf('</script>', start);
assert.ok(start > 0 && end > start);
const code = source.slice(start, end);

async function scenario() {
    let now = 0;
    let nextTimer = 1;
    const timers = new Map();
    const intervals = [];
    const requests = [];
    const elements = new Map();
    const errors = [];
    let responseMode = 'normal';
    let temp = 24;
    const payload = () => ({
        sampleId: temp * 2500, sampleAge: 0, temp, hum: 50, tempAvg: temp, humAvg: 50,
        tmin: 20, tmax: 30, hmin: 40, hmax: 60, time: String(temp),
        moonIcon: '', moonName: '', nextNewMoon: '', nextFullMoon: '',
        weather: null, clients: null, led: null, hcount: 0
    });
    const csv = () => ({ first: String(temp), last: String(temp) });
    const context = {
        ledGeneration: 0, ledPending: true, graficosDisponibles: false,
        document: {
            querySelectorAll() { return []; },
            getElementById(id) {
                if (!elements.has(id)) elements.set(id, { textContent: '', style: {}, disabled: false, addEventListener() {} });
                return elements.get(id);
            },
            addEventListener(event, callback) {
                assert.equal(event, 'DOMContentLoaded');
                context.startPanel = callback;
            }
        },
        inicializarGraficos() {},
        actualizarClimaExterior() {},
        mostrarClientes() {},
        console: { error(...args) { errors.push(args); } },
        AbortController,
        Date: { now: () => now },
        performance: { now: () => now },
        setTimeout(callback, delay) {
            const id = nextTimer++;
            timers.set(id, { when: now + delay, callback });
            return id;
        },
        clearTimeout(id) { timers.delete(id); },
        setInterval(callback, period) { intervals.push({ callback, period }); },
        fetch(endpoint, options) {
            const request = { endpoint, options, active: true };
            requests.push(request);
            return new Promise((resolve, reject) => {
                request.resolve = (data = endpoint === '/data' ? payload() : csv()) => {
                    if (!request.active) return;
                    request.active = false;
                    resolve({ ok: true, json: async () => data });
                };
                request.fail = () => {
                    if (!request.active) return;
                    request.active = false;
                    resolve({ ok: false, json: async () => ({}) });
                };
                options.signal.addEventListener('abort', () => {
                    if (!request.active) return;
                    request.active = false;
                    reject(new Error('aborted'));
                });
                if (responseMode === 'normal') request.resolve();
                if (responseMode === 'error') request.fail();
            });
        }
    };
    vm.createContext(context);
    vm.runInContext(source.slice(source.indexOf('function protegerGraficos('),
        source.indexOf('function inicializarGraficos(')), context);
    vm.runInContext(code, context);
    const settle = async () => {
        for (let i = 0; i < 12; i++) await Promise.resolve();
    };
    const advance = async (duration) => {
        const destination = now + duration;
        while (true) {
            const next = [...timers].filter(([, timer]) => timer.when <= destination)
                .sort((a, b) => a[1].when - b[1].when)[0];
            if (!next) break;
            now = next[1].when;
            timers.delete(next[0]);
            next[1].callback();
            await settle();
        }
        now = destination;
    };
    const count = endpoint => requests.filter(request => request.endpoint === endpoint).length;

    context.startPanel();
    assert.deepEqual(intervals.map(item => item.period), [2000, 5000]);
    await settle();
    assert.equal(count('/data'), 1);
    assert.equal(count('/csvinfo'), 1);
    assert.equal(elements.get('temp').textContent, '24.0');
    assert.equal(elements.get('csvFirst').textContent, '24');
    assert.equal(timers.size, 0);

    responseMode = 'pending';
    context.actualizarDatos();
    context.cargarInfoCSV();
    const slowData = requests.at(-2);
    const slowCsv = requests.at(-1);
    temp = 25;
    await advance(6000);
    context.actualizarDatos();
    context.cargarInfoCSV();
    assert.equal(count('/data'), 2);
    assert.equal(count('/csvinfo'), 2);
    slowData.resolve();
    slowCsv.resolve();
    await settle();
    assert.equal(elements.get('temp').textContent, '25.0');
    assert.equal(elements.get('csvFirst').textContent, '25');
    assert.equal(timers.size, 0);

    context.actualizarDatos();
    context.cargarInfoCSV();
    const stalledData = requests.at(-2);
    const stalledCsv = requests.at(-1);
    temp = 26;
    await advance(14999);
    context.actualizarDatos();
    context.cargarInfoCSV();
    assert.equal(count('/data'), 3);
    assert.equal(count('/csvinfo'), 3);
    await advance(1);
    assert.equal(stalledData.options.signal.aborted, true);
    assert.equal(stalledCsv.options.signal.aborted, true);
    stalledData.resolve(payload());
    stalledCsv.resolve(csv());
    await settle();
    assert.equal(elements.get('temp').textContent, '25.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Último dato recibido · error de /data');
    assert.equal(elements.get('csvFirst').textContent, '25');
    responseMode = 'normal';
    context.actualizarDatos();
    context.cargarInfoCSV();
    await settle();
    assert.equal(elements.get('temp').textContent, '26.0');
    assert.equal(elements.get('csvFirst').textContent, '26');

    responseMode = 'error';
    context.actualizarDatos();
    context.cargarInfoCSV();
    await settle();
    responseMode = 'normal';
    temp = 27;
    context.actualizarDatos();
    context.cargarInfoCSV();
    await settle();
    assert.equal(elements.get('temp').textContent, '27.0');
    assert.equal(elements.get('csvFirst').textContent, '27');
    assert.equal(timers.size, 0);
    assert.ok(errors.length >= 4);
    // Los dos endpoints mantienen sus turnos mientras el estado local cambia.
    const chart = () => {
        const message = { hidden: true };
        return { canvas: { id: 'simulated', parentElement: { querySelector: () => message } },
            data: { labels: [], datasets: [{ data: [] }] }, update() {}, message };
    };
    context.tempChart = chart(); context.humChart = chart();
    context.tempHourChart = chart(); context.humHourChart = chart();
    context.actualizarEscalaTemperatura = () => {};
    context.actualizarEscalaHumedad = () => {};
    const pointStart = source.indexOf('function agregarPunto(');
    vm.runInContext(source.slice(pointStart, source.indexOf('function actualizarEscalaTemperatura(', pointStart)), context);
    context.graficosDisponibles = true;
    responseMode = 'pending';
    const respond = async data => {
        context.actualizarDatos();
        requests.at(-1).resolve({ ...payload(), histT: [], histH: [], ...data });
        await settle();
    };
    let humidityUpdates = 0;
    const communicationErrors = () => errors.filter(parts => parts[0] === 'Error al obtener /data').length;
    const errorsBeforeCharts = communicationErrors();
    context.humChart.update = () => { humidityUpdates++; };
    context.tempChart.update = () => { throw new Error('simulated Chart.js update'); };
    for (const sampleId of [1, 2, 3]) {
        await respond({ sampleId, sampleAge: 0, tempAvg: 26 });
        assert.equal(elements.get('temp').textContent, '26.0');
        assert.equal(elements.get('sensorStatus').textContent, 'Mediciones disponibles');
        assert.equal(context.tempChart.message.hidden, false);
    }
    assert.equal(humidityUpdates, 6);
    assert.equal(communicationErrors(), errorsBeforeCharts);
    assert.ok(errors.some(parts => parts[0] === 'Error de gráfica'));
    context.tempChart.update = () => {};
    await respond({ sampleId: 4, sampleAge: 0 });
    assert.equal(context.tempChart.message.hidden, true);
    // Reiniciar solo el escenario simulado antes de las pruebas de huecos.
    vm.runInContext('ultimaMuestraLocal = null; huecoLocal = false;', context);
    context.tempChart.data.datasets[0].data = [];
    context.humChart.data.datasets[0].data = [];
    await respond({ sampleId: null, sampleAge: null, temp: null, hum: null, tempAvg: null, humAvg: null, tmin: null });
    assert.equal(elements.get('sensorStatus').textContent, 'Esperando primera lectura');
    assert.equal(elements.get('tmin').textContent, '--.-');
    assert.equal(context.tempChart.data.datasets[0].data.length, 0);
    const zero = { sampleId: 100, sampleAge: 0, temp: 0, hum: 50, tempAvg: 0 };
    await respond(zero); await respond(zero);
    assert.deepEqual(context.tempChart.data.datasets[0].data, [0]);
    await respond({ ...zero, sampleAge: 10000 });
    assert.equal(elements.get('temp').textContent, '0.0');
    const stale = { ...zero, sampleAge: 10001, temp: null, hum: null, tempAvg: null, humAvg: null };
    await respond(stale); await respond({ ...stale, sampleAge: 300000 });
    assert.equal(elements.get('sensorStatus').textContent, 'Datos desactualizados');
    assert.deepEqual(context.tempChart.data.datasets[0].data, [0, null]);
    await respond({ ...zero, sampleId: 300100, temp: 25, tempAvg: 25 });
    assert.deepEqual(context.tempChart.data.datasets[0].data, [0, null, 25]);
    responseMode = 'error'; context.actualizarDatos(); await settle();
    assert.equal(elements.get('temp').textContent, '25.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Último dato recibido · error de /data');
    responseMode = 'pending';
    await respond({ ...zero, sampleId: 302601, temp: 26, tempAvg: 26 });
    assert.deepEqual(context.tempChart.data.datasets[0].data, [0, null, 25, null, 26]);
    await advance(10001); context.actualizarDatos();
    assert.equal(elements.get('temp').textContent, '26.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Último dato recibido · esperando /data');
    requests.at(-1).fail(); await settle();
    context.actualizarDatos();
    const delayed = requests.at(-1);
    await advance(10001);
    delayed.resolve({ ...payload(), sampleAge: 0, histT: [], histH: [] });
    await settle();
    assert.equal(elements.get('temp').textContent, '27.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Mediciones disponibles');

    // Una respuesta nueva y reciente no hereda los nueve segundos de espera.
    await advance(2001);
    context.actualizarDatos();
    const nineSeconds = requests.at(-1);
    await advance(8000);
    context.actualizarDatos();
    assert.equal(nineSeconds.options.signal.aborted, false);
    assert.equal(elements.get('temp').textContent, '27.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Último dato recibido · esperando /data');
    assert.equal(elements.get('temp').style.opacity, '0.65');
    await advance(1000);
    nineSeconds.resolve({ ...payload(), sampleId: 900000, sampleAge: 1222, histT: [], histH: [] });
    await settle();
    assert.equal(elements.get('temp').textContent, '27.0');
    assert.equal(elements.get('sensorStatus').textContent, 'Mediciones disponibles');
    assert.equal(elements.get('temp').style.opacity, '');

    // Errores consecutivos conservan solo un margen acotado desde el último éxito.
    responseMode = 'error';
    for (let i = 0; i < 10; ++i) {
        await advance(2000); context.actualizarDatos(); await settle();
        assert.equal(elements.get('temp').textContent, '27.0');
    }
    await advance(1); context.actualizarDatos(); await settle();
    assert.equal(elements.get('temp').textContent, '--.-');
    assert.equal(elements.get('sensorStatus').textContent, 'Sin respuesta reciente de /data');

    const receive = data => context.recibirMuestraLocal({ ...payload(), ...data });
    receive({ sampleId: 1000, sampleAge: 1222, diagnostics: {uptimeMs: 2000} });
    await advance(8000);
    // La misma muestra con edad incoherentemente reducida no recupera sus diez segundos.
    receive({ sampleId: 1000, sampleAge: 0, diagnostics: {uptimeMs: 10000} });
    await advance(779);
    receive({ sampleId: 1000, sampleAge: 0, diagnostics: {uptimeMs: 10779} });
    assert.equal(elements.get('temp').textContent, '--.-');
    receive({ sampleId: 1000, sampleAge: 0, diagnostics: {uptimeMs: 10780} });
    assert.equal(elements.get('temp').textContent, '--.-');

    // Un reinicio con ID repetido permite recibir la primera muestra del nuevo arranque.
    receive({ sampleId: 1000, sampleAge: 0, temp: 0, tempAvg: 0, diagnostics: {uptimeMs: 1001} });
    assert.equal(elements.get('temp').textContent, '0.0');
    receive({ sampleId: 1100, sampleAge: 0, tempAvg: null, humAvg: 51, diagnostics: {uptimeMs: 1101} });
    assert.equal(elements.get('temp').textContent, '--.-');
    assert.equal(elements.get('hum').textContent, '51');
    receive({ sampleId: 1100, sampleAge: 10001, temp: null, hum: null,
        tempAvg: null, humAvg: null, diagnostics: {uptimeMs: 11101} });
    assert.equal(elements.get('sensorStatus').textContent, 'Datos desactualizados');
    context.esperarDatosLocales(true);
    assert.equal(elements.get('sensorStatus').textContent, 'Datos desactualizados');

    // millis() cruza cero sin interpretar el avance modular como un reinicio.
    receive({ sampleId: 0xfffffff0, sampleAge: 0, diagnostics: {uptimeMs: 0xfffffff5} });
    receive({ sampleId: 5, sampleAge: 0, diagnostics: {uptimeMs: 10} });
    await advance(10001);
    receive({ sampleId: 5, sampleAge: 0, diagnostics: {uptimeMs: 10011} });
    assert.equal(elements.get('temp').textContent, '--.-');
    assert.throws(() => receive({sampleAge: -1}), /inválida/);
    assert.throws(() => receive({sampleId: 0x100000000}), /inválida/);
    assert.throws(() => receive({tempAvg: '25'}), /inválida/);
    return { count, intervals, elements };
}

(async () => {
    for (const mode of ['missing', 'slow', 'creation-error']) {
        const events = {}, requests = [], intervals = [], messages = [{ hidden: false }];
        let creations = 0, destroyed = 0;
        const context = {
            ledGeneration: 0,
            console: { error() {} }, performance: { now: () => 0 }, AbortController,
            setTimeout: () => 1, clearTimeout() {},
            setInterval: (callback, ms) => intervals.push(ms),
            fetch: endpoint => { requests.push(endpoint); return new Promise(() => {}); },
            document: {
                getElementById: id => ({ addEventListener: (event, fn) => { events[id + event] = fn; } }),
                querySelectorAll: () => messages,
                addEventListener: (event, fn) => { events[event] = fn; }
            },
            crearGraficos() {
                creations++;
                if (mode === 'creation-error') throw Error('simulated constructor error');
            }
        };
        vm.createContext(context);
        const begin = source.indexOf('let graficosDisponibles =');
        vm.runInContext(source.slice(begin, source.indexOf('// CHART_AVAILABILITY_END', begin)), context);
        vm.runInContext(code, context);
        if (mode === 'creation-error') {
            context.Chart = function () {};
            context.Chart.getChart = () => ({ destroy() { destroyed++; } });
        }
        events.DOMContentLoaded();
        assert.deepEqual(requests, ['/data', '/csvinfo']);
        assert.deepEqual(intervals, [2000, 5000]);
        if (mode === 'slow') {
            context.Chart = function () {};
            events.chartLibraryload();
            events.chartLibraryload();
            assert.equal(creations, 1);
            assert.equal(messages[0].hidden, true);
            assert.equal(requests.length, 2);
        }
        if (mode === 'creation-error') {
            assert.equal(destroyed, 4);
            assert.equal(messages[0].hidden, false);
            assert.equal(messages[0].textContent, 'Gráfica no disponible temporalmente');
        }
    }
    const tabs = await Promise.all([scenario(), scenario()]);
    assert.equal(tabs[0].count('/data'), tabs[1].count('/data'));
    console.log('PASS: polling normal, lento, timeout, HTTP error, recuperación, pestañas independientes y gráficos bloqueados.');
})().catch(error => { console.error(error); process.exitCode = 1; });
