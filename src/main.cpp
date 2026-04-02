#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

// ============================================================
//  CONFIGURACIÓN DE RED
// ============================================================
const char* ssid     = "ESP32_Game";
const char* password = "12345678";

// ============================================================
//  PINES
// ============================================================
#define LED1        2
#define LED2        4
#define LED3        5
#define BTN1        16
#define BTN2        17
#define BTN3        18
#define LED_STATUS  19

// ============================================================
//  ESTADO DEL JUEGO
// ============================================================
volatile int  puntuacion  = 0;
volatile int  tiempoJuego = 30;
volatile int  ledActivo   = -1;
volatile bool juegoActivo = false;
volatile int  dificultad  = 1;   // 1-8: cada nivel resta 100 ms al intervalo

// ============================================================
//  RTOS
// ============================================================
QueueHandle_t    botonQueue;
SemaphoreHandle_t juegoMutex;

// ============================================================
//  SERVIDOR WEB
// ============================================================
AsyncWebServer   server(80);
AsyncEventSource events("/events");

// ============================================================
//  TIPOS
// ============================================================
typedef struct {
    uint8_t  boton;
    uint32_t tiempo;
} EventoBoton;

// ============================================================
//  PÁGINA WEB  (PROGMEM)
// ============================================================
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="es">
<head>
  <meta charset="UTF-8"/>
  <meta name="viewport" content="width=device-width, initial-scale=1.0"/>
  <title>ESP32 · Atrapa el LED</title>
  <link rel="preconnect" href="https://fonts.googleapis.com"/>
  <link href="https://fonts.googleapis.com/css2?family=Press+Start+2P&family=Share+Tech+Mono&display=swap" rel="stylesheet"/>
  <style>
    /* ── RESET & TOKENS ───────────────────────────────────── */
    *, *::before, *::after { box-sizing: border-box; margin: 0; padding: 0; }

    :root {
      --bg:        #0a0e1a;
      --panel:     #0d1426;
      --border:    #1a2a4a;
      --cyan:      #00f5ff;
      --green:     #00ff88;
      --orange:    #ff6b00;
      --red:       #ff2244;
      --yellow:    #ffe500;
      --text:      #c8d8f0;
      --dim:       #4a6080;
      --glow-c:    0 0 8px #00f5ff, 0 0 20px #00f5ff44;
      --glow-g:    0 0 8px #00ff88, 0 0 20px #00ff8844;
      --glow-o:    0 0 8px #ff6b00, 0 0 24px #ff6b0066;
      --font-px:   'Press Start 2P', monospace;
      --font-mono: 'Share Tech Mono', monospace;
    }

    /* ── FONDO CON GRID ───────────────────────────────────── */
    body {
      min-height: 100vh;
      background-color: var(--bg);
      background-image:
        linear-gradient(var(--border) 1px, transparent 1px),
        linear-gradient(90deg, var(--border) 1px, transparent 1px);
      background-size: 40px 40px;
      color: var(--text);
      font-family: var(--font-mono);
      display: flex;
      flex-direction: column;
      align-items: center;
      padding: 24px 16px 48px;
      overflow-x: hidden;
    }

    /* ── SCANLINE OVERLAY ─────────────────────────────────── */
    body::after {
      content: '';
      pointer-events: none;
      position: fixed;
      inset: 0;
      background: repeating-linear-gradient(
        0deg,
        transparent,
        transparent 2px,
        rgba(0,0,0,.18) 2px,
        rgba(0,0,0,.18) 4px
      );
      z-index: 100;
    }

    /* ── HEADER ───────────────────────────────────────────── */
    header {
      text-align: center;
      margin-bottom: 32px;
      animation: fadeDown .8s ease both;
    }
    .logo-sub {
      font-family: var(--font-px);
      font-size: clamp(6px, 2.2vw, 11px);
      letter-spacing: .12em;
      color: var(--cyan);
      text-shadow: var(--glow-c);
      margin-bottom: 10px;
    }
    h1 {
      font-family: var(--font-px);
      font-size: clamp(14px, 4vw, 26px);
      line-height: 1.5;
      color: var(--green);
      text-shadow: var(--glow-g);
      letter-spacing: .08em;
    }
    .blink { animation: blink 1.1s step-start infinite; }

    /* ── MAIN CARD ────────────────────────────────────────── */
    .card {
      width: min(520px, 100%);
      background: var(--panel);
      border: 1px solid var(--border);
      border-radius: 4px;
      box-shadow: 0 0 0 1px #0af2, inset 0 1px 0 #ffffff08;
      overflow: hidden;
      animation: fadeUp .9s .1s ease both;
    }

    /* ── SCOREBOARD ───────────────────────────────────────── */
    .scoreboard {
      display: grid;
      grid-template-columns: 1fr 1fr;
      border-bottom: 1px solid var(--border);
    }
    .stat {
      padding: 20px 24px;
      display: flex;
      flex-direction: column;
      gap: 6px;
      position: relative;
    }
    .stat:first-child { border-right: 1px solid var(--border); }
    .stat-label {
      font-family: var(--font-px);
      font-size: 7px;
      letter-spacing: .2em;
      color: var(--dim);
      text-transform: uppercase;
    }
    .stat-value {
      font-family: var(--font-px);
      font-size: clamp(22px, 6vw, 38px);
      line-height: 1;
      transition: transform .12s, color .12s;
    }
    #score-val { color: var(--cyan);  text-shadow: var(--glow-c); }
    #time-val  { color: var(--green); text-shadow: var(--glow-g); }
    #time-val.urgent { color: var(--red); text-shadow: 0 0 10px #ff224488; animation: pulse .5s ease infinite alternate; }

    /* ── LED DISPLAY ──────────────────────────────────────── */
    .led-display {
      padding: 28px 24px;
      border-bottom: 1px solid var(--border);
    }
    .led-label {
      font-family: var(--font-px);
      font-size: 7px;
      letter-spacing: .2em;
      color: var(--dim);
      margin-bottom: 16px;
    }
    .leds {
      display: flex;
      justify-content: center;
      gap: 24px;
    }
    .led-dot {
      width: 52px;
      height: 52px;
      border-radius: 50%;
      border: 2px solid var(--border);
      background: #050a14;
      position: relative;
      transition: background .15s, box-shadow .15s, border-color .15s;
      display: flex;
      align-items: center;
      justify-content: center;
    }
    .led-dot span {
      font-family: var(--font-px);
      font-size: 8px;
      color: var(--dim);
    }
    .led-dot.on-1 { background: #ff2244cc; border-color: var(--red);    box-shadow: 0 0 14px #ff2244, 0 0 36px #ff224466; }
    .led-dot.on-2 { background: #00f5ffcc; border-color: var(--cyan);   box-shadow: 0 0 14px #00f5ff, 0 0 36px #00f5ff66; }
    .led-dot.on-3 { background: #00ff88cc; border-color: var(--green);  box-shadow: 0 0 14px #00ff88, 0 0 36px #00ff8866; }
    .led-dot.on-1 span, .led-dot.on-2 span, .led-dot.on-3 span { color: #fff; text-shadow: 0 0 6px #fff; }

    /* ── DIFFICULTY BAR ───────────────────────────────────── */
    .diff-section {
      padding: 16px 24px;
      border-bottom: 1px solid var(--border);
      display: flex;
      align-items: center;
      gap: 14px;
    }
    .diff-label {
      font-family: var(--font-px);
      font-size: 7px;
      letter-spacing: .15em;
      color: var(--dim);
      white-space: nowrap;
    }
    .diff-track {
      flex: 1;
      height: 8px;
      background: #050a14;
      border: 1px solid var(--border);
      border-radius: 2px;
      overflow: hidden;
    }
    .diff-fill {
      height: 100%;
      width: 12.5%;
      background: linear-gradient(90deg, var(--cyan), var(--orange));
      transition: width .4s ease, box-shadow .4s;
      box-shadow: 0 0 6px var(--cyan);
    }
    .diff-value {
      font-family: var(--font-px);
      font-size: 9px;
      color: var(--orange);
      text-shadow: var(--glow-o);
      min-width: 16px;
      text-align: right;
    }

    /* ── CONTROLS ─────────────────────────────────────────── */
    .controls {
      padding: 24px;
      display: flex;
      flex-direction: column;
      gap: 12px;
    }
    .btn-main {
      font-family: var(--font-px);
      font-size: clamp(9px, 2.5vw, 13px);
      letter-spacing: .1em;
      padding: 18px 24px;
      border: 2px solid var(--cyan);
      border-radius: 3px;
      background: transparent;
      color: var(--cyan);
      text-shadow: var(--glow-c);
      box-shadow: inset 0 0 0 0 var(--cyan);
      cursor: pointer;
      transition: background .2s, color .2s, box-shadow .2s, transform .1s;
      position: relative;
      overflow: hidden;
    }
    .btn-main::before {
      content: '';
      position: absolute;
      inset: 0;
      background: var(--cyan);
      opacity: 0;
      transition: opacity .2s;
    }
    .btn-main:hover { color: var(--bg); box-shadow: 0 0 16px var(--cyan), inset 0 0 0 2px var(--cyan); }
    .btn-main:hover::before { opacity: 1; }
    .btn-main:hover span { position: relative; z-index: 1; color: var(--bg); }
    .btn-main:active { transform: scale(.97); }

    .btn-row { display: flex; gap: 12px; }
    .btn-diff {
      flex: 1;
      font-family: var(--font-px);
      font-size: 8px;
      padding: 12px 8px;
      border: 1px solid var(--border);
      border-radius: 3px;
      background: transparent;
      color: var(--dim);
      cursor: pointer;
      transition: border-color .2s, color .2s, box-shadow .2s;
      letter-spacing: .1em;
    }
    .btn-diff:hover { border-color: var(--orange); color: var(--orange); box-shadow: 0 0 10px #ff6b0044; }

    /* ── STATUS BAR ───────────────────────────────────────── */
    .status-bar {
      border-top: 1px solid var(--border);
      padding: 12px 24px;
      display: flex;
      align-items: center;
      gap: 10px;
    }
    .status-dot {
      width: 8px; height: 8px;
      border-radius: 50%;
      background: var(--dim);
      flex-shrink: 0;
      transition: background .3s, box-shadow .3s;
    }
    .status-dot.active { background: var(--green); box-shadow: var(--glow-g); animation: pulse .8s ease infinite alternate; }
    .status-dot.ended  { background: var(--red);   box-shadow: 0 0 8px #ff2244; }
    #status-text {
      font-family: var(--font-px);
      font-size: 8px;
      letter-spacing: .15em;
      color: var(--dim);
      transition: color .3s;
    }
    #status-text.active { color: var(--green); text-shadow: var(--glow-g); }
    #status-text.ended  { color: var(--red); }

    /* ── FOOTER ───────────────────────────────────────────── */
    footer {
      margin-top: 28px;
      font-size: 10px;
      color: var(--dim);
      letter-spacing: .1em;
      animation: fadeUp 1s .3s ease both;
    }
    footer span { color: var(--cyan); }

    /* ── ANIMACIONES ──────────────────────────────────────── */
    @keyframes fadeDown { from { opacity:0; transform:translateY(-20px); } to { opacity:1; transform:none; } }
    @keyframes fadeUp   { from { opacity:0; transform:translateY(20px);  } to { opacity:1; transform:none; } }
    @keyframes blink    { 50% { opacity:0; } }
    @keyframes pulse    { from { opacity:.6; } to { opacity:1; } }
    @keyframes scorePop { 0%,100% { transform:scale(1); } 40% { transform:scale(1.22); } }
  </style>
</head>
<body>

  <header>
    <p class="logo-sub">◄ ESP32 · FREERTOS ►</p>
    <h1>ATRAPA<br/>EL LED <span class="blink">_</span></h1>
  </header>

  <div class="card">

    <!-- MARCADOR -->
    <div class="scoreboard">
      <div class="stat">
        <span class="stat-label">Puntuación</span>
        <span class="stat-value" id="score-val">0</span>
      </div>
      <div class="stat">
        <span class="stat-label">Tiempo</span>
        <span class="stat-value" id="time-val">30</span>
      </div>
    </div>

    <!-- LEDs -->
    <div class="led-display">
      <p class="led-label">◄ ESTADO DE LEDS ►</p>
      <div class="leds">
        <div class="led-dot" id="led1"><span>L1</span></div>
        <div class="led-dot" id="led2"><span>L2</span></div>
        <div class="led-dot" id="led3"><span>L3</span></div>
      </div>
    </div>

    <!-- DIFICULTAD -->
    <div class="diff-section">
      <span class="diff-label">DIFICULTAD</span>
      <div class="diff-track"><div class="diff-fill" id="diff-fill"></div></div>
      <span class="diff-value" id="diff-val">1</span>
    </div>

    <!-- CONTROLES -->
    <div class="controls">
      <button class="btn-main" onclick="toggle()"><span>[ INICIAR / DETENER ]</span></button>
      <div class="btn-row">
        <button class="btn-diff" onclick="setDiff(Math.max(1,currentDiff-1))">◄ DIFICULTAD</button>
        <button class="btn-diff" onclick="setDiff(Math.min(8,currentDiff+1))">DIFICULTAD ►</button>
      </div>
    </div>

    <!-- STATUS -->
    <div class="status-bar">
      <div class="status-dot" id="status-dot"></div>
      <span id="status-text">SISTEMA EN ESPERA</span>
    </div>

  </div>

  <footer>DEVELOPED ON <span>ESP32</span> · RTOS MULTITASK</footer>

  <script>
    var currentDiff = 1;

    function toggle()  { fetch('/toggle'); }
    function setDiff(d){ currentDiff = d; fetch('/difficulty?v=' + d); }

    var src = new EventSource('/events');
    src.addEventListener('update', function(e) {
      var d = JSON.parse(e.data);

      // Puntuación
      var sv = document.getElementById('score-val');
      if (sv.textContent !== String(d.score)) {
        sv.textContent = d.score;
        sv.style.animation = 'none';
        void sv.offsetWidth;
        sv.style.animation = 'scorePop .25s ease';
      }

      // Tiempo
      var tv = document.getElementById('time-val');
      tv.textContent = d.time;
      tv.classList.toggle('urgent', d.time <= 5 && d.active);

      // LEDs
      ['led1','led2','led3'].forEach(function(id,i){
        var el = document.getElementById(id);
        el.className = 'led-dot';
        if (d.active && d.led === i) el.classList.add('on-'+(i+1));
      });

      // Dificultad
      currentDiff = d.diff;
      document.getElementById('diff-fill').style.width = (d.diff * 12.5) + '%';
      document.getElementById('diff-val').textContent = d.diff;

      // Estado
      var dot  = document.getElementById('status-dot');
      var txt  = document.getElementById('status-text');
      if (d.active) {
        dot.className = 'status-dot active';
        txt.className = 'active';
        txt.textContent = '¡JUGANDO!';
      } else if (d.time === 0) {
        dot.className = 'status-dot ended';
        txt.className = 'ended';
        txt.textContent = 'GAME OVER · PUNTOS: ' + d.score;
      } else {
        dot.className = 'status-dot';
        txt.className = '';
        txt.textContent = 'SISTEMA EN ESPERA';
      }
    }, false);
  </script>
</body>
</html>
)rawliteral";

// ============================================================
//  ISR DE BOTONES
// ============================================================
void IRAM_ATTR ISR_Boton(void *arg) {
    uint8_t num = (uint32_t)arg;
    EventoBoton ev = { num, xTaskGetTickCountFromISR() };
    xQueueSendFromISR(botonQueue, &ev, NULL);
}

// ============================================================
//  TAREA: CUENTA ATRÁS (1 seg)
// ============================================================
void TareaTiempo(void *pv) {
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (xSemaphoreTake(juegoMutex, portMAX_DELAY)) {
            if (juegoActivo && tiempoJuego > 0) {
                tiempoJuego--;
                if (tiempoJuego == 0) {
                    juegoActivo = false;
                    digitalWrite(LED1, LOW);
                    digitalWrite(LED2, LOW);
                    digitalWrite(LED3, LOW);
                    digitalWrite(LED_STATUS, LOW);
                }
            }
            xSemaphoreGive(juegoMutex);
        }
    }
}

// ============================================================
//  TAREA: LÓGICA DE JUEGO (cambia LED activo)
// ============================================================
void TareaJuego(void *pv) {
    for (;;) {
        if (juegoActivo) {
            if (xSemaphoreTake(juegoMutex, portMAX_DELAY)) {
                digitalWrite(LED1, LOW);
                digitalWrite(LED2, LOW);
                digitalWrite(LED3, LOW);
                ledActivo = random(0, 3);
                if      (ledActivo == 0) digitalWrite(LED1, HIGH);
                else if (ledActivo == 1) digitalWrite(LED2, HIGH);
                else if (ledActivo == 2) digitalWrite(LED3, HIGH);
                xSemaphoreGive(juegoMutex);
            }
        }
        uint32_t intervalo = max(200, 1000 - (dificultad * 100));
        vTaskDelay(pdMS_TO_TICKS(intervalo));
    }
}

// ============================================================
//  TAREA: PROCESADO DE BOTONES
// ============================================================
void TareaBoton(void *pv) {
    EventoBoton ev;
    for (;;) {
        if (xQueueReceive(botonQueue, &ev, portMAX_DELAY)) {
            if (!juegoActivo) continue;
            if (xSemaphoreTake(juegoMutex, portMAX_DELAY)) {
                int idx = -1;
                if      (ev.boton == BTN1) idx = 0;
                else if (ev.boton == BTN2) idx = 1;
                else if (ev.boton == BTN3) idx = 2;

                if (idx == ledActivo) {
                    puntuacion++;
                    dificultad = min(8, 1 + puntuacion / 5);
                }
                xSemaphoreGive(juegoMutex);
            }
        }
    }
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
    Serial.begin(115200);
    Serial.println("\n[ESP32 Game] Iniciando...");

    pinMode(LED1,       OUTPUT); digitalWrite(LED1,       LOW);
    pinMode(LED2,       OUTPUT); digitalWrite(LED2,       LOW);
    pinMode(LED3,       OUTPUT); digitalWrite(LED3,       LOW);
    pinMode(LED_STATUS, OUTPUT); digitalWrite(LED_STATUS, LOW);
    pinMode(BTN1, INPUT_PULLUP);
    pinMode(BTN2, INPUT_PULLUP);
    pinMode(BTN3, INPUT_PULLUP);

    juegoMutex = xSemaphoreCreateMutex();
    botonQueue  = xQueueCreate(10, sizeof(EventoBoton));

    attachInterruptArg(BTN1, ISR_Boton, (void*)BTN1, FALLING);
    attachInterruptArg(BTN2, ISR_Boton, (void*)BTN2, FALLING);
    attachInterruptArg(BTN3, ISR_Boton, (void*)BTN3, FALLING);

    WiFi.softAP(ssid, password);
    Serial.print("[WiFi] AP IP: ");
    Serial.println(WiFi.softAPIP());

    server.on("/", HTTP_GET, [](AsyncWebServerRequest *req) {
        req->send_P(200, "text/html", index_html);
    });

    server.on("/toggle", HTTP_GET, [](AsyncWebServerRequest *req) {
        if (xSemaphoreTake(juegoMutex, pdMS_TO_TICKS(50))) {
            juegoActivo = !juegoActivo;
            if (juegoActivo) {
                tiempoJuego = 30;
                puntuacion  = 0;
                dificultad  = 1;
                digitalWrite(LED_STATUS, HIGH);
            } else {
                digitalWrite(LED1, LOW);
                digitalWrite(LED2, LOW);
                digitalWrite(LED3, LOW);
                digitalWrite(LED_STATUS, LOW);
            }
            xSemaphoreGive(juegoMutex);
        }
        req->send(200, "text/plain", "OK");
    });

    server.on("/difficulty", HTTP_GET, [](AsyncWebServerRequest *req) {
        if (req->hasParam("v")) {
            int d = req->getParam("v")->value().toInt();
            dificultad = constrain(d, 1, 8);
        }
        req->send(200, "text/plain", "OK");
    });

    server.addHandler(&events);
    server.begin();
    Serial.println("[HTTP] Servidor iniciado");

    xTaskCreate(TareaTiempo, "Tiempo", 2048, NULL, 2, NULL);
    xTaskCreate(TareaJuego,  "Juego",  2048, NULL, 2, NULL);
    xTaskCreate(TareaBoton,  "Boton",  2048, NULL, 3, NULL);

    xTaskCreate([](void *pv) {
        for (;;) {
            String json = "{\"score\":"  + String(puntuacion)
                        + ",\"time\":"   + String(tiempoJuego)
                        + ",\"active\":" + (juegoActivo ? "true" : "false")
                        + ",\"led\":"    + String(ledActivo)
                        + ",\"diff\":"   + String(dificultad)
                        + "}";
            events.send(json.c_str(), "update", millis());
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }, "WebSSE", 4096, NULL, 1, NULL);

    Serial.println("[ESP32 Game] Listo. Conecta al AP y abre 192.168.4.1");
}

// ============================================================
//  LOOP  (vacío — todo gestionado por RTOS)
// ============================================================
void loop() {}