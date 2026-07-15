# Experiment Log

| Profile | Delay (ms) | Miss % | Overhead | Changes Made & Reasoning |
| :--- | :--- | :--- | :--- | :--- |
| A.json | 60 | 2.50% | 1.00x | **Baseline:** Ran default provided code. Failed (miss rate > 1%). Network drops packets permanently. |
| A.json | 80 | 0.50% | 1.10x | **Added NACKs (ARQ):** Receiver tracks gaps and sends NACKs. Valid pass, but 80ms delay is uncompetitive due to full RTT required for recovery. |
| A.json | 40 | 0.10% | 1.53x | **Added XOR FEC (Group of 2):** Sender now sends an XOR parity packet for every 2 frames. Instant recovery of single losses without RTT penalty. Delay drops significantly. |
| B.json | 60 | 0.80% | 1.55x | **Stress Test on Profile B:** Tested FEC+ARQ hybrid on moderate network. Still valid, but NACK timer was firing unnecessarily. |
| A.json | 55 | 0.87% | 1.56x | **Tuned NACK Grace Period:** Adjusted receiver to wait 15ms before firing a NACK to let FEC do its job first. Locked in 55ms as the lowest safe delay. |