# Connection cost on the board

Medians of the rounds. *Held*: heap the open connection keeps. *Peak*: the most it took at any moment while connecting, sampled every millisecond. *Largest block*: the largest free heap block before connecting (small when the heap was cut into pieces on purpose). Connect times include the network: see the README.

| Variant | Connected | Connect ms | Handshake ms | Held KB | Peak KB | Free before KB | Largest block KB | ML-KEM task stack spare | Image bytes | Static RAM bytes |
|---|---|---|---|---|---|---|---|---|---|---|
| pinscope | 5/5 | 352 | 271 | 4.7 | 11.1 | 264.5 | 220.0 | - | 793408 | 40212 |
| pinscope-pq | 5/5 | 402 | 314 | 4.7 | 28.4 | 264.5 | 220.0 | 1600 | 806608 | 40228 |
| tls13 | 5/5 | 761 | - | 32.3 | 37.3 | 267.0 | 192.0 | - | 895744 | 37900 |
| tls12 | 5/5 | 783 | - | 28.9 | 35.6 | 267.0 | 192.0 | - | 895744 | 37900 |
| pq-frag16 | 5/5 | 354 | 307 | 4.5 | 28.3 | 128.0 | 16.0 | 1612 | 806880 | 41508 |
| pq-frag8 | 5/5 | 377 | 309 | 4.7 | 28.4 | 124.1 | 8.0 | 1600 | 806880 | 41508 |
| pq-frag4 | 0/5 | - | - | 4.8 | 8.8 | 120.5 | 4.0 | - | 806880 | 41508 |

The post-quantum handshake adds 12.9 KB of flash and 16 bytes of static RAM.
