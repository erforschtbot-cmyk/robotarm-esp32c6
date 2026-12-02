import * as exposures from 'zigbee-herdsman-converters/lib/exposes';

const e = exposures.presets;
const ea = exposures.access;

// L One Desktop Robotic Arm 2.0 (ESP32-C6, Firmware v5.2)
// EP 1..6  = Analog Output  base / j1 / j2 / grip / auto / wlan
// EP 11..14 = Analog Input  base_ist / j1_ist / j2_ist / grip_ist
const OUT = { base: 1, j1: 2, j2: 3, grip: 4, auto: 5, wlan: 6 };
const IN = { 11: 'base_ist', 12: 'j1_ist', 13: 'j2_ist', 14: 'grip_ist' };

const fzOut = {
    cluster: 'genAnalogOutput',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish) => {
        const name = Object.keys(OUT).find((k) => OUT[k] === msg.endpoint.ID);
        if (name && msg.data && typeof msg.data.presentValue === 'number') {
            publish({ [name]: Math.round(msg.data.presentValue * 1000) / 1000 });
        }
    },
};

const fzIn = {
    cluster: 'genAnalogInput',
    type: ['attributeReport', 'readResponse'],
    convert: (model, msg, publish) => {
        const name = IN[msg.endpoint.ID];
        if (name && msg.data && typeof msg.data.presentValue === 'number') {
            publish({ [name]: Math.round(msg.data.presentValue * 1000) / 1000 });
        }
    },
};

const tz = {
    key: ['base', 'j1', 'j2', 'grip', 'auto', 'wlan'],
    convertSet: async (entity, key, value, meta) => {
        const ep = OUT[key];
        if (!ep) return;
        const num = Number(value);
        if (!Number.isFinite(num)) return;
        await meta.device.getEndpoint(ep).write('genAnalogOutput', { presentValue: num });
        return { state: { [key]: num } };
    },
};

export default {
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
    fromZigbee: [fzOut, fzIn],
    toZigbee: [tz],
    exposes: [
        e.numeric('base', ea.STATE_SET).withValueMin(-100).withValueMax(100).withUnit('%').withDescription('Basis - Geschwindigkeit'),
        e.numeric('j1', ea.STATE_SET).withValueMin(-100).withValueMax(100).withUnit('%').withDescription('Gelenk 1 - Geschwindigkeit'),
        e.numeric('j2', ea.STATE_SET).withValueMin(-100).withValueMax(100).withUnit('%').withDescription('Gelenk 2 - Geschwindigkeit'),
        e.numeric('grip', ea.STATE_SET).withValueMin(80).withValueMax(180).withUnit('°').withDescription('Greiferwinkel (80 = zu, 180 = offen)'),
        e.numeric('auto', ea.STATE_SET).withValueMin(0).withValueMax(1).withDescription('AUTO-Modus 0/1'),
        e.numeric('wlan', ea.STATE_SET).withValueMin(0).withValueMax(1).withDescription('1 = zurueck in den WLAN-Modus'),
        e.numeric('base_ist', ea.STATE).withUnit('%').withDescription('Basis Ist'),
        e.numeric('j1_ist', ea.STATE).withUnit('%').withDescription('Gelenk 1 Ist'),
        e.numeric('j2_ist', ea.STATE).withUnit('%').withDescription('Gelenk 2 Ist'),
        e.numeric('grip_ist', ea.STATE).withUnit('°').withDescription('Greifer Ist'),
    ],
    configure: async (device, coordinatorEndpoint, logger) => {
        // Sollwerte einmal vom Geraet lesen, damit die number-Entitaeten nach
        // einem Rejoin den tatsaechlichen Stand zeigen.
        for (const ep of [1, 2, 3, 4, 5, 6]) {
            const endpoint = device.getEndpoint(ep);
            if (!endpoint) continue;
            try {
                await endpoint.read('genAnalogOutput', ['presentValue']);
            } catch (err) {
                logger?.debug?.(`read EP${ep}: ${err.message}`);
            }
        }
        for (const ep of [11, 12, 13, 14]) {
            const endpoint = device.getEndpoint(ep);
            if (!endpoint) continue;
            try {
                await endpoint.bind('genAnalogInput', coordinatorEndpoint);
            } catch (err) {
                logger?.debug?.(`bind EP${ep}: ${err.message}`);
            }
            try {
                await endpoint.configureReporting('genAnalogInput', [{
                    attribute: 'presentValue',
                    minimumReportInterval: 1,
                    maximumReportInterval: 3600,
                    reportableChange: 1,
                }]);
            } catch (err) {
                logger?.debug?.(`reporting EP${ep}: ${err.message}`);
            }
        }
    },
};
