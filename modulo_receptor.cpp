/**
 * @Author: Diogo Bandeira Assunção
 * @Date:   2026-12-09 12:28:49
 * @Last Modified by:   Diogo Bandeira Assunção
 * @Last Modified time: 2026-12-11 09:19:02
 */
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <FS.h>
#include <SD.h>
#include <RadioLib.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Configurações do Ponto de Acesso Wi-Fi (AP)
const char* AP_SSID = "Heltec-LoRa-Monitor";
const char* AP_PASS = "12345678";

/*****************************************************************************
**                INTERNAL OLED DISPLAY PINS DEFINITION
*****************************************************************************/

#define VEXT_PIN    36
#define OLED_SDA    17
#define OLED_SCL    18
#define OLED_RST    21

/*****************************************************************************
**                LoRa MODULE PINS DEFINITION
*****************************************************************************/

#define LORA_SCK    9
#define LORA_MISO   11
#define LORA_MOSI   10
#define LORA_CS     8
#define LORA_RST    12
#define LORA_BUSY   13
#define LORA_DIO1   14

/*****************************************************************************
**                SDCARD MODULE PINS DEFINITION
*****************************************************************************/

#define SD_CS       47
#define SD_SCK      48
#define SD_MOSI     33
#define SD_MISO     34

const char* ARQUIVO_SD     = "/dados.json";
#define MAX_REGISTROS_SD   500 
#define MANTER_APOS_LIMPAR 250 

Adafruit_SSD1306 display(128, 64, &Wire, OLED_RST);
SX1262 radio = new Module(LORA_CS, LORA_DIO1, LORA_RST, LORA_BUSY);
WebServer server(80);
SPIClass spiSD(HSPI);

bool sdDisponivel = false;
uint32_t registrosNoSD = 0;


#define MAX_PONTOS 30
float histTemp[MAX_PONTOS];
float histUmid[MAX_PONTOS];
float histPh[MAX_PONTOS];
float histQual[MAX_PONTOS];
float histPres[MAX_PONTOS];
float histVibr[MAX_PONTOS];
int totalPontos = 0;


float ultTemp = 0, ultUmid = 0, ultPh = 0, ultQual = 0, ultPres = 0, ultVibr = 0;
float ultRssi = 0, ultSnr = 0;
String ultimoPayload = "Aguardando...";
uint32_t pacotesRecebidos = 0;

// Página HTML + Gráficos SVG embutida na Flash
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Telemetria LoRa - Heltec V4</title>
  <style>
    body { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; background: #0f172a; color: #f8fafc; margin: 0; padding: 16px; }
    header { display: flex; justify-content: space-between; align-items: center; flex-wrap: wrap; border-bottom: 1px solid #334155; padding-bottom: 12px; margin-bottom: 16px; gap: 8px; }
    h1 { font-size: 1.25rem; margin: 0; color: #38bdf8; }
    .badges { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; }
    .rf-badge { background: #1e293b; border: 1px solid #334155; padding: 6px 12px; border-radius: 8px; font-size: 0.85rem; }
    .btn-sd { background: #0284c7; color: #fff; text-decoration: none; padding: 6px 12px; border-radius: 8px; font-size: 0.85rem; font-weight: 600; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 16px; }
    .card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 16px; }
    .card-header { display: flex; justify-content: space-between; align-items: baseline; margin-bottom: 10px; }
    .title { font-size: 0.95rem; color: #94a3b8; font-weight: 600; }
    .value { font-size: 1.5rem; font-weight: 700; }
    svg { width: 100%; height: 110px; background: #0f172a; border-radius: 8px; overflow: visible; }
    .raw { margin-top: 16px; font-family: monospace; font-size: 0.85rem; color: #94a3b8; background: #1e293b; padding: 10px; border-radius: 8px; word-break: break-all; }
  </style>
</head>
<body>
  <header>
    <h1>Monitoramento LoRa (915 MHz)</h1>
    <div class="badges">
      <div class="rf-badge" id="sdInfo">SD: --</div>
      <div class="rf-badge" id="rfInfo">Pacotes: 0 | RSSI: -- dBm | SNR: -- dB</div>
      <a class="btn-sd" href="/sd" target="_blank">Baixar dados.json</a>
    </div>
  </header>

  <div class="grid">
    <div class="card">
      <div class="card-header"><span class="title">Temperatura</span><span class="value" style="color:#f97316" id="vTemp">-- °C</span></div>
      <svg id="gTemp" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
    <div class="card">
      <div class="card-header"><span class="title">Umidade</span><span class="value" style="color:#38bdf8" id="vUmid">-- %</span></div>
      <svg id="gUmid" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
    <div class="card">
      <div class="card-header"><span class="title">pH da Água</span><span class="value" style="color:#a855f7" id="vPh">--</span></div>
      <svg id="gPh" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
    <div class="card">
      <div class="card-header"><span class="title">Qualidade (TDS)</span><span class="value" style="color:#22c55e" id="vQual">-- ppm</span></div>
      <svg id="gQual" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
    <div class="card">
      <div class="card-header"><span class="title">Pressão Atmosférica</span><span class="value" style="color:#eab308" id="vPres">-- hPa</span></div>
      <svg id="gPres" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
    <div class="card">
      <div class="card-header"><span class="title">Vibração</span><span class="value" style="color:#ec4899" id="vVibr">-- g</span></div>
      <svg id="gVibr" viewBox="0 0 300 100" preserveAspectRatio="none"></svg>
    </div>
  </div>

  <div class="raw" id="rawBox">Último pacote: Aguardando...</div>

  <script>
    function desenharGrafico(svgId, dados, cor) {
      const svg = document.getElementById(svgId);
      if (!dados || dados.length === 0) return;
      if (dados.length === 1) dados = [dados[0], dados[0]];

      const min = Math.min(...dados);
      const max = Math.max(...dados);
      const range = (max - min) === 0 ? 1 : (max - min);

      const pts = dados.map((val, i) => {
        const x = (i / (dados.length - 1)) * 300;
        const y = 90 - ((val - min) / range) * 80;
        return `${x.toFixed(1)},${y.toFixed(1)}`;
      }).join(' ');

      svg.innerHTML = `<polyline fill="none" stroke="${cor}" stroke-width="2.5" points="${pts}" />`;
    }

    async function atualizar() {
      try {
        const res = await fetch('/data');
        const d = await res.json();

        document.getElementById('sdInfo').innerText = d.sd_ok ? `SD: ${d.sd_reg} reg.` : 'SD: Ausente';
        document.getElementById('rfInfo').innerText = `Pacotes: ${d.pacotes} | RSSI: ${d.rssi.toFixed(1)} dBm | SNR: ${d.snr.toFixed(1)} dB`;
        document.getElementById('rawBox').innerText = `Último pacote: ${d.raw}`;

        if (d.pontos > 0) {
          document.getElementById('vTemp').innerText = `${d.atual.temp.toFixed(1)} °C`;
          document.getElementById('vUmid').innerText = `${d.atual.umid.toFixed(1)} %`;
          document.getElementById('vPh').innerText   = `${d.atual.ph.toFixed(2)}`;
          document.getElementById('vQual').innerText = `${d.atual.qual.toFixed(0)} ppm`;
          document.getElementById('vPres').innerText = `${d.atual.pres.toFixed(1)} hPa`;
          document.getElementById('vVibr').innerText = `${d.atual.vibr.toFixed(2)} g`;

          desenharGrafico('gTemp', d.hist.temp, '#f97316');
          desenharGrafico('gUmid', d.hist.umid, '#38bdf8');
          desenharGrafico('gPh',   d.hist.ph,   '#a855f7');
          desenharGrafico('gQual', d.hist.qual, '#22c55e');
          desenharGrafico('gPres', d.hist.pres, '#eab308');
          desenharGrafico('gVibr', d.hist.vibr, '#ec4899');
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

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  adicionarPontoHistorico
 *  Description:  
 * =====================================================================================
 */

void adicionarPontoHistorico(float t, float u, float ph, float q, float p, float v) {
  if (totalPontos < MAX_PONTOS) {
    histTemp[totalPontos] = t;
    histUmid[totalPontos] = u;
    histPh[totalPontos]   = ph;
    histQual[totalPontos] = q;
    histPres[totalPontos] = p;
    histVibr[totalPontos] = v;
    totalPontos++;
  } else {
    for (int i = 0; i < MAX_PONTOS - 1; i++) {
      histTemp[i] = histTemp[i + 1];
      histUmid[i] = histUmid[i + 1];
      histPh[i]   = histPh[i + 1];
      histQual[i] = histQual[i + 1];
      histPres[i] = histPres[i + 1];
      histVibr[i] = histVibr[i + 1];
    }
    histTemp[MAX_PONTOS - 1] = t;
    histUmid[MAX_PONTOS - 1] = u;
    histPh[MAX_PONTOS - 1]   = ph;
    histQual[MAX_PONTOS - 1] = q;
    histPres[MAX_PONTOS - 1] = p;
    histVibr[MAX_PONTOS - 1] = v;
  }
}

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  extrairValor
 *  Description:  
 * =====================================================================================
 */

float extrairValor(const String& msg, const String& chave, float valorAtual) {
  String msgLower = msg;
  String chaveLower = chave;
  msgLower.toLowerCase();
  chaveLower.toLowerCase();

  int idx = msgLower.indexOf(chaveLower);
  if (idx == -1) return valorAtual;

  idx += chaveLower.length();
  while (idx < (int)msg.length() && msg[idx] == ' ') {
    idx++;
  }

  String numStr = "";
  while (idx < (int)msg.length()) {
    char c = msg[idx];
    if ((c >= '0' && c <= '9') || c == '.' || c == '-') {
      numStr += c;
      idx++;
    } else {
      break;
    }
  }

  if (numStr.length() > 0) {
    return numStr.toFloat();
  }
  return valorAtual;
}

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  carregarHistoricoDoSD
 *  Description:  
 * =====================================================================================
 */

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

    if (atual >= pular) {
      ultTemp = extrairValor(linha, "\"t\":",  ultTemp);
      ultUmid = extrairValor(linha, "\"u\":",  ultUmid);
      ultPh   = extrairValor(linha, "\"ph\":", ultPh);
      ultQual = extrairValor(linha, "\"q\":",  ultQual);
      ultPres = extrairValor(linha, "\"p\":",  ultPres);
      ultVibr = extrairValor(linha, "\"v\":",  ultVibr);
      adicionarPontoHistorico(ultTemp, ultUmid, ultPh, ultQual, ultPres, ultVibr);
    }
    atual++;
  }
  f.close();

  Serial.print(F("[SD] Registros carregados: "));
  Serial.println(registrosNoSD);
}

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  limparRegistrosAntigosSD
 *  Description:  
 * =====================================================================================
 */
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

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  salvarNoSD
 *  Description:  
 * =====================================================================================
 */

void salvarNoSD(float t, float u, float ph, float q, float p, float v, float rssi, float snr) {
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
  linhaJson += "\"t\":"  + String(t, 1) + ",";
  linhaJson += "\"u\":"  + String(u, 1) + ",";
  linhaJson += "\"ph\":" + String(ph, 2) + ",";
  linhaJson += "\"q\":"  + String(q, 0) + ",";
  linhaJson += "\"p\":"  + String(p, 1) + ",";
  linhaJson += "\"v\":"  + String(v, 2) + ",";
  linhaJson += "\"rssi\":" + String(rssi, 1) + ",";
  linhaJson += "\"snr\":"  + String(snr, 1);
  linhaJson += "}";

  f.println(linhaJson);
  f.close();
  registrosNoSD++;
}

/* 
 * ===  FUNCTION  ======================================================================
 *         Name:  parsearPacote
 *  Description:  
 * =====================================================================================
 */

void parsearPacote(const String& msg) {
  String lower = msg;
  lower.toLowerCase();
  if (lower.indexOf("nada") != -1) return;

  if (lower.indexOf("t:") != -1 || lower.indexOf("u:") != -1 || lower.indexOf("ph:") != -1 ||
      lower.indexOf("q:") != -1 || lower.indexOf("p:") != -1 || lower.indexOf("v:") != -1) {
    ultTemp = extrairValor(msg, "t:",  ultTemp);
    ultUmid = extrairValor(msg, "u:",  ultUmid);
    ultPh   = extrairValor(msg, "ph:", ultPh);
    ultQual = extrairValor(msg, "q:",  ultQual);
    ultPres = extrairValor(msg, "p:",  ultPres);
    ultVibr = extrairValor(msg, "v:",  ultVibr);

    adicionarPontoHistorico(ultTemp, ultUmid, ultPh, ultQual, ultPres, ultVibr);
    salvarNoSD(ultTemp, ultUmid, ultPh, ultQual, ultPres, ultVibr, ultRssi, ultSnr);
  }
}

String arrayParaJson(float* arr, int n) {
  String s = "[";
  for (int i = 0; i < n; i++) {
    s += String(arr[i], 2);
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
  json += "\"sd_ok\":" + String(sdDisponivel ? "true" : "false") + ",";
  json += "\"sd_reg\":" + String(registrosNoSD) + ",";
  json += "\"pacotes\":" + String(pacotesRecebidos) + ",";
  json += "\"pontos\":" + String(totalPontos) + ",";
  json += "\"rssi\":" + String(ultRssi, 1) + ",";
  json += "\"snr\":" + String(ultSnr, 1) + ",";
  json += "\"raw\":\"" + escapedRaw + "\",";
  json += "\"atual\":{";
  json += "\"temp\":" + String(ultTemp, 1) + ",";
  json += "\"umid\":" + String(ultUmid, 1) + ",";
  json += "\"ph\":"   + String(ultPh, 2) + ",";
  json += "\"qual\":" + String(ultQual, 0) + ",";
  json += "\"pres\":" + String(ultPres, 1) + ",";
  json += "\"vibr\":" + String(ultVibr, 2);
  json += "},\"hist\":{";
  json += "\"temp\":" + arrayParaJson(histTemp, totalPontos) + ",";
  json += "\"umid\":" + arrayParaJson(histUmid, totalPontos) + ",";
  json += "\"ph\":"   + arrayParaJson(histPh, totalPontos) + ",";
  json += "\"qual\":" + arrayParaJson(histQual, totalPontos) + ",";
  json += "\"pres\":" + arrayParaJson(histPres, totalPontos) + ",";
  json += "\"vibr\":" + arrayParaJson(histVibr, totalPontos);
  json += "}}";

  server.send(200, "application/json", json);
}

// Rota para visualizar ou baixar o arquivo JSON completo armazenado no SD Card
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

  // Envia como um array JSON válido envolvendo as linhas NDJSON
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
  display.print(F(" SD:"));
  display.println(sdDisponivel ? String(registrosNoSD) : String("OFF"));
  display.drawLine(0, 20, 128, 20, SSD1306_WHITE);

  display.setCursor(0, 24);
  display.println(payload);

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
    while (true) { delay(1000); }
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
    while (true) { delay(1000); }
  }

  display.setCursor(0, 28);
  display.println(F("Aguardando pacotes..."));
  display.display();
}

void loop() {
  server.handleClient();

  String recebido;
  int state = radio.receive(recebido, 50);

  if (state == RADIOLIB_ERR_NONE) {
    pacotesRecebidos++;
    ultRssi = radio.getRSSI();
    ultSnr = radio.getSNR();
    ultimoPayload = recebido;

    parsearPacote(recebido);
    atualizaTelaRX(recebido, ultRssi);

    Serial.print(F("[RX #"));
    Serial.print(pacotesRecebidos);
    Serial.print(F("] "));
    Serial.println(recebido);
  }
}
