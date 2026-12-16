#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>
#include <Wire.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "aquaviario_crypto.h"  // cabecalho do quadro + AES-256-GCM (compartilhado com o receptor)

// Pinos da UART externa (Serial1)
#define UART_RX_PIN 4
#define UART_TX_PIN 5
#define UART_BAUD 115200

// Intervalo (ms) para enviar "nada na uart" caso nenhum dado chegue
#define INTERVALO_HEARTBEAT_MS 3000

// Tempo maximo (ms) aguardando os 3 blocos (ACC, GYR, TEMP) de um mesmo ciclo
#define JANELA_AGREGACAO_MS 250

// Numero maximo de unidades simultaneas na rede de sensores (ex: U0..U7)
#define MAX_UNIDADES 8
#define UART_LINE_BUF_SIZE 128

// Pinos do Display OLED e Vext
#define VEXT_PIN 36
#define OLED_SDA 17
#define OLED_SCL 18
#define OLED_RST 21

// Pinos do rádio SX1262
#define LORA_SCK 9
#define LORA_MISO 11
#define LORA_MOSI 10
#define LORA_CS 8
#define LORA_RST 12
#define LORA_BUSY 13
#define LORA_DIO1 14

Adafruit_SSD1306 display(128, 64, &Wire, OLED_RST);
SX1262 radio = new Module(LORA_CS, LORA_DIO1, LORA_RST, LORA_BUSY);

uint32_t pacotesEnviados = 0;
uint32_t ultimoEnvioMs = 0;

// --- Estado do protocolo seguro (cabecalho + criptografia) ---
uint32_t bootIdTX = 0;  // aleatorio a cada boot (anti-replay no receptor)
uint32_t seqTX = 0;     // contador crescente por boot, vai no cabecalho

// --- Buffer de agregacao por unidade (ACC + GYR + TEMP) ---
typedef struct {
    bool emUso;
    char id[8];  // ex: "U0", "U1"
    bool temAcc;
    bool temGyr;
    bool temTemp;
    float accX, accY, accZ;
    float gyrX, gyrY, gyrZ;
    float tempM, tempD;
    uint32_t inicioCicloMs;
} BufferUnidade;

BufferUnidade unidades[MAX_UNIDADES];
char uartLineBuf[UART_LINE_BUF_SIZE];
size_t uartLineLen = 0;

void atualizaTelaTX(const String& payload, int statusEnvio, uint32_t seq, size_t tamQuadro) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.print(F("TX:"));
    display.print(pacotesEnviados);
    display.print(F(" SEQ:"));
    display.print(seq);
    display.print(F(" "));
    display.print(tamQuadro);
    display.println(F("B"));
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setCursor(0, 14);
    display.println(payload);

    display.drawLine(0, 48, 128, 48, SSD1306_WHITE);
    display.setCursor(0, 53);
    if (statusEnvio == RADIOLIB_ERR_NONE) {
        display.print(F("Status: Enviado OK"));
    } else {
        display.print(F("Erro LoRa: "));
        display.print(statusEnvio);
    }

    display.display();
}

// Monta o CABECALHO (magic/versao/tipo/id/bootId/seq/tamanho), CIFRA o
// payload com AES-256-GCM (aquaviario_crypto.h) e transmite o quadro binario.
void transmitirLoRa(String payload, uint8_t tipoMsg) {
    if (payload.length() > AQ_MAX_PAYLOAD) {
        Serial.println(F("[Aviso TX] Payload maior que o limite seguro, truncando..."));
        payload = payload.substring(0, AQ_MAX_PAYLOAD);
    }

    uint8_t quadro[AQ_MAX_QUADRO];
    size_t tamQuadro = 0;
    bool montou = aquaviarioMontarQuadro(tipoMsg, AQ_ID_TRANSMISSOR, bootIdTX, seqTX,
                                         (const uint8_t*)payload.c_str(), payload.length(),
                                         quadro, sizeof(quadro), &tamQuadro);
    if (!montou) {
        Serial.println(F("[Erro TX] Falha ao montar/cifrar o quadro."));
        atualizaTelaTX(payload, RADIOLIB_ERR_NONE - 1, seqTX, 0);
        ultimoEnvioMs = millis();
        return;
    }

    uint32_t seqUsado = seqTX;
    int state = radio.transmit(quadro, tamQuadro);
    if (state == RADIOLIB_ERR_NONE) {
        pacotesEnviados++;
        seqTX++;
    }

    Serial.print(F("[LoRa TX] tipo="));
    Serial.print(tipoMsg == AQ_TIPO_HEARTBEAT ? "HEARTBEAT" : "DADOS");
    Serial.print(F(" seq="));
    Serial.print(seqUsado);
    Serial.print(F(" quadro="));
    Serial.print(tamQuadro);
    Serial.print(F("B texto=\""));
    Serial.print(payload);
    Serial.print(F("\" | Status: "));
    Serial.println(state);

    atualizaTelaTX(payload, state, seqUsado, tamQuadro);
    ultimoEnvioMs = millis();
}

// Extrai o valor numerico apos uma chave (ex: "X=", "M=") na linha da UART
bool extrairCampoFloat(const char* texto, const char* chave, float* destino) {
    const char* p = strstr(texto, chave);
    if (!p) return false;

    p += strlen(chave);
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    char* endPtr = nullptr;
    float val = strtof(p, &endPtr);
    if (endPtr == p) return false;

    *destino = val;
    return true;
}

// Localiza ou aloca slot para o ID da unidade (ex: "U0")
BufferUnidade* obterBufferUnidade(const char* id) {
    for (int i = 0; i < MAX_UNIDADES; i++) {
        if (unidades[i].emUso && strcmp(unidades[i].id, id) == 0) {
            return &unidades[i];
        }
    }
    for (int i = 0; i < MAX_UNIDADES; i++) {
        if (!unidades[i].emUso) {
            memset(&unidades[i], 0, sizeof(BufferUnidade));
            unidades[i].emUso = true;
            strncpy(unidades[i].id, id, sizeof(unidades[i].id) - 1);
            return &unidades[i];
        }
    }
    return nullptr;
}

// Consolida os blocos disponiveis da unidade em um unico payload e envia via LoRa
void flushUnidade(BufferUnidade* u) {
    if (!u || (!u->temAcc && !u->temGyr && !u->temTemp)) return;

    char payload[AQ_MAX_PAYLOAD + 1];
    int pos = snprintf(payload, sizeof(payload), "[%s]", u->id);

    if (u->temAcc && pos < (int)sizeof(payload)) {
        pos += snprintf(payload + pos, sizeof(payload) - pos,
                        " ACC:%.3f,%.3f,%.3f", u->accX, u->accY, u->accZ);
    }
    if (u->temGyr && pos < (int)sizeof(payload)) {
        pos += snprintf(payload + pos, sizeof(payload) - pos,
                        " GYR:%.2f,%.2f,%.2f", u->gyrX, u->gyrY, u->gyrZ);
    }
    if (u->temTemp && pos < (int)sizeof(payload)) {
        pos += snprintf(payload + pos, sizeof(payload) - pos,
                        " TEMP:%.2f,%.2f", u->tempM, u->tempD);
    }

    u->temAcc = false;
    u->temGyr = false;
    u->temTemp = false;
    u->inicioCicloMs = 0;

    transmitirLoRa(String(payload), AQ_TIPO_DADOS);
}

// Processa uma linha recebida da rede de sensores:
//   "[U0] ACC  X=-00.198 Y=+00.131 Z=+00.841"
//   "U0] ACC  X=-00.198 Y=+00.131 Z=+00.841"  (tolerante a '[' perdido)
//   "[U0] GYR  X=+024.03 Y=-000.53 Z=+000.92"
//   "[U0] TEMP M=+054.18 D=+031.18"
void processarLinhaSensor(char* linha) {
    // Trim inicial e final
    while (*linha == ' ' || *linha == '\t') linha++;
    size_t len = strlen(linha);
    while (len > 0 && (linha[len - 1] == ' ' || linha[len - 1] == '\t' ||
                       linha[len - 1] == '\r' || linha[len - 1] == '\n')) {
        linha[--len] = '\0';
    }
    if (len == 0) return;

    // Localiza delimitador ']' do cabecalho da unidade
    char* fechaColchete = strchr(linha, ']');
    if (!fechaColchete) {
        Serial.print(F("[UART Ignorado] Formato invalido: "));
        Serial.println(linha);
        return;
    }

    *fechaColchete = '\0';
    const char* idPtr = linha;
    if (*idPtr == '[') idPtr++;
    while (*idPtr == ' ' || *idPtr == '\t') idPtr++;

    // Valida identificador de unidade (ex: U0, U1...)
    if ((idPtr[0] != 'U' && idPtr[0] != 'u') || !isdigit((unsigned char)idPtr[1])) {
        Serial.print(F("[UART Ignorado] Unidade invalida: "));
        Serial.println(idPtr);
        return;
    }

    char idNorm[8];
    snprintf(idNorm, sizeof(idNorm), "U%s", idPtr + 1);

    char* corpo = fechaColchete + 1;
    while (*corpo == ' ' || *corpo == '\t') corpo++;

    BufferUnidade* u = obterBufferUnidade(idNorm);
    if (!u) {
        Serial.println(F("[UART Erro] Limite de unidades atingido."));
        return;
    }

    if (strncmp(corpo, "ACC", 3) == 0) {
        float x, y, z;
        if (extrairCampoFloat(corpo + 3, "X=", &x) &&
            extrairCampoFloat(corpo + 3, "Y=", &y) &&
            extrairCampoFloat(corpo + 3, "Z=", &z)) {
            // Se ja havia ACC pendente do ciclo anterior incompleto, envia antes
            if (u->temAcc) flushUnidade(u);
            if (!u->temAcc && !u->temGyr && !u->temTemp) u->inicioCicloMs = millis();

            u->accX = x;
            u->accY = y;
            u->accZ = z;
            u->temAcc = true;
        }
    } else if (strncmp(corpo, "GYR", 3) == 0) {
        float x, y, z;
        if (extrairCampoFloat(corpo + 3, "X=", &x) &&
            extrairCampoFloat(corpo + 3, "Y=", &y) &&
            extrairCampoFloat(corpo + 3, "Z=", &z)) {
            if (u->temGyr) flushUnidade(u);
            if (!u->temAcc && !u->temGyr && !u->temTemp) u->inicioCicloMs = millis();

            u->gyrX = x;
            u->gyrY = y;
            u->gyrZ = z;
            u->temGyr = true;
        }
    } else if (strncmp(corpo, "TEMP", 4) == 0) {
        float m, d;
        if (extrairCampoFloat(corpo + 4, "M=", &m) &&
            extrairCampoFloat(corpo + 4, "D=", &d)) {
            if (u->temTemp) flushUnidade(u);
            if (!u->temAcc && !u->temGyr && !u->temTemp) u->inicioCicloMs = millis();

            u->tempM = m;
            u->tempD = d;
            u->temTemp = true;
        }
    } else {
        Serial.print(F("[UART Ignorado] Tipo desconhecido: "));
        Serial.println(corpo);
        return;
    }

    // Ciclo completo (ACC + GYR + TEMP): transmite imediatamente
    if (u->temAcc && u->temGyr && u->temTemp) {
        flushUnidade(u);
    }
}

void setup() {
    Serial.begin(115200);
    memset(unidades, 0, sizeof(unidades));

    Serial1.begin(UART_BAUD, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);

    // Liga Vext para energizar o OLED
    pinMode(VEXT_PIN, OUTPUT);
    digitalWrite(VEXT_PIN, LOW);
    delay(50);

    Wire.begin(OLED_SDA, OLED_SCL);
    if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
        Serial.println(F("Falha ao iniciar o OLED SSD1306"));
        while (true) {
            delay(1000);
        }
    }

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println(F("HELTEC V4 - UART TX"));
    display.setCursor(0, 16);
    display.println(F("Iniciando SX1262..."));
    display.display();

    SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
    int state = radio.begin(915.0, 125.0, 9, 7, 0x12, 14, 8);

    if (state != RADIOLIB_ERR_NONE) {
        display.setCursor(0, 32);
        display.print(F("Erro LoRa: "));
        display.println(state);
        display.display();
        while (true) {
            delay(1000);
        }
    }

    bootIdTX = aquaviarioGerarBootId();
    seqTX = 0;
    Serial.print(F("[Proto AQ] BootID=0x"));
    Serial.println(bootIdTX, HEX);

    display.setCursor(0, 32);
    display.println(F("Monitorando UART..."));
    display.display();
    ultimoEnvioMs = millis();
}

void loop() {
    // 1. Leitura nao-bloqueante da UART1 linha a linha
    while (Serial1.available() > 0) {
        char c = (char)Serial1.read();
        if (c == '\n') {
            uartLineBuf[uartLineLen] = '\0';
            processarLinhaSensor(uartLineBuf);
            uartLineLen = 0;
        } else if (c != '\r') {
            if (uartLineLen < UART_LINE_BUF_SIZE - 1) {
                uartLineBuf[uartLineLen++] = c;
            } else {
                // Linha excedeu buffer: descarta e reseta para evitar lixo
                uartLineLen = 0;
            }
        }
    }

    // 2. Despacha pacotes parciais se uma das linhas do ciclo atrasar > 250 ms
    uint32_t agora = millis();
    for (int i = 0; i < MAX_UNIDADES; i++) {
        if (unidades[i].emUso &&
            (unidades[i].temAcc || unidades[i].temGyr || unidades[i].temTemp) &&
            (agora - unidades[i].inicioCicloMs >= JANELA_AGREGACAO_MS)) {
            flushUnidade(&unidades[i]);
        }
    }

    // 3. Heartbeat se nenhuma telemetria foi enviada dentro do intervalo
    if (millis() - ultimoEnvioMs >= INTERVALO_HEARTBEAT_MS) {
        transmitirLoRa("nada na uart", AQ_TIPO_HEARTBEAT);
    }
}
