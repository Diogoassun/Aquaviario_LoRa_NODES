/**
 * @Author: Diogo Bandeira Assunção
 * @Date:   2026-12-09 12:28:49
 * @Last Modified by:   Diogo Bandeira Assunção
 * @Last Modified time: 2026-12-16 12:00:00
 */
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <FS.h>
#include <RadioLib.h>
#include <SD.h>
#include <SPI.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <stdlib.h>
#include <string.h>

#include "aquaviario_crypto.h"  // cabecalho do quadro + AES-256-GCM (compartilhado com o transmissor)

// Configurações do Ponto de Acesso Wi-Fi (AP)
const char* AP_SSID = "Heltec-LoRa-Monitor";
const char* AP_PASS = "12345678";

/*****************************************************************************
**                INTERNAL OLED DISPLAY PINS DEFINITION
*****************************************************************************/

#define VEXT_PIN 36
#define OLED_SDA 17
#define OLED_SCL 18
#define OLED_RST 21

/*****************************************************************************
**                LoRa MODULE PINS DEFINITION
*****************************************************************************/

#define LORA_SCK 9
#define LORA_MISO 11
#define LORA_MOSI 10
#define LORA_CS 8
#define LORA_RST 12
#define LORA_BUSY 13
#define LORA_DIO1 14

/*****************************************************************************
**                SDCARD MODULE PINS DEFINITION
*****************************************************************************/

#define SD_CS 47
#define SD_SCK 48
#define SD_MOSI 33
#define SD_MISO 34

const char* ARQUIVO_SD = "/dados.json";
#define MAX_REGISTROS_SD 500
#define MANTER_APOS_LIMPAR 250

Adafruit_SSD1306 display(128, 64, &Wire, OLED_RST);
SX1262 radio = new Module(LORA_CS, LORA_DIO1, LORA_RST, LORA_BUSY);
WebServer server(80);
SPIClass spiSD(HSPI);

bool sdDisponivel = false;
uint32_t registrosNoSD = 0;

#define MAX_PONTOS 30
float histAccX[MAX_PONTOS];
float histAccY[MAX_PONTOS];
float histAccZ[MAX_PONTOS];
float histGyrX[MAX_PONTOS];
float histGyrY[MAX_PONTOS];
float histGyrZ[MAX_PONTOS];
float histTempM[MAX_PONTOS];
float histTempD[MAX_PONTOS];
int totalPontos = 0;

String ultUnidade = "--";
float ultAccX = 0, ultAccY = 0, ultAccZ = 0;
float ultGyrX = 0, ultGyrY = 0, ultGyrZ = 0;
float ultTempM = 0, ultTempD = 0;
float ultRssi = 0, ultSnr = 0;
String ultimoPayload = "Aguardando...";
uint32_t pacotesRecebidos = 0;

// --- Estado do protocolo seguro (cabecalho + criptografia) ---
#define REMETENTE_ESPERADO AQ_ID_TRANSMISSOR
AquaviarioAntiReplay antiReplay = {0, 0, false};
uint32_t pacotesInvalidos = 0;
uint32_t pacotesReplay = 0;
uint32_t ultSeq = 0;
uint16_t ultRemetente = 0;
uint8_t ultTipoMsg = 0;
bool ultQuadroValido = false;

// Página HTML + Gráficos SVG embutida na Flash
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Telemetria LoRa - Rede de Sensores</title>
  <style>
    body { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; background: #0f172a; color: #f8fafc; margin: 0; padding: 16px; }
    header { display: flex; justify-content: space-between; align-items: center; flex-wrap: wrap; border-bottom: 1px solid #334155; padding-bottom: 12px; margin-bottom: 16px; gap: 8px; }
    h1 { font-size: 1.25rem; margin: 0; color: #38bdf8; }
    .badges { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; }
    .rf-badge { background: #1e293b; border: 1px solid #334155; padding: 6px 12px; border-radius: 8px; font-size: 0.85rem; }
    .unit-badge { background: #0369a1; border: 1px solid #0284c7; padding: 6px 12px; border-radius: 8px; font-size: 0.85rem; font-weight: 700; }
    .btn-sd { background: #0284c7; color: #fff; text-decoration: none; padding: 6px 12px; border-radius: 8px; font-size: 0.85rem; font-weight: 600; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(340px, 1fr)); gap: 16px; }
    .card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 16px; }
    .card-header { display: flex; justify-content: space-between; align-items: baseline; margin-bottom: 8px; gap: 8px; flex-wrap: wrap; }
    .title { font-size: 0.95rem; color: #94a3b8; font-weight: 600; }
    .value { font-size: 1.25rem; font-weight: 700; font-variant-numeric: tabular-nums; }
    .legend { display: flex; gap: 12px; font-size: 0.8rem; margin-bottom: 8px; color: #cbd5e1; }
    .legend span::before { content: "■ "; }
    svg { width: 100%; height: 120px; background: #0f172a; border-radius: 8px; overflow: visible; }
    .raw { margin-top: 16px; font-family: monospace; font-size: 0.85rem; color: #94a3b8; background: #1e293b; padding: 10px; border-radius: 8px; word-break: break-all; }
  </style>
</head>
<body>
  <header>
    <h1>Monitoramento LoRa (915 MHz)</h1>
    <div class="badges">
      <div class="unit-badge" id="unitInfo">Unidade: --</div>
      <div class="rf-badge" id="sdInfo">SD: --</div>
      <div class="rf-badge" id="rfInfo">Pacotes: 0 | RSSI: -- dBm | SNR: -- dB</div>
      <a class="btn-sd" href="/sd" target="_blank">Baixar dados.json</a>
    </div>
  </header>

  <div class="grid">
    <div class="card">
      <div class="card-header">
        <span class="title">Acelerômetro (ACC)</span>
        <span class="value" id="vAcc">-- / -- / -- g</span>
      </div>
      <div class="legend">
        <span style="color:#38bdf8">X</span>
        <span style="color:#22c55e">Y</span>
        <span style="color:#eab308">Z</span>
      </div>
      <svg id="gAcc" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>

    <div class="card">
      <div class="card-header">
        <span class="title">Giroscópio (GYR)</span>
        <span class="value" id="vGyr">-- / -- / -- °/s</span>
      </div>
      <div class="legend">
        <span style="color:#ec4899">X</span>
        <span style="color:#a855f7">Y</span>
        <span style="color:#6366f1">Z</span>
      </div>
      <svg id="gGyr" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>

    <div class="card">
      <div class="card-header">
        <span class="title">Temperatura M (TEMP M)</span>
        <span class="value" style="color:#f97316" id="vTempM">-- °C</span>
      </div>
      <svg id="gTempM" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>

    <div class="card">
      <div class="card-header">
        <span class="title">Temperatura D (TEMP D)</span>
        <span class="value" style="color:#ef4444" id="vTempD">-- °C</span>
      </div>
      <svg id="gTempD" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
  </div>

  <div class="raw" id="rawBox">Último pacote: Aguardando...</div>

  <script>
    function desenharGraficoMulti(svgId, series) {
      const svg = document.getElementById(svgId);
      const validas = series.filter(s => s.dados && s.dados.length > 0);
      if (validas.length === 0) return;

      const todos = validas.flatMap(s => s.dados);
      const min = Math.min(...todos);
      const max = Math.max(...todos);
      const range = (max - min) === 0 ? 1 : (max - min);

      svg.innerHTML = validas.map(s => {
        const arr = s.dados.length === 1 ? [s.dados[0], s.dados[0]] : s.dados;
        const pts = arr.map((val, i) => {
          const x = (i / (arr.length - 1)) * 300;
          const y = 90 - ((val - min) / range) * 80;
          return `${x.toFixed(1)},${y.toFixed(1)}`;
        }).join(' ');
        return `<polyline fill="none" stroke="${s.cor}" stroke-width="2.2" points="${pts}" />`;
      }).join('');
    }

    async function atualizar() {
      try {
        const res = await fetch('/data');
        const d = await res.json();

        document.getElementById('unitInfo').innerText = `Unidade: ${d.unidade}`;
        document.getElementById('sdInfo').innerText = d.sd_ok ? `SD: ${d.sd_reg} reg.` : 'SD: Ausente';
        document.getElementById('rfInfo').innerText = `Pacotes: ${d.pacotes} | SEQ: ${d.seq} | Inválidos: ${d.invalidos} | Replay: ${d.replay} | RSSI: ${d.rssi.toFixed(1)} dBm | SNR: ${d.snr.toFixed(1)} dB`;
        document.getElementById('rawBox').innerText = `Último pacote: ${d.raw}`;

        if (d.pontos > 0) {
          document.getElementById('vAcc').innerText   = `${d.atual.ax.toFixed(3)} / ${d.atual.ay.toFixed(3)} / ${d.atual.az.toFixed(3)} g`;
          document.getElementById('vGyr').innerText   = `${d.atual.gx.toFixed(2)} / ${d.atual.gy.toFixed(2)} / ${d.atual.gz.toFixed(2)} °/s`;
          document.getElementById('vTempM').innerText = `${d.atual.tm.toFixed(2)} °C`;
          document.getElementById('vTempD').innerText = `${d.atual.td.toFixed(2)} °C`;

          desenharGraficoMulti('gAcc', [
            { dados: d.hist.ax, cor: '#38bdf8' },
            { dados: d.hist.ay, cor: '#22c55e' },
            { dados: d.hist.az, cor: '#eab308' }
          ]);
          desenharGraficoMulti('gGyr', [
            { dados: d.hist.gx, cor: '#ec4899' },
            { dados: d.hist.gy, cor: '#a855f7' },
            { dados: d.hist.gz, cor: '#6366f1' }
          ]);
          desenharGraficoMulti('gTempM', [{ dados: d.hist.tm, cor: '#f97316' }]);
          desenharGraficoMulti('gTempD', [{ dados: d.hist.td, cor: '#ef4444' }]);
        }
      } catch (e) {
        console.error('Erro ao buscar dados:', e);
      }
    }

    setInterval(atualizar, 2000);
    atualizar();
  </script>
</body>
</html>
)rawliteral";

void adicionarPontoHistorico(float ax, float ay, float az,
                             float gx, float gy, float gz,
                             float tm, float td) {
    if (totalPontos < MAX_PONTOS) {
        histAccX[totalPontos] = ax;
        histAccY[totalPontos] = ay;
        histAccZ[totalPontos] = az;
        histGyrX[totalPontos] = gx;
        histGyrY[totalPontos] = gy;
        histGyrZ[totalPontos] = gz;
        histTempM[totalPontos] = tm;
        histTempD[totalPontos] = td;
        totalPontos++;
    } else {
        for (int i = 0; i < MAX_PONTOS - 1; i++) {
            histAccX[i] = histAccX[i + 1];
            histAccY[i] = histAccY[i + 1];
            histAccZ[i] = histAccZ[i + 1];
            histGyrX[i] = histGyrX[i + 1];
            histGyrY[i] = histGyrY[i + 1];
            histGyrZ[i] = histGyrZ[i + 1];
            histTempM[i] = histTempM[i + 1];
            histTempD[i] = histTempD[i + 1];
        }
        histAccX[MAX_PONTOS - 1] = ax;
        histAccY[MAX_PONTOS - 1] = ay;
        histAccZ[MAX_PONTOS - 1] = az;
        histGyrX[MAX_PONTOS - 1] = gx;
        histGyrY[MAX_PONTOS - 1] = gy;
        histGyrZ[MAX_PONTOS - 1] = gz;
        histTempM[MAX_PONTOS - 1] = tm;
        histTempD[MAX_PONTOS - 1] = td;
    }
}

float extrairValorJson(const String& msg, const String& chave, float valorAtual) {
    int idx = msg.indexOf(chave);
    if (idx == -1) return valorAtual;

    idx += chave.length();
    while (idx < (int)msg.length() && msg[idx] == ' ') idx++;

    String numStr = "";
    while (idx < (int)msg.length()) {
        char c = msg[idx];
        if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') {
            numStr += c;
            idx++;
        } else {
            break;
        }
    }
    return (numStr.length() > 0) ? numStr.toFloat() : valorAtual;
}

void carregarHistoricoDoSD() {
    if (!sdDisponivel || !SD.exists(ARQUIVO_SD)) return;

    File f = SD.open(ARQUIVO_SD, FILE_READ);
    if (!f) return;

    uint32_t totalLinhas = 0;
    while (f.available()) {
        String linha = f.readStringUntil('\n');
        linha.trim();
        if (linha.length() > 0) totalLinhas++;
    }
    registrosNoSD = totalLinhas;

    f.seek(0);
    uint32_t pular = (totalLinhas > MAX_PONTOS) ? (totalLinhas - MAX_PONTOS) : 0;
    uint32_t atual = 0;

    while (f.available()) {
        String linha = f.readStringUntil('\n');
        linha.trim();
        if (linha.length() == 0) continue;

        // Ignora linhas do formato antigo caso existam no cartao SD
        if (atual >= pular && linha.indexOf("\"ax\":") != -1) {
            ultAccX = extrairValorJson(linha, "\"ax\":", ultAccX);
            ultAccY = extrairValorJson(linha, "\"ay\":", ultAccY);
            ultAccZ = extrairValorJson(linha, "\"az\":", ultAccZ);
            ultGyrX = extrairValorJson(linha, "\"gx\":", ultGyrX);
            ultGyrY = extrairValorJson(linha, "\"gy\":", ultGyrY);
            ultGyrZ = extrairValorJson(linha, "\"gz\":", ultGyrZ);
            ultTempM = extrairValorJson(linha, "\"tm\":", ultTempM);
            ultTempD = extrairValorJson(linha, "\"td\":", ultTempD);

            int idxU = linha.indexOf("\"u\":\"");
            if (idxU != -1) {
                idxU += 5;
                int fimU = linha.indexOf('"', idxU);
                if (fimU != -1) ultUnidade = linha.substring(idxU, fimU);
            }

            adicionarPontoHistorico(ultAccX, ultAccY, ultAccZ,
                                    ultGyrX, ultGyrY, ultGyrZ,
                                    ultTempM, ultTempD);
        }
        atual++;
    }
    f.close();

    Serial.print(F("[SD] Registros carregados: "));
    Serial.println(registrosNoSD);
}

void limparRegistrosAntigosSD() {
    if (!sdDisponivel || !SD.exists(ARQUIVO_SD)) return;

    Serial.println(F("[SD] Limite atingido. Removendo registros antigos..."));
    File origem = SD.open(ARQUIVO_SD, FILE_READ);
    if (!origem) return;

    const char* ARQ_TEMP = "/temp.json";
    if (SD.exists(ARQ_TEMP)) SD.remove(ARQ_TEMP);

    File destino = SD.open(ARQ_TEMP, FILE_WRITE);
    if (!destino) {
        origem.close();
        return;
    }

    uint32_t pular = (registrosNoSD > MANTER_APOS_LIMPAR) ? (registrosNoSD - MANTER_APOS_LIMPAR) : 0;
    uint32_t linhaAtual = 0;
    uint32_t mantidas = 0;

    while (origem.available()) {
        String linha = origem.readStringUntil('\n');
        linha.trim();
        if (linha.length() == 0) continue;

        if (linhaAtual >= pular) {
            destino.println(linha);
            mantidas++;
        }
        linhaAtual++;
    }

    origem.close();
    destino.close();

    SD.remove(ARQUIVO_SD);
    SD.rename(ARQ_TEMP, ARQUIVO_SD);
    registrosNoSD = mantidas;

    Serial.print(F("[SD] Limpeza concluida. Registros mantidos: "));
    Serial.println(registrosNoSD);
}

void salvarNoSD() {
    if (!sdDisponivel) return;

    if (registrosNoSD >= MAX_REGISTROS_SD) {
        limparRegistrosAntigosSD();
    }

    File f = SD.open(ARQUIVO_SD, FILE_APPEND);
    if (!f) {
        Serial.println(F("[SD] Falha ao abrir arquivo para escrita."));
        return;
    }

    String linhaJson = "{";
    linhaJson += "\"ms\":" + String(millis()) + ",";
    linhaJson += "\"u\":\"" + ultUnidade + "\",";
    linhaJson += "\"ax\":" + String(ultAccX, 3) + ",";
    linhaJson += "\"ay\":" + String(ultAccY, 3) + ",";
    linhaJson += "\"az\":" + String(ultAccZ, 3) + ",";
    linhaJson += "\"gx\":" + String(ultGyrX, 2) + ",";
    linhaJson += "\"gy\":" + String(ultGyrY, 2) + ",";
    linhaJson += "\"gz\":" + String(ultGyrZ, 2) + ",";
    linhaJson += "\"tm\":" + String(ultTempM, 2) + ",";
    linhaJson += "\"td\":" + String(ultTempD, 2) + ",";
    linhaJson += "\"seq\":" + String(ultSeq) + ",";
    linhaJson += "\"id\":" + String(ultRemetente) + ",";
    linhaJson += "\"rssi\":" + String(ultRssi, 1) + ",";
    linhaJson += "\"snr\":" + String(ultSnr, 1);
    linhaJson += "}";

    f.println(linhaJson);
    f.close();
    registrosNoSD++;
}

// Faz parse de 2 ou 3 floats separados por virgula (ex: "-0.198,0.131,0.841")
bool parsearListaFloats(const char* inicio, float* saida, int qtd) {
    const char* p = inicio;
    for (int i = 0; i < qtd; i++) {
        char* endPtr = nullptr;
        saida[i] = strtof(p, &endPtr);
        if (endPtr == p) return false;
        p = endPtr;
        if (i < qtd - 1) {
            if (*p != ',') return false;
            p++;
        }
    }
    return true;
}

// Extrai float apos "X=", "M=", etc. (fallback para linhas brutas nao consolidadas)
bool extrairCampoChave(const char* texto, const char* chave, float* destino) {
    const char* p = strstr(texto, chave);
    if (!p) return false;
    p += strlen(chave);
    char* endPtr = nullptr;
    float val = strtof(p, &endPtr);
    if (endPtr == p) return false;
    *destino = val;
    return true;
}

// Parseia tanto o pacote consolidado do transmissor:
//   "[U0] ACC:-0.198,0.131,0.841 GYR:24.03,-0.53,0.92 TEMP:54.18,31.18"
// quanto eventuais linhas brutas individuais:
//   "[U0] ACC  X=-00.198 Y=+00.131 Z=+00.841"
void parsearPacote(const String& msg) {
    String lower = msg;
    lower.toLowerCase();
    if (lower.indexOf("nada") != -1) return;

    const char* s = msg.c_str();
    bool atualizouAlgo = false;

    // Extrai identificador da unidade "[U0]" ou "U0]"
    const char* fecha = strchr(s, ']');
    if (fecha) {
        const char* ini = (s[0] == '[') ? (s + 1) : s;
        if (fecha > ini && (fecha - ini) < 8) {
            char bufU[8];
            size_t n = (size_t)(fecha - ini);
            memcpy(bufU, ini, n);
            bufU[n] = '\0';
            ultUnidade = String(bufU);
        }
    }

    // 1. Formato consolidado: ACC:x,y,z | GYR:x,y,z | TEMP:m,d
    const char* pAcc = strstr(s, "ACC:");
    if (pAcc) {
        float v[3];
        if (parsearListaFloats(pAcc + 4, v, 3)) {
            ultAccX = v[0];
            ultAccY = v[1];
            ultAccZ = v[2];
            atualizouAlgo = true;
        }
    } else if (strstr(s, "ACC ")) {
        float x, y, z;
        if (extrairCampoChave(s, "X=", &x) &&
            extrairCampoChave(s, "Y=", &y) &&
            extrairCampoChave(s, "Z=", &z)) {
            ultAccX = x;
            ultAccY = y;
            ultAccZ = z;
            atualizouAlgo = true;
        }
    }

    const char* pGyr = strstr(s, "GYR:");
    if (pGyr) {
        float v[3];
        if (parsearListaFloats(pGyr + 4, v, 3)) {
            ultGyrX = v[0];
            ultGyrY = v[1];
            ultGyrZ = v[2];
            atualizouAlgo = true;
        }
    } else if (strstr(s, "GYR ")) {
        float x, y, z;
        if (extrairCampoChave(s, "X=", &x) &&
            extrairCampoChave(s, "Y=", &y) &&
            extrairCampoChave(s, "Z=", &z)) {
            ultGyrX = x;
            ultGyrY = y;
            ultGyrZ = z;
            atualizouAlgo = true;
        }
    }

    const char* pTemp = strstr(s, "TEMP:");
    if (pTemp) {
        float v[2];
        if (parsearListaFloats(pTemp + 5, v, 2)) {
            ultTempM = v[0];
            ultTempD = v[1];
            atualizouAlgo = true;
        }
    } else if (strstr(s, "TEMP ")) {
        float m, d;
        if (extrairCampoChave(s, "M=", &m) &&
            extrairCampoChave(s, "D=", &d)) {
            ultTempM = m;
            ultTempD = d;
            atualizouAlgo = true;
        }
    }

    if (atualizouAlgo) {
        adicionarPontoHistorico(ultAccX, ultAccY, ultAccZ,
                                ultGyrX, ultGyrY, ultGyrZ,
                                ultTempM, ultTempD);
        salvarNoSD();
    }
}

String arrayParaJson(float* arr, int n, int casas) {
    String s = "[";
    for (int i = 0; i < n; i++) {
        s += String(arr[i], casas);
        if (i < n - 1) s += ",";
    }
    s += "]";
    return s;
}

void handleRoot() {
    server.send_P(200, "text/html", INDEX_HTML);
}

void handleData() {
    String escapedRaw = ultimoPayload;
    escapedRaw.replace("\\", "\\\\");
    escapedRaw.replace("\"", "\\\"");
    escapedRaw.replace("\r", "");
    escapedRaw.replace("\n", " ");

    String json = "{";
    json += "\"unidade\":\"" + ultUnidade + "\",";
    json += "\"sd_ok\":" + String(sdDisponivel ? "true" : "false") + ",";
    json += "\"sd_reg\":" + String(registrosNoSD) + ",";
    json += "\"pacotes\":" + String(pacotesRecebidos) + ",";
    json += "\"invalidos\":" + String(pacotesInvalidos) + ",";
    json += "\"replay\":" + String(pacotesReplay) + ",";
    json += "\"seq\":" + String(ultSeq) + ",";
    json += "\"remetente\":" + String(ultRemetente) + ",";
    json += "\"tipo\":" + String(ultTipoMsg) + ",";
    json += "\"cripto_ok\":" + String(ultQuadroValido ? "true" : "false") + ",";
    json += "\"pontos\":" + String(totalPontos) + ",";
    json += "\"rssi\":" + String(ultRssi, 1) + ",";
    json += "\"snr\":" + String(ultSnr, 1) + ",";
    json += "\"raw\":\"" + escapedRaw + "\",";
    json += "\"atual\":{";
    json += "\"ax\":" + String(ultAccX, 3) + ",";
    json += "\"ay\":" + String(ultAccY, 3) + ",";
    json += "\"az\":" + String(ultAccZ, 3) + ",";
    json += "\"gx\":" + String(ultGyrX, 2) + ",";
    json += "\"gy\":" + String(ultGyrY, 2) + ",";
    json += "\"gz\":" + String(ultGyrZ, 2) + ",";
    json += "\"tm\":" + String(ultTempM, 2) + ",";
    json += "\"td\":" + String(ultTempD, 2);
    json += "},\"hist\":{";
    json += "\"ax\":" + arrayParaJson(histAccX, totalPontos, 3) + ",";
    json += "\"ay\":" + arrayParaJson(histAccY, totalPontos, 3) + ",";
    json += "\"az\":" + arrayParaJson(histAccZ, totalPontos, 3) + ",";
    json += "\"gx\":" + arrayParaJson(histGyrX, totalPontos, 2) + ",";
    json += "\"gy\":" + arrayParaJson(histGyrY, totalPontos, 2) + ",";
    json += "\"gz\":" + arrayParaJson(histGyrZ, totalPontos, 2) + ",";
    json += "\"tm\":" + arrayParaJson(histTempM, totalPontos, 2) + ",";
    json += "\"td\":" + arrayParaJson(histTempD, totalPontos, 2);
    json += "}}";

    server.send(200, "application/json", json);
}

void handleDownloadSD() {
    if (!sdDisponivel || !SD.exists(ARQUIVO_SD)) {
        server.send(404, "text/plain", "SD Card ausente ou arquivo /dados.json vazio.");
        return;
    }

    File f = SD.open(ARQUIVO_SD, FILE_READ);
    if (!f) {
        server.send(500, "text/plain", "Erro ao abrir /dados.json no SD.");
        return;
    }

    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "application/json", "");
    server.sendContent("[");

    bool primeiro = true;
    while (f.available()) {
        String linha = f.readStringUntil('\n');
        linha.trim();
        if (linha.length() == 0) continue;
        if (!primeiro) server.sendContent(",");
        server.sendContent(linha);
        primeiro = false;
    }
    server.sendContent("]");
    f.close();
}

void atualizaTelaRX(const String& payload, float rssi) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.print(F("IP: "));
    display.println(WiFi.softAPIP());

    display.setCursor(0, 10);
    display.print(F("RX#"));
    display.print(pacotesRecebidos);
    display.print(F(" SEQ:"));
    display.print(ultSeq);
    display.print(F(" INV:"));
    display.println(pacotesInvalidos);
    display.drawLine(0, 20, 128, 20, SSD1306_WHITE);

    if (ultTipoMsg == AQ_TIPO_DADOS && totalPontos > 0) {
        display.setCursor(0, 24);
        display.print(F("["));
        display.print(ultUnidade);
        display.print(F("] M:"));
        display.print(ultTempM, 1);
        display.print(F(" D:"));
        display.print(ultTempD, 1);
        display.println(F("C"));

        display.setCursor(0, 36);
        display.print(F("A:"));
        display.print(ultAccX, 2);
        display.print(F(","));
        display.print(ultAccY, 2);
        display.print(F(","));
        display.println(ultAccZ, 2);

        display.setCursor(0, 48);
        display.print(F("G:"));
        display.print(ultGyrX, 1);
        display.print(F(","));
        display.print(ultGyrY, 1);
        display.print(F(","));
        display.println(ultGyrZ, 1);
    } else {
        display.setCursor(0, 24);
        display.println(payload);
    }

    display.display();
}

void setup() {
    Serial.begin(115200);

    // 1. Liga OLED
    pinMode(VEXT_PIN, OUTPUT);
    digitalWrite(VEXT_PIN, LOW);
    delay(50);

    Wire.begin(OLED_SDA, OLED_SCL);
    if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
        Serial.println(F("Falha OLED"));
        while (true) {
            delay(1000);
        }
    }

    // 2. Inicializa SD Card no barramento HSPI dedicado
    spiSD.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (SD.begin(SD_CS, spiSD)) {
        sdDisponivel = true;
        Serial.println(F("[SD] Cartao SD montado com sucesso!"));
        carregarHistoricoDoSD();
    } else {
        sdDisponivel = false;
        Serial.println(F("[SD] Cartao SD nao detectado. Operando apenas em RAM."));
    }

    // 3. Cria a rede Wi-Fi (Access Point)
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    IPAddress IP = WiFi.softAPIP();

    Serial.print(F("[WiFi AP] Rede: "));
    Serial.println(AP_SSID);
    Serial.print(F("[WiFi AP] Acesse: http://"));
    Serial.println(IP);

    // 4. Configura rotas do Servidor Web
    server.on("/", handleRoot);
    server.on("/data", handleData);
    server.on("/sd", handleDownloadSD);
    server.begin();

    // 5. Inicializa Rádio LoRa SX1262 no barramento SPI padrão
    SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
    int state = radio.begin(915.0, 125.0, 9, 7, 0x12, 14, 8);

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.print(F("IP: "));
    display.println(IP);

    display.setCursor(0, 10);
    display.print(F("SD: "));
    display.println(sdDisponivel ? "OK (" + String(registrosNoSD) + " reg)" : "Nao detectado");

    if (state != RADIOLIB_ERR_NONE) {
        display.setCursor(0, 28);
        display.print(F("Erro LoRa: "));
        display.println(state);
        display.display();
        while (true) {
            delay(1000);
        }
    }

    display.setCursor(0, 28);
    display.println(F("Aguardando pacotes..."));
    display.display();
}

void loop() {
    server.handleClient();

    uint8_t quadroRX[AQ_MAX_QUADRO];
    int state = radio.receive(quadroRX, sizeof(quadroRX), 2000);

    if (state == RADIOLIB_ERR_NONE) {
        size_t tamRX = radio.getPacketLength();
        ultRssi = radio.getRSSI();
        ultSnr = radio.getSNR();

        if (tamRX == 0 || tamRX > sizeof(quadroRX)) {
            pacotesInvalidos++;
            ultQuadroValido = false;
            Serial.print(F("[RX] Quadro com tamanho invalido: "));
            Serial.println(tamRX);
            return;
        }

        AquaviarioCabecalho cab;
        uint8_t textoRX[AQ_MAX_PAYLOAD + 1];
        size_t tamTexto = 0;
        bool decifrou = aquaviarioDesmontarQuadro(quadroRX, tamRX, &cab,
                                                  textoRX, sizeof(textoRX) - 1, &tamTexto);
        textoRX[tamTexto] = '\0';

        if (!decifrou || cab.remetente != REMETENTE_ESPERADO) {
            pacotesInvalidos++;
            ultQuadroValido = false;
            Serial.print(F("[RX] Quadro REJEITADO (cabecalho/tag/remetente) tam="));
            Serial.print(tamRX);
            Serial.print(F(" RSSI="));
            Serial.println(ultRssi, 1);
            return;
        }

        if (!aquaviarioSeqAceito(&antiReplay, &cab)) {
            pacotesReplay++;
            ultQuadroValido = false;
            Serial.print(F("[RX] Replay descartado seq="));
            Serial.println(cab.seq);
            return;
        }

        pacotesRecebidos++;
        ultQuadroValido = true;
        ultSeq = cab.seq;
        ultRemetente = cab.remetente;
        ultTipoMsg = cab.tipo;

        String recebido((const char*)textoRX, tamTexto);
        ultimoPayload = recebido;

        if (cab.tipo == AQ_TIPO_DADOS) {
            parsearPacote(recebido);
        }
        atualizaTelaRX(recebido, ultRssi);

        Serial.print(F("[RX #"));
        Serial.print(pacotesRecebidos);
        Serial.print(F("] tipo="));
        Serial.print(cab.tipo == AQ_TIPO_HEARTBEAT ? "HEARTBEAT" : "DADOS");
        Serial.print(F(" id="));
        Serial.print(cab.remetente);
        Serial.print(F(" seq="));
        Serial.print(cab.seq);
        Serial.print(F(" descrifrado=\""));
        Serial.print(recebido);
        Serial.println(F("\""));
    }
}
