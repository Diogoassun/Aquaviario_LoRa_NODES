/**
 * aquaviario_crypto.h
 * ---------------------------------------------------------------------------
 * Protocolo de quadro seguro ("cabecalho + criptografia") do Aquaviarios.
 *
 * ESTE ARQUIVO E COMPARTILHADO: deve ser o MESMO nos dois dispositivos
 * (transmissor e receptor) - e assim ele contem a mesma chave, o mesmo
 * formato de cabecalho e o mesmo algoritmo dos dois lados.
 *
 * Criptografia: AES-256-GCM (AEAD - confidencialidade + autenticidade)
 *   - payload cifrado: ninguem le a telemetria no ar;
 *   - tag de autenticacao sobre o CABECALHO + payload cifrado: qualquer
 *     byte alterado no ar faz a descriptografia falhar e o pacote e
 *     descartado no receptor;
 *   - nonce aleatorio de 12 bytes a cada mensagem (nunca reutilizar).
 *
 * Quadro transmitido por LoRa (limite do SX1262: 255 bytes):
 *
 *   CABECALHO (16 B, em claro, autenticado como AAD)
 *   +---+-------+------+---------+---------+------+---------+
 *   |Magic| Versao| Tipo | SenderID| BootID  | Seq  | TamPayload |
 *   | "AQ"|  1 B  | 1 B  |  2 B    |  4 B     | 4 B  | 2 B (BE)   |
 *   +---+-------+------+---------+---------+------+---------+
 *   NONCE (12 B, aleatorio por mensagem)
 *   PAYLOAD CIFRADO (N B = tamanho do texto original)
 *   TAG GCM (16 B)
 *
 *   Total de overhead: 16 + 12 + 16 = 44 bytes por quadro.
 *
 * Anti-replay: cada transmissor tem um BootID aleatorio gerado ao religar
 * e um contador Seq crescente. O receptor guarda o ultimo par (BootID, Seq)
 * aceito por remetente e descarta qualquer quadro com Seq menor/igual -
 * ou seja, retransmitir um pacote capturado nao funciona.
 *
 * SEGURANCA DA CHAVE:
 *   - A chave abaixo e de DESENVOLVIMENTO. Antes de usar em campo, gere
 *     outra com:  openssl rand -hex 32
 *     e troque os 32 bytes (a mesma chave nos dois dispositivos, pois o
 *     cabecalho e compartilhado).
 *   - Nao publique esta chave em repositorio publico / GitHub.
 *
 * Dependencias: mbedTLS (ja vem com o core Arduino-ESP32 / PlatformIO
 * espressif32) e esp_random (ESP-IDF, disponivel no Arduino-ESP32).
 * ---------------------------------------------------------------------------
 */
#pragma once

#include <Arduino.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/gcm.h>
#include <esp_random.h>

// ===========================================================================
// CONFIGURACAO DO PROTOCOLO (identico nos dois dispositivos)
// ===========================================================================

#define AQ_MAGIC_0        'A'
#define AQ_MAGIC_1        'Q'
#define AQ_VERSAO         0x01

#define AQ_HEADER_LEN     16
#define AQ_NONCE_LEN      12
#define AQ_TAG_LEN        16
#define AQ_OVERHEAD       (AQ_HEADER_LEN + AQ_NONCE_LEN + AQ_TAG_LEN) // 44

#define AQ_MAX_QUADRO     255                       // limite do SX1262
#define AQ_MAX_PAYLOAD    (AQ_MAX_QUADRO - AQ_OVERHEAD) // 211 bytes de texto

// Tipos de mensagem
#define AQ_TIPO_DADOS       0x01   // telemetria vinda da UART/sensores
#define AQ_TIPO_HEARTBEAT   0x02   // "nada na uart" (mantem link vivo)

// Identidade dos nos (SenderID no cabecalho)
#define AQ_ID_TRANSMISSOR   0x0001
#define AQ_ID_RECEPTOR      0x0002

// CHAVE PRE-COMPARTILHADA AES-256 (32 bytes) - TROCAR ANTES DE PRODUCAO
// Gerar outra: openssl rand -hex 32
static const uint8_t AQ_CHAVE_AES256[32] = {
  0x8c, 0x1a, 0xa3, 0x61, 0xea, 0x68, 0xe7, 0x3f,
  0x69, 0xc8, 0x64, 0xc4, 0xf8, 0x39, 0x3f, 0x76,
  0x54, 0xcc, 0x7e, 0x79, 0xfd, 0x04, 0x9d, 0xa4,
  0x0f, 0x12, 0x91, 0xd4, 0x9a, 0x00, 0xf9, 0xdb
};

// ===========================================================================
// ESTRUTURAS
// ===========================================================================

// Cabecalho ja decodificado (valores em ordem de hospedeiro, nao da rede)
typedef struct {
  uint8_t  tipo;       // AQ_TIPO_DADOS / AQ_TIPO_HEARTBEAT
  uint16_t remetente;  // SenderID de quem enviou
  uint32_t bootId;     // aleatorio a cada boot do transmissor
  uint32_t seq;        // contador crescente dentro do boot
  uint16_t tamPayload; // tamanho do payload (texto) em bytes
} AquaviarioCabecalho;

// Estado anti-replay por remetente (mantido no RECEPTOR)
typedef struct {
  uint32_t bootId;
  uint32_t seq;
  bool     inicializado; // false ate o primeiro quadro valido
} AquaviarioAntiReplay;

// ===========================================================================
// HELPERS BIG-ENDIAN (rede) <-> hospedeiro
// ===========================================================================

static inline void aqGrava16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)(v & 0xFF);
}

static inline void aqGrava32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)((v >> 16) & 0xFF);
  p[2] = (uint8_t)((v >> 8) & 0xFF);
  p[3] = (uint8_t)(v & 0xFF);
}

static inline uint16_t aqLe16(const uint8_t* p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t aqLe32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

// Gera um BootID aleatorio nao-zero (chamar 1x no boot do transmissor).
static inline uint32_t aquaviarioGerarBootId() {
  uint32_t id = 0;
  while (id == 0) {
    id = esp_random();
  }
  return id;
}

// ===========================================================================
// TRANSMISSOR: monta o quadro = cabecalho + nonce + payload cifrado + tag
// Retorna false se o payload nao couber ou a criptografia falhar.
// ===========================================================================

static inline bool aquaviarioMontarQuadro(uint8_t tipo,
                                          uint16_t remetente,
                                          uint32_t bootId,
                                          uint32_t seq,
                                          const uint8_t* texto,
                                          size_t tamTexto,
                                          uint8_t* quadro,
                                          size_t capQuadro,
                                          size_t* tamQuadro) {
  if (tamTexto > AQ_MAX_PAYLOAD) return false;
  size_t total = AQ_HEADER_LEN + AQ_NONCE_LEN + tamTexto + AQ_TAG_LEN;
  if (capQuadro < total) return false;

  // --- Cabecalho (16 B, em claro) ---
  uint8_t* cab = quadro;
  cab[0] = AQ_MAGIC_0;
  cab[1] = AQ_MAGIC_1;
  cab[2] = AQ_VERSAO;
  cab[3] = tipo;
  aqGrava16(&cab[4], remetente);
  aqGrava32(&cab[6], bootId);
  aqGrava32(&cab[10], seq);
  aqGrava16(&cab[14], (uint16_t)tamTexto);

  // --- Nonce aleatorio por mensagem ---
  uint8_t* nonce = quadro + AQ_HEADER_LEN;
  for (size_t i = 0; i < AQ_NONCE_LEN; i++) {
    nonce[i] = (uint8_t)(esp_random() & 0xFF);
  }

  // --- AES-256-GCM: cifra o texto e gera a tag sobre cabecalho(AAD)+texto ---
  uint8_t* cifrado = nonce + AQ_NONCE_LEN;
  uint8_t* tag     = cifrado + tamTexto;

  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  int ret = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, AQ_CHAVE_AES256, 256);
  if (ret == 0) {
    ret = mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_ENCRYPT, tamTexto,
                                    nonce, AQ_NONCE_LEN,
                                    cab, AQ_HEADER_LEN,       // AAD = cabecalho
                                    texto, cifrado,
                                    AQ_TAG_LEN, tag);
  }
  mbedtls_gcm_free(&ctx);
  if (ret != 0) return false;

  *tamQuadro = total;
  return true;
}

// ===========================================================================
// RECEPTOR: valida o cabecalho, verifica a tag e descrifra o payload.
// Retorna false (e o payload deve ser descartado) se:
//   - magic/versao/tamanho nao conferem com este protocolo;
//   - o tamanho declarado nao bata com o tamanho realmente recebido;
//   - a tag GCM nao valide (quadro adulterado, chave errada ou ruido).
// ===========================================================================

static inline bool aquaviarioDesmontarQuadro(const uint8_t* quadro,
                                             size_t tamQuadro,
                                             AquaviarioCabecalho* cabecalho,
                                             uint8_t* texto,
                                             size_t capTexto,
                                             size_t* tamTexto) {
  // Tamanho minimo: cabecalho + nonce + tag (payload pode ser vazio)
  if (tamQuadro < AQ_OVERHEAD) return false;

  const uint8_t* cab = quadro;
  if (cab[0] != AQ_MAGIC_0 || cab[1] != AQ_MAGIC_1) return false; // nao e Aq
  if (cab[2] != AQ_VERSAO) return false;                          // versao nao suportada

  cabecalho->tipo       = cab[3];
  cabecalho->remetente  = aqLe16(&cab[4]);
  cabecalho->bootId     = aqLe32(&cab[6]);
  cabecalho->seq        = aqLe32(&cab[10]);
  cabecalho->tamPayload = aqLe16(&cab[14]);

  // O tamanho declarado precisa bater EXATAMENTE com o que chegou pelo radio
  if ((size_t)cabecalho->tamPayload != tamQuadro - AQ_OVERHEAD) return false;
  if ((size_t)cabecalho->tamPayload > capTexto) return false;

  const uint8_t* nonce   = quadro + AQ_HEADER_LEN;
  const uint8_t* cifrado = nonce + AQ_NONCE_LEN;
  const uint8_t* tag     = cifrado + cabecalho->tamPayload;

  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  int ret = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, AQ_CHAVE_AES256, 256);
  if (ret == 0) {
    ret = mbedtls_gcm_auth_decrypt(&ctx, cabecalho->tamPayload,
                                   nonce, AQ_NONCE_LEN,
                                   cab, AQ_HEADER_LEN,       // AAD = cabecalho
                                   tag, AQ_TAG_LEN,
                                   cifrado, texto);
    // auth_decrypt so entrega texto integro/autentico; em caso de tag
    // invalida retorna erro e NAO devemos usar o buffer.
  }
  mbedtls_gcm_free(&ctx);
  if (ret != 0) return false;

  *tamTexto = cabecalho->tamPayload;
  return true;
}

// ===========================================================================
// ANTI-REPLAY (lado receptor): aceita apenas Seq maior que a ultima aceita
// para aquele BootID. BootID novo (transmissor religado) reinicia a janela.
// Chamar SOMENTE depois que a tag GCM validar.
// ===========================================================================

static inline bool aquaviarioSeqAceito(AquaviarioAntiReplay* estado,
                                       const AquaviarioCabecalho* cabecalho) {
  if (!estado->inicializado || cabecalho->bootId != estado->bootId) {
    estado->inicializado = true;
    estado->bootId = cabecalho->bootId;
    estado->seq = cabecalho->seq;
    return true;
  }
  if (cabecalho->seq <= estado->seq) return false; // repetido ou antigo
  estado->seq = cabecalho->seq;
  return true;
}
