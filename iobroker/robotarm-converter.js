// ============================================================
// ioBroker.zigbee — externer Konverter für den L One Robotic Arm 2.0
// Gerät: Hersteller "erforscht", Modell "LOneArm" (ESP32-C6, Firmware v4)
//
// Einbinden:
//   A) Als einziger externer Konverter:
//      Datei nach /opt/iobroker/iobroker-data/zigbee_0/ kopieren und in den
//      Instanz-Einstellungen unter "Externe Konverter" den Dateinamen setzen.
//   B) In eine bestehende including.js:
//      Den Inhalt ab "const ARM_OUT_EP" einfügen und die Objektdefinition
//      mit module.exports.push({ ... }); anhängen (statt module.exports = [...]).
//
// Datenpunkte:
//   base / j1 / j2   -100..100  Fahrgeschwindigkeit (Vorzeichen = Richtung)
//   grip              0..180    Greiferwinkel
//   auto              0/1       AUTO-Modus
//   wlan              0/1       1 = Gerät rebootet in den WLAN-Modus
//   base_ist / j1_ist / j2_ist / grip_ist   Rückmeldung des Geräts
// ============================================================

const ARM_OUT_EP = { base: 1, j1: 2, j2: 3, grip: 4, auto: 5, wlan: 6 };
const ARM_IN_EP = { 11: 'base_ist', 12: 'j1_ist', 13: 'j2_ist', 14: 'grip_ist' };

const fzArmOut = {
    cluster: 'genAnalogOutput',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish) => {
        const name = Object.keys(ARM_OUT_EP).find(k => ARM_OUT_EP[k] === msg.endpoint.ID);
        if (name && msg.data && typeof msg.data.presentValue === 'number') {
            publish({ [name]: Math.round(msg.data.presentValue * 1000) / 1000 });
        }
    },
};

const fzArmIn = {
    cluster: 'genAnalogInput',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish) => {
        const name = ARM_IN_EP[msg.endpoint.ID];
        if (name && msg.data && typeof msg.data.presentValue === 'number') {
            publish({ [name]: Math.round(msg.data.presentValue * 1000) / 1000 });
        }
    },
};

const tzArm = {
    key: ['base', 'j1', 'j2', 'grip', 'auto', 'wlan'],
    convertSet: async (entity, key, value, meta) => {
        const ep = ARM_OUT_EP[key];
        if (!ep) return;
        const num = Number(value);
        if (!Number.isFinite(num)) return;
        await meta.device.getEndpoint(ep).write('genAnalogOutput', { presentValue: num });
        return { state: { [key]: num } };
    },
};

const armExpose = (property, min, max, unit, name, access) => ({
    type: 'numeric',
    property,
    access,
    unit,
    value_min: min,
    value_max: max,
    name,
});

module.exports = [{
    zigbeeModel: ['LOneArm'],
    fingerprint: [{ manufacturerName: 'erforscht', modelID: 'LOneArm' }],
    model: 'LOneArm_erforscht',
    vendor: 'erforscht',
    description: 'L One Desktop Robotic Arm 2.0 (ESP32-C6)',
    meta: { multiEndpoint: true },
    endpoint: () => ({
        base: 1, j1: 2, j2: 3, grip: 4, auto: 5, wlan: 6,
        base_ist: 11, j1_ist: 12, j2_ist: 13, grip_ist: 14,
    }),

    configure: async (device, coordinator) => {
        for (const ep of [11, 12, 13, 14]) {
            const endpoint = device.getEndpoint(ep);
            if (!endpoint) continue;
            try { await endpoint.bind('genAnalogInput', coordinator); } catch (_) {}
            try {
                await endpoint.configureReporting('genAnalogInput', [{
                    attribute: 0x0055,          // presentValue
                    minimumReportInterval: 1,
                    maximumReportInterval: 3600,
                    reportableChange: 1,
                }]);
            } catch (_) {}
        }
    },

    fromZigbee: [fzArmOut, fzArmIn],
    toZigbee: [tzArm],
    exposes: [
        armExpose('base', -100, 100, '%', 'Base Geschwindigkeit', 3),
        armExpose('j1', -100, 100, '%', 'Gelenk 1 Geschwindigkeit', 3),
        armExpose('j2', -100, 100, '%', 'Gelenk 2 Geschwindigkeit', 3),
        armExpose('grip', 80, 180, '°', 'Greifer Winkel (80 = zu)', 3),
        armExpose('auto', 0, 1, '', 'AUTO-Modus (0/1)', 3),
        armExpose('wlan', 0, 1, '', 'WLAN-Modus erzwingen (1)', 3),
        armExpose('base_ist', -100, 100, '%', 'Base Ist', 1),
        armExpose('j1_ist', -100, 100, '%', 'Gelenk 1 Ist', 1),
        armExpose('j2_ist', -100, 100, '%', 'Gelenk 2 Ist', 1),
        armExpose('grip_ist', 0, 180, '°', 'Greifer Ist', 1),
    ],
}];
