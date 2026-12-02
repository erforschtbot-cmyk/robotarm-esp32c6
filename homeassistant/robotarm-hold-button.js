/*
 * robotarm-hold-button – Lovelace-Karte für den L One Roboterarm
 *
 * Fährt eine Achse, solange die Taste gedrückt ist, und setzt beim Loslassen
 * sofort auf 0. Gedacht für number-Entitäten aus Zigbee2MQTT
 * (base / j1 / j2).
 *
 * Einbau:
 *   1. Datei nach /config/www/robotarm-hold-button.js
 *   2. Ressource in der Oberflaeche registrieren (gilt auch im Storage-Modus):
 *        Einstellungen -> Dashboards -> Menue (drei Punkte) -> Ressourcen
 *        URL: /local/robotarm-hold-button.js   Typ: JavaScript-Modul
 *      Ein lovelace: resources:-Block in der configuration.yaml wird ignoriert.
 *   3. Karte:
 *        type: custom:robotarm-hold-button
 *        entity: number.0xe8f60afffefd3000_base
 *        value: -80
 *        name: Basis links
 *        icon: mdi:rotate-left
 */

class RobotArmHoldButton extends HTMLElement {
    constructor() {
        super();
        this.attachShadow({ mode: 'open' });
        this._active = false;
        this._hass = null;
    }

    setConfig(config) {
        if (!config.entity) throw new Error('robotarm-hold-button: "entity" fehlt');
        this._config = Object.assign(
            { value: 50, name: 'Arm', icon: 'mdi:gesture-tap-hold' },
            config,
        );
        this._build();
    }

    set hass(hass) {
        this._hass = hass;
        this._update();
    }

    getCardSize() {
        return 1;
    }

    static getStubConfig() {
        return { entity: 'number.robotarm_base', value: -80, name: 'Basis links', icon: 'mdi:rotate-left' };
    }

    _build() {
        this.shadowRoot.innerHTML = `
            <style>
                :host { display: block; }
                button {
                    width: 100%; display: flex; align-items: center; gap: 10px;
                    padding: 14px 14px; border-radius: 10px; cursor: pointer;
                    border: 1px solid var(--divider-color, #444);
                    background: var(--card-background-color, #101827);
                    color: var(--primary-text-color, #eee);
                    font: inherit; user-select: none; touch-action: none;
                    -webkit-tap-highlight-color: transparent;
                }
                button.active {
                    background: var(--primary-color, #03a9f4);
                    border-color: var(--primary-color, #03a9f4);
                    color: var(--text-primary-color, #fff);
                }
                ha-icon { --mdc-icon-size: 22px; }
                .label { text-align: left; }
                .val { margin-left: auto; opacity: .75; font-variant-numeric: tabular-nums; }
            </style>
            <button part="button">
                <ha-icon icon="${this._config.icon}"></ha-icon>
                <span class="label">${this._config.name}</span>
                <span class="val"></span>
            </button>`;
        this._btn = this.shadowRoot.querySelector('button');
        this._valEl = this.shadowRoot.querySelector('.val');

        this._btn.addEventListener('pointerdown', (e) => {
            e.preventDefault();
            try { this._btn.setPointerCapture(e.pointerId); } catch (_) {}
            this._press();
        });
        const stop = (e) => { if (e) e.preventDefault(); this._release(); };
        this._btn.addEventListener('pointerup', stop);
        this._btn.addEventListener('pointercancel', stop);
        this._btn.addEventListener('lostpointercapture', stop);
        this._btn.addEventListener('contextmenu', (e) => e.preventDefault());

        window.addEventListener('blur', () => this._release());
        document.addEventListener('visibilitychange', () => {
            if (document.hidden) this._release();
        });
    }

    _press() {
        if (!this._hass || this._active) return;
        this._active = true;
        this._btn.classList.add('active');
        this._call(Number(this._config.value));
    }

    _release() {
        if (!this._active) return;
        this._active = false;
        this._btn.classList.remove('active');
        this._call(0);
    }

    _call(value) {
        this._hass.callService('number', 'set_value', {
            entity_id: this._config.entity,
            value,
        });
    }

    _update() {
        if (!this._valEl || !this._hass) return;
        const st = this._hass.states[this._config.entity];
        this._valEl.textContent = st ? st.state : '?';
    }
}

customElements.define('robotarm-hold-button', RobotArmHoldButton);

window.customCards = window.customCards || [];
window.customCards.push({
    type: 'robotarm-hold-button',
    name: 'Robot Arm Hold Button',
    description: 'Fährt eine Achse, solange gedrückt wird; beim Loslassen auf 0.',
});
