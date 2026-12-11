#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <RadioLib.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Pinos da UART externa (Serial1)
#define UART_RX_PIN 4
#define UART_TX_PIN 5
#define UART_BAUD   115200

// Intervalo (ms) para enviar "nada na uart" caso nenhum dado chegue
#define INTERVALO_HEARTBEAT_MS 3000

// Pinos do Display OLED e Vext
#define VEXT_PIN    36
#define OLED_SDA    17
#define OLED_SCL    18
#define OLED_RST    21

// Pinos do rádio SX1262
#define LORA_SCK    9
#define LORA_MISO   11
#define LORA_MOSI   10
#define LORA_CS     8
#define LORA_RST    12
#define LORA_BUSY   13
#define LORA_DIO1   14

Adafruit_SSD1306 display(128, 64, &Wire, OLED_RST);
SX1262 radio = new Module(LORA_CS, LORA_DIO1, LORA_RST, LORA_BUSY);

uint32_t pacotesEnviados = 0;
uint32_t ultimoEnvioMs = 0;

void atualizaTelaTX(const String& payload, int statusEnvio) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 0);
  display.print(F("UART->LoRa | TX: "));
  display.println(pacotesEnviados);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setCursor(0, 15);
  display.println(F("Enviado:"));
  display.setCursor(0, 25);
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

void transmitirLoRa(String payload) {
  int state = radio.transmit(payload);
  if (state == RADIOLIB_ERR_NONE) {
    pacotesEnviados++;
  }

  Serial.print(F("[LoRa TX] "));
  Serial.print(payload);
  Serial.print(F(" | Status: "));
  Serial.println(state);

  atualizaTelaTX(payload, state);
  ultimoEnvioMs = millis();
}

void setup() {
  Serial.begin(115200);

  // UART1 com timeout de 200 ms para não picotar pacotes vindos do PC/sensor
  Serial1.begin(UART_BAUD, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);
  Serial1.setTimeout(200);

  // Liga Vext para energizar o OLED
  pinMode(VEXT_PIN, OUTPUT);
  digitalWrite(VEXT_PIN, LOW);
  delay(50);

  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("Falha ao iniciar o OLED SSD1306"));
    while (true) { delay(1000); }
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
    while (true) { delay(1000); }
  }

  display.setCursor(0, 32);
  display.println(F("Monitorando UART..."));
  display.display();
  ultimoEnvioMs = millis();
}

void loop() {
  if (Serial1.available() > 0) {
    String payload = Serial1.readStringUntil('\n');
    payload.trim();

    if (payload.length() > 0) {
      if (payload.length() > 255) {
        payload = payload.substring(0, 255);
      }
      transmitirLoRa(payload);
      return;
    }
  }

  if (millis() - ultimoEnvioMs >= INTERVALO_HEARTBEAT_MS) {
    transmitirLoRa("nada na uart");
  }
}
