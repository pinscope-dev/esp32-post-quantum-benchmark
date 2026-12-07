# Post-quantum key exchange on the ESP32 series: what it costs, measured

What a connection to a server costs a microcontroller in RAM, flash and time, measured the same way for:

- **Pinscope, classic handshake:** Noise NK with X25519.
- **Pinscope, post-quantum handshake:** X25519 and ML-KEM-768 together (`Noise_NKhfs_25519+MLKEM768_ChaChaPoly_SHA256`). ML-KEM comes from [mlkem-native](https://github.com/pq-code-package/mlkem-native).
- **TLS 1.3 and TLS 1.2 with mbedTLS:** esp-tls as ESP-IDF ships it, with a P-256 certificate pinned in the firmware.

Every variant uses the same firmware, the same board and the same WiFi. The firmware and the scripts are here, so the numbers can be checked on any chip of the ESP32 series.

## Results: ESP32-S3, ESP-IDF 5.5.3, 7 December 2026

Five rounds per variant, medians. The board restarts between rounds, so every round starts from the same heap.

| | Held while connected | Peak while connecting | Connect time |
|---|---|---|---|
| Pinscope, X25519 | 4.7 KB | 11.1 KB | 352 ms |
| Pinscope, X25519 + ML-KEM-768 | 4.7 KB | 28.4 KB | 402 ms |
| mbedTLS, TLS 1.3 (X25519, ECDSA P-256) | 32.3 KB | 37.3 KB | 761 ms |
| mbedTLS, TLS 1.2 (ECDHE, ECDSA P-256) | 28.9 KB | 35.6 KB | 783 ms |

- **Held:** the heap the open connection keeps.
- **Peak:** the most heap it took at any moment while connecting. A task of higher priority samples the free heap every millisecond to find it.
- **Static RAM and flash:** the post-quantum handshake adds **12.9 KB of flash** and **16 bytes of static RAM**. Both apply only to firmware that switches it on.
- **Handshake time:** 314 ms with ML-KEM, 271 ms without.
- **ML-KEM's own stack:** ML-KEM needs about 4.5 KB of stack. It runs on a short-lived task with a 6 KB stack, which is freed when the handshake ends. At least 1,600 bytes of that stack were never used.

### On a fragmented heap

A device that has been running for days has its heap cut into pieces. To test that, the firmware first cuts the heap so that no free block is larger than a set size, then makes the post-quantum handshake:

| Largest free block | Connected |
|---|---|
| 16 KB | 5 of 5 rounds |
| 8 KB | 5 of 5 rounds |
| 4 KB | none |

At 4 KB it fails because the 6 KB stack of the short-lived task needs one piece. The device then logs that there is no memory for the post-quantum handshake and tries again. It never falls back to the classic handshake on its own.

The full table, with free heap, largest block, image size and static RAM per variant, is in [results/2026-12-07-esp32s3/results.md](results/2026-12-07-esp32s3/results.md). The board's logs are next to it.

### What the numbers do not say

- **Connect time depends on the network.** In the run above, the Pinscope server and the TLS server were both on the same local network as the board. This repository connects to pinscope.dev over the internet instead, so your connect and handshake times will be longer. The memory numbers do not depend on it.
- **TLS uses ESP-IDF's defaults:** a 16 KB receive buffer and a 4 KB send buffer. Smaller buffers bring its held memory down, at the cost of servers that send large records.
- **No post-quantum TLS here.** mbedTLS in ESP-IDF 5.5 has no ML-KEM in TLS. Espressif's [esp-pqc](https://github.com/espressif/esp-pqc) component (ESP-IDF 6.0, meant for evaluation for now) adds X25519MLKEM768 to TLS 1.3. It is not measured here; expect at least the TLS 1.3 row plus ML-KEM's own cost, and Espressif notes it needs larger TLS buffers. A variant for it is welcome.
- **What is protected:** recorded traffic stays closed even if X25519 is broken later. The server still proves who it is with X25519, as in TLS with a hybrid key exchange today. A connection with an attacker in the middle on the day itself is not covered by ML-KEM.

## Run it

You need:

- an ESP32 board on USB: ESP32, -S2, -S3, -C3, -C6 and the others ESP-IDF supports;
- ESP-IDF 5.5 in the shell (`. $IDF_PATH/export.sh`);
- Node.js 18 or later and openssl, for the TLS server;
- a project key from a free account at [pinscope.dev](https://pinscope.dev), for the Pinscope variants;
- a computer and board on the same WiFi, because the board must reach the TLS server on this computer.

```bash
export WIFI_SSID='your network' WIFI_PASSWORD='its password'
export PINSCOPE_PROJECT_KEY='psk_...'
./measure.sh                      # the first board found, as an ESP32-S3
./measure.sh /dev/ttyUSB0 esp32c3 # a given port and chip
```

`measure.sh` does the following:

1. Makes a certificate for the TLS server and starts that server.
2. Builds the firmware once per variant, flashes it and reads the board's log.
3. Writes `results/<date>-<chip>/results.md` and `results.json`.

The WiFi password and the project key go only into the builds. They are never printed, and IP addresses are removed from the saved logs.

Options:

- `ROUNDS=10` sets the number of rounds per variant.
- `VARIANTS="pinscope-pq tls13"` runs only some variants.
- `DRY=1` only builds the variants and needs no board.

## Switching it on in your own firmware

The post-quantum handshake is part of the [Pinscope component](https://components.espressif.com/components/pinscope/pinscope) from version 0.3.0. It is an option and off by default:

- **In ESP-IDF:** Pinscope → Post-quantum handshake, in menuconfig.
- **In Arduino or PlatformIO:** call `pinscope_use_post_quantum();` before `pinscope_start()`.

A firmware that does not ask for it carries none of ML-KEM.

## Licence

The code in this repository is under the MIT licence. The Pinscope component it builds against has its own licence, for use with the Pinscope service. mlkem-native, inside that component, is under Apache-2.0, ISC or MIT.
