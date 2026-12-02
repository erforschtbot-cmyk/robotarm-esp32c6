'use strict';

/*
 * iobroker.robotarm
 *
 * Web-Oberflaeche fuer den L One Roboterarm. Die Regler schreiben nicht auf
 * das Geraet, sondern auf frei waehlbare ioBroker-Datenpunkte. Damit laesst
 * sich der Arm auch im Zigbee-Modus bedienen (zigbee.0.<ieee>.base usw.)
 * oder ueber HTTP-Datenpunkte eines anderen Adapters.
 */

const utils = require('@iobroker/adapter-core');
const http = require('http');
const fs = require('fs');
const path = require('path');
const VERSION = require('./package.json').version;

const KEYS = ['base', 'j1', 'j2', 'grip', 'auto', 'wlan'];
const IST = ['base_ist', 'j1_ist', 'j2_ist', 'grip_ist'];
// Alte Einzel-Felder (vor 0.2.0) als Rueckfall
const LEGACY_IST = { base_ist: 'baseIst', j1_ist: 'j1Ist', j2_ist: 'j2Ist', grip_ist: 'gripIst' };
const LIMITS = {
    base: [-100, 100],
    j1: [-100, 100],
    j2: [-100, 100],
    grip: [0, 180],
    auto: [0, 1],
    wlan: [0, 1],
};

class RobotArm extends utils.Adapter {
    constructor(options = {}) {
        super({ ...options, name: 'robotarm' });
        this.on('ready', this.onReady.bind(this));
        this.on('stateChange', this.onStateChange.bind(this));
        this.on('unload', this.onUnload.bind(this));
        this.cache = {};
        this.dp = {};
        this.page = '';
        this.server = null;
    }

    async onReady() {
        try {
            this.page = fs.readFileSync(path.join(__dirname, 'lib', 'ui.html'), 'utf8')
                .split('<!--VERSION-->').join(VERSION);
        } catch (e) {
            this.log.error(`lib/ui.html fehlt: ${e.message}`);
            return;
        }

        // Ein Pfad genuegt: die Unter-Datenpunkte sind bei jeder Firmware gleich.
        //   zigbee.0.e8f60afffefd3000  ->  .base .j1 .j2 .grip .auto .wlan .base_ist ...
        const basePath = String(this.config.basePath || '').trim().replace(/[.\s]+$/, '');

        for (const key of [...KEYS, ...IST]) {
            const legacy = String(this.config[key] || this.config[LEGACY_IST[key]] || '').trim();
            const id = basePath ? `${basePath}.${key}` : legacy;
            if (!id) {
                if (KEYS.includes(key)) this.log.warn(`Kein Pfad fuer "${key}" konfiguriert`);
                continue;
            }
            this.dp[key] = id;
            try {
                const st = await this.getForeignStateAsync(id);
                if (st) {
                    this.cache[key] = st.val;
                } else if (KEYS.includes(key)) {
                    this.log.warn(`Datenpunkt ${id} existiert noch nicht`);
                }
                await this.subscribeForeignStatesAsync(id);
            } catch (e) {
                this.log.warn(`Datenpunkt ${key} (${id}) nicht lesbar: ${e.message}`);
            }
        }

        const port = Number(this.config.port) || 8095;
        this.server = http.createServer((req, res) => this.handleHttp(req, res));
        this.server.on('error', e => this.log.error(`HTTP: ${e.message}`));
        this.server.listen(port, () => {
            this.log.info(`Roboterarm-UI laeuft auf http://<iobroker-host>:${port}/`);
        });
    }

    onStateChange(id, state) {
        if (!state) return;
        for (const [key, dp] of Object.entries(this.dp)) {
            if (dp === id) this.cache[key] = state.val;
        }
    }

    onUnload(cb) {
        if (this.server) {
            this.server.close(() => cb && cb());
            this.server = null;
            setTimeout(() => cb && cb(), 500);
        } else if (cb) {
            cb();
        }
    }

    handleHttp(req, res) {
        let url;
        try {
            url = new URL(req.url, 'http://localhost');
        } catch {
            res.writeHead(400).end('bad request');
            return;
        }

        if (url.pathname === '/' || url.pathname === '/index.html') {
            res.writeHead(200, {
                'Content-Type': 'text/html; charset=utf-8',
                'Cache-Control': 'no-store',
            });
            res.end(this.page);
            return;
        }

        if (url.pathname === '/state') {
            // Der Greifer ist eine Position: wenn ein Ist-Datenpunkt
            // konfiguriert ist, zeigt die Oberflaeche den tatsaechlichen
            // Winkel statt des letzten Sollwerts (der nach einem Reboot
            // veraltet sein kann).
            const gripIst = this.dp.grip_ist ? Number(this.cache.grip_ist) : NaN;
            const out = {
                ver: 'ioBroker',
                uiver: VERSION,
                mode: 'zigbee',
                base: Number(this.cache.base) || 0,
                j1: Number(this.cache.j1) || 0,
                j2: Number(this.cache.j2) || 0,
                grip: Number.isFinite(gripIst) ? Math.round(gripIst) : (Number(this.cache.grip) || 0),
                auto: Number(this.cache.auto) ? 1 : 0,
            };
            for (const suffix of IST) {
                if (this.dp[suffix]) out[suffix] = Number(this.cache[suffix]) || 0;
            }
            this.sendJson(res, out);
            return;
        }

        if (url.pathname === '/api') {
            const writes = [];
            for (const key of KEYS) {
                if (!url.searchParams.has(key)) continue;
                const id = this.dp[key];
                if (!id) continue;
                let val = Number(url.searchParams.get(key));
                if (!Number.isFinite(val)) continue;
                const [min, max] = LIMITS[key];
                val = Math.min(max, Math.max(min, Math.round(val)));
                writes.push(this.setForeignStateAsync(id, val, false));
            }
            Promise.all(writes)
                .then(() => this.sendJson(res, { ok: 1, written: writes.length }))
                .catch(e => {
                    this.log.warn(`Schreiben fehlgeschlagen: ${e.message}`);
                    this.sendJson(res, { ok: 0, error: e.message }, 500);
                });
            return;
        }

        if (url.pathname === '/mode' && url.searchParams.get('wlan') === '1') {
            const id = this.dp.wlan;
            if (!id) {
                this.sendJson(res, { ok: 0, error: 'kein wlan-Datenpunkt konfiguriert' }, 400);
                return;
            }
            this.setForeignStateAsync(id, 1, false)
                .then(() => this.sendJson(res, { ok: 1 }))
                .catch(e => this.sendJson(res, { ok: 0, error: e.message }, 500));
            return;
        }

        res.writeHead(404, { 'Content-Type': 'text/plain' }).end('not found');
    }

    sendJson(res, obj, code = 200) {
        res.writeHead(code, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
        res.end(JSON.stringify(obj));
    }
}

if (require.main !== module) {
    module.exports = options => new RobotArm(options);
} else {
    new RobotArm();
}
