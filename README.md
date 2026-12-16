# Aquaviários — LoRa seguro (cabeçalho + AES-256-GCM)

Dois firmwares ESP32 (Heltec WiFi LoRa 32 V3 / SX1262, 915 MHz) que compartilham
`aquaviario_crypto.h` — mesmo arquivo nos dois lados = mesma chave, mesmo
formato de quadro, mesmo algoritmo.

| Arquivo | Dispositivo | Função |
|---|---|---|
| `modulo_transmissor.cpp` | Transmissor (ID `0x0001`) | Lê da UART, monta o cabeçalho, **cifra** e transmite |
| `modulo_receptor.cpp` | Receptor | Recebe, **valida o cabeçalho + tag**, descrifra, salva no SD e mostra na web/OLED |
| `aquaviario_crypto.h` | Compartilhado | Protocolo, chave AES-256, montar/desmontar quadro, anti-replay |

## Formato do quadro (máx. 255 B do SX1262)

```
CABEÇALHO (16 B, em claro, autenticado como AAD)
  Magic "AQ" (2) | Versão (1) | Tipo (1) | SenderID (2, BE) | BootID (4, BE) | Seq (4, BE) | TamPayload (2, BE)
NONCE (12 B, aleatório por mensagem)
PAYLOAD CIFRADO (N B)   ← AES-256-GCM sobre o texto original
TAG GCM (16 B)          ← autentica o cabeçalho + o payload cifrado
```

- **Tipos:** `0x01` = dados (telemetria da UART) · `0x02` = heartbeat ("nada na uart")
- **Overhead:** 44 B/quadro → texto útil máx. **211 B** (a telemetria atual usa ~40 B)
- **Anti-replay:** BootID aleatório a cada boot + Seq crescente; o receptor descarta
  Seq repetido/antigo (`Replay:` no contador da web) e qualquer quadro com tag
  inválida, tamanho divergente ou remetente inesperado (`Inválidos:`) — **sem**
  exibir, salvar no SD ou fazer parse do que falhou.

## Compilar e gravar

```bash
pio run -e transmissor -t upload   # no ESP32 do transmissor
pio run -e receptor    -t upload   # no ESP32 do receptor
pio run -e transmissor             # só compilar (sem gravar)
```

Na Arduino IDE: abra cada `.cpp` como sketch mantendo `aquaviario_crypto.h`
na **mesma pasta** do sketch.

## ⚠️ Chave de desenvolvimento — trocar antes de produção

A chave em `aquaviario_crypto.h` (`AQ_CHAVE_AES256`) é **de desenvolvimento**:
quem tiver essa chave lê qualquer pacote. Antes de usar em campo:

```bash
openssl rand -hex 32   # gere 32 bytes novos e substitua a chave no .h
```

…e **não publique** a chave real em repositório/GitHub público. Os dois
dispositivos usam o mesmo `.h`, então basta trocar em um lugar só.

## Verificação

- Serial do transmissor: `[LoRa TX] tipo=DADOS seq=N quadro=XXB texto="..."`
- Serial do receptor: `[RX #N] tipo=DADOS id=1 seq=N descrifrado="..."` — ou
  `[RX] Quadro REJEITADO ...` / `[RX] Replay descartado seq=N` se falhar.
- Web (`/data`): campos `seq`, `remetente`, `tipo`, `cripto_ok`, `invalidos`,
  `replay`. O SD grava `seq` e `id` de cada registro em `/dados.json`.
